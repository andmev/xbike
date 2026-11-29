#!/bin/sh
# INSIDE the container: create/update the west workspace in /ncs from firmware/west.yml (pinned SDK).
set -eu
cd /ncs
[ -d .west ] || west init -l xbike
west update --narrow -o=--depth=1
west zephyr-export
