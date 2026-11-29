#!/bin/sh
# The core must stay hardware-free: no Zephyr headers in include/ or src/.
dir="${1:-$(cd "$(dirname "$0")/.." && pwd)}"
if grep -rnE '<zephyr/|#[[:space:]]*include[[:space:]]*<zephyr' "$dir/include" "$dir/src"; then
  echo "FAIL: zephyr include found in core" >&2
  exit 1
fi
echo "ok: no zephyr includes in core"
