//! Test data only: a host directory as an APFS volume whose files are compressed the way macOS does it.
use std::collections::HashMap;
use std::io::Write;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::MetadataExt;
use std::path::Path;

use apfuse_core::{Result, jrec::{ino, xattr_flag}};
use apfuse_fs::ops::SetAttr;

use crate::{Out, UF_COMPRESSED, new_file};

fn header(kind: u32, size: usize, body: &[u8]) -> Vec<u8> {
    let mut v = b"fpmc".to_vec();
    v.extend(kind.to_le_bytes());
    v.extend((size as u64).to_le_bytes());
    v.extend(body);
    v
}

fn zlib(data: &[u8]) -> Vec<u8> {
    let mut e = flate2::write::ZlibEncoder::new(vec![], flate2::Compression::fast());
    e.write_all(data).unwrap();
    e.finish().unwrap()
}

/// A decmpfs type 4 resource fork: zlib blocks of 64 KiB with an offset table.
fn fork(data: &[u8]) -> Vec<u8> {
    let blocks: Vec<Vec<u8>> = data.chunks(65536).map(zlib).collect();
    let mut table = (blocks.len() as u32).to_le_bytes().to_vec();
    let mut off = 4 + 8 * blocks.len() as u32;
    for b in &blocks {
        table.extend(off.to_le_bytes());
        table.extend((b.len() as u32).to_le_bytes());
        off += b.len() as u32;
    }
    for b in &blocks { table.extend(b); }
    let len = table.len() as u32 + 4;
    let mut v = vec![];
    for x in [0x100, 0x100 + len, len, 50] { v.extend(x.to_be_bytes()); }
    v.resize(0x100, 0);
    v.extend((len - 4).to_be_bytes());
    v.extend(table);
    v.extend([0u8; 24]);
    for x in [28u16, 50, 0] { v.extend(x.to_be_bytes()); }
    v.extend(b"cmpf");
    v.extend([0, 0, 0, 10, 0, 1, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0]);
    v
}

pub fn tree(out: &mut Out, host: &Path) -> Result<()> { dir(out, host, ino::ROOT_DIR, &mut HashMap::new()) }

fn dir(out: &mut Out, host: &Path, parent: u64, links: &mut HashMap<u64, u64>) -> Result<()> {
    let mut list: Vec<_> = std::fs::read_dir(host).unwrap().flatten().collect();
    list.sort_by_key(|e| e.file_name());
    for e in list {
        let (name, meta) = (e.file_name(), e.path().symlink_metadata().unwrap());
        let name = name.as_bytes();
        let perm = (meta.mode() & 0o7777) as u16;
        let kind = meta.file_type();
        if kind.is_dir() {
            let id = out.with(|w, t| w.create(t, parent, name, new_file(0x4000 | perm, meta.uid(), meta.gid(), 0)))?;
            dir(out, &e.path(), id, links)?;
        } else if kind.is_symlink() {
            let to = std::fs::read_link(e.path()).unwrap();
            out.with(|w, t| w.symlink(t, parent, name, to.as_os_str().as_bytes(), new_file(0o755, 0, 0, 0)))?;
        } else if kind.is_file() {
            if let Some(&id) = links.get(&meta.ino()) {
                out.with(|w, t| w.link(t, id, parent, name))?;
                continue;
            }
            let data = std::fs::read(e.path()).unwrap();
            let id = out.with(|w, t| w.create(t, parent, name, new_file(0x8000 | perm, meta.uid(), meta.gid(), 0)))?;
            if meta.nlink() > 1 { links.insert(meta.ino(), id); }
            let small = zlib(&data);
            let inline = data.len() <= 65536 && small.len() < 3000;
            if !data.is_empty() && small.len() < data.len() {
                out.with(|w, t| {
                    let head = if inline { header(3, data.len(), &small) } else { header(4, data.len(), &[]) };
                    w.set_xattr(t, id, b"com.apple.decmpfs", &head, xattr_flag::DATA_EMBEDDED)?;
                    if !inline { w.set_xattr(t, id, b"com.apple.ResourceFork", &fork(&data), 0)?; }
                    w.setattr(t, id, &SetAttr { bsd_flags: Some(UF_COMPRESSED), ..Default::default() })
                })?;
            } else {
                for (i, part) in data.chunks(1 << 20).enumerate() {
                    out.with(|w, t| w.write_at(t, id, (i as u64) << 20, part))?;
                }
            }
        }
        out.wrote(meta.len())?;
    }
    Ok(())
}
