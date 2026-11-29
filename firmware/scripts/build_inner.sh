#!/bin/sh
# INSIDE the container: build one configuration + variant, check the UF2, print flash/RAM use, copy
# results to firmware/out/<config>-<variant>.{uf2,dts}.
# Usage: build_inner.sh <ble_only|full> [debug|release] [extra west build args]   (variant: release)
set -eu
CFG="${1:?usage: build_inner.sh <ble_only|full> [debug|release] [west args]}"; shift
VARIANT=release
case "${1:-}" in debug|release) VARIANT="$1"; shift ;; esac
[ -f "/ncs/xbike/app/$CFG.conf" ] || { echo "unknown configuration: $CFG" >&2; exit 1; }
NAME="$CFG-$VARIANT"
cd /ncs
# XBIKE_FW_VERSION (environment) sets the version the firmware reports (read by app/CMakeLists.txt);
# the release workflow passes the tag.
west build -b xiao_ble -d "build/$NAME" --sysbuild xbike/app "$@" -- -DEXTRA_CONF_FILE="$CFG.conf;$VARIANT.conf"
OUT="build/$NAME/app/zephyr"
python3 /repo/tools/fw/check_uf2.py "$OUT/zephyr.uf2"
python3 /ncs/xbike/scripts/size_report.py "$OUT/zephyr.elf" "$NAME"
mkdir -p xbike/out
cp "$OUT/zephyr.uf2" "xbike/out/$NAME.uf2"
cp "$OUT/zephyr.dts" "xbike/out/$NAME.dts"
