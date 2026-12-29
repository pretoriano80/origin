#!/bin/bash
# tests/homecards/run.sh : the cards for the TV's home screen (src/platform/webos/homecards*): what is given, the ways it
# is tried on a TV that refuses, and a card's link, at a start and while the app runs. No TV.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -DSB_WEBOS=1 -DSB_WATCH_NEXT=1 '-DSB_APP_ID="io.test.app"' -Wall -Wextra -Wno-unused-parameter -O1 -g \
  ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/src/platform/webos" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags 2>/dev/null || true) \
  "$ROOT/tests/homecards/homecards_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -lpthread -ldl -o "$OUT/homecards_test"
"$OUT/homecards_test"
