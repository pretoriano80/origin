#include "core/hzwatch.h"
#include <math.h>
#include <string.h>

#define AGAIN_MS 20000 /* between two readings */
#define LOOK_MS 60000 /* a screen not at 60 is looked at after this long, while the app is in use (LOOK_IDLE_S); */
#define LOOK_MORE 3 /* twice as long each time nothing changed, this many times (an old TV is at 48 for good) */
#define LOOK_IDLE_S 28 /* (an idle TV draws every 33 ms from 30 s on: left in peace) */
#define FILM_MS 8000 /* a film plays this long first: the TV has changed its screen by then */

void hzw_init(HzWatch *w, int off, int again) {
  memset(w, 0, sizeof *w);
  w->off = off;
  w->again = again;
  w->base = w->cur = 60;
  w->due = 1;
}
void hzw_back(HzWatch *w) {
  if (w->again)
    w->due = 1;
  w->same = 0;
}
int hzw_match(float *iv, int n, float *med) {
  static const int R[] = { 48, 50, 60 };
  for (int i = 1; i < n; i++) {
    float x = iv[i];
    int j = i - 1;
    while (j >= 0 && iv[j] > x) {
      iv[j + 1] = iv[j];
      j--;
    }
    iv[j + 1] = x;
  }
  *med = iv[n / 4]; /* (the quicker quarter: a frame that waits on the app is not the screen) */
  float best = 0.6f;
  int hz = 0;
  for (int i = 0; i < 3; i++) {
    float d = 1000.0f / R[i] - *med;
    if (d < 0)
      d = -d;
    if (d < best) {
      best = d;
      hz = R[i];
    }
  }
  return hz;
}
/* The last frames, each as long as the next, at 48 or 50: the app was held to the screen's pace, as it draws at 60
   while it reads. At 60 there is nothing to tell its own pace from the screen's, so that takes the whole reading. (A
   reading took a second with no key pressed: after Live TV it was a minute before one got through) */
static int hzw_slow(const float *iv, int n, float *med) {
  if (n < HZW_SURE)
    return 0;
  float lo = 1e9f, hi = 0, sum = 0;
  for (int i = n - HZW_SURE; i < n; i++) {
    lo = fminf(lo, iv[i]);
    hi = fmaxf(hi, iv[i]);
    sum += iv[i];
  }
  *med = sum / HZW_SURE;
  if (hi - lo > 2.5f)
    return 0;
  return fabsf(*med - 20.0f) < 0.35f ? 50 : fabsf(*med - 1000.0f / 48) < 0.35f ? 48 : 0;
}
static int about(float f, float want) {
  return f > want - 0.1f && f < want + 0.1f;
}
static void clip_note(HzWatch *w, const HzIn *in) {
  if (in->loaded && !w->clip) {
    w->clip = 1;
    w->clipDone = w->clipTries = 0;
    w->clipAt = in->now;
  } else if (!in->loaded && w->clip) {
    w->clip = 0;
    w->same = 0;
    if (w->again)
      w->due = 1; /* (the screen stays as the film had it, for a while) */
  }
}
static int wanted(HzWatch *w, const HzIn *in) { /* 1: read it now, 2: a film's */
  if (in->now < w->next || in->idle <= HZW_CALM_S)
    return 0;
  if (w->again && in->film && w->clip && !w->clipDone && in->now - w->clipAt > FILM_MS)
    return 2;
  if (!in->quiet || in->loaded)
    return 0;
  return w->due ||
         (w->again && w->base != 60 && in->idle < LOOK_IDLE_S && in->now - w->readAt > (double)(LOOK_MS << w->same));
}
unsigned hzw_frame(HzWatch *w, const HzIn *in) {
  unsigned r = 0;
  if (w->off)
    return 0;
  clip_note(w, in);
  if (!w->reading) {
    int k = wanted(w, in);
    if (k) {
      w->reading = 1;
      w->film = k == 2;
      w->n = 0;
      w->last = 0;
      r |= HZW_START;
    }
  } else if (in->idle < 0.5f || (w->film ? !in->film : in->loaded)) {
    w->reading = 0; /* a key or a video: read at the next quiet moment */
    r |= HZW_STOP;
  } else {
    if (w->last > 0)
      w->iv[w->n++] = (float)(in->now - w->last);
    w->last = in->now;
    int slow = hzw_slow(w->iv, w->n, &w->med);
    if (slow || w->n == HZW_N) {
      int hz = slow ? slow : hzw_match(w->iv, HZW_N, &w->med);
      w->reading = 0;
      w->next = in->now + AGAIN_MS;
      r |= HZW_STOP | HZW_READ;
      if (hz) {
        w->same = hz != w->base ? 0 : w->same < LOOK_MORE ? w->same + 1 : w->same;
        w->base = hz;
        w->readAt = in->now;
        w->tries = 0;
        if (w->film)
          w->clipDone = 1;
        else
          w->due = 0;
      } else if (w->film) /* something was busy: again in 20 s, a few times */
        w->clipDone = ++w->clipTries >= 3;
      else if (++w->tries >= 30)
        w->due = w->tries = 0;
    }
  }
  /* a 25 or 50 fps clip makes a 60 Hz TV run its screen at 50: followed at once, until its screen has been read */
  int want = w->clip && !w->clipDone && w->base == 60 && (about(in->fps, 25) || about(in->fps, 50)) ? 50 : w->base;
  if (want != w->cur) {
    w->cur = want;
    r |= HZW_RATE;
  }
  return r;
}
