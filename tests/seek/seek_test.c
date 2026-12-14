#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
  double seekT, seekLast, seekOffset, seekCommitAt, seekTxtUntil, lastKeyAt;
  int seekDir, rep, skm, skOn, mode, barDown;
  char seekTxt[48];
} P;
static double clock_at, position, duration, sent, tlogTarget, tlogCheckAt;
static const char *step = "10";
static int sends;
static double now_(void) { return clock_at; }
static double dur(void) { return duration; }
static double video_time(void) { return position; }
static int video_settling(void) { return 0; }
static void video_seek(double t) { sent = t; sends++; }
static void video_seek_now(double t, int exact) { (void)t; (void)exact; assert(0); }
static int tlog(void) { return 0; }
static void arm_hide(void) {}
static void resume_drop(void) {}
/* (a film: it begins at 0 and has no live to be behind) */
static double dur_from(void) {
  return 0;
}
static void live_moved(void) {}
static int at_live(void) {
  return 0;
}
static int partyapp_user_seek(double t) { (void)t; return 1; }
static const char *store_get(const char *key, const char *fallback) {
  (void)fallback;
  return !strcmp(key, "seekStep") ? step : "false";
}
static const char *translate(const char *text, const char *key, const char *value) {
  static char result[4][32];
  static unsigned slot;
  char *out = result[slot++ % 4];
  (void)text;
  snprintf(out, sizeof result[0], "%s%s", value, key);
  return out;
}
#define T1(text, key, value) translate(text, key, value)
static void wetrakr_seeked(double to) {
  (void)to;
}
#include "player_seek.inc"

static void reset(double at) {
  memset(&P, 0, sizeof P);
  P.seekT = -1;
  clock_at = 10;
  position = at;
  duration = 1000;
  step = "10";
  sends = 0;
}
static void tap(int dir, double elapsed, double target, const char *label) {
  clock_at += elapsed;
  position += elapsed; /* Playback continues while the seek is queued. */
  seek_by(dir);
  assert(fabs(P.seekT - target) < 0.000001);
  assert(strcmp(P.seekTxt, label) == 0);
  assert(sends == 0);
  assert(fabs(P.seekCommitAt - clock_at - 1.2) < 0.000001);
}
int main(void) {
  reset(100.25);
  tap(1, 0, 110.25, "+10s");
  tap(1, .7, 120.25, "+20s");
  tap(1, .7, 130.25, "+30s");
  commit_seek();
  assert(sends == 1 && sent == 130.25 && P.seekT < 0);
  position = sent + 2;
  sends = 0;
  tap(1, 0, 142.25, "+10s");
  cancel_seek();
  tap(-1, 0, 122.25, "-10s");

  reset(200.5);
  tap(-1, 0, 190.5, "-10s");
  tap(-1, .7, 180.5, "-20s");
  tap(1, .2, 190.5, "-10s");
  tap(1, .2, 200.5, "+0s");
  tap(1, .2, 210.5, "+10s");

  reset(100);
  const int offsets[] = { 10, 20, 30, 40, 70, 100, 130, 160, 190, 220, 280, 340, 400, 460, 520 };
  const char *feedback[] = { "+10s",    "+20s",    "+30s",    "+40s",    "+1m 10s", "+1m 40s", "+2m 10s", "+2m 40s",
                             "+3m 10s", "+3m 40s", "+4m 40s", "+5m 40s", "+6m 40s", "+7m 40s", "+8m 40s" };
  for (int i = 1; i <= 15; i++) {
    tap(1, .1, 100.1 + offsets[i - 1], feedback[i - 1]);
  }
  tap(-1, .1, 610.1, "+8m 30s");

  reset(5);
  tap(-1, 0, 0, "-5s");
  tap(-1, .2, 0, "-5s");
  tap(1, .2, 10, "+5s");
  reset(995);
  tap(1, 0, 999, "+4s");
  tap(1, .2, 999, "+4s");
  tap(-1, .2, 989, "-6s");

  reset(100);
  step = "30";
  tap(1, 0, 130, "+30s");
  tap(1, .7, 160, "+1m");
  reset(100);
  step = "0";
  tap(1, 0, 110, "+10s");
  reset(100);
  duration = 0;
  seek_by(1);
  assert(P.seekT < 0 && !P.skOn && sends == 0);
  return 0;
}
