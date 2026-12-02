#!/bin/sh
# Build the firmware inside the container (from macOS).
#   build.sh <ble_only|full> [debug|release|bench|probe|demo|batdemo] [extra west args, e.g. -p]     (variant default: release)
# The build tree stays in the SDK volume; the checked UF2 lands in firmware/out/<config>-<variant>.uf2.
set -eu
: "${1:?usage: build.sh <ble_only|full> [debug|release|bench|probe|demo|batdemo] [-p]}"
CFG="$1"; VARIANT=release
case "${2:-}" in debug|release|bench|probe|demo|batdemo) VARIANT="$2" ;; esac
FW="$(cd "$(dirname "$0")/.." && pwd)"
"$FW/scripts/dev.sh" sh -c '[ -d /ncs/.west ] || sh /ncs/xbike/scripts/ws_init.sh; sh /ncs/xbike/scripts/build_inner.sh "$@"' sh "$@"
echo "firmware/out/$CFG-$VARIANT.uf2"
