#!/bin/sh
# Host unit tests of the pulse generator's parser and schedule (clang, -Werror, ASan + UBSan).
# From macOS this runs inside the container without the SDK volume; inside the container call it directly.
#   firmware/scripts/test_pulsegen.sh
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${XBIKE_IN_CONTAINER:-}" != 1 ] && [ ! -d /repo ]; then
  exec env XBIKE_IN_CONTAINER=1 "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/test_pulsegen.sh
fi
SRC="$FW/pulsegen"
BUILD="${XBIKE_PG_BUILD:-/tmp/pulsegen_test_build}"
rm -rf "$BUILD"
CC=clang CXX=clang++ cmake -S "$SRC/test" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure
