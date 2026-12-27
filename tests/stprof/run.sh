#!/bin/bash
# tests/stprof/run.sh: a Stremio account's profiles on this device (core/stprof.c) over the real store, under sanitizers.
# Needs gcc (or clang) and SDL2's headers. SAN=... sets the sanitizers (a Mac's AddressSanitizer aborts at start once
# SDL2 is linked, so there: undefined only).
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$HERE/../.."; O="${TMPDIR:-/tmp}/stprof-test.$$"; mkdir -p "$O/data"
CC="${CC:-gcc}"
SAN="${SAN:-$([ "$(uname)" = Darwin ] && echo undefined || echo address,undefined)}"
F="-std=c11 -D_GNU_SOURCE -g -O1 -w -fsanitize=$SAN -I$ROOT/src -I$ROOT/third_party/cjson"
$CC $F $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" "$HERE/stprof_test.c" "$ROOT/src/core/stprof.c" "$ROOT/src/core/kidslock.c" "$ROOT/src/core/store.c" "$ROOT/src/core/storescope.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" $(sdl2-config --libs) -lm -lpthread -o "$O/stprof" || exit 1
$CC $F $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" "$HERE/rating_test.c" "$ROOT/src/core/rating.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$O/rating" || exit 1
rc=0
ASAN_OPTIONS=detect_leaks=0 "$O/rating" || rc=1
mkdir -p "$O/restart" "$O/nuvio"
for phase in nv-lock nv-unlock verify; do
  ASAN_OPTIONS=detect_leaks=0 "$O/stprof" "$O/nuvio" "$phase" || rc=1
done
for phase in lock unlock verify; do
  ASAN_OPTIONS=detect_leaks=0 "$O/stprof" "$O/restart" "$phase" || rc=1
done
mkdir -p "$O/guess"
for phase in guess guess-restart guess-end; do
  ASAN_OPTIONS=detect_leaks=0 "$O/stprof" "$O/guess" "$phase" || rc=1
done
mkdir -p "$O/failed"
ASAN_OPTIONS=detect_leaks=0 "$O/stprof" "$O/failed" failed || rc=1
chmod -R u+rwx "$O" 2>/dev/null
ASAN_OPTIONS=detect_leaks=0 "$O/stprof" "$O/data" || rc=1
rm -rf "$O"; [ $rc = 0 ] && echo "ALL PASSED" || echo "FAILED"; exit $rc
