#!/bin/sh
# Sign the BizLink bundle with a stable certificate when there is one.
#
# macOS lets an app read its saved password from the keychain without asking
# only if it is the same app as the one that saved it. An ad-hoc signature is
# tied to the exact binary, so every build counts as a new app and asks again;
# a certificate keeps the identity across builds and updates.
#
# Identity: BIZLINK_SIGN_ID if set, else the first valid "Developer ID
# Application", "Apple Development" or "BizLink Developer" certificate in the
# keychains, else ad-hoc.
#
# usage: scripts/sign-app.sh BizLink.app [--deep]
set -eu
APP="$1"; shift

id="${BIZLINK_SIGN_ID:-}"
if [ -z "$id" ]; then
    identities=$(security find-identity -v -p codesigning 2>/dev/null || true)
    for kind in "Developer ID Application" "Apple Development" "BizLink Developer"; do
        id=$(printf '%s\n' "$identities" | awk -v kind="\"$kind" 'index($0, kind) {print $2; exit}')
        [ -n "$id" ] && break
    done
fi

if [ -z "$id" ] || [ "$id" = "-" ]; then
    echo "sign-app: no certificate, ad-hoc signature (the keychain will ask after each build)" >&2
    id=-
fi
codesign --force "$@" --sign "$id" "$APP"
