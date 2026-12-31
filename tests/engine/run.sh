#!/bin/bash
# The app's side of the torrent engine (tools/engine/sbengine.cpp) with an engine of the test's own. No network, no libtorrent.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
"${CXX:-c++}" -std=c++20 -Wall -Wextra ${SB_ASAN:+-g -fsanitize=address,undefined} -I"$ROOT/tests/engine" -I"$ROOT/src" \
  "$ROOT/tests/engine/engine_test.cpp" -lpthread -o "$OUT/engine_test"
"$OUT/engine_test"
