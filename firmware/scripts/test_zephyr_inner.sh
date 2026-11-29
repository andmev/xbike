#!/bin/sh
# INSIDE the container (or CI): build and run every Zephyr-level test (L2, ztest) in
# firmware/app/tests/<suite>/ on native_sim/native/64. Optional argument: one suite name.
#
# native_sim/native/64 runs on both the arm64 container on the Mac and the x86-64 CI runner without
# 32-bit multilib. The ztest binary exits non-zero when a test fails. (Twister would also work with
# the testcase.yaml files, but needs Python packages the image does not carry; plain west build +
# run keeps the image unchanged.)
set -eu
BOARD=native_sim/native/64
cd /ncs
FAILED=""
for dir in xbike/app/tests/*/; do
  suite="$(basename "$dir")"
  # A Zephyr suite has a testcase.yaml; tests/host/ is plain host CMake (test_app_host.sh).
  [ -f "$dir/CMakeLists.txt" ] && [ -f "$dir/testcase.yaml" ] || continue
  [ $# -gt 0 ] && [ "$1" != "$suite" ] && continue
  echo "=== $suite ($BOARD)"
  west build --no-sysbuild -b "$BOARD" -d "build/tests/$suite" "$dir"
  log="build/tests/$suite/run.log"
  if timeout 600 ./"build/tests/$suite/zephyr/zephyr.exe" 2>&1 | tee "$log" && grep -q "PROJECT EXECUTION SUCCESSFUL" "$log"; then
    echo "=== $suite: PASS"
  else
    echo "=== $suite: FAIL"; FAILED="$FAILED $suite"
  fi
done
[ -z "$FAILED" ] || { echo "failed suites:$FAILED" >&2; exit 1; }
