#!/bin/bash
# Check the Java forwarding rule and exercise the native handler without the Android SDK.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
OUT="${OUT:-$ROOT/build}"
mkdir -p "$OUT"
activity=packaging/android/app/src/main/java/tv/stremioorigin/app/MainActivity.java
if ! grep -Eq 'case KeyEvent.KEYCODE_MEDIA_PLAY:[[:space:]]*m[[:space:]]*=[[:space:]]*KeyEvent.KEYCODE_MEDIA_EJECT;[[:space:]]*break;' "$activity"; then
  echo "MainActivity must forward dedicated Play as Eject" >&2
  exit 1
fi
# the headphones' button and the skip keys, which SDL has no name for, as keys it does
for m in 'KEYCODE_MEDIA_SKIP_FORWARD:.*KEYCODE_MEDIA_FAST_FORWARD;' 'KEYCODE_MEDIA_SKIP_BACKWARD:.*KEYCODE_MEDIA_REWIND;' 'KEYCODE_HEADSETHOOK:'; do
  grep -Eq "case KeyEvent.$m" "$activity" || { echo "MainActivity must forward $m" >&2; exit 1; }
done

# Only plat_map_key needs to compile on the host. SDL translates MEDIA_EJECT to SDL_SCANCODE_EJECT.
sed -n '/^int plat_map_key(/,/^}/p' src/platform/android/plat_android.c > "$OUT/android_map_key.inc"
cc -std=c11 -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -Isrc -I"$OUT" \
  $(pkg-config --cflags sdl2) tests/androidkeys/keys_test.c -o "$OUT/androidkeys_test"
"$OUT/androidkeys_test"
