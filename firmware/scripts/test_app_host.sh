#!/bin/sh
# Host unit tests of the Zephyr-free adapter logic (firmware/app/tests/host): clang, ASan + UBSan.
# From macOS:   firmware/scripts/test_app_host.sh        (runs itself inside the container)
# In CI/Linux:  sh firmware/scripts/test_app_host.sh --inner
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/test_app_host.sh --inner
fi
SRC="$FW/app/tests/host"
BUILD="$SRC/build"
rm -rf "$BUILD"
CC=clang CXX=clang++ cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure
