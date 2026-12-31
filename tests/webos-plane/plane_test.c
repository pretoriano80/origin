/* The space a webOS 3/4 TV reads a video rectangle in (src/platform/webos/planespace.h), from its display mode. */
#include "planespace.h"
#include <stdio.h>

static int fails;
#define CHECK(c, ...)                              \
  do {                                             \
    if (!(c)) {                                    \
      fails++;                                     \
      fprintf(stderr, "FAIL line %d: ", __LINE__); \
      fprintf(stderr, __VA_ARGS__);                \
      fputc('\n', stderr);                         \
    }                                              \
  } while (0)

static void space(const char *forced, int mw, int mh, int w, int h) {
  PlaneSpace s = webos_plane_space(forced, mw, mh);
  CHECK(s.w == w && s.h == h, "display mode %dx%d (forced %s): %dx%d, want %dx%d", mw, mh, forced ? forced : "no", s.w,
        s.h, w, h);
}

int main(void) {
  space(NULL, 1280, 720, 1280, 720); /* a webOS 4.4 set */
  space(NULL, 1920, 1080, 1920, 1080); /* an OLED55C9 */
  space(NULL, 3840, 2160, 1920, 1080);
  space(NULL, 1366, 768, 1366, 768);
  space(NULL, 0, 0, 1280, 720); /* no answer */
  space("1920x1080", 1280, 720, 1920, 1080);
  space("nonsense", 1920, 1080, 1920, 1080);
  space("0x0", 0, 0, 1280, 720);
  if (fails) {
    fprintf(stderr, "%d failed\n", fails);
    return 1;
  }
  puts("webos plane space: ok");
  return 0;
}
