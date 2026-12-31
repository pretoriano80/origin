#!/bin/bash
# tests/dcache/run.sh : a Debrid film read ahead (core/dcache.c) through the real proxy and libcurl, from a server and a
# "drive" (a temporary folder) of the test's own, with small pieces. SB_ASAN=1; SB_SAN=thread for ThreadSanitizer
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
SAN="${SB_ASAN:+-fsanitize=address,undefined}"; [ -z "${SB_SAN:-}" ] || SAN="-fsanitize=$SB_SAN"
F="-std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-deprecated-declarations -O1 -g $SAN"
F="$F -I$ROOT/src -I$ROOT/third_party/cjson -I$ROOT/third_party/crypto -I$ROOT/src/platform/desktop -include target.h"
F="$F $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} -USB_HAS_USB -DSB_HAS_USB=1 -DDC_SHIFT=18 -DDC_AHEAD=8388608LL -DHPROXY_GB=20"
cc $F -Dfdatasync=slow_sync -c "$ROOT/src/core/dcache.c" -o "$OUT/dcache_t.o"
cc $F "$ROOT/tests/dcache/dcache_test.c" "$OUT/dcache_t.o" "$ROOT/src/core/hproxy.c" "$ROOT/src/core/hlsrw.c" "$ROOT/src/core/wsframe.c" \
  "$ROOT/src/core/logurl.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" \
  "$ROOT/third_party/crypto/sbcrypto.c" "$ROOT/third_party/crypto/sha256.c" "$ROOT/third_party/crypto/aes.c" \
  -lcurl -ldl -lpthread -lz -lm -o "$OUT/dcache_test"
"$OUT/dcache_test"
