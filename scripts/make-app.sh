#!/bin/sh
# Wraps the debug build into BizLink.app (local use: links against deps/prefix dylibs).
set -e
cd "$(dirname "$0")/.."
. scripts/env.sh
swift build --product SfbMac
APP=.build/BizLink.app
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp .build/debug/SfbMac "$APP/Contents/MacOS/BizLink"
cp Sources/SfbMac/Info.plist "$APP/Contents/Info.plist"
cp Resources/AppIcon.icns "$APP/Contents/Resources/AppIcon.icns"
# A stable identity keeps macOS privacy permissions (microphone, camera, screen
# recording) across rebuilds; an ad-hoc signature changes with every build.
# Override with BIZLINK_SIGN_ID=<identity hash or name>; "-" forces ad-hoc.
ID="${BIZLINK_SIGN_ID:-$(security find-identity -v -p codesigning 2>/dev/null | awk -F'"' '/Apple Development|Developer ID Application/ {print $2; exit}')}"
if [ -n "$ID" ] && [ "$ID" != "-" ] && codesign --force --sign "$ID" "$APP" >/dev/null 2>&1; then
    :
else
    echo "warning: no signing identity, ad-hoc signature (permissions will be asked again after each build)" >&2
    codesign --force --sign - "$APP" >/dev/null 2>&1
fi
echo "$APP"
