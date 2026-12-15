#!/bin/sh
# Builds a self-contained BizLink.app for testers: release build, the dylibs
# from deps/prefix (scripts/build-deps.sh, built for macOS 14) copied into
# Contents/Frameworks with their install names rewritten, everything signed,
# zipped into dist/BizLink-<version>.zip.
#
# Limits: Apple Silicon only, macOS 14+ (see "minos" in the output). Not
# notarized: testers open it once with right-click → Open (see README-testers).
set -e
cd "$(dirname "$0")/.."
. scripts/env.sh
[ -f deps/prefix/lib/libglib-2.0.0.dylib ] || { echo "run scripts/build-deps.sh first" >&2; exit 1; }

VERSION=$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' Sources/SfbMac/Info.plist)
swift build -c release --product SfbMac

APP=dist/BizLink.app
FW="$APP/Contents/Frameworks"
rm -rf dist
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" "$FW"
cp .build/release/SfbMac "$APP/Contents/MacOS/BizLink"
cp Sources/SfbMac/Info.plist "$APP/Contents/Info.plist"
cp Resources/AppIcon.icns "$APP/Contents/Resources/AppIcon.icns"

# non-system dylibs a Mach-O file links to
deps() {
    otool -L "$1" | tail -n +2 | awk '{print $1}' |
        grep -v -e '^/System/' -e '^/usr/lib/' -e '^@' || true
}

# copy every dependency, recursively, and point all references at @rpath
queue="$APP/Contents/MacOS/BizLink"
done_list=""
while [ -n "$queue" ]; do
    set -- $queue
    f=$1; shift; queue="$*"
    for d in $(deps "$f"); do
        base=$(basename "$d")
        real=$(cd "$(dirname "$d")" && pwd -P)/$(basename "$(readlink "$d" || echo "$d")")
        [ -f "$real" ] || real="$d"
        if [ ! -f "$FW/$base" ]; then
            cp "$real" "$FW/$base"
            chmod u+w "$FW/$base"
            install_name_tool -id "@rpath/$base" "$FW/$base" 2>/dev/null
            queue="$queue $FW/$base"
        fi
        install_name_tool -change "$d" "@rpath/$base" "$f" 2>/dev/null
    done
    done_list="$done_list $f"
done
# OpenSSL loads the legacy provider (NTLM needs RC4/DES) as a module at run
# time; sfb-client.c points it at Contents/Frameworks/ossl-modules
mkdir -p "$FW/ossl-modules"
cp deps/prefix/lib/ossl-modules/legacy.dylib "$FW/ossl-modules/"
chmod u+w "$FW/ossl-modules/legacy.dylib"
for d in $(deps "$FW/ossl-modules/legacy.dylib"); do
    install_name_tool -change "$d" "@loader_path/../$(basename "$d")" "$FW/ossl-modules/legacy.dylib" 2>/dev/null
done
install_name_tool -add_rpath "@executable_path/../Frameworks" "$APP/Contents/MacOS/BizLink" 2>/dev/null || true
for l in "$FW"/*.dylib; do
    install_name_tool -add_rpath "@loader_path" "$l" 2>/dev/null || true
done

# nothing may still point into Homebrew or the build folders
if otool -L "$APP/Contents/MacOS/BizLink" "$FW"/*.dylib "$FW"/ossl-modules/*.dylib | grep -q -e /opt/homebrew -e /Users/; then
    echo "error: build paths left:" >&2
    otool -L "$APP/Contents/MacOS/BizLink" "$FW"/*.dylib "$FW"/ossl-modules/*.dylib | grep -e /opt/homebrew -e /Users/ >&2
    exit 1
fi

# sign inside out. Ad-hoc by default: an "Apple Development" certificate
# carries the developer's e-mail and does not get past Gatekeeper on other
# Macs anyway. With a Developer ID: BIZLINK_SIGN_ID="Developer ID Application: …"
ID="${BIZLINK_SIGN_ID:--}"
for l in "$FW"/*.dylib "$FW"/ossl-modules/*.dylib; do codesign --force --sign "$ID" "$l"; done
codesign --force --sign "$ID" "$APP"
codesign --verify --deep --strict "$APP"

MINOS=$(for l in "$FW"/*.dylib "$APP/Contents/MacOS/BizLink"; do
    otool -l "$l" | awk '/LC_BUILD_VERSION/{f=1} f && /minos/{print $2; f=0}'
done | sort -V | tail -1)

ZIP="dist/BizLink-$VERSION.zip"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ZIP"
cat > dist/README-testers.txt <<EOF
BizLink $VERSION — клиент Skype for Business для macOS (тестовая сборка)

Требования: Mac на Apple Silicon (M1 и новее), macOS $MINOS или новее.

Установка:
1. Распакуйте BizLink-$VERSION.zip и перенесите BizLink в «Программы».
2. Первый запуск: щёлкните BizLink правой кнопкой → «Открыть» → «Открыть».
   Сборка не заверена Apple, поэтому обычный двойной щелчок macOS заблокирует.
   Если macOS всё равно не даёт открыть: Системные настройки → Конфиденциальность
   и безопасность → внизу «BizLink заблокирован» → «Всё равно открыть».
3. Войдите своей рабочей учётной записью Skype for Business.
4. Разрешите доступ к микрофону, камере и записи экрана, когда macOS спросит.

Журнал для разработчика: ~/Library/Logs/BizLink/sipe.log
(пароль в нём не записывается). При ошибке пришлите этот файл.
EOF
echo "$ZIP (signed: $ID, needs macOS $MINOS, $(ls "$FW" | wc -l | tr -d ' ') bundled libraries)"
