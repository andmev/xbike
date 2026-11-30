#!/bin/sh
# libFuzzer over the core (firmware/core/fuzz): builds every target with clang
# -fsanitize=fuzzer,address,undefined and runs each for SECONDS (default 60), in parallel.
# Fails on any crash, sanitizer report, invariant violation or timeout; the input that caused it is
# kept under firmware/core/build/fuzz/artifacts/. Reproduce: <target> <artifact>.
# From macOS:   firmware/scripts/fuzz.sh [SECONDS] [TARGET...]       (runs itself inside the container)
# In CI/Linux:  sh firmware/scripts/fuzz.sh --inner [SECONDS] [TARGET...]
# XBIKE_FUZZ_COVERAGE=1 also replays each target's corpus through a coverage build and prints the line and
# branch coverage it reaches in the core (and the store codec for fuzz_journal).
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec env XBIKE_FW_CPUS="${XBIKE_FW_CPUS:-4}" XBIKE_FW_MEM="${XBIKE_FW_MEM:-4g}" \
    "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/fuzz.sh --inner "$@"
fi
shift
SECONDS_PER_TARGET="${1:-60}"
[ $# -gt 0 ] && shift
TARGETS="${*:-fuzz_reed fuzz_ui fuzz_coast fuzz_journal fuzz_app_core fuzz_grip}"
CORE="$FW/core"
BUILD="$CORE/build/fuzz"
JOBS="${XBIKE_FUZZ_JOBS:-$(nproc 2>/dev/null || echo 2)}"

CC=clang CXX=clang++ cmake -S "$CORE" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DXBIKE_CORE_FUZZ=ON >/dev/null
# shellcheck disable=SC2086
cmake --build "$BUILD" --target $TARGETS
mkdir -p "$BUILD/artifacts" "$BUILD/logs"

run_one() {
  t="$1"
  seeds="$CORE/fuzz/corpus/$t"
  work="$BUILD/corpus/$t"
  mkdir -p "$work"
  # The committed seeds are read but never written; new inputs go to the working corpus.
  "$BUILD/fuzz/$t" -max_total_time="$SECONDS_PER_TARGET" -timeout=10 -rss_limit_mb=2048 -max_len=4096 \
    -print_final_stats=1 -artifact_prefix="$BUILD/artifacts/$t-" "$work" "$seeds" \
    > "$BUILD/logs/$t.log" 2>&1
}

running=0
for t in $TARGETS; do
  ( if run_one "$t"; then echo ok > "$BUILD/logs/$t.status"; else echo FAIL > "$BUILD/logs/$t.status"; fi ) &

  running=$((running + 1))
  if [ "$running" -ge "$JOBS" ]; then
    wait
    running=0
  fi
done
wait

status=0
printf '%-16s %-6s %14s %10s %8s\n' target result executions exec/s corpus
for t in $TARGETS; do
  res="$(cat "$BUILD/logs/$t.status")"
  execs="$(sed -n 's/^stat::number_of_executed_units: *//p' "$BUILD/logs/$t.log" | tail -1)"
  rate="$(sed -n 's/^stat::average_exec_per_sec: *//p' "$BUILD/logs/$t.log" | tail -1)"
  corpus="$(find "$BUILD/corpus/$t" -type f | wc -l | tr -d ' ')"
  printf '%-16s %-6s %14s %10s %8s\n' "$t" "$res" "${execs:-?}" "${rate:-?}" "$corpus"
  if [ "$res" != ok ]; then
    status=1
    echo "---- $t ----" >&2
    grep -E 'INVARIANT|ERROR|SUMMARY|runtime error|Test unit written|after op' "$BUILD/logs/$t.log" | head -20 >&2
  fi
done

if [ "${XBIKE_FUZZ_COVERAGE:-0}" = 1 ]; then
  tool() { if command -v "$1-18" >/dev/null 2>&1; then echo "$1-18"; else echo "$1"; fi; }
  COVB="$CORE/build/fuzz-cov"
  CC=clang CXX=clang++ cmake -S "$CORE" -B "$COVB" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DXBIKE_CORE_FUZZ=ON \
    -DCMAKE_CXX_FLAGS="-fprofile-instr-generate -fcoverage-mapping" >/dev/null
  # shellcheck disable=SC2086
  cmake --build "$COVB" --target $TARGETS >/dev/null
  FILES="$(find "$CORE/src" -type f \( -name '*.cpp' -o -name '*.h' \) | sort) $FW/app/src/adapters/store/store_codec.cpp"
  printf '\n%-16s %10s %10s   (coverage of the core reached by the corpus)\n' target lines branches
  for t in $TARGETS; do
    rm -f "$COVB"/"$t"-*.profraw
    LLVM_PROFILE_FILE="$COVB/$t-%p.profraw" "$COVB/fuzz/$t" -runs=0 "$BUILD/corpus/$t" "$CORE/fuzz/corpus/$t" \
      > "$BUILD/logs/$t.cov.log" 2>&1 || true
    "$(tool llvm-profdata)" merge -sparse "$COVB"/"$t"-*.profraw -o "$COVB/$t.profdata"
    # shellcheck disable=SC2086
    total="$("$(tool llvm-cov)" report "$COVB/fuzz/$t" -instr-profile="$COVB/$t.profdata" $FILES 2>/dev/null | grep '^TOTAL')"
    # TOTAL regions missed cover% functions missed exec% lines missed cover% branches missed cover%
    printf '%-16s %10s %10s\n' "$t" "$(echo "$total" | awk '{print $10}')" "$(echo "$total" | awk '{print $13}')"
  done
fi
exit "$status"
