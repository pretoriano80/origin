#!/bin/bash
# Builds the torrent engine library the app loads when a torrent is first played:
#   tools/build-engine.sh webos  -> build/webos/libsbengine.so     (ARMv7 soft-float, glibc, libc++ inside; ENGINE_OUT= elsewhere)
#   tools/build-engine.sh tizen -> $BUILD_ROOT/tizen/libsbengine.so (ARMv7 soft-float)
#   tools/build-engine.sh mac    -> build/mac/libsbengine.dylib    (the Mac; MAC_ARCH=x86_64: build/mac-x86_64/, Intel Macs)
#   tools/build-engine.sh windows -> $WB/engine/libsbengine.dll    (x64, mingw-w64)
#   tools/build-engine.sh android-<abi> -> $AB/engine/<abi>/libsbengine.so   (arm64-v8a, armeabi-v7a, x86; where the APK build reads it)
# Engine: github.com/NuvioMedia/nuvio-engine (GPL-3.0) at a pinned commit, libtorrent 2.0.12, Boost
# 1.86, plus tools/engine/engine.patch (streaming window that frees far pieces from flash, live rate
# limits, verified pieces served from disk in 256 KB reads, no UPnP/NAT-PMP, a window that scales down to
# 24 MB and can change while playing, libtorrent settings by name, payload deleted with its torrent). No OpenSSL: peer encryption works,
# HTTPS trackers do not. Sources and build folders live in $ORIGIN_BUILD/engine.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/paths.sh"
TARGET="${1:-webos}"
DEFAULT_WORK="$ORIGIN_BUILD/engine"
[ "$TARGET" != tizen ] || DEFAULT_WORK="$ORIGIN_BUILD/engine-tizen"
W="${ENGINE_WORK:-$DEFAULT_WORK}"; mkdir -p "$W"
case "$(uname -s)-$(uname -m)" in Darwin-arm64) ZIGHOST=aarch64-macos;; Linux-aarch64) ZIGHOST=aarch64-linux;; *) ZIGHOST=x86_64-linux;; esac
ZIG="${ZIG:-$ORIGIN_BUILD/zig-$ZIGHOST-0.17.0/zig}"
# (the engine's own floor, said before anything is downloaded; Ubuntu 22.04 has 3.22)
CMV="$(cmake --version 2>/dev/null | sed -n '1s/[^0-9]*\([0-9.]*\).*/\1/p')"
[ "$(printf '%s\n' 3.24 "${CMV:-0}" | sort -V | head -1)" = 3.24 ] ||
  { echo "CMake 3.24 or later is needed, this is ${CMV:-none}: pip install --user cmake, and ~/.local/bin first in PATH" >&2; exit 1; }
COMMIT=99a18601fa12858cc8c62576dc72b87edbd81b9a
SRC="$W/src"
if [ ! -d "$SRC/.git" ]; then git clone -q --no-checkout https://github.com/NuvioMedia/nuvio-engine "$SRC"; fi
git -C "$SRC" checkout -q "$COMMIT"; git -C "$SRC" reset -q --hard "$COMMIT"; git -C "$SRC" clean -qfd -- src include tests cmake
git -C "$SRC" apply --whitespace=nowarn "$ROOT/tools/engine/engine.patch"
# Windows without OpenSSL, as on webOS and Android: peer encryption works, HTTPS trackers do not (the engine's Windows
# branch would require OpenSSL for its certificate check, which only an OpenSSL build of libtorrent calls)
if [ "${1:-}" = windows ]; then git -C "$SRC" apply --whitespace=nowarn "$ROOT/tools/engine/windows.patch"; sed -i 's/^    elseif(WIN32)$/    elseif(WIN32 AND NUVIO_ENGINE_WINDOWS_OPENSSL)/' "$SRC/CMakeLists.txt"; grep -q "WIN32 AND NUVIO_ENGINE_WINDOWS_OPENSSL" "$SRC/CMakeLists.txt" || { echo "engine CMakeLists changed: the Windows OpenSSL branch was not found"; exit 1; }; fi
DEPS="${ENGINE_DEPS:-$W/deps}"; mkdir -p "$DEPS"
if [ ! -f "$DEPS/nuvio_boost-src/boost/version.hpp" ]; then
  curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$DEPS/boost.tar.bz2" https://archives.boost.io/release/1.86.0/source/boost_1_86_0.tar.bz2
  echo "1bed88e40401b2cb7a1f76d4bab499e352fa4d0c5f31c0dbae64e24d34d7513b  $DEPS/boost.tar.bz2" | shasum -a 256 -c -
  rm -rf "$DEPS/nuvio_boost-src"; mkdir -p "$DEPS/nuvio_boost-src"; tar -xjf "$DEPS/boost.tar.bz2" -C "$DEPS/nuvio_boost-src" --strip-components 1; rm -f "$DEPS/boost.tar.bz2"
fi
LT_COMMIT=740a0b9aeabe00e762cc0efe4a0f27593db2550b
LT_SRC="$DEPS/nuvio_libtorrent-src"
if [ ! -d "$LT_SRC/.git" ]; then
  git clone -q --no-checkout https://github.com/arvidn/libtorrent.git "$LT_SRC"
  git -C "$LT_SRC" checkout -q --detach "$LT_COMMIT"
  git -C "$LT_SRC" submodule update -q --init --checkout deps/try_signal
fi
# Check reused dependencies too. The pinned libtorrent tree records the try_signal gitlink.
if [ "$(git -C "$LT_SRC" rev-parse HEAD)" != "$LT_COMMIT" ] ||
   ! git -C "$LT_SRC" submodule status deps/try_signal | grep -q '^ '; then
  echo "libtorrent source in $LT_SRC must match the pinned checkout and deps/try_signal gitlink" >&2
  exit 1
fi
case "$TARGET" in
  webos) ZT="-target arm-linux-gnueabi.${GLIBC:-2.17} -mcpu=cortex_a9-neon -mfloat-abi=softfp"; OUT="${ENGINE_OUT:-$ROOT/build/webos/libsbengine.so}"; SYS=Linux; PROC=arm ;;   # soft-float ABI like the app; this compiler drops NEON from the assembler there, so libtorrent takes its portable paths
  tizen) ZT="-target arm-linux-gnueabi.2.24 -mcpu=cortex_a9-neon -mfloat-abi=softfp"; OUT="$BUILD_ROOT/tizen/libsbengine.so"; SYS=Linux; PROC=arm ;;
  mac)   ZT=""; OUT="$ROOT/build/mac$MSUF/libsbengine.dylib"; SYS=Darwin; PROC="${MAC_ARCH/arm64/aarch64}"; ESUF="$MSUF" ;;
  android-*) ABI="${TARGET#android-}"; OUT="${ENGINE_OUT:-$AB/engine/$ABI/libsbengine.so}"; source "$ROOT/tools/android/ndk.sh" ;;   # arm64-v8a, armeabi-v7a, x86 (the emulator)
  windows) OUT="${ENGINE_OUT:-${WB:-$HOME/wbuild}/engine/libsbengine.dll}"; SYS=Windows; PROC=x86_64 ;;   # mingw-w64 (posix threads), as the app
  *) echo "unknown target $TARGET"; exit 1 ;;
esac
TC="$W/tc-$TARGET${ESUF:-}"; mkdir -p "$TC"
if [[ "$TARGET" == android-* ]]; then   # the NDK's own toolchain file; its clang links the library
  case "$ABI" in arm64-v8a) TRIPLE=aarch64-linux-android;; armeabi-v7a) TRIPLE=armv7a-linux-androideabi;; x86) TRIPLE=i686-linux-android;; x86_64) TRIPLE=x86_64-linux-android;; *) echo "unknown ABI $ABI"; exit 1;; esac
  printf '#!/bin/sh
exec "%s" --target=%s%s "$@"
' "$NDKBIN/clang++" "$TRIPLE" "$API" > "$TC/c++"; chmod 755 "$TC/c++"
  printf 'include("%s")
' "$NDK/build/cmake/android.toolchain.cmake" > "$TC/toolchain.cmake"
  TCX=(-DANDROID_ABI="$ABI" -DANDROID_PLATFORM="android-$API" -DANDROID_STL=c++_static)
elif [ "$TARGET" = windows ]; then
TCX=(); X=x86_64-w64-mingw32
for t in cc:gcc-posix c++:g++-posix ar:ar ranlib:ranlib; do printf '#!/bin/sh\nexec %s-%s "$@"\n' "$X" "${t#*:}" > "$TC/${t%%:*}"; chmod 755 "$TC/${t%%:*}"; done
cat > "$TC/toolchain.cmake" <<T
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER $TC/cc)
set(CMAKE_CXX_COMPILER $TC/c++)
set(CMAKE_RC_COMPILER $X-windres)
set(CMAKE_AR $TC/ar)
set(CMAKE_RANLIB $TC/ranlib)
set(CMAKE_FIND_ROOT_PATH /usr/$X)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
T
else
TCX=()   # (empty arrays below are written ${A[@]+"${A[@]}"}: macOS's bash 3.2 calls them unbound under set -u)
printf '#!/bin/sh\nexec "%s" cc %s "$@"\n' "$ZIG" "$ZT" > "$TC/cc"; printf '#!/bin/sh\nexec "%s" c++ %s "$@"\n' "$ZIG" "$ZT" > "$TC/c++"
printf '#!/bin/sh\nexec "%s" ar "$@"\n' "$ZIG" > "$TC/ar"; printf '#!/bin/sh\nexec "%s" ranlib "$@"\n' "$ZIG" > "$TC/ranlib"
if [ "$TARGET" = mac ]; then   # Apple's compiler: the macOS SDK's frameworks, and the macOS package's oldest system (not this Mac's)
  printf '#!/bin/sh\nexec clang -arch %s -mmacosx-version-min=11.0 "$@"\n' "$MAC_ARCH" > "$TC/cc"; printf '#!/bin/sh\nexec clang++ -arch %s -mmacosx-version-min=11.0 "$@"\n' "$MAC_ARCH" > "$TC/c++"
  printf '#!/bin/sh\nexec ar "$@"\n' > "$TC/ar"; printf '#!/bin/sh\nexec ranlib "$@"\n' > "$TC/ranlib"
fi
chmod 755 "$TC/cc" "$TC/c++" "$TC/ar" "$TC/ranlib"
cat > "$TC/toolchain.cmake" <<T
set(CMAKE_SYSTEM_NAME $SYS)
set(CMAKE_SYSTEM_PROCESSOR $PROC)
set(CMAKE_C_COMPILER $TC/cc)
set(CMAKE_CXX_COMPILER $TC/c++)
set(CMAKE_AR $TC/ar)
set(CMAKE_RANLIB $TC/ranlib)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
T
fi
B="$W/build-$TARGET${ESUF:-}"
SSL=(-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON); SSLLIB=()
if [ "$TARGET" = mac ]; then OSSL="${ENGINE_OPENSSL:-$MB/openssl}"; [ -f "$OSSL/lib/libssl.a" ] || { [ "$MAC_ARCH" = arm64 ] || { echo "no Intel OpenSSL in $OSSL: MAC_ARCH=x86_64 tools/macos/build-deps.sh (Homebrew's is arm64)"; exit 1; }; OSSL="$(brew --prefix openssl@3)"; }; SSL=(-DOPENSSL_ROOT_DIR="$OSSL"); SSLLIB=("$OSSL/lib/libssl.a" "$OSSL/lib/libcrypto.a"); export PKG_CONFIG_PATH="$OSSL/lib/pkgconfig"; fi   # the engine needs it on macOS (system trust store)
FL="-ffunction-sections -fdata-sections -fvisibility=hidden -fvisibility-inlines-hidden -D_LARGEFILE64_SOURCE -D_LARGEFILE_SOURCE -D_FILE_OFFSET_BITS=64 -ffile-prefix-map=$W=/engine -ffile-prefix-map=$HOME=/src -ffile-prefix-map=$ROOT=/app"   # no local paths in the library (source names in asserts)
if [[ "$TARGET" == android-* ]]; then FL="$FL -fexperimental-library"; fi   # the NDK's libc++ 18 keeps std::stop_token behind it
if [ "$TARGET" = windows ]; then FL="$FL -DESTALE=10070"; fi   # (mingw has no ESTALE: Winsock's WSAESTALE; it only marks a vanished drive)
if [ "$TARGET" = mac ]; then mkdir -p "$W/ossl3$ESUF"; ln -sfn "$OSSL/include/openssl" "$W/ossl3$ESUF/openssl"; FL="$FL -I$W/ossl3$ESUF"; fi   # OpenSSL 3 ahead of the compiler's own /opt/homebrew/include (OpenSSL 4 there does not build the pinned libtorrent; the same folder given twice is dropped, hence the link)
CXXFL="$FL"
if [ "$TARGET" = windows ]; then CXXFL="$CXXFL -fno-declone-ctor-dtor"; fi   # GCC 16 can leave unresolved C4 symbols when decloning
[ "$TARGET" = mac ] && [ -n "${ENGINE_MAC_PREBUILT:-}" ] || cmake -S "$SRC" -B "$B" -G Ninja -DNUVIO_ENGINE_ENABLE_LIBTORRENT=ON -DNUVIO_ENGINE_BUILD_TESTS=OFF \
  -DFETCHCONTENT_SOURCE_DIR_NUVIO_BOOST="$DEPS/nuvio_boost-src" -DFETCHCONTENT_SOURCE_DIR_NUVIO_LIBTORRENT="$LT_SRC" \
  -DCMAKE_TOOLCHAIN_FILE="$TC/toolchain.cmake" ${TCX[@]+"${TCX[@]}"} -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  "${SSL[@]}" -DCMAKE_DISABLE_FIND_PACKAGE_GnuTLS=ON -DCMAKE_DISABLE_FIND_PACKAGE_LibGcrypt=ON \
  -DCMAKE_C_FLAGS="$FL" -DCMAKE_CXX_FLAGS="$CXXFL" >/dev/null
if [ "$TARGET" = mac ] && [ -n "${ENGINE_MAC_PREBUILT:-}" ]; then B="$ENGINE_MAC_PREBUILT"   # the Mac preview only: archives built earlier (Homebrew's newer OpenSSL no longer compiles the pinned libtorrent)
else ninja -j "${ENGINE_JOBS:-4}" -C "$B" nuvio_engine; fi   # a few jobs: the Mac stays usable
mkdir -p "$(dirname "$OUT")"
LT="$B/_deps/nuvio_libtorrent-build/libtorrent-rasterbar.a"
if [ "$TARGET" = windows ]; then   # a DLL that exports sbe_get alone (the .def), the C++ runtime and winpthreads linked in
  printf 'LIBRARY libsbengine.dll\nEXPORTS\n  sbe_get\n' > "$TC/sbengine.def"
  "$TC/c++" -std=c++20 -Os $CXXFL -shared -I"$SRC/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" "$TC/sbengine.def" \
    "$B/nuvio_engine.a" "$LT" -static -static-libgcc -static-libstdc++ -Wl,--gc-sections -s \
    -lws2_32 -lmswsock -liphlpapi -lbcrypt -lcrypt32 -ladvapi32 -ldbghelp -o "$OUT"
elif [ "$TARGET" = webos ]; then   # symbols kept in libsbengine.so.dbg (an engine crash's pc resolves against it; zig keeps the symbol table only with -g), the same link stripped beside it
  echo '{ global: sbe_get; local: *; };' > "$TC/exports.map"
  "$TC/c++" -std=c++20 -Os -fPIC $FL -g -shared -I"$SRC/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" \
    "$B/libnuvio_engine.a" "$LT" -Wl,--gc-sections -Wl,-T,"$ROOT/tools/webos-relocs.ld" -Wl,--version-script="$TC/exports.map" -Wl,-soname,libsbengine.so -lpthread -o "$OUT.dbg"
  python3 "$ROOT/tools/elfstrip.py" "$OUT.dbg" "$OUT" && chmod +x "$OUT"
  python3 "$ROOT/tools/relocs-check.py" "$OUT"   # (webOS 3 starts it only with its two relocation tables together)
elif [ "$TARGET" = tizen ]; then
  echo '{ global: sbe_get; local: *; };' > "$TC/exports.map"
  "$TC/c++" -std=c++20 -Os -fPIC $FL -shared -I"$SRC/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" \
    "$B/libnuvio_engine.a" "$LT" -Wl,--gc-sections -Wl,--no-undefined -Wl,--hash-style=both \
    -Wl,--version-script="$TC/exports.map" -Wl,-soname,libsbengine.so -lpthread -o "$OUT.dbg"
  python3 "$ROOT/tools/elfstrip.py" "$OUT.dbg" "$OUT"
  python3 "$ROOT/packaging/tizen/check-elf.py" --engine "$OUT"
elif [[ "$TARGET" == android-* ]]; then
  echo '{ global: sbe_get; local: *; };' > "$TC/exports.map"
  "$TC/c++" -std=c++20 -Os -fPIC $FL -shared -I"$SRC/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" \
    "$B/libnuvio_engine.a" "$LT" -Wl,--gc-sections -Wl,--version-script="$TC/exports.map" -Wl,--strip-all -Wl,-soname,libsbengine.so -static-libstdc++ -Wl,-z,max-page-size=16384 -o "$OUT"
else
  "$TC/c++" -std=c++20 -Os $FL -shared -I"$SRC/include" -I"$ROOT/src" "$ROOT/tools/engine/sbengine.cpp" \
    "$B/libnuvio_engine.a" "$LT" ${SSLLIB[@]+"${SSLLIB[@]}"} -framework Security -framework CoreFoundation -framework SystemConfiguration \
    -Wl,-dead_strip -Wl,-exported_symbol,_sbe_get -Wl,-install_name,@rpath/libsbengine.dylib -Wl,-x -o "$OUT"   # (sbe_get alone; no path of this Mac inside)
fi
ls -l "$OUT"
