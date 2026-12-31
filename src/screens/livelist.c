/* Live TV's browser (screens/livelist.h). What is on comes from the playlist's XMLTV guide, or, for an addon's channel,
   from its details' videos (startTime / endTime) once the board has asked for them; a channel with neither shows its
   name alone. Nothing here allocates: the programmes of the channels in view are kept in a small table, made again
   when the minute, the guide or the details change, and only the lines on screen are drawn or loaded. */
#include "screens/livelist.h"
#include "screens/board.h"
#include "screens/player.h"
#include "core/app.h"
#include "core/clockfmt.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/json.h"
#include "core/keys.h"
#include "core/livetv.h"
#include "core/reltime.h"
#include "core/store.h"
#include "core/stremio.h"
#include "screens/sheet.h"
#include "ui/gfx.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/sound.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifndef SB_WINDOWED
#define SB_WINDOWED 0 /* target.h: 1 on a desktop window */
#endif

#define X0 48.0f
#define FULL_W (SB_W - 96)
#define HERO_Y 106.0f /* under the tab bar */
#define HERO_LOGO_W 230.0f
#define HERO_LOGO_H 66.0f
#define CHIP_H 48.0f
#define CHIP_GAP 12.0f
#define CARD 240.0f /* a card as designed: seven across; other window shapes get as many as fit, filling the line */
#define GAP 24.0f
#define SEC_GAP 22.0f
#define PAD_LOW 28.0f /* kept free under the last line */
/* the guide: the channels' column, then the hours; a header with the focused show and the times over them */
#define G_TOP 124.0f
#define G_FOOT 48.0f
#define G_CH_W 404.0f
#define G_HEAD 136.0f
#define G_SPAN (150 * 60) /* two and a half hours across */
#define G_STEP (30 * 60)
#define NCAT 64 /* (the board's rows) */
#define RED RGB(0xe5, 0x48, 0x4d)

/* ---- what is on ---- */
#define NSHOW 24
#define NCACHE 96
typedef struct {
  char id[64];
  unsigned stamp, use;
  int n;
  LiveShow s[NSHOW];
} Shows;
static Shows cache[NCACHE];
static unsigned useClock, fillFrame;
static int fills;
static unsigned stamp_of(const Item *it, time_t now) {
  unsigned m = (unsigned)(now / 60) * 2654435761u;
  return iptv_is_id(it->id) ? m ^ iptv_generation() : m ^ (sb_meta_version() * 40503u + 1);
}
int live_fill_shows(const Item *it, time_t now, LiveShow *out, int max) {
  int n = 0;
  if (iptv_is_id(it->id)) {
    IptvShow g[64];
    int k = iptv_channel_shows(it->id, now, g, max < 64 ? max : 64);
    for (int i = 0; i < k; i++)
      n = live_show_put(out, n, max, g[i].title, g[i].start, g[i].stop);
    return n;
  }
  const cJSON *v, *m = sb_meta_cached(it->type, it->id);
  cJSON_ArrayForEach(v, js_arr(m, "videos")) {
    const char *t = js_str(v, "title", js_str(v, "name", ""));
    time_t a, b;
    if (*t && sb_parse_release(js_str(v, "startTime", ""), &a) && sb_parse_release(js_str(v, "endTime", ""), &b) &&
        b > a && b > now)
      n = live_show_put(out, n, max, t, a, b);
  }
  return n;
}
static const Shows *shows_of(const Item *it, time_t now) {
  Shows *e = NULL, *old = &cache[0];
  for (int i = 0; i < NCACHE && !e; i++)
    if (!strcmp(cache[i].id, it->id))
      e = &cache[i];
    else if (cache[i].use < old->use)
      old = &cache[i];
  unsigned st = stamp_of(it, now);
  int fresh = !e;
  if (fresh) {
    e = old;
    snprintf(e->id, sizeof e->id, "%s", it->id);
    e->stamp = ~st;
    e->n = 0;
  }
  e->use = ++useClock;
  if (fillFrame != gfx_frame()) {
    fillFrame = gfx_frame();
    fills = 0;
  }
  if (e->stamp != st && (fresh || fills < 4)) { /* (a minute gone by: the page's cards in turn, not all in one frame) */
    fills++;
    e->stamp = st;
    if (iptv_is_id(it->id) || sb_meta_cached(it->type, it->id))
      e->n = live_fill_shows(it, now, e->s, NSHOW);
    else { /* (the details of few titles stay in memory: what they said of this channel is still true, less what ended)
            */
      int n = 0;
      for (int i = 0; i < e->n; i++)
        if (e->s[i].stop > now)
          e->s[n++] = e->s[i];
      e->n = n;
    }
  }
  return e;
}
int livelist_shows(const Item *it, time_t now, const LiveShow **out) {
  const Shows *e = shows_of(it, now);
  *out = e->s;
  return e->n;
}
void live_hhmm(time_t t, char *out, size_t cap) {
  struct tm tm;
  if (!localtime_r(&t, &tm))
    snprintf(out, cap, "--:--");
  else
    clock_hm(out, cap, tm.tm_hour, tm.tm_min);
}
int live_favourite(const char *id) {
  return lib_has(id) || (iptv_is_id(id) && iptv_channel_favorite(id, -1));
}
void live_favourite_set(const Item *it, int on) {
  if (lib_has(it->id) != on && (!on || !live_favourite(it->id)))
    lib_toggle(it);
  if (!on && iptv_is_id(it->id))
    iptv_channel_favorite(it->id, 0);
}

/* ---- the state ---- */
enum { ON_CHIPS, ON_CARDS, ON_GUIDE };
static struct {
  int pane, from; /* where the focus is; and where the guide was opened from */
  /* the chip whose channels are shown (kept by name: the chips change with the categories), the one with the focus
     (nchip: the guide's), and when the focused one's channels are due */
  int chip, chipKind, hl;
  char chipName[96];
  double chipAt;
  Tween chX, top, rowsA, guideK, gTop;
  int chOwn; /* the wheel moved the chips: they stay there until the focus goes to another chip (this one + 1) */
  int fresh; /* the rows start in place, without gliding there */
  FPill pill;
  int pillOn;
  unsigned gen;
  int first[NCAT]; /* the first card of each line of channels in view */
  Tween off[NCAT];
  /* the hero */
  char hero[64];
  double heroAt;
  Tween heroA;
  float glow[3];
  float ox, oy; /* the focused card's middle, as it was drawn */
  int row; /* the guide: the category it lists */
  int show; /* the guide: the focused show of the focused channel */
  time_t start; /* when that show starts: a channel's shows are listed anew every minute, without the ones over */
  time_t at, hours; /* the guide: the time the focus keeps going up and down; the start of the hours shown */
} L = { .pane = ON_CARDS, .fresh = 1, .row = -1 };
static float line_h(int px, float least) {
  float h = text_line_height(px);
  return h > least ? h : least;
}
/* the categories with something to show, their chips, and the rows of the chosen one */
static int ncat, cats[NCAT], chipOf[NCAT], nchip, nsec, mirrored; /* mirrored: right to left, while the page draws */
static LiveCat cat[NCAT];
static LiveChip chips[NCAT + 2];
static float chipW[NCAT + 3];
typedef struct {
  int row, n, lines; /* the board's row; its channels, and the lines of cards they take */
  float y; /* from the top of all the rows */
} Sec;
static Sec secs[NCAT];
static float chipsY, rowsY, cardW, cardH, headH, allH, gH;
static int cols;
static const char *chip_label(int i) {
  if (i >= nchip)
    return T("Programme guide");
  return chips[i].kind == LIVE_CHIP_ALL ? T("All") : chips[i].kind == LIVE_CHIP_FAV ? T("Favorites") : chips[i].name;
}
static void measure(void) {
  chipsY = HERO_Y + HERO_LOGO_H + 6 + text_line_height(40) + 2 + text_line_height(23) + 8 + text_line_height(27) + 2 +
           text_line_height(21) + 20;
  rowsY = chipsY + CHIP_H + 20;
  cols = (int)((FULL_W + GAP) / (CARD + GAP) + 0.5f);
  if (cols < 3)
    cols = 3;
  cardW = (FULL_W - (cols - 1) * GAP) / cols;
  float words = text_line_height(22) + text_line_height(19) + 34; /* (a larger Text size: the logo gives way first) */
  cardH = cardW > words + 100 ? cardW : words + 100;
  headH = text_line_height(30) + 14;
  gH = 10 + line_h(29, 38) + line_h(24, 32) + line_h(21, 28) + 8;
}
void live_card_size(float *w, float *h, int *n) {
  measure();
  *w = cardW;
  *h = cardH;
  *n = cols;
}
static void cats_make(void) {
  static unsigned sig;
  LiveRow r;
  unsigned s = board_live_gen() * 31 + i18n_gen() * 7 + (unsigned)text_line_height(22);
  ncat = 0;
  for (int i = 0, n = board_live_rows(); i < n && ncat < NCAT; i++)
    if (board_live_row(i, &r)) {
      cats[ncat] = i;
      cat[ncat++] = (LiveCat){ T(r.title), r.fav };
      s = (s ^ (unsigned)i) * 16777619u;
    }
  measure();
  if (s != sig) {
    sig = s;
    nchip = live_chips(cat, ncat, chips, NCAT + 2, chipOf);
    for (int i = 0; i <= nchip; i++)
      chipW[i] = text_width(chip_label(i), 22, 600, 0) + (i == nchip ? 86 : 52);
    int was = L.chip, at = 0;
    for (int i = 0; i < nchip; i++)
      if (chips[i].kind == L.chipKind && (L.chipKind != LIVE_CHIP_CAT || !strcmp(chips[i].name, L.chipName)))
        at = i;
    L.chip = at;
    if (L.hl == was || L.hl > nchip)
      L.hl = at;
  }
  if (L.gen != board_live_gen()) {
    L.gen = board_live_gen();
    for (int i = 0; i < NCAT; i++) {
      L.first[i] = 0;
      tween_set(&L.off[i], 0);
    }
  }
  int at[NCAT];
  nsec = live_rows(cat, chipOf, ncat, L.chip, at);
  float y = 0;
  for (int i = 0; i < nsec; i++) {
    Sec *c = &secs[i];
    c->row = cats[at[i]];
    board_live_row(c->row, &r);
    c->n = r.n;
    c->lines = L.chip && r.n > cols ? (r.n + cols - 1) / cols : 1;
    c->y = y;
    y += headH + c->lines * (cardH + GAP) - GAP + SEC_GAP;
  }
  allH = y - SEC_GAP;
}
static int sec_of(int row) {
  for (int i = 0; i < nsec; i++)
    if (secs[i].row == row)
      return i;
  return -1;
}
static int focus_row(LiveRow *r, int *row, int *col) {
  board_live_focus(row, col);
  return sec_of(*row) >= 0 && board_live_row(*row, r);
}
static void glide(Tween *t, float to, int now) {
  if (now)
    tween_set(t, to);
  else if (t->to != to)
    tween_to(t, to, 0.22f, EASE_ROW);
}
/* a chip's channels take the page. A category starts at its first channel; All is as it was left, the focus on its
   first row */
static void chip_set(int i) {
  L.chipAt = 0;
  if (i >= nchip || i == L.chip)
    return;
  L.chip = i;
  L.chipKind = chips[i].kind;
  snprintf(L.chipName, sizeof L.chipName, "%s", chips[i].name);
  cats_make();
  if (nsec)
    board_live_go(secs[0].row, i ? 0 : -1);
  L.fresh = 1;
  if (app_motion_reduced())
    tween_set(&L.rowsA, 1);
  else {
    tween_set(&L.rowsA, 0.15f);
    tween_to(&L.rowsA, 1, 0.24f, EASE_CSS_EASEOUT);
  }
}
/* a "tv" item plays itself; a "channel" does once its details are here and list no videos of its own (as is_series in
   detail.c) */
int live_plays_itself(const Item *it) {
  if (!strcmp(it->type, "tv"))
    return 1;
  const cJSON *v, *m = sb_is_channel(it) ? sb_meta_cached(it->type, it->id) : NULL;
  if (!m)
    return 0;
  const char *dv = js_str(js_obj(m, "behaviorHints"), "defaultVideoId", NULL);
  if (dv)
    return sb_live_play(it->type, it->id, dv);
  cJSON_ArrayForEach(v, js_arr(m, "videos")) {
    const char *id = js_str(v, "id", "");
    if (*id && strcmp(id, it->id))
      return 0;
  }
  return 1;
}
static void watch(const Item *it) {
  if (!it || !it->id[0])
    return;
  if (live_plays_itself(it))
    player_choose_best(it->type, it->id, it->id); /* its best source, as Channel + / - does */
  else
    app_open_item(it);
}
int live_opens_now(void) {
  return strcmp(store_get("liveOpen", "play"), "page") != 0;
}
void livelist_open(const Item *it) {
  if (!it || !it->id[0])
    return;
  int now = live_opens_now();
  if (L.pane == ON_GUIDE && !now) {
    const Shows *e = shows_of(it, time(NULL));
    now = L.show < e->n && e->s[L.show].start <= time(NULL);
  }
  if (now)
    watch(it);
  else
    app_open_item(it);
}
int livelist_on_category(void) {
  return L.pane == ON_CHIPS;
}
int livelist_origin(float *x, float *y) {
  if (L.pane != ON_CARDS || topNav.active || L.ox <= 0)
    return 0;
  *x = L.ox;
  *y = L.oy;
  return 1;
}

/* ---- the guide's focus ---- */
static time_t guide_base(time_t now) {
  return now - now % G_STEP;
}
static int show_at(const Shows *e, time_t t) {
  for (int i = 0; i < e->n; i++)
    if (e->s[i].stop > t)
      return i;
  return e->n ? e->n - 1 : 0;
}
static void show_set(const Shows *e, int i) {
  L.show = i;
  L.start = i < e->n ? e->s[i].start : 0;
}
static void guide_follow(const Shows *e, time_t now) {
  if (!e->n)
    return;
  const LiveShow *s = &e->s[L.show < e->n ? L.show : e->n - 1];
  time_t base = guide_base(now);
  if (s->start >= L.hours + G_SPAN - G_STEP)
    L.hours = s->start - s->start % G_STEP - G_STEP;
  else if (s->start < L.hours)
    L.hours = s->start - s->start % G_STEP;
  if (L.hours < base)
    L.hours = base;
}
static void guide_open(const Item *it) {
  time_t now = time(NULL);
  if (L.pane != ON_GUIDE)
    L.from = L.pane;
  L.pane = ON_GUIDE;
  L.at = now;
  L.hours = guide_base(now);
  L.show = 0;
  if (it)
    show_set(shows_of(it, now), show_at(shows_of(it, now), now));
  tween_to(&L.guideK, 1, app_motion_reduced() ? 0 : 0.22f, EASE_CSS_EASE);
}
static void guide_close(void) {
  L.pane = L.from;
  tween_to(&L.guideK, 0, app_motion_reduced() ? 0 : 0.18f, EASE_CSS_EASE);
}

/* ---- keys ---- */
static void guide_open_here(void) {
  LiveRow r;
  int row, col;
  if (focus_row(&r, &row, &col) && col < r.n)
    guide_open(&r.items[col]);
}
static int key_chips(int k) {
  if (k == K_BACK)
    return 0;
  if (k == K_UP) {
    if (!app_key_held())
      topnav_focus();
  } else if (k == K_LEFT || k == K_RIGHT) { /* (the guide's chip is past the last one, and before the first) */
    int to = L.hl + (k == K_RIGHT ? 1 : -1);
    if (to < 0 && !app_key_held())
      to = nchip;
    if (to < 0 || to > nchip || to == L.hl)
      return 1;
    L.hl = to;
    L.chipAt = app_now() + 0.2;
    sound_focus();
  } else if (k == K_OK && L.hl >= nchip) {
    guide_open_here();
    sound_focus();
  } else if (k == K_OK || k == K_DOWN) {
    chip_set(L.hl);
    if (nsec) {
      L.pane = ON_CARDS;
      sound_focus();
    }
  }
  return 1;
}
static int key_cards(int k, const LiveRow *r, int row, int col) {
  if (k == K_OK) {
    livelist_open(col < r->n ? &r->items[col] : NULL);
    return 1;
  }
  if (k == K_BACK) {
    L.pane = ON_CHIPS;
    L.hl = L.chip;
    sound_focus();
    return 1;
  }
  int count[NCAT], s = sec_of(row), c = col;
  if (s < 0)
    return 1;
  for (int i = 0; i < nsec; i++)
    count[i] = secs[i].n;
  int to = live_move(count, nsec, L.chip ? cols : 0, &s, &c,
                     k == K_LEFT    ? 'l'
                     : k == K_RIGHT ? 'r'
                     : k == K_UP    ? 'u'
                     : k == K_DOWN  ? 'd'
                                    : 0);
  if (to > 0)
    board_live_go(secs[s].row, c);
  else if (to < 0 && !app_key_held()) {
    L.pane = ON_CHIPS;
    L.hl = L.chip;
  } else
    return 1;
  sound_focus();
  return 1;
}
static int key_guide(int k, const LiveRow *r, int row, int col, time_t now) {
  const Item *it = col < r->n ? &r->items[col] : NULL;
  if (k == K_BACK) {
    guide_close();
    return 1;
  }
  if (k == K_OK) {
    livelist_open(it);
    return 1;
  }
  if (k == K_UP || k == K_DOWN) { /* past a category's last channel: the next category's first */
    int to = col + (k == K_UP ? -1 : 1), s = sec_of(row);
    LiveRow t = *r;
    if (to < 0 || to >= r->n) {
      s += k == K_UP ? -1 : 1;
      if (s < 0 && !app_key_held())
        topnav_focus();
      if (s < 0 || s >= nsec || !board_live_row(secs[s].row, &t) || !t.n)
        return 1;
      row = secs[s].row;
      to = k == K_UP ? t.n - 1 : 0;
    }
    board_live_go(row, to);
    const Shows *e = shows_of(&t.items[to], now);
    show_set(e, show_at(e, L.at > now ? L.at : now));
    sound_focus();
    return 1;
  }
  const Shows *e = it ? shows_of(it, now) : NULL;
  if (k == K_LEFT) {
    if (e && L.show > 0 && L.show < e->n && e->s[L.show - 1].stop > now)
      show_set(e, L.show - 1);
    else {
      guide_close();
      sound_focus();
      return 1;
    }
  } else if (k == K_RIGHT) {
    if (!e || L.show + 1 >= e->n)
      return 1;
    show_set(e, L.show + 1);
  } else
    return 1;
  L.at = e->s[L.show].start > now ? e->s[L.show].start : now;
  guide_follow(e, now);
  sound_focus();
  return 1;
}
int livelist_key(int k) {
  cats_make();
  LiveRow r;
  int row, col;
  if (!focus_row(&r, &row, &col))
    r.n = 0;
  if (k == K_CH_UP || k == K_CH_DOWN) { /* the next or previous channel, as the player switches */
    if (!r.n)
      return 0;
    board_live_go(row, ((col + (k == K_CH_UP ? 1 : -1)) % r.n + r.n) % r.n);
    if (L.pane == ON_CHIPS)
      L.pane = ON_CARDS;
    return 1;
  }
  if (k == K_PLAY || k == K_PLAYPAUSE) {
    watch(col < r.n ? &r.items[col] : NULL);
    return 1;
  }
  return L.pane == ON_CHIPS   ? key_chips(k)
         : L.pane == ON_CARDS ? key_cards(k, &r, row, col)
                              : key_guide(k, &r, row, col, time(NULL));
}

/* the chip the row of them is centred on, the room it has and how long it is */
static int chip_at(void) {
  return L.pane == ON_CHIPS && L.hl < nchip ? L.hl : L.chip;
}
static float chips_view(void) {
  return SB_W - 2 * X0 - chipW[nchip] - GAP;
}
static float chipsW;
/* ---- the pointer ---- */
static void chip_click(int i, int unused) {
  (void)unused;
  topnav_leave();
  L.pane = ON_CHIPS;
  L.hl = i;
  if (i >= nchip)
    guide_open_here();
  else
    chip_set(i);
}
static void ch_focus(int row, int col) {
  topnav_leave();
  if (L.pane == ON_GUIDE)
    guide_close();
  L.pane = ON_CARDS;
  board_live_go(row, col);
}
static void show_focus(int col, int show) {
  int row, c;
  board_live_focus(&row, &c);
  topnav_leave();
  board_live_go(row, col);
  L.show = show;
  LiveRow r;
  if (board_live_row(row, &r) && col < r.n) {
    time_t now = time(NULL);
    const Shows *e = shows_of(&r.items[col], now);
    show_set(e, show);
    if (show < e->n)
      L.at = e->s[show].start > now ? e->s[show].start : now;
  }
}
#if SB_WINDOWED
static void channel_focus(int col, int unused) { /* the guide: a channel's name, or its line without a programme */
  (void)unused;
  int row, c;
  board_live_focus(&row, &c);
  topnav_leave();
  board_live_go(row, col);
  LiveRow r;
  if (board_live_row(row, &r) && col < r.n) {
    time_t now = time(NULL);
    const Shows *e = shows_of(&r.items[col], now);
    show_set(e, show_at(e, now));
    L.at = now;
  }
}
#endif
#if SB_PRECISE_POINTER_NAV
#define WHEEL_CHIPS NCAT /* (after the lines of channels) */
#define WHEEL_GUIDE (NCAT + 1)
int livelist_wheel_row(float y) {
  if (L.guideK.to > 0)
    return WHEEL_GUIDE;
  if (y >= chipsY && y < chipsY + CHIP_H)
    return WHEEL_CHIPS;
  for (int si = 0; !L.chip && si < nsec; si++) {
    float t = rowsY + secs[si].y - L.top.v;
    if (y >= rowsY && y >= t && y < t + headH + cardH)
      return si;
  }
  return -1;
}
static int rows_fit(void);
/* the guide: half an hour on or back, from now to the end of what its lines in view have */
static void guide_wheel(int dir) {
  LiveRow r;
  int row, col;
  if (L.pane != ON_GUIDE || !focus_row(&r, &row, &col) || col >= r.n)
    return;
  time_t now = time(NULL), to = L.hours + dir * G_STEP, end = 0;
  for (int i = (int)L.gTop.to; i < r.n && i < (int)L.gTop.to + rows_fit(); i++) {
    const Shows *e = shows_of(&r.items[i], now);
    if (e->n && e->s[e->n - 1].stop > end)
      end = e->s[e->n - 1].stop;
  }
  if (to < guide_base(now) || (dir > 0 && end <= L.hours + G_SPAN))
    return;
  L.hours = to;
  /* the focus stays on its show while that is in view */
  const Shows *e = shows_of(&r.items[col], now);
  const LiveShow *s = L.show < e->n ? &e->s[L.show] : NULL;
  if (s && s->stop > to && s->start < to + G_SPAN)
    return;
  L.at = dir < 0 ? to + G_SPAN - G_STEP : to > now ? to : now;
  show_set(e, show_at(e, L.at));
}
void livelist_wheel_step(int si, int dir) {
  if (si == WHEEL_GUIDE) {
    guide_wheel(dir);
    return;
  }
  if (si == WHEEL_CHIPS) {
    float x = L.chX.to + (float)dir * 200, max = chipsW - chips_view();
    L.chOwn = chip_at() + 1;
    glide(&L.chX, x > max ? max < 0 ? 0 : max : x < 0 ? 0 : x, app_motion_reduced());
    return;
  }
  if (si >= nsec || L.chip)
    return;
  const Sec *c = &secs[si];
  int *f = &L.first[c->row], last = c->n > cols ? c->n - cols : 0, row, col;
  *f = *f + dir < 0 ? 0 : *f + dir > last ? last : *f + dir;
  topnav_leave();
  board_live_focus(&row, &col);
  if (row != c->row)
    return;
  /* the line with the focus: the focus stays in view, where rows_tick() leaves the line as it is */
  int lo = *f ? *f + 1 : 0, hi = *f == last ? c->n - 1 : *f + cols - 2;
  if (col < lo || col > hi)
    board_live_go(row, col < lo ? lo : hi);
}
#endif
static void open_click(int a, int b) {
  (void)a;
  (void)b;
  LiveRow r;
  int row, col;
  if (focus_row(&r, &row, &col) && col < r.n)
    livelist_open(&r.items[col]);
}
static void back_click(int a, int b) {
  (void)a;
  (void)b;
  guide_close();
}

/* ---- a channel's logo ---- */
void live_logo_get(const Item *it, float w, float h, LiveLogo *l) {
  const char *u = it->logo[0] ? it->logo : it->poster;
  memset(l, 0, sizeof *l);
  l->tex = img_get_logo(u, (int)w, (int)h, &l->asp, &l->look);
  if (l->tex)
    l->k = gfx_tex_fade(l->tex);
  else
    l->none = !*u || img_logo_failed(u, (int)w, (int)h);
}
uint32_t live_logo_tint(const LiveLogo *l) {
  const uint32_t plain = RGB(0x40, 0x41, 0x49);
  return l->tex && l->look.tint ? col_mix(plain, l->look.tint, l->k) : plain;
}
/* where its picture goes in the box, and its plate (none: pw 0) */
typedef struct {
  float px, py, pw, ph, x, y, w, h;
} LogoAt;
static LogoAt logo_at(const LiveLogo *l, float x, float y, float w, float h, int fill) {
  LogoAt o = { 0 };
  int plate = l->look.ground == LOGO_LIGHT || l->look.ground == LOGO_OWN;
  float px = plate ? (fill ? 14 : 10) : 0, py = plate ? (fill ? 12 : 6) : 0;
  o.w = w - 2 * px;
  o.h = o.w / l->asp;
  if (o.h > h - 2 * py) {
    o.h = h - 2 * py;
    o.w = o.h * l->asp;
  }
  o.x = fill ? x + (w - o.w) / 2 : x + px;
  o.y = y + (h - o.h) / 2;
  if (plate) {
    o.px = x;
    o.py = fill ? y : o.y - py;
    o.pw = fill ? w : o.w + 2 * px;
    o.ph = fill ? h : o.h + 2 * py;
  }
  return o;
}
enum {
  LAY_BACK = 1,
  LAY_GLOW = 2,
  LAY_PLATE = 4,
  LAY_LOGO = 8,
  LAY_WORDS = 16,
  LAY_ALL = 31
}; /* a card's layers, in order */
static float logo_put(const LiveLogo *l, const Item *it, float x, float y, float w, float h, int fill, int parts) {
  if (!l->tex || l->asp <= 0) {
    if (l->none && fill && (parts & LAY_LOGO)) { /* (no logo: its name stands in for it) */
      int n = text_wrap_count(it->name, w, 2, 27, 700, 0);
      float lh = text_line_height(27);
      text_draw_wrapped(it->name, x + w / 2, y + (h - n * lh) / 2, w, 2, 27, 700, WHITE_A(205), 0, ALIGN_CENTER, lh);
    }
    return 0;
  }
  LogoAt o = logo_at(l, x, y, w, h, fill);
  int a = (int)(255 * l->k);
  if (o.pw > 0 && (parts & LAY_PLATE))
    gfx_rrect(o.px, o.py, o.pw, o.ph, fill ? 12 : 9,
              l->look.ground == LOGO_LIGHT ? RGBA(244, 244, 246, a) : RGBA(l->look.r, l->look.g, l->look.b, a));
  if (parts & LAY_LOGO)
    gfx_image(l->tex, o.x, o.y, o.w, o.h, l->look.ground == LOGO_PICTURE ? 10 : 0, WHITE_A(a), 0, 0, 1, 1);
  return o.pw > 0 ? o.pw : o.w;
}
float live_logo_put(const LiveLogo *l, const Item *it, float x, float y, float w, float h, int fill) {
  return logo_put(l, it, x, y, w, h, fill, LAY_ALL);
}
void live_logo_far(const Item *it, const LiveLogo *small, uint32_t tint, float x, float y, float w, float h, float a,
                   int sharp) {
  if (a <= 0.002f)
    return;
  gfx_alpha_tex(gfx_radial_tex(), x - w * 0.25f, y - h * 0.55f, w * 1.5f, h * 2.1f, col_alpha(tint, 0.75f * a));
  if (small->look.ground == LOGO_LIGHT)
    return; /* (a dark one would not show on the page) */
  float k = small->look.ground == LOGO_BARE ? 0.17f : 0.10f, r = small->look.ground == LOGO_BARE ? 0 : 22;
  LiveLogo big = { 0 };
  if (sharp)
    live_logo_get(it, 640, 300, &big);
  const LiveLogo *l[2] = { small, &big };
  float ks[2] = { small->k * (1 - big.k), big.k };
  for (int i = 0; i < 2; i++) {
    if (!l[i]->tex || l[i]->asp <= 0 || ks[i] <= 0.004f)
      continue;
    float dw = w, dh = w / l[i]->asp;
    if (dh > h) {
      dh = h;
      dw = h * l[i]->asp;
    }
    gfx_image(l[i]->tex, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, r, WHITE_A((int)(255 * a * k * ks[i])), 0, 0, 1,
              1);
  }
}
void live_bar(float x, float y, float w, float h, float k, uint32_t track, uint32_t fill) {
  gfx_rrect(x, y, w, h, h / 2, track);
  if (k > 0)
    gfx_rrect(x, y, w * k < h ? h : w * k, h, h / 2, fill);
}

/* ---- drawing ---- */
static void hero_draw(const LiveRow *r, const Item *it, float a, time_t now) {
  LiveLogo l;
  char name[96], group[96], list[96];
  const char *from;
  float ha = a * L.heroA.v, y = HERO_Y;
  live_logo_get(it, HERO_LOGO_W, HERO_LOGO_H, &l);
  float fw = SB_W * 0.4f;
  live_logo_far(it, &l, RGB((int)L.glow[0], (int)L.glow[1], (int)L.glow[2]), SB_W - 60 - fw, 92, fw, chipsY - 112, ha,
                app_now() - L.heroAt > 0.35);
  gfx_opacity_push(ha);
  live_logo_put(&l, it, X0, y, HERO_LOGO_W, HERO_LOGO_H, 0);
  y += HERO_LOGO_H + 6;
  float w = SB_W * 0.5f;
  text_draw(it->name, X0, y, 40, 700, WHITE_A(255), -0.4f, w, ALIGN_LEFT);
  y += text_line_height(40) + 2;
  live_title(T(r->title), name, sizeof name, &from);
  snprintf(group, sizeof group, "%s", name);
  snprintf(list, sizeof list, "%s", from);
  if (r->fav) /* (where a favourite comes from: its own category and playlist) */
    iptv_channel_facts(it->id, group, sizeof group, list, sizeof list);
  float lh = text_line_height(23);
  gfx_circle(X0 + 6, y + lh / 2, 6, RED);
  float x = X0 + 22 + text_draw(T("Live TV"), X0 + 22, y, 23, 650, WHITE_A(245), 0, 0, ALIGN_LEFT);
  const char *more[2] = { group, list };
  for (int i = 0; i < 2; i++)
    if (*more[i]) {
      gfx_circle(x + 15, y + lh / 2, 2.5f, WHITE_A(110));
      x += 30;
      x += text_draw(more[i], x, y, 23, 500, WHITE_A(175), 0, X0 + w - x > 60 ? X0 + w - x : 60, ALIGN_LEFT);
    }
  y += lh + 8;
  const Shows *e = shows_of(it, now);
  const LiveShow *s = live_on_now(e->s, e->n, now), *nx = live_up_next(e->s, e->n, now);
  char t0[8], t1[8], line[200];
  float h27 = text_line_height(27), h21 = text_line_height(21);
  if (s) {
    float lw =
        text_draw(T("On now"), X0, y + (h27 - text_line_height(23)) / 2 + 1, 23, 500, WHITE_A(165), 0, 0, ALIGN_LEFT);
    text_draw(s->title, X0 + lw + 14, y, 27, 650, WHITE_A(250), 0, w - lw - 14, ALIGN_LEFT);
    y += h27 + 2;
    live_hhmm(s->start, t0, sizeof t0);
    live_hhmm(s->stop, t1, sizeof t1);
    snprintf(line, sizeof line, "%s \xe2\x80\x93 %s", t0, t1);
    x = X0 + text_draw(line, X0, y, 21, 500, WHITE_A(165), 0, 0, ALIGN_LEFT) + 18;
    live_bar(x, y + h21 / 2 - 2.5f, 150, 5, live_progress(s->start, s->stop, now), WHITE_A(46), WHITE_A(235));
    x += 168;
  } else {
    x = X0;
    if (!e->n) {
      const char *d = iptv_is_id(it->id) || !it->description[0] ? T("No guide for this channel") : it->description;
      text_draw(d, X0, y, 23, 500, WHITE_A(150), 0, w, ALIGN_LEFT);
    }
  }
  if (nx) {
    live_hhmm(nx->start, t0, sizeof t0);
    x += text_draw(T1("Up next: {name}", "name", nx->title), x, y, 21, 500, WHITE_A(165), 0,
                   X0 + w - x - text_width(t0, 21, 500, 0) - 26, ALIGN_LEFT);
    gfx_circle(x + 13, y + h21 / 2, 2.5f, WHITE_A(110));
    text_draw(t0, x + 26, y, 21, 500, WHITE_A(165), 0, 0, ALIGN_LEFT);
  }
  gfx_opacity_pop();
}
static void chip_draw(int i, float x, float a) {
  float w = chipW[i], r = CHIP_H / 2;
  int live = L.pane == ON_CHIPS && !topNav.active, on = live && i == L.hl, cur = i == L.chip && !live;
  gfx_opacity_push(a);
  gfx_rrect(x, chipsY, w, CHIP_H, r,
            cur                                         ? acc_a(0.38f)
            : app_ptr_over(x, chipsY, w, CHIP_H) && !on ? WHITE_A(44)
                                                        : WHITE_A(24));
  gfx_ring(x, chipsY, w, CHIP_H, r, 1, WHITE_A(20));
  gfx_opacity_pop();
}
static void chip_words(int i, float x, float a) {
  int on = L.pane == ON_CHIPS && !topNav.active && i == L.hl;
  float w = chipW[i], ty = chipsY + (CHIP_H - text_line_height(22)) / 2, ix = 0;
  uint32_t c = on ? ACC_FG : i == L.chip ? WHITE_A(255) : WHITE_A(205);
  if (i == nchip) {
    icon_draw("lt_guide", x + 22, chipsY + (CHIP_H - 24) / 2, 24, col_alpha(c, a));
    ix = 34;
  }
  text_draw(chip_label(i), x + (w + ix) / 2, ty, 22, 600, col_alpha(c, a), 0, 0, ALIGN_CENTER);
}
static void chips_draw(float a) {
  float gx = SB_W - X0 - chipW[nchip], vw = gx - GAP - X0, x = X0, tot = -CHIP_GAP;
  for (int i = 0; i < nchip; i++)
    tot += chipW[i] + CHIP_GAP;
  gfx_opacity_push(a);
  /* chips running past either end fade out there, only on a side with more beyond */
  float o = L.chX.v;
#define EDGE(x, w) \
  ((o > 2 ? clampf(((x) + (w) - X0) / 90, 0, 1) : 1) * (o < tot - vw - 2 ? clampf((X0 + vw - (x)) / 90, 0, 1) : 1))
  gfx_clip_push(X0 - 6, chipsY - 6, vw + 12, CHIP_H + 12);
  float fx = gx, fw = chipW[nchip];
  for (int pass = 0; pass < 2; pass++) { /* the plates, the highlight over them, the words over both */
    x = X0 - o;
    for (int i = 0; i < nchip; x += chipW[i++] + CHIP_GAP) {
      if (i == L.hl) {
        fx = x;
        fw = chipW[i];
      }
      if (x > X0 + vw || x + chipW[i] < X0)
        continue;
      float ea = EDGE(x, chipW[i]);
      if (pass)
        chip_words(i, x, ea);
      else {
        chip_draw(i, x, ea);
        hit_act(x, chipsY, chipW[i], CHIP_H, chip_click, i, 0);
      }
    }
    if (pass)
      break;
    gfx_clip_pop();
    chip_draw(nchip, gx, 1);
    hit_act(gx, chipsY, chipW[nchip], CHIP_H, chip_click, nchip, 0);
    if (L.pane == ON_CHIPS && !topNav.active) {
      if (!L.pillOn)
        fpill_snap(&L.pill);
      L.pillOn = 1;
      fpill_to(&L.pill, fx + (L.hl < nchip ? o - L.chX.to : 0), chipsY, fw, CHIP_H, GLIDE_DUR);
    } else if (L.pillOn) {
      L.pillOn = 0;
      fpill_hide(&L.pill);
    }
    if (L.pill.a.v > 0.001f) {
      float hx = L.pill.x.v, hw = L.pill.w.v;
      gfx_opacity_push(L.pill.a.v);
      gfx_rrect(hx, chipsY, hw, CHIP_H, CHIP_H / 2, ACC);
      gfx_rrect_h(hx, chipsY, hw, CHIP_H, CHIP_H / 2, WHITE_A(0), WHITE_A(56));
      gfx_ring_out(hx, chipsY, hw, CHIP_H, CHIP_H / 2, 4, acc_a(0.34f));
      gfx_opacity_pop();
    }
    chip_words(nchip, gx, 1);
    gfx_clip_push(X0 - 6, chipsY - 6, vw + 12, CHIP_H + 12);
  }
#undef EDGE
  gfx_clip_pop();
  gfx_opacity_pop();
}
/* a channel: its logo over its colour, its name, what is on now and how far it is. Those at rest are drawn a layer at a
   time, all their backs, then all their glows..., for the graphics chip to take each at once */
static void card_parts(const Item *it, LiveLogo *l, float x, float y, float w, float h, int on, time_t now, int parts) {
  float h22 = text_line_height(22), h19 = text_line_height(19), tx = x + 16, tw = w - 32;
  float py = y + h - 26 - h19, ny = py - h22, lx = x + 20, ly = y + 18, lw = w - 40, lh = ny - 12 - ly;
  if (parts & LAY_BACK)
    live_logo_get(it, lw, lh, l);
  uint32_t tint = live_logo_tint(l);
  if (parts & LAY_BACK) {
    gfx_rrect_v(x, y, w, h, CARD_R, col_mix(RGB(0x1d, 0x1d, 0x20), tint, on ? 0.8f : 0.55f), RGB(0x16, 0x16, 0x18));
    gfx_ring(x, y, w, h, CARD_R, 1, WHITE_A(18));
  }
  if (parts & LAY_GLOW)
    gfx_glow_round(x - w * 0.2f, y - h * 0.35f, w * 1.4f, h * 1.25f, col_alpha(tint, on ? 1 : 0.8f), x, y, w, h,
                   CARD_R);
  logo_put(l, it, lx, ly, lw, lh, 1, parts);
  if (!(parts & LAY_WORDS))
    return;
  if (live_favourite(it->id)) {
    gfx_circle(x + w - 23, y + 23, 15, BLACK_A(120));
    icon_draw("lt_star", x + w - 33, y + 13, 20, WHITE_A(225));
  }
  const Shows *e = shows_of(it, now);
  const LiveShow *s = live_on_now(e->s, e->n, now), *nx = s ? NULL : live_up_next(e->s, e->n, now);
  if (!s && !nx) { /* no guide: the name has both lines */
    if (l->none)
      return; /* (it stands where the logo would) */
    if (text_wrap_count(it->name, tw, 2, 22, 600, 0) > 1)
      text_draw_wrapped(it->name, tx, ny + 2, tw, 2, 22, 600, WHITE_A(245), 0, ALIGN_LEFT, h22);
    else
      text_draw(it->name, tx, y + h - 20 - h22, 22, 600, WHITE_A(245), 0, tw, ALIGN_LEFT);
    return;
  }
  text_draw(it->name, tx, ny, 22, 600, WHITE_A(248), 0, tw, ALIGN_LEFT);
  char line[128], t[8];
  if (s) {
    text_draw(s->title, tx, py, 19, 500, WHITE_A(170), 0, tw, ALIGN_LEFT);
    live_bar(tx, y + h - 18, tw, 4, live_progress(s->start, s->stop, now), WHITE_A(44), WHITE_A(225));
  } else {
    live_hhmm(nx->start, t, sizeof t);
    snprintf(line, sizeof line, "%s  %s", t, nx->title);
    text_draw(line, tx, py, 19, 500, WHITE_A(140), 0, tw, ALIGN_LEFT);
  }
}
void live_card(const Item *it, float x, float y, float w, float h, int on, time_t now) {
  LiveLogo l;
  card_parts(it, &l, x, y, w, h, on, now, LAY_ALL);
}
static void card_at(const Item *it, int row, int i, float x, float y, int on, time_t now) {
  unsigned long long lk = lift_key(secs, row * 1000 + i);
  float hp = on ? app_hold_progress() : 0;
  lift_begin(lk, on, hp, x, y, cardW, cardH, CARD_R);
  live_card(it, x, y, cardW, cardH, on, now);
  if (hp > 0)
    hold_trace_draw(x, y, cardW, cardH, CARD_R, ease_apply(EASE_IN_OUT, hp));
  else
    lift_ring(lk, x, y, cardW, cardH, CARD_R);
  lift_end(lk, x, y, cardW, cardH, CARD_R);
}
static void rows_draw(int row, int col, float a, time_t now) {
  int act = L.pane == ON_CARDS && !topNav.active;
  gfx_opacity_push(a);
  gfx_clip_push(0, rowsY - 14, SB_W, SB_H - rowsY + 14);
  for (int si = 0; si < nsec; si++) {
    const Sec *c = &secs[si];
    LiveRow r;
    float y = rowsY + c->y - L.top.v;
    if (y + headH + c->lines * (cardH + GAP) < rowsY || y > SB_H || !board_live_row(c->row, &r))
      continue;
    char name[96];
    const char *from;
    live_title(T(r.title), name, sizeof name, &from);
    float ka = clampf((y + headH - rowsY + 14) / headH, 0, 1);
    if (ka > 0.01f) {
      gfx_opacity_push(ka);
      float nw = text_draw(name, X0, y, 30, 650, WHITE_A(240), -0.2f, FULL_W * 0.6f, ALIGN_LEFT);
      if (*from)
        text_draw(from, X0 + nw + 16, y + (text_line_height(30) - text_line_height(22)) * 0.72f, 22, 500, WHITE_A(125),
                  0, FULL_W * 0.35f, ALIGN_LEFT);
      gfx_opacity_pop();
    }
    int l0 = (int)((rowsY - y - headH) / (cardH + GAP)), l1 = (int)((SB_H - y - headH) / (cardH + GAP));
    l0 = l0 < 0 ? 0 : l0;
    float ox = L.chip ? 0 : L.off[c->row].v;
    for (int l = l0; l <= l1 && l < c->lines; l++) {
      float ly = y + headH + l * (cardH + GAP), la = clampf((ly + cardH - rowsY) / (cardH * 0.8f), 0, 1);
      if (la <= 0.01f)
        continue;
      gfx_opacity_push(la);
      int i0 = L.chip ? l * cols : (int)(ox / (cardW + GAP)), i1 = i0 + cols + (L.chip ? -1 : 1), fi = -1;
      float fx = 0;
      struct {
        const Item *it;
        LiveLogo l;
        float x;
      } rest[24];
      int nrest = 0, back[8], nback = 0; /* (back: those still coming down from the focus, over the ones at rest) */
      for (int i = i0; i <= i1; i++) {
        float x = X0 + (i - (L.chip ? i0 : 0)) * (cardW + GAP) - ox;
        if (i >= r.n) { /* its channels on the way */
          if (r.loading && x < SB_W)
            ph_box(x, ly, cardW, cardH, CARD_R);
          continue;
        }
        if (i == col && c->row == row) {
          fi = i; /* the focused card last, over its neighbours as it grows */
          fx = x;
        } else if (x > SB_W - X0 + 2) { /* (the next one: only its edge shows) */
          gfx_opacity_push(clampf((SB_W - x) / (cardW * 0.5f), 0, 1));
          card_at(&r.items[i], c->row, i, x, ly, 0, now);
          gfx_opacity_pop();
        } else if (nback < 8 && lift_of(lift_key(secs, c->row * 1000 + i)) > 0.002f)
          back[nback++] = i;
        else if (nrest < 24) {
          rest[nrest].it = &r.items[i];
          rest[nrest++].x = x;
        }
        hit_add(x, ly, cardW, cardH, ch_focus, NULL, c->row, i);
        if (x < 0 || x + cardW > SB_W || ly + cardH > SB_H || ly < rowsY - 14)
          hit_peek_last();
      }
      for (int part = LAY_BACK; part <= LAY_WORDS; part <<= 1)
        for (int i = 0; i < nrest; i++)
          card_parts(rest[i].it, &rest[i].l, rest[i].x, ly, cardW, cardH, 0, now, part);
      for (int i = 0; i < nback; i++)
        card_at(&r.items[back[i]], c->row, back[i], X0 + (back[i] - (L.chip ? i0 : 0)) * (cardW + GAP) - ox, ly, 0,
                now);
      if (fi >= 0) {
        card_at(&r.items[fi], c->row, fi, fx, ly, act, now);
        L.ox = mirrored ? SB_W - fx - cardW / 2 : fx + cardW / 2;
        L.oy = ly + cardH / 2;
      }
      gfx_opacity_pop();
    }
  }
  gfx_clip_pop();
  gfx_opacity_pop();
}
/* a key and what it does at the guide's head; a computer's window has a button to click instead */
static float hint(float x, float y, int key, const char *label, HitFn act) {
#if SB_WINDOWED
  (void)key;
  float w = text_width(label, 22, 600, 0) + 40, h = 44;
  gfx_rrect(x, y - h / 2, w, h, h / 2, WHITE_A(app_ptr_over(x, y - h / 2, w, h) ? 60 : 30));
  text_draw(label, x + w / 2, y - text_line_height(22) / 2.0f, 22, 600, WHITE_A(220), 0, w, ALIGN_CENTER);
  if (act)
    hit_act(x, y - h / 2, w, h, act, 0, 0);
  return w;
#else
  (void)act;
  return key_hint(x, y, key, label, WHITE_A(200), 0);
#endif
}
static int rows_fit(void) {
  int n = (int)((SB_H - G_FOOT - G_TOP - G_HEAD) / gH);
  return n < 1 ? 1 : n;
}
/* the first channel in the guide's view for the focus: it stays one away from either edge (none from a pointer: what is
   pointed at does not slide away) */
static float scroll_for(float top, int focus, int n, int fit) {
  int m = app_ptr_hold() ? 0 : 1;
  if (m * 2 >= fit)
    m = 0;
  if (focus < top + m)
    top = (float)(focus - m);
  if (focus > top + fit - 1 - m)
    top = (float)(focus - fit + 1 + m);
  if (top > n - fit)
    top = (float)(n - fit);
  return top < 0 ? 0 : top;
}
/* the guide: the hours across, the channels in view down, each show a box as long as it runs */
static void guide_draw(int row, int col, const LiveRow *r, float a, time_t now) {
  if (col >= r->n)
    return;
  float gx = X0 + G_CH_W, gw = SB_W - 48 - gx, rowsTop = G_TOP + G_HEAD, px = gw / (float)G_SPAN;
  float bottom = SB_H - G_FOOT;
  int fit = rows_fit();
  float top = L.gTop.v;
  gfx_opacity_push(a);
  /* the header: the focused show, its times and its channel */
  const Item *fi = &r->items[col];
  const Shows *fe = shows_of(fi, now);
  const LiveShow *fs = fe->n ? &fe->s[L.show < fe->n ? L.show : fe->n - 1] : NULL;
  char t0[8], t1[8], line[200];
  if (fs) {
    text_draw(fs->title, X0, G_TOP - 4, 36, 700, WHITE_A(250), -0.3f, SB_W - 96 - 520, ALIGN_LEFT);
    live_hhmm(fs->start, t0, sizeof t0);
    live_hhmm(fs->stop, t1, sizeof t1);
    snprintf(line, sizeof line, "%s \xe2\x80\x93 %s  \xc2\xb7  %s  \xc2\xb7  %s", t0, t1, fi->name, T(r->title));
  } else {
    text_draw(fi->name, X0, G_TOP - 4, 36, 700, WHITE_A(250), -0.3f, SB_W - 96 - 520, ALIGN_LEFT);
    snprintf(line, sizeof line, "%s", T("No guide for this channel"));
  }
  text_draw(line, X0, G_TOP - 4 + line_h(36, 50), 23, 500, WHITE_A(160), 0, SB_W - 96 - 520, ALIGN_LEFT);
  static float hw = 330; /* as wide as they were, to end at the right edge */
  float h0 = SB_W - 48 - hw, hx = h0, hy = G_TOP + 24;
  hx += hint(hx, hy, K_OK, fs && fs->start > now && !live_opens_now() ? T("Details") : T("Watch"), open_click) + 32;
  hw = hx + hint(hx, hy, K_BACK, T("Channels"), back_click) - h0;
  /* the times over the hours, a line down from each */
  float ry = rowsTop - 40;
  for (time_t t = L.hours; t <= L.hours + G_SPAN - G_STEP; t += G_STEP) {
    float x = gx + (float)(t - L.hours) * px;
    live_hhmm(t, t0, sizeof t0);
    text_draw(t0, x + 10, ry, 21, 600, WHITE_A(150), 0, 0, ALIGN_LEFT);
    gfx_rect(x, ry, 1.5f, bottom - ry, WHITE_A(22));
  }
  if (now >= L.hours && now < L.hours + G_SPAN) { /* now: under the shows */
    float x = gx + (float)(now - L.hours) * px;
    gfx_rect(x - 1.5f, ry + 30, 3, bottom - ry - 30, acc_a(1));
    gfx_circle(x, ry + 30, 6, acc_a(1));
  }
  gfx_clip_push(X0 - 8, rowsTop - 4, SB_W - 96 + 16, bottom - rowsTop + 8);
  for (int i = (int)top; i < r->n && i <= (int)top + fit; i++) {
    if (i < 0)
      continue;
    const Item *it = &r->items[i];
    float y = rowsTop + (i - top) * gH, h = gH - 10;
    if (i == col)
      gfx_rrect(X0, y, G_CH_W - 16, h, 16, WHITE_A(26));
    LiveLogo l;
    live_logo_get(it, 112, 63, &l);
    gfx_rrect_v(X0 + 10, y + (h - 72) / 2, 120, 72, 10, col_mix(RGB(0x24, 0x24, 0x28), live_logo_tint(&l), 0.7f),
                RGB(0x1b, 0x1b, 0x1e));
    if (!l.none)
      live_logo_put(&l, it, X0 + 10 + 4, y + (h - 72) / 2 + 4.5f, 112, 63, 1);
    text_draw(it->name, X0 + 146, y + (h - text_line_height(25)) / 2, 25, 600, WHITE_A(i == col ? 250 : 200), 0,
              G_CH_W - 16 - 160, ALIGN_LEFT);
    const Shows *e = shows_of(it, now);
#if SB_WINDOWED
    hit_add(X0, y, G_CH_W - 16, h, channel_focus, NULL, i, 0);
    if (!e->n)
      hit_add(gx, y, gw, h, channel_focus, NULL, i, 0);
#endif
    if (!e->n)
      text_draw(T("No guide for this channel"), gx + 16, y + (h - text_line_height(22)) / 2, 22, 500, WHITE_A(90), 0,
                gw - 32, ALIGN_LEFT);
    gfx_clip_push(gx, y, gw, h);
    for (int k = 0; k < e->n; k++) {
      const LiveShow *s = &e->s[k];
      if (s->stop <= L.hours || s->start >= L.hours + G_SPAN)
        continue;
      float x0 = gx + (float)(s->start > L.hours ? s->start - L.hours : 0) * px,
            x1 = gx + (float)(s->stop < L.hours + G_SPAN ? s->stop - L.hours : G_SPAN) * px, cw = x1 - x0 - 4;
      if (cw < 4)
        continue;
      int on = i == col && k == (L.show < e->n ? L.show : e->n - 1), live = s->start <= now;
      gfx_rrect(x0 + 2, y, cw, h, 12, on ? WHITE_A(240) : live ? WHITE_A(38) : WHITE_A(18));
      if (cw > 56) {
        text_draw(s->title, x0 + 16, y + 16, 24, 600, on ? BLACK_A(235) : WHITE_A(225), 0, cw - 28, ALIGN_LEFT);
        live_hhmm(s->start, t0, sizeof t0);
        text_draw(t0, x0 + 16, y + 56, 20, 500, on ? BLACK_A(150) : WHITE_A(130), 0, cw - 28, ALIGN_LEFT);
      }
      hit_add(x0 + 2, y, cw, h, show_focus, NULL, i, k);
    }
    gfx_clip_pop();
  }
  gfx_clip_pop();
  (void)row;
  gfx_opacity_pop();
}
void livelist_draw(void) {
  cats_make();
  time_t now = time(NULL);
  if (!ncat) {
    if (board_live_nothing())
      text_draw(T("No live channels"), SB_W / 2, SB_H / 2, 36, 700, WHITE_A(230), 0, SB_W - 96, ALIGN_CENTER);
    return;
  }
  LiveRow r;
  int row, col, has = focus_row(&r, &row, &col);
  int rtl = mirrored = app_rtl();
  if (rtl) {
    app_rtl_hold(1);
    gfx_mirror_push(SB_W / 2); /* right to left: the whole page turned, the words and logos as they are */
  }
  float g = L.guideK.v;
  if (g < 0.999f) {
    gfx_offset_push(-60 * g, 0);
    if (has && col < r.n)
      hero_draw(&r, &r.items[col], 1 - g, now);
    rows_draw(row, col, (1 - g) * L.rowsA.v, now);
    chips_draw(1 - g);
    gfx_offset_pop();
  }
  if (g > 0.001f && has) {
    gfx_offset_push(60 * (1 - g), 0);
    guide_draw(row, col, &r, g, now);
    gfx_offset_pop();
  }
  if (rtl) {
    gfx_mirror_pop();
    app_rtl_hold(0);
    mirrored = 0;
  }
}
/* the lines in view (and the one below) ask for their channels; a line of channels moves only when the focus nears its
   edge, and the page puts the focused line at its top. A pointer's hover moves neither */
static void rows_tick(int row, int col) {
  float view = SB_H - PAD_LOW - rowsY, step = cardW + GAP, line = cardH + GAP;
  int hold = app_ptr_hold() && !L.fresh, fs = sec_of(row);
  float to = L.top.to;
  if (fs >= 0 && !hold) {
    int l = L.chip ? col / cols : 0;
    to = secs[fs].y + (l ? headH + l * line : 0);
  }
  to = to > allH - view ? allH - view : to;
  glide(&L.top, to < 0 ? 0 : to, L.fresh || app_motion_reduced());
  for (int si = 0; si < nsec; si++) {
    const Sec *c = &secs[si];
    float y = c->y - L.top.to + headH;
    if (y > view + line || y + c->lines * line < 0)
      continue;
    int last;
    if (L.chip) {
      int l1 = (int)((view - y) / line) + 1;
      last = (l1 + 1) * cols - 1;
      board_live_seen(c->row, (int)(-y / line) * cols, last < c->n ? last : c->n - 1);
      continue;
    }
    int *f = &L.first[c->row];
    if (c->row == row && !hold) {
      if (col - 1 < *f)
        *f = col - 1;
      if (col + 1 > *f + cols - 1)
        *f = col + 2 - cols;
    }
    if (*f > c->n - cols)
      *f = c->n - cols;
    if (*f < 0)
      *f = 0;
    glide(&L.off[c->row], *f * step, L.fresh || app_motion_reduced());
    last = *f + cols;
    board_live_seen(c->row, *f, last < c->n ? last : c->n - 1);
  }
  L.fresh = 0;
}
static void hero_tick(const Item *it, float dt) {
  if (strcmp(L.hero, it->id)) {
    int first = !L.hero[0];
    snprintf(L.hero, sizeof L.hero, "%s", it->id);
    L.heroAt = app_now();
    if (first || app_motion_reduced() || app_key_held())
      tween_set(&L.heroA, 1);
    else {
      tween_set(&L.heroA, 0.35f);
      tween_to(&L.heroA, 1, 0.26f, EASE_CSS_EASEOUT);
    }
  }
  LiveLogo l;
  live_logo_get(it, HERO_LOGO_W, HERO_LOGO_H, &l);
  uint32_t t = live_logo_tint(&l);
  float k = app_motion_reduced() ? 1 : clampf(dt * 7, 0, 1);
  for (int i = 0; i < 3; i++)
    L.glow[i] += ((float)(t >> (16 - 8 * i) & 255) - L.glow[i]) * k;
}
void livelist_tick(float dt) {
  cats_make();
  if (L.rowsA.to == 0)
    tween_set(&L.rowsA, 1);
  if (L.chipAt > 0 && app_now() >= L.chipAt && L.pane == ON_CHIPS)
    chip_set(L.hl);
  LiveRow r;
  int row, col;
  board_live_focus(&row, &col);
  if (nsec && sec_of(row) < 0) { /* its category came back empty, or is not this chip's: the next one there is */
    int to = -1;
    for (int i = 0; i < nsec; i++)
      if (secs[i].row > row && (to < 0 || secs[i].row < to))
        to = secs[i].row;
    board_live_go(to < 0 ? secs[nsec - 1].row : to, -1);
    board_live_focus(&row, &col);
  }
  int has = focus_row(&r, &row, &col), n = has ? r.n : 0;
  if (L.pane == ON_GUIDE && !n && !(has && r.loading))
    guide_close();
  if (nsec)
    rows_tick(row, col);
  if (n && col < n)
    hero_tick(&r.items[col], dt);
  float x = 0, vw = chips_view(), tot = -CHIP_GAP;
  int at = chip_at();
  for (int i = 0; i < nchip; i++) {
    if (i < at)
      x += chipW[i] + CHIP_GAP;
    tot += chipW[i] + CHIP_GAP;
  }
  x += chipW[at] / 2 - vw / 2;
  chipsW = tot;
  if (L.chOwn != at + 1)
    L.chOwn = 0;
  if (!L.chOwn)
    glide(&L.chX, tot <= vw || x < 0 ? 0 : x > tot - vw ? tot - vw : x, app_motion_reduced());
  int fresh = row != L.row;
  L.row = row;
  glide(&L.gTop, scroll_for(fresh ? 0 : L.gTop.to, col, n, rows_fit()), fresh);
  Tween *t[] = { &L.chX, &L.top, &L.rowsA, &L.guideK, &L.gTop, &L.heroA };
  for (size_t i = 0; i < sizeof t / sizeof *t; i++)
    tween_tick(t[i], dt);
  for (int i = 0; i < nsec; i++)
    tween_tick(&L.off[secs[i].row], dt);
  fpill_tick(&L.pill, dt);
  if (L.pane == ON_GUIDE && n && col < n) { /* the hours move on with the clock, the focus stays on its show */
    time_t now = time(NULL), base = guide_base(now);
    if (L.hours < base)
      L.hours = base;
    if (L.at < now)
      L.at = now;
    const Shows *e = shows_of(&r.items[col], now);
    if (L.show >= e->n || e->s[L.show].start != L.start) { /* the list moved up, or another channel (Channel +) */
      int i = 0;
      while (i < e->n && e->s[i].start != L.start)
        i++;
      show_set(e, i < e->n ? i : show_at(e, L.at));
      guide_follow(e, now);
    }
  }
}
int livelist_now(const char *type, const char *id, time_t at, char *title, size_t cap, time_t *start, time_t *stop) {
  Item it;
  memset(&it, 0, sizeof it);
  snprintf(it.type, sizeof it.type, "%s", type);
  snprintf(it.id, sizeof it.id, "%s", id);
  const Shows *e = shows_of(&it, time(NULL));
  for (int i = 0; i < e->n; i++)
    if (e->s[i].start <= at && at < e->s[i].stop) {
      snprintf(title, cap, "%s", e->s[i].title);
      *start = e->s[i].start;
      *stop = e->s[i].stop;
      return 1;
    }
  return 0;
}
