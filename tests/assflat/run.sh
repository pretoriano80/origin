#!/usr/bin/env bash
# a large frame of styled subtitles as one picture (ui/assflat.h)
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/libass" \
  "$ROOT/tests/assflat/assflat_test.c" -o "$OUT/assflat_test"
"$OUT/assflat_test"
