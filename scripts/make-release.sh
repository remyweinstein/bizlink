#!/bin/sh
# Package the Qt macOS application and its runtime libraries.
set -eu
cd "$(dirname "$0")/.."

QT_ROOT="${QT_ROOT_DIR:-$PWD/.build/qt}"
DEPLOY="$QT_ROOT/bin/macdeployqt"
PROVIDER="$PWD/deps/prefix/lib/ossl-modules/legacy.dylib"
[ -x "$DEPLOY" ] || { echo "Set QT_ROOT_DIR to the Qt macOS SDK" >&2; exit 1; }
[ -f "$PROVIDER" ] || { echo "Run scripts/build-deps.sh first" >&2; exit 1; }

BUILD_DIR=.build/qt-release
BIZLINK_BUILD_DIR="$BUILD_DIR" BIZLINK_BUILD_TYPE=Release QT_ROOT_DIR="$QT_ROOT" scripts/make-app.sh
VERSION=$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' gui/apple/Info.plist)
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
APP="$STAGE/BizLink.app"
FRAMEWORKS="$APP/Contents/Frameworks"
ditto "$BUILD_DIR/gui/BizLink.app" "$APP"
"$DEPLOY" "$APP" -qmldir="$PWD/gui" -always-overwrite
# Qt's style imports can pull in optional database drivers through QtSql.
# BizLink stores its history locally as JSON and does not use these drivers.
rm -rf "$APP/Contents/PlugIns/sqldrivers"

EXECUTABLE="$APP/Contents/MacOS/BizLink"
otool -l "$EXECUTABLE" | awk '/cmd LC_RPATH/{getline; getline; if ($2 ~ /^\// && $2 !~ /^\/usr\/lib\//) print $2}' |
    while IFS= read -r rpath; do
        install_name_tool -delete_rpath "$rpath" "$EXECUTABLE"
    done

# NTLM needs the OpenSSL legacy provider, which is loaded at runtime.
mkdir -p "$FRAMEWORKS/ossl-modules"
MODULE="$FRAMEWORKS/ossl-modules/legacy.dylib"
cp "$PROVIDER" "$MODULE"
CRYPTO=$(otool -L "$MODULE" | awk '$1 ~ /\/libcrypto\.3\.dylib$/ {print $1; exit}')
[ -n "$CRYPTO" ] && [ -f "$FRAMEWORKS/libcrypto.3.dylib" ] ||
    { echo "Missing OpenSSL library for the NTLM provider" >&2; exit 1; }
install_name_tool -change "$CRYPTO" '@loader_path/../libcrypto.3.dylib' "$MODULE"

python3 scripts/check-macos-bundle.py "$APP"
scripts/sign-app.sh "$APP" --deep
codesign --verify --deep --strict "$APP"

ARCH=$(lipo -archs "$EXECUTABLE")
ZIP="BizLink-$VERSION-macos-$ARCH.zip"
mkdir -p dist
ditto -c -k --sequesterRsrc --keepParent "$APP" "$STAGE/$ZIP"
mv "$STAGE/$ZIP" "dist/$ZIP"
echo "dist/$ZIP"
