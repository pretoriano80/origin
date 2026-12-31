#!/bin/bash
# tests/webos-picture/run.sh : what a webOS 3/4 TV is told of the film's picture (src/platform/webos/videodata.h), for
# HDR10 with and without its values, Dolby Vision and SDR. No TV, no SDL.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-deprecated-declarations -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} \
  -I"$ROOT/src/platform/webos" -I"$ROOT/third_party/cjson" "$ROOT/tests/webos-picture/picture_test.c" \
  "$ROOT/third_party/cjson/cJSON.c" -o "$ROOT/build/webos_picture_test" -lm
"$ROOT/build/webos_picture_test"
