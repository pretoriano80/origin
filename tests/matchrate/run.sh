#!/bin/bash
# tests/matchrate/run.sh : builds the test of the TV's refresh rate rule (core/matchrate.h, no libraries) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/matchrate/matchrate_test.c" -o "$OUT/matchrate_test"
"$OUT/matchrate_test"
