#!/usr/bin/env bash
# Plays the test discs of bodyjar's tools/test-discs through the libmpv linux/build.sh built, so run that first.
#
#   linux/test.sh <folder with the .iso files>
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${KOBMPV_WORK:-$ROOT/work}"
LIB="$WORK/linux/pkg/lib"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

for test in top-menu-test pause-test streams-test; do
  cc -std=gnu11 -O2 -Wall -Wextra -Werror -I"$WORK/src/mpv/include" \
    "$ROOT/linux/$test.c" "$LIB/libmpv.so.2" -o "$OUT/$test"
  LD_LIBRARY_PATH="$LIB" "$OUT/$test" "$1"
done
