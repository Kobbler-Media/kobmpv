#!/usr/bin/env bash
# Builds bodyjar, which reads Blu-ray discs and runs their menus behind libbluray's C API, as a
# static library: <prefix>/{include,lib} with a pkg-config file, for mpv's bd://.
#
#   bodyjar/build.sh <rust target> <prefix>
#   bodyjar/build.sh headers <prefix>          only the headers
#
# Builds BODYJAR_COMMIT from BODYJAR_URL, or the tree at BODYJAR_SRC as it stands. A static
# library needs no linker, so neither do the targets need their SDK.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
TARGET="$1"
PREFIX="$2"

if [ -z "${BODYJAR_SRC:-}" ]; then
  BODYJAR_SRC="$WORK/bodyjar-src"
  if [ "$(cat "$BODYJAR_SRC/.commit" 2>/dev/null)" != "$BODYJAR_COMMIT" ]; then
    rm -rf "$BODYJAR_SRC"
    mkdir -p "$BODYJAR_SRC"
    git -C "$BODYJAR_SRC" init -q
    git -C "$BODYJAR_SRC" fetch -q --depth 1 "$BODYJAR_URL" "$BODYJAR_COMMIT"
    git -C "$BODYJAR_SRC" checkout -q FETCH_HEAD
    echo "$BODYJAR_COMMIT" > "$BODYJAR_SRC/.commit"
  fi
fi

mkdir -p "$PREFIX/include" "$PREFIX/lib/pkgconfig"
cp -R "$BODYJAR_SRC/crates/bodyjar-bluray/include/." "$PREFIX/include/"
[ "$TARGET" != headers ] || exit 0

LIBS="-lm"
case "$TARGET" in
  *-linux-android*) LIBS="-llog -ldl -lm" ;;
  *-linux-gnu) LIBS="-lgcc_s -lpthread -ldl -lm" ;;
esac
TARGET_DIR="$WORK/bodyjar-target"
# Panic messages name source files; keep the builder's home out of the library.
export RUSTFLAGS="${RUSTFLAGS:-} --remap-path-prefix=$BODYJAR_SRC=bodyjar --remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo --remap-path-prefix=$HOME=home"
(cd "$BODYJAR_SRC" && cargo rustc --profile ship --locked -p bodyjar-bluray --lib --crate-type staticlib \
  --target "$TARGET" --target-dir "$TARGET_DIR")

cp "$TARGET_DIR/$TARGET/ship/libbluray.a" "$PREFIX/lib/"
version="$(sed -n 's/.*BLURAY_VERSION_STRING *"\(.*\)"/\1/p' "$PREFIX/include/libbluray/bluray-version.h")"
cat > "$PREFIX/lib/pkgconfig/libbluray.pc" <<PC
prefix=\${pcfiledir}/../..

Name: libbluray
Description: Blu-ray discs and their menus, by bodyjar
Version: $version
Libs: -L\${prefix}/lib -lbluray $LIBS
Cflags: -I\${prefix}/include
PC
echo "built bodyjar for $TARGET into $PREFIX"
