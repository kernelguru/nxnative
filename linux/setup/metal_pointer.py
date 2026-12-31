#!/usr/bin/env python3
"""On a Mac (the image's CI): where Apple serves the current Metal Toolchain, from the catalog `xcodebuild -downloadComponent MetalToolchain` leaves, written as the
JSON linux/setup/metal_toolchain.py downloads by (address, size, SHA-256 and the archive's key; no file of the toolchain itself).
  metal_pointer.py <output.json>"""
import json, plistlib, sys
CATALOG = '/System/Library/AssetsV2/com_apple_MobileAsset_MetalToolchain/com_apple_MobileAsset_MetalToolchain.xml'
d = plistlib.load(open(CATALOG, 'rb'))
assets = [a for a in d.get('Assets', []) if a.get('__BaseURL') and a.get('ArchiveDecryptionKey')]
if not assets: sys.exit('no Metal Toolchain asset in the catalog')
a = max(assets, key=lambda a: str(a.get('Build', '')))
out = {'build': a.get('Build'), 'url': a['__BaseURL'].rstrip('/') + '/' + a['__RelativePath'], 'key': a['ArchiveDecryptionKey'],
       'size': a.get('_DownloadSize'), 'sha256': (a.get('_Measurement-SHA256') or b'').hex() if isinstance(a.get('_Measurement-SHA256'), bytes) else a.get('_Measurement-SHA256')}
json.dump(out, open(sys.argv[1], 'w'), indent=1)
print(f"Metal Toolchain {out['build']}: {out['url'].split('/')[2]}, {out['size']} bytes")
