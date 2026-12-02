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
export XBIKE_READY_WAIT=0 XBIKE_COPY_RETRY_DELAY=1   # the test volume has no INFO_UF2.TXT; keep retries quick
if sh "$flash" "$tmp/bad.uf2" >/dev/null 2>&1; then echo "FAIL: bad file accepted"; exit 1; fi
[ -z "$(ls "$tmp/vol")" ] || { echo "FAIL: bad file copied"; exit 1; }
sh "$flash" "$tmp/good.uf2" >/dev/null
[ -f "$tmp/vol/good.uf2" ] || { echo "FAIL: good file not copied"; exit 1; }

# --- the first copy fails (drive not ready yet), a retry works --------------------------------------
rm -f "$tmp/vol/good.uf2"
chmod 555 "$tmp/vol"
( sleep 1; chmod 755 "$tmp/vol" ) &
sh "$flash" "$tmp/good.uf2" >"$tmp/outr" 2>&1 || { chmod 755 "$tmp/vol"; cat "$tmp/outr"; echo "FAIL: retry did not flash"; exit 1; }
wait
grep -q "attempt 1 of 3" "$tmp/outr" || { echo "FAIL: no retry message"; exit 1; }
[ -f "$tmp/vol/good.uf2" ] || { echo "FAIL: file not copied after the retry"; exit 1; }
# a copy that never works fails after 3 attempts
rm -f "$tmp/vol/good.uf2"
chmod 555 "$tmp/vol"
if sh "$flash" "$tmp/good.uf2" >"$tmp/outf" 2>&1; then chmod 755 "$tmp/vol"; echo "FAIL: copy into a read-only volume accepted"; exit 1; fi
chmod 755 "$tmp/vol"
grep -q "failed 3 times" "$tmp/outf" || { echo "FAIL: no 3-attempt failure message"; exit 1; }

# --- no volume yet: touch, wait, copy --------------------------------------------------------------
late="$tmp/late"          # the "volume" that appears only after the touch
export XBIKE_UF2_VOLUME="$late"
fakeport="$tmp/usbmodem1"; : > "$fakeport"
cat > "$tmp/touch_ok.sh" <<SH
#!/bin/sh
echo "\$1" > "$tmp/touched"
( sleep 1; mkdir "$late" ) &
SH
cat > "$tmp/touch_fail.sh" <<'SH'
#!/bin/sh
exit 1
SH
export XBIKE_TOUCH_PORTS="$fakeport"

XBIKE_TOUCH_CMD="sh $tmp/touch_ok.sh" sh "$flash" "$tmp/good.uf2" >"$tmp/out1" 2>&1 \
  || { cat "$tmp/out1"; echo "FAIL: touch path did not flash"; exit 1; }
[ "$(cat "$tmp/touched")" = "$fakeport" ] || { echo "FAIL: wrong port touched"; exit 1; }
[ -f "$late/good.uf2" ] || { echo "FAIL: file not copied after the touch"; exit 1; }
grep -q "1200 baud touch" "$tmp/out1" && grep -q "drive appeared" "$tmp/out1" || { echo "FAIL: touch messages"; exit 1; }
rm -rf "$late" "$tmp/touched"

# a bad file is refused before any touch
if XBIKE_TOUCH_CMD="sh $tmp/touch_ok.sh" sh "$flash" "$tmp/bad.uf2" >/dev/null 2>&1; then
  echo "FAIL: bad file accepted on the touch path"; exit 1; fi
[ ! -e "$tmp/touched" ] || { echo "FAIL: touched the board for a bad file"; exit 1; }

# two ports: nothing is touched, the hint says RESET twice
fakeport2="$tmp/usbmodem2"; : > "$fakeport2"
if XBIKE_TOUCH_PORTS="$fakeport $fakeport2" XBIKE_TOUCH_CMD="sh $tmp/touch_ok.sh" \
   sh "$flash" "$tmp/good.uf2" >"$tmp/out2" 2>&1; then echo "FAIL: ambiguous ports accepted"; exit 1; fi
[ ! -e "$tmp/touched" ] || { echo "FAIL: touched with two ports"; exit 1; }
grep -q "RESET twice" "$tmp/out2" || { echo "FAIL: no double-RESET hint"; exit 1; }

# no port, no volume: fails at once with the hint; with --wait it waits for the volume
rm -f "$fakeport" "$fakeport2"
if sh "$flash" "$tmp/good.uf2" >"$tmp/out3" 2>&1; then echo "FAIL: flashed with no volume"; exit 1; fi
grep -q "like a mouse double-click" "$tmp/out3" || { echo "FAIL: no mouse double-click hint"; exit 1; }
( sleep 1; mkdir "$late" ) &
sh "$flash" --wait 5 "$tmp/good.uf2" >"$tmp/out4" 2>&1 || { cat "$tmp/out4"; echo "FAIL: --wait did not flash"; exit 1; }
[ -f "$late/good.uf2" ] || { echo "FAIL: --wait: file not copied"; exit 1; }
rm -rf "$late"
if sh "$flash" --wait 1 "$tmp/good.uf2" >/dev/null 2>&1; then echo "FAIL: --wait timeout accepted"; exit 1; fi
if sh "$flash" --wait x "$tmp/good.uf2" >/dev/null 2>&1; then echo "FAIL: bad --wait accepted"; exit 1; fi

# the real touch helper: sends 1200 baud to a pseudo terminal and exits 0; fails on a missing port
/usr/bin/python3 - "$here/../usb_touch.py" <<'PY'
import os, pty, subprocess, sys, termios
m, s = pty.openpty()
port = os.ttyname(s)
rc = subprocess.call(["/usr/bin/python3", sys.argv[1], port])
assert rc == 0, rc
assert subprocess.call(["/usr/bin/python3", sys.argv[1], "/nonexistent"], stderr=subprocess.DEVNULL) == 1
PY
echo "test_flash.sh: OK"
