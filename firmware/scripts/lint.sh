#!/bin/sh
# Static analysis of the hardware-free core and the Zephyr-free app helpers: clang-tidy (firmware/.clang-tidy)
# and cppcheck. Zero-findings policy: any finding fails. False positives are suppressed at the line with a
# reason (NOLINTNEXTLINE(...) for clang-tidy, cppcheck-suppress for cppcheck).
# From macOS:   firmware/scripts/lint.sh            (runs itself inside the container)
# In CI/Linux:  sh firmware/scripts/lint.sh --inner (needs clang-tidy-18, cppcheck, cmake, ninja, clang)
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/lint.sh --inner
fi
tool() { if command -v "$1-18" >/dev/null 2>&1; then echo "$1-18"; else echo "$1"; fi; }
TIDY="$(tool clang-tidy)"
JOBS="$(nproc 2>/dev/null || echo 2)"
OUT="$FW/core/build/lint"
rm -rf "$OUT"
mkdir -p "$OUT"

# compile_commands.json for both host test builds (the analysis sees exactly the flags the tests use).
CC=clang CXX=clang++ cmake -S "$FW/core" -B "$OUT/core" -G Ninja -DXBIKE_CORE_HOST_TESTS=ON \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
CC=clang CXX=clang++ cmake -S "$FW/app/tests/host" -B "$OUT/app" -G Ninja \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
# power_table.h etc. are checked in under core/gen; nothing needs building first.

CORE_SRC="$(find "$FW/core/src" -name '*.cpp' | sort)"
APP_SRC="$FW/app/src/adapters/ble/ble_logic.cpp $FW/app/src/adapters/ble/diagnostics.cpp \
$FW/app/src/adapters/reed/pullup_policy.cpp"
# Header-only app helpers are analysed through the host test files that include them.
APP_TESTS="$(find "$FW/app/tests/host" -maxdepth 1 -name 'test_*.cpp' | sort)"

status=0
echo "== clang-tidy ($TIDY) =="
# Findings count only in the code under analysis; the host test files are carriers for the header-only
# app helpers, and what clang-tidy says about the tests themselves is not part of the policy.
PRODUCT='/firmware/(core/(src|include)|app/src)/'
run_tidy() {  # $1 = build dir, rest = files
  db="$1"; shift
  log="$OUT/tidy.$(basename "$db").log"
  # clang-tidy exits non-zero for findings in the carriers too, so the exit status is not used.
  printf '%s\n' "$@" | xargs -P "$JOBS" -n 1 "$TIDY" -p "$db" --quiet --config-file="$FW/.clang-tidy" \
    > "$log" 2>&1 || true
  if grep -E 'warning:|error:' "$log" | grep -E "$PRODUCT" | sort -u | grep .; then status=1; fi
  # A file that could not be analysed at all is a failure, wherever it is.
  if grep -E 'error: .*(file not found|unknown argument|clang-diagnostic-error)' "$log"; then status=1; fi
}
# shellcheck disable=SC2086
run_tidy "$OUT/core" $CORE_SRC
# shellcheck disable=SC2086
run_tidy "$OUT/app" $APP_SRC $APP_TESTS

echo "== cppcheck =="
# shellcheck disable=SC2086
cppcheck --std=c++17 --language=c++ --enable=warning,performance,portability --inline-suppr \
  --error-exitcode=1 --quiet -j "$JOBS" \
  -I "$FW/core/include" -I "$FW/core/gen" -I "$FW/core/src" \
  -I "$FW/app/src/adapters" -I "$FW/app/src/adapters/ble" -I "$FW/app/src/adapters/watchdog" \
  --suppress=missingIncludeSystem \
  $CORE_SRC $APP_SRC \
  "$FW/app/src/adapters/pulse_probe_math.h" "$FW/app/src/adapters/pulse_probe_replay.h" \
  "$FW/app/src/adapters/usb/touch_logic.h" "$FW/app/src/adapters/watchdog/reset_logic.h" \
  "$FW/app/src/adapters/display/frame_convert.h" || status=1

if [ "$status" -ne 0 ]; then
  echo "FAIL: static analysis findings (see above; logs in $OUT)" >&2
  exit 1
fi
echo "lint: clean"
