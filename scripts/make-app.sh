#!/bin/sh
# Build the Qt macOS bundle for local use.
set -eu
cd "$(dirname "$0")/.."
. scripts/env.sh

BUILD_DIR="${BIZLINK_BUILD_DIR:-.build/desktop}"
QT_ROOT="${QT_ROOT_DIR:-$PWD/.build/qt}"
cmake -G Ninja -S . -B "$BUILD_DIR" -DBIZLINK_GUI=ON -DBIZLINK_APPLE_MEDIA=ON \
    -DCMAKE_BUILD_TYPE="${BIZLINK_BUILD_TYPE:-Debug}" -DCMAKE_PREFIX_PATH="$QT_ROOT" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build "$BUILD_DIR" --target BizLink
echo "$BUILD_DIR/gui/BizLink.app"
