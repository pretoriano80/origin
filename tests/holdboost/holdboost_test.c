#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  float v;
} Mo;
static struct {
  struct {
    double at;
    int down, longPress, active, pausedAtDown, play;
  } playHold;
  Mo playHoldA;
  float partyRate;
  int open, started, live, failed, closing, mode, rateI;
} P;
static struct {
  int holdOn;
  Mo chipA;
} GS;
enum { VID_PLAYING, VID_PAUSED, VID_ENDED, VID_ERROR, C_EASE };
static double clock_at;
static float speed;
static int state, supported, repeat, rate_ok, writes, toggles, shown, notifications;
static const char *enabled;
static double now_(void) {
  return clock_at;
}
static int paused(void) {
  return state == VID_PAUSED;
}
static int video_state(void) {
  return state;
}
static int video_rate_supported(void);
static int speed_ok(void) { /* (a film) */
  return video_rate_supported();
}
static int video_rate_supported(void) {
  return supported;
}
static double dur(void) { /* (player_cast_seekable sits among the hold functions) */
  return 60;
}
static int app_key_held(void) {
  return repeat;
}
static int video_set_rate(float rate) {
  writes++;
  if (!rate_ok)
    return 0;
  speed = rate;
  return 1;
}
static void toggle(void) {
  toggles++;
  state = paused() ? VID_PLAYING : VID_PAUSED;
}
static int plays;
static void video_play(void) {
  plays++;
  state = VID_PLAYING;
}
static void show_osd(int keep) {
  (void)keep;
  shown++;
}
static void mo_to(Mo *m, float v, float duration, int curve, int delay) {
  (void)duration;
  (void)curve;
  (void)delay;
  m->v = v;
}
static const char *store_get(const char *key, const char *fallback) {
  assert(!strcmp(key, "holdToBoost"));
  return enabled ? enabled : fallback;
}
static void toast(const char *text, int duration, void *unused) {
  (void)text;
  (void)duration;
  (void)unused;
  notifications++;
}
#define T(text) (text)
#include "player_holdboost.inc"

enum { ALIGN_LEFT, ALIGN_RIGHT };
static int cards, rtl, touch, label_align;
static float card_x, card_y, card_w, label_x, arrow_x;
static void record_card(float x, float y, float w) {
  cards++;
  card_x = x;
  card_y = y;
  card_w = w;
}
static void record_label(const char *label, float x, int align) {
  assert(!strcmp(label, "2x"));
  label_x = x;
  label_align = align;
}
static void record_arrow(const char *icon, float x) {
  assert(!strcmp(icon, "p_ffx"));
  arrow_x = x;
}
#define form_safe(t, b, l, r) (*(t) = *(b) = *(l) = *(r) = 0)
#define text_width(...) 30
#define text_line_height(...) 30
#define gfx_opacity_push(...) ((void)0)
#define gfx_opacity_pop(...) ((void)0)
#define notice_card(x, y, w, h) record_card(x, y, w)
#define top_by(right, foot, a) ((void)0)
#define text_draw(label, x, y, size, weight, color, spacing, width, align) record_label(label, x, align)
#define icon_draw(icon, x, ...) record_arrow(icon, x)
#define SB_W 1920
static int app_rtl(void) {
  return rtl;
}
static int form_touch(void) {
  return touch;
}
#include "player_hold_notice.inc"
static void notice_motion_and_order(void) {
  for (rtl = 0; rtl < 2; rtl++) {
    cards = 0;
    P.playHoldA.v = 0;
    play_hold_draw();
    assert(cards == 0);
    P.playHoldA.v = .1f;
    play_hold_draw();
    assert(cards == 1 && card_y < 0);
    float entering_y = card_y;
    P.playHoldA.v = 1;
    play_hold_draw();
    assert(cards == 2 && card_y > entering_y && card_y > 0);
    assert(card_x + card_w / 2 == SB_W / 2);
    assert(card_x < label_x && arrow_x < card_x + card_w);
    assert(rtl ? label_x > arrow_x : label_x < arrow_x);
    assert(label_align == (rtl ? ALIGN_RIGHT : ALIGN_LEFT));
    float resting_y = card_y;
    P.playHoldA.v = .5f;
    play_hold_draw();
    assert(card_y < resting_y);
    P.playHoldA.v = 0;
    play_hold_draw();
    assert(cards == 3);
  }
  touch = 1;
  GS.chipA.v = P.playHoldA.v = 1;
  play_hold_draw();
  assert(cards == 3);
}
static void reset(void) {
  memset(&P, 0, sizeof P);
  memset(&GS, 0, sizeof GS);
  P.open = P.started = P.live = 1;
  clock_at = 1;
  state = VID_PLAYING;
  supported = rate_ok = 1;
  speed = 1;
  enabled = "true";
  repeat = writes = toggles = shown = notifications = rtl = touch = plays = 0;
}
static void start_hold(void) {
  assert(play_hold_key(1, 0));
  clock_at += .5;
  play_hold_tick();
}
static void taps_and_disabled(void) {
  reset();
  assert(play_hold_key(1, 0) && toggles == 0 && writes == 0);
  clock_at += .1;
  assert(play_hold_key(0, 0) && toggles == 1 && shown == 1 && paused());
  assert(!play_hold_key(0, 0) && toggles == 1);
  reset();
  P.mode = 4;
  assert(play_hold_key(1, 0));
  assert(play_hold_key(0, 0) && toggles == 1 && shown == 0);
  reset();
  enabled = NULL;
  assert(!play_hold_key(1, 0) && !P.playHold.down);
  enabled = "true";
  supported = 0;
  assert(!play_hold_key(1, 0) && !P.playHold.down);
  reset();
  repeat = 1;
  assert(play_hold_key(1, 0) && !P.playHold.down);
}
static void hold_and_release(void) {
  reset();
  assert(play_hold_key(1, 0));
  clock_at += .4;
  repeat = 1;
  assert(play_hold_key(1, 0));
  play_hold_tick();
  assert(!P.playHold.active && speed == 1 && writes == 0);
  clock_at += .1;
  play_hold_tick();
  assert(P.playHold.active && speed == 2 && writes == 1 && toggles == 0 && P.playHoldA.v == 1);
  play_hold_tick();
  assert(writes == 1);
  assert(play_hold_key(0, 0) && speed == 1 && writes == 2 && toggles == 0 && !P.playHold.down);
  assert(P.playHoldA.v == 0);

  reset();
  P.rateI = 2;
  ph_rate_sync();
  assert(speed == 1.5f);
  start_hold();
  assert(speed == 2);
  assert(play_hold_key(0, 0) && speed == 1.5f && toggles == 0);

  reset();
  assert(play_hold_key(1, 0));
  clock_at += .5; /* A delayed frame must not turn a long release into a tap. */
  assert(play_hold_key(0, 0) && toggles == 0);
}
static void paused_and_interrupted(void) {
  reset();
  state = VID_PAUSED;
  start_hold();
  assert(P.playHold.longPress && !P.playHold.active && writes == 0 && paused());
  assert(play_hold_key(0, 0) && paused() && toggles == 0);
  assert(play_hold_key(1, 0));
  assert(play_hold_key(0, 0) && !paused() && toggles == 1);

  reset();
  assert(play_hold_key(1, 0));
  player_key_cancel();
  assert(!play_hold_key(0, 0) && toggles == 0 && writes == 0);

  for (int reason = 0; reason < 6; reason++) {
    reset();
    start_hold();
    if (reason == 0)
      P.closing = 1;
    if (reason == 1)
      P.failed = 1;
    if (reason == 2)
      P.live = 0;
    if (reason == 3)
      state = VID_PAUSED;
    if (reason == 4)
      enabled = "false";
    if (reason == 5)
      P.open = 0;
    play_hold_tick();
    assert(!P.playHold.down && !P.playHold.active && speed == 1 && toggles == 0);
    assert(!play_hold_key(0, 0) && toggles == 0);
  }
}
static void pending_pause_changes(void) {
  for (int initially_paused = 0; initially_paused < 2; initially_paused++) {
    reset();
    state = initially_paused ? VID_PAUSED : VID_PLAYING;
    assert(play_hold_key(1, 0));
    state = initially_paused ? VID_PLAYING : VID_PAUSED;
    clock_at += .1;
    assert(play_hold_key(0, 0));
    assert(toggles == 0 && writes == 0 && !P.playHold.down);

    reset();
    state = initially_paused ? VID_PAUSED : VID_PLAYING;
    assert(play_hold_key(1, 0));
    state = initially_paused ? VID_PLAYING : VID_PAUSED;
    clock_at += .5;
    play_hold_tick();
    assert(!P.playHold.down && !P.playHold.active && writes == 0);
    assert(!play_hold_key(0, 0) && toggles == 0);
  }
}
static void touch_overlap_and_failure(void) {
  reset();
  P.rateI = 2;
  start_hold();
  GS.holdOn = 1;
  assert(play_hold_key(0, 0) && speed == 2);
  GS.holdOn = 0;
  ph_rate_sync();
  assert(speed == 1.5f);

  reset();
  rate_ok = 0;
  start_hold();
  assert(!P.playHold.active && notifications == 1 && speed == 1);
  assert(play_hold_key(0, 0) && toggles == 0);
}
/* the remote's own Play key: a tap plays (never pauses), a hold boosts as Play/Pause does */
static void play_key(void) {
  reset();
  assert(play_hold_key(1, 1));
  clock_at += .1;
  assert(play_hold_key(0, 0) && toggles == 0 && plays == 0 && shown == 1 && !paused());
  reset();
  state = VID_PAUSED;
  assert(play_hold_key(1, 1));
  clock_at += .1;
  assert(play_hold_key(0, 0) && toggles == 0 && plays == 1 && !paused());
  reset();
  assert(play_hold_key(1, 1));
  clock_at += .5;
  play_hold_tick();
  assert(P.playHold.active && speed == 2);
  assert(play_hold_key(0, 0) && speed == 1 && toggles == 0 && plays == 0);
}
int main(void) {
  play_key();
  reset();
  player_party_set_rate(1.05f);
  assert(player_cast_rate() == 1.05f && speed == 1.05f);
  player_party_reset_rate();
  assert(player_cast_rate() == 1 && speed == 1);
  taps_and_disabled();
  hold_and_release();
  paused_and_interrupted();
  pending_pause_changes();
  touch_overlap_and_failure();
  notice_motion_and_order();
  return 0;
}
