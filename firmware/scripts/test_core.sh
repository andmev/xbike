#!/bin/sh
# Build + test the pure core with clang, ASan+UBSan and coverage gate. Runs inside the container
# (or on any Linux host with clang, llvm, cmake, ninja, python3); CI calls this directly.
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
CORE="$FW/core"
BUILD="$CORE/build"
LINE_MIN="${XBIKE_LINE_MIN:-95}"
BRANCH_MIN="${XBIKE_BRANCH_MIN:-90}"
tool() { if command -v "$1-18" >/dev/null 2>&1; then echo "$1-18"; else echo "$1"; fi; }
PROFDATA="$(tool llvm-profdata)"; COV="$(tool llvm-cov)"

rm -rf "$BUILD"
CC=clang CXX=clang++ cmake -S "$CORE" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXBIKE_CORE_HOST_TESTS=ON
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure

"$PROFDATA" merge -sparse "$BUILD"/xbike-*.profraw -o "$BUILD/core.profdata"
BIN="$BUILD/xbike_core_tests"
FILES="$(find "$CORE/src" "$CORE/include" -type f \( -name '*.cpp' -o -name '*.h' \) | sort)"
# shellcheck disable=SC2086
"$COV" report "$BIN" -instr-profile="$BUILD/core.profdata" $FILES
# shellcheck disable=SC2086
"$COV" export -summary-only "$BIN" -instr-profile="$BUILD/core.profdata" $FILES > "$BUILD/coverage.json"
python3 "$FW/scripts/coverage_gate.py" "$BUILD/coverage.json" --line "$LINE_MIN" --branch "$BRANCH_MIN"
