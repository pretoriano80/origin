#!/bin/bash
# Exercise the player's seek timing without the renderer or platform video libraries.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
sed -n '/^\/\* ---- seeking:/,/^\/\* ---- picture size/{ /^\/\* ---- picture size/!p; }' \
  "$ROOT/src/screens/player.c" > "$OUT/player_instantseek.inc"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$OUT" \
  "$ROOT/tests/instantseek/instantseek_test.c" -lm -o "$OUT/instantseek_test"
"$OUT/instantseek_test"
for platform in windows/video_win apple/video_apple; do
  source="$ROOT/src/platform/$platform.c"
  name="${platform%%/*}"
  sed -n '/^void video_seek(double/,/^double video_duration(/{ /^double video_duration(/!p; }' \
    "$source" > "$OUT/platform_seek_api.inc"
  sed -n '/^  if (seekTarget >= 0 && !seekSent && S.loaded) {/,/^  if (V\.on) {/{ /^  if (V\.on) {/!p; }' \
    "$source" > "$OUT/platform_seek_pump.inc"
  cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$OUT" -I"$ROOT/src" \
    "$ROOT/tests/instantseek/mpv_seek_test.c" -lm -o "$OUT/${name}_seek_test"
  "$OUT/${name}_seek_test"
done
source="$ROOT/src/platform/webos/video_webos.c"
sed -n '/^void video_seek(double/,/^static void seek_now(/{ /^static void seek_now(/!p; }' \
  "$source" > "$OUT/webos_seek_api.inc"
sed -n '/^static void seek_now(double/,/^\/\* the TV reports/{ /^\/\* the TV reports/!p; }' \
  "$source" > "$OUT/webos_seek_send.inc"
sed -n '/^  if (seekTarget >= 0 && .*SDL_TICKS_PASSED/,/^  if (seekRetryAt/{ /^  if (seekRetryAt/!p; }' \
  "$source" > "$OUT/webos_seek_pump.inc"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$OUT" \
  "$ROOT/tests/instantseek/webos_seek_test.c" -o "$OUT/webos_seek_test"
"$OUT/webos_seek_test"

sed -n -e '/^static const char \*preview_block(void) {/,/^}/p' -e '/^static double preview_time(void) {/,/^}/p' \
  -e '/^static int preview_holds(void) {/,/^}/p' -e '/^static void preview_announce(void) {/,/^}/p' -e '/^#define PREVIEW_WARM_S/p' \
  -e '/^static void preview_warm(void) {/,/^}/p' \
  "$ROOT/src/screens/player.c" > "$OUT/preview_time.inc"
for enabled in 0 1; do
  cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$OUT" -I"$ROOT/src" \
    -DSB_SEEK_PREVIEW=$enabled "$ROOT/tests/instantseek/preview_test.c" -o "$OUT/preview_gate_test"
  "$OUT/preview_gate_test"
done
echo "all passed"
