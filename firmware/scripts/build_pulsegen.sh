#!/bin/sh
# Build the pulse generator firmware inside the container (from macOS); result: firmware/out/pulsegen.uf2.
# Usage: build_pulsegen.sh [extra west args]   (use XBIKE_FW_VOLUME=<volume> if the default volume is busy)
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
"$FW/scripts/dev.sh" sh -c '
set -eu
[ -d /ncs/.west ] || sh /ncs/xbike/scripts/ws_init.sh
cd /ncs
west build -b xiao_ble -d build/pulsegen --sysbuild xbike/pulsegen "$@"
UF2=$(find build/pulsegen -name zephyr.uf2 -path "*pulsegen/zephyr/*" | head -n 1)
[ -n "$UF2" ] || UF2=build/pulsegen/pulsegen/zephyr/zephyr.uf2
python3 /repo/tools/fw/check_uf2.py "$UF2"
mkdir -p xbike/out
cp "$UF2" xbike/out/pulsegen.uf2
ls -l xbike/out/pulsegen.uf2
' sh "$@"
echo "firmware/out/pulsegen.uf2"
