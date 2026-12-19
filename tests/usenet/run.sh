#!/bin/bash
# tests/usenet/run.sh : Usenet streams (core/usenet.c, nntp.c, nzb.c, yenc.c, rar.c). The pure parts first, then whole
# releases from tests/usenet/server.py (a fake NNTP server and its NZBs on 127.0.0.1) read through the local server's
# byte ranges; and nothing the test signs in with may reach the log. Needs libcurl; without python3 the second half is
# skipped out loud. SB_ASAN=1 for a sanitizer build.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
"${CC:-cc}" -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-deprecated-declarations -O1 -g -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" -I"$ROOT/src/platform/desktop" -include target.h ${SB_ASAN:+-fsanitize=address,undefined} \
  $(sdl2-config --cflags) ${EXTRA_CFLAGS:-} "$ROOT/tests/usenet/usenet_test.c" "$ROOT/src/core/logurl.c" "$ROOT/src/core/usenet.c" \
  "$ROOT/src/core/nntp.c" "$ROOT/src/core/nzb.c" "$ROOT/src/core/yenc.c" "$ROOT/src/core/rar.c" \
  "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" -lcurl -ldl -lpthread -lz -lm -o "$OUT/usenet_test"
if ! command -v python3 >/dev/null; then
  echo "SKIPPED usenet releases: python3 not found"
  exec "$OUT/usenet_test"
fi
NNTP=$((20000 + RANDOM % 20000)); HTTP=$((NNTP + 1))
FIX="$(mktemp -d "$OUT/usenet.XXXXXX")"
python3 "$ROOT/tests/usenet/server.py" $NNTP $HTTP "$FIX" & SRV=$!
trap 'kill $SRV 2>/dev/null; rm -rf "$FIX"' EXIT
for _ in $(seq 100); do (exec 3<>/dev/tcp/127.0.0.1/$HTTP) 2>/dev/null && break; sleep 0.1; done   # until it answers
RC=0; "$OUT/usenet_test" $NNTP $HTTP "$FIX" 2>"$FIX/log" || RC=$?
if grep -q "s3cretpw" "$FIX/log"; then echo "FAIL: the password reached the log"; RC=1; fi
[ $RC = 0 ] || { echo "--- log"; tail -n 60 "$FIX/log"; }
exit $RC
