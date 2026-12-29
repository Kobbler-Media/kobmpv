# kobmpv

libmpv as kobbler's apps ship it: upstream [mpv](https://mpv.io) and the libraries it links,
at the releases pinned in `versions.env`, **with no patches**. What this repo owns is the
build, the packaging and a thin JNI binding.

- **Android** — mpv, FFmpeg, libplacebo, libass (with FreeType, FriBidi, HarfBuzz),
  [bodyjar](https://github.com/Kobbler-Media/bodyjar), dav1d and mbedtls, cross-compiled with the NDK as static libraries and linked with our JNI binding
  (`android/jni/mpv_jni.c`) into one `libkobmpv.so` per ABI (arm64-v8a, armeabi-v7a,
  x86_64). kobapp depends on it as `dev.kobbler.mpv:libmpv-android:<VERSION>` and plays
  through it when Settings → Player is set to mpv.
- **iOS** — the same libraries for arm64 devices and the arm64 simulator, prelinked into one
  object per platform that exports only mpv's client API, packaged as a static
  `libmpv.xcframework` with mpv's headers. kobapp's kobplayer binds it by cinterop as
  `dev.kobbler.mpv:libmpv-ios:<VERSION>`.

## Why one library

Only `JNI_OnLoad` and the `Java_dev_kobbler_mpv_Mpv_*` entry points are exported, and
libc++ is linked statically. The app process also holds libVLC's own FFmpeg, and other AARs
ship `libc++_shared.so`: nothing here can clash with either, and the linker drops what mpv
never reaches.

## iOS

| Choice | Why |
|---|---|
| Render API on OpenGL ES (`vo=libmpv`, `plain-gl`) | mpv 0.42 has no iOS window of its own: its Vulkan output on Apple is macOS's Cocoa and Swift code. The app draws mpv's picture into a `CAEAGLLayer` through `mpv_render_context_render` (kobplayer's `MpvGlRenderer`). |
| VideoToolbox, `ios-gl` interop | Pictures stay on the GPU from decoder to screen; a field-coded title is copied back (`videotoolbox-copy`) for mpv's CPU deinterlacer. |
| libplacebo with OpenGL only | No Vulkan, so no shader compiler either. |
| Secure Transport for TLS | FFmpeg's native Apple backend checks servers against the system's trust store: no mbedtls and no CA bundle to ship. |
| Core Text for libass | Finds the system's fonts, so the player hands libass none. |
| AudioUnit output | mpv's iOS audio output; it sets up the audio session itself. |
| One prelinked object | The app also links libvlc's own FFmpeg, libass, FreeType, HarfBuzz and dav1d statically. `ld -r` with `ios/exports.txt` makes everything but `mpv_*` private, so the two copies never meet. The SDK frameworks and libraries it needs ride along as linker options in the object, so nothing that links it has to name them. |

## Linux

`linux/build.sh` builds upstream mpv's libmpv in an `archlinux:base-devel` container, against
Arch's own FFmpeg, libplacebo, libass and friends, links bodyjar and libdisplay-info into it, and packs the stripped `libmpv.so.2` as
`work/linux/libmpv-linux-x64-<VERSION>.tar.gz` (published to `linux-v<VERSION>`). kobapp's
desktop build unpacks it beside libvlc and loads it through `java.lang.foreign`; it needs those
system libraries at run time, as the Arch desktop it ships to has.

| Choice | Why |
|---|---|
| Render API on OpenGL (`vo=libmpv`) | The app draws mpv's picture into textures of its own EGL context on the UI's display, as it does VLC's. |
| `DRM_DISPLAY_V2` with the UI's render node | VA-API pictures import as GL textures only on the GPU the UI renders on. |
| EGL, DRM, VA-API and CUDA interop required (`libdisplay-info`, `ffnvcodec-headers`) | Without them meson drops mpv's GPU interops quietly, and `hwdec=auto-safe` falls back to copying NVDEC pictures through system memory. |
| libdisplay-info linked statically, none of it exported | Its soname moves with every minor release, and Arch derivatives lag behind the container: built against `.so.4`, libmpv would not load where `.so.3` is installed. |
| No cplayer, Lua, JavaScript, X11, Wayland or Vulkan | The app owns the window and the input; nothing scripts the player. |

## Build choices

| Choice | Why |
|---|---|
| bodyjar for libbluray | It has libbluray's API and also runs discs' menus, HDMV and BD-J, without a JVM. kobapp loads `bd://mpls/<playlist>/<image URL>` or `bd://menu/<image URL>`, and the image stays on the server, read with range requests (below). On Android it is the `libbodyjar.so` of bodyjar's own AAR, which ours depends on and libVLC shares; elsewhere it is linked statically and none of it is exported. Either way the system's libbluray never meets it. No dvdnav or cdda. |
| Our own libass font provider, no fontconfig | libass has none for Android. `android/fonts/ass_system_fonts.c` reads `/system/fonts` and falls back glyph by glyph, so every script the system can draw shows. It stands in for libass's fontconfig provider, so libass stays unpatched: compare it with `ass_fontconfig.c` whenever `LIBASS_VERSION` moves. |
| No muxers, encoders or devices in FFmpeg | Playback never writes a file. |
| mbedtls 3.6 LTS | FFmpeg's TLS backend does not build against mbedtls 4. It verifies servers against the system's CAs, which kobapp hands it as one PEM (`MpvCertificates.kt`). |
| No x86 asm on x86_64 | No nasm on the build host; x86_64 only runs on emulators. |
| No 32-bit x86 | kobapp's x86 split runs on no device we test. |

## Build

```bash
android/build.sh                 # every ABI → work/maven
android/build.sh arm64           # just those
android/publish.sh               # work/maven → a GitHub release kobapp resolves from
linux/build.sh                   # → work/linux/libmpv-linux-x64-<VERSION>.tar.gz (needs docker)
linux/test.sh <discs>            # plays bodyjar's test discs in the libmpv linux/build.sh built
linux/publish.sh                 # → the linux-v<VERSION> release
```

Needs the NDK named in `versions.env` (`ANDROID_NDK_HOME` overrides where it is), meson,
ninja, cmake, pkg-config, bsdtar, rustup for bodyjar (not on Android) and a JDK 21 for packaging (`KOBMPV_JAVA_HOME`).
`BODYJAR_SRC=<checkout>` takes a bodyjar other than the release in `versions.env`; for Android, run its `android/build.sh` first. Each
dependency is built once per ABI under `work/build/<abi>` (a `.done` stamp); delete it to
rebuild one. To try a build in kobapp before releasing it: `-Pkobmpv.maven=<kobmpv>/work/maven`.

On a Mac with Xcode, meson, ninja and pkg-config on `PATH` (bash 3.2, as macOS ships it, is enough):

```bash
ios/build.sh                     # both platforms → work/ios/libmpv-ios-<VERSION>.tar.gz
ios/build.sh iphoneos            # devices only
ios/publish.sh                   # → the ios-v<VERSION> GitHub release kobapp resolves from
```

No Mac of ours is needed: `.github/workflows/ios.yml` runs the same script on GitHub's macOS runners
for each push to `main` that touches `versions.env`, `sources.sh` or `ios/`, and publishes it when
`ios-v<VERSION>` has no archive yet.

The deployment target is `IOS_DEPLOYMENT_TARGET` in `versions.env`, kobapp's own. Dependencies are
built once per SDK under `work/build/<sdk>`, as on Android. To try a build in kobapp first:
`-Pkobmpv.ios=<kobmpv>/work/ios/libmpv.xcframework`.

## Blu-ray images over HTTP

mpv's `bd://` hands its device to the disc library, which reads only local paths.
`common/kobmpv_bd.c` opens `http(s)://` ones through its public file hook (`bd_register_file`):
over FFmpeg's HTTP client in 1 MiB chunks, each its own bounded request so one kept-alive
connection serves every seek (a fresh TLS handshake costs a slow TV most of a second). The last
few chunks are kept, and reading on from one starts fetching the next, or the next six while a disc's menus
run: mpv itself reads nothing ahead then.

The app calls `kobmpv_bd_install(ca_file)` once per process: `Mpv.installDiscIo` on Android, a
`java.lang.foreign` call into `libmpv.so.2` on Linux. iOS doesn't open discs.

## Disc menus

mpv plays menus itself: `bd://menu/<device>`, the `discnav` command and `disc-menu-active`. A few
things it gets wrong are put right without patching it, by `common/kobmpv_menus.c`. The linker puts that
between mpv and bodyjar (`--wrap`, the functions in `common/kobmpv_menus.wrap`):

- A page shown for so many seconds was skipped at once; it stands for its time.
- A disc that draws before it plays any video, or that has no title at all, did not open; it gets a black picture to
  draw on (`common/black.m2ts`).
- The last pictures of a clip came up to a second late when the disc waited for them.
- The disc heard the time only as mpv read on, and in whole pictures, so a menu over a quiet background came late, and
  a page of one picture went by in a second.
- A disc that jumped again before its first picture was taken to be over.
- PAUSE in a disc's own menu only changed its label, and a paused film heard nothing from the disc. mpv now pauses and
  goes on as the disc asks, so `pause` changes as if the app had set it, and the disc is listened to 25 times a second
  while paused too: its RESUME works, menus open over the paused film, and one that leaves it plays what comes next. A
  disc opened with `pause=yes` stays paused until the app says otherwise.

`common/kobmpv_top_menu.c` adds a property mpv lacks, `disc-top-menu`: a flag, true while `discnav menu` would be
carried out. It is false on a disc without a top menu, while the present title, playlist or menu page forbids the call, and
without menus (`bd://mpls/…`); it is unavailable, as `disc-menu-active` is, when no disc plays. In the top menu itself it is true
where the disc allows the call, which goes back to the menu's beginning. Observers hear of changes as they do for
`disc-menu-active`. `linux/test.sh <discs>` plays bodyjar's test discs (its `tools/test-discs`) to check it, the pauses above, and
that the sound track and subtitles picked in a menu are the ones that play.

They read mpv's private headers and the first field of `stream_bluray.c`'s own state, and rely on `command_init` sorting
its table once, on the playback loop calling `disc_nav_update` and on its `set_pause_state` and `mp_set_timeout`: compare them with all of that whenever `MPV_VERSION` moves. `android/test.sh` runs
`kobmpv_menus.c` between a stand-in for mpv and one for the disc.

Menus also want these of the player: `cache-pause=no` and `keep-open=no`, as one clip follows another without a new
load, `audio-buffer=1`, as mpv reads nothing ahead for the sound, and `demuxer-lavf-analyzeduration=0.1` with
`demuxer-lavf-o=max_probe_packets=1`, or FFmpeg reads a quiet background to its end before showing any of it.

## Frame pacing on Android

mpv's own `vo=mediacodec_embed` shows each picture the moment its thread wakes, so 24p lands unevenly
on the panel's refreshes: on a Pixel at 60 Hz about 100 breaks in the 2-3 cadence in 37 s, where VLC
with kobvlc's pacing has 25. `android/vo/vo_mediacodec_embed.c` takes its place, linked ahead of
`libmpv.a`, so mpv's source stays unpatched. It asks mpv for pictures ahead of time
(`vo_set_queue_params`) and hands each to MediaCodec some 80 ms early with the refresh it is due on,
picked by `android/pacing` (kobvlc's code). It builds against mpv's private headers: compare it with
mpv's own file whenever `MPV_VERSION` moves. `android/test.sh` runs the pacing against simulated
panels and clocks.

## Subtitles and menus on Android

mpv's `mediacodec_embed` draws no subtitles: the picture never passes through the GPU. Ours draws them, text and
image alike, and disc menus, into a second transparent window the app lays over the video (`Mpv.setSubtitleSurface`,
`android/subtitles`), as libVLC does, so a title with subtitles still goes straight to the screen. They have a thread of
their own: scaling one PGS line takes a Chromecast HD up to 90 ms, longer than pictures are queued ahead.
`android/test.sh` covers the window against a stand-in for `ANativeWindow`.

## A clip's last pictures on Android

FFmpeg's MediaCodec decoder can answer "send more" when it has been told there is no more, if the output's format only
becomes known then. mpv then waits for ever, and a menu's single still picture never showed.
`android/decode/last_pictures.c`, between the two by `--wrap`, asks again.

## The binding

`dev.kobbler.mpv.Mpv` mirrors mpv's client API (`mpv/client.h`): options, commands (sync
and async), typed property get/set, property observation and `waitEvent`, which one thread
drains. `setSurface` hands mpv's Android outputs the Surface as their window, `setSubtitleSurface`
the one above it. It is Java so
the AAR carries no Kotlin runtime.

## License

The binaries are GPL-3.0-or-later (mpv and FFmpeg are built with `--enable-gpl`
`--enable-version3`); the build scripts and binding are under the same terms.
