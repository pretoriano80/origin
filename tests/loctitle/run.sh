#!/bin/bash
# tests/loctitle/run.sh : builds the test of the localized title's choice (core/loctitle.h and cJSON) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-deprecated-declarations -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/loctitle/loctitle_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$OUT/loctitle_test"
"$OUT/loctitle_test"
