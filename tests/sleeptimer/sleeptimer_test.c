#include "core/sleeptimer.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
int main(void) {
  SleepTimer s = { 0 };
  static const int want[] = { 15, 30, 45, 60, 90, SLEEP_EPISODE, SLEEP_OFF, 15 };
  for (int i = 0; i < 8; i++) {
    sleep_step(&s, 100, 1);
    assert(s.mode == want[i]);
  }
  for (int i = 0; i < 5; i++) /* a film: no "end of the episode" */
    sleep_step(&s, 100, 0);
  assert(s.mode == SLEEP_OFF);
  assert(sleep_tick(&s, 1e9) == SLEEP_NOTHING && !sleep_left(&s, 0));
  s.mode = SLEEP_EPISODE; /* the next title is a film: the button goes on from Off */
  sleep_step(&s, 100, 0);
  assert(s.mode == SLEEP_OFF);
  sleep_step(&s, 1000, 0);
  assert(s.mode == 15 && sleep_left(&s, 1000) == 15 && sleep_left(&s, 1001) == 15 && sleep_left(&s, 1060) == 14);
  assert(sleep_tick(&s, 1000 + 839) == SLEEP_NOTHING);
  assert(sleep_tick(&s, 1000 + 840) == SLEEP_WARN && sleep_tick(&s, 1000 + 841) == SLEEP_NOTHING);
  assert(!sleep_fading(&s, 1000 + 879) && sleep_fading(&s, 1000 + 880) == 20 && sleep_fading(&s, 1000 + 899) == 1);
  assert(!sleep_fading(&s, 1000 + 900));
  assert(sleep_tick(&s, 1000 + 900) == SLEEP_NOW && s.mode == SLEEP_OFF);
  assert(sleep_tick(&s, 1000 + 901) == SLEEP_NOTHING);
  sleep_step(&s, 0, 0);
  assert(sleep_tick(&s, 5000) == SLEEP_NOW); /* (the TV slept past it) */
  s.mode = SLEEP_EPISODE;
  assert(sleep_tick(&s, 1e9) == SLEEP_NOTHING && !sleep_left(&s, 0));
  puts("sleep timer: all checks passed");
  return 0;
}
