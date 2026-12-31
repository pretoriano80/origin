#!/bin/bash
# tests/tizenkeys/run.sh : a Samsung remote's keys by their Tizen names, through the host's table (host_bridge.c) and
# plat_map_key (plat_tizen.c), to the app's own keys. Only those two pieces are compiled, on the host, without a TV.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
sed -n '/^static const struct { const char \*name; SDL_Keycode key; } KEYS\[\] = {/,/^};/p' src/platform/tizen/host_bridge.c \
  > "$OUT/tizen_keys.inc"
sed -n '/^static struct HeldKey {/,/^} heldKeys/p; /^#define HELD_MS/p; /^static int key_repeats(/,/^}/p' \
  src/platform/tizen/host_bridge.c >> "$OUT/tizen_keys.inc"
sed -n '/^int plat_map_key(/,/^}/p' src/platform/tizen/plat_tizen.c >> "$OUT/tizen_keys.inc"
grep -q 'KEYS\[\]' "$OUT/tizen_keys.inc" && grep -q 'plat_map_key' "$OUT/tizen_keys.inc" ||
  { echo "tizenkeys: the key table or plat_map_key was not found" >&2; exit 1; }
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -Isrc -I"$OUT" \
  $(pkg-config --cflags sdl2) tests/tizenkeys/keys_test.c -o "$OUT/tizenkeys_test"
"$OUT/tizenkeys_test"
