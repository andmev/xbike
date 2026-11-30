#!/bin/sh
# Static analysis of the hardware-free core and the Zephyr-free app helpers: clang-tidy (firmware/.clang-tidy)
# and cppcheck. Zero-findings policy: any finding fails. False positives are suppressed at the line with a
# reason (NOLINTNEXTLINE(...) for clang-tidy, cppcheck-suppress for cppcheck).
# It also fails when a tool is missing, crashes, or cannot analyse a file: "clean" means every file was
# analysed. tools/fw/tests/test_lint.py plants findings and breakages in a copy and expects failures.
# From macOS:   firmware/scripts/lint.sh            (runs itself inside the container)
# In CI/Linux:  sh firmware/scripts/lint.sh --inner (needs clang-tidy-18, cppcheck, cmake, ninja, clang)
# XBIKE_LINT_CORE_FILES="a.cpp b.cpp" restricts the run to those core files and skips the app part (tests).
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/lint.sh --inner
fi
tool() { if command -v "$1-18" >/dev/null 2>&1; then echo "$1-18"; else echo "$1"; fi; }
TIDY="$(tool clang-tidy)"
for t in "$TIDY" cppcheck cmake ninja clang++; do
  command -v "$t" >/dev/null 2>&1 || { echo "FAIL: $t not found" >&2; exit 1; }
done
JOBS="$(nproc 2>/dev/null || echo 2)"
OUT="$FW/core/build/lint"
rm -rf "$OUT"
mkdir -p "$OUT/status"

# compile_commands.json for both host test builds (the analysis sees exactly the flags the tests use).
CC=clang CXX=clang++ cmake -S "$FW/core" -B "$OUT/core" -G Ninja -DXBIKE_CORE_HOST_TESTS=ON \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
CC=clang CXX=clang++ cmake -S "$FW/app/tests/host" -B "$OUT/app" -G Ninja \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null

if [ -n "${XBIKE_LINT_CORE_FILES:-}" ]; then
  CORE_SRC=""
  for f in $XBIKE_LINT_CORE_FILES; do CORE_SRC="$CORE_SRC $FW/core/src/$f"; done
  APP_FREE=""
else
  CORE_SRC="$(find "$FW/core/src" -name '*.cpp' | sort)"
  # The Zephyr-free app files, as the no-Zephyr checks declare them.
  APP_FREE="$(sh "$FW/scripts/zephyr_free_files.sh")"
fi
APP_CPP="$(printf '%s\n' $APP_FREE | grep '\.cpp$' || true)"
APP_H="$(printf '%s\n' $APP_FREE | grep '\.h$' || true)"
# Header-only app helpers are analysed through the host test files that include them.
APP_TESTS=""
[ -n "$APP_FREE" ] && APP_TESTS="$(find "$FW/app/tests/host" -maxdepth 1 -name 'test_*.cpp' | sort)"

status=0
echo "== clang-tidy ($TIDY) =="
# Findings count only in the code under analysis; the host test files are carriers for the header-only
# app helpers, and what clang-tidy says about the tests themselves is not part of the policy.
PRODUCT='/firmware/(core/(src|include)|app/src)/'
# Signs that a file was not analysed (a crash, a missing file, a broken command line).
BROKEN='Stack dump|PLEASE submit a bug report|Segmentation fault|not found|No such file|unknown argument|Error while processing|clang-diagnostic-error|Error reading configuration|Assertion .* failed'
run_tidy() {  # $1 = build dir, rest = files
  db="$1"; shift
  [ $# -gt 0 ] || return 0
  log="$OUT/tidy.$(basename "$db").log"
  # Every file runs on its own; its exit code is kept. 0 clean, 1 findings; anything else is a failure.
  printf '%s\n' "$@" | xargs -P "$JOBS" -I{} sh -c \
    '"$0" -p "$1" --quiet --config-file="$2" "$3" > "$4/$(echo "$3" | tr / _).log" 2>&1; echo $? > "$4/$(echo "$3" | tr / _).rc"' \
    "$TIDY" "$db" "$FW/.clang-tidy" {} "$OUT/status"
  for f in "$@"; do
    key="$OUT/status/$(echo "$f" | tr / _)"
    cat "$key.log" >> "$log"
    rc="$(cat "$key.rc" 2>/dev/null || echo missing)"
    if [ "$rc" != 0 ] && [ "$rc" != 1 ]; then
      echo "FAIL: clang-tidy exit $rc on $f" >&2
      status=1
    fi
  done
  if grep -E 'warning:|error:' "$log" | grep -E "$PRODUCT" | sort -u | grep .; then status=1; fi
  if grep -E "$BROKEN" "$log"; then
    echo "FAIL: clang-tidy could not analyse every file" >&2
    status=1
  fi
}
# shellcheck disable=SC2086
run_tidy "$OUT/core" $CORE_SRC
# shellcheck disable=SC2086
run_tidy "$OUT/app" $APP_CPP $APP_TESTS

echo "== cppcheck =="
set +e
# shellcheck disable=SC2086
cppcheck --std=c++17 --language=c++ --enable=warning,performance,portability --inline-suppr \
  --error-exitcode=1 --quiet -j "$JOBS" \
  -I "$FW/core/include" -I "$FW/core/gen" -I "$FW/core/src" \
  -I "$FW/app/src/adapters" -I "$FW/app/src/adapters/ble" -I "$FW/app/src/adapters/watchdog" \
  --suppress=missingIncludeSystem \
  $CORE_SRC $APP_CPP $APP_H > "$OUT/cppcheck.log" 2>&1
rc=$?
set -e
cat "$OUT/cppcheck.log"
if [ "$rc" -ne 0 ] || grep -qE "$BROKEN|cppcheckError|internalAstError|syntaxError" "$OUT/cppcheck.log"; then
  echo "FAIL: cppcheck (exit $rc)" >&2
  status=1
fi

if [ "$status" -ne 0 ]; then
  echo "FAIL: static analysis findings (see above; logs in $OUT)" >&2
  exit 1
fi
echo "lint: clean"
