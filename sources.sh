# shellcheck shell=bash
# The upstream sources both builds compile, fetched once into $SRC at the releases versions.env pins.
# Sourced by android/build.sh and ios/build.sh after versions.env.

fetch() { # name url
  local dir="$SRC/$1"
  [ -d "$dir" ] && return
  rm -rf "$dir.tmp" && mkdir -p "$dir.tmp"
  curl -fsSL "$2" | bsdtar -x -C "$dir.tmp" --strip-components 1 -f -
  mv "$dir.tmp" "$dir"
}

mkdir -p "$SRC"
fetch dav1d "https://code.videolan.org/videolan/dav1d/-/archive/$DAV1D_VERSION/dav1d-$DAV1D_VERSION.tar.bz2"
fetch ffmpeg "https://github.com/FFmpeg/FFmpeg/archive/refs/tags/$FFMPEG_VERSION.tar.gz"
fetch freetype "https://download.savannah.gnu.org/releases/freetype/freetype-$FREETYPE_VERSION.tar.xz"
fetch fribidi "https://github.com/fribidi/fribidi/releases/download/v$FRIBIDI_VERSION/fribidi-$FRIBIDI_VERSION.tar.xz"
fetch harfbuzz "https://github.com/harfbuzz/harfbuzz/releases/download/$HARFBUZZ_VERSION/harfbuzz-$HARFBUZZ_VERSION.tar.xz"
fetch libass "https://github.com/libass/libass/releases/download/$LIBASS_VERSION/libass-$LIBASS_VERSION.tar.xz"
fetch mpv "https://github.com/mpv-player/mpv/archive/refs/tags/v$MPV_VERSION.tar.gz"
# libbluray builds libudfread from a submodule its release archives leave out.
[ -d "$SRC/libbluray" ] || git clone -q --depth 1 --recurse-submodules --shallow-submodules \
  -b "$LIBBLURAY_VERSION" https://code.videolan.org/videolan/libbluray.git "$SRC/libbluray"
# libplacebo's release archives leave out the submodules (glad, jinja, Vulkan headers) it builds with.
[ -d "$SRC/libplacebo" ] || git clone -q --depth 1 --recurse-submodules --shallow-submodules \
  -b "$LIBPLACEBO_VERSION" https://code.videolan.org/videolan/libplacebo.git "$SRC/libplacebo"
