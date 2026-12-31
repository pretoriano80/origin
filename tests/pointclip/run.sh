#!/bin/bash
# tests/pointclip/run.sh : what a clip hides cannot be clicked with a TV's pointer (core/hit.c as it is, the drawing
# stubbed; needs platform GL headers); SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
gl_flags=()
if [ "$(uname -s)" = Linux ]; then
  gl_flags=(-DSB_GL_ES=1)
fi
cc -std=c11 -D_GNU_SOURCE -DSB_POINTER=1 "${gl_flags[@]}" -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  $(sdl2-config --cflags) "$ROOT/tests/pointclip/pointclip_test.c" "$ROOT/src/core/hit.c" -lm -o "$OUT/pointclip_test"
"$OUT/pointclip_test"
