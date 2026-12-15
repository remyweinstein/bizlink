# source scripts/env.sh (from the project root) — BizLink links the libraries
# built by scripts/build-deps.sh (deps/prefix, for macOS 14+), not Homebrew's,
# which are built for the newest macOS only. SwiftPM reads PKG_CONFIG_PATH
# before its default (Homebrew) locations; pkg-config itself reads LIBDIR.
export PKG_CONFIG_PATH="$PWD/deps/prefix/lib/pkgconfig"
export PKG_CONFIG_LIBDIR="$PWD/deps/prefix/lib/pkgconfig"
