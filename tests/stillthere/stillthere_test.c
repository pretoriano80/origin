#include "core/stillthere.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
int main(void) {
  StillThere s = { 0 };
  double input = 100; /* the key that opened the first episode */
  assert(!still_ask(&s, input, 3));
  still_started(&s, 2000, input);
  still_started(&s, 4000, input);
  assert(s.run == 2 && !still_ask(&s, input, 3));
  still_started(&s, 6000, input);
  assert(s.run == 3 && still_ask(&s, input, 3) && !still_ask(&s, input, 5) && !still_ask(&s, input, 0));
  input = 6500; /* somebody pauses the fourth: they are there */
  assert(!still_ask(&s, input, 3));
  still_started(&s, 8000, input);
  assert(s.run == 1 && !still_ask(&s, input, 3));
  still_started(&s, 10000, input);
  still_started(&s, 12000, input);
  assert(still_ask(&s, input, 3));
  /* asked, answered, and the next one started by the answer's own countdown */
  input = 13900;
  assert(!still_ask(&s, input, 3));
  still_started(&s, 13910, input);
  assert(s.run == 1);
  /* another film hours later, opened by hand */
  input = 90000;
  still_started(&s, 95000, input);
  assert(s.run == 1 && !still_ask(&s, input, 3));
  puts("still there: all checks passed");
  return 0;
}
