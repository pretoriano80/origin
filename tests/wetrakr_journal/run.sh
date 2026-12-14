#!/bin/sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../.." && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/wetrakr-journal.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT HUP INT TERM
CC=${CC:-cc}
CFLAGS="-std=c11 -D_GNU_SOURCE -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$ROOT/src -I$ROOT/third_party/cjson"
$CC $CFLAGS "$HERE/journal_test.c" "$ROOT/src/core/wetrakr_journal.c" \
  "$ROOT/src/core/wetrakr_sync_state.c" "$ROOT/third_party/cjson/cJSON.c" \
  -o "$OUT/journal-test"
ASAN_OPTIONS=detect_leaks=1 "$OUT/journal-test"
