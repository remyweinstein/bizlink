# source scripts/env.sh (from the project root) — BizLink links the libraries
# built by scripts/build-deps.sh (deps/prefix, for macOS 14+), not Homebrew's,
# which can require a newer macOS. CMake reads these paths through pkg-config.

export PKG_CONFIG_PATH="$PWD/deps/prefix/lib/pkgconfig"
export PKG_CONFIG_LIBDIR="$PWD/deps/prefix/lib/pkgconfig"
