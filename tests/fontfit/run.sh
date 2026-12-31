#!/usr/bin/env bash
# the size of the app's own font where it stands in for the one a styled subtitle asks for (core/fontfit.h)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/fontfit/fontfit_test.c" -o "$OUT/fontfit_test"
"$OUT/fontfit_test" "$ROOT/assets"
