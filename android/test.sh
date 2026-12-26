#!/usr/bin/env bash
# Host-side tests of the frame pacing (android/pacing), the overlay window (android/subtitles), a
# clip's last pictures (android/decode), images over HTTP and disc menus (common).
set -euo pipefail

SRC="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CFLAGS=(-std=gnu11 -O2 -Wall -Wextra -Werror)

cc "${CFLAGS[@]}" "$SRC"/pacing/{pacing-test,pacing,vsync_fit}.c -lm -o "$OUT/pacing-test"
"$OUT/pacing-test"
cc "${CFLAGS[@]}" -fsanitize=address,undefined -I"$SRC/subtitles/host" "$SRC"/subtitles/{subtitle_window-test,subtitle_window}.c -o "$OUT/subtitle-test"
"$OUT/subtitle-test"
cc "${CFLAGS[@]}" -I"$SRC/decode/host" "$SRC"/decode/{last_pictures-test,last_pictures}.c -o "$OUT/decode-test"
"$OUT/decode-test"
COMMON="$SRC/../common"
"$SRC/../bodyjar/build.sh" headers "$OUT/bluray"
cc "${CFLAGS[@]}" -std=gnu23 -fsanitize=address,undefined -I"$COMMON/host" -I"$OUT/bluray/include" "$COMMON/kobmpv_menus-test.c" -lpthread -o "$OUT/menus-test"
"$OUT/menus-test"
cc "${CFLAGS[@]}" -std=gnu23 -fsanitize=address,undefined -I"$COMMON/host" -I"$OUT/bluray/include" "$COMMON/kobmpv_bd-test.c" -lpthread -o "$OUT/bd-test"
"$OUT/bd-test"
