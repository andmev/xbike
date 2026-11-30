#!/bin/sh
# Host-side performance baseline (docs/perf-ledger.md): builds the perf harness of
# firmware/app/tests/host/perf (the real core, frame conversion and replayed sessions; -O2, no
# sanitizers) and prints its JSON summary and table. No hardware, no SDK.
# From macOS:   firmware/scripts/perf_host.sh [--repeats N] [--iterations N] [--json FILE] [--tx-overhead-us X]
#               (runs itself inside the container: dev.sh --no-ncs)
# In CI/Linux:  sh firmware/scripts/perf_host.sh --inner [options]
# --json paths are inside the container: /repo/... is the repository root.
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
if [ "${1:-}" != "--inner" ]; then
  exec "$FW/scripts/dev.sh" --no-ncs sh /repo/firmware/scripts/perf_host.sh --inner "$@"
fi
shift
SRC="$FW/app/tests/host"
BUILD="$FW/build/perf_host"  # gitignored (build/)
CC=clang CXX=clang++ cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD" --target xbike_perf_host >/dev/null
"$BUILD/xbike_perf_host" "$@"
