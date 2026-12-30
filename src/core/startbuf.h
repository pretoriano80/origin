/* Settings > Playback > Load before playing: how long a film waits for its first seconds to be read ahead. Pure, for
   tests/startbuf */
#ifndef SB_STARTBUF_H
#define SB_STARTBUF_H
#define STARTBUF_NONE 3.0 /* nothing is read ahead after this long: it will not be */
#define STARTBUF_STUCK 10.0 /* no more came for this long: play what there is */
#define STARTBUF_MOST 120.0 /* the longest wait */
typedef struct {
  double since, grewAt, best;
  double stuck; /* another STARTBUF_STUCK; 0: that */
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
  return !(now - b->since > STARTBUF_MOST || now - b->grewAt > (b->stuck > 0 ? b->stuck : STARTBUF_STUCK) ||
           (ahead < 0 && now - b->since > STARTBUF_NONE));
}

/* A film that ran dry because it comes in slower than it plays: held again until some of it is ready, else it goes on
   with nothing in hand and stops a few seconds later. in, film: Mb/s (0 not known); held: how many times before.
   Seconds to wait for; 0: no hold (it runs dry for another reason, or there is plenty) */
#define REBUF_STUCK 20.0 /* (a download that ends and the next one's start, twice, are within it) */
#define REBUF_LOW 3.0 /* less than this is ready: it did run dry */
static inline double rebuf_want(double ahead, double in, double film, int held) {
  if (!(film > 0) || ahead < 0 || ahead >= REBUF_LOW)
    return 0;
  if (in >= film * 1.5)
    return 5; /* (a short gap on a fast line) */
  return held < 1 ? 15 : 30;
}
#endif
