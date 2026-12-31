/* How much of the film mpv reads before it goes on after running dry. One second (its own rule) is right for a single
   hiccup, and wrong for a line a little slower than the film: that one plays five seconds, stops for one, and so on to
   the end. Each further stop within RF_NEAR_S asks for more, so the same line stops once in a while instead. A line far
   too slow is not kept waiting for it: after RF_PATIENCE_S what there is plays.
   Pure arithmetic with no clock of its own. */
#ifndef SB_REFILL_H
#define SB_REFILL_H

#define RF_FIRST_S 1.0
#define RF_NEAR_S 120.0
#define RF_PATIENCE_S 12.0

typedef struct {
  int stopped, n; /* it stands still, and how many stops there were close to one another */
  double at, over; /* when this stop began, when the last one was over */
} Refill;

/* Once a frame. dry: the film waits for its source (not for a jump, nor for its start). The seconds of film to read
   before it goes on */
static inline double rf_wait(Refill *r, int dry, double now) {
  if (dry && !r->stopped) {
    r->n = r->n && now - r->over < RF_NEAR_S ? r->n + 1 : 1;
    r->at = now;
  } else if (!dry && r->stopped)
    r->over = now;
  r->stopped = dry;
  if (!dry || now - r->at > RF_PATIENCE_S)
    return RF_FIRST_S;
  return r->n < 2 ? RF_FIRST_S : r->n == 2 ? 3 : 8;
}
#endif
