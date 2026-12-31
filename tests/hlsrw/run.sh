#!/bin/bash
# tests/hlsrw/run.sh : builds the HLS playlist rewrite test (the header proxy's addresses) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  -I"$ROOT/third_party/crypto" "$ROOT/tests/hlsrw/hlsrw_test.c" "$ROOT/src/core/hlsrw.c" "$ROOT/src/core/wsframe.c" \
  "$ROOT/third_party/crypto/sbcrypto.c" "$ROOT/third_party/crypto/sha256.c" "$ROOT/third_party/crypto/aes.c" -o "$ROOT/build/hlsrw_test"
"$ROOT/build/hlsrw_test"
# the proxy itself, over sockets (needs libcurl and SDL2's headers, like tests/usenet)
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-deprecated-declarations -O1 -g \
  ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" -I"$ROOT/third_party/crypto" \
  -I"$ROOT/src/platform/desktop" -include target.h $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} "$ROOT/tests/hlsrw/proxy_test.c" "$ROOT/src/core/logurl.c" \
  "$ROOT/src/core/hproxy.c" "$ROOT/src/core/dcache.c" "$ROOT/src/core/hlsrw.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" "$ROOT/third_party/crypto/sbcrypto.c" "$ROOT/src/core/wsframe.c" \
  "$ROOT/third_party/crypto/sha256.c" "$ROOT/third_party/crypto/aes.c" -lcurl -ldl -lpthread -lz -lm -o "$ROOT/build/hlsrw_proxy_test"
"$ROOT/build/hlsrw_proxy_test"
