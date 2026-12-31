#!/bin/bash
# tests/stillthere/run.sh : "Are you still watching?" (core/stillthere.h)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/stillthere/stillthere_test.c" -o "$OUT/stillthere_test"
"$OUT/stillthere_test"
