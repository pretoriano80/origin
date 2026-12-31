/* Live TV on a phone or a tablet: the TV's channel list (screens/livelist.c) laid out for a finger, a tab of its own.
   The categories are a strip of chips (or, from its first button, a list of them all; on a tablet a column that stays),
   the channels a list with what is on now, how far it is and what comes next; a tap plays one, a long press opens its
   card. The guide shows the same channels against the hours and is dragged both ways. The rows are the Live TV board's
   (screens/board.c), what is on comes from livelist.c. phone_home.c hands the page over here while its type is 5. */
#include "screens/phone.h"
#include "screens/board.h"
#include "screens/livelist.h"
#include "screens/player.h"
#include "screens/search.h"
#include "core/clockfmt.h"
#include "core/hit.h"
#include "core/stremio.h"
#include "platform/plat.h"
#include "ui/img.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define NCAT 64 /* (the board's rows) */
#define KIND 1 /* board_ph_*: the tab pages */
#define LOGO_W 88.0f
#define LOGO_H 50.0f
#define CAT_H 54.0f
#define CATS_W 250.0f /* a tablet's column */
#define G_LOGO_W 72.0f /* the guide's channels, at its left */
#define G_LOGO_H 40.0f
#define G_TIMES 32.0f
#define G_STEP (30 * 60)
#define G_HOURS 12
enum { V_LIST, V_GUIDE };
static struct {
  int view, cats; /* cats: a phone's list of the categories is open, over the view */
  int row; /* the category the lists were laid out for */
  char title[256]; /* ... and its name: rows made again may have it at another place */
  unsigned gen;
  int shown; /* the chip last brought into view */
  Scroller chips, catS, list, gx, gy;
  time_t base; /* the guide's left edge at rest: the half hour that runs */
  int pullArmed; /* as Home's */
  double refreshAt;
  char last[64]; /* the channel played last: marked in the list */
  int seen0, seen1; /* the channels in view */
  float keep; /* the rows were made again: the channel that was at the top, until its page is in again (0: none) */
  double keepTill;
} V = { .row = -1, .shown = -1, .seen1 = -1 };
static int cats[NCAT], ncat;

static void cats_make(void) {
  LiveRow r;
  ncat = 0;
  for (int i = 0, n = board_live_rows(); i < n && ncat < NCAT; i++)
    if (board_live_row(i, &r))
      cats[ncat++] = i;
}
static int cat_pos(int row) {
  for (int i = 0; i < ncat; i++)
    if (cats[i] == row)
      return i;
  return -1;
}
/* the category on show and its channels: 0 when there is none */
static int cat_now(LiveRow *r, int *row) {
  int col;
  board_live_focus(row, &col);
  return cat_pos(*row) >= 0 && board_live_row(*row, r);
}
static int wide(void) { /* the categories beside the channels */
  return phone_is_tablet();
}
static float head_h(void) { /* the page's own bar and the chips; a tablet has its dock above and no chips */
  return wide() ? phone_content_top() + 48 : phone_top_inset() + PH_TOPBAR + PH_CHIPS;
}
static float left_x(void) {
  return wide() ? PH_M + CATS_W + 20 : PH_M;
}
static float list_h(void) { /* a channel's row: its three lines, or its logo */
  float t = text_line_height(PH_TX_BODY + 1) + text_line_height(PH_TX_SMALL + 1) + text_line_height(PH_TX_SMALL) + 4;
  return fmaxf(t, LOGO_H) + 20;
}
static float guide_h(void) {
  return G_LOGO_H + text_line_height(11) + 14;
}
static float per_min(void) {
  return wide() ? 5.0f : 3.4f;
}

/* ---- what a finger does ---- */
static void tops(void) {
  V.keep = 0;
  scroller_set(&V.list, 0);
  scroller_set(&V.gy, 0);
}
static void cat_act(int row, int b) {
  (void)b;
  int was, col;
  board_live_focus(&was, &col);
  V.cats = 0;
  if (was == row)
    return;
  plat_haptic(HAPTIC_TICK);
  V.title[0] = 0;
  board_live_go(row, -1);
}
static void cats_act(int a, int b) {
  (void)a;
  (void)b;
  V.cats = !V.cats;
  scroller_set(&V.catS, 0);
}
/* the same channels at the top after the change of view */
static void view_act(int a, int b) {
  (void)a;
  (void)b;
  plat_haptic(HAPTIC_TICK);
  V.cats = 0;
  V.keep = 0;
  if (V.view == V_LIST) {
    scroller_set(&V.gy, floorf(fmaxf(V.list.off, 0) / list_h()) * guide_h());
    scroller_set(&V.gx, 0);
    V.view = V_GUIDE;
  } else {
    scroller_set(&V.list, floorf(fmaxf(V.gy.off, 0) / guide_h()) * list_h());
    V.view = V_LIST;
  }
}
static void search_act(int a, int b) {
  (void)a;
  (void)b;
  phone_go_tab(SCR_SEARCH); /* (from here it looks among the channels) */
}
static void settings_act(int a, int b) {
  (void)a;
  (void)b;
  app_open_settings();
}
static void now_act(int a, int b) {
  (void)a;
  (void)b;
  scroller_to(&V.gx, 0);
}
static void play_act(int col, int b) {
  (void)b;
  LiveRow r;
  int row;
  if (!cat_now(&r, &row) || col < 0 || col >= r.n)
    return;
  Item it = r.items[col];
  snprintf(V.last, sizeof V.last, "%s", it.id);
  board_live_go(row, col); /* (Channel + / - go on from this row) */
  livelist_open(&it);
}
static void hold_act(int col, int b) {
  (void)b;
  LiveRow r;
  int row;
  if (!cat_now(&r, &row) || col < 0 || col >= r.n)
    return;
  float x, y, w, h;
  touch_hold_rect(&x, &y, &w, &h);
  phone_peek_open(&r.items[col], x, y, w, h);
}
/* a show in the guide: the one on now plays its channel, a later one says when it is */
static void show_act(int col, int k) {
  LiveRow r;
  int row;
  if (!cat_now(&r, &row) || col < 0 || col >= r.n)
    return;
  time_t now = time(NULL);
  const LiveShow *s;
  int n = livelist_shows(&r.items[col], now, &s);
  if (k >= n || s[k].start <= now) {
    play_act(col, 0);
    return;
  }
  char a[8], b[8], line[240];
  live_hhmm(s[k].start, a, sizeof a);
  live_hhmm(s[k].stop, b, sizeof b);
  snprintf(line, sizeof line, "%s \xe2\x80\x93 %s  \xc2\xb7  %s", a, b, s[k].title);
  toast(line, 2800, NULL);
}

/* ---- the frame's work ---- */
void phone_live_top(void) {
  V.cats = 0;
  scroller_to(&V.list, 0);
  scroller_to(&V.gy, 0);
  scroller_to(&V.gx, 0);
}
/* Back: the list of categories shuts, the guide goes back to the list */
int phone_live_back(void) {
  if (V.cats)
    V.cats = 0;
  else if (V.view == V_GUIDE)
    view_act(0, 0);
  else
    return 0;
  return 1;
}
/* the rows were made again (a channel saved or taken out, an addon or a playlist that changed): the same category,
   which may have moved ("Favourite channels" comes and goes before it), and the same channels at the top */
static void made_again(void) {
  if (V.gen == board_ph_gen(KIND))
    return;
  V.gen = board_ph_gen(KIND);
  V.shown = -1;
  float at = V.view == V_LIST ? V.list.off / list_h() : V.gy.off / guide_h();
  if (V.keep <= 0 && at > 0)
    V.keep = at;
  V.keepTill = app_now() + 10;
  LiveRow r;
  if (V.row >= 0 && V.title[0])
    for (int i = 0, n = board_live_rows(); i < n; i++)
      if (board_live_row(i, &r) && !strcmp(r.title, V.title)) {
        board_live_go(i, -1);
        V.row = i;
        return;
      }
}
void phone_live_tick(float dt) {
  made_again();
  cats_make();
  int row, col;
  board_live_focus(&row, &col);
  if (ncat && cat_pos(row) < 0) { /* its category came back empty: the next one that has channels */
    int to = cats[ncat - 1];
    for (int i = 0; i < ncat; i++)
      if (cats[i] > row) {
        to = cats[i];
        break;
      }
    board_live_go(to, -1);
    board_live_focus(&row, &col);
  }
  board_ph_tick(KIND, row, row, dt);
  made_again();
  board_live_focus(&row, &col);
  if (row != V.row) {
    V.row = row;
    tops();
  }
  LiveRow at;
  if (board_live_row(row, &at))
    snprintf(V.title, sizeof V.title, "%s", at.title);
  if (V.view == V_LIST && !V.cats && V.list.drag)
    V.pullArmed = V.list.off <= -PH_PULL;
  else if (V.pullArmed) {
    V.pullArmed = 0;
    V.refreshAt = app_now();
    board_ph_refresh(KIND);
  }
  if (V.refreshAt > 0 && app_now() - V.refreshAt > 0.8 && (!board_ph_loading(KIND) || app_now() - V.refreshAt > 8))
    V.refreshAt = 0;
  scroller_tick(&V.chips, dt);
  scroller_tick(&V.catS, dt);
  scroller_tick(&V.list, dt);
  scroller_tick(&V.gx, dt);
  scroller_tick(&V.gy, dt);
  /* the guide's hours move on with the clock, under what the finger left in view */
  time_t now = time(NULL), base = now - now % G_STEP;
  if (V.base && base != V.base && V.gx.off > 0)
    scroller_set(&V.gx, fmaxf(0, V.gx.off - (float)(base - V.base) / 60 * per_min()));
  V.base = base;
  /* an addon's channels in view: their details have what is on (a playlist's come from its guide) */
  static int askRow = -1, ask0, ask1, first;
  static double since;
  if (askRow != row || ask0 != V.seen0 || ask1 != V.seen1) {
    askRow = row;
    ask0 = V.seen0;
    ask1 = V.seen1;
    since = app_now() + 0.25;
    first = 1;
  } else if (app_now() >= since) { /* and again while they stay in view: what is on runs out */
    since = app_now() + 60;
    first = 0;
    board_live_seen(row, ask0, ask1);
  }
  if (first)
    touch_note_moving(); /* (a frame to ask in) */
}

/* ---- drawing ---- */
static void logo_draw(const Item *it, float x, float y, float w, float h, float rad) {
  const char *u = it->logo[0] ? it->logo : it->poster;
  float asp = 0;
  LogoLook look; /* (as it is in the file: the plate here is always a light one) */
  GLuint t = *u ? img_get_logo(u, (int)w, (int)h, &asp, &look) : 0;
  if (!t || asp <= 0) {
    gfx_rrect(x, y, w, h, rad, PH_SURF);
    if (!*u || img_logo_failed(u, (int)w, (int)h))
      text_draw(it->name, x + w / 2, y + h / 2 - text_line_height(11) / 2.0f, 11, 700, PH_TXT2, 0, w - 8, ALIGN_CENTER);
    return;
  }
  float k = gfx_tex_fade(t), m = h * 0.12f, aw = w - 2 * m, ah = h - 2 * m, dw = aw, dh = aw / asp;
  if (dh > ah) {
    dh = ah;
    dw = ah * asp;
  }
  if (k < 1)
    gfx_rrect(x, y, w, h, rad, PH_SURF);
  gfx_rrect(x, y, w, h, rad, RGBA(244, 244, 246, (int)(255 * k)));
  gfx_image(t, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, 0, WHITE_A((int)(255 * k)), 0, 0, 1, 1);
}
/* a round button of the page's bar; the x of the next one to its left */
static float bar_button(float x, float cy, const char *icon, int on, HitFn act) {
  int pr = touch_pressed(NULL, act, 0, 0);
  gfx_circle(x + 18, cy, 17, on ? RGB(0xd9, 0xd9, 0xd9) : pr ? WHITE_A(60) : WHITE_A(26));
  icon_draw(icon, x + 7, cy - 11, 22, on ? RGB(0x14, 0x14, 0x14) : PH_TXT);
  hit_act(x - 4, cy - PH_TOUCH / 2, PH_TOUCH, PH_TOUCH, act, 0, 0);
  return x - 44;
}
static void bar_draw(const LiveRow *r) {
  float th = head_h();
  if (wide()) { /* under the dock: the category's name, the guide's button */
    float cy = phone_content_top() + 22, x = left_x();
    char name[96];
    const char *from;
    live_title(r ? r->title : T("Live TV"), name, sizeof name, &from);
    text_draw(name, x, cy - text_line_height(22) / 2.0f, 22, 800, PH_TXT, -0.4f, SB_W - x - PH_M - 60, ALIGN_LEFT);
    bar_button(SB_W - PH_M - 36, cy, "ph_guide", V.view == V_GUIDE, view_act);
    return;
  }
  float ti = phone_top_inset(), cy = ti + PH_TOPBAR / 2;
  hit_shield(0, 0, SB_W, th);
  float bx = bar_button(SB_W - PH_M - 36, cy, "nav_set", 0, settings_act);
  phone_update_dot(SB_W - PH_M - 5, cy - 12);
  bx = bar_button(bx, cy, "ph_search", 0, search_act);
  bx = bar_button(bx, cy, "ph_guide", V.view == V_GUIDE, view_act);
  text_draw(T("Live TV"), PH_M, cy - text_line_height(22) / 2.0f, 22, 800, PH_TXT, -0.4f, bx + 30 - PH_M, ALIGN_LEFT);
}
/* where a category comes from is said only when they do not all come from the same place */
static int many_sources(void) {
  char a[96], name[96];
  a[0] = 0;
  for (int i = 0, first = 1; i < ncat; i++) {
    LiveRow r;
    const char *from;
    if (!board_live_row(cats[i], &r))
      continue;
    live_title(T(r.title), name, sizeof name, &from);
    if (!*from)
      continue;
    if (first)
      snprintf(a, sizeof a, "%s", from);
    else if (strcmp(a, from))
      return 1;
    first = 0;
  }
  return 0;
}
static void chips_draw(int row) {
  float ti = phone_top_inset() + PH_TOPBAR, y = ti + (PH_CHIPS - 36) / 2, onX = -1, onW = 0;
  float cx = PH_M - V.chips.off, c0 = cx;
  touch_region(0, ti, SB_W, PH_CHIPS, &V.chips, NULL);
  gfx_clip_push(0, ti, SB_W, PH_CHIPS);
  if (ncat > 3) { /* every category at once */
    int pr = touch_pressed(NULL, cats_act, 0, 0);
    gfx_circle(cx + 18, y + 18, 18, V.cats ? RGB(0xd9, 0xd9, 0xd9) : pr ? WHITE_A(70) : WHITE_A(46));
    icon_draw(V.cats ? "ph_close" : "ph_list", cx + 9, y + 9, 18, V.cats ? RGB(0x14, 0x14, 0x14) : PH_TXT);
    hit_act(cx - 4, y - 4, 44, PH_TOUCH, cats_act, 0, 0);
    cx += 44;
  }
  int many = many_sources();
  for (int i = 0; i < ncat; i++) {
    LiveRow r;
    if (!board_live_row(cats[i], &r))
      continue;
    char name[96];
    const char *from;
    live_title(T(r.title), name, sizeof name, &from);
    float nw = text_width(name, PH_TX_BODY, 600, 0), fw = many && *from ? text_width(from, PH_TX_SMALL, 500, 0) + 6 : 0;
    if (nw > 200)
      nw = 200;
    if (fw > 106)
      fw = 106;
    float cw = nw + fw + 28;
    int on = cats[i] == row, pr = touch_pressed(NULL, cat_act, cats[i], 0);
    if (on) {
      onX = cx + V.chips.off;
      onW = cw;
    }
    if (cx < SB_W && cx + cw > 0) {
      gfx_rrect(cx, y, cw, 36, 18, on ? RGB(0xd9, 0xd9, 0xd9) : pr ? WHITE_A(70) : WHITE_A(46));
      text_draw(name, cx + 14, y + 18 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 600,
                on ? RGB(0x14, 0x14, 0x14) : PH_TXT, 0, nw + 1, ALIGN_LEFT);
      if (fw > 0)
        text_draw(from, cx + 14 + nw + 6, y + 18 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 500,
                  on ? RGBA(0x14, 0x14, 0x14, 170) : PH_TXT2, 0, fw - 5, ALIGN_LEFT);
      hit_act(cx - 4, y - 4, cw + 8, PH_TOUCH, cat_act, cats[i], 0);
    }
    cx += cw + 8;
  }
  gfx_clip_pop();
  scroller_limits(&V.chips, 0, cx - c0 - 8 + 2 * PH_M - SB_W);
  if (row != V.shown && onX >= 0) { /* picked in the list, or by an earlier visit: the strip brings it in */
    V.shown = row;
    if (onX < V.chips.off + PH_M || onX + onW + PH_M > V.chips.off + SB_W)
      scroller_to(&V.chips, fmaxf(0, fminf(onX - PH_M - 44, V.chips.max)));
  }
}
static void cats_draw(int row, float x, float w, float top, float bottom) {
  touch_region(x, top, w, bottom - top, NULL, &V.catS);
  gfx_clip_push(x, top, w, bottom - top);
  float lift = text_line_height(PH_TX_BODY + 1), y = top - V.catS.off;
  int many = many_sources();
  for (int i = 0; i < ncat; i++, y += CAT_H) {
    LiveRow r;
    if (y + CAT_H < top || y > bottom || !board_live_row(cats[i], &r))
      continue;
    char name[96];
    const char *from;
    live_title(T(r.title), name, sizeof name, &from);
    int on = cats[i] == row, pr = touch_pressed(NULL, cat_act, cats[i], 0);
    if (on || pr)
      gfx_rrect(x, y + 2, w, CAT_H - 4, 12, on ? WHITE_A(34) : WHITE_A(20));
    if (!many)
      from = "";
    float ny = *from ? y + CAT_H / 2 - (lift + text_line_height(PH_TX_SMALL)) / 2 : y + (CAT_H - lift) / 2;
    text_draw(name, x + 14, ny, PH_TX_BODY + 1, on ? 700 : 600, on ? PH_TXT : RGBA(0xf2, 0xf1, 0xf6, 215), 0, w - 28,
              ALIGN_LEFT);
    if (*from)
      text_draw(from, x + 14, ny + lift, PH_TX_SMALL, 500, PH_TXT2, 0, w - 28, ALIGN_LEFT);
    hit_act(x, y, w, CAT_H, cat_act, cats[i], 0);
  }
  gfx_clip_pop();
  scroller_limits(&V.catS, 0, ncat * CAT_H + 12 - (bottom - top));
}
static const LiveShow *on_now(const LiveShow *s, int n, time_t now) {
  return n && s[0].start <= now ? s : NULL;
}
static void channel_draw(const Item *it, int i, float x, float y, float w, float h, time_t now) {
  int pr = touch_pressed(NULL, play_act, i, 0);
  if (pr || !strcmp(it->id, V.last))
    gfx_rrect(x - 8, y + 2, w + 16, h - 4, 12, pr ? WHITE_A(30) : WHITE_A(15));
  logo_draw(it, x, y + (h - LOGO_H) / 2, LOGO_W, LOGO_H, PH_R);
  float tx = x + LOGO_W + 14, tw = x + w - tx, l1 = text_line_height(PH_TX_BODY + 1),
        l2 = text_line_height(PH_TX_SMALL + 1), l3 = text_line_height(PH_TX_SMALL);
  const LiveShow *all;
  int n = livelist_shows(it, now, &all);
  const LiveShow *s = on_now(all, n, now), *nx = s ? (n > 1 ? &all[1] : NULL) : n ? &all[0] : NULL;
  float ty = y + (h - (l1 + (s ? l2 : 0) + (s || nx ? l3 + 4 : 0))) / 2;
  text_draw(it->name, tx, ty, PH_TX_BODY + 1, 700, PH_TXT, 0, tw, ALIGN_LEFT);
  ty += l1;
  if (s) {
    text_draw(s->title, tx, ty, PH_TX_SMALL + 1, 500, PH_TXT2, 0, tw, ALIGN_LEFT);
    ty += l2;
  }
  ty += 4;
  if (s) { /* how far it is */
    float bw = 64, k = (float)(now - s->start) / (float)(s->stop - s->start);
    gfx_rrect(tx, ty + l3 / 2 - 2, bw, 4, 2, WHITE_A(46));
    if (k > 0)
      gfx_rrect(tx, ty + l3 / 2 - 2, fmaxf(4, bw * (k > 1 ? 1 : k)), 4, 2, ACC | 0xff000000u);
    tx += bw + 10;
  }
  if (nx) {
    char t[8], line[128];
    live_hhmm(nx->start, t, sizeof t);
    snprintf(line, sizeof line, "%s  %s", t, nx->title);
    text_draw(line, tx, ty, PH_TX_SMALL, 500, RGBA(0xf2, 0xf1, 0xf6, 120), 0, x + w - tx, ALIGN_LEFT);
  }
}
static void near_end(int row, const LiveRow *r) {
  if (r->n && V.seen1 >= r->n - 8)
    board_ph_near_end(KIND, row, V.seen1);
}
/* rows made again start with their first page: back to the channel that was at the top as the pages come in */
static void keep_place(Scroller *s, const LiveRow *r, float h) {
  if (V.keep <= 0)
    return;
  if (s->drag || app_now() > V.keepTill) {
    V.keep = 0;
    return;
  }
  float want = V.keep * h;
  if (s->max >= want || (r->n && !r->loading && V.seen1 < r->n - 8))
    V.keep = 0;
  scroller_set(s, fminf(want, s->max));
}
static void waiting(float x, float y, float w, float bottom, float h) {
  phone_pending();
  for (; y < bottom; y += h) {
    ph_box(x, y + (h - LOGO_H) / 2, LOGO_W, LOGO_H, PH_R);
    ph_text(x + LOGO_W + 14, y + h / 2 - 16, w * 0.35f, 1, PH_TX_BODY, 0, ALIGN_LEFT);
    ph_text(x + LOGO_W + 14, y + h / 2 + 4, w * 0.5f, 1, PH_TX_SMALL, 0, ALIGN_LEFT);
  }
}
static void list_draw(int row, const LiveRow *r, float x, float w, float top, float bottom, time_t now) {
  float h = list_h();
  touch_region(x - PH_M, top, w + 2 * PH_M, bottom - top, NULL, &V.list);
  gfx_clip_push(x - PH_M, top, w + 2 * PH_M, bottom - top);
  if (!r->n && r->loading)
    waiting(x, top, w, bottom, h);
  float y0 = top + 4 - V.list.off;
  V.seen0 = (int)fmaxf(0, V.list.off / h);
  V.seen1 = -1;
  for (int i = V.seen0; i < r->n; i++) {
    float y = y0 + i * h;
    if (y > bottom)
      break;
    V.seen1 = i;
    channel_draw(&r->items[i], i, x, y, w, h, now);
    hit_add_hold(x - 8, y, w + 16, h, NULL, play_act, hold_act, i, 0);
  }
  gfx_clip_pop();
  scroller_limits(&V.list, 0, r->n * h + 16 - (bottom - top));
  keep_place(&V.list, r, h);
  near_end(row, r);
}
static void guide_draw(int row, const LiveRow *r, float x, float w, float top, float bottom, time_t now) {
  float h = guide_h(), pm = per_min(), gx = x + G_LOGO_W + 10, right = x + w + PH_M, gw = right - gx,
        rows = top + G_TIMES, off = V.gx.off;
  touch_region(x - PH_M, top, right - x + PH_M, bottom - top, &V.gx, &V.gy);
#define TX(t) (gx + (float)((t) - V.base) / 60 * pm - off)
  /* the hours, over a line down from each */
  gfx_clip_push(gx, top, gw, bottom - top);
  char t0[8];
  for (time_t t = V.base; t <= V.base + G_HOURS * 3600; t += G_STEP) {
    float tx = TX(t);
    if (tx > right)
      break;
    if (tx < gx - 60)
      continue;
    live_hhmm(t, t0, sizeof t0);
    text_draw(t0, tx + 6, top + (G_TIMES - text_line_height(PH_TX_SMALL)) / 2, PH_TX_SMALL, 600, PH_TXT2, 0, 0,
              ALIGN_LEFT);
    gfx_rect(tx, top + 8, 1, bottom - top - 8, WHITE_A(20));
  }
  gfx_clip_pop();
  float nx = TX(now); /* under the shows, as on the TV: their words stay clear */
  if (nx >= gx && nx < right) {
    gfx_rect(nx - 1, rows - 6, 2, bottom - rows + 6, ACC | 0xff000000u);
    gfx_circle(nx, rows - 6, 4, ACC | 0xff000000u);
  }
  if (off > 24) { /* dragged away from now: the way back */
    const char *w1 = T("Now");
    int pr = touch_pressed(NULL, now_act, 0, 0);
    gfx_rrect(x, top + 4, G_LOGO_W, 24, 12, pr ? WHITE_A(90) : WHITE_A(46));
    text_draw(w1, x + G_LOGO_W / 2, top + 16 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 700, PH_TXT, 0,
              G_LOGO_W - 10, ALIGN_CENTER);
    hit_act(x - 8, top - 6, G_LOGO_W + 16, PH_TOUCH, now_act, 0, 0);
  }
  gfx_clip_push(x - PH_M, rows, right - x + PH_M, bottom - rows);
  if (!r->n && r->loading)
    waiting(x, rows, w, bottom, h);
  float y0 = rows - V.gy.off;
  V.seen0 = (int)fmaxf(0, V.gy.off / h);
  V.seen1 = -1;
  for (int i = V.seen0; i < r->n; i++) {
    float y = y0 + i * h;
    if (y > bottom)
      break;
    V.seen1 = i;
    const Item *it = &r->items[i];
    int pr = touch_pressed(NULL, play_act, i, 0);
    if (pr || !strcmp(it->id, V.last))
      gfx_rrect(x - 8, y + 1, G_LOGO_W + 14, h - 4, 10, pr ? WHITE_A(40) : WHITE_A(18));
    logo_draw(it, x, y + 5, G_LOGO_W, G_LOGO_H, 6);
    text_draw(it->name, x + G_LOGO_W / 2, y + 7 + G_LOGO_H, 11, 600, PH_TXT2, 0, G_LOGO_W + 4, ALIGN_CENTER);
    hit_add_hold(x - 8, y, G_LOGO_W + 16, h, NULL, play_act, hold_act, i, 0);
    const LiveShow *s;
    int n = livelist_shows(it, now, &s);
    gfx_clip_push(gx, y, gw, h);
    if (!n)
      text_draw(T("No guide for this channel"), gx + 10, y + (h - text_line_height(PH_TX_SMALL + 1)) / 2,
                PH_TX_SMALL + 1, 500, WHITE_A(90), 0, gw - 20, ALIGN_LEFT);
    for (int k = 0; k < n; k++) {
      float a = TX(s[k].start), b = TX(s[k].stop);
      if (b <= gx + 2 || a >= right)
        continue;
      if (a < gx - 12)
        a = gx - 12; /* (one that began before the edge: its corners are out of sight, its words start at the edge) */
      int live = s[k].start <= now, p2 = touch_pressed(NULL, show_act, i, k);
      gfx_rrect(a + 1.5f, y + 3, b - a - 3, h - 6, 8, p2 ? WHITE_A(70) : live ? WHITE_A(42) : WHITE_A(20));
      float tx = fmaxf(a, gx) + 9, tw = b - 7 - tx;
      if (tw > 20) {
        float l1 = text_line_height(PH_TX_SMALL + 1), ty = y + (h - l1 - text_line_height(11) - 2) / 2;
        text_draw(s[k].title, tx, ty, PH_TX_SMALL + 1, 600, live ? PH_TXT : RGBA(0xf2, 0xf1, 0xf6, 215), 0, tw,
                  ALIGN_LEFT);
        live_hhmm(s[k].start, t0, sizeof t0);
        text_draw(t0, tx, ty + l1 + 2, 11, 500, PH_TXT2, 0, tw, ALIGN_LEFT);
      }
      hit_act(a, y, b - a, h, show_act, i, k);
    }
    gfx_clip_pop();
  }
  gfx_clip_pop();
#undef TX
  scroller_limits(&V.gx, 0, G_HOURS * 60 * pm - gw);
  scroller_limits(&V.gy, 0, r->n * h + 12 - (bottom - rows));
  keep_place(&V.gy, r, h);
  near_end(row, r);
}
void phone_live_draw(void) {
  int m = ph_mirror_begin();
  if (player_live()) /* (as Home: a video may show through behind) */
    gfx_rect(0, 0, SB_W, SB_H, PAGE);
  cats_make();
  LiveRow r;
  int row, has = cat_now(&r, &row);
  time_t now = time(NULL);
  float top = head_h(), bottom = phone_bottom(), x = left_x(), w = SB_W - PH_M - x;
  if (has) {
    if (wide())
      cats_draw(row, PH_M, CATS_W, phone_content_top(), bottom);
    if (V.cats && !wide())
      cats_draw(row, PH_M, SB_W - 2 * PH_M, top, bottom);
    else if (V.view == V_GUIDE)
      guide_draw(row, &r, x, w, top, bottom, now);
    else
      list_draw(row, &r, x, w, top, bottom, now);
  } else if (board_live_nothing())
    phone_say(T("No live channels"), SB_W / 2, top + 100, SB_W - 2 * PH_M, PH_TX_ROW + 5, 700);
  else
    waiting(x, top, w, bottom, list_h());
  bar_draw(has ? &r : NULL);
  if (has && !wide())
    chips_draw(row);
  float pulled = V.view == V_LIST && V.list.drag ? -V.list.off / PH_PULL : 0;
  if (V.refreshAt > 0 || pulled > 0.05f)
    phone_pull_draw(top + 10 + 30 * (V.refreshAt > 0 || pulled > 1 ? 1 : pulled), V.refreshAt > 0 ? 1 : pulled,
                    V.refreshAt > 0);
  ph_mirror_end(m);
}
