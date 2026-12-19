#!/bin/bash
# An answer kept in memory stops at a limit: net.c against a local server (tests/netcap/server.py), which sends 1 MB, 40 MB
# and a gzip bomb. Needs libcurl and python3; without python3 it is skipped out loud.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
if ! command -v python3 >/dev/null; then echo "SKIPPED netcap: python3 not found"; exit 0; fi
"${CC:-cc}" -std=c11 -D_GNU_SOURCE -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  -I"$ROOT/src/platform/desktop" -include target.h ${SB_ASAN:+-g -fsanitize=address,undefined} $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} \
  "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" "$ROOT/tests/netcap/netcap_test.c" "$ROOT/src/core/logurl.c" -lcurl -ldl -lpthread -lz \
  -o "$OUT/netcap_test"
PORT=$((20000 + RANDOM % 20000))
python3 "$ROOT/tests/netcap/server.py" $PORT 2>/dev/null & SRV=$!
for _ in $(seq 100); do (exec 3<>/dev/tcp/127.0.0.1/$PORT) 2>/dev/null && break; sleep 0.1; done   # until the server answers
RC=0; "$OUT/netcap_test" $PORT || RC=$?
kill $SRV
exit $RC
