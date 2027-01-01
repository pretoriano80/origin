#!/bin/bash
# tests/jsonfast/run.sh : the quick JSON writer (src/core/jsonfast.h) writes what cJSON writes, byte for byte
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O2 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/jsonfast/jsonfast_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$ROOT/build/jsonfast_test"
"$ROOT/build/jsonfast_test" "$@"
