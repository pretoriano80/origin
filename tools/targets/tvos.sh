# tvOS, 15 or later, sideloaded: Origin, the binary in Origin.app (packaging/tvos/pack.sh). Sourced by tools/build.sh.
# TVOS_SLICE=device (default: an Apple TV, arm64) or simulator (Xcode's, on an Apple Silicon Mac). Needs
# tools/apple/build-deps.sh tvos (or tvsimulator) first. SDL, curl and OpenSSL are linked static. libmpv is not linked: it
# is Frameworks/libmpv.dylib in the package (MPVKit's mpv, tools/apple/build-deps.sh), which video_apple.c loads at run time.
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH OBJC_INCLUDE_PATH CPPFLAGS LIBRARY_PATH
TVOS_SLICE="${TVOS_SLICE:-device}"
case "$TVOS_SLICE" in
  device) SDKNAME=appletvos; TRIPLE=arm64-apple-tvos15.0; IBSLICE=tvos;;
  simulator) SDKNAME=appletvsimulator; TRIPLE=arm64-apple-tvos15.0-simulator; IBSLICE=tvsimulator;;
  *) echo "TVOS_SLICE is device or simulator"; exit 1;;
esac
IBS="$IB/$IBSLICE"
SYSROOT="$(xcrun --sdk $SDKNAME --show-sdk-path)"
CC="${HOSTCC:-$(xcrun -f clang)}"; WEBPCC="$CC"; CXX="${HOSTCXX:-$(xcrun -f clang++)}"; AR=ar
PLAT=tvos
PLAT_SHARED=apple   # video_apple.c, plat_apple.c, mem_apple.c: what macOS, iOS and tvOS share
B="$BUILD_ROOT/tvos-$TVOS_SLICE$BSUF"
OPT="$OPT -target $TRIPLE -isysroot $SYSROOT"
MODULES_OFF="core/usb.c core/cast.c core/castlink.c"
webp_skip() { case "$1" in *_sse*) return 0;; esac; return 1; }
[ -f "$IBS/lib/libSDL2.a" ] || { echo "no $IBS/lib/libSDL2.a: run tools/apple/build-deps.sh $IBSLICE"; exit 1; }
TFLAGS="-DGL_SILENCE_DEPRECATION -I$IBS/include -Wno-sign-compare -Wno-unused-function -Wno-deprecated-declarations"
LIBS="-L$IBS/lib -lSDL2 -lcurl -lssl -lcrypto -liconv -lz -lc++ -framework UIKit -framework Foundation \
  -framework OpenGLES -framework QuartzCore -framework MediaPlayer -framework CoreGraphics -framework CoreAudio -framework AudioToolbox \
  -framework AVFoundation -framework AVKit -framework GameController -framework CoreHaptics -framework CoreMedia -framework CoreVideo \
  -framework CoreBluetooth -framework Metal -framework ImageIO -framework CoreText -framework UniformTypeIdentifiers \
  -framework CoreFoundation -Wl,-rpath,@executable_path/Frameworks"

link_app() {
  $CXX $OPT -o "$B/Origin" "${OBJS[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" $LIBS -Wl,-dead_strip \
    -Wl,-headerpad_max_install_names
  ls -l "$B/Origin" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'
}
