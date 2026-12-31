#!/usr/bin/env bash
# a large font inside the film, read in parts (core/partread.h): slow, broken and refused connections
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/partread/partread_test.c" -o "$OUT/partread_test"
"$OUT/partread_test"
