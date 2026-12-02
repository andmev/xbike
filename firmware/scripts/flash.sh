#!/bin/sh
# Flash a .uf2 to the XIAO nRF52840 by copying it onto the bootloader volume.
# The safety check always runs first; there is no way to skip it.
#
# usage: flash.sh [--wait SECONDS] [--port /dev/cu.usbmodemXXXX] <file.uf2>
#
# If no bootloader volume is mounted and exactly one /dev/cu.usbmodem* port exists, the script sends
# the 1200 baud "touch" to it (works only when the running firmware is one of OUR debug/bench builds)
# and waits up to 15 s for the volume. --wait N waits up to N seconds for the volume to appear in the
# other cases too (for example while you press RESET twice by hand).
#
# Test hooks: XBIKE_UF2_VOLUME overrides the volume directory; XBIKE_TOUCH_PORTS replaces the port
# glob; XBIKE_TOUCH_CMD replaces the touch command (called with the port as its only argument);
# XBIKE_READY_WAIT (default 5) is the number of seconds to wait for INFO_UF2.TXT to become readable;
# XBIKE_COPY_RETRY_DELAY (default 2) is the pause in seconds between the 3 copy attempts.
set -eu

usage() { echo "usage: flash.sh [--wait SECONDS] [--port PORT] <file.uf2>" >&2; exit 2; }

wait_s=0
port=
while [ $# -gt 0 ]; do
  case $1 in
    --wait) [ $# -ge 2 ] || usage; wait_s=$2; shift 2 ;;
    --port) [ $# -ge 2 ] || usage; port=$2; shift 2 ;;
    --*) usage ;;
    *) break ;;
  esac
done
[ $# -eq 1 ] || usage
case $wait_s in ''|*[!0-9]*) echo "flash.sh: --wait needs a whole number of seconds" >&2; exit 2 ;; esac
file=$1
here=$(cd "$(dirname "$0")" && pwd)
checker="$here/../../tools/fw/check_uf2.py"
toucher="$here/../../tools/fw/usb_touch.py"

/usr/bin/python3 "$checker" "$file" || { echo "flash.sh: refusing to flash $file" >&2; exit 1; }

find_volume() {
  if [ -n "${XBIKE_UF2_VOLUME:-}" ]; then
    [ -d "$XBIKE_UF2_VOLUME" ] && echo "$XBIKE_UF2_VOLUME"
    return 0
  fi
  for v in /Volumes/XIAO-SENSE /Volumes/XIAO-BOOT; do
    [ -d "$v" ] && { echo "$v"; return 0; }
  done
  for v in /Volumes/*; do
    [ -f "$v/INFO_UF2.TXT" ] && { echo "$v"; return 0; }
  done
  return 0
}

# Waits up to $1 seconds for the volume; prints it when it appears.
wait_volume() {
  i=0
  while :; do
    v=$(find_volume)
    [ -n "$v" ] && { echo "$v"; return 0; }
    [ "$i" -ge "$1" ] && return 1
    sleep 1
    i=$((i + 1))
  done
}

vol=$(find_volume)

if [ -z "$vol" ]; then
  if [ -z "$port" ]; then
    n=0
    for p in ${XBIKE_TOUCH_PORTS:-/dev/cu.usbmodem*}; do
      [ -e "$p" ] || continue
      n=$((n + 1))
      port=$p
    done
    if [ "$n" -gt 1 ]; then
      echo "flash.sh: $n /dev/cu.usbmodem* ports found; not touching any of them (one could be another board)." >&2
      echo "          Run again with --port /dev/cu.usbmodemXXXX, or press RESET twice quickly." >&2
      port=
    elif [ "$n" -eq 0 ]; then
      port=
    fi
  fi
  if [ -n "$port" ]; then
    echo "No bootloader volume. Sending the 1200 baud touch to $port ..."
    echo "(works only if the board runs one of our debug/bench builds; the factory firmware ignores it)"
    if ${XBIKE_TOUCH_CMD:-/usr/bin/python3 "$toucher"} "$port"; then
      t=$wait_s
      [ "$t" -lt 15 ] && t=15
      echo "Touched. Waiting up to ${t} s for the bootloader drive ..."
      if vol=$(wait_volume "$t"); then
        echo "The bootloader drive appeared: $vol"
      else
        vol=
      fi
    else
      echo "flash.sh: could not open $port." >&2
    fi
  elif [ "$wait_s" -gt 0 ]; then
    echo "No bootloader volume. Waiting up to ${wait_s} s: press RESET twice quickly, like a mouse double-click."
    vol=$(wait_volume "$wait_s") || vol=
  fi
fi

if [ -z "$vol" ] || [ ! -d "$vol" ]; then
  echo "No bootloader volume found." >&2
  echo "Press RESET twice quickly, like a mouse double-click; the XIAO-SENSE drive should appear. Then run again" >&2
  echo "(or run with --wait 30 and press RESET meanwhile)." >&2
  exit 1
fi

# The volume can show up in /Volumes before the drive answers (seen on 2026-12-02: the first cp right after
# the mount failed, a retry a few seconds later worked). Wait up to ready_s seconds until INFO_UF2.TXT can be
# read; if it never can (a test volume has none), carry on and let the copy retries decide.
ready_s=${XBIKE_READY_WAIT:-5}
i=0
while [ ! -r "$vol/INFO_UF2.TXT" ] && [ "$i" -lt "$ready_s" ]; do
  sleep 1
  i=$((i + 1))
done

# -X: no extended attributes. A plain cp sends macOS metadata after the data; the board reboots as soon as
# the last UF2 block lands, and the copy that was seen on 2026-12-02 broke off and left an image that did not start.
cp_flags=
[ "$(uname)" = Darwin ] && cp_flags=-X  # GNU cp has no -X
attempt=1
until cp $cp_flags "$file" "$vol/"; do
  if [ "$attempt" -ge 3 ]; then
    echo "flash.sh: the copy failed 3 times; press RESET twice and run again." >&2
    exit 1
  fi
  echo "flash.sh: the copy failed (attempt $attempt of 3); trying again in ${XBIKE_COPY_RETRY_DELAY:-2} s ..." >&2
  sleep "${XBIKE_COPY_RETRY_DELAY:-2}"
  attempt=$((attempt + 1))
done
echo "Copied $(basename "$file") to $vol. The board reboots by itself."
