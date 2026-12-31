/* src/core/refill.h, and a film on a line of a given speed, as mpv plays it */
#include "core/refill.h"
#include <stdio.h>
#include <string.h>
static int fails;
#define CHECK(x)                                  \
  do {                                            \
    if (!(x)) {                                   \
      fails++;                                    \
      printf("FAIL line %d: %s\n", __LINE__, #x); \
    }                                             \
  } while (0)
/* ten minutes on a line that brings `speed` seconds of film a second: how often it stops, how long in all, and the
   longest stop. ours 0: mpv's own rule */
static int watch(double speed, int ours, double *still, double *longest) {
  Refill r;
  memset(&r, 0, sizeof r);
  double have = 5, wait = 1, since = 0;
  int dry = 0, stops = 0;
  *still = *longest = 0;
  for (double t = 0; t < 600; t += 1 / 60.0) {
    have += speed / 60;
    if (!dry && have <= 0) {
      dry = 1;
      stops++;
      since = t;
    }
    if (ours)
      wait = rf_wait(&r, dry, t);
    if (dry && have >= wait)
      dry = 0;
    if (dry) {
      *still += 1 / 60.0;
      if (t - since > *longest)
        *longest = t - since;
    } else
      have -= 1 / 60.0;
  }
  return stops;
}
int main(void) {
  Refill r;
  memset(&r, 0, sizeof r);
  CHECK(rf_wait(&r, 0, 0) == 1);
  CHECK(rf_wait(&r, 1, 10) == 1); /* a hiccup */
  CHECK(rf_wait(&r, 0, 11) == 1);
  CHECK(rf_wait(&r, 1, 20) == 3 && rf_wait(&r, 1, 21) == 3); /* the same stop, not another */
  rf_wait(&r, 0, 22);
  CHECK(rf_wait(&r, 1, 40) == 8 && rf_wait(&r, 1, 51) == 8);
  CHECK(rf_wait(&r, 1, 53) == 1); /* long enough */
  rf_wait(&r, 0, 54);
  CHECK(rf_wait(&r, 1, 54 + 121) == 1); /* two good minutes: a hiccup again */
  double still, longest, still0, longest0;
  int n0 = watch(.82, 0, &still0, &longest0), n = watch(.82, 1, &still, &longest);
  CHECK(n0 > 80 && n < 16 && longest < 10.5 && still < still0 + 15);
  n = watch(.2, 1, &still, &longest);
  CHECK(longest < 13);
  CHECK(watch(1.1, 1, &still, &longest) == 0);
  if (!fails)
    puts("refill: ok");
  return fails != 0;
}
