#!/bin/sh
# Build a .deb of the Qt client for the system it runs on: Ubuntu 24.04, Ubuntu 26.04
# or Debian 13 (system Qt and GStreamer).
set -eu
cd "$(dirname "$0")/.."

VERSION=$(python3 -c 'import plistlib; print(plistlib.load(open("gui/apple/Info.plist","rb"))["CFBundleShortVersionString"])')
ARCH=$(dpkg --print-architecture)
# The names of the libraries differ between systems, so each has its own package.
# Ubuntu 24.04 keeps the plain name: clients up to 0.10.0 take the first *_amd64.deb
# of a release. Updates::debSuffix() looks for the same names.
case $(. /etc/os-release; echo "$ID$VERSION_ID") in
    debian13) SYSTEM=-debian13 ;;
    ubuntu26.04) SYSTEM=-ubuntu26.04 ;;
    ubuntu24.04) SYSTEM= ;;
    *) SYSTEM=-local ;;
esac
BUILD_DIR=.build/deb$SYSTEM
cmake -G Ninja -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    -DBIZLINK_GUI=ON -DBIZLINK_GSTREAMER=ON -DCMAKE_C_COMPILER="${CC:-clang}"
cmake --build "$BUILD_DIR" --target BizLink

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/bizlink"
install -Dm755 "$BUILD_DIR/gui/BizLink" "$PKG/usr/bin/bizlink"
strip "$PKG/usr/bin/bizlink"
for size in 16 32 64 128 256 512; do
    install -Dm644 "gui/linux/icon_${size}x${size}.png" \
        "$PKG/usr/share/icons/hicolor/${size}x${size}/apps/bizlink.png"
done
install -Dm644 LICENSE "$PKG/usr/share/doc/bizlink/copyright"
mkdir -p "$PKG/usr/share/applications"
cat > "$PKG/usr/share/applications/bizlink.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=BizLink
Comment=Skype for Business Server client
Comment[de]=Client für Skype for Business Server
Comment[es]=Cliente de Skype for Business Server
Comment[fr]=Client Skype for Business Server
Comment[pt_BR]=Cliente do Skype for Business Server
Comment[ru]=Клиент Skype for Business Server
Comment[zh_CN]=Skype for Business Server 客户端
Exec=bizlink
Icon=bizlink
Terminal=false
Categories=Network;InstantMessaging;Chat;
StartupWMClass=bizlink
EOF

# Libraries the binary links to, plus modules Qt and GStreamer load at runtime.
mkdir -p "$STAGE/debian"
printf 'Source: bizlink\n\nPackage: bizlink\nArchitecture: any\n' > "$STAGE/debian/control"
SHLIBS=$(cd "$STAGE" && dpkg-shlibdeps -O "$PKG/usr/bin/bizlink")
SHLIBS=${SHLIBS#shlibs:Depends=}
[ -n "$SHLIBS" ] || { echo "dpkg-shlibdeps found no dependencies" >&2; exit 1; }
RUNTIME="glib-networking, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, \
qml6-module-qtquick-shapes, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml-workerscript, \
qt6-svg-plugins | libqt6svg6, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-plugins-bad, \
gstreamer1.0-plugins-ugly, gstreamer1.0-libav, gstreamer1.0-pipewire, fonts-noto-color-emoji"
SIZE=$(du -sk "$PKG" | cut -f1)
mkdir -p "$PKG/DEBIAN"
cat > "$PKG/DEBIAN/control" <<EOF
Package: bizlink
Version: $VERSION
Architecture: $ARCH
Maintainer: BizLink <noreply@github.com>
Installed-Size: $SIZE
Depends: $SHLIBS, $RUNTIME
Recommends: gnome-keyring, xdg-desktop-portal
Section: net
Priority: optional
Homepage: https://github.com/remyweinstein/bizlink
Description: Unofficial Skype for Business Server client
 Chat, presence, calls, screen sharing and file transfers with an
 on-premises Skype for Business Server, based on SIPE and Qt 6.
EOF
mkdir -p dist
DEB="dist/bizlink_${VERSION}_${ARCH}${SYSTEM}.deb"
dpkg-deb --root-owner-group --build "$PKG" "$DEB"
echo "$DEB"
