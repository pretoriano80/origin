/* The refresh rate a TV is asked for (core/matchrate.h): the film's while it is open, kept through the start of a next
   episode, the system's own again after the film, and as few changes as can be (each is a moment of black). */
#include "core/matchrate.h"
#include <stdio.h>

static MatchRate m;
static unsigned now;
static int fails, changes;
static float last;

static float run(int on, int open, float fps, unsigned ms) {
  float r = 0;
  for (unsigned end = now + ms; now != end; now += 10) {
    r = match_rate(&m, on, open, fps, now);
    changes += r != last;
    last = r;
  }
  return r;
}
static void check(int ok, const char *what) {
  if (!ok) {
    fails++;
    printf("FAIL %s (asked %.3f, %d changes)\n", what, last, changes);
  }
}

int main(void) {
  now = 0xffffff00u; /* (the clock starts again during the test) */
  check(run(1, 0, 0, 5000) == 0 && !changes, "nothing is open");
  check(run(1, 0, 24, 5000) == 0 && !changes, "a card's trailer changes nothing");
  check(run(1, 1, 0, 2000) == 0 && !changes, "a film that is still loading");
  check(run(1, 1, 23.976f, 9000) == 23.976f && changes == 1, "the film's rate, once");
  run(1, 1, 0, 4000); /* the next episode, without leaving the player */
  check(run(1, 1, 23.98f, 9000) == 23.976f && changes == 1, "a next episode of the same rate");
  run(1, 0, 0, 2500);
  check(run(1, 1, 0, 9000) == 23.976f && changes == 1, "opened again soon");
  check(run(1, 1, 25, 9000) == 25 && changes == 2, "one of another rate");
  check(run(1, 1, 1000, 100) == 0, "a file whose rate means nothing");
  check(run(1, 1, 59.94f, 100) == 59.94f, "sports at 59.94");
  check(run(0, 1, 59.94f, 100) == 0, "turned off while it plays");
  run(1, 1, 24, 100);
  check(run(1, 0, 0, 2900) == 24, "a moment after the film");
  check(run(1, 0, 0, 200) == 0, "then the system's own");
  if (!fails)
    printf("matchrate: ok\n");
  return fails != 0;
}
