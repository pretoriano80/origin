#!/bin/bash
# tests/libwatch/run.sh : builds the library watched badge test against stremio.c (its library and metadata paths only,
# with a stub store and network) and runs it; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g -Dtime=t_time ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/libwatch/libwatch_test.c" "$ROOT/src/core/stremio.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/src/core/upnext.c" "$ROOT/tests/services/none.c" \
  "$ROOT/src/core/reltime.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lz -lm -o "$OUT/libwatch_test"
"$OUT/libwatch_test"
