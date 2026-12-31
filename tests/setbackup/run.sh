#!/bin/bash
# tests/setbackup/run.sh : the settings kept on a USB drive, and those put back from it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/setbackup/setbackup_test.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$OUT/setbackup_test"
"$OUT/setbackup_test"
# every row of Settings is kept, but these: worked out from others, for a moment only, or not to be switched on by a file
KEYS=$(tr '\n' ' ' < "$ROOT/src/screens/settings.c" | grep -oE 'set_s\( *[^,()]+(\[[^]]*\])?, *"[A-Za-z][A-Za-z0-9]*"' | sed 's/.*"\(.*\)"/\1/' | sort -u)
[ "$(echo "$KEYS" | wc -l)" -gt 90 ]
LEFT=$("$OUT/setbackup_test" $KEYS | sort | tr '\n' ' ')
[ "$LEFT" = "ext4Drive homeFrom kidsAgeSetup kidsLiveSetup netLogs svcTicks " ] || { echo "not in core/setbackup.c: $LEFT"; exit 1; }
echo "every setting is known"
