#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
d="$(mktemp -d)"; trap 'rm -rf "$d"' EXIT
for fmt in mkv mp4; do
  codec=libx264; [ "$fmt" = mp4 ] && codec=libx265
  ffmpeg -v error -f lavfi -i color=red:s=320x180:d=3 -f lavfi -i color=blue:s=320x180:d=3 \
    -filter_complex '[0:v][1:v]concat=n=2:v=1:a=0,noise=alls=20:allf=t' -c:v "$codec" -crf 12 -g 25 -pix_fmt yuv420p -preset ultrafast \
    "$d/test.$fmt"
done
# as many frames as two hours have, in five minutes: an index of several MB at the end of the file
ffmpeg -v error -f lavfi -i color=red:s=64x36:r=1000:d=300 -map 0 -map 0 -c:v libx264 -preset ultrafast -bf 2 -g 2000 \
  "$d/long.mp4"
python3 tests/seekpreview/decode.py "$1" "$d/test.mkv" "$d/test.mp4" "$d/long.mp4"
suffix=so
if [ "$(uname)" = Darwin ]; then suffix=dylib; fi
cp "$1" "$d/libseekpreview.$suffix"
mkdir -p "$d/OpenGL"
printf 'typedef unsigned int GLuint;\n' >"$d/OpenGL/gl.h"
cc -std=c11 -D_GNU_SOURCE -D_DEFAULT_SOURCE -Isrc -I"$d" -include src/platform/desktop/target.h \
  -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) ${SB_ASAN:+-fsanitize=address,undefined} tests/seekpreview/worker.c -ldl -lpthread -lm -o "$d/worker"
(cd "$d" && ./worker test.mkv)
