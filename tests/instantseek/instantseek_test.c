#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
  double seekT, seekCommitAt, lastKeyAt, seekLast, seekTxtUntil, seekOffset;
  int seekDir, rep, skm, skOn, mode, barDown;
  char seekTxt[48];
} P;
static double clock_at, position, duration, sent, tlogTarget, tlogCheckAt;
static const char *instant, *step;
static int immediate_calls, delayed_calls, settling, preference_reads;
static double now_(void) {
  return clock_at;
}
static double dur(void) {
  return duration;
}
static double video_time(void) {
  return position;
}
static int video_settling(void) {
  return settling;
}
static void video_seek(double t) {
  sent = t;
  delayed_calls++;
  settling = 1;
}
static void video_seek_now(double t, int exact) {
  assert(exact);
  sent = t;
  immediate_calls++;
  settling = 1;
}
static int tlog(void) {
  return 0;
}
static void arm_hide(void) {}
/* (a film: it begins at 0 and has no live to be behind) */
static double dur_from(void) {
  return 0;
}
static void live_moved(void) {}
static int at_live(void) {
  return 0;
}
static void resume_drop(void) {
  P.seekLast = -1;
}
static int refused; /* a guest in a host-only party: the seek is not to be done */
static int partyapp_user_seek(double t) {
  (void)t;
  return !refused;
}
static const char *store_get(const char *key, const char *fallback) {
  if (!strcmp(key, "instantSeek")) {
    preference_reads++;
    return instant ? instant : fallback;
  }
  if (!strcmp(key, "seekStep"))
    return step;
  assert(0);
  return fallback;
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
#include "player_instantseek.inc"

static void reset(void) {
  memset(&P, 0, sizeof P);
  P.seekT = P.seekLast = -1;
  clock_at = 10;
  position = 100;
  duration = 1000;
  instant = NULL;
  step = "10";
  immediate_calls = delayed_calls = settling = preference_reads = 0;
  sent = -1;
}
static void delayed(void) {
  reset();
  seek_by(1);
  assert(immediate_calls == 0 && delayed_calls == 0);
  assert(P.seekT == 110 && P.seekCommitAt == 11.2);
  clock_at += .7;
  position += .7;
  seek_by(1);
  assert(immediate_calls == 0 && delayed_calls == 0 && P.seekT == 120);
  assert(!strcmp(P.seekTxt, "+20s"));
  assert(fabs(P.seekCommitAt - clock_at - 1.2) < .000001);
  commit_seek();
  assert(delayed_calls == 1 && immediate_calls == 0 && sent == 120 && P.seekT < 0);

  reset();
  instant = "false";
  seek_by(-1);
  assert(P.seekT == 90 && immediate_calls == 0 && delayed_calls == 0);
  cancel_seek();
  commit_seek();
  assert(immediate_calls == 0 && delayed_calls == 0);
}
static void refusal(void) {
  for (int i = 0; i < 2; i++) {
    reset();
    refused = 1;
    instant = i ? "true" : "false";
    seek_by(1);
    commit_seek();
    refused = 0;
    assert(immediate_calls == 0 && delayed_calls == 0 && P.seekT < 0 && P.seekLast < 0 && !P.skOn);
  }
}
static void immediate(void) {
  reset();
  instant = "true";
  seek_by(1);
  assert(immediate_calls == 1 && delayed_calls == 0 && sent == 110 && P.seekT < 0);
  assert(!strcmp(P.seekTxt, "+10s") && P.skOn && P.skm);
  assert(fabs(P.seekTxtUntil - clock_at - .9) < .000001);
  commit_seek();
  assert(immediate_calls == 1); /* No queued seek may fire again on the next tick. */

  clock_at += .1;
  seek_by(1); /* The backend still reports 100, but the next target must be 120. */
  assert(immediate_calls == 2 && sent == 120 && P.seekT < 0);
  assert(!strcmp(P.seekTxt, "+20s"));
  clock_at += .1;
  seek_by(-1);
  assert(immediate_calls == 3 && sent == 110);
  assert(!strcmp(P.seekTxt, "+10s"));

  settling = 0;
  position = 113.25;
  clock_at += .5;
  seek_by(1);
  assert(immediate_calls == 4 && sent == 123.25);
  assert(!strcmp(P.seekTxt, "+20s"));

  cancel_seek();
  position = 50;
  clock_at += .5;
  seek_by(1);
  assert(sent == 60 && !strcmp(P.seekTxt, "+10s"));
  resume_drop(); /* An independent seek discards the cached step target. */
  position = 200;
  clock_at += .5;
  seek_by(-1);
  assert(sent == 190);

  settling = 0;
  position = 190.6;
  clock_at += 1;
  seek_by(1);
  assert(fabs(sent - 200.6) < .000001 && !strcmp(P.seekTxt, "+10s"));
}
static void bounds_and_steps(void) {
  reset();
  instant = "true";
  step = "30";
  seek_by(-1);
  assert(immediate_calls == 1 && sent == 70);
  reset();
  instant = "true";
  position = 5;
  seek_by(-1);
  assert(immediate_calls == 1 && sent == 0 && !strcmp(P.seekTxt, "-5s"));
  clock_at += .1;
  seek_by(1);
  assert(immediate_calls == 2 && sent == 10 && !strcmp(P.seekTxt, "+5s"));
  reset();
  instant = "true";
  position = 995;
  seek_by(1);
  assert(immediate_calls == 1 && sent == 999 && !strcmp(P.seekTxt, "+4s"));
  clock_at += .1;
  seek_by(1);
  assert(immediate_calls == 2 && sent == 999 && !strcmp(P.seekTxt, "+4s"));
  reset();
  instant = "true";
  duration = 0;
  seek_by(1);
  assert(immediate_calls == 0 && delayed_calls == 0 && P.seekT < 0);
}
static void rapid_steps(void) {
  reset();
  instant = "true";
  const int targets[] = { 110, 120, 130, 140, 170, 200, 230, 260, 290, 320, 380, 440, 500, 560, 620 };
  const char *feedback[] = { "+10s",    "+20s",    "+30s",    "+40s",    "+1m 10s", "+1m 40s", "+2m 10s", "+2m 40s",
                             "+3m 10s", "+3m 40s", "+4m 40s", "+5m 40s", "+6m 40s", "+7m 40s", "+8m 40s" };
  for (int i = 1; i <= 15; i++) {
    clock_at += .1;
    seek_by(1);
    assert(immediate_calls == i && sent == targets[i - 1]);
    assert(!strcmp(P.seekTxt, feedback[i - 1]));
  }
  clock_at += .1;
  seek_by(-1);
  assert(immediate_calls == 16 && sent == 610 && !strcmp(P.seekTxt, "+8m 30s"));
}
static void scrub_and_key_modes(void) {
  for (int enabled = 0; enabled < 2; enabled++) {
    reset();
    instant = enabled ? "true" : "false";
    seek_by(1);
    P.barDown = 1;
    P.seekT = 600;
    P.seekCommitAt = clock_at + 1e6;
    int calls = immediate_calls + delayed_calls;
    int reads = preference_reads;
    assert(seek_by(1) < 0);
    assert(P.seekT == 600 && immediate_calls + delayed_calls == calls && preference_reads == reads);
    P.barDown = 0;
    commit_seek();
    assert(sent == 600 && delayed_calls == 1 && immediate_calls == enabled);
    assert(P.seekOffset == 0);
    clock_at += .1;
    seek_by(1);
    assert(!strcmp(P.seekTxt, "+10s"));
  }
  reset();
  instant = "true";
  seek_by(1);
  assert(preference_reads == 1);
  clock_at += .1;
  seek_by(1);
  assert(preference_reads == 2);
}
int main(void) {
  delayed();
  refusal();
  immediate();
  bounds_and_steps();
  rapid_steps();
  scrub_and_key_modes();
  return 0;
}
