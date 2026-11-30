#!/bin/sh
# Host unit tests of the Zephyr-free adapter logic (firmware/app/tests/host): clang, ASan + UBSan, and the
# same coverage gate as the core over the app sources they cover (firmware/app/src).
# From macOS:   firmware/scripts/test_app_host.sh        (runs itself inside the container)
# In CI/Linux:  sh firmware/scripts/test_app_host.sh --inner
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/test_app_host.sh --inner
fi
SRC="$FW/app/tests/host"
BUILD="$SRC/build"
LINE_MIN="${XBIKE_LINE_MIN:-95}"
BRANCH_MIN="${XBIKE_BRANCH_MIN:-90}"
tool() { if command -v "$1-18" >/dev/null 2>&1; then echo "$1-18"; else echo "$1"; fi; }
PROFDATA="$(tool llvm-profdata)"; COV="$(tool llvm-cov)"
COVFLAGS="-fprofile-instr-generate -fcoverage-mapping"

rm -rf "$BUILD"
CC=clang CXX=clang++ cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="$COVFLAGS" -DCMAKE_EXE_LINKER_FLAGS="$COVFLAGS"
cmake --build "$BUILD"
LLVM_PROFILE_FILE="$BUILD/app-%p.profraw" ctest --test-dir "$BUILD" --output-on-failure

"$PROFDATA" merge -sparse "$BUILD"/app-*.profraw -o "$BUILD/app.profdata"
BIN="$BUILD/xbike_app_host_tests"
# The app files the host tests compile or include (the core's reed chain is gated by test_core.sh).
FILES="$(find "$FW/app/src" -type f \( -name '*.cpp' -o -name '*.h' \) | sort)"
# shellcheck disable=SC2086
"$COV" report "$BIN" -instr-profile="$BUILD/app.profdata" $FILES
# shellcheck disable=SC2086
"$COV" export -summary-only "$BIN" -instr-profile="$BUILD/app.profdata" $FILES > "$BUILD/coverage.json"
python3 "$FW/scripts/coverage_gate.py" "$BUILD/coverage.json" --line "$LINE_MIN" --branch "$BRANCH_MIN"

# llvm-cov silently leaves out a file the tests never compile, so a new Zephyr-free file without a host
# test would not lower the totals. Every file the no-Zephyr checks declare must be in the report, except
# these, which hold no code (declarations, plain structs, an interface whose defaults are empty):
NO_CODE="adapters/ble/diagnostics.h adapters/display/display_stats.h adapters/display/display_device.h"
missing=0
for f in $(sh "$FW/scripts/zephyr_free_files.sh"); do
  rel="${f#"$FW/app/src/"}"
  case " $NO_CODE " in *" $rel "*) continue ;; esac
  if ! grep -q "\"filename\":\"$f\"" "$BUILD/coverage.json"; then
    echo "FAIL: $rel is Zephyr-free but no host test covers it (not in the coverage report)" >&2
    missing=1
  fi
done
[ "$missing" -eq 0 ] || exit 1
echo "coverage: every Zephyr-free app file is in the report"
