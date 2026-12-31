#ifndef SB_LIVEWIN_H
#define SB_LIVEWIN_H
#include <string.h>
#include <strings.h>

/* A live channel in the player. Its stream has no length: what a platform calls one is the end of what can be watched
   now, and it moves on with the broadcast. lo..hi is the part the viewer can move in, hi - lo long; most channels have
   none worth a bar. */
#define LIVEWIN_ON 45.0 /* seconds to move in before the channel gets a seek bar... */
#define LIVEWIN_OFF 25.0 /* ... and those under which it goes again */
#define LIVEWIN_NEAR 3.0 /* this close to where the channel plays by itself is live */
#define LIVEWIN_HOLD 2.0 /* a seek's own time to land: the old position still reported is not its result */

typedef struct {
  int on; /* there is a window */
  int away; /* paused or moved since the picture was live */
  double lo, hi;
  double gap; /* how far behind hi the channel plays by itself (what the player holds ahead) */
  double held; /* seconds paused since then */
  double hold; /* seconds left before a position is believed again */
  double behind; /* seconds behind live, 0 at it */
  int file; /* it has a length after all: a film or a recording listed as a channel */
  double fHi, fLeft, fPlay; /* the end and what was left of it when the look at that began, and the seconds since */
} LiveWin;

static inline void livewin_moved(LiveWin *w) {
  w->away = 1;
  w->hold = LIVEWIN_HOLD;
  w->fHi = 0;
}
/* A file's end stays where it is while what is left of it runs out second by second. A broadcast's moves on, or, where
   places count from the window's start, what is left stays about the same. */
static inline void livewin_file(LiveWin *w, double hi, double t, double dt) {
  double left = hi - t, d = hi - w->fHi;
  if (!(hi > 0) || d > 0.5 || d < -0.5) {
    w->fHi = hi > 0 ? hi : 0;
    w->fLeft = left;
    w->fPlay = 0;
    return;
  }
  w->fPlay += dt;
  if (w->fPlay >= 20 && w->fLeft - left >= 15 && left > 60)
    w->file = 1;
}
static inline void livewin_tick(LiveWin *w, double lo, double hi, double t, int paused, int settling, double dt) {
  double len = hi - lo;
  if (!(lo >= 0) || !(len > 0))
    len = 0;
  w->on = len >= (w->on ? LIVEWIN_OFF : LIVEWIN_ON);
  w->lo = w->on ? lo : 0;
  w->hi = w->on ? hi : 0;
  if (paused) {
    w->away = 1;
    w->held += dt;
  }
  if (w->hold > 0)
    w->hold -= dt;
  else if (!paused && !settling)
    livewin_file(w, hi, t, dt);
  if (!w->away) {
    w->gap = hi > t ? hi - t : 0;
    w->behind = 0;
    return;
  }
  double b = w->on ? hi - t - w->gap : w->held;
  if (settling || w->hold > 0)
    return;
  w->behind = b > 0 ? b : 0;
  if (!paused && w->behind < LIVEWIN_NEAR) {
    w->away = 0;
    w->held = w->behind = 0;
  }
}
/* Something of another type than a channel (a match of a sports addon, "events"): a broadcast or a recording? What is
   left of a recording runs out second by second while it plays; of a broadcast it stays about the same, give or take a
   segment. 1: a broadcast, -1: a recording, 0: not known yet. still: no time counts now (paused, loading); moved: it
   was moved in, or plays at another speed, so the look begins again */
#define AIR_LOOK 30.0
typedef struct {
  double left, play;
} AirWatch;
static inline int livewin_air(AirWatch *w, double hi, double t, int still, int moved, double dt) {
  if (moved || !(hi > 0)) {
    w->play = 0;
    return 0;
  }
  if (still)
    return 0;
  if (!(w->play > 0))
    w->left = hi - t;
  w->play += dt;
  if (w->play < AIR_LOOK)
    return 0;
  return w->left - (hi - t) < 14 ? 1 : -1; /* (half speed takes 15 off a recording) */
}
/* where live is in the window */
static inline double livewin_edge(const LiveWin *w) {
  double e = w->hi - (w->gap > 1 ? w->gap : 1);
  return e > w->lo ? e : w->lo;
}

/* a playlist's entry that is a file, not a broadcast (a film or a recording listed among the channels) */
static inline int live_url_is_file(const char *url) {
  static const char *const EXT[] = { ".mp4", ".mkv", ".avi", ".mov", ".m4v", ".webm" };
  size_t n = strcspn(url, "?#|");
  for (size_t i = 0; i < sizeof EXT / sizeof *EXT; i++) {
    size_t k = strlen(EXT[i]);
    if (n > k && !strncasecmp(url + n - k, EXT[i], k))
      return 1;
  }
  return 0;
}

/* A channel that stops is asked for again by itself: how many seconds from the stop to try number n (from 0), -1 when
   it has been asked often enough and the viewer is told */
static inline double live_retry_wait(int n) {
  static const double W[] = { 0.5, 2, 4, 8, 15 };
  return n < (int)(sizeof W / sizeof *W) ? W[n] : -1;
}
#define LIVE_STALL 20.0 /* seconds without a new picture that count as a stop */
#define LIVE_STEADY 30.0 /* seconds of picture after which the tries are counted from 0 again */
#endif
