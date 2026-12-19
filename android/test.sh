#!/usr/bin/env bash
# Host-side tests of the frame pacing (android/pacing) and the subtitle window (android/subtitles).
set -euo pipefail

SRC="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CFLAGS=(-std=gnu11 -O2 -Wall -Wextra -Werror)

cc "${CFLAGS[@]}" "$SRC"/pacing/{pacing-test,pacing,vsync_fit}.c -lm -o "$OUT/pacing-test"
"$OUT/pacing-test"
cc "${CFLAGS[@]}" -fsanitize=address,undefined -I"$SRC/subtitles/host" "$SRC"/subtitles/{subtitle_window-test,subtitle_window}.c -o "$OUT/subtitle-test"
"$OUT/subtitle-test"
