#!/bin/sh
# Prints the Zephyr-free app files, one absolute path per line: every file the no-Zephyr checks in
# firmware/app/tests/host/CMakeLists.txt list (the single place where such a file is declared).
# Used by lint.sh (what to analyse) and test_app_host.sh (what the coverage gate must see).
set -eu
FW="$(cd "$(dirname "$0")/.." && pwd)"
sed -n "s/.*grep -nE '<zephyr\/' \(.*\); test .*/\1/p" "$FW/app/tests/host/CMakeLists.txt" |
  tr ' ' '\n' | sed -e "s|\${APP_SRC}|$FW/app/src|" -e '/^$/d' | sort -u
