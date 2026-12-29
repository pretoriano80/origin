/* Settings > Playback > Load before playing: how long a film waits for its first seconds to be read ahead. Pure, for
   tests/startbuf */
#ifndef SB_STARTBUF_H
#define SB_STARTBUF_H
#define STARTBUF_NONE 3.0 /* nothing is read ahead after this long: it will not be */
#define STARTBUF_STUCK 10.0 /* no more came for this long: play what there is */
#define STARTBUF_MOST 120.0 /* the longest wait */
typedef struct {
  double since, grewAt, best;
} StartBuf;
/* 1: wait on. want: the seconds chosen; ahead: the seconds ready (-1 not known); full: no more can be held */
static inline int startbuf_wait(StartBuf *b, double now, double want, double ahead, int full) {
  if (!(want > 0) || ahead >= want || (full && ahead >= 0))
    return 0;
  if (!(b->since > 0)) {
    b->since = b->grewAt = now;
    b->best = 0;
  }
  if (ahead > b->best + 0.1) {
    b->best = ahead;
    b->grewAt = now;
  }
  return !(now - b->since > STARTBUF_MOST || now - b->grewAt > STARTBUF_STUCK ||
           (ahead < 0 && now - b->since > STARTBUF_NONE));
}
#endif
