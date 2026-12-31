/* src/core/cutoff.h : an end that mpv reports after a lost connection is not the film's. The lines and the times are
   the ones the Mac build wrote with a server that went away */
#include "core/cutoff.h"
#include <stdio.h>
static int fails;
#define CHECK(x)                                  \
  do {                                            \
    if (!(x)) {                                   \
      fails++;                                    \
      printf("FAIL line %d: %s\n", __LINE__, #x); \
    }                                             \
  } while (0)
static const char *const LOST = "http: Stream ends prematurely at 32543188, should be 18446744073709551615\n",
                         *const AGAIN = "http: Will reconnect at 32543188 in 7 second(s), error=Input/output error.\n",
                         *const SEEK = "Seek failed (to 4260096, size -78)\n";
static void play(CutOff *c, double from, double to) {
  for (double t = from; t <= to; t += 0.25)
    co_time(c, t);
}
int main(void) {
  CutOff c;
  double at = -1;
  /* a film watched to its end, with a jump on the way */
  co_reset(&c);
  play(&c, 0, 60);
  co_jump(&c, 500, 90);
  play(&c, 498, 600);
  CHECK(!co_end(&c, 600, &at));
  /* a break that mended: the film was read further */
  co_reset(&c);
  play(&c, 0, 30);
  co_log(&c, LOST, 80);
  co_log(&c, AGAIN, 80);
  play(&c, 30, 600);
  CHECK(!co_end(&c, 600, &at));
  /* one that did not, near the end of the film */
  co_reset(&c);
  play(&c, 4965, 4977.5);
  co_log(&c, LOST, 4977.7);
  CHECK(co_end(&c, 4977.7, &at) && at == 4977.5);
  /* what was read is played for minutes after the last try */
  co_reset(&c);
  play(&c, 0, 10);
  co_log(&c, LOST, 300);
  play(&c, 10, 300);
  CHECK(co_end(&c, 300, &at) && at == 300);
  /* a jump that could not be fetched: the clock goes to the film's end, and the place asked is the one to go to */
  co_reset(&c);
  play(&c, 0, 24);
  co_log(&c, AGAIN, 28);
  co_jump(&c, 64, 28);
  co_log(&c, SEEK, 28);
  co_time(&c, 600);
  CHECK(co_end(&c, 0, &at) && at == 64);
  /* the player shows another place instead, near the end, and stops there */
  co_reset(&c);
  play(&c, 530, 552);
  co_log(&c, AGAIN, 590);
  co_jump(&c, 120, 590);
  play(&c, 575, 585);
  co_log(&c, LOST, 585);
  CHECK(co_end(&c, 585, &at) && at == 120);
  play(&c, 585, 600); /* the connection comes back and it plays on to the end from there */
  CHECK(co_end(&c, 600, &at) && at == 120);
  /* a break long mended, then a jump that lands far before the place asked (few keyframes), near the end */
  co_reset(&c);
  play(&c, 0, 60);
  co_log(&c, LOST, 80);
  co_jump(&c, 590, 300);
  play(&c, 575, 600);
  CHECK(!co_end(&c, 600, &at));
  /* a jump that landed on the picture before the place, and a break later: where it plays, not where it jumped */
  co_reset(&c);
  play(&c, 0, 20);
  co_jump(&c, 100, 50);
  play(&c, 93, 150);
  co_log(&c, LOST, 150);
  CHECK(co_end(&c, 150, &at) && at == 150);
  /* it landed far off and the viewer stayed there */
  co_reset(&c);
  co_jump(&c, 120, 0);
  play(&c, 300, 340);
  co_log(&c, LOST, 340);
  CHECK(co_end(&c, 340, &at) && at == 340);
  /* a file that stops in the middle on its server, begun near there: every try is over before anything is read */
  co_reset(&c);
  co_log(&c, LOST, 0);
  co_read(&c, 44.9);
  play(&c, 44, 45);
  co_read(&c, 45.1);
  CHECK(co_end(&c, 45.1, &at) && at == 45);
  /* the same start, mended */
  co_reset(&c);
  co_log(&c, AGAIN, 0);
  co_read(&c, 0);
  co_read(&c, 3);
  play(&c, 0, 600);
  co_read(&c, 600);
  CHECK(!co_end(&c, 600, &at));
  /* other lines say nothing about the connection */
  co_reset(&c);
  play(&c, 0, 50);
  co_log(&c, "Audio/Video desynchronisation detected!", 50);
  CHECK(!co_end(&c, 50, &at));
  if (!fails)
    puts("cutoff: ok");
  return fails != 0;
}
