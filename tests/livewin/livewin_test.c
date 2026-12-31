/* what of a live channel can be moved in, how far behind live it is, and the tries after it stops (core/livewin.h) */
#include "core/livewin.h"
#include <math.h>
#include <stdio.h>
static int bad;
#define OK(c)                                \
  do {                                       \
    if (!(c)) {                              \
      printf("line %d: %s\n", __LINE__, #c); \
      bad = 1;                               \
    }                                        \
  } while (0)
#define NEAR(a, b) OK(fabs((a) - (b)) < 0.6)
#define DT 0.1
/* a broadcast that keeps len seconds, watched `held` seconds behind its newest */
typedef struct {
  LiveWin w;
  double now, len, t;
} Ch;
static void run(Ch *c, double secs, int paused) {
  for (double s = 0; s < secs - 1e-6; s += DT) {
    c->now += DT;
    if (!paused)
      c->t += DT;
    livewin_tick(&c->w, c->now - c->len, c->now, c->t, paused, 0, DT);
  }
}
static Ch channel(double len) {
  Ch c;
  memset(&c, 0, sizeof c);
  c.len = len;
  c.now = 1000;
  c.t = 992; /* the player holds eight seconds */
  return c;
}
int main(void) {
  /* an hour of a channel: its end is always near, and it is never behind, never a file */
  Ch c = channel(900);
  run(&c, 3600, 0);
  OK(c.w.on && !c.w.away && c.w.behind == 0 && !c.w.file);
  NEAR(livewin_edge(&c.w), c.t);

  /* paused a minute, then on: a minute behind, and live is where it would have been */
  run(&c, 60, 1);
  NEAR(c.w.behind, 60);
  run(&c, 30, 0);
  NEAR(c.w.behind, 60);
  NEAR(livewin_edge(&c.w), c.now - 8);
  /* back to live */
  c.t = livewin_edge(&c.w);
  livewin_moved(&c.w);
  run(&c, 5, 0);
  OK(!c.w.away && c.w.behind == 0);

  /* ten seconds back: the place still reported for a moment after the seek does not count as live */
  livewin_moved(&c.w);
  run(&c, 1, 0);
  c.t -= 10;
  run(&c, 5, 0);
  NEAR(c.w.behind, 10);

  /* a pause of a second or two is not worth a word */
  c = channel(900);
  run(&c, 10, 0);
  run(&c, 1.5, 1);
  run(&c, 1, 0);
  OK(c.w.behind == 0 && !c.w.away);

  /* the usual channel, some segments long: nothing to move in, but a pause still leaves it behind */
  c = channel(30);
  run(&c, 60, 0);
  OK(!c.w.on && c.w.behind == 0);
  run(&c, 20, 1);
  run(&c, 5, 0);
  OK(!c.w.on);
  NEAR(c.w.behind, 20);

  /* no length at all */
  LiveWin w;
  memset(&w, 0, sizeof w);
  livewin_tick(&w, 0, 0, 50, 0, 0, DT);
  OK(!w.on && w.behind == 0);

  /* what a desktop's player keeps grows from nothing: the bar comes at 45 s and stays down to 25 */
  c = channel(44);
  run(&c, 1, 0);
  OK(!c.w.on);
  c.len = 46;
  run(&c, 1, 0);
  OK(c.w.on);
  c.len = 30;
  run(&c, 1, 0);
  OK(c.w.on);
  c.len = 20;
  run(&c, 1, 0);
  OK(!c.w.on);

  /* a film listed as a channel: its end stays, what is left runs out */
  memset(&w, 0, sizeof w);
  for (double t = 0; t < 30; t += DT)
    livewin_tick(&w, 0, 5400, t, 0, 0, DT);
  OK(w.file);
  /* a window whose places count from its start: the same length all along, the place drops back at each segment */
  memset(&w, 0, sizeof w);
  for (double t = 0; t < 600; t += DT)
    livewin_tick(&w, 0, 900, 700 + fmod(t, 6), 0, 0, DT);
  OK(w.on && !w.file);

  /* of another type than a channel: a broadcast whose end moves on in steps, one whose places count from its window's
     start, a recording, the same at half and at double speed, and one that was moved in and paused */
  for (int k = 0; k < 6; k++) {
    AirWatch a;
    memset(&a, 0, sizeof a);
    int is = 0;
    double pos = k == 0 ? 50 : 0, sp = k == 3 ? 0.5 : k == 4 ? 2 : 1;
    for (double t = 0; t < 60 && !is; t += DT) {
      int away = k == 5 && t > 10 && t < 20;
      if (!away)
        pos += DT * sp;
      if (k == 5 && t > 25 && t < 25 + 2 * DT)
        pos += 300;
      double hi = k == 0 ? 62 + 10 * floor(t / 10) : k == 1 ? 900 : 1500, at = k == 1 ? 860 + fmod(t, 6) : pos;
      is = livewin_air(&a, hi, at, away, k == 5 && t > 25 && t < 26, DT);
      OK(is == 0 || t > AIR_LOOK - 1);
    }
    OK(is == (k < 2 ? 1 : -1));
  }
  AirWatch none = { 0, 0 };
  for (double t = 0; t < 60; t += DT)
    OK(livewin_air(&none, 0, t, 0, 0, DT) == 0);

  OK(live_url_is_file("http://h/a/film.MP4?t=1"));
  OK(live_url_is_file("http://h/a/film.mkv|User-Agent=x"));
  OK(!live_url_is_file("http://h/live/u/p/12.ts"));
  OK(!live_url_is_file("http://h/live.m3u8?x=.mp4"));
  OK(!live_url_is_file(""));

  double last = 0;
  int n = 0;
  for (double s; (s = live_retry_wait(n)) >= 0; n++) {
    OK(s > last);
    last = s;
  }
  OK(n == 5 && live_retry_wait(n + 1) < 0);
  printf(bad ? "livewin: FAILED\n" : "livewin: ok\n");
  return bad;
}
