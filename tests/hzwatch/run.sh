#!/bin/bash
# tests/hzwatch/run.sh : builds the screen rate test (core/hzwatch.c, no libraries) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/hzwatch/hzwatch_test.c" "$ROOT/src/core/hzwatch.c" -lm -o "$OUT/hzwatch_test"
"$OUT/hzwatch_test"
