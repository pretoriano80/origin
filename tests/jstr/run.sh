#!/bin/bash
# tests/jstr/run.sh : builds the test of the texts handed to Java (platform/android/utf16.h, no libraries) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/jstr/jstr_test.c" -o "$OUT/jstr_test"
"$OUT/jstr_test"
