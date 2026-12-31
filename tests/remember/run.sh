#!/bin/bash
# tests/remember/run.sh : builds the remembered-stream test against stremio.c and best.c (with a stub store); SB_ASAN=1 for a
# sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
# best.c's pure build (no network, no store) is compiled on its own: the rest needs the app's full declarations
cc -std=c11 -D_GNU_SOURCE -DSB_BEST_PURE -c -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" "$ROOT/src/core/best.c" -o "$OUT/remember_best.o"
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/remember/remember_test.c" "$ROOT/tests/services/none.c" "$ROOT/src/core/stremio.c" "$OUT/remember_best.o" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" \
  "$ROOT/src/core/upnext.c" "$ROOT/src/core/reltime.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lz -lm -o "$OUT/remember_test"
"$OUT/remember_test"
