#!/bin/bash
# tests/gfxnest/run.sh : offscreen targets begun inside others give back the one they were begun in, and the screen whole
# (src/ui/gfx.c as it is, over a recording GL; needs SDL2's and the GLES2 headers, so Linux only); SB_ASAN=1 for a
# sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
if [ "$(uname -s)" != Linux ]; then echo "gfxnest: skipped (the GLES2 headers are Linux's here)"; exit 0; fi
cc -std=c11 -D_GNU_SOURCE -DSB_GL_ES=1 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  $(sdl2-config --cflags) "$ROOT/tests/gfxnest/gfxnest_test.c" "$ROOT/src/ui/gfx.c" "$ROOT/src/core/debuglog.c" -lm -o "$OUT/gfxnest_test"
env -u SB_CLIENTVTX "$OUT/gfxnest_test" # (positions are read from the vertex buffer uploads)
