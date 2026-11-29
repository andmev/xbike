#!/bin/sh
# Runs on macOS with no extra tools: flash.sh refuses a bad file, copies a good one.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
flash="$here/../../../firmware/scripts/flash.sh"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/vol"

# Build a one-block UF2 at the given address with /usr/bin/python3.
mk() {
  /usr/bin/python3 - "$1" "$2" <<'PY'
import struct, sys
addr = int(sys.argv[1], 16)
b = struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, addr, 256, 0, 1, 0xADA52840)
open(sys.argv[2], "wb").write(b + bytes(476) + struct.pack("<I", 0x0AB16F30))
PY
}
mk 0xF4000 "$tmp/bad.uf2"
mk 0x27000 "$tmp/good.uf2"

export XBIKE_UF2_VOLUME="$tmp/vol"
if sh "$flash" "$tmp/bad.uf2" >/dev/null 2>&1; then echo "FAIL: bad file accepted"; exit 1; fi
[ -z "$(ls "$tmp/vol")" ] || { echo "FAIL: bad file copied"; exit 1; }
sh "$flash" "$tmp/good.uf2" >/dev/null
[ -f "$tmp/vol/good.uf2" ] || { echo "FAIL: good file not copied"; exit 1; }
echo "test_flash.sh: OK"
