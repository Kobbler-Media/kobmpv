#!/usr/bin/env bash
# Builds libmpv for Linux x86_64: mpv at MPV_VERSION, unpatched, compiled in an Arch container
# against Arch's own libraries (FFmpeg, libplacebo, libass, libva, ...), which it links at run
# time. The result runs on Arch and its derivatives, and needs a rebuild when one of them
# changes its soname. Packaged as lib/libmpv.so.2 under work/linux, with lib/libkobmpv-bd.so (common/kobmpv_bd.c), which lets bd:// open
# a Blu-ray image over HTTP.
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

rm -rf "$OUT/pkg"
mkdir -p "$OUT/pkg/lib"
docker run --rm -v "$SRC/mpv:/src:ro" -v "$SRC/libbluray/contrib/libudfread:/udfread:ro" -v "$ROOT/common:/common:ro" -v "$OUT:/out" -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" "$IMAGE" bash -euc '
    pacman -Syu --noconfirm --needed -q meson ninja pkgconf python \
      ffmpeg libbluray libplacebo libass libva libdrm libdisplay-info ffnvcodec-headers mesa libglvnd libpulse alsa-lib pipewire zlib >/dev/null
    # Only the render API is used: no window system outputs, no scripting.
    meson setup /tmp/build /src --buildtype=release --prefix=/usr \
      -Dlibmpv=true -Dlibbluray=enabled -Dcplayer=false \
      -Degl=enabled -Ddrm=enabled -Dvaapi=enabled -Dvaapi-drm=enabled -Dcuda-hwaccel=enabled -Dcuda-interop=enabled -Dlua=disabled -Djavascript=disabled \
      -Dx11=disabled -Dwayland=disabled -Dvulkan=disabled -Dmanpage-build=disabled \
      -Dhtml-build=disabled -Dpdf-build=disabled >/dev/null
    ninja -C /tmp/build >/dev/null
    strip --strip-unneeded -o /out/pkg/lib/libmpv.so.2 "$(readlink -f /tmp/build/libmpv.so.2)"
    # Arch'"'"'s libbluray keeps its libudfread to itself: a static copy goes into the hook library.
    meson setup /tmp/udfread /udfread --prefix=/tmp/udfread-prefix -Ddefault_library=static -Db_staticpic=true >/dev/null
    ninja -C /tmp/udfread install >/dev/null
    gcc -shared -fPIC -O2 -o /out/pkg/lib/libkobmpv-bd.so /common/kobmpv_bd.c -I/tmp/udfread-prefix/include \
      /tmp/udfread-prefix/lib/libudfread.a $(pkg-config --cflags --libs libbluray libavformat libavutil) \
      -Wl,--exclude-libs,ALL -Wl,--as-needed -s
    chown -R "$HOST_UID:$HOST_GID" /out
  '

ARCHIVE="$OUT/libmpv-linux-x64-$VERSION.tar.gz"
tar -C "$OUT/pkg" -czf "$ARCHIVE" lib
echo "built $ARCHIVE ($(du -h "$ARCHIVE" | cut -f1))"
