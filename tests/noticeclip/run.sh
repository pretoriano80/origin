#!/bin/bash
# tests/noticeclip/run.sh : builds the notice clip test (src/core/noticeclip.h) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/src" \
  "$ROOT/tests/noticeclip/noticeclip_test.c" -o "$ROOT/build/noticeclip_test"
"$ROOT/build/noticeclip_test"
