#!/bin/sh
# Run a command inside the firmware container (Apple Container). Nothing is installed on macOS.
#   dev.sh                     interactive shell
#   dev.sh <cmd> [args...]     run one command in /ncs/xbike (= this repo's firmware/)
#   dev.sh --no-ncs <cmd>      same without the SDK volume, in /repo (= repo root): core tests, pytest
# The west workspace (Nordic SDK, modules, ccache, build dirs) lives in the volume "xbike-ncs".
# The volume is a disk: only ONE container may mount it at a time. --no-ncs runs can be parallel.
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${XBIKE_FW_IMAGE:-xbike-fw:2}"
VOLUME="${XBIKE_FW_VOLUME:-xbike-ncs}"
command -v container >/dev/null || { echo "Apple Container is required: brew install container" >&2; exit 1; }
container image inspect "$IMAGE" >/dev/null 2>&1 || container build -t "$IMAGE" -f "$FW/container/Containerfile" "$FW/container"
container volume inspect "$VOLUME" >/dev/null 2>&1 || container volume create "$VOLUME" >/dev/null
REPO="$(cd "$FW/.." && pwd)"
TTY=""; [ -t 0 ] && TTY="-it"
ENVV=""; [ -n "${XBIKE_FW_VERSION:-}" ] && ENVV="-e XBIKE_FW_VERSION=$XBIKE_FW_VERSION"
if [ "${1:-}" = "--no-ncs" ]; then
  shift; [ $# -eq 0 ] && set -- bash
  exec container run --rm $TTY $ENVV --cpus "${XBIKE_FW_CPUS:-2}" --memory "${XBIKE_FW_MEM:-2g}" \
    -v "$REPO:/repo" -w /repo "$IMAGE" "$@"
fi
container volume inspect "$VOLUME" >/dev/null 2>&1 || container volume create "$VOLUME" >/dev/null
[ $# -eq 0 ] && set -- bash
exec container run --rm $TTY $ENVV --cpus "${XBIKE_FW_CPUS:-6}" --memory "${XBIKE_FW_MEM:-8g}" \
  -v "$VOLUME:/ncs" -v "$FW:/ncs/xbike" -v "$REPO:/repo" -w /ncs/xbike "$IMAGE" "$@"
