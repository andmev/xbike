#!/bin/sh
# Zephyr-level tests (L2, ztest on native_sim) from macOS: runs test_zephyr_inner.sh in the
# container with the SDK volume. Extra arguments go to Twister.
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
"$FW/scripts/dev.sh" sh -c '[ -d /ncs/.west ] || sh /ncs/xbike/scripts/ws_init.sh; sh /ncs/xbike/scripts/test_zephyr_inner.sh "$@"' sh "$@"
