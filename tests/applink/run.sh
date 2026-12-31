#!/bin/bash
# tests/applink/run.sh : the links of addons to a page of the app (core/applink.c); SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -Wall -Wextra -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" "$ROOT/tests/applink/applink_test.c" "$ROOT/src/core/applink.c" -o "$OUT/applink_test"
"$OUT/applink_test"
