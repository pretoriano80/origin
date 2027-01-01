#!/bin/bash
# tests/torbox/run.sh : TorBox's clean-up (core/torbox.c) against an account made up here: which download a film played is,
# when it is deleted, and what is kept; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  $(sdl2-config --cflags) "$ROOT/tests/torbox/torbox_test.c" "$ROOT/src/core/streamid.c" "$ROOT/third_party/cjson/cJSON.c" -lm -pthread \
  -o "$OUT/torbox_test"
dir="$(mktemp -d "$OUT/torbox.XXXXXX")"
trap 'rm -rf "${dir:?}"' EXIT
"$OUT/torbox_test" "$dir"
