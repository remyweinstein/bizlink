#!/bin/sh
# Build an AppImage of the Qt client: one file with Qt, GStreamer and the other
# libraries, which runs without installation. Run it on Ubuntu 24.04: the file works
# there, on newer systems and, with the bundled glibc, on Ubuntu 22.04.
set -eu
cd "$(dirname "$0")/.."

VERSION=$(python3 -c 'import plistlib; print(plistlib.load(open("gui/apple/Info.plist","rb"))["CFBundleShortVersionString"])')
ARCH=$(uname -m)
# The start of the file, which mounts the rest: https://github.com/AppImage/type2-runtime
RUNTIME=20251108
case $ARCH in
    x86_64) SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d ;;
    aarch64) SHA256=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 ;;
    *) echo "No AppImage runtime for $ARCH" >&2; exit 1 ;;
esac
# the same build as make-deb.sh on Ubuntu 24.04
BUILD_DIR=${BUILD_DIR:-.build/deb}
cmake -G Ninja -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    -DBIZLINK_GUI=ON -DBIZLINK_GSTREAMER=ON -DCMAKE_C_COMPILER="${CC:-clang}"
cmake --build "$BUILD_DIR" --target BizLink

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
curl -fsSL --retry 3 -o "$STAGE/runtime" \
    "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME/runtime-$ARCH"
echo "$SHA256  $STAGE/runtime" | sha256sum -c -
python3 scripts/bundle-linux.py "$BUILD_DIR/gui/BizLink" "$STAGE/AppDir"
mksquashfs "$STAGE/AppDir" "$STAGE/files" -root-owned -noappend -no-progress -quiet -comp zstd -Xcompression-level 19
mkdir -p dist
# Updates::platformSuffix() looks for the end of this name.
OUT="dist/BizLink-$VERSION-$ARCH.AppImage"
cat "$STAGE/runtime" "$STAGE/files" > "$OUT"
chmod 755 "$OUT"
echo "$OUT"
