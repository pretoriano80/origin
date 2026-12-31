#!/bin/bash
# tests/addons/run.sh : builds and runs the addon address test; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-misleading-indentation -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/addons/addons_test.c" "$ROOT/src/core/addons.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$OUT/addons_test"
"$OUT/addons_test" "$@"

# Link only the Live TV path of stremio.c, with a stub account and no network.
case "$(uname -s)" in
  Darwin) dead_strip=-Wl,-dead_strip ;;
  *) dead_strip=-Wl,--gc-sections ;;
esac
cc -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" "$ROOT/tests/services/none.c" "$ROOT/src/core/colrows.c" \
  "$ROOT/tests/addons/live_test.c" "$ROOT/src/core/stremio.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/src/core/nuvio_home.c" \
  "$ROOT/src/core/homerows.c" "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lm -o "$OUT/live_test"
"$OUT/live_test"

# the Search tab's sources and results: search.c itself, with the parts of the app it does not reach left out
os_flags=""
if [ "$(uname -s)" = Linux ]; then
  os_flags="-DSB_GL_ES=1${SB_ASAN:+ --param asan-globals=0}" # (gcc's list of globals would keep the whole screen in the program)
fi
cc -std=c11 -D_GNU_SOURCE $os_flags -ffunction-sections -fdata-sections -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/addons/search_test.c" "$ROOT/src/core/stremio.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/videos.c" "$ROOT/src/core/addons.c" "$ROOT/tests/services/none.c" \
  "$ROOT/third_party/cjson/cJSON.c" "$dead_strip" -lm -o "$OUT/search_test"
"$OUT/search_test"
