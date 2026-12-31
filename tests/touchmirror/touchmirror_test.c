/* tests/touchmirror: a phone page drawn mirrored (right to left) is touched where it is seen: its rectangles are the
   mirrored ones (core/hit.c), a row follows the finger the other way and a control reads from its right edge
   (core/touch.c). core/touch.c and core/hit.c are built as they are; what they ask of the drawing and the app is
   stubbed. */
#include "core/hit.h"
#include "core/touch.h"
#include <SDL2/SDL.h>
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

/* ---- what the engine asks of the rest of the app ---- */
static int mirrored;
static const float AXIS = 200; /* a 400 dp wide page, mirrored about its middle */
static Uint32 clock_ms;
Uint32 SDL_GetTicks(void) {
  return clock_ms;
}
int form_touch(void) {
  return 1;
}
float gfx_touch_dp(void) {
  return 1;
}
void gfx_xform_point(float *x, float *y) {
  (void)x;
  (void)y;
}
int gfx_mirrored(void) {
  return mirrored;
}
void gfx_mirror_span(float *x0, float *x1) {
  if (mirrored) {
    float a = 2 * AXIS - *x1, b = 2 * AXIS - *x0;
    *x0 = a;
    *x1 = b;
  }
}
int gfx_clip_get(float *x, float *y, float *w, float *h) {
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  return 0;
}
int app_rtl(void) {
  return 0;
}
int app_swipe_back_ok(void) {
  return 0;
}
void app_touch(void) {}
void app_back(void) {}
void app_pointer_button(int down, float x, float y) {
  (void)down;
  (void)x;
  (void)y;
}
int app_pointer_menu(float x, float y) {
  (void)x;
  (void)y;
  return 0;
}
void plat_haptic(int kind) {
  (void)kind;
}
int player_open(void) {
  return 0;
}
void player_touch(int phase, float x, float y) {
  (void)phase;
  (void)x;
  (void)y;
}
void player_touch_cancel(void) {}
float gfx_layout_w = 400, gfx_layout_h = 800;

static int taps;
static void tapped(int a, int b) {
  (void)b;
  taps += a;
}
static float frac_seen = -1;
static void on_frac(float f) {
  frac_seen = f;
}

static int held;
static void holder(int a, int b) {
  (void)a;
  (void)b;
  held++;
}

int main(void) {
  /* a rectangle at 20..120 is at 280..380 when mirrored: a tap there acts, at 20..120 it does not */
  for (mirrored = 0; mirrored < 2; mirrored++) {
    hit_begin();
    hit_act(20, 50, 100, 100, tapped, 1, 0);
    float seen = mirrored ? 330 : 70, notSeen = mirrored ? 70 : 330;
    CHECK(hit_at(seen, 100) != NULL);
    CHECK(hit_at(notSeen, 100) == NULL);
    const Hit *h = hit_at(seen, 100);
    CHECK(h && h->mir == mirrored);
  }

  /* a row 0..400 wide: the finger moves 60 dp to the right; the content follows it (the offset falls) as it always
     did, and in a mirrored page it goes the other way round (the offset rises: the page is turned about) */
  for (mirrored = 0; mirrored < 2; mirrored++) {
    Scroller s;
    memset(&s, 0, sizeof s);
    s.off = 100;
    s.min = 0;
    s.max = 500;
    touch_begin_frame();
    hit_begin();
    touch_region(0, 50, 400, 100, &s, NULL);
    clock_ms += 1000;
    touch_down(100, 100);
    clock_ms += 10;
    touch_move(130, 100);
    clock_ms += 10;
    touch_move(160, 100);
    clock_ms += 10;
    touch_move(190, 100);
    float moved = s.off - 100;
    touch_cancel();
    printf("mirrored %d: the offset moved %.0f for a finger 90 dp to the right\n", mirrored, moved);
    /* (the first 8 dp of slop are not followed: the drag starts from where the finger is then) */
    CHECK(mirrored ? moved > 40 : moved < -40);
  }

  /* a control from 20 to 120: its fraction counts from the left edge, or from the right edge when mirrored */
  for (mirrored = 0; mirrored < 2; mirrored++) {
    touch_begin_frame();
    hit_begin();
    touch_track(20, 50, 100, 100, on_frac);
    /* 25 dp in from the control's first edge: its left one, its right one when mirrored */
    float x = mirrored ? 380 - 25 : 20 + 25;
    frac_seen = -1;
    touch_down(x, 100);
    CHECK(frac_seen > 0.2f && frac_seen < 0.3f);
    touch_up(x, 100);
  }
  /* a mouse's wheel or a keyboard: the page glides, a row in it goes sideways (the other way when mirrored), what was
     asked for while it glides adds up, and nothing goes past an end */
  for (mirrored = 0; mirrored < 2; mirrored++) {
    Scroller page, row;
    memset(&page, 0, sizeof page);
    memset(&row, 0, sizeof row);
    page.max = 1000;
    row.max = 500;
    row.off = 200;
    touch_begin_frame();
    touch_region(0, 0, 400, 800, NULL, &page);
    touch_region(0, 300, 400, 200, &row, NULL);
    CHECK(touch_wheel(200, 400, 0, -1) == 1); /* down, over the row: the page */
    CHECK(touch_wheel(200, 400, 0, -1) == 1);
    CHECK(touch_wheel(200, 400, 1, 0) == 1); /* right: the row */
    CHECK(touch_wheel(200, 100, 1, 0) == 0); /* no row there */
    for (int i = 0; i < 60; i++) {
      scroller_tick(&page, 0.016f);
      scroller_tick(&row, 0.016f);
    }
    CHECK(page.off > 111 && page.off < 113);
    CHECK(mirrored ? row.off < 150 : row.off > 250);
    CHECK(touch_scroll(-500, 0) == 1);
    CHECK(page.settleTo == 0);
    CHECK(touch_scroll(0, 0.85f) == 1);
    CHECK(page.settleTo > 679 && page.settleTo < 681);
    CHECK(touch_scroll_end(1) == 1 && page.settleTo == 1000);
    CHECK(touch_scroll_end(0) == 1 && page.settleTo == 0);
    page.max = 0; /* a page that fits: nothing to move */
    CHECK(touch_scroll(120, 0) == 0 && touch_wheel(200, 400, 0, -1) == 0);
  }
  /* a right button does what a long press there does */
  mirrored = 0;
  hit_begin();
  hit_add_hold(20, 50, 100, 100, NULL, tapped, holder, 0, 0);
  held = 0;
  touch_menu_at(70, 100);
  CHECK(held == 1);
  touch_menu_at(300, 100);
  CHECK(held == 1);
  /* a long press tells the page where its rectangle is as the page drew it (before the mirror) */
  for (mirrored = 0; mirrored < 2; mirrored++) {
    hit_begin();
    touch_begin_frame();
    hit_add_hold(20, 50, 100, 100, NULL, tapped, holder, 0, 0);
    float x = mirrored ? 330 : 70, rx, ry, rw, rh;
    held = 0;
    clock_ms += 2000;
    touch_down(x, 100);
    clock_ms += 1000;
    touch_tick();
    CHECK(held == 1);
    touch_hold_rect(&rx, &ry, &rw, &rh);
    CHECK(rx == 20 && rw == 100);
    touch_up(x, 100);
  }
  /* a text field is marked as one (a desktop window's text cursor), and only the rectangle it was asked for */
  mirrored = 0;
  hit_begin();
  hit_act(0, 0, 100, 50, tapped, 0, 0);
  hit_act(0, 60, 100, 50, tapped, 1, 0);
  hit_text_last();
  CHECK(hit_at(10, 70) && hit_at(10, 70)->text == 1);
  CHECK(hit_at(10, 10) && hit_at(10, 10)->text == 0);
  hit_begin(); /* (a rectangle used again is not a field from the frame before) */
  hit_act(0, 0, 100, 50, tapped, 0, 0);
  hit_act(0, 60, 100, 50, tapped, 1, 0);
  CHECK(hit_at(10, 70) && hit_at(10, 70)->text == 0);
  /* the cutoff for touches queued before a leave: stale up to it, retired after the drain, a newer leave kept, and no
     stamp is stale once it is retired, even one more than half the 32-bit clock past it */
  CHECK(!touch_cutoff_stale(100) && touch_cutoff_get() == 0);
  touch_cutoff_set(1000);
  CHECK(touch_cutoff_stale(999) && touch_cutoff_stale(1001 - 2) && !touch_cutoff_stale(1002));
  unsigned seen = touch_cutoff_get();
  touch_cutoff_set(5000); /* a second leave while the first queue was read */
  touch_cutoff_retire(seen);
  CHECK(touch_cutoff_get() != 0 && touch_cutoff_stale(4000));
  seen = touch_cutoff_get();
  touch_cutoff_retire(seen);
  CHECK(touch_cutoff_get() == 0);
  CHECK(!touch_cutoff_stale(5000u + 0x90000000u) && !touch_cutoff_stale(4000));
  /* a grid of 6 columns whose window turns and gets 9: the first title mostly in view stays in the first row, turning
     back returns to the same place, and a grid at its top stays there */
  Scroller s = { 0 };
  GridPlace g = { 0 };
  scroller_limits(&s, 0, 10000);
  grid_place(&s, &g, 834, 6, 200);
  CHECK(s.off == 0);
  scroller_set(&s, 3 * 200 + 20); /* titles 18 to 23 */
  grid_place(&s, &g, 834, 6, 200);
  CHECK(s.off == 620);
  grid_place(&s, &g, 1194, 9, 210); /* title 18 begins the third row */
  CHECK(fabsf(s.off - (2 * 210 + 21)) < 0.1f);
  grid_place(&s, &g, 834, 6, 200);
  CHECK(fabsf(s.off - 620) < 0.1f);
  scroller_set(&s, 2 * 200 - 30); /* the row before is nearly gone: title 12 counts, in the second row of 9 */
  grid_place(&s, &g, 1194, 9, 210);
  CHECK(fabsf(s.off - (1 * 210 - 31.5f)) < 0.1f);
  grid_place(&s, &g, 834, 6, 200);
  CHECK(fabsf(s.off - 370) < 0.1f);
  printf(fails ? "%d FAILED\n" : "touchmirror: all passed\n", fails);
  return fails != 0;
}
