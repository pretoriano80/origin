#!/bin/bash
# One FFmpeg source and toolchain for the sound converter and seek thumbnails:
#   tools/build-ffmpeg.sh webos|desktop|windows|android-<abi>|macos|ios|iossimulator|tvos|tvsimulator seekpreview <output-directory>
#   tools/build-ffmpeg.sh webos  -> build/webos/libsbdts.so      (ARMv7 soft-float, glibc 2.17)
#   tools/build-ffmpeg.sh mac    -> build/mac/libsbdts.dylib     (the Mac preview)
# Inside: tools/dts/sbdts.c (Matroska / MP4 in, MPEG-TS segments out: video copied, a Dolby Vision profile 7 picture
# as 8.1, the chosen track decoded and encoded as AC3 or copied) over a minimal static FFmpeg (LGPL 2.1+, no GPL or nonfree parts, no network code: every read goes
# through the app's own range reader). The exact configure line, the source pin and the LGPL text are kept in
# third_party/licenses so the library can be rebuilt and relinked; it is a separate shared library for that reason
# too. Sources and build folders live in $ORIGIN_BUILD/ffmpeg.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/paths.sh"
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH CFLAGS CPPFLAGS LDFLAGS
TARGET="${1:-webos}"
LIB="${2:-dts}"
case "$LIB:$TARGET" in
  dts:webos|dts:mac) ;;
  seekpreview:webos|seekpreview:desktop|seekpreview:windows|seekpreview:android-*|\
  seekpreview:macos|seekpreview:ios|seekpreview:iossimulator|seekpreview:tvos|seekpreview:tvsimulator)
    OUTDIR="${3:?output directory}"; mkdir -p "$OUTDIR"; OUTDIR="$(cd "$OUTDIR" && pwd)" ;;
  *) echo "unsupported FFmpeg library or target: $LIB $TARGET" >&2; exit 1 ;;
esac
W="${FFMPEG_WORK:-$ORIGIN_BUILD/ffmpeg}"
mkdir -p "$W" "$ORIGIN_BUILD/src"
W="$(cd "$W" && pwd)"
VERSION=7.1.1
SHA256=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
TARBALL="$ORIGIN_BUILD/src/ffmpeg-$VERSION.tar.xz"
verified() {
  [ -f "$1" ] && echo "$SHA256  $1" | shasum -a 256 -c - >/dev/null 2>&1
}
if ! verified "$TARBALL"; then
  part="$(mktemp "$TARBALL.part.XXXXXX")"
  trap 'rm -f "$part"' EXIT
  for base in https://ffmpeg.org/releases "${FFMPEG_MIRROR:-https://distfiles.macports.org/ffmpeg}"; do
    if curl -fsSL --retry 3 --retry-all-errors --connect-timeout 15 --max-time 180 \
        "${base%/}/ffmpeg-$VERSION.tar.xz" -o "$part" && verified "$part"; then
      mv -f "$part" "$TARBALL"
      break
    fi
    echo "FFmpeg download or checksum failed at $base" >&2
  done
  verified "$TARBALL" || { echo "No verified FFmpeg $VERSION archive" >&2; exit 1; }
fi
SRC="$W/ffmpeg-$VERSION"; [ -f "$SRC/configure" ] || tar -xJf "$TARBALL" -C "$W"
B="$W/build-$VERSION-$TARGET-$LIB"; P="$W/prefix-$VERSION-$TARGET-$LIB"; mkdir -p "$B"
COMMON="--disable-autodetect --disable-shared --enable-static --enable-pic --disable-programs --disable-doc --disable-debug \
  --disable-network --disable-avdevice --disable-avfilter --disable-swscale --disable-postproc --enable-avcodec --enable-avformat \
  --enable-avutil --disable-iconv --disable-everything --enable-demuxer=matroska,mov"
case "$LIB" in
  dts)
    COMPONENTS="--enable-zlib --enable-swresample --enable-decoder=dca,truehd,mlp --enable-encoder=ac3 --enable-muxer=mpegts,adts \
      --enable-parser=dca,h264,hevc,ac3,aac,mlp --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,dca_core" ;;
  seekpreview)
    COMPONENTS="--disable-swresample --disable-pthreads --disable-vulkan --enable-decoder=h264,hevc --enable-parser=h264,hevc" ;;
esac
cc=cc
suffix=so
libs=(-lm)
link=(-Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,defs -Wl,-soname,libseekpreview.so)
XC="-O2 -ffunction-sections -fdata-sections -ffile-prefix-map=$HOME=/src"
XL=""
case "$TARGET" in
  webos)
    case "$(uname -s)-$(uname -m)" in Darwin-arm64) host=aarch64-macos;; Linux-aarch64) host=aarch64-linux;; *) host=x86_64-linux;; esac
    ZIG="${ZIG:-$ORIGIN_BUILD/zig-$host-0.17.0/zig}"
    SDK="${SDK:-$ORIGIN_BUILD/sdk/arm-webos-linux-gnueabi_sdk-buildroot/arm-webos-linux-gnueabi/sysroot}"
    ZT="-target arm-linux-gnueabi.${GLIBC:-2.17} -mcpu=cortex_a9 -mfloat-abi=softfp"   # soft-float ABI like the app
    TC="$B/tc"; mkdir -p "$TC"
    printf '#!/bin/sh\nexec "%s" cc %s "$@"\n' "$ZIG" "$ZT" > "$TC/cc"; printf '#!/bin/sh\nexec "%s" ar "$@"\n' "$ZIG" > "$TC/ar"; printf '#!/bin/sh\nexec "%s" ranlib "$@"\n' "$ZIG" > "$TC/ranlib"
    # Zig advertises NEON for C on Cortex-A9 but its assembler needs an explicit
    # FPU directive for FFmpeg's standalone .S probes and kernels.
    echo '.fpu neon' > "$TC/neon.inc"
    printf '#!/bin/sh\nexec "%s/cc" -include "%s/neon.inc" "$@"\n' "$TC" "$TC" > "$TC/as"
    chmod 755 "$TC/cc" "$TC/ar" "$TC/ranlib" "$TC/as"
    ARCH="--enable-cross-compile --arch=arm --target-os=linux --cc=$TC/cc --as=$TC/as --ar=$TC/ar --ranlib=$TC/ranlib --nm=nm"
    cc="$TC/cc"
    XC="$XC -idirafter $SDK/usr/include"
    XL="-L$SDK/usr/lib"
    OUT="$ROOT/build/webos/libsbdts.so"
    if [ "$LIB" = seekpreview ]; then
      echo '{ global: sp_*_v2; local: *; };' > "$B/exports.map"
      link=(-Wl,--gc-sections -Wl,--version-script="$B/exports.map" -Wl,--strip-all -Wl,-soname,libseekpreview.so)
    fi ;;
  mac|desktop)
    ARCH="--cc=cc"
    OUT="$ROOT/build/mac/libsbdts.dylib"
    if [ "$(uname -s)" = Darwin ]; then suffix=dylib; link=(-Wl,-dead_strip); fi ;;
  macos|ios|iossimulator|tvos|tvsimulator)   # the same systems as the app (tools/targets/macos.sh, ios.sh, tvos.sh)
    arch=arm64
    case "$TARGET" in
      macos) sdk=macosx; arch="$MAC_ARCH"; triple="$arch-apple-macos11.0"; B="$B-$arch"; P="$P-$arch"; mkdir -p "$B";;
      ios) sdk=iphoneos; triple=arm64-apple-ios15.0;;
      iossimulator) sdk=iphonesimulator; triple=arm64-apple-ios15.0-simulator;;
      tvos) sdk=appletvos; triple=arm64-apple-tvos15.0;;
      tvsimulator) sdk=appletvsimulator; triple=arm64-apple-tvos15.0-simulator;;
    esac
    cc="$(xcrun -f clang)"
    ZT="-target $triple -isysroot $(xcrun --sdk $sdk --show-sdk-path)"
    ARCH="--enable-cross-compile --arch=$arch --target-os=darwin --cc=$cc"
    XC="$XC $ZT"; XL="$ZT"
    suffix=dylib
    # shellcheck disable=SC2206
    link=($ZT -Wl,-dead_strip -Wl,-x -Wl,-exported_symbol,'_sp_*_v2' -install_name @rpath/libseekpreview.dylib) ;;
  windows)   # mingw-w64, as the app (tools/targets/windows.sh); its runtime goes inside, so the DLL needs only Windows' own
    X=x86_64-w64-mingw32
    cc="$X-gcc-posix"
    ARCH="--enable-cross-compile --arch=x86_64 --target-os=mingw32 --cc=$cc --cross-prefix=$X- --disable-w32threads"
    suffix=dll
    link=(-static -static-libgcc -Wl,--gc-sections -Wl,--strip-all); libs+=(-lbcrypt) ;;
  android-*)
    source "$ROOT/tools/android/ndk.sh"
    case "${TARGET#android-}" in
      arm64-v8a) arch=aarch64; triple=aarch64-linux-android;;
      armeabi-v7a) arch=arm; triple=armv7a-linux-androideabi;;
      x86) arch=x86; triple=i686-linux-android;;
      x86_64) arch=x86_64; triple=x86_64-linux-android;;
      *) echo "unknown Android ABI: $TARGET" >&2; exit 1;;
    esac
    cc="$NDKBIN/$triple$API-clang"
    ARCH="--enable-cross-compile --arch=$arch --target-os=android --cc=$cc --cross-prefix=$NDKBIN/llvm-"
    link+=(-Wl,-z,max-page-size=16384) ;;
esac
if [ "$LIB" = seekpreview ]; then
  XC="$XC -fvisibility=hidden"
  # Only the external x86 assembler needs NASM. Keep inline assembly and ARM SIMD.
  case "$TARGET:$(uname -m)" in
    android-x86*|windows:*|desktop:x86_64|desktop:i?86|macos:*)
      if [ "$TARGET" = macos ] && [ "$MAC_ARCH" != x86_64 ]; then :
      elif ! command -v nasm >/dev/null && ! command -v yasm >/dev/null; then
        ARCH="$ARCH --disable-x86asm"
      fi ;;
  esac
fi
CONF="$COMMON $COMPONENTS $ARCH"
if [ ! -f "$P/lib/libavformat.a" ] || [ "$(cat "$B/.conf" 2>/dev/null)" != "$CONF $XC $XL ${ZT:-} ${ZIG:-}" ]; then
  echo "== FFmpeg $VERSION ($TARGET $LIB)"
  (cd "$B" && "$SRC/configure" --prefix="$P" $CONF --extra-cflags="$XC" --extra-ldflags="$XL" >/dev/null \
    && { [ "$TARGET" != webos ] || sed -i.orig 's/#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/' config.h; } \
    && make -j"${FFMPEG_JOBS:-$JOBS}" >/dev/null && make install >/dev/null)   # (the compiler's newer libc headers make configure see a sysctl glibc 2.17 never had)
  echo "$CONF $XC $XL ${ZT:-} ${ZIG:-}" > "$B/.conf"
fi
if [ "$LIB" = seekpreview ]; then
  "$cc" -std=c11 -O2 -fPIC -shared -fvisibility=hidden -I"$P/include" -I"$ROOT/src" \
    "$ROOT/tools/seek-decoder.c" "$P/lib/libavformat.a" "$P/lib/libavcodec.a" "$P/lib/libavutil.a" \
    "${link[@]}" "${libs[@]}" -o "$OUTDIR/libseekpreview.$suffix"
  exit 0
fi
# the line a rebuild needs (local paths left out), kept beside the LGPL text
L="$ROOT/third_party/licenses"; mkdir -p "$L"
cp "$SRC/COPYING.LGPLv2.1" "$L/ffmpeg-LGPL-2.1.txt"
{ echo "FFmpeg $VERSION (LGPL 2.1 or later), linked statically into libsbdts, a shared library of its own: it can be rebuilt"
  echo "and replaced, or relinked against another FFmpeg built the same way. Source: https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"
  echo "SHA-256 $SHA256, unmodified. The converter's own source and the build recipe: tools/build-ffmpeg.sh, tools/dts/sbdts.c."
  echo; echo "configure (the TV):"; echo "  $COMMON $COMPONENTS" | sed "s#$HOME#~#g"
  echo "  --enable-cross-compile --arch=arm --target-os=linux (zig cc -target arm-linux-gnueabi.2.17 -mcpu=cortex_a9 -mfloat-abi=softfp, .fpu neon for assembly), HAVE_SYSCTL 0"
} > "$L/ffmpeg-SOURCE.txt"
# The Dolby Vision step: tools/dovi (libdovi 3.3.2, MIT, pinned in Cargo.lock) as a static library, its licenses beside
# FFmpeg's. Rust's armv7-unknown-linux-gnueabi is the soft-float ABI the app uses, built for glibc 2.17; its unwinding
# symbols come from the TV's libgcc_s. Its source paths are rewritten (the build machine's folders never travel).
case "$TARGET" in webos) RT=armv7-unknown-linux-gnueabi ;; mac) RT=$(rustc -vV | sed -n 's/^host: //p') ;; esac
DV="$ORIGIN_BUILD/dovi"
RUSTFLAGS="--remap-path-prefix=$HOME=/src --remap-path-prefix=$ROOT=/app" cargo build --manifest-path "$ROOT/tools/dovi/Cargo.toml" --locked --release --target "$RT" --target-dir "$DV/target" >/dev/null 2>&1 \
  || { echo "the Dolby Vision library didn't build (rustup target add $RT)"; exit 1; }
DOVI="$DV/target/$RT/release/libsbdovi.a"
mkdir -p "$L/dovi"
cargo metadata --manifest-path "$ROOT/tools/dovi/Cargo.toml" --locked --format-version 1 --filter-platform "$RT" 2>/dev/null | python3 -c '
import json, pathlib, shutil, sys
out = pathlib.Path(sys.argv[1]); m = json.load(sys.stdin)
used = {n["id"] for n in m["resolve"]["nodes"]}
for p in m["packages"]:
    if p["id"] not in used or p["name"] == "sbdovi": continue
    root = pathlib.Path(p["manifest_path"]).parent
    for f in root.iterdir():
        if f.is_file() and f.name.upper().startswith(("LICENSE", "COPYING", "NOTICE")): shutil.copyfile(f, out / (p["name"] + "-" + p["version"] + "-" + f.name))
' "$L/dovi"
echo "libdovi (dolby_vision 3.3.2, MIT, https://github.com/quietvoid/dovi_tool) and its dependencies, linked statically into libsbdts; their licenses are here. Exact versions: tools/dovi/Cargo.lock." > "$L/dovi/SOURCE.txt"
mkdir -p "$(dirname "$OUT")"
LIBS="$P/lib/libavformat.a $P/lib/libavcodec.a $P/lib/libswresample.a $P/lib/libavutil.a $DOVI"
if [ "$TARGET" = webos ]; then
  echo '{ global: sbd_get; local: *; };' > "$TC/exports.map"
  "$TC/cc" -std=c11 -O2 -fPIC -shared -fvisibility=hidden -D_GNU_SOURCE -I"$P/include" -I"$ROOT/src" -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app \
    "$ROOT/tools/dts/sbdts.c" $LIBS "$SDK/usr/lib/libz.so" "$SDK/lib/libgcc_s.so.1" -Wl,--gc-sections -Wl,--version-script="$TC/exports.map" -Wl,--strip-all -Wl,-soname,libsbdts.so -lpthread -lm -o "$OUT"
else
  cc -std=c11 -O2 -shared -fvisibility=hidden -D_GNU_SOURCE -I"$P/include" -I"$ROOT/src" "$ROOT/tools/dts/sbdts.c" $LIBS -lz -Wl,-dead_strip -o "$OUT"
fi
ls -l "$OUT" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'
