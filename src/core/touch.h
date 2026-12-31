/* Fingers on a phone or a tablet (core/form.h). One finger at a time, read as:
     a tap        it lifts within 8 dp of where it landed, before a long press: the target's act (core/hit.h), or on
                  pages still drawn for a TV, the pointer's click (focus + OK)
     a long press it stays put for 0.45 s: the target's hold, with a buzz (on TV pages: the card's menu)
     a drag       it moves 8 dp: along the axis it moved most, the innermost scroller under it that scrolls that way
                  follows the finger; lifted while moving, it flings on and slows down (a rubber band past the ends)
   Screens register where their scrollers are while they draw (touch_region), like their hit rectangles. A finger
   that lands on a moving scroller stops it, and that landing is no tap. */
#ifndef SB_TOUCH_H
#define SB_TOUCH_H
#include "core/hit.h"

/* a scrolled offset: 0 at the start, max at the end (content moved up/left by off) */
typedef struct {
  float off, vel, min, max, from, settleTo;
  int drag, settling;
  float settleT;
} Scroller;
/* a page drawn under a film that goes: it is there to be seen, and its rows keep their places (the screen may still be
   turned as the film had it, and shorter rows would be pulled back) */
void scroller_still(int on);
void scroller_limits(Scroller *s, float min, float max); /* each frame, from the content's size (max < min: min) */
void scroller_tick(Scroller *s, float dt); /* the fling and the spring back: each frame it is drawn */
int scroller_moving(const Scroller *s);
void scroller_to(Scroller *s, float off); /* glides there (0.3 s) */
void scroller_set(Scroller *s, float off); /* there at once */
/* A grid whose window got another width (a tablet turned, a split screen moved) has other columns: what was at the top
   stays there. Each frame, before the page reads its offset; one GridPlace for each grid, zeroed */
typedef struct {
  float w, rowH, off;
  int cols, item;
} GridPlace;
void grid_place(Scroller *s, GridPlace *g, float w, int cols, float rowH);

/* A sheet that follows the finger down (a bottom sheet's body): while a finger drags down from inside the region,
   dy is how far, and the screen draws the sheet that much lower; when it lifts, end(dy, v) is told how far it is and how
   fast it was going (dp per second, down is positive) and decides: dismiss or spring back. It takes the drag only
   while every scroller under the finger is at its start, so a list that is scrolled still scrolls first. */
typedef struct {
  float dy;
  int drag;
  int cancelled; /* 1 only inside end() when the system took the finger away: spring back, never dismiss */
  void (*end)(float dy, float v);
} Pull;
void touch_pull(float x, float y, float w, float h, Pull *p); /* registered before the scrollers it covers */

/* A segmented control or a slider: while a finger is on it (from the first touch, through every move, whether it
   began on it or slid in is the same) fn gets how far across it the finger is, 0..1 from the left edge of the
   rectangle; it is no tap, no long press and no scroll. Registered like the scrollers' regions. */
void touch_track(float x, float y, float w, float h, void (*fn)(float frac));
void touch_begin_frame(void); /* with hit_begin: this frame's regions replace the last */
void touch_region(float x, float y, float w, float h, Scroller *sx,
                  Scroller *sy); /* layout units, through the transform */

extern unsigned touch_evt_ms; /* the SDL timestamp (ms) of the finger event being handled, for the dev log */
void touch_down(float x, float y); /* layout units */
void touch_move(float x, float y);
void touch_up(float x, float y);
void touch_cancel(void);
/* The cutoff for touch events queued before the app left: set at the leave, an event stamped at or before it is stale,
   and it is retired once the queue has been read after the return (touch_cutoff_retire takes the value that was read
   before the drain, so a newer leave is not discarded). With no cutoff set, no stamp is stale, however long the app
   has been running (the SDL clock's 32 bits wrap in 49 days, a signed difference turns after 24.9). */
void touch_cutoff_set(unsigned now);
unsigned touch_cutoff_get(void); /* 0: none */
int touch_cutoff_stale(unsigned stamp);
void touch_cutoff_retire(unsigned seen);
void touch_tick(void); /* the long press's clock (from app_tick) */
/* A mouse or a keyboard joined to the phone or tablet. All three answer 1 when there was something to move:
     a wheel's notches (or a trackpad's parts of one; dy > 0 is up, dx > 0 is right) move the innermost scroller there,
     dp move the page in the middle of the screen (down is positive), or a part of what it shows (pages), or to an end;
     a right button does what a long press there does */
int touch_wheel(float x, float y, float dx, float dy);
int touch_scroll(float dp, float pages);
int touch_scroll_end(int last);
void touch_menu_at(float x, float y);
int touch_busy(void); /* a finger is down, or a scroller moves: frames must be drawn */
void touch_note_moving(void); /* a scroller drawn this frame moves */
/* the target a resting finger is on (for its pressed look), 0 when none or once the finger has moved off */
int touch_pressed(HitFn focus, HitFn act, int a, int b);
void touch_hold_rect(float *x, float *y, float *w,
                     float *h); /* where the target of the long press being handled sits */
#endif
