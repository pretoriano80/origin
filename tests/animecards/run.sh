#!/bin/bash
# The Anime tab's cards: which id each one opens (core/anime_page.c), with a made-up id map and library
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
sed -n '/^#define MAP_MAX/,/^static void on_al(/{ /^static void on_al(/!p; }' "$ROOT/src/core/anime_page.c" > "$OUT/anime_cards.inc"
cc -std=gnu11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$OUT" -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/animecards/animecards_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$OUT/animecards_test"
"$OUT/animecards_test" 2>/dev/null
