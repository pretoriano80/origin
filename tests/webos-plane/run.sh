#!/bin/bash
# tests/webos-plane/run.sh : the space of the video plane on webOS 3/4 (src/platform/webos/planespace.h) on the display
# modes of several TVs. No TV, no SDL.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src/platform/webos" \
  "$ROOT/tests/webos-plane/plane_test.c" -o "$ROOT/build/webos_plane_test"
"$ROOT/build/webos_plane_test"
