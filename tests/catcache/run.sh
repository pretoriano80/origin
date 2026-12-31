#!/bin/bash
# tests/catcache/run.sh : builds the catalogue copy test and the title details test against stremio.c (those paths only,
# with a stub disk cache and network) and runs them; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
for t in catcache meta; do
  cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
    -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
    "$ROOT/tests/catcache/${t}_test.c" "$ROOT/src/core/stremio.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/src/core/upnext.c" "$ROOT/tests/services/none.c" \
    "$ROOT/src/core/reltime.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lz -lm -o "$OUT/${t}_test"
  "$OUT/${t}_test"
done
