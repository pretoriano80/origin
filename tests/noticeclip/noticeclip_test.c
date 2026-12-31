/* which files are a debrid service's notice and which are the title (src/core/noticeclip.h) */
#include "core/noticeclip.h"
#include <stdio.h>
static int bad;
#define T(name, got, want)                                \
  do {                                                    \
    int g_ = (got), w_ = (want);                          \
    if (g_ != w_) {                                       \
      printf("FAIL %s: got %d, want %d\n", name, g_, w_); \
      bad++;                                              \
    }                                                     \
  } while (0)
int main(void) {
  T("30 s for a film", nc_is(30, 6300, 0, 0), 1);
  T("120 s for a film", nc_is(120, 6300, 0, 0), 1);
  T("120 s for an episode of 24 min", nc_is(120, 1440, 0, 0), 1);
  T("120 s, no runtime, 45 min the last time", nc_is(120, 0, 2700, 0), 1);
  T("120 s, no runtime, never played", nc_is(120, 0, 0, 0), 0);
  T("120 s kept from an earlier notice proves nothing", nc_is(120, 0, 120, 0), 0);
  T("30 s, no runtime", nc_is(30, 0, 0, 0), 0);
  T("80 s of a short of 2 min", nc_is(80, 120, 0, 0), 0);
  T("a short film of 7 min", nc_is(415, 420, 0, 0), 0);
  T("an episode of 5 min in a list that says 11", nc_is(300, 660, 0, 0), 0);
  T("80 s for one of 11 min, as before", nc_is(80, 660, 0, 0), 1);
  T("9 min 50 for one listed as 20", nc_is(590, 1200, 0, 0), 1);
  T("10 min and over is always the title", nc_is(600, 7200, 0, 0), 0);
  T("half a film", nc_is(3000, 7200, 0, 0), 0);
  T("a few MB for a whole film, 2 min", nc_is(120, 0, 0, 1), 1);
  T("a few MB for a whole film, 80 s, as before", nc_is(80, 0, 0, 1), 1);
  T("a cartoon of 7 min, the size of its season given", nc_is(420, 420, 0, 1), 0);
  T("the same with no runtime", nc_is(420, 0, 0, 1), 0);
  T("one of 2 min, the size of its season given", nc_is(125, 120, 0, 1), 0);
  T("2 min 30, played before as 4 min", nc_is(150, 0, 240, 1), 0);
  T("the length not known yet", nc_is(0, 7200, 0, 1), 0);
  printf(bad ? "noticeclip: %d FAILED\n" : "noticeclip: ok\n", bad);
  return bad != 0;
}
