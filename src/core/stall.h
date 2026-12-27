/* Debug logs: what held the main thread, by name. A step timed here that took STALL_MS or more writes a [stall] line;
   the [slow] line of the same frame follows it. Steps can hold others: the inner one is written first. */
#ifndef SB_STALL_H
#define SB_STALL_H
#include "core/debuglog.h"
#include <stdio.h>
#include <time.h>

#define STALL_MS 40

static inline double stall_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
/* 0 with the debug logs off: nothing is timed then */
static inline double stall_begin(void) {
  return debug_logs_on() ? stall_now() : 0;
}
/* the time since stall_begin when it is worth a line, else 0 */
static inline double stall_over(double t0) {
  double ms = t0 > 0 ? stall_now() - t0 : 0;
  return ms >= STALL_MS ? ms : 0;
}
static inline void stall_end(double t0, const char *what) {
  double ms = stall_over(t0);
  if (ms > 0)
    fprintf(stderr, "[stall] %.0f ms: %s\n", ms, what);
}
#define STALL_STEP(what, step)      \
  do {                              \
    double stallT0 = stall_begin(); \
    step;                           \
    stall_end(stallT0, what);       \
  } while (0)

#endif
