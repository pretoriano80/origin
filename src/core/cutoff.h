/* Whether the end mpv reports is the film's, or only the end of what it had read when the stream's server went away.
   mpv gives up on a lost connection after about a minute (at once when the server refuses) and then reports a plain end
   of file, without an error. A jump that could not be fetched ends the same way, with the clock at the film's full
   length. What it writes in its log tells them apart: FFmpeg's reader names every break, and it has not read anything
   since. Pure arithmetic: the engine passes what mpv says. */
#ifndef SB_CUTOFF_H
#define SB_CUTOFF_H
#include <string.h>

#define CO_READ_S 2.0 /* the read part of the film grew by this much after a break: the connection came back */
#define CO_BEFORE_S 20.0 /* a jump lands on the picture before the place asked, never by more than this */
#define CO_AFTER_S 5.0
#define CO_WATCHED_S 30.0 /* the film went on for this long somewhere else: that is where the viewer is */
#define CO_STEP_S 5.0 /* the clock moved by more than this at once: a jump, not the film playing */

typedef struct {
  int broke;
  double read; /* how far the film was read at the last break; 0: not known then, the next value counts */
  double t; /* where it plays */
  double jump, went; /* a place asked for and not reached yet (-1 none); the time played elsewhere since */
} CutOff;

static inline void co_reset(CutOff *c) {
  memset(c, 0, sizeof *c);
  c->jump = -1;
}
/* a line of mpv's log; read: the end of what is read (demuxer-cache-time, 0 unknown) */
static inline void co_log(CutOff *c, const char *line, double read) {
  if (strstr(line, "Stream ends prematurely") || strstr(line, "Will reconnect at") || strstr(line, "Seek failed")) {
    c->broke = 1;
    c->read = read;
  }
}
/* the end of what is read, as mpv tells it (often a moment after the break, and only then for a film that starts) */
static inline void co_read(CutOff *c, double read) {
  if (c->broke && c->read <= 0)
    c->read = read;
}
static inline int co_mended(const CutOff *c, double read) {
  return read > c->read + CO_READ_S;
}
static inline void co_jump(CutOff *c, double to, double read) {
  if (co_mended(c, read))
    c->broke = 0; /* (an old break says nothing about this jump) */
  c->jump = to;
  c->went = 0;
}
/* the film's clock, while no jump is on its way */
static inline void co_time(CutOff *c, double t) {
  double step = t - c->t;
  c->t = t;
  if (c->jump < 0)
    return;
  if (t > c->jump - CO_BEFORE_S && t < c->jump + CO_AFTER_S)
    c->jump = -1;
  else if (step > 0 && step < CO_STEP_S && (c->went += step) > CO_WATCHED_S)
    c->jump = -1;
}
/* mpv reports the end. 1: the stream was cut off, and *at is the place to go on from */
static inline int co_end(const CutOff *c, double read, double *at) {
  if (!c->broke || (c->jump < 0 && co_mended(c, read)))
    return 0; /* (a jump that broke and never arrived is not over because the film was read on from somewhere else) */
  *at = c->jump >= 0 ? c->jump : c->t;
  return 1;
}
#endif
