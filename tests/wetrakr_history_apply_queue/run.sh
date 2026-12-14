#!/bin/sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
CC="${CC:-cc}"
CFLAGS="${CFLAGS:--O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror}"
OUT="${TMPDIR:-/tmp}/origin-wetrakr-history-apply-queue-test"
"$CC" $CFLAGS -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/wetrakr_history_apply_queue/queue_test.c" \
  "$ROOT/src/core/wetrakr_history_apply_queue.c" \
  "$ROOT/src/core/wetrakr_sync_state.c" \
  "$ROOT/third_party/cjson/cJSON.c" -o "$OUT"
"$OUT"
rm -f "$OUT"
