#!/bin/bash
# tests/utf8fit/run.sh : builds the test of texts cut to a field's size (core/utf8fit.h, no libraries) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/utf8fit/utf8fit_test.c" -o "$OUT/utf8fit_test"
"$OUT/utf8fit_test"
