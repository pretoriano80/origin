#!/bin/bash
# tests/resume/run.sh : the app's local servers after the system took their sockets away (needs SDL2's headers)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations -O1 -g \
  ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" -I"$ROOT/third_party/crypto" \
  -DTEST_PORTS=$((20000 + RANDOM % 2000 * 10)) -include "$ROOT/tests/resume/ports.h" $(sdl2-config --cflags) \
  ${EXTRA_CFLAGS:-} "$ROOT/tests/resume/resume_test.c" "$ROOT/src/core/httpd.c" "$ROOT/src/core/cast.c" \
  "$ROOT/src/core/hproxy.c" "$ROOT/src/core/dcache.c" "$ROOT/src/core/hlsrw.c" "$ROOT/src/core/wsframe.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" \
  "$ROOT/third_party/crypto/sbcrypto.c" "$ROOT/third_party/crypto/sha256.c" "$ROOT/third_party/crypto/aes.c" \
  -lpthread -lz -lm -o "$ROOT/build/resume_test"
"$ROOT/build/resume_test"
