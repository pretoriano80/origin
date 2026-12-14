#!/bin/sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
CC="${CC:-cc}"
CFLAGS="${CFLAGS:--O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror}"
OUT="${TMPDIR:-/tmp}/origin-wetrakr-outbox-test"
"$CC" $CFLAGS -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/wetrakr_outbox/outbox_test.c" \
  "$ROOT/src/core/wetrakr_outbox.c" \
  "$ROOT/src/core/wetrakr_outbox_store.c" \
  "$ROOT/third_party/cjson/cJSON.c" -pthread -o "$OUT"
"$OUT"
rm -f "$OUT"
