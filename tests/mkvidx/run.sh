#!/bin/bash
# #81: mkvsubs' first-SeekHead classification (mkv_index_kind), over a stubbed ranged reader
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-missing-field-initializers ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/tests/mkvidx/window_test.c" -lz -lm -lpthread -o "$OUT/window_test"
"$OUT/window_test"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-missing-field-initializers ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/tests/mkvidx/mkvidx_test.c" "$ROOT/src/core/mkvsubs.c" -lz -lm -lpthread -o "$OUT/mkvidx_test"
"$OUT/mkvidx_test"
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-missing-field-initializers ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/tests/mkvidx/lines_test.c" "$ROOT/src/core/mkvsubs.c" -lz -lm -lpthread -o "$OUT/mkv_lines_test"
"$OUT/mkv_lines_test"
# #404: the reader's wait after a failed read (a timeout, a busy server) and what ends it
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Wno-missing-field-initializers ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/tests/mkvidx/backoff_test.c" "$ROOT/src/core/mkvsubs.c" -lz -lm -lpthread -o "$OUT/mkv_backoff_test"
"$OUT/mkv_backoff_test"
# the strict ranged read (net.c) against a local server that misbehaves on purpose; needs libcurl and python3. Without python3
# it is skipped out loud; with it, a build that fails stops the script with an error (set -e), never a silent pass
if ! command -v python3 >/dev/null; then echo "SKIPPED strict_range_test: python3 not found"; exit 0; fi
"${CC:-cc}" -std=c11 -D_GNU_SOURCE -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  -I"$ROOT/src/platform/desktop" -include target.h ${SB_ASAN:+-g -fsanitize=address,undefined} $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} "$ROOT/src/core/net.c" "$ROOT/src/core/logurl.c" \
  "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" "$ROOT/tests/mkvidx/strict_range_test.c" -lcurl -ldl -lpthread -lz \
  -o "$OUT/strict_range_test"
PORT=$((20000 + RANDOM % 20000))
python3 "$ROOT/tests/mkvidx/range_server.py" $PORT 2>/dev/null & SRV=$!
for _ in $(seq 100); do (exec 3<>/dev/tcp/127.0.0.1/$PORT) 2>/dev/null && break; sleep 0.1; done   # until the server answers
RC=0; "$OUT/strict_range_test" $PORT || RC=$?
kill $SRV
exit $RC
