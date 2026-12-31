/* the load watch: when the TV's player is given up on for a stream it never opens, and when it is left waiting */
#include "core/loadwatch.h"
#include <stdio.h>

static int bad;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      bad++;                                      \
    }                                             \
  } while (0)

/* one frame a tenth of a second; the buffer grows by `rate` seconds of film per second of waiting until `stopAt`;
   returns the second the wait ended at, or -1 */
static double run(LoadWatch *w, double t0, unsigned gen, double rate, double stopAt, double total) {
  for (double t = 0; t < total; t += 0.1) {
    double b = (t < stopAt ? t : stopAt) * rate;
    if (lw_tick(w, t0 + t, gen, b, 0))
      return t;
  }
  return -1;
}

int main(void) {
  LoadWatch w;
  double g;

  /* a link the TV never opens: nothing buffered, over after the stall time */
  lw_reset(&w);
  g = run(&w, 100, 1, 0, 0, 200);
  CHECK(g >= LW_STALL_S - 0.2 && g <= LW_STALL_S + 0.2);

  /* a start that keeps filling is left alone until the ceiling */
  lw_reset(&w);
  g = run(&w, 100, 1, 1, 1e9, 200);
  CHECK(g >= LW_MAX_S - 0.2 && g <= LW_MAX_S + 0.2);

  /* a buffer that grows for 20 s and then stops: the stall time counts from its last growth */
  lw_reset(&w);
  g = run(&w, 100, 1, 1, 20, 200);
  CHECK(g >= 20 + LW_STALL_S - 0.2 && g <= 20 + LW_STALL_S + 0.7);

  /* a slow start that is quick enough to answer inside the stall time: never over */
  lw_reset(&w);
  CHECK(run(&w, 100, 1, 0, 0, LW_STALL_S - 1) < 0);

  /* a second address to try: given up on much sooner, and even a start that keeps filling has its limit */
  lw_reset(&w);
  double at = -1;
  for (double t = 0; t < 60 && at < 0; t += 0.1)
    if (lw_left(&w, 100 + t, 1, 0, 0, LW_ALT_STALL_S, LW_ALT_MAX_S) <= 0)
      at = t;
  CHECK(at >= LW_ALT_STALL_S - 0.2 && at <= LW_ALT_STALL_S + 0.2);
  lw_reset(&w);
  at = -1;
  for (double t = 0; t < 60 && at < 0; t += 0.1)
    if (lw_left(&w, 100 + t, 1, t, 0, LW_ALT_STALL_S, LW_ALT_MAX_S) <= 0)
      at = t;
  CHECK(at >= LW_ALT_MAX_S - 0.2 && at <= LW_ALT_MAX_S + 0.2);

  /* an excused moment (a pause) starts the wait over */
  lw_reset(&w);
  CHECK(run(&w, 100, 1, 0, 0, 25) < 0);
  CHECK(!lw_tick(&w, 200, 1, 0, 1));
  CHECK(run(&w, 300, 1, 0, 0, 25) < 0);

  /* a new load (the other address) starts the wait over, buffered or not */
  lw_reset(&w);
  CHECK(run(&w, 100, 1, 0, 0, 25) < 0);
  CHECK(!lw_tick(&w, 126, 2, 0, 0));
  g = run(&w, 126.1, 2, 0, 0, 100);
  CHECK(g >= LW_STALL_S - 0.5 && g <= LW_STALL_S + 0.2);

  /* growth of half a second or less is no progress (a counter that jitters) */
  lw_reset(&w);
  CHECK(!lw_tick(&w, 100, 1, 10, 0));
  CHECK(lw_tick(&w, 100 + LW_STALL_S, 1, 10.4, 0));

  if (bad) {
    printf("%d failed\n", bad);
    return 1;
  }
  printf("loadwatch: ok\n");
  return 0;
}
