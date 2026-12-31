#!/bin/bash
# tests/applemem/run.sh : builds the test of the memory figures of macOS, iOS and tvOS (src/platform/apple/mem_apple.c) and
# runs it. Only on a Mac
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
[ "$(uname -s)" = Darwin ] || { echo "applemem: skipped (the calls are a Mac's)"; exit 0; }
cc -std=c11 -DSB_APPLE_MEM_WARNING=1 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/applemem/applemem_test.c" "$ROOT/src/platform/apple/mem_apple.c" -framework IOSurface \
  -framework CoreFoundation -o "$OUT/applemem_test"
"$OUT/applemem_test"
