#!/bin/sh
# Accuracy of the coast estimator at more pulses per crank revolution (docs/coast-accuracy.md).
# From macOS (nothing installed):
#   firmware/scripts/dev.sh --no-ncs sh firmware/core/test/tools/coast_ppr_study.sh
# Makes pulse trains from the recorded coasts with tools/fw/gen_golden.py into a temporary
# directory (never into test/data), builds the host tests in their own build directory and runs
# only the accuracy study: first on the committed 1-pulse set, then on each generated set.
# Tables go to stdout, per-record CSVs to firmware/core/build/coast_accuracy.csv (1 pulse) and
# firmware/core/build/coast_study/coast_accuracy_ppr<N>.csv. PPRS="2 4 8" by default.
set -eu
REPO="$(cd "$(dirname "$0")/../../../.." && pwd)"
CORE="$REPO/firmware/core"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="$CORE/build/coast_study"
mkdir -p "$OUT"
CC=clang CXX=clang++ cmake -S "$CORE" -B "$TMP/build" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DXBIKE_CORE_HOST_TESTS=ON >/dev/null
cmake --build "$TMP/build" >/dev/null
LLVM_PROFILE_FILE="$TMP/study.profraw" "$TMP/build/xbike_core_tests" -tc="coast: accuracy study*"
for n in ${PPRS:-2 4 8}; do
  python3 "$REPO/tools/fw/gen_golden.py" --pulses-per-rev "$n" --out "$TMP/ppr$n"
  XBIKE_COAST_DIR="$TMP/ppr$n/coast" XBIKE_COAST_PPR="$n" \
    XBIKE_COAST_OUT="$OUT/coast_accuracy_ppr$n.csv" LLVM_PROFILE_FILE="$TMP/study.profraw" \
    "$TMP/build/xbike_core_tests" -tc="coast: accuracy study*"
done
