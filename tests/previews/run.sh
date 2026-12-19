#!/bin/bash
# tests/previews/run.sh : builds the test of when a card's preview starts (src/core/bgtrailer.c, as on a computer) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -DSB_WINDOWED=1 -Wall -Wextra -Wno-unused-parameter -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" "$ROOT/tests/previews/previews_test.c" "$ROOT/src/core/debuglog.c" -o "$OUT/previews_test"
"$OUT/previews_test"
