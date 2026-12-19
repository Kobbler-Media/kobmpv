#!/usr/bin/env bash
# Builds libmpv for iOS: mpv and everything it links, at the releases versions.env pins, for
# arm64 devices and the arm64 simulator. Each platform's libraries are prelinked into one
# object that exports only mpv's client API, packaged with mpv's headers as a static
# libmpv.xcframework under work/ios. Needs a Mac with Xcode, meson, ninja and pkg-config.
#
#   ios/build.sh                    both platforms
#   ios/build.sh iphoneos           just that one (an xcframework of one slice, for a device build)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
SRC="$WORK/src"
OUT="$WORK/ios"
SDKS=("$@")
[ ${#SDKS[@]} -gt 0 ] || SDKS=(iphoneos iphonesimulator)
CORES="$(sysctl -n hw.ncpu)"
for tool in meson ninja pkg-config; do
  command -v "$tool" >/dev/null || { echo "ios/build.sh needs $tool on PATH" >&2; exit 1; }
done

# shellcheck source=../sources.sh
source "$ROOT/sources.sh"

# What the archive needs from the SDK.
FRAMEWORKS=(
  AudioToolbox AVFoundation CoreFoundation CoreGraphics CoreMedia CoreText CoreVideo Foundation
  OpenGLES Security VideoToolbox
)
LIBS=(c++ iconv z)

# Linker options carried in the prelinked object itself: whatever links the archive gets the
# SDK libraries with it, without being told.
autolink() {
  local f l
  for f in "${FRAMEWORKS[@]}"; do printf '__asm__(".linker_option \\"-framework\\", \\"%s\\"");\n' "$f"; done
  for l in "${LIBS[@]}"; do printf '__asm__(".linker_option \\"-l%s\\"");\n' "$l"; done
}

# macOS's own bash is 3.2: no associative arrays here.
build() {
  local sdk="$1" subsystem target
  case "$sdk" in
    iphoneos) target="arm64-apple-ios$IOS_DEPLOYMENT_TARGET" subsystem=ios ;;
    iphonesimulator) target="arm64-apple-ios$IOS_DEPLOYMENT_TARGET-simulator" subsystem=ios-simulator ;;
    *) echo "unknown sdk $sdk" >&2; exit 1 ;;
  esac
  local sysroot cc cxx prefix="$WORK/prefix/$sdk" build="$WORK/build/$sdk"
  sysroot="$(xcrun --sdk "$sdk" --show-sdk-path)"
  cc="$(xcrun --sdk "$sdk" -f clang)"
  cxx="$(xcrun --sdk "$sdk" -f clang++)"
  mkdir -p "$prefix" "$build"
  export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig" PKG_CONFIG_PATH=""

  cat > "$build/cross.txt" <<CROSS
[constants]
target = ['-target', '$target', '-isysroot', '$sysroot']
flags = target + ['-O2', '-fPIC']
[binaries]
c = '$cc'
cpp = '$cxx'
objc = '$cc'
objcpp = '$cxx'
ar = '$(xcrun --sdk "$sdk" -f ar)'
strip = '$(xcrun --sdk "$sdk" -f strip)'
pkg-config = '$(command -v pkg-config)'
[built-in options]
buildtype = 'release'
default_library = 'static'
wrap_mode = 'nodownload'
prefix = '$prefix'
libdir = 'lib'
c_args = flags
cpp_args = flags
objc_args = flags
objcpp_args = flags
c_link_args = target
cpp_link_args = target
objc_link_args = target
objcpp_link_args = target
[properties]
needs_exe_wrapper = true
[host_machine]
system = 'darwin'
subsystem = '$subsystem'
kernel = 'xnu'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
CROSS

  meson_build() { # name [meson options…]
    local name=$1; shift
    [ -f "$build/$name.done" ] && return
    rm -rf "${build:?}/$name"
    meson setup "$build/$name" "$SRC/$name" --cross-file "$build/cross.txt" "$@"
    ninja -C "$build/$name" -j"$CORES" install
    touch "$build/$name.done"
  }

  meson_build dav1d -Denable_tools=false -Denable_tests=false

  if [ ! -f "$build/ffmpeg.done" ]; then
    rm -rf "$build/ffmpeg" && mkdir -p "$build/ffmpeg"
    # TLS through Apple's Secure Transport: it checks servers against the system's trust store.
    (cd "$build/ffmpeg" && "$SRC/ffmpeg/configure" \
      --prefix="$prefix" --target-os=darwin --enable-cross-compile --arch=aarch64 --cpu=armv8-a \
      --cc="$cc" --cxx="$cxx" --sysroot="$sysroot" \
      --ar="$(xcrun --sdk "$sdk" -f ar)" --ranlib="$(xcrun --sdk "$sdk" -f ranlib)" \
      --nm="$(xcrun --sdk "$sdk" -f nm)" --strip="$(xcrun --sdk "$sdk" -f strip)" \
      --pkg-config=pkg-config --pkg-config-flags=--static \
      --extra-cflags="-target $target -I$prefix/include" --extra-ldflags="-target $target -L$prefix/lib" \
      --enable-static --disable-shared --enable-pic --enable-gpl --enable-version3 \
      --disable-programs --disable-doc --disable-debug --disable-avdevice --disable-devices \
      --disable-muxers --disable-encoders --disable-vulkan --disable-metal \
      --disable-appkit --disable-avfoundation --disable-coreimage --disable-sdl2 \
      --disable-bzlib --disable-lzma --disable-iconv \
      --enable-videotoolbox --enable-audiotoolbox --enable-securetransport --enable-libdav1d \
      && make -j"$CORES" && make install)
    touch "$build/ffmpeg.done"
  fi

  meson_build freetype -Dharfbuzz=disabled -Dpng=disabled -Dbzip2=disabled -Dbrotli=disabled -Dzlib=internal
  meson_build fribidi -Ddocs=false -Dbin=false -Dtests=false
  meson_build harfbuzz -Dtests=disabled -Ddocs=disabled -Dutilities=disabled -Dglib=disabled -Dgobject=disabled \
    -Dcairo=disabled -Dicu=disabled -Dfreetype=enabled -Dcoretext=disabled
  # Core Text finds the system's fonts, so titles without attached fonts still get one.
  meson_build libass -Dfontconfig=disabled -Dcoretext=enabled -Dlibunibreak=disabled
  meson_build libplacebo -Dvulkan=disabled -Dopengl=enabled -Dd3d11=disabled -Ddemos=false -Dtests=false \
    -Dlcms=disabled -Dshaderc=disabled -Dglslang=disabled -Dlibdovi=disabled -Dxxhash=disabled
  # Video goes through the render API on OpenGL ES (plain-gl), VideoToolbox pictures through ios-gl:
  # mpv 0.42 has no other iOS output. The rest is macOS's: its Cocoa and Swift code, and
  # videotoolbox-gl, which takes ios-gl's place in the structure they share.
  meson_build mpv -Dlibmpv=true -Dcplayer=false -Dlua=disabled -Djavascript=disabled \
    -Dmanpage-build=disabled -Dhtml-build=disabled -Dpdf-build=disabled \
    -Dgl=enabled -Dplain-gl=enabled -Dios-gl=enabled -Dvideotoolbox-gl=disabled -Dvulkan=disabled \
    -Daudiounit=enabled -Dcoreaudio=disabled -Davfoundation=disabled \
    -Dcocoa=disabled -Dgl-cocoa=disabled -Dswift-build=disabled -Dvideotoolbox-pl=disabled \
    -Dmacos-cocoa-cb=disabled -Dmacos-media-player=disabled -Dmacos-touchbar=disabled

  local pkg="$OUT/$sdk"
  rm -rf "$pkg" && mkdir -p "$pkg/include"
  autolink > "$build/autolink.c"
  "$cc" -target "$target" -isysroot "$sysroot" -c "$build/autolink.c" -o "$build/autolink.o"
  # The app also links libvlc's own FFmpeg, libass, FreeType, HarfBuzz and dav1d: all but mpv's
  # client API is made private here, so the two copies never meet.
  local archives=() a
  for a in "$prefix"/lib/*.a; do [ "$(basename "$a")" = libmpv.a ] || archives+=("$a"); done
  xcrun --sdk "$sdk" ld -r -arch arm64 -o "$build/kobmpv.o" "$build/autolink.o" \
    -exported_symbols_list "$ROOT/ios/exports.txt" -force_load "$prefix/lib/libmpv.a" "${archives[@]}"
  xcrun --sdk "$sdk" libtool -static -no_warning_for_no_symbols -o "$pkg/libmpv.a" "$build/kobmpv.o"
  xcrun --sdk "$sdk" strip -S "$pkg/libmpv.a"
  cp -R "$prefix/include/mpv" "$pkg/include/"
}

for sdk in "${SDKS[@]}"; do build "$sdk"; done

rm -rf "$OUT/libmpv.xcframework"
slices=()
for sdk in "${SDKS[@]}"; do slices+=(-library "$OUT/$sdk/libmpv.a" -headers "$OUT/$sdk/include"); done
xcodebuild -create-xcframework -output "$OUT/libmpv.xcframework" "${slices[@]}" >/dev/null

ARCHIVE="$OUT/$IOS_ARTIFACT-$VERSION.tar.gz"
rm -f "$ARCHIVE"
tar -C "$OUT" -czf "$ARCHIVE" libmpv.xcframework
echo "built $ARCHIVE ($(du -h "$ARCHIVE" | cut -f1)) for ${SDKS[*]}"
