#!/bin/bash
# tests/statewrite/run.sh : state.json written behind a queue of cache pictures. Needs a C compiler and SDL2's headers.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
O="$(mktemp -d "${TMPDIR:-/tmp}/statewrite.XXXXXX")"; trap 'rm -rf "$O"' EXIT
cc -std=c11 -D_GNU_SOURCE -g -O1 -w ${SB_ASAN:+-fsanitize=${SB_ASAN_SAN:-address,undefined}} $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/statewrite/statewrite_test.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" $(sdl2-config --libs) -lm -lpthread -o "$O/statewrite"
ASAN_OPTIONS=detect_leaks=0 "$O/statewrite" "$O"
