#!/bin/sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
CC="${CC:-cc}"
CFLAGS="${CFLAGS:--O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror}"
OUT="${TMPDIR:-/tmp}/origin-wetrakr-history-reconcile-test"
"$CC" $CFLAGS -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/wetrakr_history_reconcile/reconcile_test.c" \
  "$ROOT/src/core/wetrakr_history_reconcile.c" \
  "$ROOT/src/core/wetrakr_sync_state.c" \
  "$ROOT/src/core/wetrakr_journal.c" \
  "$ROOT/third_party/cjson/cJSON.c" -o "$OUT"
"$OUT"
rm -f "$OUT"
