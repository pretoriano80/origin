#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
"${CC:-cc}" -std=c11 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/subs/lang_test.c" "$ROOT/src/core/subs_lang.c" -o "$OUT/subs_lang_test"
"$OUT/subs_lang_test"
# subtitle loading (subs_load / subs_load_as) with the network stubbed; needs SDL2's headers, like tests/nuvio
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) \
  "$ROOT/tests/subs/charset_test.c" "$ROOT/tests/subs/load_stubs.c" "$ROOT/src/core/subs.c" \
  "$ROOT/src/core/subs_charset.c" "$ROOT/src/core/subs_lang.c" "$ROOT/third_party/cjson/cJSON.c" \
  $(sdl2-config --libs) -lz -lm -lpthread -o "$OUT/subs_charset_test"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) \
  "$ROOT/tests/subs/parse_test.c" "$ROOT/tests/subs/load_stubs.c" "$ROOT/src/core/subs.c" \
  "$ROOT/src/core/subs_charset.c" "$ROOT/src/core/subs_lang.c" "$ROOT/third_party/cjson/cJSON.c" \
  $(sdl2-config --libs) -lz -lm -lpthread -o "$OUT/subs_parse_test"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) \
  "$ROOT/tests/subs/list_test.c" "$ROOT/tests/subs/load_stubs.c" "$ROOT/src/core/subs.c" \
  "$ROOT/src/core/subs_charset.c" "$ROOT/src/core/subs_lang.c" "$ROOT/third_party/cjson/cJSON.c" \
  $(sdl2-config --libs) -lz -lm -lpthread -o "$OUT/subs_list_test"
"$OUT/subs_list_test"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) \
  "$ROOT/tests/subs/longurl_test.c" "$ROOT/tests/subs/load_stubs.c" "$ROOT/src/core/subs.c" \
  "$ROOT/src/core/subs_charset.c" "$ROOT/src/core/subs_lang.c" "$ROOT/third_party/cjson/cJSON.c" \
  $(sdl2-config --libs) -lz -lm -lpthread -o "$OUT/subs_longurl_test"
"$OUT/subs_parse_test"
"$OUT/subs_charset_test"
"$OUT/subs_longurl_test"
"${CC:-cc}" -std=c11 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/subs/subpos_test.c" -o "$OUT/subpos_test"
"${CC:-cc}" -std=c11 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/subs/namecut_test.c" -o "$OUT/namecut_test"
"$OUT/namecut_test"
"$OUT/subpos_test"
"${CC:-cc}" -std=c11 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/subs/subedge_test.c" -o "$OUT/subedge_test" -lm
"$OUT/subedge_test"
"${CC:-cc}" -std=c11 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/subs/retry_test.c" -o "$OUT/subretry_test"
"$OUT/subretry_test"
gl=""; if [ "$(uname -s)" = Linux ]; then gl="-DSB_GL_ES=1"; fi # (ui/text.h includes ui/gl.h: a Mac's header without it)
"${CC:-cc}" -std=c11 $gl -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" "$ROOT/tests/subs/subwrap_test.c" -o "$OUT/subwrap_test"
"$OUT/subwrap_test"
