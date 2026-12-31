#!/bin/bash
# A kept connection that leads nowhere any more: net.c against tests/netdead/server.py. Linux with the right to filter a
# socket (NET_ADMIN), libcurl and python3; elsewhere it is skipped out loud.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
if [ "$(uname)" != Linux ] || ! command -v python3 >/dev/null; then echo "SKIPPED netdead: needs Linux and python3"; exit 0; fi
PORT=$((20000 + RANDOM % 20000))
python3 "$ROOT/tests/netdead/server.py" $PORT 2>/dev/null & SRV=$!
sleep 1
if ! kill -0 $SRV 2>/dev/null; then echo "SKIPPED netdead: a socket cannot be filtered here"; exit 0; fi
trap 'kill $SRV' EXIT
"${CC:-cc}" -std=c11 -D_GNU_SOURCE -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  -I"$ROOT/src/platform/desktop" -include target.h ${SB_ASAN:+-g -fsanitize=address,undefined} $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/third_party/cjson/cJSON.c" "$ROOT/tests/netdead/netdead_test.c" "$ROOT/src/core/logurl.c" "$ROOT/src/core/debuglog.c" -lcurl -ldl -lpthread -lz \
  -o "$OUT/netdead_test"
"$OUT/netdead_test" $PORT
