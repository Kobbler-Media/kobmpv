#!/usr/bin/env bash
# Puts bodyjar, which reads Blu-ray discs and runs their menus behind libbluray's C API, in a
# prefix: <prefix>/{include,lib} with a pkg-config file, for mpv's bd://.
#
#   bodyjar/build.sh <rust target> <prefix>
#   bodyjar/build.sh headers <prefix>          only the headers
#
# Takes BODYJAR_VERSION from BODYJAR_URL, or the tree at BODYJAR_SRC as it stands. For Android it is
# the shared library of bodyjar's own AAR, which ours depends on, so an app with both players carries
# it once. Elsewhere it is built here as a static library, which needs no linker, so neither do the
# targets need their SDK.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
TARGET="$1"
PREFIX="$2"
LOCAL="${BODYJAR_SRC:-}"

if [ -z "$LOCAL" ]; then
  BODYJAR_SRC="$WORK/bodyjar-src"
  if [ "$(cat "$BODYJAR_SRC/.version" 2>/dev/null)" != "$BODYJAR_VERSION" ]; then
    rm -rf "$BODYJAR_SRC"
    mkdir -p "$BODYJAR_SRC"
    git -C "$BODYJAR_SRC" init -q
    git -C "$BODYJAR_SRC" fetch -q --depth 1 "$BODYJAR_URL" "refs/tags/v$BODYJAR_VERSION"
    git -C "$BODYJAR_SRC" checkout -q FETCH_HEAD
    echo "$BODYJAR_VERSION" > "$BODYJAR_SRC/.version"
  fi
fi

mkdir -p "$PREFIX/include" "$PREFIX/lib/pkgconfig"
cp -R "$BODYJAR_SRC/crates/bodyjar-bluray/include/." "$PREFIX/include/"
[ "$TARGET" != headers ] || exit 0

take_from_aar() { # <Android ABI>
  local aar="$WORK/bodyjar-android-$BODYJAR_VERSION.aar"
  if [ -n "$LOCAL" ]; then
    cp "$LOCAL/target/android/aar/jni/$1/libbodyjar.so" "$PREFIX/lib/" ||
      { echo "run $LOCAL/android/build.sh first" >&2; exit 1; }
  else
    if [ ! -f "$aar" ]; then
      curl -fsSL -o "$aar.tmp" "${BODYJAR_URL%.git}/releases/download/v$BODYJAR_VERSION/bodyjar-android-$BODYJAR_VERSION.aar"
      mv "$aar.tmp" "$aar"
    fi
    bsdtar -xOf "$aar" "jni/$1/libbodyjar.so" > "$PREFIX/lib/libbodyjar.so"
  fi
  # What an earlier version of this script left there.
  rm -f "$PREFIX/lib/libbluray.a"
}

build_static() {
  local target_dir="$WORK/bodyjar-target"
  # Panic messages name source files; keep the builder's home out of the library.
  export RUSTFLAGS="${RUSTFLAGS:-} --remap-path-prefix=$BODYJAR_SRC=bodyjar --remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo --remap-path-prefix=$HOME=home"
  (cd "$BODYJAR_SRC" && cargo rustc --profile ship --locked -p bodyjar-bluray --lib --crate-type staticlib \
    --target "$TARGET" --target-dir "$target_dir")
  cp "$target_dir/$TARGET/ship/libbluray.a" "$PREFIX/lib/"
}

LIBS="-lbluray -lm"
case "$TARGET" in
  aarch64-linux-android) LIBS="-lbodyjar"; take_from_aar arm64-v8a ;;
  thumbv7neon-linux-androideabi) LIBS="-lbodyjar"; take_from_aar armeabi-v7a ;;
  i686-linux-android) LIBS="-lbodyjar"; take_from_aar x86 ;;
  x86_64-linux-android) LIBS="-lbodyjar"; take_from_aar x86_64 ;;
  *-linux-gnu) LIBS="-lbluray -lgcc_s -lpthread -ldl -lm"; build_static ;;
  *) build_static ;;
esac

version="$(sed -n 's/.*BLURAY_VERSION_STRING *"\(.*\)"/\1/p' "$PREFIX/include/libbluray/bluray-version.h")"
cat > "$PREFIX/lib/pkgconfig/libbluray.pc" <<PC
prefix=\${pcfiledir}/../..

Name: libbluray
Description: Blu-ray discs and their menus, by bodyjar
Version: $version
Libs: -L\${prefix}/lib $LIBS
Cflags: -I\${prefix}/include
PC
echo "bodyjar for $TARGET is in $PREFIX"
