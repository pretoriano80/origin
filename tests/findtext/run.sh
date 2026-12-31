#!/bin/bash
# tests/findtext/run.sh : builds the test of the words that find a setting (src/core/findtext.c) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/findtext/findtext_test.c" "$ROOT/src/core/findtext.c" "$ROOT/src/ui/textcase.c" -o "$OUT/findtext_test"
"$OUT/findtext_test"
