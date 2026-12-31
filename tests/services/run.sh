#!/bin/bash
# tests/services/run.sh : the streaming services' rows (core/services.c) with TMDB, the store and the cache stood in for;
# SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" "$ROOT/tests/services/services_test.c" \
  "$ROOT/third_party/cjson/cJSON.c" -o "$OUT/services_test"
"$OUT/services_test" && echo "all passed"
