# iOS, 15 or later, sideloaded: Origin, the binary in Origin.app (packaging/ios/pack.sh). Sourced by tools/build.sh.
# IOS_SLICE=device (default: an iPhone or iPad, arm64) or simulator (Xcode's, on an Apple Silicon Mac). Needs
# tools/apple/build-deps.sh <slice> first. SDL, curl and OpenSSL are linked static; libmpv is loaded at run time from the
# app's Frameworks folder (video_apple.c), so only its headers are used here.
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH OBJC_INCLUDE_PATH CPPFLAGS LIBRARY_PATH
IOS_SLICE="${IOS_SLICE:-device}"
case "$IOS_SLICE" in
  device) SDKNAME=iphoneos; TRIPLE=arm64-apple-ios15.0;;
  simulator) SDKNAME=iphonesimulator; TRIPLE=arm64-apple-ios15.0-simulator;;
  *) echo "IOS_SLICE is device or simulator"; exit 1;;
esac
IBS="$IB/$IOS_SLICE"
SYSROOT="$(xcrun --sdk $SDKNAME --show-sdk-path)"
CC="${HOSTCC:-$(xcrun -f clang)}"; WEBPCC="$CC"; CXX="${HOSTCXX:-$(xcrun -f clang++)}"; AR=ar
PLAT=ios
PLAT_SHARED=apple   # video_apple.c, plat_apple.c, mem_apple.c: what macOS, iOS and tvOS share
B="$BUILD_ROOT/ios-$IOS_SLICE$BSUF"
OPT="$OPT -target $TRIPLE -isysroot $SYSROOT"
MODULES_OFF="core/usb.c core/cast.c core/castlink.c"
webp_skip() { case "$1" in *_sse*) return 0;; esac; return 1; }
[ -f "$IBS/lib/libSDL2.a" ] || { echo "no $IBS/lib/libSDL2.a: run tools/apple/build-deps.sh $IOS_SLICE"; exit 1; }
TFLAGS="-DGL_SILENCE_DEPRECATION -I$IBS/include -Wno-sign-compare -Wno-unused-function -Wno-deprecated-declarations"
LIBS="-L$IBS/lib -lSDL2 -lcurl -lssl -lcrypto -liconv -lz -lc++ -framework UIKit -framework SafariServices -framework Foundation \
  -framework OpenGLES -framework QuartzCore -framework MediaPlayer -framework CoreGraphics -framework CoreAudio -framework AudioToolbox \
  -framework AVFoundation -framework AVKit -framework CoreMotion -framework CoreHaptics -framework GameController -framework CoreMedia \
  -framework CoreVideo -framework CoreBluetooth -framework Metal -framework ImageIO -framework CoreText \
  -framework UniformTypeIdentifiers -framework CoreFoundation -Wl,-rpath,@executable_path/Frameworks"

link_app() {
  $CXX $OPT -o "$B/Origin" "${OBJS[@]}" "$B/tp/libass.a" "$B/tp/libtp.a" $LIBS -Wl,-dead_strip \
    -Wl,-headerpad_max_install_names
  ls -l "$B/Origin" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'
}
