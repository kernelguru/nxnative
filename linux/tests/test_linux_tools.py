#!/usr/bin/env python3
"""Tests of the Linux stand-ins (linux/bin, linux/libexec, linux/setup/xip.py) that need neither Apple's files nor Wine: a fake toolchain folder, a fake wine that prints its
command line, a synthetic .xip. Run: python3 linux/tests/test_linux_tools.py"""
import io, json, lzma, os, plistlib, shutil, struct, subprocess, sys, tempfile, unittest, zlib
from pathlib import Path

LINUX = Path(__file__).resolve().parent.parent
REPO = LINUX.parent
sys.path.insert(0, str(LINUX / 'lib')); sys.path.insert(0, str(LINUX / 'setup'))


def run(cmd, env=None, **kw):
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=env, **kw)


class Toolchain(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='nxn_test_'))
        tc = self.tmp / 'tc'
        for plat, pre, ver in (('iPhoneOS.platform', 'iPhoneOS', '26.2'), ('MacOSX.platform', 'MacOSX', '26.2')):
            sdk = tc / f'xcode/Contents/Developer/Platforms/{plat}/Developer/SDKs/{pre}.sdk'
            (sdk / 'System/Library/CoreServices').mkdir(parents=True)
            (sdk / 'System/Library/Frameworks/UIKit.framework').mkdir(parents=True)
            (sdk / 'SDKSettings.json').write_text(json.dumps({'Version': ver}))
            with open(sdk / 'System/Library/CoreServices/SystemVersion.plist', 'wb') as f: plistlib.dump({'ProductBuildVersion': '23C54'}, f)
        with open(tc / 'xcode/Contents/version.plist', 'wb') as f: plistlib.dump({'CFBundleShortVersionString': '27.2', 'ProductBuildVersion': '27C100'}, f)
        for plat in ('ios', 'macos'):   # Apple's layout: one toolset per platform
            (tc / f'metal/{plat}/bin').mkdir(parents=True)
            for t in ('metal', 'metallib'): (tc / f'metal/{plat}/bin/{t}.exe').write_text('')
        (tc / 'metal/bin').mkdir(); (tc / 'metal/bin/metal-tt.exe').write_text('')
        fake = self.tmp / 'fakebin'; fake.mkdir()
        for w in ('wine', 'wine64'):   # both names: the image has a real Wine, which the tests must not run
            (fake / w).write_text('#!/bin/sh\nprintf "%s\\n" "$@"\n'); (fake / w).chmod(0o755)
        (fake / 'wineboot').write_text('#!/bin/sh\n'); (fake / 'wineboot').chmod(0o755)
        self.env = dict(os.environ, NXN_TOOLCHAIN=str(tc), PATH=f'{LINUX / "bin"}:{fake}:{os.environ["PATH"]}', WINEPREFIX=str(self.tmp / 'wine'))

    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def test_xcrun_sdk(self):
        r = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-version'], self.env)
        self.assertEqual(r.stdout.strip(), '26.2', r.stderr)
        r = run(['xcrun', '-sdk', 'iphoneos', '--show-sdk-path'], self.env)
        self.assertTrue(r.stdout.strip().endswith('iPhoneOS.sdk'))
        r = run(['xcrun', '-sdk', 'macosx', '--show-sdk-build-version'], self.env)
        self.assertEqual(r.stdout.strip(), '23C54')
        r = run(['xcrun', '-sdk', 'macosx', '-f', 'metal'], self.env)
        self.assertTrue(r.stdout.strip().endswith('libexec/metal/metal'), r.stderr)

    def test_metal_under_wine(self):
        r = run(['xcrun', '-sdk', 'iphoneos', 'metal', '-c', '-O1', '-mios-version-min=18.0', '-fmodules-cache-path=/tmp/mc', '-x', 'metal', '-', '-o', '/w/a.air'], self.env, input='')
        a = r.stdout.splitlines()
        self.assertTrue(a[0].endswith('ios/bin/metal.exe'), r.stdout + r.stderr)
        self.assertEqual(a[1:3], ['-target', 'air64-apple-ios18.0'])
        self.assertIn('-fmodules-cache-path=Z:\\tmp\\mc', a)
        self.assertIn('Z:\\w\\a.air', a)
        self.assertNotIn('-mios-version-min=18.0', a)
        sdk = run(['xcrun', '-sdk', 'macosx', '--show-sdk-path'], self.env).stdout.strip()
        metal = run(['xcrun', '-sdk', 'macosx', '-f', 'metal'], self.env).stdout.strip()
        r = run([metal, '-isysroot', sdk, '-c', 'x.metal'], self.env)
        self.assertTrue(r.stdout.splitlines()[0].endswith('macos/bin/metal.exe'), r.stdout + r.stderr)
        self.assertEqual(r.stdout.splitlines()[1:3], ['-target', 'air64-apple-macos26.2'], r.stdout + r.stderr)
        r = run(['xcrun', '-sdk', 'iphoneos', 'metal-tt', '--version'], self.env)
        self.assertTrue(r.stdout.splitlines()[0].endswith('metal/bin/metal-tt.exe'), r.stdout + r.stderr)
        r = run(['xcrun', '-sdk', 'iphoneos', 'metallib', '/a/b.air', '-o', '/a/b.metallib'], self.env)
        self.assertEqual(r.stdout.splitlines()[1:], ['Z:\\a\\b.air', '-o', 'Z:\\a\\b.metallib'])
        r = run(['xcrun', '-sdk', 'iphoneos', 'metal', '--version'], self.env)
        self.assertEqual(r.stdout.splitlines()[1:], ['--version'])

    def test_wine_services_do_not_hold_the_pipe(self):
        """Wine's first program starts services.exe, which outlives it with that program's output: wine-tool starts it first, detached (nxn.wine_up), so a captured call ends"""
        fake = self.tmp / 'fakebin'
        svc = fake / 'services.exe'
        svc.write_text('#!/bin/sh\nsleep 20\n'); svc.chmod(0o755)
        up = self.tmp / 'services.up'   # as wineserver knows its services run: then no Wine program starts them again
        for w in ('wine', 'wine64'):   # starts the service as Wine does, inheriting its output, unless it runs
            (fake / w).write_text(f'#!/bin/sh\n[ -e "{up}" ] || {{ touch "{up}"; "{svc}" & }}\nprintf "%s\\n" "$@"\n'); (fake / w).chmod(0o755)
        (fake / 'wineboot').write_text(f'#!/bin/sh\ntouch "{up}"; "{svc}" < /dev/null > /dev/null 2>&1 &\n'); (fake / 'wineboot').chmod(0o755)
        try:
            r = run(['xcrun', '-sdk', 'iphoneos', 'metal', '--version'], self.env, timeout=10)
            self.assertEqual(r.stdout.splitlines()[1:], ['--version'], r.stderr)
        finally: subprocess.run(['pkill', '-f', str(svc)])

    def test_response_file(self):
        many = [f'/very/long/path/number/{i}/shader.air' for i in range(2000)]
        r = run(['xcrun', '-sdk', 'iphoneos', 'metallib', *many, '-o', '/o.metallib'], self.env)
        a = r.stdout.splitlines()
        self.assertEqual(len(a), 2, r.stderr); self.assertTrue(a[1].startswith('@Z:'))

    def test_xcodegen_plistbuddy_settings(self):
        proj = self.tmp / 'ios'; (proj / 'Sources').mkdir(parents=True); (proj / 'Gen/dm').mkdir(parents=True)
        shutil.copy(REPO / 'dm/ios/project.yml', proj)
        (proj / 'Gen/dm.xcconfig').write_text('HEADER_SEARCH_PATHS = $(inherited) "/a b/inc" /c\nOTHER_CFLAGS = $(inherited) -DX=1\nOTHER_LDFLAGS = $(inherited) $(DM_FRAMEWORKS) -Wl,-segprot,__DM0W,rw,rw\nDM_FRAMEWORKS = -framework Metal\n')
        env = dict(self.env, DM_BUNDLE_ID='org.nxnative.test', DM_DISPLAY_NAME='Test Game', DM_APP_VERSION='1.2.3', DM_APP_CATEGORY='public.app-category.games',
                   DM_SHOW_FPS='NO', DM_LANG='de', DM_TEAM_ID='0000000000', DM_SCHEME_NAME='DmIOS')
        r = run(['xcodegen', 'generate', '-q'], env, cwd=proj)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(proj / 'Gen/Info.plist', 'rb') as f: info = plistlib.load(f)
        self.assertEqual(info['CFBundleDisplayName'], 'Test Game'); self.assertEqual(info['DMLanguage'], 'de')
        r = run(['PlistBuddy', '-c', 'Add :DMCommit string abc123', proj / 'Gen/Info.plist'], env)
        self.assertEqual(r.returncode, 0, r.stderr)
        r = run(['PlistBuddy', '-c', 'Print :DMCommit', proj / 'Gen/Info.plist'], env)
        self.assertEqual(r.stdout.strip(), 'abc123')
        desc = json.loads((proj / 'DmIOS.xcodeproj/nxn_project.json').read_text())
        import xcsettings
        sys.path.insert(0, str(LINUX / 'bin'))
        st = xcsettings.Settings([{'PRODUCT_NAME': 'DmIOS', 'MARKETING_VERSION': '0'}, xcsettings.read_xcconfig(desc['configFiles']['Release']), desc['settings'],
                                  {'DM_XCODE_OUTPUT_ROOT': '/dd', 'CONFIGURATION': 'Release', 'EFFECTIVE_PLATFORM_NAME': '-iphoneos'}])
        self.assertEqual(st.list('HEADER_SEARCH_PATHS'), ['/a b/inc', '/c'])
        self.assertEqual(st.list('OTHER_CFLAGS'), ['-DX=1', '-mcpu=apple-m1'])
        self.assertEqual(st.get('CONFIGURATION_BUILD_DIR'), '/dd/Build/Products/Release-iphoneos')
        self.assertEqual(st.list('OTHER_LDFLAGS'), ['-framework', 'Metal', '-Wl,-segprot,__DM0W,rw,rw'])
        self.assertEqual(st.expand('$(MARKETING_VERSION)'), '1.2.3')
        self.assertIn('Photos.framework', desc.get('sdkDependencies') or [])   # project.yml's dependencies: - sdk: (linked by xcodebuild)
        r = run(['plutil', '-replace', 'DMChain', '-string', 'b-1', '--', proj / 'Gen/Info.plist'], env)
        self.assertEqual(r.returncode, 0, r.stderr)
        r = run(['plutil', '-replace', 'MetalCaptureEnabled', '-bool', 'true', '--', proj / 'Gen/Info.plist'], env)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(proj / 'Gen/Info.plist', 'rb') as f: info = plistlib.load(f)
        self.assertEqual((info['DMChain'], info['MetalCaptureEnabled'], info['DMCommit']), ('b-1', True, 'abc123'))
        r = run(['plutil', '-extract', 'DMChain', 'raw', '-o', '-', proj / 'Gen/Info.plist'], env)
        self.assertEqual(r.stdout.strip(), 'b-1')
        r = run(['plutil', '-convert', 'json', '-o', '-', proj / 'Gen/Info.plist'], env)
        self.assertEqual(json.loads(r.stdout)['DMChain'], 'b-1')

    def test_dtxcode(self):
        import importlib.machinery, importlib.util
        spec = importlib.util.spec_from_loader('xcb', importlib.machinery.SourceFileLoader('xcb', str(LINUX / 'bin/xcodebuild')))
        m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        self.assertEqual(m.dtxcode('27.2'), '2720'); self.assertEqual(m.dtxcode('16.4.1'), '1641')


class SwiftPrebuilt(unittest.TestCase):
    """linux/bin/xcodebuild links the Swift object compiled on a Mac (linux/swift/prebuilt.py) only when it was built for this checkout's Swift sources"""
    def test_key_and_use(self):
        import importlib.machinery, importlib.util
        sys.path.insert(0, str(LINUX / 'swift')); import prebuilt
        tmp = Path(tempfile.mkdtemp(prefix='nxn_swift_'))
        try:
            k = prebuilt.key()
            self.assertEqual(k, prebuilt.key())
            self.assertIn(REPO / 'dm/host/save_sync.h', prebuilt.inputs())
            names = [p.name for p in prebuilt.swift_files()]
            self.assertIn('Launcher.swift', names)
            (tmp / prebuilt.OBJECT).write_bytes(b'\xcf\xfa\xed\xfe object')
            (tmp / prebuilt.INFO).write_text(json.dumps({'key': k, 'files': names, 'xcode': 'Xcode 26.6'}))
            os.environ['NXN_SWIFT_PREBUILT'] = str(tmp)
            spec = importlib.util.spec_from_loader('xcb2', importlib.machinery.SourceFileLoader('xcb2', str(LINUX / 'bin/xcodebuild')))
            m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
            units = [(p, []) for p in prebuilt.swift_files()]
            out = m.swift_prebuilt(tmp / 'obj', units)
            self.assertEqual(out[0].read_bytes(), b'\xcf\xfa\xed\xfe object')
            (tmp / prebuilt.INFO).write_text(json.dumps({'key': 'other', 'files': names}))
            with self.assertRaises(SystemExit): m.swift_prebuilt(tmp / 'obj', units)
        finally:
            os.environ.pop('NXN_SWIFT_PREBUILT', None); shutil.rmtree(tmp, ignore_errors=True)


class DavUpload(unittest.TestCase):
    """linux/web/davupload.py against a WebDAV folder that answers as ipa-source's /dav/ does: a bearer token, 207 to PROPFIND, 201 to a PUT into the top folder"""
    def setUp(self):
        try: import httpx  # noqa: F401  (the image has it)
        except ImportError: self.skipTest('httpx is not installed')
        import http.server, threading
        self.tmp = Path(tempfile.mkdtemp(prefix='nxn_dav_'))
        got = self.got = {}
        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a): pass
            def ok(self):
                if self.headers.get('Authorization') != 'Bearer ipas_good': self.send_response(401); self.end_headers(); return False
                return True
            def do_PROPFIND(self):
                if self.ok(): self.send_response(207); self.send_header('DAV', '1, 2'); self.end_headers()
            def do_PUT(self):
                n = int(self.headers['Content-Length'])
                body = self.rfile.read(n)
                if not self.ok(): return
                got[self.path] = (body, self.headers.get('Transfer-Encoding'))
                self.send_response(201); self.end_headers()
        self.srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.url = f'http://127.0.0.1:{self.srv.server_port}/dav'

    def tearDown(self):
        self.srv.shutdown(); shutil.rmtree(self.tmp, ignore_errors=True)

    def test_check_and_upload(self):
        sys.path.insert(0, str(LINUX / 'web')); import davupload
        self.assertIn('answers', davupload.check(self.url, 'ipas_good'))
        with self.assertRaises(davupload.DavError): davupload.check(self.url, 'wrong')
        ipa = self.tmp / 'Mario Kart World-20261123.ipa'; ipa.write_bytes(os.urandom(20 << 20) )
        seen = []
        target = davupload.upload(self.url, ipa, 'ipas_good', progress=lambda a, b: seen.append((a, b)))
        self.assertTrue(target.endswith('/dav/Mario%20Kart%20World-20261123.ipa'))
        body, te = self.got['/dav/Mario%20Kart%20World-20261123.ipa']
        self.assertEqual(body, ipa.read_bytes()); self.assertIsNone(te)   # streamed with its length, not chunked
        self.assertEqual(seen[-1], (20 << 20, 20 << 20))
        with self.assertRaises(davupload.DavError): davupload.upload(self.url, ipa, 'wrong')


class FolderNames(unittest.TestCase):
    """linux/web/names.py: game folders without spaces, which the Metal compiler under Wine splits a path at"""
    def test_names_and_repair(self):
        sys.path.insert(0, str(LINUX / 'web')); import names
        self.assertEqual(names.folder_name('Mario Kart World'), 'Mario-Kart-World')
        self.assertEqual(names.folder_name('  Pokémon  Legends: Arceus '), 'Pokémon-Legends-Arceus')
        self.assertEqual(names.folder_name('Mario & Luigi: Brothership'), 'Mario-&-Luigi-Brothership')
        self.assertEqual(names.folder_name('A - B'), 'A-B')
        tmp = Path(tempfile.mkdtemp(prefix='nxn_names_'))
        try:
            (tmp / 'Mario Kart World/0400C3F00006E000_build').mkdir(parents=True); (tmp / 'Mario Kart World/game.nsp').write_bytes(b'x')
            (tmp / 'Super Mario Odyssey').mkdir(); (tmp / 'Super-Mario-Odyssey').mkdir()   # both: the spaced one stays, with a note
            (tmp / 'Zelda').mkdir()
            notes = names.fix_folders(tmp)
            self.assertEqual((tmp / 'Mario-Kart-World/game.nsp').read_bytes(), b'x')
            self.assertTrue((tmp / 'Mario-Kart-World/0400C3F00006E000_build').is_dir())
            self.assertFalse((tmp / 'Mario Kart World').exists())
            self.assertTrue((tmp / 'Super Mario Odyssey').is_dir())
            self.assertEqual(len(notes), 2); self.assertIn('keeps its spaces', ' '.join(notes))
        finally: shutil.rmtree(tmp, ignore_errors=True)


def make_xip(path, files):
    """A minimal .xip: a xar with one file Content, a pbzx stream (one XZ chunk, one stored chunk) of an odc cpio archive"""
    cp = io.BytesIO()
    def entry(name, mode, data=b'', ino=0, nlink=1):
        nb = name.encode() + b'\0'
        cp.write(b'070707' + b'%06o%06o%06o%06o%06o%06o%06o%011o%06o%011o' % (1, ino, mode, 0, 0, nlink, 0, 0, len(nb), len(data)) + nb + data)
    for name, f in files.items(): entry(name, *f)
    entry('TRAILER!!!', 0)
    raw = cp.getvalue(); half = len(raw) // 2
    px = b'pbzx' + struct.pack('>Q', 1 << 24)
    a = lzma.compress(raw[:half], format=lzma.FORMAT_XZ)
    px += struct.pack('>QQ', half, len(a)) + a + struct.pack('>QQ', len(raw) - half, len(raw) - half) + raw[half:]
    toc = (f'<?xml version="1.0"?><xar><toc><file id="1"><name>Content</name><data><offset>0</offset><length>{len(px)}</length>'
           f'<encoding style="application/octet-stream"/></data></file></toc></xar>').encode()
    tz = zlib.compress(toc)
    with open(path, 'wb') as f: f.write(b'xar!' + struct.pack('>HHQQI', 28, 1, len(tz), len(toc), 0) + tz + px)


class Xip(unittest.TestCase):
    """linux/setup/extract_xip.py (NXNative for Windows' extractor) and setup.py's checks of what it wrote"""
    def setUp(self): self.tmp = Path(tempfile.mkdtemp(prefix='nxn_xip_'))
    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def test_extract(self):
        import extract_xip
        sdk = './Xcode.app/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs'
        make_xip(self.tmp / 'x.xip', {
            './Xcode.app/Contents/version.plist': (0o100644, b'<plist/>'),
            f'{sdk}/iPhoneOS.sdk': (0o040755, b''),
            f'{sdk}/iPhoneOS.sdk/SDKSettings.json': (0o100644, b'{"Version": "26.2"}'),
            f'{sdk}/iPhoneOS26.2.sdk': (0o120755, b'iPhoneOS.sdk'),
            './Xcode.app/Contents/Developer/Platforms/WatchOS.platform/Developer/SDKs/WatchOS.sdk/x': (0o100644, b'no'),
            './Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift/iphoneos/libswiftCompatibility56.a': (0o100644, b'lib' * 1000),
            './Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift/watchos/x.a': (0o100644, b'no'),
            './Xcode.app/Contents/Applications/Simulator.app/x': (0o100644, b'no')})
        r = extract_xip.extract(self.tmp / 'x.xip', self.tmp / 'out', say=lambda m: None)
        o = self.tmp / 'out/Contents'
        self.assertEqual((o / 'Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk/SDKSettings.json').read_text(), '{"Version": "26.2"}')
        self.assertTrue((o / 'Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS26.2.sdk').is_symlink())
        self.assertEqual((o / 'Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift/iphoneos/libswiftCompatibility56.a').read_bytes(), b'lib' * 1000)
        self.assertFalse((o / 'Developer/Platforms/WatchOS.platform').exists())
        self.assertFalse((o / 'Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift/watchos').exists())
        self.assertFalse((o / 'Applications').exists())
        self.assertEqual((r['lost'], r['placeholders']), (0, []))

    def hard_link_xip(self, carrier=True):
        """Xcode 27's cpio: a hard-linked file's bytes with one entry, NULLcanary placeholders with the others (the iOS SDK's headers linking to the macOS SDK's, which come
        first, or to a platform the filter leaves out, or to an entry that comes after them)"""
        import extract_xip
        plat = './Xcode.app/Contents/Developer/Platforms'
        ph = lambda n: extract_xip.CANARY + b'\0' * (n - len(extract_xip.CANARY))
        ios, mac = f'{plat}/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk', f'{plat}/MacOSX.platform/Developer/SDKs/MacOSX.sdk'
        self.found, self.uikit, tv = b'/* Foundation.h */\n' * 20, b'/* UIKit.h */\n' * 7, b'/* shared with tvOS */\n' * 9
        tc = './Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift'
        files = {
            './Xcode.app/Contents/version.plist': (0o100644, b'<plist/>'),
            f'{plat}/AppleTVOS.platform/Developer/SDKs/AppleTVOS.sdk/a.h': (0o100644, tv, 7, 2),                     # left out, but the iOS SDK links to it
            f'{mac}/SDKSettings.json': (0o100644, b'{"Version": "26.2"}'),
            f'{mac}/System/Library/Frameworks/Foundation.framework/Headers/Foundation.h': (0o100644, self.found, 5, 2),
            f'{ios}/SDKSettings.json': (0o100644, b'{"Version": "26.2"}'),
            f'{ios}/System/Library/Frameworks/Foundation.framework/Headers/Foundation.h': (0o100644, ph(len(self.found)), 5, 2),
            f'{ios}/System/Library/Frameworks/UIKit.framework/Headers/UIKit.h': (0o100644, ph(len(self.uikit)), 9, 2),   # its bytes come later
            f'{ios}/a.h': (0o100644, ph(len(tv)), 7, 2),
            f'{ios}/zz/UIKit-copy.h': (0o100644, self.uikit, 9, 2),
            f'{tc}/iphoneos/libswiftCore.tbd': (0o100644, b'--- tbd'),
        }
        if not carrier: files[f'{ios}/d.h'] = (0o100644, ph(40), 11, 2)   # no entry has its bytes
        make_xip(self.tmp / 'x.xip', files)
        return extract_xip.extract(self.tmp / 'x.xip', self.tmp / 'out', say=lambda m: None)

    def test_hard_links(self):
        import setup
        r = self.hard_link_xip()
        ios = self.tmp / 'out/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk'
        self.assertEqual((ios / 'System/Library/Frameworks/Foundation.framework/Headers/Foundation.h').read_bytes(), self.found)
        self.assertEqual((ios / 'System/Library/Frameworks/UIKit.framework/Headers/UIKit.h').read_bytes(), self.uikit)
        self.assertEqual((ios / 'a.h').read_bytes(), b'/* shared with tvOS */\n' * 9)
        self.assertEqual((r['lost'], r['placeholders']), (0, []))
        self.assertFalse((self.tmp / 'out/Contents/Developer/Platforms/AppleTVOS.platform').exists())
        self.assertEqual(setup.validate_xcode(self.tmp / 'out', r), [])

    def test_validation_refuses(self):
        import setup
        r = self.hard_link_xip(carrier=False)
        self.assertEqual(r['lost'], 1)
        problems = setup.validate_xcode(self.tmp / 'out', r)
        self.assertTrue(any('no entry that carries' in p for p in problems), problems)
        (self.tmp / 'out/Contents/Developer/Platforms/iPhoneOS.platform/Developer/SDKs/iPhoneOS.sdk/System/Library/Frameworks/UIKit.framework/Headers/UIKit.h').unlink()
        self.assertTrue(any('UIKit.h' in p for p in setup.validate_xcode(self.tmp / 'out')))


class Oodle(unittest.TestCase):
    """The Oodle tool mode on Linux: linux/libexec/oodle-host with NX2Apple's emulator (linux/emu)"""
    def test_nsp_script_routes_to_emulator(self):
        sys.path.insert(0, str(REPO / 'scripts'))
        import importlib.util
        spec = importlib.util.spec_from_file_location('nsp', REPO / 'scripts/build_ipa_from_nsp.py')
        nsp = importlib.util.module_from_spec(spec); spec.loader.exec_module(nsp)
        if sys.platform != 'darwin':
            self.assertEqual(nsp.oodle_host(REPO, Path('/nonexistent'), {}, Path('/nonexistent'), None), REPO / 'linux/libexec/oodle-host')

    def test_host_refuses_a_boot(self):
        env = {k: v for k, v in os.environ.items() if not k.startswith('DM_OODLE')}
        r = subprocess.run([sys.executable, LINUX / 'libexec/oodle-host', '/nonexistent'], env=env, capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0); self.assertIn('tool mode', r.stderr)

    def test_emulator_imports(self):
        sys.path.insert(0, str(LINUX / 'emu'))
        import oodle_emu
        self.assertTrue(callable(oodle_emu.main))

    def test_unicorn_runs_arm64(self):
        try: import unicorn
        except ImportError: self.skipTest('unicorn is not installed (the image has it)')
        from unicorn.arm64_const import UC_ARM64_REG_X0
        uc = unicorn.Uc(unicorn.UC_ARCH_ARM64, unicorn.UC_MODE_ARM)
        uc.mem_map(0x10000, 0x1000)
        uc.mem_write(0x10000, struct.pack('<II', 0xD2800540, 0xD65F03C0))   # mov x0, #42; ret
        uc.emu_start(0x10000, 0x10004)
        self.assertEqual(uc.reg_read(UC_ARM64_REG_X0), 42)


def aa_entry(fields, blobs=b''):
    """An Apple Archive entry: AA01, header size, typed fields; blobs after the header"""
    body = b''.join(fields)
    return b'AA01' + struct.pack('<H', 6 + len(body)) + body + blobs


class MacMetal(unittest.TestCase):
    """linux/setup/metal_toolchain.py's archive readers, and xcrun's metal-tt from the macOS Metal Toolchain (linux/libexec/mac-tool)"""
    def setUp(self): self.tmp = Path(tempfile.mkdtemp(prefix='nxn_mtc_'))
    def tearDown(self): shutil.rmtree(self.tmp, ignore_errors=True)

    def test_archive_to_dmg(self):
        sys.path.insert(0, str(LINUX / 'setup')); import metal_toolchain as mt
        dmg = b'koly-test-image' * 100
        p = 'AssetData/Restore/022-1.dmg'.encode()
        inner = aa_entry([b'TYP1F', b'PATP' + struct.pack('<H', len(p)) + p, b'DATB' + struct.pack('<I', len(dmg))], dmg)
        chunk = lzma.compress(inner, format=lzma.FORMAT_XZ)
        payload = b'pbzx' + struct.pack('>Q', 1 << 24) + struct.pack('>QQ', len(inner), len(chunk)) + chunk
        outer = aa_entry([b'TYP1M', b'YOP1M']) + aa_entry([b'TYP1M', b'YOP1E', b'LBLP' + struct.pack('<H', 4) + b'main', b'DATB' + struct.pack('<I', len(payload))], payload)
        (self.tmp / 'asset.aa').write_bytes(outer)
        got = mt.dmg_of(self.tmp / 'asset.aa', self.tmp)
        self.assertEqual((got.name, got.read_bytes()), ('022-1.dmg', dmg))

    def test_xcrun_routes_metal_tt(self):
        tc = self.tmp / 'toolchain'
        b = tc / 'metaltc/Metal.xctoolchain/usr/metal/32023/bin'; b.mkdir(parents=True)
        (b / 'air-tt').write_bytes(b'\xcf\xfa\xed\xfe'); (b / 'air-pack').write_bytes(b'\xcf\xfa\xed\xfe')
        env = dict(os.environ, NXN_TOOLCHAIN=str(tc), PATH=f'{LINUX / "bin"}:{os.environ["PATH"]}')
        sys.path.insert(0, str(LINUX / 'lib')); import importlib, nxn
        os.environ['NXN_TOOLCHAIN'] = str(tc); importlib.reload(nxn)
        try:
            self.assertEqual(nxn.mac_metal_tool('metal-tt'), (b / 'air-tt').resolve())
            self.assertEqual(nxn.mac_metal_tool('metal-pack'), (b / 'air-pack').resolve())
        finally:
            os.environ.pop('NXN_TOOLCHAIN', None); importlib.reload(nxn)
        r = run([sys.executable, LINUX / 'bin/xcrun', '-sdk', 'iphoneos', '-f', 'metal-tt'], env)
        self.assertEqual(r.stdout.strip(), str(LINUX / 'libexec/mac-tool/metal-tt'), r.stderr)
        r = run([sys.executable, LINUX / 'libexec/mac-tool/metal-tt', '-version'], dict(env, NXN_MACHORUN=str(self.tmp / 'none')))
        self.assertNotEqual(r.returncode, 0); self.assertIn('machorun is missing', r.stderr)


if __name__ == '__main__':
    unittest.main(verbosity=2)
