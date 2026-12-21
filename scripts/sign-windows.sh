#!/bin/sh
# Sign Windows executables with an Authenticode certificate when there is one.
#
# Without a signature Windows shows "unknown publisher", SmartScreen warns and
# Defender is quicker to block a new build. A certificate from the company's own
# CA is enough inside the company (trust it on the PCs with a group policy);
# SmartScreen and Smart App Control only trust certificates from public CAs.
#
# Certificate: BIZLINK_WIN_SIGN_PFX (a .pfx / .p12 file with the private key)
# and BIZLINK_WIN_SIGN_PASSWORD. Without them the files stay unsigned.
# Timestamp server: BIZLINK_WIN_TIMESTAMP (default DigiCert, "-" for none); the
# timestamp keeps the signature valid after the certificate expires.
#
# Works on macOS, Linux and in MSYS2 (needs osslsigncode).
#
# usage: scripts/sign-windows.sh BizLink.exe [more.exe ...]
set -eu

pfx="${BIZLINK_WIN_SIGN_PFX:-}"
if [ -z "$pfx" ]; then
    echo "sign-windows: no certificate (BIZLINK_WIN_SIGN_PFX), left unsigned" >&2
    exit 0
fi
[ -f "$pfx" ] || { echo "sign-windows: $pfx not found" >&2; exit 1; }
command -v osslsigncode >/dev/null || { echo "sign-windows: osslsigncode is missing" >&2; exit 1; }

timestamp="${BIZLINK_WIN_TIMESTAMP:-http://timestamp.digicert.com}"

# the password goes through a file, not the command line
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '%s' "${BIZLINK_WIN_SIGN_PASSWORD:-}" > "$tmp/pass"

for exe in "$@"; do
    signed="$tmp/$(basename "$exe")"
    set -- -pkcs12 "$pfx" -readpass "$tmp/pass" -h sha256 \
        -n BizLink -i https://github.com/remyweinstein/bizlink
    if [ "$timestamp" != "-" ]; then
        # timestamp servers fail now and then: try again, then a second one
        ok=
        for ts in "$timestamp" "$timestamp" http://timestamp.sectigo.com; do
            rm -f "$signed"
            if osslsigncode sign "$@" -ts "$ts" -in "$exe" -out "$signed" >"$tmp/log" 2>&1; then
                ok=1; break
            fi
            sleep 3
        done
        [ -n "$ok" ] || { cat "$tmp/log" >&2; echo "sign-windows: could not sign $exe" >&2; exit 1; }
    else
        osslsigncode sign "$@" -in "$exe" -out "$signed" >"$tmp/log" 2>&1 \
            || { cat "$tmp/log" >&2; echo "sign-windows: could not sign $exe" >&2; exit 1; }
    fi
    mv -f "$signed" "$exe"
    echo "sign-windows: signed $exe"
done
