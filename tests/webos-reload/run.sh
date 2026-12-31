#!/bin/bash
# tests/webos-reload/run.sh : the webOS player (src/platform/webos/video_webos.c) with a made-up media service. Its
# pipeline dies in the middle of a film and is loaded again: the place, a jump asked meanwhile and the tracks must hold.
# No TV, no SDL.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-function -Wno-deprecated-declarations -O1 -g \
  ${SB_ASAN:+-fsanitize=address,undefined} -include "$ROOT/src/platform/webos/target.h" \
  -I"$ROOT/tests/webos-reload/stub" -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/webos-reload/reload_test.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" -o "$ROOT/build/webos_reload_test" \
  -lpthread -ldl -lm
"$ROOT/build/webos_reload_test" 2>/dev/null
