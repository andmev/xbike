#!/bin/sh
# INSIDE the container: build one configuration + variant, check the UF2, print flash/RAM use, copy
# results to firmware/out/<config>-<variant>.{uf2,dts}.
# Usage: build_inner.sh <ble_only|full> [debug|release|bench|probe|demo|batdemo] [extra west build args]   (variant: release)
set -eu
CFG="${1:?usage: build_inner.sh <ble_only|full> [debug|release|bench|probe|demo|batdemo] [west args]}"; shift
VARIANT=release
case "${1:-}" in debug|release|bench|probe|demo|batdemo) VARIANT="$1"; shift ;; esac
[ -f "/ncs/xbike/app/$CFG.conf" ] || { echo "unknown configuration: $CFG" >&2; exit 1; }
NAME="$CFG-$VARIANT"
# bench = debug + bench.conf (a scripted fake reed and the grips; see app/bench.conf).
# probe = bench with the grip pulse-board probe on D6/D7 instead of the grips (app/probe.conf).
CONFS="$CFG.conf;$VARIANT.conf"
[ "$VARIANT" = bench ] && CONFS="$CFG.conf;debug.conf;bench.conf"
[ "$VARIANT" = probe ] && CONFS="$CFG.conf;debug.conf;bench.conf;probe.conf"
# demo = bench with a fake grip hold every 15 s and a 5 s cooldown: shows the celebration with nothing wired (app/demo.conf).
[ "$VARIANT" = demo ] && CONFS="$CFG.conf;debug.conf;bench.conf;demo.conf"
# batdemo = debug plus a fake battery drop of 100 mV per minute: shows the battery warning, LOW BATTERY and the shutdown
# without draining the cell (app/batdemo.conf). Never on a bike.
[ "$VARIANT" = batdemo ] && CONFS="$CFG.conf;debug.conf;batdemo.conf"
cd /ncs
# XBIKE_FW_VERSION (environment) sets the version the firmware reports (read by app/CMakeLists.txt);
# the release workflow passes the tag.
west build -b xiao_ble -d "build/$NAME" --sysbuild xbike/app "$@" -- -DEXTRA_CONF_FILE="$CONFS"
OUT="build/$NAME/app/zephyr"
python3 /repo/tools/fw/check_uf2.py "$OUT/zephyr.uf2"
python3 /ncs/xbike/scripts/size_report.py "$OUT/zephyr.elf" "$NAME"
mkdir -p xbike/out
cp "$OUT/zephyr.uf2" "xbike/out/$NAME.uf2"
cp "$OUT/zephyr.dts" "xbike/out/$NAME.dts"
