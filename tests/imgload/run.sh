#!/bin/bash
# tests/imgload/run.sh : the picture loader (src/ui/img.c as it is, with its workers) over a network, a disk cache, a GPU
# and a clock that stand in; SB_ASAN=1 / SB_TSAN=1 for a sanitizer build (shift-base off: stb_image_write.h, part of
# img.c, shifts a byte into the sign bit when it packs a PNG)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
gl=""; if [ "$(uname -s)" = Linux ]; then gl="-DSB_GL_ES=1"; fi
cc -std=c11 -D_GNU_SOURCE -DSB_IMG_BUDGET_MB=96 $gl -Wall -Wno-unused-function -O1 -g ${SB_ASAN:+-fsanitize=address,undefined -fno-sanitize=shift-base} ${SB_TSAN:+-fsanitize=thread -DSB_TSAN=1} -I"$ROOT/src" \
  -I"$ROOT/third_party" -I"$ROOT/third_party/cjson" -I"$ROOT/third_party/stb" -I"$ROOT/third_party/webp" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" \
  "$ROOT/tests/imgload/imgload_test.c" "$ROOT/src/ui/img_policy.c" "$ROOT/src/ui/img_contain.c" "$ROOT/src/core/logurl.c" \
  "$ROOT/src/ui/palette.c" "$ROOT/src/ui/etc.c" "$ROOT/src/core/debuglog.c" -lm -lpthread -o "$OUT/imgload_test"
"$OUT/imgload_test"
