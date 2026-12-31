#!/bin/bash
# tests/refill/run.sh : builds the test of how much is read after the film ran dry (src/core/refill.h) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/src" \
  "$ROOT/tests/refill/refill_test.c" -o "$ROOT/build/refill_test"
"$ROOT/build/refill_test"
