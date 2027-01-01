#!/usr/bin/env python3
"""Apple's Metal Toolchain for macOS (the one `xcodebuild -downloadComponent MetalToolchain` installs), unpacked for the Linux build:
its metal-tt makes the iPhone's pipeline archive, run by linux/machorun (linux/libexec/mac-tool). Nothing of it is in the image or the repository.

  metal_toolchain.py install [--pointer FILE] [--url URL --key BASE64] [--from FILE] [--dest DIR]
  metal_toolchain.py status

Where it comes from: Apple's CDN, by the asset's address and decryption key that a Mac's software update catalog gives (linux/metal-toolchain.json, written by
the image's CI on a macOS runner), or a file the player gives: the .aar a Mac downloaded (with its key) or its decrypted .dmg
(/System/Library/AssetsV2/com_apple_MobileAsset_MetalToolchain/<id>.asset/AssetData/Restore/*.dmg on a Mac).
The asset is an AEA archive (profile 1, a symmetric key), holding an Apple Archive whose payload is a pbzx stream of another Apple Archive with the .dmg. The .dmg's
APFS volume holds Metal.xctoolchain; 7-Zip (7zz) reads both. AEA is read by ProjectMalum's reader (third_party/malum, MIT)."""
import base64, hashlib, json, lzma, os, shutil, struct, subprocess, sys, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'lib')); import nxn

POINTER = nxn.LINUX / 'metal-toolchain.json'


def say(m): print(m, flush=True)


def lzfse_so():
    for p in ('/usr/lib/x86_64-linux-gnu/liblzfse.so.1', '/usr/lib/aarch64-linux-gnu/liblzfse.so.1', 'liblzfse.so.1', 'liblzfse.so'):
        if not p.startswith('/') or Path(p).exists(): return p
    return 'liblzfse.so.1'


def download(url, dst, size=None):
    """Resumable: a partial file goes on from where it ended"""
    have = dst.stat().st_size if dst.exists() else 0
    if size and have == size: return
    req = urllib.request.Request(url, headers={'Range': f'bytes={have}-'} if have else {})
    with urllib.request.urlopen(req, timeout=120) as r, open(dst, 'ab' if have and r.status == 206 else 'wb') as f:
        total = int(r.headers.get('Content-Length') or 0) + (have if r.status == 206 else 0)
        done, last = (have if r.status == 206 else 0), -1
        while True:
            c = r.read(1 << 22)
            if not c: break
            f.write(c); done += len(c)
            pct = done * 100 // total if total else 0
            if pct != last and pct % 5 == 0: say(f'download {done / 2**20:.0f} / {total / 2**20:.0f} MiB'); last = pct


def sha256(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for c in iter(lambda: f.read(1 << 22), b''): h.update(c)
    return h.hexdigest()


def decrypt(aar, out, key):
    os.environ.setdefault('MALUM_LZFSE_SO', lzfse_so())
    sys.path.insert(0, str(HERE / 'third_party/malum'))
    import fetch_macos27_rootfs as aea
    k = base64.b64decode(key)
    aea.unwrap_wkms_fcs_key = lambda auth: k   # a catalog asset: the key comes with the catalog, not from Apple's key service
    aea.decrypt_aea_file(Path(aar), Path(out))


# --- Apple Archive (AA01 / YAA1): a header of typed fields per entry, then its blobs -----------------------------------
UINT, HASH = {'1': 1, '2': 2, '4': 4, '8': 8}, {'F': 4, 'G': 20, 'H': 32, 'I': 48, 'J': 64}


def entries(path):
    """(fields, data offset, size of the entry's blobs); a blob field's value is ('blob', size), the blobs follow the header in field order"""
    with open(path, 'rb') as f:
        pos = 0
        while True:
            f.seek(pos); h = f.read(6)
            if len(h) < 6: return
            if h[:4] not in (b'AA01', b'YAA1'): raise SystemExit(f'[RED] not an Apple Archive at {pos} of {path}')
            body = f.read(struct.unpack('<H', h[4:6])[0] - 6); i, fields, blobs = 0, {}, 0
            while i < len(body):
                tag, t = body[i:i + 3].decode('latin1'), chr(body[i + 3]); i += 4
                if t in UINT: n = UINT[t]; fields[tag] = int.from_bytes(body[i:i + n], 'little'); i += n
                elif t == 'P': n = struct.unpack_from('<H', body, i)[0]; fields[tag] = body[i + 2:i + 2 + n].decode('utf-8', 'replace'); i += 2 + n
                elif t in 'ABC': n = {'A': 2, 'B': 4, 'C': 8}[t]; v = int.from_bytes(body[i:i + n], 'little'); i += n; fields[tag] = ('blob', v); blobs += v
                elif t == 'S': i += 8
                elif t == 'T': i += 12
                elif t in HASH: i += HASH[t]
                elif t == '*': pass
                else: raise SystemExit(f'[RED] unknown Apple Archive field {tag}{t}')
            yield fields, pos + 6 + len(body), blobs
            pos += 6 + len(body) + blobs


def copy_range(src, off, n, dst):
    with open(src, 'rb') as f, open(dst, 'wb') as o:
        f.seek(off)
        while n: c = f.read(min(n, 1 << 24)); o.write(c); n -= len(c)


def pbzx(src, dst):
    with open(src, 'rb') as f, open(dst, 'wb') as o:
        if f.read(4) != b'pbzx': raise SystemExit('[RED] the asset payload is not a pbzx stream')
        f.read(8)
        while True:
            h = f.read(16)
            if len(h) < 16: break
            usize, csize = struct.unpack('>QQ', h); d = f.read(csize)
            o.write(d if csize == usize else lzma.decompress(d))


def dmg_of(aa, work):
    """The asset's archive → its payload (pbzx) → the inner archive → AssetData/Restore/<id>.dmg"""
    fl, off, n = max(entries(aa), key=lambda e: e[2])
    payload = work / 'payload.pbzx'; copy_range(aa, off, n, payload)
    with open(payload, 'rb') as f: magic = f.read(4)
    if magic == b'pbzx':
        inner = work / 'inner.aa'; pbzx(payload, inner); payload.unlink()
    else: inner = payload
    for fl, off, n in entries(inner):
        if str(fl.get('PAT', '')).endswith('.dmg'):
            dmg = work / Path(fl['PAT']).name
            copy_range(inner, off, fl['DAT'][1], dmg); inner.unlink()
            return dmg
    raise SystemExit('[RED] the asset holds no .dmg')


def seven():
    p = shutil.which('7zz') or shutil.which('7z')
    if not p: raise SystemExit('[RED] 7-Zip (7zz) is missing: it reads the toolchain image')
    return p


def unpack_dmg(dmg, dest, work):
    """Metal.xctoolchain out of the image's APFS volume (7-Zip opens the image, then the volume)"""
    z, out = seven(), work / 'x'
    shutil.rmtree(out, ignore_errors=True)
    r = subprocess.run([z, 'x', '-y', f'-o{out}', str(dmg)], capture_output=True, text=True)
    has = lambda: out.exists() and next(out.rglob('Metal.xctoolchain'), None) is not None
    if not has():   # the image held a volume file: open that
        vols = [p for p in out.rglob('*') if p.is_file() and p.stat().st_size > 1 << 20] if out.exists() else []
        for v in sorted(vols, key=lambda p: -p.stat().st_size):
            subprocess.run([z, 'x', '-y', f'-o{out / "vol"}', str(v)], capture_output=True, text=True)
            v.unlink(missing_ok=True)
            if has(): break
    found = next(out.rglob('Metal.xctoolchain'), None) if out.exists() else None
    if not found: raise SystemExit(f'[RED] no Metal.xctoolchain in {dmg.name} ({(r.stderr or r.stdout)[-400:]})')
    shutil.rmtree(dest, ignore_errors=True); dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(found), dest)
    shutil.rmtree(out, ignore_errors=True)
    for p in dest.rglob('*'):   # 7-Zip keeps the volume's modes; make sure the tools run
        if p.is_file() and p.parent.name == 'bin': p.chmod(0o755)


def versioned(tc):
    """Metal.xctoolchain/usr/metal/<version>: 'current' or the highest"""
    root = tc / 'usr/metal'
    if (root / 'current/bin/air-tt').exists(): return (root / 'current').resolve()
    vs = sorted((p for p in root.iterdir() if p.is_dir() and (p / 'bin/air-tt').exists()), key=lambda p: [int(x) if x.isdigit() else 0 for x in p.name.split('.')]) if root.is_dir() else []
    return vs[-1] if vs else None


def install(a):
    dest = Path(a.get('--dest') or nxn.MAC_METAL)
    work = dest.parent / 'metaltc-work'; work.mkdir(parents=True, exist_ok=True)
    src = a.get('--from')
    url, key, size, digest, build = a.get('--url'), a.get('--key'), None, None, None
    p = Path(a.get('--pointer') or POINTER)
    j = json.loads(p.read_text()) if p.is_file() else {}
    if not src and not url:
        if not j: raise SystemExit(f'[RED] no address of the Metal Toolchain ({p} is missing): give --from <the .dmg a Mac downloaded>, or --url and --key')
        url, size, digest, build = j['url'], j.get('size'), j.get('sha256'), j.get('build')
    key = key or j.get('key')   # an .aar given by the player is the asset of the same catalog entry, as a rule
    try:
        if src and Path(src).suffix.lower() == '.dmg': dmg = Path(src)
        else:
            aar = Path(src) if src else work / 'asset.aar'
            if not src:
                say(f'Metal Toolchain {build or ""}: downloading from Apple ({url.split("/")[2]})')
                download(url, aar, size)
                if digest and sha256(aar) != digest: say('note: the download\'s SHA-256 is not the catalog\'s measurement (which may be of another form); AEA checks every block itself')
            if not key: raise SystemExit('[RED] an .aar needs its key (--key, the asset\'s ArchiveDecryptionKey)')
            say('decrypting (AEA)'); aa = work / 'asset.aa'; decrypt(aar, aa, key)
            if not src: aar.unlink(missing_ok=True)
            say('unpacking the archive'); dmg = dmg_of(aa, work); aa.unlink(missing_ok=True)
        say('unpacking the image (7-Zip)'); unpack_dmg(dmg, dest, work)
        if not src or Path(src).suffix.lower() != '.dmg': dmg.unlink(missing_ok=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    v = versioned(dest)
    if not v: raise SystemExit(f'[RED] {dest} holds no usr/metal/<version>/bin/air-tt')
    shutil.rmtree(dest.parent / 'tmp', ignore_errors=True)   # the compiler's caches (linux/libexec/mac-tool) belong to the toolchain they were made with
    (dest / 'nxn-source.json').write_text(json.dumps({'build': build, 'url': url, 'version': v.name}))
    say(f'Metal Toolchain installed: {v} ({sum(p.stat().st_size for p in v.rglob("*") if p.is_file()) / 2**30:.1f} GiB)')
    r = subprocess.run([str(nxn.LINUX / 'libexec/mac-tool/metal-tt'), '-version'], capture_output=True, text=True, timeout=1800)
    say(f'metal-tt: {(r.stdout or r.stderr).strip().splitlines()[0] if (r.stdout or r.stderr).strip() else "no answer"}' + ('' if r.returncode == 0 else f' (exit {r.returncode})'))
    return 0 if r.returncode == 0 else 1


def status():
    v = versioned(nxn.MAC_METAL) if nxn.MAC_METAL.is_dir() else None
    s = {'installed': bool(v), 'path': str(v) if v else None, 'pointer': POINTER.is_file(), 'machorun': nxn.MACHORUN.is_file()}
    try: s.update(json.loads((nxn.MAC_METAL / 'nxn-source.json').read_text()))
    except (OSError, ValueError): pass
    return s


def main(argv):
    if not argv or argv[0] in ('-h', '--help'): print(__doc__); return 0
    opts, i = {}, 1
    while i < len(argv):
        if argv[i].startswith('--') and i + 1 < len(argv): opts[argv[i]] = argv[i + 1]; i += 2
        else: raise SystemExit(f'unknown argument {argv[i]}')
    if argv[0] == 'install': return install(opts)
    if argv[0] == 'status': print(json.dumps(status(), indent=1)); return 0
    print(__doc__); return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
