#!/bin/bash
# tests/localfiles/run.sh : My files (core/localfiles.c): a folder made up here listed, a file opened with its subtitle
# files, the local server's answers, and the places kept; SB_ASAN=1 for a sanitizer build
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -DSB_APP_ID='"test.app"' -DSB_HAS_FILES=1 -DSB_HAS_USB=1 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=${SB_SAN:-address,undefined}} \
  -I"$ROOT/src" -I"$ROOT/third_party/cjson" $(sdl2-config --cflags) "$ROOT/tests/localfiles/localfiles_test.c" \
  "$ROOT/third_party/cjson/cJSON.c" -lm -pthread -o "$OUT/localfiles_test"
dir="$(mktemp -d "$OUT/localfiles.XXXXXX")"
trap 'chmod -R u+rwx "${dir:?}"; rm -rf "${dir:?}"' EXIT
"$OUT/localfiles_test" "$dir"
