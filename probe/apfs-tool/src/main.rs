//! APFS without a Mac: make volumes, copy trees between APFS volumes and compare them.
//! The file system itself is aurora-silicon/apfs; this only drives it. Works on plain image files, no mounting.
use std::collections::HashMap;
use std::path::Path;
use std::sync::Arc;
use std::time::Instant;

use apfuse_core::{Error, Result, jrec::{ino, xattr_flag}};
use apfuse_fs::container::Container;
use apfuse_fs::dir::Cookie;
use apfuse_fs::manage::{self, FormatOptions, VolumeOptions};
use apfuse_fs::ops::{NewFile, SetAttr};
use apfuse_fs::txn::Transaction;
use apfuse_fs::write::VolumeWriter;
use apfuse_fs::{Volume, partition};
use apfuse_core::volume_select::VolumeSelector;

mod seed;

const S_IFMT: u16 = 0xF000;
const S_IFDIR: u16 = 0x4000;
const S_IFREG: u16 = 0x8000;
const S_IFLNK: u16 = 0xA000;
pub const UF_COMPRESSED: u32 = 0x20;
const SYMLINK_XATTR: &[u8] = b"com.apple.fs.symlink";

const USAGE: &str = "usage:
  apfs-tool format IMAGE[@PART] NAME:ROLE [NAME:ROLE ...]   new container; Data:data and System:system are grouped
  apfs-tool info   IMAGE[@PART]
  apfs-tool copy   SRC[@PART]:VOLUME[:/PATH] DST[@PART]:VOLUME[:/PATH]
  apfs-tool compare SRC[@PART]:VOLUME[:/PATH] DST[@PART]:VOLUME[:/PATH]
  apfs-tool get    SRC[@PART]:VOLUME:/PATH HOSTPATH           a file or tree with owner and mode; exit code 4: no such path
  apfs-tool cat    SRC[@PART]:VOLUME:/PATH OFFSET LENGTH     a part of a file to standard output; exit code 4: no such path
  apfs-tool put    HOSTDIR DST[@PART]:VOLUME[:/PATH]         lay a host tree over a volume: files are replaced, existing
                                                             directories kept
  apfs-tool mv     DST[@PART]:VOLUME:/PATH NEWNAME           rename within a directory
  apfs-tool ls     SRC[@PART]:VOLUME:/PATH                   names in a directory; exit code 4: no such path
  apfs-tool rm     DST[@PART]:VOLUME:/PATH                   remove one file or link
  apfs-tool seed   HOSTDIR DST[@PART]:VOLUME                test data, compressed the way Apple does it
VOLUME is a slot number, a role (system, data, preboot, ...) or `first`.";

fn fail(text: impl std::fmt::Display) -> ! {
    eprintln!("apfs-tool: {text}");
    std::process::exit(1)
}

/// IMAGE[@PART]
fn device(spec: &str, read_only: bool) -> Arc<dyn apfuse_fs::device::Device> {
    let (path, part) = match spec.rsplit_once('@') {
        Some((p, n)) => (p, Some(n.parse().unwrap_or_else(|_| fail(format!("bad partition in {spec}"))))),
        None => (spec, None),
    };
    partition::open_target(Path::new(path), read_only, part).unwrap_or_else(|e| fail(format!("{spec}: {e}")))
}

struct Place { image: String, volume: String, path: String }

fn place(spec: &str) -> Place {
    let mut it = spec.splitn(3, ':');
    let image = it.next().unwrap().to_string();
    let volume = it.next().unwrap_or_else(|| fail(format!("{spec}: no volume given"))).to_string();
    Place { image, volume, path: it.next().unwrap_or("/").to_string() }
}

fn volume_oid(cx: &Container, want: &str) -> Result<u64> {
    let slots = cx.volume_slots();
    if want == "first" { return slots.first().map(|s| s.1).ok_or(Error::NotFound); }
    if let Ok(slot) = want.parse::<usize>() { return cx.volume_oid(slot); }
    let role = manage::parse_volume_role(want).ok_or(Error::Invalid("volume role"))?;
    let mut hits = vec![];
    for (_, oid) in slots {
        if Volume::superblock_of(cx, oid, cx.xid())?.role() == role { hits.push(oid); }
    }
    match hits[..] { [one] => Ok(one), [] => Err(Error::NotFound), _ => Err(Error::Invalid("several volumes with that role")) }
}

/// A volume being written, committed in batches so memory stays bounded.
pub struct Out { cx: Arc<Container>, oid: u64, open: Option<(VolumeWriter, Transaction)>, pending: (u64, u64) }

impl Out {
    fn new(p: &Place) -> Result<Self> {
        let cx = Arc::new(Container::open(device(&p.image, false))?);
        let oid = volume_oid(&cx, &p.volume)?;
        Ok(Self { cx, oid, open: None, pending: (0, 0) })
    }
    pub fn with<T>(&mut self, f: impl FnOnce(&mut VolumeWriter, &mut Transaction) -> Result<T>) -> Result<T> {
        if self.open.is_none() { self.open = Some(VolumeWriter::begin(&self.cx, self.oid)?); }
        let (w, t) = self.open.as_mut().unwrap();
        f(w, t)
    }
    pub fn wrote(&mut self, bytes: u64) -> Result<()> {
        self.pending.0 += 1;
        self.pending.1 += bytes;
        if self.pending.0 >= 2000 || self.pending.1 > 64 << 20 { self.flush()?; }
        Ok(())
    }
    fn flush(&mut self) -> Result<()> {
        if let Some((mut w, mut t)) = self.open.take() {
            let (oid, paddr) = w.finish(&mut t)?;
            t.container_omap_put(oid, paddr)?;
            self.cx = t.commit()?.1.into();
        }
        self.pending = (0, 0);
        Ok(())
    }
    fn close(mut self) -> Result<()> { self.flush()?; self.cx.record_clean_unmount() }
}

pub fn new_file(mode: u16, uid: u32, gid: u32, rdev: u32) -> NewFile { NewFile { mode, uid, gid, rdev } }

/// Walk to PATH on the target, making missing directories (root:wheel 0755).
fn make_dirs(out: &mut Out, path: &str) -> Result<u64> {
    let mut dir = ino::ROOT_DIR;
    for part in path.split('/').filter(|p| !p.is_empty()) {
        dir = out.with(|w, t| match w.lookup(t, dir, part.as_bytes())? {
            Some((id, _)) => Ok(id),
            None => w.create(t, dir, part.as_bytes(), new_file(S_IFDIR | 0o755, 0, 0, 0)),
        })?;
    }
    Ok(dir)
}

fn find(v: &Volume, path: &str) -> Result<u64> {
    let mut id = ino::ROOT_DIR;
    for part in path.split('/').filter(|p| !p.is_empty()) {
        id = v.lookup(id, part.as_bytes())?.ok_or(Error::NotFound)?.file_id();
    }
    Ok(id)
}

fn entries(v: &Volume, dir: u64) -> Result<Vec<(Vec<u8>, u64)>> {
    let mut list = vec![];
    v.readdir(dir, Cookie::START, |name, val, _| { list.push((name.to_vec(), val.file_id)); true })?;
    Ok(list)
}

fn attributes(v: &Volume, id: u64) -> Result<Vec<(Vec<u8>, u16, Vec<u8>)>> {
    let mut names: Vec<Vec<u8>> = vec![];
    v.xattr_list_raw(id, |n| { names.push(n.to_vec()); true })?;
    let mut all = vec![];
    for n in names {
        let x = v.xattr(id, &n)?.ok_or(Error::NotFound)?;
        let own = x.flags() & xattr_flag::FILE_SYSTEM_OWNED;
        // Not xattr_read(): it stops at 64 MiB, and compressed Metal archives have larger resource forks.
        let mut value = vec![0u8; x.len() as usize];
        let mut have = 0;
        while have < value.len() {
            let end = value.len().min(have + (4 << 20));
            let got = v.xattr_read_at(id, &n, have as u64, &mut value[have..end])?;
            if got == 0 { return Err(Error::Malformed("short extended attribute")); }
            have += got;
        }
        all.push((n, own, value));
    }
    Ok(all)
}

struct Count { items: u64, bytes: u64, start: Instant, last: Instant, what: &'static str }
impl Count {
    fn new(what: &'static str) -> Self { let n = Instant::now(); Self { items: 0, bytes: 0, start: n, last: n, what } }
    fn add(&mut self, bytes: u64) {
        self.items += 1;
        self.bytes += bytes;
        if self.last.elapsed().as_secs() >= 5 { self.last = Instant::now(); self.show(); }
    }
    fn show(&self) {
        println!("[APFS] {}: {} entries, {:.1} MiB, {:.0} s", self.what, self.items, self.bytes as f64 / 1048576.0,
                 self.start.elapsed().as_secs_f64());
    }
}

type Late = Vec<(u64, SetAttr)>;

/// Everything of an inode but its names and children: data, attributes, owner, flags and times.
fn copy_inode(src: &Volume, sid: u64, out: &mut Out, id: u64, late: &mut Late) -> Result<u64> {
    let inode = src.inode_required(sid)?;
    let val = inode.val();
    let (mode, flags, mut bytes) = (val.mode, val.bsd_flags, 0);
    // A compressed file's contents are in its attributes, which are copied as they lie.
    if mode & S_IFMT == S_IFREG && flags & UF_COMPRESSED == 0 {
        let size = inode.size();
        let mut buf = vec![0u8; 1 << 20];
        while bytes < size {
            let n = src.read(&inode, bytes, &mut buf)?;
            if n == 0 { return Err(Error::Malformed("file ends early")); }
            out.with(|w, t| w.write_at(t, id, bytes, &buf[..n]))?;
            bytes += n as u64;
            out.wrote(n as u64)?;
        }
    }
    for (name, own, value) in attributes(src, sid)? {
        if name == SYMLINK_XATTR { continue; }
        bytes += value.len() as u64;
        out.with(|w, t| w.set_xattr(t, id, &name, &value, own))?;
    }
    let set = SetAttr {
        mode: Some(mode & 0xFFF), uid: Some(val.owner), gid: Some(val.group), bsd_flags: Some(flags),
        atime: Some(val.access_time), mtime: Some(val.mod_time), ctime: Some(val.change_time), crtime: Some(val.create_time),
    };
    out.with(|w, t| w.setattr(t, id, &set))?;
    if inode.nlink() > 1 && mode & S_IFMT == S_IFREG { late.push((id, set)); } // a later link changes ctime
    Ok(bytes)
}

fn copy_dir(src: &Volume, sdir: u64, out: &mut Out, ddir: u64, links: &mut HashMap<u64, u64>, late: &mut Late,
            count: &mut Count, path: &mut Vec<u8>) -> Result<()> {
    for (name, sid) in entries(src, sdir)? {
        let keep = path.len();
        path.push(b'/');
        path.extend_from_slice(&name);
        let one = (|| -> Result<()> {
            if let Some(&id) = links.get(&sid) {
                out.with(|w, t| w.link(t, id, ddir, &name))?;
                count.add(0);
                return out.wrote(0);
            }
            let inode = src.inode_required(sid)?;
            let val = inode.val();
            let (kind, file) = (val.mode & S_IFMT, new_file(val.mode, val.owner, val.group, inode.rdev().unwrap_or(0)));
            let found = out.with(|w, t| w.lookup(t, ddir, &name))?;
            let id = match (found, kind) {
                (Some((id, _)), S_IFDIR) => id, // merge into a directory that is already there
                (Some(_), _) => return Err(Error::Exists),
                (None, S_IFLNK) => {
                    let to = src.readlink(sid)?.ok_or(Error::Malformed("symlink without target"))?;
                    out.with(|w, t| w.symlink(t, ddir, &name, &to, file))?
                }
                (None, _) => out.with(|w, t| w.create(t, ddir, &name, file))?,
            };
            if kind == S_IFREG && inode.nlink() > 1 { links.insert(sid, id); }
            if kind == S_IFDIR { copy_dir(src, sid, out, id, links, late, count, path)?; }
            let bytes = copy_inode(src, sid, out, id, late)?;
            count.add(bytes);
            out.wrote(bytes)
        })();
        if let Err(e) = one {
            if !matches!(e, Error::Invalid("reported")) { eprintln!("apfs-tool: {}: {e}", String::from_utf8_lossy(path)); }
            return Err(Error::Invalid("reported"));
        }
        path.truncate(keep);
    }
    Ok(())
}

fn copy(from: &Place, to: &Place) -> Result<()> {
    let cx = Container::open(device(&from.image, true))?;
    let src = Volume::open(&cx, volume_oid(&cx, &from.volume)?)?;
    let sroot = find(&src, &from.path)?;
    let mut out = Out::new(to)?;
    let droot = make_dirs(&mut out, &to.path)?;
    let (mut count, mut late) = (Count::new("copied"), vec![]);
    copy_dir(&src, sroot, &mut out, droot, &mut HashMap::new(), &mut late, &mut count, &mut vec![])?;
    copy_inode(&src, sroot, &mut out, droot, &mut late)?;
    for (id, set) in late { out.with(|w, t| w.setattr(t, id, &set))?; out.wrote(0)?; }
    out.close()?;
    count.show();
    Ok(())
}

/// `packed`: compressed files this library can't expand. Their stored bytes are compared all the same.
struct Diff { bad: u64, packed: u64 }
impl Diff {
    fn say(&mut self, path: &[u8], what: &str) {
        self.bad += 1;
        if self.bad <= 40 { println!("[APFS] DIFFERENT {}: {what}", String::from_utf8_lossy(path)); }
    }
}

fn compare_inode(a: &Volume, x: u64, b: &Volume, y: u64, path: &[u8], diff: &mut Diff) -> Result<u64> {
    let (i, j) = (a.inode_required(x)?, b.inode_required(y)?);
    let (v, w) = (i.val(), j.val());
    for (name, p, q) in [("mode", v.mode as u64, w.mode as u64), ("owner", v.owner as u64, w.owner as u64),
        ("group", v.group as u64, w.group as u64), ("flags", v.bsd_flags as u64, w.bsd_flags as u64),
        ("mtime", v.mod_time, w.mod_time), ("ctime", v.change_time, w.change_time), ("birth", v.create_time, w.create_time),
        ("rdev", i.rdev().unwrap_or(0) as u64, j.rdev().unwrap_or(0) as u64)] {
        if p != q { diff.say(path, &format!("{name} {p:#x} -> {q:#x}")); }
    }
    if v.mode & S_IFMT != S_IFDIR && i.nlink() != j.nlink() { diff.say(path, &format!("links {} -> {}", i.nlink(), j.nlink())); }
    let (mut s, mut t) = (attributes(a, x)?, attributes(b, y)?);
    s.sort();
    t.sort();
    if s != t {
        let names = |l: &[(Vec<u8>, u16, Vec<u8>)]| l.iter().map(|e| format!("{}={}", String::from_utf8_lossy(&e.0), e.2.len()))
            .collect::<Vec<_>>().join(",");
        diff.say(path, &format!("attributes [{}] -> [{}]", names(&s), names(&t)));
    }
    let mut off = 0;
    if v.mode & S_IFMT == S_IFREG {
        // read() expands compressed files, so this also proves that they still open.
        let size = a.stat_size(&i)?;
        if size != b.stat_size(&j)? { diff.say(path, "size"); return Ok(0); }
        let (mut p, mut q) = (vec![0u8; 1 << 20], vec![0u8; 1 << 20]);
        while off < size {
            let n = match a.read(&i, off, &mut p) {
                Ok(n) => n,
                Err(_) if v.bsd_flags & UF_COMPRESSED != 0 => { diff.packed += 1; break; }
                Err(e) => return Err(e),
            };
            let m = b.read(&j, off, &mut q)?;
            if n == 0 || n != m || p[..n] != q[..m] { diff.say(path, "contents"); break; }
            off += n as u64;
        }
    }
    Ok(off)
}

fn compare_dir(a: &Volume, x: u64, b: &Volume, y: u64, path: &mut Vec<u8>, diff: &mut Diff, count: &mut Count) -> Result<()> {
    let mut right: HashMap<Vec<u8>, u64> = entries(b, y)?.into_iter().collect();
    for (name, p) in entries(a, x)? {
        let keep = path.len();
        path.push(b'/');
        path.extend_from_slice(&name);
        match right.remove(&name) {
            None => diff.say(path, "missing"),
            Some(q) => {
                // One unreadable file (an unknown compression, say) must not hide the rest.
                match compare_inode(a, p, b, q, path, diff) {
                    Ok(bytes) => count.add(bytes),
                    Err(e) => diff.say(path, &format!("can't be read: {e}")),
                }
                if a.inode_required(p)?.val().is_dir() && b.inode_required(q)?.val().is_dir() {
                    compare_dir(a, p, b, q, path, diff, count)?;
                }
            }
        }
        path.truncate(keep);
    }
    for name in right.keys() { diff.say(name, "only in the copy"); }
    Ok(())
}

fn compare(from: &Place, to: &Place) -> Result<bool> {
    let (ca, cb) = (Container::open(device(&from.image, true))?, Container::open(device(&to.image, true))?);
    let (a, b) = (Volume::open(&ca, volume_oid(&ca, &from.volume)?)?, Volume::open(&cb, volume_oid(&cb, &to.volume)?)?);
    let (mut diff, mut count) = (Diff { bad: 0, packed: 0 }, Count::new("compared"));
    compare_dir(&a, find(&a, &from.path)?, &b, find(&b, &to.path)?, &mut vec![], &mut diff, &mut count)?;
    count.show();
    println!("[APFS] {} differences", diff.bad);
    if diff.packed > 0 { println!("[APFS] {} compressed files compared as stored, not expanded", diff.packed); }
    Ok(diff.bad == 0)
}

fn format(image: &str, volumes: &[String]) -> Result<()> {
    let dev = device(image, false);
    let mut cx: Option<Arc<Container>> = None;
    for v in volumes {
        let (name, role) = v.split_once(':').unwrap_or_else(|| fail(format!("{v}: expected NAME:ROLE")));
        let mut opts = VolumeOptions::new(name);
        opts.role = manage::parse_volume_role(role).ok_or(Error::Invalid("volume role"))?;
        cx = Some(match cx {
            None => manage::format_container(dev.clone(), FormatOptions { initial_volume: Some(opts), ..Default::default() })?,
            Some(c) => {
                // System has to join the group when it is made: its inode numbers start higher than Data's.
                if role == "system" && let Ok(oid) = volume_oid(&c, "data") {
                    let slot = c.volume_slots().iter().find(|s| s.1 == oid).unwrap().0;
                    opts.group_with = Some(VolumeSelector { slot: Some(slot), uuid: None });
                }
                manage::create_volume(&c, opts)?.1
            }
        });
    }
    cx.ok_or(Error::Invalid("no volumes given"))?.record_clean_unmount()
}

fn info(image: &str) -> Result<()> {
    let cx = Container::open(device(image, true))?;
    println!("[APFS] {image}: {} blocks of {} bytes", cx.block_count(), cx.block_size());
    for (slot, oid) in cx.volume_slots() {
        let s = Volume::superblock_of(&cx, oid, cx.xid())?;
        println!("[APFS]   slot {slot}: {:?} role {:#06x} sealed {} incompat {:#x} files {} dirs {} snapshots {} seal {} extents {}",
                 String::from_utf8_lossy(s.name()), s.role().0, s.is_sealed(), s.incompatible_features.get(),
                 s.num_files.get(), s.num_directories.get(), s.num_snapshots.get(), s.integrity_meta_oid.get() != 0,
                 s.fext_tree_oid.get() != 0);
    }
    Ok(())
}

fn host<T>(path: &Path, r: std::io::Result<T>) -> T { r.unwrap_or_else(|e| fail(format!("{}: {e}", path.display()))) }

fn read_part(v: &Volume, inode: &apfuse_fs::inode::Inode, mut at: u64, end: u64, mut each: impl FnMut(&[u8])) -> Result<()> {
    let mut data = vec![0u8; 1 << 20];
    while at < end {
        let want = data.len().min((end - at) as usize);
        let n = v.read(inode, at, &mut data[..want])?;
        if n == 0 { return Err(Error::Malformed("file ends early")); }
        each(&data[..n]);
        at += n as u64;
    }
    Ok(())
}

/// A part of a file to standard output, at most up to its end.
fn cat(from: &Place, offset: u64, length: u64) -> Result<()> {
    let cx = Container::open(device(&from.image, true))?;
    let v = Volume::open(&cx, volume_oid(&cx, &from.volume)?)?;
    let id = match find(&v, &from.path) { Err(Error::NotFound) => std::process::exit(4), r => r? };
    let inode = v.inode_required(id)?;
    let end = v.stat_size(&inode)?.min(offset.saturating_add(length));
    let mut out = std::io::stdout().lock();
    read_part(&v, &inode, offset, end, |data| host(Path::new("stdout"), std::io::Write::write_all(&mut out, data)))
}

fn get_one(v: &Volume, id: u64, to: &Path) -> Result<()> {
    use std::os::unix::{ffi::OsStrExt, fs as unix};
    use std::os::unix::fs::PermissionsExt;
    let inode = v.inode_required(id)?;
    let val = inode.val();
    match val.mode & S_IFMT {
        S_IFDIR => {
            host(to, std::fs::create_dir_all(to));
            for (name, child) in entries(v, id)? { get_one(v, child, &to.join(std::ffi::OsStr::from_bytes(&name)))?; }
        }
        S_IFLNK => {
            let target = v.readlink(id)?.ok_or(Error::Malformed("symlink without target"))?;
            host(to, unix::symlink(std::ffi::OsStr::from_bytes(&target), to));
        }
        S_IFREG => {
            let size = v.stat_size(&inode)?;
            let mut out = host(to, std::fs::File::create(to));
            read_part(v, &inode, 0, size, |data| host(to, std::io::Write::write_all(&mut out, data)))?;
        }
        _ => return Ok(()), // sockets and devices aren't needed on the host
    }
    host(to, unix::lchown(to, Some(val.owner), Some(val.group)));
    if val.mode & S_IFMT != S_IFLNK {
        host(to, std::fs::set_permissions(to, std::fs::Permissions::from_mode((val.mode & 0xFFF) as u32)));
    }
    Ok(())
}

fn get(from: &Place, to: &Path) -> Result<()> {
    let cx = Container::open(device(&from.image, true))?;
    let v = Volume::open(&cx, volume_oid(&cx, &from.volume)?)?;
    let id = match find(&v, &from.path) { Err(Error::NotFound) => std::process::exit(4), r => r? };
    if let Some(up) = to.parent() { host(up, std::fs::create_dir_all(up)); }
    get_one(&v, id, to)
}

fn put_dir(out: &mut Out, from: &Path, dir: u64, count: &mut Count) -> Result<()> {
    use std::os::unix::{ffi::OsStrExt, fs::MetadataExt};
    let mut list: Vec<_> = host(from, std::fs::read_dir(from)).map(|e| host(from, e)).collect();
    list.sort_by_key(|e| e.file_name());
    for e in list {
        let (path, name) = (e.path(), e.file_name());
        let (name, meta) = (name.as_bytes(), host(&path, path.symlink_metadata()));
        let file = |kind: u16| new_file(kind | (meta.mode() & 0o7777) as u16, meta.uid(), meta.gid(), 0);
        let old = match out.with(|w, t| w.lookup(t, dir, name))? {
            None => None,
            Some((id, _)) => Some((id, out.with(|w, t| Ok(w.reader(t).inode_required(id)?.val().is_dir()))?)),
        };
        let (is_dir, mut bytes) = (meta.file_type().is_dir(), 0);
        if let Some((_, was_dir)) = old {
            if was_dir != is_dir { fail(format!("{}: a directory on one side only", path.display())); }
            if !is_dir { out.with(|w, t| w.unlink(t, dir, name))?; }
        }
        if is_dir {
            let id = match old { Some((id, _)) => id, None => out.with(|w, t| w.create(t, dir, name, file(S_IFDIR)))? };
            put_dir(out, &path, id, count)?;
        } else if meta.file_type().is_symlink() {
            let to = host(&path, std::fs::read_link(&path));
            out.with(|w, t| w.symlink(t, dir, name, to.as_os_str().as_bytes(), new_file(0o755, meta.uid(), meta.gid(), 0)))?;
        } else if meta.is_file() {
            let data = host(&path, std::fs::read(&path));
            let id = out.with(|w, t| w.create(t, dir, name, file(S_IFREG)))?;
            for (i, part) in data.chunks(1 << 20).enumerate() { out.with(|w, t| w.write_at(t, id, (i as u64) << 20, part))?; }
            bytes = data.len() as u64;
            // Writing clears set-uid bits, as it does on macOS.
            out.with(|w, t| w.setattr(t, id, &SetAttr { mode: Some((meta.mode() & 0o7777) as u16), ..Default::default() }))?;
        } else { fail(format!("{}: neither file, directory nor symlink", path.display())); }
        count.add(bytes);
        out.wrote(bytes)?;
    }
    Ok(())
}

fn put(from: &Path, to: &Place) -> Result<()> {
    let (mut out, mut count) = (Out::new(to)?, Count::new("written"));
    let dir = make_dirs(&mut out, &to.path)?;
    put_dir(&mut out, from, dir, &mut count)?;
    out.close()?;
    count.show();
    Ok(())
}

fn rename(what: &Place, new: &str) -> Result<()> {
    let (parent, old) = what.path.rsplit_once('/').ok_or(Error::Invalid("path"))?;
    let mut out = Out::new(what)?;
    out.with(|w, t| {
        let mut dir = ino::ROOT_DIR;
        for part in parent.split('/').filter(|p| !p.is_empty()) { dir = w.lookup(t, dir, part.as_bytes())?.ok_or(Error::NotFound)?.0; }
        if w.lookup(t, dir, new.as_bytes())?.is_some() { return Err(Error::Exists); }
        w.rename(t, dir, old.as_bytes(), dir, new.as_bytes())
    })?;
    out.close()
}

fn list(what: &Place) -> Result<()> {
    let cx = Container::open(device(&what.image, true))?;
    let v = Volume::open(&cx, volume_oid(&cx, &what.volume)?)?;
    let id = match find(&v, &what.path) { Err(Error::NotFound) => std::process::exit(4), r => r? };
    if !v.inode_required(id)?.val().is_dir() { return Err(Error::Invalid("not a directory")); }
    for (name, _) in entries(&v, id)? { println!("{}", String::from_utf8_lossy(&name)); }
    Ok(())
}

fn remove(what: &Place) -> Result<()> {
    let (parent, name) = what.path.rsplit_once('/').ok_or(Error::Invalid("path"))?;
    let mut out = Out::new(what)?;
    out.with(|w, t| {
        let mut dir = ino::ROOT_DIR;
        for part in parent.split('/').filter(|p| !p.is_empty()) { dir = w.lookup(t, dir, part.as_bytes())?.ok_or(Error::NotFound)?.0; }
        let (id, _) = w.lookup(t, dir, name.as_bytes())?.ok_or(Error::NotFound)?;
        if w.reader(t).inode_required(id)?.val().is_dir() { return Err(Error::Invalid("a directory")); }
        w.unlink(t, dir, name.as_bytes())
    })?;
    out.close()
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let rest = args.get(1..).unwrap_or(&[]);
    let done = match (args.first().map(String::as_str), rest) {
        (Some("format"), [image, volumes @ ..]) if !volumes.is_empty() => format(image, volumes).map(|_| true),
        (Some("info"), [image]) => info(image).map(|_| true),
        (Some("cat"), [from, offset, length]) => {
            let number = |t: &String| t.parse().unwrap_or_else(|_| fail(format!("bad number {t}")));
            cat(&place(from), number(offset), number(length)).map(|_| true)
        }
        (Some("copy"), [from, to]) => copy(&place(from), &place(to)).map(|_| true),
        (Some("get"), [from, to]) => get(&place(from), Path::new(to)).map(|_| true),
        (Some("put"), [from, to]) => put(Path::new(from), &place(to)).map(|_| true),
        (Some("mv"), [what, new]) => rename(&place(what), new).map(|_| true),
        (Some("ls"), [what]) => list(&place(what)).map(|_| true),
        (Some("rm"), [what]) => remove(&place(what)).map(|_| true),
        (Some("compare"), [from, to]) => compare(&place(from), &place(to)),
        (Some("seed"), [host, to]) => Out::new(&place(to)).and_then(|mut o| { seed::tree(&mut o, Path::new(host))?; o.close() }).map(|_| true),
        _ => { eprintln!("{USAGE}"); std::process::exit(2) }
    };
    match done {
        Ok(true) => {}
        Ok(false) => std::process::exit(3),
        Err(e) => fail(e),
    }
}
