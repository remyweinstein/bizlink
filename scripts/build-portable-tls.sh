#!/bin/sh
# Build the OpenSSL GIO plugin against the same GLib as scripts/build-deps.sh.
set -eu
cd "$(dirname "$0")/.."
. scripts/env.sh
export PATH="$PWD/deps/tools/bin:$PWD/deps/prefix/bin:$PATH"
archive=.build/glib-networking.tar.xz
mkdir -p .build
if [ ! -f "$archive" ]; then
    curl -fsSL https://download.gnome.org/sources/glib-networking/2.80/glib-networking-2.80.1.tar.xz -o "$archive"
fi
echo "b80e2874157cd55071f1b6710fa0b911d5ac5de106a9ee2a4c9c7bee61782f8e  $archive" | shasum -a 256 -c -
if [ ! -d .build/glib-networking-2.80.1 ]; then
    tar -C .build -xf "$archive"
fi
meson setup .build/gio-tls .build/glib-networking-2.80.1 --prefix="$PWD/.build/gio-prefix" \
    -Dgnutls=disabled -Dopenssl=enabled -Dlibproxy=disabled -Dgnome_proxy=disabled
ninja -C .build/gio-tls tls/openssl/libgioopenssl.so
