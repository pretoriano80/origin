#!/bin/sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/wetrakr-history-worker.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS="-std=gnu11 -D_GNU_SOURCE -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$ROOT/src -I$ROOT/third_party/cjson -I$ROOT/third_party/crypto"
# SHA-256 is existing bundled code with a signed-shift UBSan warning; retain ASan for it.
$CC $CFLAGS -fno-sanitize=undefined -c "$ROOT/third_party/crypto/sha256.c" -o "$OUT/sha256.o"
$CC $CFLAGS "$HERE/worker_test.c" \
  "$ROOT/src/core/wetrakr_history_worker.c" \
  "$ROOT/src/core/wetrakr_history_transfer.c" \
  "$ROOT/src/core/wetrakr_history_manifest.c" \
  "$ROOT/src/core/debuglog.c" \
  "$ROOT/src/core/wetrakr_account_id.c" \
  "$ROOT/src/core/wetrakr_sync_scope.c" \
  "$ROOT/src/core/wetrakr_history_state.c" \
  "$ROOT/src/core/wetrakr_history_apply_queue.c" \
  "$ROOT/src/core/wetrakr_history_model.c" \
  "$ROOT/src/core/wetrakr_journal.c" \
  "$ROOT/src/core/wetrakr_sync_state.c" \
  "$ROOT/third_party/cjson/cJSON.c" "$OUT/sha256.o" -pthread -lm -o "$OUT/worker-test"
ASAN_OPTIONS=detect_leaks=1 "$OUT/worker-test"
