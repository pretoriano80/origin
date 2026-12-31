/* Search on a phone: a field at the top typed on the system's keyboard (it opens when the page does, and when the
   field is tapped; Enter, scrolling the results or a touch beside them puts it away), the names IMDb suggests as chips,
   then the results in a grid of posters. The search itself is the TV's (search.c: IMDb first, then every catalog that
   searches, remembered for Backspace). A tap opens a title, a long press its card. */
#include "screens/phone.h"
#include "screens/search.h"
#include "core/form.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/stremio.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/osk.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static struct {
  Scroller page, chips;
  int typing;
  float lastOff;
  char of[200]; /* the words and the scope the place in the results belongs to */
  int live, finger; /* finger: one is on a result */
} Q;
static void kb(int on) {
  if (on && !SDL_IsTextInputActive()) {
    text_place_top();
    plat_keyboard_field(search_query(), KB_SEARCH);
    SDL_StartTextInput();
  } else if (!on && SDL_IsTextInputActive())
    SDL_StopTextInput();
  Q.typing = on;
}
static void field_act(int a, int b) {
  (void)a;
  (void)b;
  kb(1);
}
static void page_act(int a, int b) {
  (void)a;
  (void)b;
  kb(0);
}
static void retry_act(int a, int b) {
  (void)a;
  (void)b;
  if (search_failed())
    search_now();
}
static void clear_act(int a, int b) {
  (void)a;
  (void)b;
  search_set_query("");
  if (SDL_IsTextInputActive())
    plat_keyboard_emptied(KB_SEARCH);
  kb(1);
  scroller_set(&Q.page, 0);
}
static void sug_act(int i, int b) {
  (void)b;
  const char *s[8];
  int n = search_sug_list(s, 8);
  if (i < n && !search_recent_clear(i)) {
    search_set_query(s[i]);
    search_now();
    kb(0);
    scroller_set(&Q.page, 0);
  }
}
static void scope_act(int a, int b) {
  (void)a;
  (void)b;
  search_set_live_only(search_live_only() ? 0 : search_chip_scope());
  scroller_set(&Q.page, 0);
}
static void res_tap(int i, int b) {
  (void)b;
  const ItemList *l = search_results();
  if (i < l->n) {
    kb(0);
    app_open_item(&l->items[i]);
  }
}
static void res_hold(int i, int b) {
  (void)b;
  const ItemList *l = search_results();
  if (i >= l->n)
    return;
  kb(0);
  float x, y, w, h;
  touch_hold_rect(&x, &y, &w, &h);
  phone_peek_open(&l->items[i], x, y, w, h);
}

static void enter(const void *p) {
  searchScreen.enter(p);
  int same = !strcmp(Q.of, search_query()) && Q.live == search_live_only();
  scroller_set(&Q.page, same ? Q.page.off : 0); /* (back from a title: where one was) */
  if (!search_query()[0])
    kb(1);
}
static void leave(void) {
  kb(0);
  snprintf(Q.of, sizeof Q.of, "%s", search_query());
  Q.live = search_live_only();
  search_hold(1);
  if (searchScreen.leave)
    searchScreen.leave();
}
static void text(const char *s) {
  searchScreen.text(s);
  scroller_set(&Q.page, 0);
}
static int key(int k) {
  if (k == K_OK) {
    search_now();
    kb(0);
    return 1;
  } /* the keyboard's Enter */
  if (k == K_BACK && Q.typing) {
    kb(0);
    return 1;
  }
  return 0;
}
static void tick(float dt) {
  search_hold(Q.page.off > 1 || Q.finger); /* (a late answer must not move what is read, or what a finger is on) */
  searchScreen.tick(dt);
  scroller_tick(&Q.page, dt);
  scroller_tick(&Q.chips, dt);
  if (Q.typing && !SDL_IsTextInputActive())
    Q.typing = 0; /* the phone put its keyboard away itself (its Back, a swipe): the next Back is the page's */
  if (Q.typing && fabsf(Q.page.off - Q.lastOff) > 24)
    kb(0); /* scrolling the results: the keyboard goes */
  if (!Q.typing)
    Q.lastOff = Q.page.off;
}
/* the box is empty: the last searches, one under the other, with Clear beside their title. Answers where they end */
static float draw_recent(float y) {
  const char *sg[8];
  int n = search_sug_list(sg, 8) - 1; /* (the last one is Clear) */
  float hh = text_line_height(PH_TX_BODY), cw = text_width(sg[n], PH_TX_BODY, 600, 0);
  text_draw(T("Recent searches"), PH_M, y + (PH_TOUCH - hh) / 2, PH_TX_BODY, 600, PH_TXT2, 0, SB_W - 3 * PH_M - cw,
            ALIGN_LEFT);
  int pr = touch_pressed(NULL, sug_act, n, 0);
  text_draw(sg[n], SB_W - PH_M, y + (PH_TOUCH - hh) / 2, PH_TX_BODY, 600, pr ? PH_TXT2 : PH_TXT, 0, 0, ALIGN_RIGHT);
  hit_act(SB_W - 2 * PH_M - cw, y, cw + 2 * PH_M, PH_TOUCH, sug_act, n, 0);
  y += PH_TOUCH;
  for (int i = 0; i < n; i++, y += PH_TOUCH) {
    if (touch_pressed(NULL, sug_act, i, 0))
      gfx_rect(0, y, SB_W, PH_TOUCH, WHITE_A(20));
    icon_draw("ph_search", PH_M, y + PH_TOUCH / 2 - 9, 18, PH_TXT2);
    text_draw(sg[i], PH_M + 32, y + (PH_TOUCH - text_line_height(PH_TX_ROW)) / 2, PH_TX_ROW, 500, PH_TXT, 0,
              SB_W - 2 * PH_M - 32, ALIGN_LEFT);
    hit_act(0, y, SB_W, PH_TOUCH, sug_act, i, 0);
  }
  return y;
}
static void draw_page(void) {
  float bottom = phone_bottom();
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  const char *q = search_query();
  const ItemList *l = search_results();
  /* the field */
  float fy = phone_content_top() + 10, fh = 46, fx = PH_M, fw = SB_W - 2 * PH_M;
  gfx_rrect(fx, fy, fw, fh, 12, Q.typing ? WHITE_A(34) : WHITE_A(22));
  if (Q.typing)
    gfx_ring(fx, fy, fw, fh, 12, 1.5f, WHITE_A(90));
  icon_draw("ph_search", fx + 12, fy + fh / 2 - 11, 22, PH_TXT2);
  float tx = fx + 44, ty = fy + fh / 2 - text_line_height(PH_TX_BODY + 2) / 2.0f;
  if (*q) {
    float w = text_draw(q, tx, ty, PH_TX_BODY + 2, 500, PH_TXT, 0, fw - 44 - 44, ALIGN_LEFT);
    if (Q.typing && fmod(app_now(), 1.0) < 0.6)
      gfx_rect(tx + w + 2, fy + 12, 2, fh - 24, ACC | 0xff000000u);
    int pr = touch_pressed(NULL, clear_act, 0, 0);
    gfx_circle(fx + fw - 22, fy + fh / 2, 12, pr ? WHITE_A(90) : WHITE_A(46));
    icon_draw("ph_close", fx + fw - 30, fy + fh / 2 - 8, 16, PAGE | 0xff000000u);
    hit_act(fx + fw - 44, fy, 44, fh, clear_act, 0, 0);
  } else {
    text_draw(search_live_only() ? search_scope_hint() : T("Films, series, people"), tx, ty, PH_TX_BODY + 2, 500,
              PH_TXT2, 0, fw - 60, ALIGN_LEFT);
    if (Q.typing && fmod(app_now(), 1.0) < 0.6)
      gfx_rect(tx, fy + 12, 2, fh - 24, ACC | 0xff000000u);
  }
  hit_act(fx, fy, fw - (*q ? 44 : 0), fh, field_act, 0, 0);
  float y = fy + fh + 12;
  /* the suggested names */
  const char *sg[8];
  int ns = *q ? search_sug_list(sg, 8) : 0, live = search_live_only(),
      chip = live || app_disc_tab_on(5) || app_disc_tab_on(6);
  if (ns || chip) {
    float cx = PH_M - Q.chips.off, c0 = cx;
    touch_region(0, y - 6, SB_W, PH_TOUCH, &Q.chips, NULL); /* (a 32 chip, a 44 target: the clip trims it) */
    gfx_clip_push(0, y - 6, SB_W, PH_TOUCH);
    if (chip) { /* the Live TV or Videos scope: only those, no IMDb */
      const char *w = search_chip_label();
      float cw = text_width(w, PH_TX_SMALL + 1, 600, 0) + 26;
      int pr = touch_pressed(NULL, scope_act, 0, 0);
      gfx_rrect(cx, y, cw, 32, 16, live ? RGB(0xd9, 0xd9, 0xd9) : pr ? WHITE_A(60) : WHITE_A(20));
      text_draw(w, cx + cw / 2, y + 16 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 600,
                live ? RGB(0x14, 0x14, 0x14) : PH_TXT, 0, cw - 16, ALIGN_CENTER);
      hit_act(cx - 4, y - 6, cw + 8, PH_TOUCH, scope_act, 0, 0);
      cx += cw + 8;
    }
    for (int i = 0; i < ns; i++) {
      float w = text_width(sg[i], PH_TX_SMALL + 1, 600, 0) + 26;
      if (w > 220)
        w = 220;
      int pr = touch_pressed(NULL, sug_act, i, 0);
      gfx_rrect(cx, y, w, 32, 16, pr ? WHITE_A(60) : WHITE_A(20));
      text_draw(sg[i], cx + w / 2, y + 16 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 600, PH_TXT, 0,
                w - 16, ALIGN_CENTER);
      hit_act(cx - 4, y - 6, w + 8, PH_TOUCH, sug_act, i, 0);
      cx += w + 8;
    }
    gfx_clip_pop();
    scroller_limits(&Q.chips, 0, cx - c0 - 8 + 2 * PH_M - SB_W);
    y += 44;
  }
  /* the results */
  float top = y;
  touch_region(0, top, SB_W, bottom - top, NULL, &Q.page);
  if (Q.typing) /* a touch beside the results puts the keyboard away (an iPhone has no Back for it) */
    hit_act(0, top, SB_W, bottom - top, page_act, 0, 0);
  gfx_clip_push(0, top, SB_W, bottom - top);
  int cols = (int)((SB_W - 2 * PH_M + 8) / 126);
  if (cols < 3)
    cols = 3;
  if (live) /* channels: 16:9 tiles, two a row (their name is on the tile) */
    cols = (int)((SB_W - 2 * PH_M + 8) / 220) < 2 ? 2 : (int)((SB_W - 2 * PH_M + 8) / 220);
  float gap = 8, cw = (SB_W - 2 * PH_M - (cols - 1) * gap) / cols, ch = live ? cw * 9 / 16 : cw * 1.5f,
        rowH = live ? ch + 8 : ch + 34;
  static GridPlace place;
  grid_place(&Q.page, &place, SB_W, cols, rowH);
  float gy = top + 4 - Q.page.off;
  Q.finger = 0;
  for (int i = 0; i < l->n; i++) {
    int r = i / cols, c = i % cols;
    float x = PH_M + c * (cw + gap), yy = gy + r * rowH;
    if (yy + rowH < top || yy > bottom)
      continue;
    int pr = touch_pressed(NULL, res_tap, i, 0);
    Q.finger |= pr;
    phone_press_scale(pr, x, yy, cw, ch);
    if (live)
      phone_wide(&l->items[i], x, yy, cw, ch);
    else
      phone_poster(&l->items[i], x, yy, cw, ch);
    gfx_scale_pop();
    if (!live)
      text_draw(phone_name(&l->items[i]), x, yy + ch + 6, PH_TX_SMALL, 600, PH_TXT2, 0, cw, ALIGN_LEFT);
    hit_add_hold(x, yy, cw, ch + 24, NULL, res_tap, res_hold, i, 0);
  }
  float end = gy + ((l->n + cols - 1) / cols) * rowH;
  if (!l->n && !*q && search_recent())
    end = draw_recent(top - Q.page.off);
  else if (!l->n) {
    int retry = search_failed() && (!live || !search_scope_none());
    const char *m = retry                         ? search_failed_words()
                    : live && search_scope_none() ? search_scope_none()
                    : !*q                         ? (live ? search_scope_hint() : T("Search your addons and IMDb"))
                    : search_busy()               ? T("Searching…")
                                                  : T("Nothing found.");
    text_draw_wrapped(m, SB_W / 2, top + 40, SB_W - 32, 3, PH_TX_BODY, 600, PH_TXT2, 0, ALIGN_CENTER, 0);
    if (retry) {
      float w = fminf(SB_W - 32, text_width(T("Try again"), PH_TX_ROW, 600, 0) + 72);
      phone_button(T("Try again"), "restart", (SB_W - w) / 2, top + 56 + 3 * text_line_height(PH_TX_BODY),
                   w, 44, 1, retry_act, 0, 0);
    }
  } else if (search_busy())
    text_draw(T("Searching…"), SB_W / 2, end + 8, PH_TX_SMALL, 600, PH_TXT2, 0, 0, ALIGN_CENTER);
  gfx_clip_pop();
  scroller_limits(&Q.page, 0, end + Q.page.off - top + 30 - (bottom - top));
}
static void draw(void) {
  int m = ph_mirror_begin();
  draw_page();
  ph_mirror_end(m);
}
Screen phoneSearch = { enter, leave, key, tick, draw, NULL, NULL, text, NULL };
