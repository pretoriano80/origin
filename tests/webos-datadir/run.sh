#!/bin/bash
# tests/webos-datadir/run.sh : which folder the webOS app keeps its settings in (src/platform/webos/datadir.h), in
# folders of its own. No TV, no SDL.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  "$ROOT/tests/webos-datadir/datadir_test.c" -o "$ROOT/build/webos_datadir_test"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
"$ROOT/build/webos_datadir_test" "$T"
