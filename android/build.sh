#!/usr/bin/env bash
# Builds the libmpv-android AAR: mpv and everything it links, at the releases versions.env
# pins, compiled with the NDK and linked into one libkobmpv.so per ABI together with our JNI
# binding (android/jni), then laid out as a Maven repository under work/maven.
#
#   android/build.sh                 every ABI
#   android/build.sh arm64           just those (an AAR for testing on those devices)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../versions.env
source "$ROOT/versions.env"
WORK="${KOBMPV_WORK:-$ROOT/work}"
SRC="$WORK/src"
ABIS=("$@")
[ ${#ABIS[@]} -gt 0 ] || ABIS=(arm64 arm x86_64)
JAVA_HOME="${KOBMPV_JAVA_HOME:-/usr/lib/jvm/java-21-openjdk}"
NDK="${ANDROID_NDK_HOME:-$HOME/Android/sdk/ndk/$NDK_VERSION}"
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
CORES="$(nproc)"
[ -d "$TOOLCHAIN" ] || { echo "no NDK $NDK_VERSION at $NDK" >&2; exit 1; }
export PATH="$TOOLCHAIN/bin:$PATH"

declare -A TRIPLETS=([arm64]=aarch64-linux-android [arm]=armv7a-linux-androideabi [x86_64]=x86_64-linux-android)
declare -A JNI_ABIS=([arm64]=arm64-v8a [arm]=armeabi-v7a [x86_64]=x86_64)
declare -A RUST_TARGETS=([arm64]=aarch64-linux-android [arm]=thumbv7neon-linux-androideabi [x86_64]=x86_64-linux-android)
declare -A CPU_FAMILIES=([arm64]=aarch64 [arm]=arm [x86_64]=x86_64)

# shellcheck source=../sources.sh
source "$ROOT/sources.sh"
fetch mbedtls "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBEDTLS_VERSION/mbedtls-$MBEDTLS_VERSION.tar.bz2"

for abi in "${ABIS[@]}"; do
  triplet="${TRIPLETS[$abi]}"
  PREFIX="$WORK/prefix/$abi"
  BUILD="$WORK/build/$abi"
  mkdir -p "$PREFIX" "$BUILD"
  export CC="$triplet$ANDROID_API-clang" CXX="$triplet$ANDROID_API-clang++" AR=llvm-ar RANLIB=llvm-ranlib
  # Asserts name their source file: none of the build machine's own paths in a published library.
  export CFLAGS="-O2 -fPIC -ffunction-sections -fdata-sections -ffile-prefix-map=$HOME=home -ffile-prefix-map=$ROOT=kobmpv -ffile-prefix-map=$WORK=work"
  export CXXFLAGS="$CFLAGS"
  export LDFLAGS="-Wl,-z,max-page-size=16384"
  export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" PKG_CONFIG_PATH=""
  # No nasm on the build host; x86_64 only runs on emulators, where plain C is fast enough.
  x86=0; [ "$abi" = x86_64 ] && x86=1

  # Found by name (XDG_DATA_HOME), as mpv records the options it was configured with.
  export XDG_DATA_HOME="$BUILD/data"
  mkdir -p "$XDG_DATA_HOME/meson/cross"
  cat > "$XDG_DATA_HOME/meson/cross/$abi" <<CROSS
[built-in options]
buildtype = 'release'
default_library = 'static'
wrap_mode = 'nodownload'
prefix = '$PREFIX'
libdir = 'lib'
[binaries]
c = '$CC'
cpp = '$CXX'
ar = 'llvm-ar'
nm = 'llvm-nm'
strip = 'llvm-strip'
pkg-config = 'pkg-config'
[host_machine]
system = 'android'
cpu_family = '${CPU_FAMILIES[$abi]}'
cpu = '${CPU_FAMILIES[$abi]}'
endian = 'little'
CROSS

  meson_build() { # name [meson options…]
    local name=$1; shift
    [ -f "$BUILD/$name.done" ] && return
    rm -rf "${BUILD:?}/$name"
    meson setup "$BUILD/$name" "$SRC/$name" --cross-file "$abi" "$@"
    ninja -C "$BUILD/$name" -j"$CORES" install
    touch "$BUILD/$name.done"
  }

  if [ ! -f "$BUILD/mbedtls.done" ]; then
    cmake -S "$SRC/mbedtls" -B "$BUILD/mbedtls" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI="${JNI_ABIS[$abi]}" -DANDROID_PLATFORM="$ANDROID_API" \
      -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
      -DCMAKE_C_FLAGS="$CFLAGS" -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF
    cmake --build "$BUILD/mbedtls" -j"$CORES" --target install
    touch "$BUILD/mbedtls.done"
  fi

  meson_build dav1d -Denable_tools=false -Denable_tests=false -Denable_asm=$([ $x86 = 1 ] && echo false || echo true)

  if [ ! -f "$BUILD/ffmpeg.done" ]; then
    rm -rf "$BUILD/ffmpeg" && mkdir -p "$BUILD/ffmpeg"
    cpu=generic; [ "$abi" = arm64 ] && cpu=armv8-a; [ "$abi" = arm ] && cpu=armv7-a
    extra=(); [ $x86 = 1 ] && extra+=(--disable-x86asm)
    [ "$abi" = arm ] && extra+=(--extra-cflags=-mfpu=neon)
    (cd "$BUILD/ffmpeg" && "$SRC/ffmpeg/configure" \
      --prefix="$PREFIX" --target-os=android --enable-cross-compile --arch="${CPU_FAMILIES[$abi]}" --cpu="$cpu" \
      --cc="$CC" --cxx="$CXX" --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
      --pkg-config=pkg-config --pkg-config-flags=--static \
      --extra-cflags="-I$PREFIX/include -ffunction-sections -fdata-sections" --extra-ldflags="-L$PREFIX/lib" \
      --enable-static --disable-shared --enable-pic --enable-gpl --enable-version3 \
      --disable-programs --disable-doc --disable-debug --disable-avdevice --disable-devices \
      --disable-muxers --disable-encoders --disable-vulkan \
      --enable-jni --enable-mediacodec --enable-mbedtls --enable-libdav1d \
      "${extra[@]}" && make -j"$CORES" && make install)
    touch "$BUILD/ffmpeg.done"
  fi

  meson_build freetype -Dharfbuzz=disabled -Dpng=disabled -Dbzip2=disabled -Dbrotli=disabled -Dzlib=internal
  meson_build fribidi -Ddocs=false -Dbin=false -Dtests=false
  meson_build harfbuzz -Dtests=disabled -Ddocs=disabled -Dutilities=disabled -Dglib=disabled -Dgobject=disabled \
    -Dcairo=disabled -Dicu=disabled -Dfreetype=enabled
  # Android has no config for fontconfig to read: our own provider (android/fonts) answers in its place.
  meson_build libass -Dc_args=-DCONFIG_FONTCONFIG=1 -Dfontconfig=disabled -Drequire-system-font-provider=false -Dlibunibreak=disabled -Dasm=$([ $x86 = 1 ] && echo disabled || echo auto)
  "$ROOT/bodyjar/build.sh" "${RUST_TARGETS[$abi]}" "$PREFIX"
  meson_build libplacebo -Dvulkan=disabled -Dopengl=enabled -Dd3d11=disabled -Ddemos=false -Dtests=false \
    -Dlcms=disabled -Dshaderc=disabled -Dglslang=disabled -Dlibdovi=disabled -Dxxhash=disabled
  # No iconv before API 28.
  meson_build mpv -Dsysconfdir=/etc -Dlibbluray=enabled -Dlibmpv=true -Dcplayer=false -Dlua=disabled -Djavascript=disabled -Diconv=disabled \
    -Dmanpage-build=disabled -Dhtml-build=disabled -Dpdf-build=disabled

  OUT="$WORK/jniLibs/${JNI_ABIS[$abi]}"
  mkdir -p "$OUT"
  # Our own vo_mediacodec_embed (android/vo), which paces pictures to the panel and draws subtitles. Linked ahead of
  # libmpv.a, it is the one the linker takes. It builds against mpv's private headers.
  "$CC" -c -o "$BUILD/vo_mediacodec_embed.o" $CFLAGS -std=gnu11 -Wall -Wno-unused-parameter -Werror=incompatible-pointer-types \
    -I"$ROOT/android/pacing" -I"$ROOT/android/subtitles" -I"$BUILD/mpv" -I"$SRC/mpv" -I"$SRC/mpv/include" -I"$PREFIX/include" "$ROOT/android/vo/vo_mediacodec_embed.c"
  # Newer Choreographer calls are looked up with dlsym; only their types are needed here.
  for c in pacing vsync vsync_fit; do
    "$CC" -c -o "$BUILD/$c.o" $CFLAGS -Wall -D__ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__ "$ROOT/android/pacing/$c.c"
  done

  "$CC" -c -o "$BUILD/subtitle_window.o" $CFLAGS -Wall "$ROOT/android/subtitles/subtitle_window.c"

  "$CC" -c -o "$BUILD/ass_system_fonts.o" $CFLAGS -Wall -I"$SRC/libass/libass" -I"$BUILD/libass" -I"$PREFIX/include/freetype2" \
    "$ROOT/android/fonts/ass_system_fonts.c"

  for c in menus top_menu; do
    "$CC" -c -o "$BUILD/kobmpv_$c.o" $CFLAGS -std=gnu23 -Wall -I"$BUILD/mpv" -I"$SRC/mpv" -I"$SRC/mpv/include" -I"$PREFIX/include" \
      "$ROOT/common/kobmpv_$c.c"
  done

  "$CC" -c -o "$BUILD/last_pictures.o" $CFLAGS -Wall -I"$PREFIX/include" "$ROOT/android/decode/last_pictures.c"

  # Everything static but bodyjar, only the JNI entry points exported: the process also holds
  # libvlc's own FFmpeg, and libc++_shared.so would clash with the copy other AARs ship.
  # shellcheck disable=SC2046
  "$CXX" -shared -o "$OUT/libkobmpv.so" -I"$PREFIX/include" -O2 -fPIC -I"$ROOT/common" -I"$ROOT/android/subtitles" \
    -x c "$ROOT/android/jni/mpv_jni.c" "$ROOT/common/kobmpv_bd.c" -x none \
    "$BUILD/vo_mediacodec_embed.o" "$BUILD/pacing.o" "$BUILD/vsync.o" "$BUILD/vsync_fit.o" "$BUILD/subtitle_window.o" "$BUILD/ass_system_fonts.o" \
    "$BUILD/kobmpv_menus.o" "$BUILD/kobmpv_top_menu.o" -Wl,@"$ROOT/common/kobmpv_menus.wrap" \
    "$BUILD/last_pictures.o" -Wl,--wrap=avcodec_send_packet,--wrap=avcodec_receive_frame $(pkg-config --static --libs mpv) -llog -landroid \
    -static-libstdc++ -Wl,--gc-sections -Wl,--icf=all -Wl,--exclude-libs,ALL \
    -Wl,--version-script="$ROOT/android/jni/exports.map" -Wl,-z,max-page-size=16384 -Wl,--no-undefined -s
  if grep -aF "$HOME/" "$OUT/libkobmpv.so" | strings | grep -F "$HOME/"; then
    echo "libkobmpv.so names paths of this machine" >&2; exit 1
  fi
done

# Packaged on the host: AGP's jlink step fails under JDK 22+.
JAVA_HOME="$JAVA_HOME" "$ROOT/gradlew" -q -p "$ROOT/android/lib" assembleRelease -Pkobmpv.jniLibs="$WORK/jniLibs"

OUT="$WORK/maven/${GROUP//.//}/$ARTIFACT/$VERSION"
mkdir -p "$OUT"
cp "$ROOT/android/lib/build/outputs/aar/lib-release.aar" "$OUT/$ARTIFACT-$VERSION.aar"
for t in pom.xml:"$ARTIFACT-$VERSION.pom" ivy.xml:"ivy-$VERSION.xml"; do
  sed -e "s/@GROUP@/$GROUP/" -e "s/@ARTIFACT@/$ARTIFACT/" -e "s/@VERSION@/$VERSION/" -e "s/@BODYJAR_VERSION@/$BODYJAR_VERSION/" \
    "$ROOT/android/${t%%:*}.in" > "$OUT/${t#*:}"
done
(cd "$OUT" && for f in *.aar *.pom; do sha1sum "$f" | cut -d' ' -f1 > "$f.sha1"; done)

echo "built $GROUP:$ARTIFACT:$VERSION ($(du -h "$OUT/$ARTIFACT-$VERSION.aar" | cut -f1)) for ${ABIS[*]}"
