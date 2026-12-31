#!/usr/bin/env python3
"""Decrypt a MobileAsset .aar (AEA profile 1, symmetric key from the asset catalog) with ProjectMalum's AEA reader,
then unpack the Apple Archive inside.
  aea_asset.py decrypt ASSET.aar OUT.aa          (key: env AEA_KEY, base64; never printed)
  aea_asset.py list OUT.aa
  aea_asset.py get OUT.aa PATH_PREFIX DESTDIR"""
import base64, os, struct, sys
from pathlib import Path

sys.path.insert(0, os.environ.get('MALUM_XLATE', '/tmp/pm/malum-xlate'))


def decrypt(src, dst):
    import fetch_macos27_rootfs as w
    key = base64.b64decode(os.environ['AEA_KEY'])
    w.unwrap_wkms_fcs_key = lambda auth: key
    w.decrypt_aea_file(Path(src), Path(dst))


UINT = {'1': 1, '2': 2, '4': 4, '8': 8}
HASH = {'F': 4, 'G': 20, 'H': 32, 'I': 48, 'J': 64}


def entries(path):
    """(fields, data offset, data size) per entry of an AA01/YAA1 stream"""
    with open(path, 'rb') as f:
        pos = 0
        while True:
            f.seek(pos); h = f.read(6)
            if len(h) < 6: return
            magic, size = h[:4], struct.unpack('<H', h[4:6])[0]
            if magic not in (b'AA01', b'YAA1'): raise SystemExit(f'bad magic {magic!r} at {pos}')
            body = f.read(size - 6); i = 0; fields = {}; blob = 0
            while i < len(body):
                tag = body[i:i + 3].decode('latin1'); t = chr(body[i + 3]); i += 4
                if t in UINT: n = UINT[t]; fields[tag] = int.from_bytes(body[i:i + n], 'little'); i += n
                elif t == 'P': n = struct.unpack_from('<H', body, i)[0]; fields[tag] = body[i + 2:i + 2 + n].decode('utf-8', 'replace'); i += 2 + n
                elif t in 'ABC': n = {'A': 2, 'B': 4, 'C': 8}[t]; v = int.from_bytes(body[i:i + n], 'little'); i += n; fields[tag] = ('blob', v); blob += v
                elif t == 'S': i += 8
                elif t == 'T': i += 12
                elif t in HASH: i += HASH[t]
                elif t == '*': pass
                else: raise SystemExit(f'unknown field type {tag}{t} at {pos}')
            yield fields, pos + size, blob
            pos += size + blob


def main(a):
    if a[0] == 'decrypt': decrypt(a[1], a[2])
    elif a[0] == 'list':
        for fl, off, n in entries(a[1]):
            print(n, {k: v for k, v in fl.items() if k != 'DAT'})
    elif a[0] == 'biggest':   # the largest entry's data to a file
        fl, off, n = max(entries(a[1]), key=lambda e: e[2])
        with open(a[1], 'rb') as f, open(a[2], 'wb') as o:
            f.seek(off); left = n
            while left: c = f.read(min(left, 1 << 24)); o.write(c); left -= len(c)
    elif a[0] == 'pbzx':   # pbzx stream (xz chunks) to a plain file
        import lzma
        with open(a[1], 'rb') as f, open(a[2], 'wb') as o:
            if f.read(4) != b'pbzx': raise SystemExit('not pbzx')
            f.read(8)
            while True:
                h = f.read(16)
                if len(h) < 16: break
                usize, csize = struct.unpack('>QQ', h); d = f.read(csize)
                o.write(d if csize == usize else lzma.decompress(d))
    elif a[0] == 'get':
        pre, dest = a[2], Path(a[3])
        with open(a[1], 'rb') as f:
            for fl, off, n in entries(a[1]):
                p = fl.get('PAT') or ''
                if not p.startswith(pre): continue
                out = dest / p
                typ = chr(fl.get('TYP', 70))
                if typ == 'D': out.mkdir(parents=True, exist_ok=True); continue
                out.parent.mkdir(parents=True, exist_ok=True)
                if typ == 'L': os.symlink(fl.get('LNK', ''), out); continue
                f.seek(off); left = fl.get('DAT', ('blob', 0))[1]
                with open(out, 'wb') as o:
                    while left: c = f.read(min(left, 1 << 24)); o.write(c); left -= len(c)
                if 'MOD' in fl: os.chmod(out, fl['MOD'] & 0o7777)


if __name__ == '__main__':
    main(sys.argv[1:])
