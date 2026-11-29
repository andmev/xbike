#!/bin/sh
# Core host tests from macOS: runs test_core.sh inside the firmware container. Nothing is installed.
set -eu
exec "$(dirname "$0")/dev.sh" --no-ncs sh /repo/firmware/scripts/test_core.sh
