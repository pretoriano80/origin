#!/bin/sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

cat > "$TMP/sbkeys.h" <<'KEYS'
static const unsigned char SBK_WETRAKR_CLIENT_ID[] = {0};
static const unsigned char SBK_WETRAKR_CLIENT_ID_PAD[32] = {0};
#define SBK_WETRAKR_CLIENT_ID_LEN 0
KEYS

"${CC:-cc}" -std=c11 -D_GNU_SOURCE -ffunction-sections -fdata-sections \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" -I"$ROOT/src/platform/webos" -I"$TMP" \
  "$ROOT/tests/wetrakr_scrobble/test.c" "$ROOT/third_party/cjson/cJSON.c" \
  -Wl,--gc-sections -o "$TMP/wetrakr-scrobble-test"
"$TMP/wetrakr-scrobble-test"
