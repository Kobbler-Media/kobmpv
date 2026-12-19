#!/usr/bin/env bash
# Host-side test of the frame pacing (android/pacing).
set -euo pipefail

SRC="$(cd "$(dirname "$0")" && pwd)/pacing"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

cc -std=gnu11 -O2 -Wall -Wextra -Werror "$SRC/pacing-test.c" "$SRC/pacing.c" "$SRC/vsync_fit.c" -lm -o "$OUT/pacing-test"
"$OUT/pacing-test"
