#!/usr/bin/env python3
"""Package the Windows build (MSYS2 CLANG64) into a portable folder and zip.

usage: bundle-windows.py BUILD_DIR MSYS_ROOT VERSION
  BUILD_DIR  CMake build directory with gui/BizLink.exe
  MSYS_ROOT  the CLANG64 prefix as a Windows path, e.g. `cygpath -m /clang64`
"""
from pathlib import Path
import re, shutil, subprocess, sys

build, root, version = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
qt = root / 'share/qt6'
out = Path('dist/BizLink')
shutil.rmtree(out, ignore_errors=True)
out.mkdir(parents=True)


def cp(path, dest=''):
    target = out / dest / path.name
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(path, target)


cp(build / 'gui/BizLink.exe')
cp(Path('LICENSE'))

for d in ('QML QtQml QtQml/Models QtQml/WorkerScript QtQuick QtQuick/Window QtQuick/Layouts '
          'QtQuick/Shapes QtQuick/Templates QtQuick/Controls QtQuick/Controls/impl '
          'QtQuick/Controls/Basic QtQuick/Controls/Basic/impl QtQuick/Effects QtCore').split():
    src = qt / 'qml' / d
    if not src.is_dir():
        print('no QML module', d)
        continue
    for f in src.iterdir():
        if f.is_file() and f.suffix != '.qmltypes':
            cp(f, 'qml/' + d)

for d in ('imageformats', 'iconengines', 'tls', 'networkinformation', 'platforms', 'styles'):
    for f in (qt / 'plugins' / d).glob('*.dll'):
        if d != 'platforms' or f.name in ('qwindows.dll', 'qoffscreen.dll'):
            cp(f, 'plugins/' + d)

# GStreamer: calls, video, screen sharing and file transfers.
missing_plugins = []
for name in ('coreelements app audioconvert audioresample autodetect directsound wasapi wasapi2 '
             'mediafoundation videoconvertscale videorate videoparsersbad x264 libav d3d11 '
             'playback typefindfunctions').split():
    plugin = root / f'lib/gstreamer-1.0/libgst{name}.dll'
    if plugin.exists():
        cp(plugin, 'lib/gstreamer-1.0')
    else:
        missing_plugins.append(name)
cp(root / 'libexec/gstreamer-1.0/gst-plugin-scanner.exe', 'libexec/gstreamer-1.0')
cp(root / 'lib/gio/modules/libgioopenssl.dll', 'lib/gio/modules')
cp(root / 'lib/ossl-modules/legacy.dll', 'lib/ossl-modules')
# Qt's TLS backend loads OpenSSL at runtime.
for f in (root / 'bin').glob('libssl-*-x64.dll'):
    cp(f)
for f in (root / 'bin').glob('libcrypto-*-x64.dll'):
    cp(f)

(out / 'qt.conf').write_text('[Paths]\nPrefix=.\nPlugins=plugins\nQmlImports=qml\n')

# Copy every DLL the executables and plugins need from the MSYS2 prefix.
objdump = shutil.which('llvm-objdump') or shutil.which('objdump')
libs = {p.name.lower(): p for p in (root / 'bin').glob('*.dll')}
todo = list(out.rglob('*.dll')) + list(out.rglob('*.exe'))
seen, system = set(), set()
while todo:
    p = todo.pop()
    if p.name.lower() in seen:
        continue
    seen.add(p.name.lower())
    text = subprocess.check_output([objdump, '-p', str(p)], text=True)
    for n in re.findall(r'DLL Name: (.*)', text):
        n = n.strip().lower()
        if n in libs:
            if not (out / libs[n].name).exists():
                cp(libs[n])
            todo.append(libs[n])
        elif not n.startswith(('api-ms-', 'ext-ms-')):
            system.add(n)
print('checked', len(seen), 'files; system DLLs:', ' '.join(sorted(system)))
if missing_plugins:
    sys.exit('missing GStreamer plugins: ' + ' '.join(missing_plugins))

archive = shutil.make_archive(f'dist/BizLink-{version}-windows-x64', 'zip', 'dist', 'BizLink')
print(archive)
