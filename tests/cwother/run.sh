#!/bin/bash
# tests/cwother/run.sh : a removal from Continue Watching in the account that is not in use (core/cwother.c), against a
# Stremio and a Nuvio account made up here; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  $(sdl2-config --cflags) "$ROOT/tests/cwother/cwother_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -pthread -o "$OUT/cwother_test"
"$OUT/cwother_test"
