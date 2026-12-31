#!/bin/bash
# The libraries the iOS and tvOS builds use, for each slice: tools/apple/build-deps.sh [slice|ios|tvos|all] (default:
# ios, the two iOS slices).
#   device       an iPhone or iPad (arm64, iOS 15 or later)
#   simulator    Xcode's iOS simulator on an Apple Silicon Mac (arm64)
#   tvos         an Apple TV (arm64, tvOS 15 or later)
#   tvsimulator  Xcode's Apple TV simulator
# Per slice, in $IB/<slice>:
#   lib/libSDL2.a          SDL's own source (the release tarball), built with its Xcode project for that SDK
#   lib/libssl.a libcrypto.a libcurl.a, include/   OpenSSL 3.5 and curl, static (the Mac's system curl has no iOS twin)
#   Frameworks/*.dylib     libmpv and its FFmpeg, libass and the rest, loaded at run time by
#                          src/platform/apple/video_apple.c from the app's Frameworks folder. iOS: media-kit's build
#                          (github.com/media-kit/libmpv-darwin-build, the "video-full" set, mpv 0.36.0), a dylib per
#                          library. tvOS: media-kit has none, so MPVKit's (github.com/mpvkit/MPVKit, release
#                          1.1.0-n9.0.2, the LGPL set: mpv 0.41.0, FFmpeg n9.0.2), which comes as static libraries:
#                          this script links them into one libmpv.dylib (mpvkit_link below), exporting only mpv's API
#   include/mpv/           mpv's headers at the same version, for building only (iOS: the files tools/macos uses;
#                          tvOS: the ones in MPVKit's Libmpv)
# Sources are pinned and checked. Needs Xcode with the iOS SDK (and the simulator SDK for that slice).
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../native-versions.sh"
source "$(dirname "${BASH_SOURCE[0]}")/../paths.sh"
unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH OBJC_INCLUDE_PATH CPPFLAGS CFLAGS CXXFLAGS LDFLAGS LIBRARY_PATH   # (Homebrew's, not the iOS SDK's)
SRC="$IB/src"; mkdir -p "$SRC"
MK_V=v0.7.3; MPV_V=v0.36.0; MPVKIT_V=1.1.0-n9.0.2; MINOS=15.0
fetch() { # url sha256 file
  [ -f "$SRC/$3" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$SRC/$3" "$1"
  echo "$2  $SRC/$3" | shasum -a 256 -c - >/dev/null || { echo "checksum mismatch: $3"; shasum -a 256 "$SRC/$3"; exit 1; }
}
fetch https://github.com/libsdl-org/SDL/releases/download/release-$SDL_V/SDL2-$SDL_V.tar.gz "$SDL_SHA256" sdl-$SDL_V.tgz
fetch https://github.com/openssl/openssl/releases/download/openssl-$OSSL_V/openssl-$OSSL_V.tar.gz "$OSSL_SHA256" openssl-$OSSL_V.tgz
fetch https://curl.se/download/curl-$CURL_V.tar.xz "$CURL_SHA256" curl-$CURL_V.txz
fetch https://github.com/media-kit/libmpv-darwin-build/releases/download/$MK_V/libmpv-libs_${MK_V}_ios-arm64-video-full.tar.gz bb6f8676172cd5d8e0dd80a8d5867ae5b082525d7ee2a7b0ba7b31b17fd3de01 mpv-device.tgz
fetch https://github.com/media-kit/libmpv-darwin-build/releases/download/$MK_V/libmpv-libs_${MK_V}_iossimulator-arm64-video-full.tar.gz 6589c0b8b90231daff2d8e86d961001de5b99feab3f55622a202bb043d9cca22 mpv-simulator.tgz
for h in client:287181025de368777fa30f6f636c1915e77cc551ffe132993528f08ff4a64ae4 render:0a93aa38bd3994f96860c1d68adafeba87c97b174456d13ec0b18a855180bd19 render_gl:7bb28b46420b7c85247ac316cec5e2146469418f03d4c78d7b268beeeb9882f2; do
  fetch https://raw.githubusercontent.com/mpv-player/mpv/$MPV_V/libmpv/${h%%:*}.h "${h#*:}" "${h%%:*}.h"
done

# tvOS: MPVKit's static libraries (name, repository of github.com/mpvkit, release, SHA-256 of the zip), the LGPL set (mpv
# built with -Dgpl=false, FFmpeg without --enable-gpl), each with tvOS slices (device arm64, simulator arm64). Libmpv
# last; the rest in link order. All 28 URLs and SHA-256 values match the binary targets in MPVKit's Package.swift
# at tag 1.1.0-n9.0.2. The GPL targets and macOS-only Libluajit are omitted.
MPVKIT_LIBS="
  Libavcodec           MPVKit             1.1.0-n9.0.2   d516e904490c711c2875dd238d7d8d9f4f46e335829cb8ee7e0e1623e952e372
  Libavdevice          MPVKit             1.1.0-n9.0.2   f29bde9d8f788337996f8b2759645a6e22e9056e4bc1e3494458193405f50a5d
  Libavformat          MPVKit             1.1.0-n9.0.2   0a840424d7a2d971687d6e96d995e21420cce1b27dae74687ff4f5f31dc36e73
  Libavfilter          MPVKit             1.1.0-n9.0.2   e764dc3b3d36abb26d6d0ae2f0c6a1de0b80a453f3ca4bf2bb6596c0f6464b19
  Libavutil            MPVKit             1.1.0-n9.0.2   0ca518d2a3eab22763310d8bcdc977494ddb3daf3dc3b73a2ed84c5eefc13f75
  Libswresample        MPVKit             1.1.0-n9.0.2   49edabb3c2e7fb97e6458f2e6a2fea66ab567b55258141e598fecfcd29cd9eeb
  Libswscale           MPVKit             1.1.0-n9.0.2   5aebc8107219d518d8e89f0af97365ff9758f91b3096a7d5c1a16e092745de39
  Libplacebo           libplacebo-build   7.360.1        2fa3d54cb81f302d6f11c7b2f509af30944381c3b11ee9d35096eb4637a6e2dd
  Libass               libass-build       0.17.5         3f4c576d2818ceb4544aa2a20e1f55846511c5e706fd19adc3ea9fd842270498
  Libfreetype          libass-build       0.17.5         496ca62488530e14b1e4624d20ee2b237c0bd675cd70c19da578a5768302d02d
  Libfribidi           libass-build       0.17.5         bc15e097b892f2f90424e4a27ba287070cc2f98a74a4da10e6d2481d15cf5ff9
  Libharfbuzz          libass-build       0.17.5         aa8e0b9ca0387dac74e3e93c86e34d11982bb013b28022d0e6966a8427a35b2e
  Libunibreak          libass-build       0.17.5         940d9833cf4477d0a260d9f2b4066125bc0ff7bbc111ac3c90e774765b77a559
  Libdav1d             libdav1d-build     1.5.3          d1a32ae6a1f0193e9f05c44c9176844af7f6d2a58cb33843f6f1b8dfd9224083
  Libuavs3d            libuavs3d-build    1.2.1-fix      bd5256081486d16c51c868d755bf70266c424b54c895269580de44ec6707f789
  Libdovi              libdovi-build      3.3.2          e693e239808350868e79c5448ef9f02e2716bc822dd8632a41a368a1eae5ca7d
  lcms2                lcms2-build        2.17.0         dc0dce0606f6ab6841a8ec5a6bd4448e2f3ef00661a050460f806c9393dc6982
  Libshaderc_combined  libshaderc-build   2025.5.0       758047b615708575b580eb960a2d083f760a29dc462d6eaa360416c946ce433b
  Libuchardet          libuchardet-build  0.0.8          ea4f548a230a755e059144657cc9e2ff563c1cdeae03974c38f8b6e1a40303fb
  Libbluray            libbluray-build    1.4.0          bc037d34e2b0b5ab7f202fb371f5fb298136cc66fdf406c2172185d06f53f18d
  gnutls               gnutls-build       3.8.11         3dbec5809339189bf9679e218c6cff387ebf8fb72745927835afc2678f5c9f4d
  hogweed              gnutls-build       3.8.11         25727c9fa67287fa0a4f4722f88bb8be669b23cd7e837e2d00870eb8a25d3f27
  nettle               gnutls-build       3.8.11         0fdf3ebf8bd7b8bc8eee837cf27261cb4c52ae520b6576a2f468656aa1691e02
  gmp                  gnutls-build       3.8.11         ad33c7a08f4cdcb9924c8f0e6d9a054dad33d7794b97667bf8b6fb2b236ae585
  Libssl               openssl-build      3.3.5          ff5ffd43d015d7285fd37e4a3145b25cbd8d2842740bd629a711c299a20e226a
  Libcrypto            openssl-build      3.3.5          593283be2a90f7fd66f6e6ed331b2f099cf403e0926fe3b4ac09a7062b793965
  MoltenVK             moltenvk-build     1.4.2          aee189c54ad7c62bf734a3dc51eb4cfad5685d1d63b0ec519ecd1b437c332418
  Libmpv               MPVKit             1.1.0-n9.0.2   1d8651bebfe467bd5408751647de692cdacb1d19ba825e11785d770bc88c3225
"
mpvkit_fetch() {
  local n r t s
  while read -r n r t s; do
    [ -n "$n" ] && fetch "https://github.com/mpvkit/$r/releases/download/$t/$n.xcframework.zip" "$s" "mpvkit-$n.zip"
  done <<< "$MPVKIT_LIBS"
  return 0
}
# One libmpv.dylib for a tvOS slice, from those archives: mpv's own objects all in (its video and audio outputs are
# found through tables), the others as far as they are used, only mpv's client API exported (so the app's own OpenSSL
# and the like never meet these), the system's libraries and frameworks left to the system.
mpvkit_link() { # slice-folder work-folder framework-slice sdk target
  local O="$1" W="$2" S="$3" sdk="$4" target="$5" n r t s f libs=() mpvlib
  rm -rf "$W/mpvkit"; mkdir -p "$W/mpvkit"
  while read -r n r t s; do
    [ -n "$n" ] || continue
    unzip -q -d "$W/mpvkit/$n" "$SRC/mpvkit-$n.zip"
    f="$W/mpvkit/$n/$n.xcframework/$S"
    if [ "$n" = MoltenVK ]; then f="$f/libMoltenVK.a"; else f="$f/$n.framework/$n"; fi
    [ -f "$f" ] || { echo "no $f in mpvkit-$n.zip"; exit 1; }
    if [ "$n" = Libmpv ]; then
      mpvlib="$f"; cp "$W/mpvkit/$n/$n.xcframework/$S/$n.framework/Headers/mpv"/{client,render,render_gl}.h "$O/include/mpv/"
    else libs+=("$f"); fi
  done <<< "$MPVKIT_LIBS"
  printf '_mpv_*\n' > "$W/mpvkit/exports.txt"
  xcrun --sdk $sdk clang -dynamiclib -arch arm64 -target "$target" -install_name @rpath/libmpv.dylib -o "$O/Frameworks/libmpv.dylib" \
    -Wl,-force_load,"$mpvlib" "${libs[@]}" -Wl,-exported_symbols_list,"$W/mpvkit/exports.txt" -Wl,-dead_strip \
    -framework AudioToolbox -framework AVFoundation -framework CoreAudio -framework CoreVideo -framework CoreFoundation \
    -framework CoreMedia -framework Metal -framework VideoToolbox -framework QuartzCore -framework OpenGLES \
    -framework Foundation -framework IOSurface -framework Security -framework CoreGraphics -framework CoreText \
    -framework UIKit -lc++ -lz -lbz2 -liconv -lexpat -lresolv -lxml2 > "$W/mpvkit-link.log" 2>&1 ||
    { tail -30 "$W/mpvkit-link.log"; echo "libmpv did not link (all of it: $W/mpvkit-link.log)"; exit 1; }
  rm -rf "$W/mpvkit"
}

build_slice() {
  local slice="$1" sdk target configure_os sdltarget deploy mpv="" mkslice=""
  case "$slice" in
    device)      sdk=iphoneos;         target="arm64-apple-ios$MINOS";                sdltarget="Static Library-iOS";  deploy=IPHONEOS_DEPLOYMENT_TARGET; mpv=device;;
    simulator)   sdk=iphonesimulator;  target="arm64-apple-ios$MINOS-simulator";      sdltarget="Static Library-iOS";  deploy=IPHONEOS_DEPLOYMENT_TARGET; mpv=simulator;;
    tvos)        sdk=appletvos;        target="arm64-apple-tvos$MINOS";               sdltarget="Static Library-tvOS"; deploy=TVOS_DEPLOYMENT_TARGET; mkslice=tvos-arm64_arm64e;;
    tvsimulator) sdk=appletvsimulator; target="arm64-apple-tvos$MINOS-simulator";     sdltarget="Static Library-tvOS"; deploy=TVOS_DEPLOYMENT_TARGET; mkslice=tvos-arm64_x86_64-simulator;;
    *) echo "unknown slice $slice (device, simulator, tvos or tvsimulator)"; exit 1;;
  esac
  configure_os=darwin64-arm64-cc
  local O="$IB/$slice" W="$IB/work/$slice" SYSROOT; SYSROOT="$(xcrun --sdk $sdk --show-sdk-path)"
  mkdir -p "$O/lib" "$O/include/mpv" "$O/Frameworks" "$W"
  [ -n "$mkslice" ] || cp "$SRC/client.h" "$SRC/render.h" "$SRC/render_gl.h" "$O/include/mpv/"

  if [ -n "$mkslice" ]; then
    local stamp; stamp="$( { printf '%s\n' "$MPVKIT_LIBS" "$target"; declare -f mpvkit_link; } | shasum -a 256 | cut -c1-16)"
    if [ ! -f "$O/Frameworks/libmpv.dylib" ] || [ "$(cat "$O/Frameworks/.mpvkit" 2>/dev/null)" != "$stamp" ]; then echo "== libmpv $slice"
      mpvkit_fetch
      rm -f "$O/Frameworks"/*.dylib "$O/Frameworks/.mpvkit"
      mpvkit_link "$O" "$W" "$mkslice" $sdk "$target"
      echo "$stamp" > "$O/Frameworks/.mpvkit"
    fi
  else
    rm -rf "$O/Frameworks"/*.dylib "$W/mpv"; mkdir -p "$W/mpv"
    if [ -n "$mpv" ]; then tar -xzf "$SRC/mpv-$mpv.tgz" -C "$W/mpv" --strip-components 1; cp "$W/mpv"/*.dylib "$O/Frameworks/"; fi
  fi

  local sdlstamp; sdlstamp="$SDL_V $(shasum -a 256 < "$ROOT/tools/apple/sdl-uiscene.patch" | cut -c1-16)"   # (a changed patch builds it again)
  if [ ! -f "$O/lib/libSDL2.a" ] || [ "$(cat "$O/.sdl-version" 2>/dev/null || true)" != "$sdlstamp" ]; then echo "== SDL $slice"
    rm -rf "$W/sdl"; mkdir -p "$W/sdl"; tar -xzf "$SRC/sdl-$SDL_V.tgz" -C "$W/sdl" --strip-components 1
    # (UIKit's scene life cycle, which an app linked against the iOS 26 or later SDK must use and SDL 2.32 does not: the
    # same change SDL3 3.4 has, in the files of SDL 2)
    patch -s -p1 -d "$W/sdl" < "$ROOT/tools/apple/sdl-uiscene.patch"
    # (the project compiles SDL_shaders_metal.metal, which needs Xcode's separate Metal Toolchain download; the shaders
    # are also kept precompiled in SDL_shaders_metal_ios.h, which the renderer uses, and the app draws with GL ES only)
    grep -v 'SDL_shaders_metal.metal in Sources' "$W/sdl/Xcode/SDL/SDL.xcodeproj/project.pbxproj" > "$W/sdl/pbx" &&
      mv "$W/sdl/pbx" "$W/sdl/Xcode/SDL/SDL.xcodeproj/project.pbxproj"
    xcodebuild -project "$W/sdl/Xcode/SDL/SDL.xcodeproj" -target "$sdltarget" -configuration Release -sdk $sdk \
      ARCHS=arm64 ONLY_ACTIVE_ARCH=NO $deploy=$MINOS SYMROOT="$W/sdl/out" CODE_SIGNING_ALLOWED=NO \
      build > "$W/sdl.log" 2>&1 || { tail -30 "$W/sdl.log"; echo "SDL did not build (all of it: $W/sdl.log)"; exit 1; }
    cp "$W/sdl/out/Release-$sdk/libSDL2.a" "$O/lib/"
    mkdir -p "$O/include/SDL2"; cp "$W/sdl/include"/*.h "$O/include/SDL2/"
    echo "$sdlstamp" > "$O/.sdl-version"
  fi

  if [ ! -f "$O/lib/libssl.a" ] || [ "$(cat "$O/.openssl-version" 2>/dev/null || true)" != "$OSSL_V" ]; then echo "== OpenSSL $slice"
    rm -rf "$W/openssl"; mkdir -p "$W/openssl"; tar -xzf "$SRC/openssl-$OSSL_V.tgz" -C "$W/openssl" --strip-components 1
    # (the generic arm64 target with this slice's own -target: OpenSSL's iossimulator one builds for x86_64 or for iOS itself)
    (cd "$W/openssl" && CC="$(xcrun -f clang) -target $target -isysroot $SYSROOT" ./Configure $configure_os no-shared no-tests no-docs no-apps no-dso no-engine \
       --prefix="$O" --libdir=lib && make -j"$JOBS" build_libs && make install_dev) > "$W/openssl.log" 2>&1 ||
      { tail -30 "$W/openssl.log"; echo "OpenSSL did not build (all of it: $W/openssl.log)"; exit 1; }
    echo "$OSSL_V" > "$O/.openssl-version"
  fi

  if [ ! -f "$O/lib/libcurl.a" ] || [ "$(cat "$O/.curl-version" 2>/dev/null || true)" != "$CURL_V" ]; then echo "== curl $slice"
    rm -rf "$W/curl"; mkdir -p "$W/curl"; tar -xJf "$SRC/curl-$CURL_V.txz" -C "$W/curl" --strip-components 1
    (cd "$W/curl" && PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$O/lib/pkgconfig" CC="$(xcrun -f clang) -target $target -isysroot $SYSROOT" CFLAGS="-O2" \
       ./configure --host=arm64-apple-darwin --prefix="$O" --disable-shared --enable-static --with-openssl="$O" \
       --without-libpsl --without-libidn2 --without-nghttp2 --without-brotli --without-zstd --without-libssh2 \
       --disable-ldap --disable-ldaps --disable-manual --disable-docs --disable-ntlm --disable-rtsp \
       --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smtp --disable-gopher \
       --disable-mqtt --disable-smb --disable-ftp --disable-file --with-ca-bundle=/dev/null --with-ca-path=/dev/null &&
       make -j"$JOBS" && make install) > "$W/curl.log" 2>&1 ||
      { tail -30 "$W/curl.log"; echo "curl did not build (all of it: $W/curl.log)"; exit 1; }
    echo "$CURL_V" > "$O/.curl-version"
  fi
  echo "deps in $O: SDL $SDL_V, libmpv $([ -n "$mpv" ] && echo "$MPV_V (media-kit $MK_V)" || echo "0.41.0 (MPVKit $MPVKIT_V)"), OpenSSL $OSSL_V, curl $CURL_V, $(ls "$O/Frameworks" | wc -l | tr -d ' ') dylibs"
}

case "${1:-ios}" in
  ios) build_slice device; build_slice simulator;;
  tvos) build_slice tvos; build_slice tvsimulator;;
  all) build_slice device; build_slice simulator; build_slice tvos; build_slice tvsimulator;;
  *) build_slice "$1";;
esac
