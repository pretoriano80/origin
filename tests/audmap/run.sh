#!/bin/bash
# tests/audmap/run.sh : builds the test of the audio tracks' pairing, the file's with the TV's (core/audmap.h), and
# runs it; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" "$ROOT/tests/audmap/audmap_test.c" "$ROOT/src/core/subs_lang.c" -o "$OUT/audmap_test"
"$OUT/audmap_test"
