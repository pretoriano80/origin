#!/bin/bash
# tests/cutoff/run.sh : builds the test of an end that is only a lost connection (src/core/cutoff.h) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/src" \
  "$ROOT/tests/cutoff/cutoff_test.c" -o "$ROOT/build/cutoff_test"
"$ROOT/build/cutoff_test"
