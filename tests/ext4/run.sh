#!/bin/bash
# tests/ext4/run.sh : an EXT4 drive on a rooted TV. When the app asks for it (ext4_webos.c), and what the script it runs as
# root does (packaging/webos/scripts/ext4-drive.sh), on a real EXT4 image with the TV's folders laid out in a private
# namespace. The second part needs root and loop devices: without them it says so and is left out
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; OUT="${OUT:-$ROOT/build}"; mkdir -p "$OUT"
cc -std=c11 -D_GNU_SOURCE -DSB_WEBOS=1 '-DSB_APP_ID="app.id"' -Wall -Wextra -O1 -g ${SB_ASAN:+-fsanitize=address,undefined} -I"$ROOT/src" \
  -I"$ROOT/third_party/cjson" "$ROOT/tests/ext4/ext4_test.c" "$ROOT/third_party/cjson/cJSON.c" $(pkg-config --cflags sdl2 2>/dev/null) -lm -lpthread -o "$OUT/ext4_test"
"$OUT/ext4_test"
W=$(mktemp -d "$OUT/ext4.XXXXXX")
LOOPS=()
finish() { for L in "${LOOPS[@]}"; do losetup -d "$L" || true; done; rm -rf "$W"; }
trap finish EXIT
if [ "$(id -u)" != 0 ] || ! grep -qw ext4 /proc/filesystems || ! command -v mke2fs >/dev/null || ! unshare -m -p --fork --mount-proc true 2>/dev/null; then
  echo "the script's own test: left out (it needs root, EXT4 and namespaces)"; exit 0
fi
for N in 1 2; do
  dd if=/dev/zero of="$W/$N.img" bs=1M count=16 status=none
  mke2fs -q -F -t ext4 "$W/$N.img"
  L=$(losetup -f --show "$W/$N.img" 2>/dev/null) || { echo "the script's own test: left out (no loop devices)"; exit 0; }
  LOOPS+=("$L")
done
unshare -m -p --fork --mount-proc bash "$ROOT/tests/ext4/tv.sh" "${SCRIPT:-$ROOT/packaging/webos/scripts/ext4-drive.sh}" "$W" "${LOOPS[@]}"
