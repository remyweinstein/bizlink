#!/bin/sh
# Builds the libraries BizLink bundles (OpenSSL, PCRE2, GLib, libxml2, libnice,
# libsrtp) from source into deps/prefix, for macOS 14 and newer. Homebrew's
# bottles are built for the macOS they were bottled on and will not load on
# older systems.
#
# Sources: deps/dl (fetched once, SHA-256 checked against vendor/deps-urls.txt).
# Tools: meson and ninja from a venv in deps/tools; pkgconf from Homebrew is
# only used as a tool. Nothing here reads Homebrew's libraries or headers.
set -e
cd "$(dirname "$0")/.."
ROOT=$PWD/deps
P=$ROOT/prefix
SRC=$ROOT/src
JOBS=$(sysctl -n hw.ncpu)

export MACOSX_DEPLOYMENT_TARGET=14.0
export CFLAGS="-O2 -mmacosx-version-min=14.0"
export LDFLAGS="-mmacosx-version-min=14.0 -L$P/lib"
export CPPFLAGS="-I$P/include"
export PKG_CONFIG_LIBDIR=$P/lib/pkgconfig      # ours only, never /opt/homebrew
unset PKG_CONFIG_PATH CPATH LIBRARY_PATH
export PATH=$ROOT/tools/bin:$PATH
SDK=$(xcrun --show-sdk-path)

# fetch + verify
mkdir -p "$ROOT/dl" "$SRC" "$P/lib/pkgconfig"
while read -r f url sum; do
    [ -f "$ROOT/dl/$f" ] || curl -sSfL -o "$ROOT/dl/$f" "$url"
    echo "$sum  $ROOT/dl/$f" | shasum -a 256 -c - >/dev/null
    d=$(tar tf "$ROOT/dl/$f" | head -1 | cut -d/ -f1)
    if [ ! -d "$SRC/$d" ]; then
        tar xf "$ROOT/dl/$f" -C "$SRC"
        # our fixes to the libraries: vendor/patches/<dir>-*.patch
        for pt in "$PWD"/vendor/patches/"$d"-*.patch; do
            [ -f "$pt" ] && patch -d "$SRC/$d" -p1 -s < "$pt"
        done
    fi
done < "$PWD/vendor/deps-urls.txt"
[ -x "$ROOT/tools/bin/meson" ] || { python3 -m venv "$ROOT/tools" && "$ROOT/tools/bin/pip" install -q meson ninja; }

# libffi ships with the SDK (/usr/lib/libffi.dylib): describe it for GLib
cat > "$P/lib/pkgconfig/libffi.pc" <<EOF
Name: libffi
Description: system libffi
Version: 3.4.0
Cflags: -I$SDK/usr/include/ffi
Libs: -lffi
EOF

step() { echo "==> $1"; }
mesonbuild() {  # dir, options...
    d=$1; shift
    rm -rf "$SRC/$d/_build"
    meson setup "$SRC/$d/_build" "$SRC/$d" --prefix="$P" --libdir=lib \
        --buildtype=release --default-library=shared "$@" >"$SRC/$d.log" 2>&1 ||
        { tail -40 "$SRC/$d.log"; exit 1; }
    ninja -C "$SRC/$d/_build" install >>"$SRC/$d.log" 2>&1 || { tail -40 "$SRC/$d.log"; exit 1; }
}

step openssl
( cd "$SRC/openssl-3.5.10" && [ -f "$P/lib/libcrypto.3.dylib" ] || {
    ./Configure "darwin64-$(uname -m)-cc" shared no-tests no-docs --prefix="$P" --libdir=lib \
        --openssldir="$P/ssl" -mmacosx-version-min=14.0 >"$SRC/openssl.log" 2>&1 &&
    make -j"$JOBS" >>"$SRC/openssl.log" 2>&1 && make install_sw >>"$SRC/openssl.log" 2>&1
} ) || { tail -40 "$SRC/openssl.log"; exit 1; }

step pcre2
( cd "$SRC/pcre2-10.49" && ./configure --prefix="$P" --disable-static --enable-pcre2-8 \
    --disable-pcre2-16 --disable-pcre2-32 --enable-jit >"$SRC/pcre2.log" 2>&1 &&
  make -j"$JOBS" >>"$SRC/pcre2.log" 2>&1 && make install >>"$SRC/pcre2.log" 2>&1 ) ||
  { tail -40 "$SRC/pcre2.log"; exit 1; }

step glib
# no translations needed: libintl is the proxy stub GLib ships as a subproject
mesonbuild glib-2.90.2 --wrap-mode=default --force-fallback-for=proxy-libintl \
    -Dnls=disabled -Dtests=false -Dintrospection=disabled -Ddocumentation=false \
    -Dman-pages=disabled -Dsysprof=disabled -Dlibelf=disabled -Dxattr=false

step libxml2
( cd "$SRC/libxml2-2.15.4" && ./configure --prefix="$P" --disable-static --without-python \
    --without-lzma --without-zlib --without-icu --without-readline --without-debug >"$SRC/libxml2.log" 2>&1 &&
  make -j"$JOBS" >>"$SRC/libxml2.log" 2>&1 && make install >>"$SRC/libxml2.log" 2>&1 ) ||
  { tail -40 "$SRC/libxml2.log"; exit 1; }

step libnice
# (rebuilt only when its source dir is fresh: rm -rf deps/src/libnice-* to re-patch)
# OpenSSL instead of GnuTLS: one TLS library in the bundle instead of nine
mesonbuild libnice-0.1.24 --wrap-mode=nofallback -Dcrypto-library=openssl -Dgupnp=disabled -Dgstreamer=disabled \
    -Dintrospection=disabled -Dtests=disabled -Dexamples=disabled

step libsrtp
mesonbuild libsrtp-2.8.3 --wrap-mode=nofallback -Dcrypto-library=openssl -Dtests=disabled -Ddoc=disabled

echo "==> done: $P"
for l in "$P"/lib/*.dylib; do
    [ -L "$l" ] && continue
    printf '%-32s minos %s\n' "$(basename "$l")" \
        "$(otool -l "$l" | awk '/LC_BUILD_VERSION/{f=1} f&&/minos/{print $2; f=0}')"
done
