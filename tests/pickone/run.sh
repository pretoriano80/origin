#!/bin/bash
# tests/pickone/run.sh : builds the test of My List's random pick (src/core/pickone.h) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/pickone/pickone_test.c" -o "$OUT/pickone_test"
"$OUT/pickone_test"
