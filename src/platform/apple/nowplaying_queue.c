#include "platform/apple/nowplaying_queue.h"
#include <pthread.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static NpqCommand queued[NPQ_SIZE];
static unsigned queueCount;
static int accepting, seeking;

static int needs_timeline(NpqKind kind) {
  return kind == NPQ_SKIP_BACK || kind == NPQ_SKIP_FWD || kind == NPQ_SEEK;
}

int npq_note(NpqKind kind, double position) {
  pthread_mutex_lock(&mu);
  int ok = accepting && (seeking || !needs_timeline(kind)) && queueCount < NPQ_SIZE;
  if (ok)
    queued[queueCount++] = (NpqCommand){ kind, position };
  pthread_mutex_unlock(&mu);
  return ok;
}

unsigned npq_take(NpqCommand out[NPQ_SIZE], int allow, int seekable) {
  pthread_mutex_lock(&mu);
  unsigned count = 0;
  if (allow)
    for (unsigned i = 0; i < queueCount; i++)
      if (seekable || !needs_timeline(queued[i].kind))
        out[count++] = queued[i];
  seeking = seekable;
  queueCount = 0;
  accepting = allow;
  pthread_mutex_unlock(&mu);
  return count;
}

void npq_run(const NpqCommand *cmds, unsigned count, int state, double pos, double dur,
             void (*cast)(int cmd, double pos)) {
  int paused = state == 3;
  for (unsigned i = 0; i < count; i++) {
    NpqCommand c = cmds[i];
    switch (c.kind) {
    case NPQ_PLAY:
    case NPQ_PAUSE:
    case NPQ_TOGGLE:
      paused = c.kind == NPQ_TOGGLE ? !paused : c.kind == NPQ_PAUSE;
      cast(paused ? 1 : 2, 0);
      continue;
    case NPQ_SKIP_BACK:
      pos -= NPQ_SKIP_S;
      break;
    case NPQ_SKIP_FWD:
      pos += NPQ_SKIP_S;
      break;
    case NPQ_SEEK:
      pos = c.position;
      break;
    case NPQ_NEXT:
    case NPQ_PREV:
      cast(c.kind == NPQ_NEXT ? 5 : 6, 0);
      return;
    }
    if (pos < 0)
      pos = 0;
    if (dur > 1 && pos > dur - 1)
      pos = dur - 1;
    cast(3, pos);
  }
}

static int cutRoute, cutBegan, cutEnd;
void npq_cut(NpqCut what) {
  pthread_mutex_lock(&mu);
  if (what == NPQ_CUT_ROUTE)
    cutRoute = 1;
  else if (what == NPQ_CUT_BEGAN) {
    cutBegan = 1;
    cutEnd = 0;
  } else
    cutEnd = what;
  pthread_mutex_unlock(&mu);
}

int npq_cut_take(int allow, int state) {
  static int held, stopped; /* paused by a cut that is not over; and the pause was seen */
  pthread_mutex_lock(&mu);
  int route = cutRoute, began = cutBegan, end = cutEnd, r = 0;
  cutRoute = cutBegan = 0;
  if (!allow || state < 1 || state > 3) {
    held = cutEnd = 0;
  } else if (route || began) {
    if (state != 3) {
      held = !route; /* (without the headphones it would go on out loud) */
      stopped = 0;
      r = 1;
    } else if (route)
      held = 0;
  } else {
    if (state == 3)
      stopped = 1;
    else if (stopped)
      held = 0; /* (played by hand) */
    if (end && (!held || stopped)) {
      r = held && end == NPQ_CUT_RESUME ? 2 : 0;
      held = cutEnd = 0;
    }
  }
  pthread_mutex_unlock(&mu);
  return r;
}
