#!/bin/bash
# tests/trailerloc/run.sh : builds the trailer language test (the wanted language and TMDB's video choice) and runs it
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$ROOT/build"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/trailerloc/trailerloc_test.c" "$ROOT/src/core/trailerloc.c" "$ROOT/src/core/subs_lang.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" -lm \
  -o "$ROOT/build/trailerloc_test"
"$ROOT/build/trailerloc_test"
cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" -I"$ROOT/third_party/cjson" \
  "$ROOT/tests/trailerloc/trailer_test.c" "$ROOT/src/core/trailerloc.c" "$ROOT/src/core/subs_lang.c" "$ROOT/src/core/debuglog.c" "$ROOT/third_party/cjson/cJSON.c" -lm \
  -o "$ROOT/build/trailer_test"
"$ROOT/build/trailer_test"
