#!/bin/sh
# Flash a .uf2 to the XIAO nRF52840 by copying it onto the bootloader volume.
# The safety check always runs first; there is no way to skip it.
# XBIKE_UF2_VOLUME overrides the volume directory (used by tests).
set -eu

if [ $# -ne 1 ]; then
  echo "usage: flash.sh <file.uf2>" >&2
  exit 2
fi
file=$1
here=$(cd "$(dirname "$0")" && pwd)
checker="$here/../../tools/fw/check_uf2.py"

/usr/bin/python3 "$checker" "$file" || { echo "flash.sh: refusing to flash $file" >&2; exit 1; }

vol=${XBIKE_UF2_VOLUME:-}
if [ -z "$vol" ]; then
  for v in /Volumes/XIAO-SENSE /Volumes/XIAO-BOOT; do
    [ -d "$v" ] && { vol=$v; break; }
  done
fi
if [ -z "$vol" ]; then
  for v in /Volumes/*; do
    [ -f "$v/INFO_UF2.TXT" ] && { vol=$v; break; }
  done
fi
if [ -z "$vol" ] || [ ! -d "$vol" ]; then
  echo "No bootloader volume found. Double-press RESET on the board, wait for the XIAO-SENSE drive, run again." >&2
  exit 1
fi

cp "$file" "$vol/"
echo "Copied $(basename "$file") to $vol. The board reboots by itself."
