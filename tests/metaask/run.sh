#!/bin/bash
# tests/metaask/run.sh : builds the title details test against stremio.c (its metadata path only,
# with a stub store and network) and runs it; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/metaask/metaask_test.c" "$ROOT/src/core/stremio.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/src/core/upnext.c" "$ROOT/tests/services/none.c" \
  "$ROOT/src/core/reltime.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lz -lm -o "$OUT/metaask_test"
"$OUT/metaask_test"
# the request headers an addon gives with a stream
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/metaask/hdrs_test.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lm \
  -o "$OUT/stream_hdrs_test"
"$OUT/stream_hdrs_test"
