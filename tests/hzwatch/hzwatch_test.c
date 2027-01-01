/* When the screen's rate is read and what the app then paces at (core/hzwatch.c), on a made-up TV: its screen changes
   its rate with what it shows and stays so for a while. A frame waits for the app's own pace, and for the screen while
   it is being read. */
#include "core/hzwatch.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                    \
    }                                             \
  } while (0)

static HzWatch w;
static HzIn in;
static int screen, pace, waits, reads, starts, rates;
static void fresh(int again) {
  hzw_init(&w, 0, again);
  memset(&in, 0, sizeof in);
  in.now = 5000;
  in.quiet = 1;
  screen = pace = 60;
  waits = reads = starts = rates = 0;
}
static void run(double secs) { /* frames for so long, nothing pressed */
  for (double end = in.now + secs * 1000; in.now < end;) {
    double ms = 1000.0 / (waits ? 60 : pace);
    if (waits) /* shown at the screen's next turn */
      ms = ceil(ms * screen / 1000.0 - 0.01) * 1000.0 / screen;
    in.now += ms;
    in.idle += (float)(ms / 1000);
    unsigned r = hzw_frame(&w, &in);
    CHECK(!(r & HZW_START) || !waits);
    if (r & HZW_START)
      waits = 1, starts++;
    if (r & HZW_STOP)
      waits = 0;
    reads += !!(r & HZW_READ);
    if (r & HZW_RATE)
      pace = w.cur, rates++;
  }
}
static void key(void) {
  in.idle = 0;
}
static void play(float fps) {
  key();
  in.quiet = 0;
  in.loaded = in.film = 1;
  in.fps = fps;
}
static void stop(void) {
  key();
  in.quiet = 1;
  in.loaded = in.film = 0;
  in.fps = 0;
}

int main(void) {
  float iv[HZW_N], med;
  for (int i = 0; i < HZW_N; i++)
    iv[i] = i % 7 ? 19.7f : 41;
  CHECK(hzw_match(iv, HZW_N, &med) == 50);
  for (int i = 0; i < HZW_N; i++)
    iv[i] = 20.7f;
  CHECK(hzw_match(iv, HZW_N, &med) == 48);
  for (int i = 0; i < HZW_N; i++)
    iv[i] = 33;
  CHECK(hzw_match(iv, HZW_N, &med) == 0);

  /* from Live TV: 50 at first; the TV goes back to 60 and so does the app */
  fresh(1);
  screen = 50;
  run(0.9);
  CHECK(starts == 0); /* (not while keys are pressed) */
  run(0.5);
  CHECK(pace == 50 && reads == 1);
  screen = 60;
  run(20);
  key();
  run(25);
  key();
  run(28);
  CHECK(pace == 60);
  int n = reads;
  key();
  run(600);
  CHECK(reads == n); /* at 60: left in peace */

  /* moving about after Live TV, a key every 1.4 s: known at the first pause, not at the first quiet minute */
  fresh(1);
  screen = 50;
  for (int i = 0; i < 2; i++) {
    key();
    run(1.4);
  }
  CHECK(pace == 50 && reads == 1);
  /* frames of uneven length say nothing, nor do the app's own 60 */
  fresh(1);
  for (int i = 0; i < 20; i++) {
    key();
    run(1.4);
  }
  CHECK(pace == 60 && reads == 0);

  /* a screen at 48 for good: looked at less and less, and never while the app is left alone */
  fresh(1);
  screen = 48;
  for (int i = 0; i < 180; i++) { /* an hour, a key every 20 s */
    key();
    run(20);
  }
  CHECK(pace == 48 && reads > 4 && reads < 14);
  n = reads;
  run(3600);
  CHECK(reads <= n + 1);

  /* the app is started at 50, a 24 fps film puts the screen at 60, and then at 48 */
  fresh(1);
  screen = 50;
  run(6);
  CHECK(pace == 50);
  play(23.976f);
  screen = 60;
  run(30);
  CHECK(pace == 60 && reads == 2);
  run(600);
  CHECK(reads == 2); /* (once a film) */
  screen = 48;
  stop();
  run(30);
  CHECK(pace == 48); /* (read after the film, not taken for 60) */
  screen = 60;
  hzw_back(&w); /* another app was in front */
  key();
  run(30);
  CHECK(pace == 60);

  /* a 25 fps clip: 50 at once, before anything is read; what is read wins */
  fresh(1);
  run(6);
  play(25);
  run(0.1);
  CHECK(pace == 50);
  screen = 60;
  run(30);
  CHECK(pace == 60);
  stop();
  run(1);
  CHECK(pace == 60);

  /* a trailer behind Home is no film: followed, not read */
  fresh(1);
  run(6);
  n = reads;
  in.loaded = 1;
  in.quiet = 0;
  in.fps = 50;
  run(60);
  CHECK(reads == n && pace == 50);
  in.loaded = 0;
  in.quiet = 1;
  run(0.1);
  CHECK(pace == 60);

  /* a key stops a reading at once, and it is made later */
  fresh(1);
  screen = 50;
  run(1.1);
  CHECK(waits == 1);
  key();
  run(0.1);
  CHECK(waits == 0 && reads == 0 && pace == 60);
  run(6);
  CHECK(pace == 50);

  /* frames that fit no rate: given up in a film after three readings */
  fresh(1);
  run(6);
  play(24);
  screen = 30;
  run(300);
  CHECK(reads == 4 && pace == 60);

  /* read once only, where asked so; nothing at all when off */
  fresh(0);
  screen = 50;
  run(6);
  screen = 60;
  hzw_back(&w);
  key();
  run(28);
  play(24);
  run(60);
  stop();
  run(100);
  CHECK(reads == 1 && pace == 50);
  fresh(1);
  w.off = 1;
  screen = 50;
  run(60);
  CHECK(starts == 0 && rates == 0);

  printf(fails ? "hzwatch: %d FAILED\n" : "hzwatch: ok\n", fails);
  return fails != 0;
}
