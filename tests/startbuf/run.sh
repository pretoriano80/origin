#!/bin/bash
# tests/startbuf/run.sh : how long a film waits to be read ahead before it starts
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/startbuf/startbuf_test.c" -lm -o "$OUT/startbuf_test"
"$OUT/startbuf_test"
