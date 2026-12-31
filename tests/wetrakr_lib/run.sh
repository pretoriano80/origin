#!/bin/bash
# tests/wetrakr_lib/run.sh : builds the test of the library's side of WeTrakr against stremio.c and wetrakr_lib.c (stub
# store and network, tests/libwatch's) and runs it; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/wetrakr_lib/lib_test.c" "$ROOT/src/core/wetrakr_lib.c" "$ROOT/src/core/wetrakr_history_ownership.c" \
  "$ROOT/src/core/wetrakr_history_reconcile.c" "$ROOT/src/core/wetrakr_history_resolver.c" \
  "$ROOT/src/core/wetrakr_progress.c" "$ROOT/src/core/wetrakr_sync_state.c" \
  "$ROOT/src/core/stremio.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/src/core/upnext.c" \
  "$ROOT/src/core/reltime.c" "$ROOT/tests/services/none.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lz -lm -o "$OUT/wetrakr_lib_test"
"$OUT/wetrakr_lib_test"
