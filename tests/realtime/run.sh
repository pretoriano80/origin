#!/bin/bash
# The Watch Together's transport: WebSocket framing (RFC 6455's own examples), the Phoenix/Realtime channel against frames in
# the shape Nuvio's clients exchange, and both over a real socket (net.c's libcurl connect-only connection) to a local
# stand-in server (tests/realtime/server.py). Needs python3 for the last part (skipped out loud without), SDL2's headers and
# libcurl. Nothing here talks to Nuvio or to the internet.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
CF="-std=c11 -D_GNU_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} ${EXTRA_CFLAGS:-}"
CC="${CC:-cc}"
$CC -c -w -I"$ROOT/third_party/cjson" "$ROOT/third_party/cjson/cJSON.c" -o "$OUT/rt_cJSON.o"
$CC $CF -I"$ROOT/src" "$ROOT/tests/realtime/wsframe_test.c" -o "$OUT/wsframe_test"
"$OUT/wsframe_test"
$CC $CF -I"$ROOT/src" -I"$ROOT/third_party/cjson" "$ROOT/tests/realtime/realtime_test.c" "$OUT/rt_cJSON.o" -o "$OUT/realtime_test"
"$OUT/realtime_test"
if ! command -v python3 >/dev/null; then echo "SKIPPED realtime over a socket: python3 not found"; exit 0; fi
$CC $CF -DRT_HEARTBEAT_MS=400 -DRT_RETRY_MS=300 -DRT_REPLY_MS=2000 -I"$ROOT/src" -I"$ROOT/third_party/cjson" -I"$ROOT/src/platform/desktop" -include target.h \
  $(sdl2-config --cflags) "$ROOT/tests/realtime/wsconn_test.c" "$ROOT/src/core/logurl.c" "$ROOT/src/core/debuglog.c" "$ROOT/src/core/wsconn.c" "$ROOT/src/core/wsframe.c" "$ROOT/src/core/realtime.c" \
  "$OUT/rt_cJSON.o" -lcurl -ldl -lpthread -lz -o "$OUT/wsconn_test"
PORT=$((20000 + RANDOM % 20000))
LOG="$OUT/realtime_server.log"
python3 "$ROOT/tests/realtime/server.py" $PORT > "$LOG" 2>&1 & SRV=$!
for _ in $(seq 100); do (exec 3<>/dev/tcp/127.0.0.1/$PORT) 2>/dev/null && break; sleep 0.1; done
RC=0; "$OUT/wsconn_test" $PORT || RC=$?
kill $SRV 2>/dev/null || true
# what the server saw (an independent reader of the client's bytes)
check() { if grep -q "$1" "$LOG"; then printf "  %-62s ok\n" "$2"; else printf "  %-62s FAIL\n" "$2"; RC=1; fi; }
check "connection 1 request ok" "the Upgrade request was valid (path, apikey, version, no Authorization)"
check "connection 1 join realtime:watch-party:p1 token True private True key m1" "the join: private, presence key, token in the payload"
check "connection 1 pong hello" "the pong carried the ping's payload"
check "connection 1 access_token True" "the renewed token reached the channel"
check "connection 1 track" "the presence track arrived"
check "connection 2 request ok" "a second connection after the close frame"
check "connection 3 request ok" "a third after the cut socket"
check "close frame 1000" "the close frame at the end had code 1000"
check "leave" "the channel was left before closing"
if grep -q "unmasked\|BAD" "$LOG"; then echo "  the server saw a frame it did not like:"; grep "unmasked\|BAD" "$LOG"; RC=1; fi
exit $RC
