#!/usr/bin/env python3
"""Gather the Linux client with its libraries into an AppDir for an AppImage.

usage: bundle-linux.py EXECUTABLE APPDIR
  EXECUTABLE  gui/BizLink built on this system
  APPDIR      the directory to make; it must not exist

Everything of ours is in usr/lib/bizlink, see gui/AppImage.h.
"""
from pathlib import Path
import re, shutil, subprocess, sys

exe, app = Path(sys.argv[1]), Path(sys.argv[2])
app.mkdir(parents=True)
lib = app / 'usr/lib/bizlink'


def run(*command):
    return subprocess.check_output([str(c) for c in command], text=True)


system = Path('/usr/lib') / run('dpkg-architecture', '-qDEB_HOST_MULTIARCH').strip()

# Left to the system the AppImage runs on. The graphics drivers and the PipeWire
# modules are there, and they need these libraries no older than their own.
HOST = re.compile(r'''(
    ld-linux.* | lib(c|m|dl|rt|pthread|resolv|util|stdc\+\+|gcc_s|z|zstd|expat)
  | lib(GL|EGL|GLX|GLdispatch|GLESv2|drm|gbm|glapi)
  | libwayland-(client|egl|server|cursor)
  | libX(11|11-xcb|ext|fixes|au|dmcp) | libxshmfence
  | libxcb | libxcb-(dri2|dri3|glx|present|randr|shm|sync|xfixes)
  | lib(fontconfig|freetype|asound|udev|systemd) | libpipewire-0\.3
)\.so.*''', re.X)

copied = {}  # the file of the system: ours


def cp(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)  # the file itself, not the link
    copied[Path(source).resolve()] = target


cp(exe, app / 'usr/bin/bizlink')
run('strip', app / 'usr/bin/bizlink')

for module in ('QtQml QtQml/Models QtQml/WorkerScript QtQuick QtQuick/Window QtQuick/Layouts QtQuick/Shapes '
               'QtQuick/Templates QtQuick/Controls QtQuick/Controls/impl QtQuick/Controls/Basic '
               'QtQuick/Controls/Basic/impl').split():
    folder = system / 'qt6/qml' / module
    if not (folder / 'qmldir').exists():
        # Some are built into the Qt libraries; the others the start in CI misses.
        print('no QML module', module)
        continue
    for f in folder.iterdir():
        if f.is_file() and f.suffix != '.qmltypes':
            cp(f, lib / 'qt/qml' / module / f.name)

for pattern in ('platforms/libqxcb.so platforms/libqwayland-*.so platforms/libqoffscreen.so '
                'platformthemes/libqxdgdesktopportal.so platforminputcontexts/*.so xcbglintegrations/*.so '
                'wayland-shell-integration/libxdg-shell.so wayland-decoration-client/*.so '
                'wayland-graphics-integration-client/libqt-plugin-wayland-egl.so '
                'imageformats/*.so iconengines/*.so tls/*.so networkinformation/*.so').split():
    found = list((system / 'qt6/plugins').glob(pattern))
    if not found:
        sys.exit(f'no Qt plugin {pattern}')
    for f in found:
        cp(f, lib / 'qt/plugins' / f.parent.name / f.name)

# Calls, video, screens; the second line is for the sound files a user may choose.
for name in ('coreelements app audioconvert audioresample autodetect alsa pulseaudio pipewire videoconvertscale '
             'videorate videoparsersbad x264 libav video4linux2 ximagesrc '
             'playback typefindfunctions wavparse audioparsers isomp4 ogg vorbis flac mpg123').split():
    cp(system / f'gstreamer-1.0/libgst{name}.so', lib / f'gstreamer-1.0/libgst{name}.so')
cp(system / 'gio/modules/libgiognutls.so', lib / 'gio/modules/libgiognutls.so')
cp(system / 'ossl-modules/legacy.so', lib / 'ossl-modules/legacy.so')
# The TLS plugin of Qt loads it at runtime.
for name in ('libssl.so.3', 'libcrypto.so.3'):
    cp(system / name, lib / name)

# Emoji are black and white, or missing, on a system without it.
cp(Path('/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf'), lib / 'fonts/NotoColorEmoji.ttf')

# Every library these files need, except those of the system. Its own dependencies
# are followed only for a library that is bundled.
todo, host, checked = list(copied.items()), set(), 0
while todo:
    source, target = todo.pop()
    if not target.read_bytes()[:4] == b'\x7fELF':
        continue
    checked += 1
    needed = re.findall(r'NEEDED\s+(\S+)', run('objdump', '-p', source))
    paths = dict(re.findall(r'^\s*(\S+) => (/\S+)', run('ldd', source), re.M)) if needed else {}
    for name in needed:
        if HOST.fullmatch(name):
            host.add(name)
        elif name not in paths:
            sys.exit(f'{source} needs {name}, which is not installed')
        elif not (lib / name).exists():
            cp(paths[name], lib / name)
            todo.append((Path(paths[name]).resolve(), lib / name))
    up = Path(*['..'] * len(target.parent.relative_to(lib).parts)) if target.is_relative_to(lib) else Path('../lib/bizlink')
    # On every file: RUNPATH does not reach the libraries of a library. Unlike
    # LD_LIBRARY_PATH it does not reach the programs BizLink starts either.
    run('patchelf', '--set-rpath', f'$ORIGIN/{up}'.removesuffix('/.'), target)
print('checked', checked, 'files; left to the system:', ' '.join(sorted(host)))

# The C library with its loader and the C++ one, for systems where they are older: see
# gui/linux/AppRun. As they are in the package, without a run path.
glibc = lib / 'glibc'
for name in ('libc.so.6 libm.so.6 libmvec.so.1 libdl.so.2 libpthread.so.0 librt.so.1 libresolv.so.2 libutil.so.1 '
             'libstdc++.so.6 libgcc_s.so.1').split():
    if name != 'libmvec.so.1' or (system / name).exists():  # not on every architecture
        cp(system / name, glibc / name)
loader, = system.glob('ld-linux*.so.*')
cp(loader, app / 'usr/bin' / loader.name)
(app / 'usr/bin' / loader.name).chmod(0o755)
run('cc', '-O2', '-Wall', '-shared', '-fPIC', '-s', '-o', glibc / 'pipewire-compat.so', 'gui/linux/pipewire-compat.c')
(glibc / 'version').write_text(run('getconf', 'GNU_LIBC_VERSION').split()[1] + '\n')

(app / 'usr/bin/qt.conf').write_text('[Paths]\nPrefix=../lib/bizlink/qt\nPlugins=plugins\nQmlImports=qml\n')

# The licences of what is bundled and the versions, to find their sources.
packages = set()
for source in copied:
    if source == exe.resolve():
        continue
    # dpkg may know a file by its path from before /usr was merged
    for path in (source, Path('/', *source.parts[2:])):
        found = subprocess.run(['dpkg', '-S', str(path)], text=True, capture_output=True)
        if found.returncode == 0:
            packages.add(found.stdout.split(':')[0])
            break
    else:
        sys.exit(f'{source} belongs to no package')
doc = app / 'usr/share/doc'
for package in sorted(packages):
    target = doc / package / 'copyright'
    target.parent.mkdir(parents=True)
    shutil.copy2(f'/usr/share/doc/{package}/copyright', target)
(doc / 'bizlink').mkdir()
shutil.copy2('LICENSE', doc / 'bizlink/copyright')
release = dict(re.findall(r'^(\w+)="?(.*?)"?$', Path('/etc/os-release').read_text(), re.M))
(doc / 'bizlink/packages.txt').write_text(
    f'Libraries from the packages of {release["PRETTY_NAME"]}: package, version, source package, its version\n'
    + run('dpkg-query', '-W', '-f', '${binary:Package} ${Version} ${source:Package} ${source:Version}\\n', *sorted(packages)))

for size in (16, 32, 64, 128, 256, 512):
    target = app / f'usr/share/icons/hicolor/{size}x{size}/apps/bizlink.png'
    target.parent.mkdir(parents=True)
    shutil.copy2(f'gui/linux/icon_{size}x{size}.png', target)
(app / 'usr/share/applications').mkdir()
shutil.copy2('gui/linux/bizlink.desktop', app / 'usr/share/applications')
# What an AppImage has at its root.
shutil.copy2('gui/linux/AppRun', app / 'AppRun')
(app / 'bizlink.desktop').symlink_to('usr/share/applications/bizlink.desktop')
(app / 'bizlink.png').symlink_to('usr/share/icons/hicolor/256x256/apps/bizlink.png')
(app / '.DirIcon').symlink_to('bizlink.png')
