#!/bin/bash
# tests/crashrec/run.sh : builds the test of Android's crash record reader (platform/android/crashrec.c, no libraries) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/crashrec/crashrec_test.c" "$ROOT/src/platform/android/crashrec.c" -o "$OUT/crashrec_test"
"$OUT/crashrec_test"
