#!/bin/bash
# tests/nuvio/run.sh: the Nuvio merge, Home's settings, the profile swap of the store and the session, under AddressSanitizer. Needs gcc and SDL2's headers.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$HERE/../.."; O="${TMPDIR:-/tmp}/nuvio-test.$$"; mkdir -p "$O"
F="-std=c11 -D_GNU_SOURCE -g -O1 -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$ROOT/src -I$ROOT/third_party/cjson"
gcc $F "$HERE/merge_test.c" "$ROOT/src/core/nuvio_merge.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$O/merge" || exit 1
gcc $F "$HERE/home_test.c" "$ROOT/src/core/nuvio_home.c" "$ROOT/third_party/cjson/cJSON.c" -lm -o "$O/home" || exit 1
gcc $F $(sdl2-config --cflags) "$HERE/store_test.c" "$ROOT/src/core/store.c" "$ROOT/src/core/storescope.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" $(sdl2-config --libs) -lm -lpthread -o "$O/store" || exit 1
python3 "$ROOT/tools/sbkeys.py" /dev/null "$O/sbkeys.h" || exit 1 # (no keys: the test has a server of its own)
STRIP=-Wl,--gc-sections; [ "$(uname -s)" = Darwin ] && STRIP=-Wl,-dead_strip
gcc $F -ffunction-sections -fdata-sections -I"$O" $(sdl2-config --cflags) -I"$(sdl2-config --prefix)/include" "$HERE/session_test.c" "$ROOT/src/core/nuvio.c" "$ROOT/src/core/nuvio_merge.c" "$ROOT/src/core/nuvio_home.c" "$ROOT/src/core/store.c" "$ROOT/src/core/storescope.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" "$STRIP" $(sdl2-config --libs) -lm -lpthread -o "$O/session" || exit 1
# leak checking exists on Linux only (macOS AddressSanitizer aborts when asked for it)
LEAKS=0; [ "$(uname -s)" = Linux ] && LEAKS=1
# macOS: AddressSanitizer intercepts dlopen, so the libSDL3 that Homebrew's sdl2-compat loads at start-up is no longer found by the
# rpath of libSDL2 and the binary aborts before main; the library path of SDL has to be given (ahead of dyld's own fallback
# folders, which a value set here would otherwise replace)
[ "$(uname -s)" = Darwin ] && export DYLD_FALLBACK_LIBRARY_PATH="$(sdl2-config --prefix)/lib:${DYLD_FALLBACK_LIBRARY_PATH:-$HOME/lib:/usr/local/lib:/lib:/usr/lib}"
rc=0
echo "== merge"; ASAN_OPTIONS=detect_leaks=$LEAKS "$O/merge" || rc=1
echo "== home"; ASAN_OPTIONS=detect_leaks=$LEAKS "$O/home" || rc=1
echo "== store"; mkdir -p "$O/data"; ASAN_OPTIONS=detect_leaks=0 "$O/store" "$O/data" || rc=1
echo "== session"; mkdir -p "$O/data2"; ASAN_OPTIONS=detect_leaks=0 "$O/session" "$O/data2" || rc=1
rm -rf "$O"; [ $rc = 0 ] && echo "ALL PASSED" || echo "FAILED"; exit $rc
