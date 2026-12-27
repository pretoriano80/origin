#!/bin/sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
CC="${CC:-cc}"
CFLAGS="-std=c11 -D_GNU_SOURCE -D_DEFAULT_SOURCE -DSB_HAS_USB=1 -DSB_HAS_DTS=0 -DHPROXY_CACHE_TEST -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter ${EXTRA_CFLAGS:-}"
INCLUDES="-I$ROOT/tests/hproxy_cache/stubs -I$ROOT/src -I$ROOT/third_party/cjson -I$ROOT/third_party/crypto"
$CC $CFLAGS $INCLUDES -c "$ROOT/src/core/hproxy.c" -o "$OUT/hproxy_cache_test.o"
$CC $CFLAGS $INCLUDES "$ROOT/tests/hproxy_cache/cache_test.c" "$OUT/hproxy_cache_test.o" "$ROOT/src/core/debuglog.c" \
  -Wl,--gc-sections -lpthread -o "$OUT/hproxy_cache_test"

"$OUT/hproxy_cache_test"
"$OUT/hproxy_cache_test" never
