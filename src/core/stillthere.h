/* "Are you still watching?": counts the episodes in a row that started by themselves with nobody at the controls. No
   state of its own beyond this struct, so it can be tested alone (tests/stillthere) */
#ifndef SB_STILLTHERE_H
#define SB_STILLTHERE_H
typedef struct {
  int run; /* episodes started by themselves since the last sign of anybody */
  double at; /* when the last of them started (seconds, app_now) */
} StillThere;
/* the next episode starts by itself now; `input`: when a key, a finger, the pointer or another device last did
   something */
static inline void still_started(StillThere *s, double now, double input) {
  s->run = input > s->at ? 1 : s->run + 1;
  s->at = now;
}
/* whether the next one waits for an answer: `most` episodes went by untouched (0: never) */
static inline int still_ask(const StillThere *s, double input, int most) {
  return most > 0 && s->run >= most && input <= s->at;
}
#endif
