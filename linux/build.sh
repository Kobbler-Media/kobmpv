#!/usr/bin/env bash
# Builds libmpv for Linux x86_64: mpv at MPV_VERSION, unpatched, compiled in an Arch container
# against Arch's own libraries (FFmpeg, libplacebo, libass, libva, ...), which it links at run
# time. The result runs on Arch and its derivatives, and needs a rebuild when one of them
# changes its soname. Packaged as lib/libmpv.so.2 under work/linux, with bodyjar, libdisplay-info
# and common/*.c linked in, their functions kept to themselves but for kobmpv_bd_install.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
SRC="$WORK/src"
OUT="$WORK/linux"
IMAGE=archlinux:base-devel

# shellcheck source=../sources.sh
source "$ROOT/sources.sh"

BLURAY="$WORK/bluray/linux"
"$ROOT/bodyjar/build.sh" x86_64-unknown-linux-gnu "$BLURAY"

rm -rf "$OUT/pkg"
mkdir -p "$OUT/pkg/lib"
docker run --rm -v "$SRC/mpv:/src:ro" -v "$SRC/libdisplay-info:/libdisplay-info:ro" -v "$BLURAY:/bluray:ro" -v "$ROOT/common:/common:ro" -v "$OUT:/out" -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" "$IMAGE" bash -euc '
    pacman -Syu --noconfirm --needed -q meson ninja pkgconf python \
      ffmpeg libplacebo libass libva libdrm hwdata ffnvcodec-headers mesa libglvnd libpulse alsa-lib pipewire zlib >/dev/null
    export PKG_CONFIG_PATH=/tmp/static/lib/pkgconfig
    cp -r /bluray /tmp/static
    # mpv takes ours along with its libbluray.
    sed -i "s#-lbluray#-Wl,-u,kobmpv_bd_install -Wl,@/common/kobmpv_menus.wrap /tmp/libkobmpv.a -lbluray#" $PKG_CONFIG_PATH/libbluray.pc
    meson setup /tmp/display-info /libdisplay-info --buildtype=release --prefix=/tmp/static --libdir=lib \
      --default-library=static >/dev/null
    meson install -C /tmp/display-info >/dev/null
    # Only the render API is used: no window system outputs, no scripting.
    meson setup /tmp/build /src --buildtype=release --prefix=/usr \
      -Dc_link_args=-Wl,--exclude-libs,libbluray.a:libdisplay-info.a -Dlibmpv=true -Dlibbluray=enabled -Dcplayer=false \
      -Degl=enabled -Ddrm=enabled -Dvaapi=enabled -Dvaapi-drm=enabled -Dcuda-hwaccel=enabled -Dcuda-interop=enabled -Dlua=disabled -Djavascript=disabled \
      -Dx11=disabled -Dwayland=disabled -Dvulkan=disabled -Dmanpage-build=disabled \
      -Dhtml-build=disabled -Dpdf-build=disabled >/dev/null
    for c in bd menus top_menu; do
      gcc -c -std=gnu23 -fPIC -fvisibility=hidden -O2 -Wall -o /tmp/kobmpv_$c.o /common/kobmpv_$c.c -I/tmp/build -I/src -I/src/include \
        $(pkg-config --cflags libbluray libavformat libavutil libplacebo)
    done
    ar rcs /tmp/libkobmpv.a /tmp/kobmpv_*.o
    ninja -C /tmp/build >/dev/null
    strip --strip-unneeded -o /out/pkg/lib/libmpv.so.2 "$(readlink -f /tmp/build/libmpv.so.2)"
    chown -R "$HOST_UID:$HOST_GID" /out
  '

ARCHIVE="$OUT/libmpv-linux-x64-$VERSION.tar.gz"
tar -C "$OUT/pkg" -czf "$ARCHIVE" lib
echo "built $ARCHIVE ($(du -h "$ARCHIVE" | cut -f1))"
