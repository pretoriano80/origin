#!/bin/bash
# tests/crashapple/run.sh : the place of a crash in the kept log on Mac, iPhone and Apple TV (src/core/crash_apple.h). Mac only.
set -euo pipefail
[ "$(uname -s)" = Darwin ] || { echo "SKIPPED: only on a Mac"; exit 0; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_DARWIN_C_SOURCE -Wall -Wextra -O1 -g -I"$ROOT/src" "$ROOT/tests/crashapple/crashapple_test.c" -o "$OUT/crashapple_test"
"$OUT/crashapple_test"
