/* Home and Discover on a phone: a hero at the top (the billboard's pick, its colours washing the page behind it), then
   every row at once, each a strip of cards the finger flings sideways; the page scrolls up and down. A tap opens a
   title (Continue Watching resumes it), a long press opens its card with the preview inside (phone_peek.c). The rows
   are the TV's own (board.c builds them; the For You rows load their cards as they come near the screen). */
#include "screens/phone.h"
#include "screens/board.h"
#include "core/keys.h"
#include <stdio.h>
#include "screens/player.h"
#include "core/form.h"
#include "platform/plat.h"
#include "core/store.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/stremio.h"
#include "core/collections.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAXR 64
typedef struct {
  int kind;
  Scroller page, rows[MAXR];
  unsigned gen, name[MAXR]; /* name: each row's, in one number, to know the row again when the rows are made again */
  int r0, r1, entered;
  float lastX, lastY;
  float headerOff, lastScroll;
  float placeW, placeHero, placePart; /* the window's width and the big picture's height when last drawn, and... */
  int placeRow; /* ...the row under the top bar, with how much of it had gone by (-1: the big picture is there) */
  Item hero;
  Item heroPrev;
  int hasHero, noHero, heroIndex, heroN, heroPrevHas;
  Scroller heroSwipe;
  Tween heroA, heroCross;
  double heroNextAt;
  int pullArmed; /* the finger has the page pulled past PH_PULL: letting go refreshes */
  double refreshAt; /* the refresh asked then (0: none showing) */
} Ph;
/* one page each, every one keeping its own scroll and row positions: Home, a collection tile's page, Shows, Movies,
   the Catalogue, Anime (the board's kind: 0 Home, 2 a collection, 1 the tabs, which board.c picks by the type) */
enum { PG_HOME, PG_COL, PG_SHOWS, PG_MOVIES, PG_CAT, PG_ANIME, PG_LIVE, NPG };
static Ph P[NPG] = { { .kind = 0 },
                     { .kind = 2 },
                     { .kind = 1 },
                     { .kind = 1 },
                     { .kind = 1, .noHero = 1 },
                     { .kind = 1 },
                     { .kind = 1, .noHero = 1 } };
static Scroller chipsS;
static Ph *cur(void) {
  if (SCR == SCR_COL)
    return &P[PG_COL];
  if (SCR != SCR_DISC)
    return &P[PG_HOME];
  switch (board_disc_type()) {
  case 2:
    return &P[PG_MOVIES];
  case 3:
    return &P[PG_CAT];
  case 4:
    return &P[PG_ANIME];
  case 5:
    return &P[PG_LIVE];
  default:
    return &P[PG_SHOWS];
  }
}
static int chips_any(void) { /* every tab off: no strip */
  for (int t = 1; t <= 4; t++) /* (Live TV is a tab of the bar) */
    if (phone_tab_on(t))
      return 1;
  return 0;
}
/* where the page's own content begins: under the top bar and, on Home and the tab pages, the chips */
static float top_h(const Ph *p) {
  if (phone_is_tablet())
    return p->kind == 2 ? phone_top_inset() + PH_TOPBAR : phone_content_top();
  return phone_top_inset() + PH_TOPBAR + (p->kind == 2 || !chips_any() ? 0 : PH_CHIPS);
}

/* the sizes, from the canvas: about three and a third posters across a phone, more on a tablet */
static float poster_w(void) {
  float w = (SB_W - 2 * PH_M - 16) / 3.3f;
  return w < 100 ? 100 : w > 150 ? 150 : w;
}
#define GAP 8.0f
static float card_w(const BoardRow *r) {
  float pw = poster_w();
  if (r->ntiles)
    return r->tiles[0].shape == COL_POSTER ? pw : r->tiles[0].shape == COL_LANDSCAPE ? pw * 1.9f : pw * 1.2f;
  return r->wide ? pw * 1.9f : pw;
}
static float card_h(const BoardRow *r) {
  float pw = poster_w();
  if (r->ntiles)
    return r->tiles[0].shape == COL_POSTER      ? pw * 1.5f
           : r->tiles[0].shape == COL_LANDSCAPE ? pw * 1.9f * 9 / 16
                                                : pw * 1.2f;
  return r->wide ? pw * 1.9f * 9 / 16 : pw * 1.5f;
}
static float rank_w(const BoardRow *r) {
  return r->rank ? poster_w() * 0.55f : 0;
}
static float step_of(const BoardRow *r) {
  return card_w(r) + GAP + rank_w(r);
}
static int n_cards(const BoardRow *r) {
  return r->ntiles ? r->ntiles : r->n;
} /* (no See all card: a row loads its next page as it is flung near its end) */
#define ROW_TITLE 32.0f
#define ROW_GAP 22.0f
static float row_h(const BoardRow *r) {
  if (r->hidden && !r->closing)
    return 0;
  float h = ROW_TITLE + card_h(r) + ROW_GAP;
  return r->closing > 0 ? h * r->closing : h;
}

/* ---- the cards: a tap opens, a long press holds ---- */
static void card_tap(int row, int col) {
  board_ph_open(cur()->kind, row, col);
}
static void card_hold(int row, int col) {
  Ph *p = cur();
  BoardRow r;
  if (!board_ph_row(p->kind, row, &r) || col < 0 || col >= r.n)
    return;
  float x, y, w, h;
  touch_hold_rect(&x, &y, &w, &h);
  phone_peek_open(&r.items[col], x, y, w, h);
}
static void hero_tap(int a, int b) {
  (void)a;
  (void)b;
  Ph *p = cur();
  if (p->hasHero)
    app_open_item(&p->hero);
}
static void hero_hold(int a, int b) {
  (void)a;
  (void)b;
  Ph *p = cur();
  if (!p->hasHero)
    return;
  float x, y, w, h;
  touch_hold_rect(&x, &y, &w, &h);
  phone_peek_open(&p->hero, x, y, w, h);
}
static void hero_play(int a, int b) {
  (void)a;
  (void)b;
  Ph *p = cur();
  if (!p->hasHero)
    return;
  DetailParams d;
  memset(&d, 0, sizeof d);
  d.it = p->hero;
  d.openStreams = 1;
  app_go(SCR_DETAIL, &d, 0);
}
static void hero_list(int a, int b) {
  (void)a;
  (void)b;
  Ph *p = cur();
  if (!p->hasHero)
    return;
  int had = lib_has(p->hero.id), done = lib_toggle(&p->hero);
  toast(T(!done ? "Could not load title" : had ? "Removed from your Library" : "Added to your Library"), 1800, NULL);
}
static void open_settings(int a, int b) {
  (void)a;
  (void)b;
  app_go(SCR_SET, NULL, 0);
}

/* the hero's pick: the billboard's first (Home) or the spotlight's (Discover); tablets keep all eight for the carousel */
static void hero_set(Ph *p, const Item *h, int index, int n) {
  if (!h) {
    p->hasHero = 0; /* (the Catalogue: rows alone) */
    p->heroN = 0;
    p->heroPrevHas = 0;
    return;
  }
  if (!p->hasHero || strcmp(p->hero.id, h->id)) {
    if (p->hasHero && phone_is_tablet()) {
      p->heroPrev = p->hero;
      p->heroPrevHas = 1;
      tween_set(&p->heroCross, 0);
      tween_to(&p->heroCross, 1, 0.5f, EASE_CSS_EASE);
    }
    p->hero = *h;
    p->hasHero = 1;
    tween_set(&p->heroA, 0);
    tween_to(&p->heroA, 1, 0.35f, EASE_CSS_EASE);
    p->heroNextAt = app_now() + 8;
  }
  p->heroIndex = index;
  p->heroN = n;
}
static void pick_hero(Ph *p) {
  const Item *f[8];
  int n = board_ph_feat(p->kind, f, 8), index = 0;
  const Item *h = NULL;
  if (n && !p->noHero) {
    index = phone_is_tablet() && p->heroIndex < n ? p->heroIndex : 0;
    h = f[index];
  }
  if (!h && !p->noHero)
    for (int i = 0, nr = board_ph_nrows(p->kind); i < nr && !h; i++) {
      BoardRow r;
      if (board_ph_row(p->kind, i, &r) && !r.hidden && !r.wide && !r.ntiles && r.n)
        h = &r.items[0];
    }
  hero_set(p, h, index, n);
}
static void hero_advance(Ph *p, int dir) {
  const Item *f[8];
  int n = board_ph_feat(p->kind, f, 8);
  if (!p->hasHero || n < 2)
    return;
  int index = p->heroIndex;
  if (index < 0 || index >= n)
    index = 0;
  index = (index + dir + n) % n;
  hero_set(p, f[index], index, n);
}

static unsigned row_name(int kind, int i) {
  BoardRow r;
  unsigned h = 5381;
  if (i >= board_ph_nrows(kind) || !board_ph_row(kind, i, &r))
    return 0;
  for (const char *c = r.title; c && *c; c++)
    h = h * 33 + (unsigned char)*c;
  return h | 1;
}
/* the board made its rows again: this page's hero goes, a row that is still there stays where the finger left it, the
   page's offset stays inside the new content */
static void ph_rebuilt(Ph *p) {
  unsigned was[MAXR];
  float off[MAXR];
  p->gen = board_ph_gen(p->kind);
  for (int i = 0; i < MAXR; i++) {
    was[i] = p->name[i];
    off[i] = p->rows[i].off;
  }
  for (int i = 0; i < MAXR; i++) {
    float to = 0;
    p->name[i] = row_name(p->kind, i);
    for (int k = 0; k < MAXR && p->name[i]; k++)
      if (was[k] == p->name[i]) {
        to = off[k] > 0 ? off[k] : 0;
        was[k] = 0; /* (two rows of one name: in their order) */
        break;
      }
    if (to > 0 || p->rows[i].off != 0)
      scroller_set(&p->rows[i], to);
  }
  p->hasHero = 0;
  p->heroPrevHas = 0;
  p->heroIndex = 0;
  p->heroN = 0;
  p->heroNextAt = 0;
  scroller_set(&p->heroSwipe, 0);
  p->r0 = p->r1 = 0;
  if (p->page.off < 0)
    scroller_set(&p->page, 0);
}
static void enter_k(Ph *p) {
  board_ph_enter(p->kind);
  if (p->gen != board_ph_gen(p->kind))
    ph_rebuilt(p);
  if (!p->entered) {
    p->entered = 1;
    scroller_set(&p->page, 0);
  }
}
static void enter_home(const void *a) {
  (void)a;
  enter_k(&P[PG_HOME]);
}
static void enter_disc(const void *a) {
  (void)a;
  enter_k(cur());
}
static char colTitle[96];
static void enter_col(const void *a) {
  if (a) {
    const ColFolder *f = *(const ColFolder *const *)a;
    snprintf(colTitle, sizeof colTitle, "%s", f ? f->title : "");
    P[PG_COL].entered = 0; /* (another one, from its top; Back from a title finds it as it was left) */
    P[PG_COL].gen = 0;
    memset(P[PG_COL].name, 0, sizeof P[PG_COL].name);
    P[PG_COL].hasHero = 0;
  }
  colScreen.enter(a);
  enter_k(&P[PG_COL]);
}
static void back_act(int a, int b) {
  (void)a;
  (void)b;
  app_back();
}
static int live_page(void) { /* phone_live.c draws it */
  return SCR == SCR_DISC && board_is_live();
}
void phone_home_top(int scr) {
  if (live_page()) {
    phone_live_top();
    return;
  }
  if (scr == SCR_HOME || scr == SCR_DISC)
    scroller_to(&(scr == SCR_DISC ? cur() : &P[PG_HOME])->page, 0);
}
/* the chips: a tap on one opens its page; from Home it is a new page (Back then lands on Home), from another tab it
   replaces the page */
static void chip_act(int t, int b) {
  (void)b;
  if (SCR == SCR_DISC && board_disc_type() == t)
    return;
  plat_haptic(HAPTIC_TICK);
  board_disc_type_set(t);
  if (SCR == SCR_HOME)
    phone_go_tab(SCR_DISC);
  else
    app_go(SCR_DISC, NULL, 1);
}
static void chips_close(int a, int b) {
  (void)a;
  (void)b;
  phone_go_tab(SCR_HOME);
}

static void tick(float dt) {
  if (live_page()) {
    phone_live_tick(dt);
    return;
  }
  Ph *p = cur();
  int kind = p->kind;
  if (p->gen != board_ph_gen(kind))
    ph_rebuilt(p);
  board_ph_tick(kind, p->r0, p->r1, dt);
  if (p->gen != board_ph_gen(kind)) /* (the tick can make the rows again) */
    ph_rebuilt(p);
  if (p->kind != 2)
    pick_hero(p);
  if (phone_is_tablet() && p->hasHero) {
    if (!p->heroSwipe.drag && !p->heroSwipe.settling &&
        (fabsf(p->heroSwipe.off) > 0.15f || fabsf(p->heroSwipe.vel) > 240)) {
      hero_advance(p, p->heroSwipe.off > 0 || p->heroSwipe.vel > 0 ? 1 : -1);
      scroller_set(&p->heroSwipe, 0);
    } else if (p->heroN > 1 && p->heroNextAt > 0 && app_now() >= p->heroNextAt) {
      if (app_motion_reduced() || p->heroSwipe.drag || p->heroSwipe.settling)
        p->heroNextAt = app_now() + 8;
      else
        hero_advance(p, 1);
    }
  }
  /* pulled down past its top and let go: the rows are asked again and the library pulled (Continue Watching, My List
     on Home); the badge turns while a row is still coming, 0.8 to 8 seconds */
  if (p->page.drag)
    p->pullArmed = p->page.off <= -PH_PULL;
  else if (p->pullArmed) {
    p->pullArmed = 0;
    p->refreshAt = app_now();
    board_ph_refresh(kind);
    sb_sync_soon(1);
  }
  if (p->refreshAt > 0 && app_now() - p->refreshAt > 0.8 && (!board_ph_loading(kind) || app_now() - p->refreshAt > 8))
    p->refreshAt = 0;
  scroller_tick(&p->page, dt);
  /* Follow the scroll in either direction. Ignore the rubber band at both ends.
     Keep the full layout height so moving the bar never moves the cards. */
  float scroll = fmaxf(0, fminf(p->page.off, p->page.max));
  float height = top_h(p) - phone_top_inset();
  if (phone_is_tablet() || p->kind == 2 || app_motion_reduced())
    p->headerOff = 0;
  else
    p->headerOff = fmaxf(0, fminf(fminf(height, scroll), p->headerOff + scroll - p->lastScroll));
  p->lastScroll = scroll;
  for (int i = 0; i < MAXR; i++)
    scroller_tick(&p->rows[i], dt);
  scroller_tick(&p->heroSwipe, dt);
  scroller_tick(&chipsS, dt);
  tween_tick(&p->heroA, dt); /* (a tile's page: its rows alone) */
  tween_tick(&p->heroCross, dt);
  if (p->heroPrevHas && p->heroCross.v >= 0.999f)
    p->heroPrevHas = 0;
}

/* ---- drawing ---- */
static float tablet_hero_h(void) {
  return SB_H * (SB_W >= SB_H ? 0.58f : 0.42f);
}
static const char *tablet_hero_url(const Item *it, char *buf, size_t cap) {
  const char *u = sb_bg_mid(it, buf, cap); /* (1280 wide: a card's 780 is a blur across a tablet) */
  return u && *u ? u : sb_poster_of(it, buf, cap);
}
static void tablet_hero_art(const Item *it, float x, float y, float w, float h, float a) {
  char bb[512];
  gfx_opacity_push(a);
  phone_art(tablet_hero_url(it, bb, sizeof bb), x, y, w, h, 0);
  gfx_opacity_pop();
}
/* the slide that comes next: its picture is asked for shortly before, else each slide begins as a grey plate */
static void tablet_hero_ahead(Ph *p, float w, float h) {
  const Item *f[8];
  char bb[512];
  int n = p->heroN > 1 && p->heroNextAt - app_now() < 4 ? board_ph_feat(p->kind, f, 8) : 0;
  if (n < 2)
    return;
  img_prefetch_mode(1);
  img_get_shaped(tablet_hero_url(f[(p->heroIndex + 1) % n], bb, sizeof bb), (int)(w + 0.5f), (int)(h + 0.5f), 0, 1);
  img_prefetch_mode(0);
}
static void hero_type_line(const Item *it, char *out, size_t cap) {
  const char *kind = !strcmp(it->type, "movie") ? T("Movie") : T("Series");
  snprintf(out, cap, "%s%s%s", kind, it->metaLine[0] ? "  •  " : "", phone_meta(it->metaLine));
}
static void tablet_hero_text(Ph *p, const Item *it, float x, float y, float w, float h, float a) {
  char lb[512], meta[128];
  const char *lu = phone_logo(it, lb, sizeof lb);
  float dotsY = y + h - 34, metaY = dotsY - 34;
  int rtl = app_rtl(), align = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float tx = rtl ? x + w : x;
  gfx_opacity_push(a * p->heroA.v);
  float asp;
  GLuint lt = lu && *lu ? img_get(lu, 400, 140, &asp) : 0;
  if (lt && asp > 0) {
    float lh = 96, lw = lh * asp;
    if (lw > w * 0.4f) {
      lw = w * 0.4f;
      lh = lw / asp;
    }
    gfx_image(lt, rtl ? tx - lw : tx, metaY - 12 - lh, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1); /* its foot on the line */
  } else {
    const char *nm = phone_name(it);
    float lh = text_line_height(44);
    int nl = text_wrap_count(nm, w * 0.65f, 2, 44, 800, -0.5f);
    text_draw_wrapped(nm, tx, metaY - 12 - nl * lh, w * 0.65f, 2, 44, 800, PH_TXT, -0.5f, align, lh);
  }
  hero_type_line(it, meta, sizeof meta);
  text_draw(meta, tx, metaY, 17, 600, WHITE_A(230), 0, w * 0.65f, align);
  float dx = rtl ? tx : x, dir = rtl ? -1 : 1;
  int n = p->heroN > 0 ? p->heroN : 1;
  for (int i = 0; i < n && i < 8; i++) {
    float dw = i == p->heroIndex ? 32 : 10;
    if (rtl)
      dx -= dw;
    gfx_rrect(dx, dotsY, dw, 10, 5, WHITE_A(i == p->heroIndex ? 255 : 220));
    dx += dir * (dw + 8);
  }
  gfx_opacity_pop();
}
static float hero_draw_tablet(Ph *p, float y) {
  if (!p->hasHero)
    return 0;
  float h = tablet_hero_h(), x = 0, w = SB_W, cross = p->heroPrevHas ? p->heroCross.v : 1;
  if (p->heroPrevHas)
    tablet_hero_art(&p->heroPrev, x, y, w, h, 1 - cross);
  tablet_hero_art(&p->hero, x, y, w, h, cross);
  gfx_rrect_h(x, y, w * 0.45f, h, 0, BLACK_A(178), BLACK_A(0));
  gfx_rrect_v(x, y + h * 0.45f, w, h * 0.55f + 1, 0, BLACK_A(0), PAGE);
  tablet_hero_text(p, &p->hero, 56, y, w - 112, h, cross);
  tablet_hero_ahead(p, w, h);
  hit_add(x, y, w, h, NULL, hero_tap, 0, 0);
  return h + 24;
}
/* the colours wash down the page behind the card: only what the card does not cover is drawn (its sides, a strip over
   the top and one under the foot), as a gradient from `a0` at the page's top to nothing `span` lower */
static void hero_wash(uint32_t c, float y0, float span, float y1, float y2, float x0, float x1) {
  /* a piece [y1, y2) of the wash, over [x0, x1) */
  if (y2 <= y1 || x1 <= x0)
    return;
  float f1 = 1 - (y1 - y0) / span, f2 = 1 - (y2 - y0) / span;
  if (f1 < 0 || f2 < 0)
    return;
  gfx_rrect_v(x0, y1, x1 - x0, y2 - y1, 0, c | ((uint32_t)(0x8c * f1) << 24), c | ((uint32_t)(0x8c * f2) << 24));
}
static float hero_draw(Ph *p, float y) {
  if (phone_is_tablet())
    return hero_draw_tablet(p, y);
  if (!p->hasHero)
    return 0;
  const Item *it = &p->hero;
  int land = SB_W >= 600 || SB_W > SB_H * 0.8f; /* a tablet or a phone turned: the wide picture */
  float vis = phone_bottom() - top_h(p);
  float x = land ? 24 : PH_M, w = SB_W - 2 * x, h = land ? w * 0.5f : w * 1.15f;
  float cap = vis * (land ? 0.5f : 0.62f); /* the card is as wide as the page and leaves the first row in view */
  if (land && cap < 150)
    cap = 150; /* (a phone on its side: the card still has room for its buttons) */
  if (h > cap)
    h = cap;
  int wideArt = land || h < w * 0.95f; /* too short for a poster: the backdrop, with the title's logo */
  float top = y + top_h(p) + 8, a = p->heroA.v;
  float foot = top + h + 24 - y;
  if (top + h + 40 < 0)
    return foot; /* scrolled out of sight: nothing to draw, nothing to touch */
  uint32_t tint[4];
  char pb[512], lb[512];
  const char *pu = sb_poster_of(it, pb, sizeof pb), *lu = sb_logo_of(it, lb, sizeof lb);
  int tinted = accent_tint_of(it->id, pu, lu, tint); /* (by the item's own pictures, as they were asked for) */
  lu = phone_logo(it, lb, sizeof lb);
  if (tinted) {
    uint32_t c = tint[0] & 0x00ffffffu;
    float span = top + h + 40 - y, ov = 16; /* (pieces overlap the card by its corner, which is rounded) */
    gfx_opacity_push(a);
    hero_wash(c, y, span, y, top + ov, 0, SB_W);
    hero_wash(c, y, span, top + ov, top + h - ov, 0, x + ov);
    hero_wash(c, y, span, top + ov, top + h - ov, x + w - ov, SB_W);
    hero_wash(c, y, span, top + h - ov, top + h + 40, 0, SB_W);
    gfx_opacity_pop();
  }
  int pr = touch_pressed(NULL, hero_tap, 0, 0);
  gfx_opacity_push(a);
  phone_press_scale(pr, x, top, w, h);
  char bb[512];
  const char *art = wideArt ? sb_bg_large(it, bb, sizeof bb) : NULL;
  if (!wideArt || !art || !*art)
    art = phone_poster_url(it, w, h, 14, pb, sizeof pb);
  phone_art(art, x, top, w, h, 14);
  gfx_rrect_v(x, top + h * 0.38f, w, h * 0.62f, 14, BLACK_A(0), BLACK_A(236)); /* (dark under the facts) */
  hit_add_hold(x, top, w, h, NULL, hero_tap, hero_hold, 0, 0);
  /* the buttons: Play takes the width that My List (as wide as its label, no more) leaves; with no room for both names
     (large text, a narrow phone) My List is its icon alone, so that Play keeps its name */
  float pad = 16, by = top + h - pad - 44, row = w - 2 * pad;
  const char *plabel = T("Play"), *llabel = T("My List");
  float lw = text_width(llabel, PH_TX_BODY, 700, 0) + 20 + 6 + 32, lmax = row - 10 - phone_button_w(plabel);
  if (phone_button_w(llabel) - 8 > lmax) { /* (8: the room around the name may be a little less) */
    llabel = "";
    lw = 48;
  } else if (lw > lmax)
    lw = lmax;
  float pw = land ? 180 : row - 10 - lw;
  if (pw > row - 10 - lw)
    pw = row - 10 - lw;
  float bx = x + pad;
  float my = by - 14 - text_line_height(PH_TX_SMALL + 1); /* the line of facts sits over the buttons */
  if (wideArt) {
    float ty = it->metaLine[0] ? my - 6 : by - 14, room = ty - (top + 12);
    GLuint lt = lu && *lu && room >= 24 ? img_get(lu, 300, 100, NULL) : 0;
    if (lt) {
      float asp;
      img_get(lu, 300, 100, &asp);
      float mh = land ? 64 : 48, mw;
      if (mh > room)
        mh = room;
      mw = mh * asp;
      if (mw > w * 0.5f) {
        mw = w * 0.5f;
        mh = mw / asp;
      }
      gfx_image(lt, bx, ty - mh, mw, mh, 0, WHITE_A(255), 0, 0, 1, 1);
    } else if (room >= text_line_height(land ? 26 : 22))
      text_draw(phone_name(it), bx, ty - text_line_height(land ? 26 : 22), land ? 26 : 22, 800, PH_TXT, -0.5f, row,
                ALIGN_LEFT);
    if (it->metaLine[0])
      text_draw(phone_meta(it->metaLine), bx, my, PH_TX_SMALL + 1, 600, WHITE_A(235), 0, row, ALIGN_LEFT);
  } else if (it->metaLine[0])
    text_draw(phone_meta(it->metaLine), x + w / 2, my, PH_TX_SMALL + 1, 600, WHITE_A(235), 0, row, ALIGN_CENTER);
  phone_button(plabel, "play", bx, by, pw, 44, 1, hero_play, 0, 0);
  phone_button(llabel, lib_has(it->id) ? "check" : "plus", bx + pw + 10, by, lw, 44, 0, hero_list, 0, 0);
  gfx_scale_pop();
  gfx_opacity_pop();
  return foot;
}
static void rank_num(int n, float x, float y, float w, float h) {
  char t[8];
  snprintf(t, sizeof t, "%d", n);
  int px = (int)(h * 0.62f);
  text_draw(t, x + w + 6, y + h - text_line_height(px) * 0.92f, px, 800, RGBA(0xf2, 0xf1, 0xf6, 70), -px * 0.04f, 0,
            ALIGN_RIGHT);
}
static void row_draw(Ph *p, int ri, const BoardRow *r, float y) {
  float a = r->closing > 0 ? r->closing : 1;
  if (a < 1)
    gfx_opacity_push(a);
  text_draw(r->title, PH_M, y + 4, PH_TX_ROW, 700, PH_TXT, -0.2f, SB_W - 2 * PH_M, ALIGN_LEFT);
  float cy = y + ROW_TITLE, cw = card_w(r), ch = card_h(r), st = step_of(r), rk = rank_w(r);
  int n = n_cards(r);
  Scroller *s = &p->rows[ri < MAXR ? ri : MAXR - 1];
  scroller_limits(s, 0, n * st - GAP + 2 * PH_M - SB_W);
  touch_region(0, cy - 4, SB_W, ch + 8, s, NULL);
  if (!n && r->loading) {
    phone_pending();
    for (int i = 0; i * st < SB_W; i++)
      ph_box(PH_M + i * st + rk, cy, cw, ch, PH_R);
    if (a < 1)
      gfx_opacity_pop();
    return;
  }
  float off = s->off;
  int i0 = (int)((off - PH_M) / st) - 1, i1 = (int)((off + SB_W) / st) + 1;
  if (i0 < 0)
    i0 = 0;
  if (i1 > n - 1)
    i1 = n - 1;
  for (int i = i0; i <= i1; i++) {
    float x = PH_M + i * st - off;
    int pr = touch_pressed(NULL, card_tap, ri, i);
    if (r->rank && i < 10 && i < r->n)
      rank_num(i + 1, x - 6, cy, rk, ch);
    float px = x + rk;
    phone_press_scale(pr, px, cy, cw, ch);
    if (r->ntiles) {
      const ColFolder *f = &r->tiles[i];
      phone_art(f->cover, px, cy, cw, ch, PH_R);
      if (!f->hideTitle || phone_art_missing(f->cover, cw, ch, PH_R, 1))
        text_draw(f->title, px + cw / 2, cy + ch / 2 - 10, PH_TX_BODY, 700, PH_TXT, 0, cw - 12, ALIGN_CENTER);
    } else if (i < r->n) {
      if (r->wide)
        phone_wide(&r->items[i], px, cy, cw, ch);
      else
        phone_poster(&r->items[i], px, cy, cw, ch);
    } else {
      gfx_rrect(px, cy, cw, ch, PH_R, PH_SURF);
      text_draw(T("See all"), px + cw / 2, cy + ch / 2 - 10, PH_TX_BODY, 700, PH_TXT, 0, cw - 12, ALIGN_CENTER);
    }
    gfx_scale_pop();
    if (i < r->n)
      hit_add_hold(px, cy, cw, ch, NULL, card_tap, card_hold, ri, i);
    else
      hit_add(px, cy, cw, ch, NULL, card_tap, ri, i);
  }
  if (n && i1 >= 0)
    board_ph_seen(p->kind, ri, i1);
  if (r->n && i1 >= r->n - 6)
    board_ph_near_end(p->kind, ri, i1);
  if (a < 1)
    gfx_opacity_pop();
}
/* the chips under the top bar: Shows, Movies, Anime, Catalogue (a tab page starts with a round X, back to Home) */
static void chips_draw(Ph *p, int onTab, float k) {
  float ti = phone_top_inset(), y = ti + PH_TOPBAR + (PH_CHIPS - 36) / 2, x0 = PH_M;
  static const struct {
    int t;
    const char *w;
  } C[] = { { 1, "Shows" }, { 2, "Movies" }, { 4, "Anime" }, { 3, "Catalogue" } };
  (void)p;
  (void)k;
  if (!chips_any())
    return;
  hit_shield(0, ti + PH_TOPBAR, SB_W, PH_CHIPS);
  float cx = x0 - chipsS.off, c0 = cx, onX = -1, onW = 0;
  /* (a chip looks 36 high, its target is 44: the clip, which trims the targets, is the whole 48 band) */
  touch_region(0, ti + PH_TOPBAR, SB_W, PH_CHIPS, &chipsS, NULL);
  gfx_clip_push(0, ti + PH_TOPBAR, SB_W, PH_CHIPS);
  if (onTab) {
    int pr = touch_pressed(NULL, chips_close, 0, 0);
    gfx_circle(cx + 18, y + 18, 18, pr ? WHITE_A(70) : WHITE_A(46));
    icon_draw("ph_close", cx + 10, y + 10, 16, PH_TXT);
    hit_act(cx - 4, y - 4, 36 + 8, PH_TOUCH, chips_close, 0, 0);
    cx += 36 + 8;
  }
  for (size_t i = 0; i < sizeof C / sizeof *C; i++) {
    if (!phone_tab_on(C[i].t))
      continue;
    const char *w = T(C[i].w);
    float cw = text_width(w, PH_TX_BODY, 600, 0) + 28;
    int on = onTab && board_disc_type() == C[i].t, pr = touch_pressed(NULL, chip_act, C[i].t, 0);
    if (on) {
      onX = cx + chipsS.off;
      onW = cw;
    }
    gfx_rrect(cx, y, cw, 36, 18, on ? RGB(0xd9, 0xd9, 0xd9) : pr ? WHITE_A(70) : WHITE_A(46));
    text_draw(w, cx + cw / 2, y + 18 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 600,
              on ? RGB(0x14, 0x14, 0x14) : PH_TXT, 0, 0, ALIGN_CENTER);
    hit_act(cx - 4, y - 4, cw + 8, PH_TOUCH, chip_act, C[i].t, 0);
    cx += cw + 8;
  }
  gfx_clip_pop();
  scroller_limits(&chipsS, 0, cx - c0 - 8 + 2 * PH_M - SB_W);
  /* a page opened from a chip that was out of sight (the last ones on a narrow phone): the strip brings it in */
  static int shownType;
  int type = onTab ? board_disc_type() : 0;
  if (type != shownType) {
    shownType = type;
    if (onX >= 0 && onX + onW + PH_M > chipsS.off + SB_W)
      scroller_to(&chipsS, onX + onW + PH_M - SB_W);
  }
}
static const char *tab_name(void) {
  switch (board_disc_type()) {
  case 2:
    return "Movies";
  case 3:
    return "Catalogue";
  case 4:
    return "Anime";
  default:
    return "Shows";
  }
}
static void topbar_contents(Ph *p) {
  if (phone_is_tablet() && p->kind != 2)
    return;
  float k = p->page.off / 120;
  if (k < 0)
    k = 0;
  if (k > 1)
    k = 1;
  float ti = phone_top_inset();
  float th = top_h(p);
  if (k > 0)
    gfx_rect(0, 0, SB_W, th, RGBA(18, 18, 20, (int)(255 * k)));
  if (k >= 1)
    gfx_rect(0, th - 1, SB_W, 1, WHITE_A(14));
  else
    gfx_rrect_v(0, 0, SB_W, th + 24, 0, BLACK_A((int)(120 * (1 - k))), BLACK_A(0));
  if (p->kind == 2) {
    int pr = touch_pressed(NULL, back_act, 0, 0);
    hit_shield(0, ti, SB_W, PH_TOPBAR);
    gfx_circle(PH_M + 18, ti + PH_TOPBAR / 2, 18, pr ? WHITE_A(60) : BLACK_A(90));
    ph_icon_dir("ph_back", PH_M + 6, ti + PH_TOPBAR / 2 - 12, 24, PH_TXT);
    hit_act(0, ti, 64, PH_TOPBAR, back_act, 0, 0);
    text_draw(colTitle, 60, ti + PH_TOPBAR / 2 - text_line_height(20) / 2.0f, 20, 800, PH_TXT, -0.3f, SB_W - 76, ALIGN_LEFT);
    return;
  }
  float tw = text_draw(T(p->kind == 1 ? tab_name() : "Home"), PH_M, ti + PH_TOPBAR / 2 - text_line_height(22) / 2.0f, 22, 800,
                       PH_TXT, -0.4f, SB_W / 2, ALIGN_LEFT);
  { /* the phone app is a beta: said where it is seen first */
    float bw = text_width("BETA", 10, 800, 0.8f) + 12, bx = PH_M + tw + 8, by = ti + PH_TOPBAR / 2 - 9;
    gfx_rrect(bx, by, bw, 18, 9, col_alpha(ACC | 0xff000000u, 0.85f));
    text_draw("BETA", bx + bw / 2, by + 9 - text_line_height(10) / 2.0f, 10, 800, ACC_FG | 0xff000000u, 0.8f, 0,
              ALIGN_CENTER);
  }
  float bx = SB_W - PH_M - 36;
  int pr = touch_pressed(NULL, open_settings, 0, 0);
  gfx_circle(bx + 18, ti + PH_TOPBAR / 2, 17, pr ? WHITE_A(60) : WHITE_A(26));
  icon_draw("nav_set", bx + 7, ti + PH_TOPBAR / 2 - 11, 22, PH_TXT);
  phone_update_dot(bx + 31, ti + PH_TOPBAR / 2 - 12);
  hit_shield(0, ti, SB_W, PH_TOPBAR); /* (first: the button goes on top of it) */
  hit_act(bx - 6, ti, 48, PH_TOPBAR, open_settings, 0, 0);
  chips_draw(p, p->kind == 1, k);
}
static void topbar_draw(Ph *p) {
  if (p->headerOff > 0) {
    float inset = phone_top_inset(), visibleTop = top_h(p) - p->headerOff;
    gfx_rect(0, 0, SB_W, inset, PAGE);
    hit_shield(0, 0, SB_W, inset);
    if (visibleTop > inset) {
      gfx_clip_push(0, inset, SB_W, visibleTop - inset);
      gfx_offset_push(0, -p->headerOff);
      topbar_contents(p);
      gfx_offset_pop();
      gfx_clip_pop();
    }
  } else
    topbar_contents(p);
}
static void touch_region_without_dock(float x, float y, float w, float h, Scroller *sx, Scroller *sy) {
  float dx, dy, dw, dh;
  if (!phone_dock_bounds(&dx, &dy, &dw, &dh) || x + w <= dx || x >= dx + dw || y + h <= dy || y >= dy + dh) {
    touch_region(x, y, w, h, sx, sy);
    return;
  }
  float x1 = x + w, y1 = y + h, mx0 = x > dx ? x : dx, mx1 = x1 < dx + dw ? x1 : dx + dw;
  float my0 = y > dy ? y : dy, my1 = y1 < dy + dh ? y1 : dy + dh;
  if (y < my0)
    touch_region(x, y, w, my0 - y, sx, sy);
  if (my1 < y1)
    touch_region(x, my1, w, y1 - my1, sx, sy);
  if (x < mx0)
    touch_region(x, my0, mx0 - x, my1 - my0, sx, sy);
  if (mx1 < x1)
    touch_region(mx1, my0, x1 - mx1, my1 - my0, sx, sy);
}
static void retry_act(int a, int b) {
  (void)a;
  (void)b;
  board_ph_retry(cur()->kind);
}
/* no network: under the rows that are there (Continue Watching, My List), the title, the reason and Try again, as on
   the TV; returns the height taken */
static float offline_draw(int why, int retrying, float y) {
  float tw = SB_W - 2 * PH_M - 16;
  float y0 = y;
  y += phone_say(T("No connection"), SB_W / 2, y, SB_W - 2 * PH_M, PH_TX_ROW + 5, 700);
  const char *why_s = retrying ? "" : board_offline_reason(why);
  int nl = text_draw_wrapped(why_s, SB_W / 2, y + 36, tw, 4, PH_TX_BODY, 400, PH_TXT2, 0, ALIGN_CENTER, 0);
  float by = y + 36 + (nl > 2 ? nl : 2) * text_line_height(PH_TX_BODY) + 16;
  const char *lbl = retrying ? T("Trying again…") : T("Try again");
  float w = fminf(SB_W - 32, text_width(lbl, PH_TX_ROW, 600, 0) + 72);
  phone_button(lbl, retrying ? NULL : "restart", (SB_W - w) / 2, by, w, 44, 1, retry_act, 0, 0);
  return by + 44 + 24 - y0;
}
/* the window has another width (a tablet turned, a split screen moved): the big picture and the rows have other
   heights, and what was under the top bar stays there */
static void keep_place(Ph *p, float hero, float line) {
  if (p->placeW <= 0 || fabsf(p->placeW - SB_W) < 0.5f || p->page.off <= 0)
    return;
  float off;
  if (p->placeRow < 0)
    off = p->placeHero > 0 ? p->page.off * hero / p->placeHero : p->page.off;
  else {
    BoardRow r;
    off = hero - line;
    for (int i = 0; i <= p->placeRow; i++)
      if (board_ph_row(p->kind, i, &r))
        off += row_h(&r) * (i < p->placeRow ? 1 : p->placePart);
  }
  scroller_set(&p->page, fmaxf(0, off));
  p->lastScroll = p->page.off; /* (the bar neither goes nor comes) */
}
static void draw_page(void) {
  Ph *p = cur();
  int kind = p->kind;
  float bottom = phone_bottom();
  if (player_live()) /* (the frame is cleared to the page's colour already, unless a video shows through behind) */
    gfx_rect(0, 0, SB_W, SB_H, PAGE);
  float th = top_h(p);
  if (phone_is_tablet() && p->hasHero && p->kind != 2) {
    scroller_limits(&p->heroSwipe, -1, 1);
    touch_region_without_dock(0, -p->page.off, SB_W, tablet_hero_h(), &p->heroSwipe, &p->page);
  }
  float visibleTop = th - p->headerOff;
  touch_region_without_dock(0, visibleTop, SB_W, bottom - visibleTop, NULL,
                            &p->page); /* (the chips have their own region above it) */
  gfx_clip_push(0, 0, SB_W, bottom);
  float y0 = -p->page.off, y = y0;
  y += hero_draw(p, y);
  if (!p->hasHero)
    y += top_h(p) + 8;
  int real = gfx_touch_dp() > 0, line = -1; /* (not on the player's canvas, as in scroller_limits) */
  if (real) {
    float hero = y - y0;
    keep_place(p, hero, visibleTop);
    y0 = -p->page.off;
    y = y0 + hero;
    p->placeW = SB_W;
    p->placeHero = hero;
    p->placeRow = -1;
  }
  int nr = board_ph_nrows(kind), r0 = -1, r1 = -1, shown = 0, retrying = 0, why = board_ph_offline(kind, &retrying);
  for (int i = 0; i < nr; i++) {
    BoardRow r;
    if (!board_ph_row(kind, i, &r))
      continue;
    float h = row_h(&r);
    if (h <= 0)
      continue;
    shown++;
    if (real && line < 0 && y + h > visibleTop) {
      line = i;
      if (y <= visibleTop) {
        p->placeRow = i;
        p->placePart = (visibleTop - y) / h;
      }
    }
    if (y + h > 0 && y < bottom) {
      if (r0 < 0)
        r0 = i;
      r1 = i;
      row_draw(p, i, &r, y);
    }
    y += h;
  }
  if (why) {
    float ey = shown ? y + 24 : y0 + th + 120;
    y = ey + offline_draw(why, retrying, ey);
  } else if (kind == 1 && board_disc_type() == 3 && board_ph_empty(kind)) {
    float ey = y0 + th + 120;
    ey += phone_say(T("No catalogues yet"), SB_W / 2, ey, SB_W - 2 * PH_M, PH_TX_ROW + 5, 700);
    const char *hid = board_catalogue_hidden();
    text_draw_wrapped(hid ? hid
                          : T("Addons you install in Stremio or Nuvio show their catalogues here. Collections you "
                              "import show here too."),
                      SB_W / 2, ey + 36, SB_W - 2 * PH_M - 16, 4, PH_TX_BODY, 400, PH_TXT2, 0, ALIGN_CENTER, 0);
    y = ey + 160;
  } else if (kind == 2 && board_col_note()) {
    float ey = y0 + th + 120;
    text_draw_wrapped(board_col_note(), SB_W / 2, ey, SB_W - 2 * PH_M - 16, 4, PH_TX_BODY, 600, PH_TXT, 0, ALIGN_CENTER,
                      0);
    y = ey + 160;
  } else if (!nr || board_ph_waiting(kind)) {
    phone_pending();
    for (int i = 0; i < 3; i++) {
      ph_text(PH_M, y + 4, 140, 1, PH_TX_ROW, 0, ALIGN_LEFT);
      for (int c = 0; c < 4; c++)
        ph_box(PH_M + c * (poster_w() + GAP), y + ROW_TITLE, poster_w(), poster_w() * 1.5f, PH_R);
      y += ROW_TITLE + poster_w() * 1.5f + ROW_GAP;
    }
  }
  p->r0 = r0 < 0 ? 0 : r0;
  p->r1 = r1 < 0 ? 0 : r1;
  float contentH = y - y0 + 12;
  scroller_limits(&p->page, 0, contentH - bottom);
  gfx_clip_pop();
  topbar_draw(p);
  float pulled = p->page.drag ? -p->page.off / PH_PULL : 0;
  if (p->refreshAt > 0 || pulled > 0.05f)
    phone_pull_draw(th + 10 + 30 * (p->refreshAt > 0 || pulled > 1 ? 1 : pulled), p->refreshAt > 0 ? 1 : pulled,
                    p->refreshAt > 0);
}
static int key(int k) {
  return k == K_BACK && live_page() && phone_live_back();
} /* (a keyboard or a remote on a phone: nothing to move between; Back leaves) */
static int origin(float *x, float *y) {
  (void)x;
  (void)y;
  return 0;
}
static void draw(void) {
  if (live_page()) {
    phone_live_draw();
    return;
  }
  int m = ph_mirror_begin();
  draw_page();
  ph_mirror_end(m);
}
Screen phoneHome = { enter_home, NULL, key, tick, draw, NULL, NULL, NULL, origin };
Screen phoneDisc = { enter_disc, NULL, key, tick, draw, NULL, NULL, NULL, origin };
Screen phoneCol = { enter_col, NULL, key, tick, draw, NULL, NULL, NULL, origin };
