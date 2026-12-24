# Building BizLink

[Русский](building.ru.md) · **English** · [中文](building.zh-CN.md) · [README](../README.md)

How to build the desktop client, the portable core and the tests. Ready-made builds are in [Releases](../../../releases/latest).

## Desktop client

### Building

You need CMake, Ninja, Python 3, the portable core dependencies from the next
section, and Qt 6.4+ with Quick, Controls, Layouts, Shapes, Widgets, Network
and Test. The CI scripts for the three platforms are in
[portable.yml](../.github/workflows/portable.yml).

**macOS 14+ on Apple Silicon or Intel**. Install Xcode, `pkgconf` and Qt 6.8.3.
Point `QT_ROOT_DIR` at the SDK if it is not in `.build/qt`.

```sh
scripts/build-deps.sh   # once: builds the libraries into deps/prefix
scripts/make-app.sh     # .build/desktop/gui/BizLink.app
scripts/make-release.sh # dist/BizLink-<version>-macos-<arm64 or x86_64>.zip
```

After an update of the sources that adds a library (FreeRDP is the latest), run
`scripts/build-deps.sh` again.

The scripts build for the processor of the Mac they run on. Releases have only the
Apple Silicon archive, so on an Intel Mac BizLink shows new versions but does not
install them: update the sources and build again.

The [release build](../.github/workflows/build.yml) makes packages for the three
systems: a macOS archive with Qt and the libraries (`scripts/make-release.sh`),
a portable Windows folder with every DLL and the Qt and GStreamer plugins
(`scripts/bundle-windows.py`), `.deb` packages for Ubuntu
24.04, Ubuntu 26.04 and Debian 13 (`scripts/make-deb.sh`, run on each system) and an
AppImage for any Linux with glibc 2.35 or newer (`scripts/make-appimage.sh`, run
on Ubuntu 24.04 after the package is installed). The AppImage carries Qt, GStreamer
and OpenSSL, so security fixes in them reach its users only with a new release; the
graphics libraries and PipeWire are taken from the system
(`scripts/bundle-linux.py`). A `vX.Y.Z` tag that matches the version in
[`gui/apple/Info.plist`](../gui/apple/Info.plist) publishes all the files to
[Releases](../../../releases). Running the workflow by hand builds them as
artifacts without publishing. The macOS archive is signed ad hoc by default
and is not notarized. The application ID is `ru.sfbmac.BizLink`.

`BizLink.exe` is signed by [SignPath](code-signing.md) when the repository has
the `SIGNPATH_ORGANIZATION_ID` variable and the `SIGNPATH_API_TOKEN` secret (the
token of a SignPath user who may submit). `SIGNPATH_PROJECT` is the project slug,
`bizlink` by default. A run by hand uses the `test-signing` policy; a tag uses
the policy in `SIGNPATH_RELEASE_POLICY` and waits up to 3 hours for the approval
in SignPath, or stays unsigned while that variable is not set. The artifact
configuration in SignPath is a copy of
[`.signpath/artifact-configuration.xml`](../.signpath/artifact-configuration.xml).

Without SignPath, `BizLink.exe` is signed when the repository has the `BIZLINK_WIN_SIGN_PFX`
(an Authenticode certificate in `.pfx` form, base64) and
`BIZLINK_WIN_SIGN_PASSWORD` secrets; without them it is unsigned. For a local
build, `scripts/sign-windows.sh` signs with the same variables (path to the
`.pfx` in `BIZLINK_WIN_SIGN_PFX`) and needs `osslsigncode`. A certificate from
the company's own CA, trusted on its PCs by group policy, removes "unknown
publisher" there; SmartScreen and Smart App Control trust only public CAs.

On macOS the client uses Network.framework and native modules for calls, files,
video and Exchange by default. `-DBIZLINK_APPLE_MEDIA=OFF` switches to the
basic build with GIO TLS; for it and for the CLI, see the TLS setup below.

**Ubuntu 24.04, Ubuntu 26.04, Debian 13**. In addition to the core dependencies, install

```sh
sudo apt install clang g++ libblocksruntime-dev libnice-dev libsrtp2-dev libsecret-1-dev \
  freerdp3-dev libportal-dev libxcb-xtest0-dev libxcb-screensaver0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-pipewire gstreamer1.0-libav \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly \
  qt6-base-dev qt6-declarative-dev qt6-svg-dev libgl-dev fonts-dejavu-core \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window \
  qml6-module-qtqml-workerscript
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang \
  -DBIZLINK_GSTREAMER=ON -DBIZLINK_TEST_CODECS=ON
```

Screen sharing on Wayland needs a working ScreenCast portal and PipeWire;
on X11 ximagesrc is used. Idle detection works on any X11 desktop
(Cinnamon, Xfce, MATE, GNOME) and, on Wayland, in GNOME and Cinnamon. Saving
passwords needs a Secret Service.

**Windows x64**. In MSYS2 CLANG64, install the packages from the Windows job
in CI. Audio, video and screen sharing also need the GStreamer good, bad, ugly
and libav plugins with x264enc, avdec_h264 and d3d11screencapturesrc.

```sh
export OPENSSL_MODULES="$(cygpath -m /clang64/lib/ossl-modules)"
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang -DBIZLINK_GSTREAMER=ON
```

`-DBIZLINK_KERBEROS=OFF` builds without the Kerberos sign-in. Its tests need `krb5-kdc`,
`krb5-admin-server` and `krb5-user` (on macOS `brew install krb5`) and are skipped without them.

`-DBIZLINK_DICTATION=OFF` builds without voice input. With it, CMake downloads the source of
whisper.cpp (checked by SHA-256); offline, unpack it and set `-DFETCHCONTENT_SOURCE_DIR_WHISPER`.
On x86-64 voice input needs a processor with AVX2. The models are files of the `speech-models-1`
release, `BIZLINK_SPEECH_URL` points BizLink to another place. That release must be marked as a
pre-release: otherwise the update check takes it for a new version. The `speech` check of
`BizLinkUiTest` runs with `BIZLINK_TEST_SPEECH` (a WAV file, 16 kHz mono) and `BIZLINK_TEST_MODELS`.

`-DBIZLINK_RDP=OFF` builds without FreeRDP and without screens shared over RDP.

On Windows and Ubuntu, without `BIZLINK_GSTREAMER` the client is built without
calls, screen sharing and files. Finish the build on your platform with

```sh
cmake --build .build/desktop
ctest --test-dir .build/desktop --output-on-failure
```

| System | Run without connecting to a server |
|---|---|
| macOS | `open -n .build/desktop/gui/BizLink.app --args --demo` |
| Ubuntu | `.build/desktop/gui/BizLink --demo` |
| Windows (CLANG64) | `.build/desktop/gui/BizLink.exe --demo` |

The tests also check that a plain SIP reply instead of TLS is refused, the
handling of sample Exchange XML, and interface scenarios. The
`BIZLINK_TEST_CODECS` option adds a check with synthetic audio and video.
Real devices, corporate Exchange, traversal through Edge and compatibility with
other people's clients need checking on the target systems.

## Portable core and console clients

CMake builds the `bizlink_core` library, the interactive client `sfb-cli` and
the diagnostic tool `sfb-smoke`, without Swift or Apple frameworks.

### Dependencies

- Ubuntu 24.04 — `sudo apt install build-essential cmake ninja-build pkg-config libglib2.0-dev libssl-dev libxml2-dev libkrb5-dev glib-networking python3`.
- macOS — you need CMake, Ninja, Python 3 and pkgconf. After
  `scripts/build-deps.sh`, run `source scripts/env.sh` before building with
  CMake. For TLS, run `scripts/build-portable-tls.sh` once, then in every new
  terminal run `source scripts/portable-env.sh` from the project root. It loads
  the GIO OpenSSL module from `.build` and the root certificates from
  `/etc/ssl/cert.pem`. Use `SSL_CERT_FILE` for your own set of trusted roots
  in PEM.
- Windows — use the MSYS2 CLANG64 terminal. The packages and the
  `OPENSSL_MODULES` setting are in [portable.yml](../.github/workflows/portable.yml).

### Building and tests

```sh
cmake -G Ninja -S . -B .build/portable
cmake --build .build/portable
ctest --test-dir .build/portable --output-on-failure
```

The tests start a local SIP server on a free port. After a 401 the server
checks for the NTLM header in the repeated REGISTER and answers 200 or 403.
Another test sends the client a local MESSAGE and checks the text and the
200 OK. Passwords and TLS are not checked by the local tests. The `tcp` mode is
allowed only for 127.0.0.1 and always uses the test password.

## Layout

```
vendor/sipe/            SIPE 1.25.0 core, unchanged except as listed in vendor/README.vendor
Sources/CSipe/
  include/csipe.h       C API (events and commands)
  config/config.h       replaces the autotools config.h
  backend/              sipe-backend.h implementation for macOS:
    sfb-client.c          lifecycle, events, status, IM, chats, search, markup
    sfb-net.c             TCP/TLS over Network.framework, DNS SRV via dnssd, GCD timers
    sfb-buddy.c           contact list, contact details, MIME multipart
    sfb-media.c           calls, video, ICE (libnice), SRTP (libsrtp2)
    sfb-audio.c           audio (VoiceProcessingIO), G.722 / G.711
    sfb-ft.c              file transfer
    sfb-appshare.c        screen sharing
    sfb-rdp.c             viewing a window shared over RDP (FreeRDP)
    sfb-share.c           showing our screen over RDP (FreeRDP)
Sources/SfbKit/         macOS adapters for video, calendar and Keychain
gui/                    Qt/QML interface and platform adapters
portable/               portable SIPE backend and console clients
```

The native macOS backend runs SIPE on a serial GCD queue. The portable backend
uses the GLib main loop.
