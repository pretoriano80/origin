#!/bin/bash
# The native libraries the Android build links against, per ABI, with the NDK (run in Linux or WSL):
#   SDL2 (libSDL2.so, and its Java sources for the Gradle project), mbedTLS (static), curl (libcurl.so over mbedTLS).
# Output: $AB/deps/<abi>/{include,lib}, $AB/deps/sdl-java. Sources are pinned and checked.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../native-versions.sh"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
AB="${AB:-$HOME/abuild}"; source "$ROOT/tools/android/ndk.sh"
ABIS="${ABIS:-arm64-v8a armeabi-v7a x86}"
SRC="$AB/src"; mkdir -p "$SRC"
fetch() { # url sha256 file
  [ -f "$SRC/$3" ] || curl -fsSL --retry 5 --retry-all-errors --retry-delay 10 -o "$SRC/$3" "$1"
  if [ -z "$2" ]; then sha256sum "$SRC/$3"; return; fi
  echo "$2  $SRC/$3" | sha256sum -c - >/dev/null || { echo "checksum mismatch: $3"; sha256sum "$SRC/$3"; exit 1; }
}
fetch https://github.com/libsdl-org/SDL/releases/download/release-$SDL_V/SDL2-$SDL_V.tar.gz "${SDL_SHA:-$SDL_SHA256}" sdl-$SDL_V.tgz
fetch https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$MBED_V/mbedtls-$MBED_V.tar.bz2 "${MBED_SHA:-$MBED_SHA256}" mbedtls-$MBED_V.tbz
fetch https://curl.se/download/curl-$CURL_V.tar.xz "${CURL_SHA:-$CURL_SHA256}" curl-$CURL_V.txz
for p in sdl:sdl-$SDL_V.tgz:SDL2-$SDL_V mbedtls:mbedtls-$MBED_V.tbz:mbedtls-$MBED_V curl:curl-$CURL_V.txz:curl-$CURL_V; do
  IFS=: read -r n f d <<<"$p"; [ -d "$SRC/$d" ] || tar -xf "$SRC/$f" -C "$SRC"; done
mkdir -p "$AB/deps"; rm -rf "$AB/deps/sdl-java"; cp -r "$SRC/SDL2-$SDL_V/android-project/app/src/main/java" "$AB/deps/sdl-java"
# mbedTLS is built with its locks, which are off by default. The app opens many connections at the same time from its own
# threads, and since 8.18 curl keeps one random generator for all of them and counts on these locks: without them two
# TLS handshakes at the same moment damage the memory, and the app closes or a connection fails with error 35. They are
# set in the header itself, as curl is built against it and the size of mbedTLS's structures depends on them.
MBED_B="$MBED_V-locks"
for o in MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD; do
  grep -q "^#define $o\$" "$SRC/mbedtls-$MBED_V/include/mbedtls/mbedtls_config.h" || python3 "$SRC/mbedtls-$MBED_V/scripts/config.py" -f "$SRC/mbedtls-$MBED_V/include/mbedtls/mbedtls_config.h" set $o
done
TCF="$NDK/build/cmake/android.toolchain.cmake"
for ABI in $ABIS; do
  O="$AB/deps/$ABI"; mkdir -p "$O"
  C=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$TCF" -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DANDROID_ABI=$ABI -DANDROID_PLATFORM=android-$API -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$O" -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
  if [ ! -f "$O/lib/libSDL2.so" ] || [ "$(cat "$O/.sdl-version" 2>/dev/null || true)" != "$SDL_V" ]; then echo "== SDL2 $ABI"
    cmake -S "$SRC/SDL2-$SDL_V" -B "$AB/b/sdl-$SDL_V-$ABI" "${C[@]}" -DSDL_STATIC=OFF -DSDL_SHARED=ON -DSDL_TEST=OFF >/dev/null
    ninja -C "$AB/b/sdl-$SDL_V-$ABI" install >/dev/null; echo "$SDL_V" > "$O/.sdl-version"; fi
  if [ ! -f "$O/lib/libmbedtls.a" ] || [ "$(cat "$O/.mbed-version" 2>/dev/null || true)" != "$MBED_B" ]; then echo "== mbedTLS $ABI"
    cmake -S "$SRC/mbedtls-$MBED_V" -B "$AB/b/mbed-$MBED_B-$ABI" "${C[@]}" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF >/dev/null
    ninja -C "$AB/b/mbed-$MBED_B-$ABI" install >/dev/null; echo "$MBED_B" > "$O/.mbed-version"; fi
  if [ ! -f "$O/lib/libcurl.so" ] || [ "$(cat "$O/.curl-version" 2>/dev/null || true)" != "$CURL_V-mbed-$MBED_B" ]; then echo "== curl $ABI"
    cmake -S "$SRC/curl-$CURL_V" -B "$AB/b/curl-$CURL_V-mbed-$MBED_B-$ABI" "${C[@]}" -DBUILD_SHARED_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF \
      -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DMBEDTLS_INCLUDE_DIR="$O/include" -DMBEDTLS_LIBRARY="$O/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$O/lib/libmbedx509.a" -DMBEDCRYPTO_LIBRARY="$O/lib/libmbedcrypto.a" \
      -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_NGHTTP2=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_LIBIDN2=OFF -DCURL_DISABLE_LDAP=ON -DENABLE_THREADED_RESOLVER=ON -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none >/dev/null
    ninja -C "$AB/b/curl-$CURL_V-mbed-$MBED_B-$ABI" install >/dev/null; echo "$CURL_V-mbed-$MBED_B" > "$O/.curl-version"; fi
  grep -q '^#define MBEDTLS_THREADING_PTHREAD$' "$O/include/mbedtls/mbedtls_config.h" || { echo "mbedTLS has no locks: $ABI"; exit 1; }
  ls "$O/lib" | tr '\n' ' '; echo
done
echo DEPS_OK
