#!/bin/sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/wetrakr-sync-state.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS="-std=c11 -D_GNU_SOURCE -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$ROOT/src -I$ROOT/third_party/cjson -I$ROOT/third_party/crypto"
# The bundled legacy SHA-256 implementation has an existing signed-shift UBSan warning;
# keep ASan enabled for it but disable UBSan in that third-party translation unit only.
$CC $CFLAGS -fno-sanitize=undefined -c "$ROOT/third_party/crypto/sha256.c" -o "$OUT/sha256.o"
$CC $CFLAGS "$HERE/state_test.c" "$ROOT/src/core/wetrakr_sync_state.c" \
  "$ROOT/src/core/wetrakr_account_id.c" "$ROOT/src/core/wetrakr_sync_scope.c" \
  "$ROOT/src/core/wetrakr_request_id.c" \
  "$ROOT/third_party/cjson/cJSON.c" "$OUT/sha256.o" -o "$OUT/state-test"
ASAN_OPTIONS=detect_leaks=1 "$OUT/state-test"
