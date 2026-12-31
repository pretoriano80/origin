/* The app sent to the back while a film loads: it goes on loading on the return, a film that was up stays paused, and a
   stream found meanwhile starts on the return. The player here is a TV's: paused, it never shows its first picture. */
#include "core/video.h"
#include "core/loadwatch.h"
#include <assert.h>
#include <stdio.h>

static struct {
  int open, closing, failed, live, awayHeld, startBack, sbDone;
  double sbHeld, rbHeld;
  LoadWatch nl, altWait;
  struct {
    int conv;
    double convT0;
  } dts;
} P;
static char status[8];
static double clk;
static double now_(void) {
  return clk;
}
static VidState st;
static int away, loads, saves;
VidState video_state(void) {
  return st;
}
void video_play(void) {
  if (st == VID_PAUSED)
    st = VID_PLAYING;
}
void video_pause(void) {
  st = VID_PAUSED;
}
static void save_progress(int push) {
  (void)push;
  saves++;
}
__attribute__((unused)) static int app_away(void) {
  return away;
}
#include "away_hold.inc"
#include "away_start.inc"
loads++;
st = VID_LOADING;
}
static void tick(void) {
#include "away_tick.inc"
  if (st == VID_PLAYING)
    P.live = 1;
}
static void open_film(void) {
  P.open = 1;
  P.closing = P.failed = P.live = P.awayHeld = P.startBack = 0;
  st = VID_IDLE;
  loads = saves = away = 0;
}

int main(void) {
  open_film(); /* still loading */
  start_video();
  assert(loads == 1 && player_away() && st == VID_PAUSED && saves == 1);
  tick();
  assert(!P.live);
  player_back();
  tick();
  assert(P.live);

  assert(player_away() && st == VID_PAUSED); /* up: paused until Play */
  player_back();
  assert(st == VID_PAUSED);

  open_film(); /* paused by the viewer: left alone */
  P.live = 1;
  st = VID_PAUSED;
  assert(!player_away());
  player_back();
  assert(st == VID_PAUSED);

  open_film(); /* held until enough is ready (Load before playing): it does not start by itself behind another app */
  st = VID_PAUSED;
  P.sbHeld = 5;
  assert(!player_away() && !P.sbHeld && P.sbDone);
  player_back();
  assert(st == VID_PAUSED);

  open_film(); /* held in the middle, having run dry: the same, and its place is saved */
  P.live = 1;
  st = VID_PAUSED;
  P.rbHeld = 5;
  assert(player_away() && !(P.rbHeld > 0) && saves == 1);
  player_back();
  assert(st == VID_PAUSED);

  open_film(); /* failed, or closed, while away */
  start_video();
  player_away();
  P.failed = 1;
  player_back();
  assert(st == VID_PAUSED);
  P.failed = 0;
  player_back(); /* (said once) */
  assert(st == VID_PAUSED);

  open_film(); /* a converted stream's wait starts over: the time away is not the TV's */
  start_video();
  P.dts.conv = 2;
  P.dts.convT0 = clk = 10;
  player_away();
  clk = 4000;
  player_back();
  assert(P.dts.convT0 == 4000 && st == VID_PLAYING);
  P.dts.conv = 0;

  open_film(); /* and so does the TV's own wait for a first picture */
  start_video();
  clk = 100;
  lw_reset(&P.nl);
  P.altWait.t0 = clk;
  assert(!lw_tick(&P.nl, clk, 1, 0, 0));
  player_away();
  clk += LW_MAX_S + 10;
  player_back();
  assert(!lw_tick(&P.nl, clk, 1, 0, 0));
  assert(!P.altWait.t0); /* (and so does the wait before the second address) */
  assert(lw_tick(&P.nl, clk + LW_MAX_S + 1, 1, 0, 0)); /* (still given up when nothing comes) */

  open_film(); /* its stream is found while away */
  assert(!player_away());
  away = 1;
  start_video();
#if SB_WINDOWED
  assert(loads == 1); /* (a desktop's film plays on behind the other windows) */
#else
  assert(!loads);
  away = 0;
  player_back();
  tick();
  assert(loads == 1);
  tick();
  assert(loads == 1);
#endif
  puts(SB_WINDOWED ? "away while loading: a desktop window OK" : "away while loading: a TV or a phone OK");
  return 0;
}
