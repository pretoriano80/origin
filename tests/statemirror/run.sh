#!/bin/bash
# tests/statemirror/run.sh : the sign-in and small settings kept a second place (SB_STATE_MIRROR, tvOS), and taken back when
# state.json is gone. Needs a C compiler and SDL2's headers.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
O="$(mktemp -d "${TMPDIR:-/tmp}/statemirror.XXXXXX")"; trap 'rm -rf "$O"' EXIT
cc -std=c11 -D_GNU_SOURCE -DSB_STATE_MIRROR=1 -g -O1 -w ${SB_ASAN:+-fsanitize=${SB_ASAN_SAN:-address,undefined}} $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/statemirror/statemirror_test.c" "$ROOT/src/core/store.c" "$ROOT/src/core/storescope.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" $(sdl2-config --libs) -lm -lpthread -o "$O/statemirror"
ASAN_OPTIONS=detect_leaks=0 "$O/statemirror" "$O"
