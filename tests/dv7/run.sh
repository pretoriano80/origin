#!/bin/bash
# tests/dv7/run.sh : when a Dolby Vision profile 7 film is left to the TV, and when it is converted (src/core/dv7.h)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/dv7/dv7_test.c" -o "$OUT/dv7_test"
"$OUT/dv7_test"
