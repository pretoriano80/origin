#include "core/fillstat.h"
#include "screens/board.h"
#include "screens/btrailer.h"
#include "screens/detail.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/tmdb.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/gfx.h"
#include "ui/shared.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "core/hit.h"
#include "core/form.h"
#include "screens/player.h"
#include "screens/lib.h"
#include "screens/catgrid.h"
#include "core/store.h"
#include "core/colstore.h"
#include "core/httpd.h"
#include "core/net.h"
#include "core/recs.h"
#include "core/recs_core.h"
#include "core/json.h"
#include "core/pace.h"
#include "platform/plat.h"
#include "core/bgtrailer.h"
#include "core/anime_page.h"
#include "core/anime_taste.h"
#include "core/anime_addon.h"
#include "core/anime_map.h"
#include <strings.h>

#define MAXROWS 64 /* (a catalog answer packs its row in 6 bits: 64 is the most) */
#define SPOT_ROW 255 /* (a details answer for a spotlight title, in place of its row) */
#define ROWS_TOP 478.0f /* a focused row ends ~80 px above the bottom edge */
#define HERO_X 48.0f
#define HERO_Y 100.0f
#define HERO_W (SB_W * 0.52f)
/* the boards' cards: fewer, bigger (about five and a half across, one row in full view) */
#define RC_W 300.0f
#define RC_H 450.0f
#define RW_W 500.0f
#define RW_H 281.0f
#define RGAP 28.0f
#define DESC_PX 27
#define DESC_LH (27 * 1.5f)
#define META_PX 25
/* the cinematic Home (Settings > Home layout): a framed billboard on top (the Top picks, turning by themselves);
   in the rows the focused row docks under the bar, its card opens wide at once with its logo, and its details sit
   under it; no full-screen backdrop (cheaper to draw, too). Reference: so/recs-mockups A and B. */
#define BILL_X 48.0f
#define BILL_Y 112.0f
#define BILL_W (SB_W - 96.0f)
#define BILL_H 816.0f
#define HOME_SPOT_DY 466.0f /* the rows under the billboard: the first row's title just below it */
#define CINE_TOP 104.0f /* the focused row's top, docked under the bar */
#define CINE_DET_H 150.0f /* the compact details under the open card */
#define CINE_RICH_DET_H 490.0f /* room for the synopsis and a fixed action row */
#define CINE_DESC_W 940.0f /* about 70 characters a line at 27 px */
#define RANK_W 130.0f /* a Top 10 card's numeral, in front of it */
/* cp: each card's resolved picture and words beside its item (cpSt 0 not yet, 1 final, 2 its translation may still
   come); pf: the ranges last fetched ahead (per call site), fetched again only when they move or a picture changes */
typedef struct {
  char title[96];
  ItemList items;
  int col, wide, label, hidden, closing;
  float hk;
  double closeAt;
  Tween off, a;
  Tween pos; /* where the row stands, in cards (the focus, gliding there): its layout comes from it (row_lay) */
  FocusPop pop;
  int popCol;
  Nudge nudge;
  double locAt, wideAt, farAt;
  CardPrep *cp;
  unsigned char *cpSt;
  int ncp;
  unsigned cpGen, cpLg;
  int cpCrop; /* poster_cards_crop() when the cards were made: they are made again when the setting moves */
  int pf[3][2];
  unsigned char pfWait[3];
  double pfAt[3]; /* when each range is asked again (an ask nobody repeats for 1.5 s is dropped by the loader) */
  int pfOpen; /* pfOpen: col + 1 when the open card's wide pictures around it were last asked for */
  /* a catalog that pages: where its next page starts (the items its addon sent so far), one page asked at a time */
  CatalogDef def;
  int hasDef, skipAt, more, paging,
      asked; /* asked: a Shows / Movies row whose catalogue has been asked (near the focus only) */
  int resolved; /* its catalogue request answered, including an empty or failed result */
  int lazyHome;
  uintptr_t homeRequest;
  double pageAt;
  /* a collection's row: tiles, not titles (no Item, so no details, trailer or hold menu come near them) */
  const ColFolder *tiles;
  int ntiles;
  int answered;
  int recsPg; /* the recs page its recsIdx belongs to (RECS_PG_*) */
  int recsIdx, nrec; /* a For You row: its row in recs.c (-1 other rows) and its card count; its items are loaded only
                        near the focus (rows_window) */
  int rank;
  float extra; /* rank: a Top 10 row (numerals); extra: the details under the open card (cinematic Home) */
  int isCw; /* the Continue Watching row itself, not a catalogue that has its name */
  int alIdx1, poster; /* the Anime tab: its row's place in the plan (+1; 0 none) and "portrait cover cards, no logo" */
} Row;
#define NFEAT 8
/* what the hero shows: put in while it is invisible, all together */
typedef struct {
  char id[64], name[256], metaName[256], metaLine[96], desc[1024], logo[512];
  int wait;
  unsigned sig;
} HeroView;
/* what the drawing measures in the view, made once per view (and language): wrap counts, the meta line */
typedef struct {
  unsigned ver, lg;
  int spot, discName, discDesc, homeName;
  MetaParts mp;
} HeroLay;
typedef struct {
  int kind; /* 0 home, 1 disc */
  int dtype; /* what a Discover-kind board holds: 0 everything (phones), 1 Shows, 2 Movies, 3 Catalogue, 4 Anime */
  Row rows[MAXROWS];
  int n, rowIdx, built, winRow;
  unsigned gen, libVer, animeLibVer, kindsSeen;
  int cwStale;
  int errOn; /* the focus is on the offline card's Try again */
  double retryAt; /* when Try again was last pressed (the card says so for a few seconds) */
  /* Discover's spotlight: this year's films and the trending series, alternating; it moves on every 4 s */
  Item feat[NFEAT];
  int nfeat, featIdx, featOn, featLoad, featGotM, featGotS;
  unsigned featGen;
  ItemList featM, featS;
  double featAt;
  Tween spotY, rowsA, spotA, dotsA, dotW[NFEAT];
  int heroSpot, dotsWant;
  double dotsGo;
  char scoped[64];
  Tween hostY;
#if SB_PRECISE_POINTER_NAV
  int pointerBrowse;
  float pointerBase;
#endif
  Timer1 fade;
  Nudge nudge;
  /* the focused card opens after a rest (as Nuvio's): wider, its backdrop over its poster, then the trailer in it */
  Tween exp;
  int expRow, expCol;
  double wideSt;
  int wideReady;
  unsigned wideKey; /* the title whose wide picture the times are for (a new one: times again) */
  int boxN, boxReady; /* the open box's titles, and how many had their picture in as they came (the log) */
  double heroAt, fadeHold;
  int heroPending, fastBg; /* fadeHold: the fade-in waits (a moment at most) for the whole description */
  /* the hero, in one path: fade out, gather (details, translation, logo: 0.45 s at most), put in, fade in; anything
     better that arrives later comes in with one more fade */
  Item hero;
  int heroSet, heroShown, heroPhase;
  Tween heroA;
  double heroT0, laterAt, putAt;
  HeroView view;
  Tween logoIn;
  TmdbWait hw;
  int aheadDone, aheadBg; /* (aheadBg: the cinematic layout's one backdrop, after a longer rest) */
  /* the view is compared with what it would be now only when something it reads moved: the hero item (heroVer), its
     translation, its logo's state */
  unsigned heroVer, inVer, viewVer;
  const void *inL, *inLn, *inLo, *inLl;
  char inLogo[512];
  int inSt, inWait;
  HeroLay lay;
  /* a title just taken out of Continue Watching: it fades and shrinks where it was while the ones after close the gap
   */
  Item remIt;
  int remRow, remIdx;
  double remAt;
  /* the cinematic Home: its billboard (the Top picks in feat[]), the button in focus on it, its picture crossfading */
  int bill, cine, billBtn;
  int actionFocus; /* 0 the poster, 1..4 the rich details' Play, Trailer, Library and Watched controls */
  unsigned recsVer;
  double tabReadyAt;
  int fy; /* Shows / Movies built from their For You page (else Cinemeta rows) */
  Tween topY;
  char billCur[512], billPrev[512];
  double billSwitch;
} Board;
enum { HP_IDLE, HP_GATHER, HP_LATER_WAIT, HP_LATER_OUT };
#define NBOARDS 6 /* (a catalog answer's token keeps the board in 3 bits: 8 at most) */
#define B_CATALOGUE 4
#define B_ANIME 5
#if SB_PRECISE_POINTER_NAV
static int clickedHomeRow = -1, clickedHomeCol;
#endif
static Board
    boards[NBOARDS]; /* Home, Shows (the phones' Discover), a collection tile's page, Movies, Catalogue, Anime */
/* the board SCR_DISC shows: Shows 1, Movies 3, Catalogue 4, Anime 5 (each tab keeps its own rows: switching never
 * rebuilds) */
static int discBoard = 1;
static const ColFolder *colFolder;
static double colAt;
static Board *cur(void) {
  return SCR == SCR_HOME ? &boards[0] : SCR == SCR_DISC ? &boards[discBoard] : SCR == SCR_COL ? &boards[2] : NULL;
}
/* laid out as Home (the billboard, the cinematic rows): Home, and the Shows / Movies tabs in the cinematic layout; the
   other Discover board (phones, the classic layout) keeps its own spotlight */
static int lay0(const Board *b) {
  return b->kind == 0 || (b->kind == 1 && b->cine);
}
static int spot1(const Board *b) {
  return b->kind == 1 && !b->cine && b->dtype != 3; /* (the Catalogue has no spotlight, in either layout) */
}
static int spotk(const Board *b) {
  return spot1(b) || (b->bill && b->cine);
} /* a spotlight: Discover's, or the billboard */
static int spotOn(Board *b) {
  return spotk(b) && b->featOn;
} /* the spotlight has the focus (its titles may still be on the way) */
static int focusOn(Board *b) {
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    return 0;
#endif
  return cur() == b && !topNav.active && !spotOn(b) && !b->errOn;
}
/* the fast-scroll test: where Home's focus is (rank among the shown rows; -2 top bar, -1 billboard), the shown rows */
const void *board_focus_row(char *title, size_t cap) { /* the fast-scroll test: the focused row and its title */
  Board *b = &boards[0];
  if (SCR != SCR_HOME || b->rowIdx < 0 || b->rowIdx >= b->n)
    return NULL;
  if (title && cap)
    snprintf(title, cap, "%s", b->rows[b->rowIdx].title);
  return &b->rows[b->rowIdx];
}
int board_focus_pos(int *row, int *col, int *nrows) {
  Board *b = &boards[0];
  int n = 0, rk = -1;
  for (int i = 0; i < b->n; i++)
    if (!b->rows[i].hidden && !b->rows[i].closing) {
      if (i == b->rowIdx)
        rk = n;
      n++;
    }
  *row = SCR != SCR_HOME ? -3 : topNav.active ? -2 : spotOn(b) ? -1 : rk;
  *col = b->rowIdx >= 0 && b->rowIdx < b->n ? b->rows[b->rowIdx].col : 0;
  *nrows = n;
  return SCR == SCR_HOME;
}
static float card_w(const Row *r) {
  return r->wide ? RW_W : RC_W;
}
static float card_h(const Row *r) {
  return r->wide ? RW_H : RC_H;
}
static float row_h(const Row *r) {
  return (18 + text_line_height(31) + 26 + card_h(r) + 34 + r->extra) * (r->closing ? r->hk : 1);
} /* (a row closing: its height goes as the ones under it move up) */
static float step_of(const Row *r) {
  return card_w(r) + RGAP + (r->rank ? RANK_W : 0);
}
/* a row that pages ends, at SEEALL_AT titles at most, in a See All card (one place past its items: no Item, so the
   hero, the details and the hold menu never see it); the whole catalog is on the grid it opens */
#define SEEALL_AT 60
#define CARD_OPEN_AFTER 3.0f
#define CINE_OPEN_MIN 0.12f /* the cinematic card at its quickest: the row has settled under a held arrow */
/* the cinematic card's rest before it opens (Settings > For You > Card opens after), read again only when a setting
 * changes */
static float cine_open_after(void) {
  static unsigned ser;
  static float v = 0.25f;
  if (store_serial() != ser) {
    ser = store_serial();
    v = (float)atof(store_get("cardDelay", "250")) / 1000.0f;
    if (v < CINE_OPEN_MIN)
      v = CINE_OPEN_MIN;
    if (v > 3)
      v = 3;
  }
  return v;
}
#define CARD_OPEN_W 800.0f /* 16:9 at a poster's height */
/* Settings > Appearance > Poster cards: "wide" cuts a poster card from the title's wide picture (the look
   since 2.1.10); anything else, and the default, draws the addon's own poster and cuts the wide picture only for a
   title without one. Read again only when a setting changes. The one place that decides the default. */
static int poster_cards_crop(void) {
  static unsigned ser = ~0u;
  static int v;
  if (store_serial() != ser) {
    ser = store_serial();
    v = !strcmp(store_get("posterCards", "original"), "wide");
  }
  return v;
}
#define WIDE_SM_W 320
#define WIDE_SM_H 180
static int row_n(const Row *r) {
  return r->recsIdx >= 0 ? r->nrec : r->items.n;
} /* (a For You row far away has no items loaded: its count is known all the same) */
static int see_all(const Row *r) {
  return r->hasDef && r->def.skip && r->items.n > 0 && !r->more;
}
static int col_last(const Row *r) {
  return r->ntiles ? r->ntiles - 1 : r->items.n - 1 + see_all(r);
}
static const ColFolder *tile_cur(const Board *b) {
  if (b->rowIdx < 0 || b->rowIdx >= b->n)
    return NULL;
  const Row *r = &b->rows[b->rowIdx];
  return r->ntiles && r->col < r->ntiles ? &r->tiles[r->col] : NULL;
}
static void see_all_open(const Row *r) {
  CatParams p;
  memset(&p, 0, sizeof p);
  p.def = r->def;
  snprintf(p.title, sizeof p.title, "%s", T(r->title));
  app_go(SCR_CAT, &p, 0);
}
static const Item *focused_of(Board *b) {
  if (spotOn(b) && b->nfeat)
    return &b->feat[b->featIdx % b->nfeat];
  if (b->rowIdx < 0 || b->rowIdx >= b->n)
    return NULL;
  Row *r = &b->rows[b->rowIdx];
  return r->col < r->items.n ? &r->items.items[r->col] : NULL;
}
const Item *board_next_item(void) {
  Board *b = cur();
  if (!b || topNav.active)
    return NULL;
  if (spotOn(b))
    return lay0(b) && b->nfeat > 1 ? &b->feat[(b->featIdx + 1) % b->nfeat]
                                   : NULL; /* (the billboard's next title: its link ready before it turns) */
  if (b->rowIdx >= b->n)
    return NULL;
  Row *r = &b->rows[b->rowIdx];
  return r->col + 1 < r->items.n ? &r->items.items[r->col + 1] : NULL;
}
float board_open_wait(void) {
  Board *b = cur();
  return b && b->cine && focusOn(b) ? cine_open_after() - CINE_OPEN_MIN : 0;
} /* (the clip in the card waits as long as it does) */
int board_rows_docked(void) {
  Board *b = cur();
#if SB_PRECISE_POINTER_NAV
  if (b && b->pointerBrowse)
    return b->pointerBase + b->hostY.v < CINE_TOP + 30;
#endif
  return b && focusOn(b) && (lay0(b) || b->rowIdx > 0);
} /* the rows have scrolled up under the top bar */
int board_on_billboard(void) {
  Board *b = cur();
#if SB_PRECISE_POINTER_NAV
  if (b && b->pointerBrowse)
    return 0;
#endif
  return b && !topNav.active && spotOn(b) && b->cine && b->bill;
}
int board_near_items(const Item **out, int max) {
  Board *b = cur();
  int n = 0;
  if (!b || topNav.active)
    return 0;
#define NEAR_ADD(rw, i)                             \
  do {                                              \
    if ((i) >= 0 && (i) < (rw)->items.n && n < max) \
      out[n++] = &(rw)->items.items[i];             \
  } while (0)
  if (spotOn(b)) {
    for (int k = 1; k <= 2 && lay0(b) && k < b->nfeat; k++)
      if (n < max)
        out[n++] = &b->feat[(b->featIdx + k) % b->nfeat];
    if (b->n)
      for (int i = 0; i < 4; i++)
        NEAR_ADD(&b->rows[0], i);
    return n;
  }
  if (b->rowIdx < 0 || b->rowIdx >= b->n)
    return 0;
  {
    const Row *r = &b->rows[b->rowIdx];
    for (int d = 1; d <= 5; d++)
      NEAR_ADD(r, r->col + d);
    NEAR_ADD(r, r->col - 1);
  }
  for (int dr = -1; dr <= 1; dr += 2) {
    int ri = b->rowIdx + dr;
    if (ri < 0 || ri >= b->n)
      continue;
    const Row *q = &b->rows[ri];
    NEAR_ADD(q, q->col);
    NEAR_ADD(q, q->col + 1);
  }
  return n;
}
int board_spot_up(void) {
  Board *b = cur();
  return b && b->featOn && !topNav.active && !(b->cine && b->bill);
} /* (a spotlight with no place for a video; the cinematic billboard has one) */

/* ---- rows ---- */
static void prep_free(Row *r) {
  free(r->cp);
  free(r->cpSt);
  r->cp = NULL;
  r->cpSt = NULL;
  r->ncp = 0;
  for (int k = 0; k < 3; k++) {
    r->pf[k][0] = r->pf[k][1] = -1;
    r->pfWait[k] = 0;
    r->pfAt[k] = 0;
  }
  r->pfOpen = 0;
}
static void row_clear(Row *r) {
  itemlist_clear(&r->items);
  prep_free(r);
}
/* the name at a card's foot: a row that asks for it, or an AniList cover in an Anime row (no logo to carry the name) */
static int row_label(const Row *r, const Item *it) {
  return r->label || (!r->poster && r->alIdx1 && !strncmp(it->id, "anilist:", 8));
}
static Row *row_add(Board *b, const char *title, int wide, int label) {
  if (b->n >= MAXROWS)
    return NULL;
  Row *r = &b->rows[b->n++];
  row_clear(r);
  memset(r, 0, sizeof *r);
  prep_free(r);
  snprintf(r->title, sizeof r->title, "%s", title);
  r->wide = wide;
  r->label = label;
  r->hidden = 1;
  r->closing = 0;
  r->hk = 1;
  r->recsIdx = -1;
  r->recsPg = 0;
  r->popCol = -1;
  tween_set(&r->off, 0);
  tween_set(&r->pos, 0);
  tween_set(&r->a, 1);
  return r;
}
/* as on Netflix: the focused card keeps its place at the row's start and the row slides under it, one card a press,
   all the way to its last card. A pointer's hover moves no row: the card opens where it is (a hovered card would
   otherwise slide away from under the pointer, and the next one under it would take the focus, and so on) */
static void slide_row_k(Row *r, int force) {
  float off = r->col > 0 ? r->col * step_of(r) : 0;
  if (force || !app_ptr_hold()) {
    tween_to(&r->off, off, 0.18f, EASE_ROW);
    tween_to(&r->pos, r->col > 0 ? (float)r->col : 0, 0.18f, EASE_ROW);
  }
  if (r->popCol != r->col) {
    r->popCol = r->col;
    focus_pop(&r->pop);
  } /* the floating copy pops on every move */
}
static void slide_row(Row *r) {
  slide_row_k(r, 0);
}
static Row *board_cw_find(Board *b) {
  for (int i = 0; i < b->n; i++)
    if (b->rows[i].isCw)
      return &b->rows[i];
  return NULL;
}
static void board_cw_fill(Board *b, Row *r, int kind) {
  ItemList cw;
  int noAnime = b->kind != 0 && kind != LIB_CW_ANIME && app_anime_on();
  b->cwStale = 0; /* a lookup may schedule another pass */
  lib_cw_items_k(&cw, kind | (noAnime ? LIB_CW_NO_ANIME : 0));
  int col = cw.n && r->items.n && !strcmp(cw.items[0].id, r->items.items[0].id) ? r->col : 0;
  row_clear(r);
  r->isCw = 1;
  r->items = cw;
  r->hidden = !cw.n;
  r->closing = 0;
  r->col = col < cw.n ? col : cw.n ? cw.n - 1 : 0;
  tween_set(&r->off, r->col * step_of(r));
  tween_set(&r->pos, (float)r->col);
}
static void board_cw_refresh(Board *b) {
  Row *r = board_cw_find(b);
  if (!r) {
    b->cwStale = 0;
    return;
  }
  int kind = b->kind == 0 ? LIB_CW_ALL : b->dtype == 4 ? LIB_CW_ANIME : b->dtype == 1 ? LIB_CW_SERIES : LIB_CW_MOVIES;
  board_cw_fill(b, r, kind);
}
static void board_cw_row_kind(Board *b, int kind) {
  /* Reserve the row so it can appear later without moving rows that have requests in flight. */
  Row *r = row_add(b, "Continue Watching", 1, 0);
  if (r)
    board_cw_fill(b, r, kind);
}
static void board_cw_row(Board *b) {
  board_cw_row_kind(b, LIB_CW_ALL);
}
/* My List of one kind (library titles of it not removed, newest first), the library walk is local; used by the For You
   pages of Shows / Movies */
/* Shows / Movies: Continue Watching of one kind (LIB_CW_SERIES or LIB_CW_MOVIES), every title in progress, no count
   limit (the library only; 0 requests); the anime tab, when on, takes its own out */
static double mtime_ms(const cJSON *v) {
  if (cJSON_IsNumber(v))
    return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) {
    struct tm tm;
    int ms = 0;
    memset(&tm, 0, sizeof tm);
    if (sscanf(v->valuestring, "%d-%d-%dT%d:%d:%d.%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
               &tm.tm_sec, &ms) >= 6) {
      tm.tm_year -= 1900;
      tm.tm_mon -= 1;
      return (double)timegm(&tm) * 1000 + ms;
    }
  }
  return 0;
}
typedef struct {
  const cJSON *it;
  double at;
} CwPick;
static int cw_cmp(const void *a, const void *b) {
  double x = ((const CwPick *)a)->at, y = ((const CwPick *)b)->at;
  return x < y ? 1 : x > y ? -1 : 0;
}
/* a catalog answer finds its row through a packed token (board, row, generation): nothing to free */
static void *tok(Board *b, int row) {
  return (void *)(uintptr_t)(((uintptr_t)(b - boards) << 28) | ((uintptr_t)(b->gen & 0x3fffff) << 6) | (uintptr_t)row);
}
static void col_search(Board *b);
static void home_ask(Board *b, int anchor);
static void feat_arm(Board *b);
static int colPend, colSearched;
static void on_catalog(ItemList *l, int cached, void *ud) {
  (void)cached;
  uintptr_t t = (uintptr_t)ud;
  Board *b = &boards[(t >> 28) & 7];
  int row = t & 63;
  unsigned gen = (t >> 6) & 0x3fffff;
  if ((b->gen & 0x3fffff) != gen || row >= b->n) {
    itemlist_free(l);
    return;
  }
  Row *r = &b->rows[row];
  row_clear(r);
  r->items = *l;
  free(l);
  r->locAt = 0;
  r->skipAt = r->items.total > r->items.n ? r->items.total : r->items.n;
  r->more = r->hasDef && r->def.skip && r->items.n > 0;
  r->paging = 0;
  r->resolved = 1;
#if SB_PRECISE_POINTER_NAV
  int wasHidden = r->hidden;
#endif
  r->hidden = r->items.n == 0;
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse && row < b->winRow && wasHidden != r->hidden)
    tween_set(&b->hostY, b->hostY.v + (r->hidden ? row_h(r) : -row_h(r)));
#endif
  if (r->col >= r->items.n)
    r->col = r->items.n ? r->items.n - 1 : 0;
  if (b->kind == 2 && !r->hidden && b->rows[b->rowIdx].hidden)
    b->rowIdx = row; /* (a tile's page: the focus waits on the first row that came) */
  if (b->kind == 2 && !r->answered) {
    r->answered = 1;
    if (--colPend <= 0) {
      int any = 0;
      for (int i = 0; i < b->n && !any; i++)
        any = !b->rows[i].hidden;
      if (!any)
        col_search(b);
    }
  }
  if (cur() == b) {
    slide_row(r);
    b->heroPending = b->heroPending || (b->rowIdx == row);
    if (b->rowIdx == row && !b->heroPending) {
      b->heroAt = app_now();
      b->heroPending = 1;
    }
  }
  if (b->kind == 0 && b->winRow >= 0)
    home_ask(b, b->winRow); /* (a row came back empty: the rows past it are asked in its place) */
}
static int first_visible_row(Board *b, int from, int dir);
/* every row of a tile's page came back empty, or none could be made (its addon is not installed, its lists are gone):
   what the installed addons find under the tile's name, instead of an empty page. Once per page */
static void col_search(Board *b) {
  if (colSearched || !colFolder)
    return;
  colSearched = 1;
  static CatalogDef x[8];
  int n = sb_search_defs(colFolder->title, x, 8);
  for (int i = 0; i < n; i++) {
    char ti[96];
    snprintf(ti, sizeof ti, "%s Â· %s", colFolder->title,
             !strcmp(x[i].type, "movie")    ? T("Movies")
             : !strcmp(x[i].type, "series") ? T("Series")
                                            : x[i].title);
    Row *r = row_add(b, ti, 0, 0);
    if (!r)
      break;
    r->def = x[i];
    r->hasDef = 1;
    colPend++;
    sb_catalog_url(x[i].url, x[i].type, 60, on_catalog, tok(b, (int)(r - b->rows)));
  }
}
/* a tile's page: a row per source of the tile, then the catalogs of any installed addon that carry its name */
static void col_rows(Board *b, const ColFolder *f) {
  for (int i = 0; i < b->n; i++)
    row_clear(&b->rows[i]);
  b->n = 0;
  b->gen++;
  b->rowIdx = 0;
  colAt = app_now();
  colPend = 0;
  colSearched = 0;
  if (!f)
    return;
  static CatalogDef x[MAXROWS];
  int nx = 0;
  for (int s = 0; s < f->nsrc && nx < MAXROWS; s++) {
    const ColSource *c = &f->src[s];
    const char *ty = c->type;
    char ti[96], lb[24];
    snprintf(lb, sizeof lb, "%s",
             !strcmp(ty, "movie") || !strcmp(ty, "movies") ? T("Movies")
             : !strcmp(ty, "series")                       ? T("Series")
                                                           : ty);
    if (lb[0] >= 'a' && lb[0] <= 'z')
      lb[0] = (char)(lb[0] - 32);
    int same = 1;
    snprintf(ti, sizeof ti, "%s · %s", f->title, lb);
    for (int k = 0; k < nx; k++)
      if (!strncmp(x[k].title, ti, strlen(ti)))
        same++;
    if (same > 1) {
      char t2[96];
      snprintf(t2, sizeof t2, "%.86s %d", ti, same);
      snprintf(ti, sizeof ti, "%s", t2);
    }
    if (sb_source_def(c->addonId, c->base, ty, c->catalog, c->genre, ti, &x[nx]))
      nx++;
  }
  CatalogDef named[12];
  int nn = sb_name_defs(f->title, named, 12);
  for (int i = 0; i < nn && nx < MAXROWS; i++) {
    int dup = 0;
    for (int k = 0; k < nx && !dup; k++)
      dup = !strcmp(x[k].path, named[i].path);
    if (!dup)
      x[nx++] = named[i];
  }
  colPend = nx;
  for (int i = 0; i < nx; i++) {
    Row *r = row_add(b, x[i].title, 0, 0);
    if (!r)
      break;
    r->def = x[i];
    r->hasDef = 1;
    sb_catalog_url(x[i].url, x[i].type, 60, on_catalog, tok(b, (int)(r - b->rows)));
  }
  if (!nx)
    col_search(b);
}
/* Home's head: What to watch next (its whole first page kept, so its paging leaves no gap) */
static void pinned_rows(Board *b) {
  {
    CatalogDef x[4];
    int n = sb_pinned_defs(x, 4);
    for (int i = 0; i < n; i++) {
      Row *r = row_add(b, x[i].title, 0, 0);
      if (!r)
        return;
      r->def = x[i];
      r->hasDef = 1;
      r->asked = 1; /* (asked here, whole: Home's window must not ask it again) */
      sb_catalog_url(x[i].url, x[i].type, 60, on_catalog, tok(b, (int)(r - b->rows)));
    }
  }
}
/* Discover's head, under its spotlight: the collections, the pinned first */
static void col_disc_rows(Board *b) {
  const ColSet *s = colstore();
  for (int pass = 1; pass >= 0; pass--)
    for (int i = 0; i < s->n; i++) {
      const Collection *c = &s->c[i];
      if (!c->pinTop != !pass || !c->nfolders)
        continue;
      Row *r = row_add(b, c->title, c->folders[0].shape == COL_LANDSCAPE, 0);
      if (!r)
        return;
      r->tiles = c->folders;
      r->ntiles = c->nfolders;
      r->hidden = 0;
    }
}
/* a For You page's rows (recs.c): only their titles and counts here; the cards are loaded near the focus (rows_window).
   pg 0 is Home's page, RECS_PG_SHOWS / RECS_PG_MOVIES the tabs' */
static void recs_page_rows(Board *b, int pg) {
  char t[160];
  int rk, cnt;
  for (int i = 0, n = recs_rows_k(pg); i < n; i++) {
    if (!recs_row_info_k(pg, i, t, sizeof t, &rk, &cnt) || cnt <= 0)
      continue;
    Row *r = row_add(b, t, 0, 0);
    if (!r)
      break;
    r->hidden = 0;
    r->rank = rk;
    r->recsPg = pg;
    r->recsIdx = i;
    r->nrec = cnt;
  }
}
static void home_recs_rows(Board *b) {
  recs_page_rows(b, 0);
}
#define MYLIST_MIN 8
#define MYLIST_MAX 40
/* "My List: series|films": the library's titles of the kind, newest first; local, 0 requests; none under 8 */
static void my_list_row(Board *b, int series, int anime) {
  cJSON *lib = lib_all();
  const cJSON *it;
  int cnt = cJSON_GetArraySize(lib), n = 0;
  CwPick *pk = cnt > 0 ? malloc(sizeof(CwPick) * (size_t)cnt) : NULL;
  if (!pk)
    return;
  cJSON_ArrayForEach(it, lib) {
    const char *ty = js_str(it, "type", "");
    if (strcmp(ty, series ? "series" : "movie") || js_bool(it, "removed", 0) || js_bool(it, "temp", 0) ||
        !js_str(it, "name", "")[0])
      continue;
    if (anime && lib_item_is_anime(it))
      continue;
    pk[n].it = it;
    pk[n++].at = mtime_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime"));
  }
  if (n >= MYLIST_MIN) {
    qsort(pk, (size_t)n, sizeof pk[0], cw_cmp);
    if (n > MYLIST_MAX)
      n = MYLIST_MAX;
    ItemList l = { calloc((size_t)n, sizeof(Item)), 0, 0 };
    for (int i = 0; i < n && l.items; i++) {
      Item *o = &l.items[l.n++];
      const cJSON *e = pk[i].it;
      snprintf(o->id, sizeof o->id, "%s", js_str(e, "_id", ""));
      snprintf(o->type, sizeof o->type, "%s", js_str(e, "type", "movie"));
      snprintf(o->name, sizeof o->name, "%s", js_str(e, "name", ""));
      snprintf(o->poster, sizeof o->poster, "%s", js_str(e, "poster", ""));
      snprintf(o->background, sizeof o->background, "%s", js_str(e, "background", ""));
      snprintf(o->logo, sizeof o->logo, "%s", js_str(e, "logo", ""));
      snprintf(o->videoId, sizeof o->videoId, "%s", o->id);
    }
    Row *r = l.n >= MYLIST_MIN ? row_add(b, series ? T("My List: series") : T("My List: films"), 0, 0) : NULL;
    if (r) {
      r->items = l;
      r->hidden = 0;
    } else
      itemlist_clear(&l);
  }
  free(pk);
}
static void watch_again_row(Board *b, int noAnime, int slot) {
  ItemList items;
  if (lib_watch_again_items(&items, noAnime, RECS_PAGE_CARDS) < 8) {
    itemlist_clear(&items);
    return;
  }
  Row *r = row_add(b, T("Watch again"), 0, 0);
  if (!r) {
    itemlist_clear(&items);
    return;
  }
  r->items = items;
  r->hidden = 0;
  /* Slot 12 on the full page, ahead of My List even when there are fewer rows. */
  if (slot < b->n - 1) {
    Row watch = *r;
    memmove(b->rows + slot + 1, b->rows + slot, (size_t)(b->n - 1 - slot) * sizeof *r);
    b->rows[slot] = watch;
  }
}
/* Shows / Movies with For You: the kind's page rows and local library rows. */
static void kind_recs_rows(Board *b, int pg) {
  int first = b->n;
  recs_page_rows(b, pg);
  if (b->n <= first)
    return;
  int before = b->n;
  int anime = app_anime_on();
  my_list_row(b, pg == RECS_PG_SHOWS, anime);
  if (b->n > before) { /* the new row sits last: it steps in front of the page's last row */
    Row t = b->rows[b->n - 1];
    b->rows[b->n - 1] = b->rows[b->n - 2];
    b->rows[b->n - 2] = t;
  }
  if (pg == RECS_PG_MOVIES) {
    int slot = b->n > before ? before - 1 : before;
    watch_again_row(b, anime, slot < 11 ? slot : 11);
  }
}
/* the window: a For You row holds its cards only within WIN_LOAD rows of the focus and lets them go beyond WIN_DROP
   (the gap stops thrashing); run when the focused row changes and after a rebuild, not every frame (a load is a memcpy
   of 20 Items) */
#define WIN_LOAD 3
#define WIN_DROP 6
static void row_load(Row *r) {
  if (r->recsIdx < 0 || r->items.n)
    return;
  recs_row_items_k(r->recsPg, r->recsIdx, &r->items);
  r->nrec = r->items.n;
  if (r->col >= r->items.n)
    r->col = r->items.n ? r->items.n - 1 : 0;
}
#define KIND_ASK 4 /* Shows / Movies: a row asks its catalogue within this many rows of the focus (6 at entry) */
/* A row can be loaded again without rebuilding Home. Discard replies for an earlier load of that row. */
static void *home_request(Row *r, int ri) {
  static uintptr_t sequence;
  r->homeRequest = (++sequence << 6) | (unsigned)ri;
  return (void *)r->homeRequest;
}
static void *home_reply(void *ud) {
  Board *b = &boards[0];
  unsigned ri = (uintptr_t)ud & 63;
  return ri < (unsigned)b->n && b->rows[ri].lazyHome && b->rows[ri].homeRequest == (uintptr_t)ud ? tok(b, ri) : NULL;
}
static void on_home_catalog(ItemList *l, int cached, void *ud) {
  void *reply = home_reply(ud);
  if (reply)
    on_catalog(l, cached, reply);
  else
    itemlist_free(l);
}
static void ani_ask(Board *b, int ri);
static int ani_patch(Item *it);
static void kind_ask(Board *b, int ri) {
  Row *r = &b->rows[ri];
  if (r->alIdx1) {
    ani_ask(b, ri);
    return;
  }
  if (!r->hasDef || r->asked)
    return;
  r->asked = 1;
  int n = b->kind == 0 ? 16 : 20; /* (Home's rows keep the 16 cards they had when every row was asked at once) */
  void (*cb)(ItemList *, int, void *) = r->lazyHome ? on_home_catalog : on_catalog;
  void *ud = r->lazyHome ? home_request(r, ri) : tok(b, ri);
  if (r->def.noAnime)
    sb_catalog_url_no_anime(r->def.url, r->def.type, n, cb, ud);
  else
    sb_catalog_url(r->def.url, r->def.type, n, cb, ud);
}
/* Home's catalogue rows near the anchor: KIND_ASK rows each way that are asked or on screen. A row that came back empty
   is hidden and takes no place in the count, so it cannot strand the populated rows behind it */
static void home_ask(Board *b, int anchor) {
  static int filling;
  if (form_touch() || filling)
    return;
  filling = 1;
  if (anchor >= b->n)
    anchor = b->n - 1;
  if (anchor < 0)
    anchor = 0;
  for (int dir = -1; dir <= 1; dir += 2) {
    int left = dir > 0 ? KIND_ASK + 1 : KIND_ASK;
    for (int i = dir > 0 ? anchor : anchor - 1; i >= 0 && i < b->n && left > 0; i += dir) {
      Row *r = &b->rows[i];
      if (r->resolved && r->hidden)
        continue;
      if (r->lazyHome)
        kind_ask(b, i);
      if (!r->resolved || !r->hidden)
        left--;
    }
  }
  filling = 0;
}
static int kindb(const Board *b) {
  return b->kind == 1 && (b->dtype == 1 || b->dtype == 2 || b->dtype == 4);
}
/* Shows / Movies with For You on, a TMDB key and the kind's page built: its rows come from that page */
static int fy_ok(const Board *b) {
  return (b->dtype == 1 || b->dtype == 2) && recs_on() && tmdb_has_key() &&
         recs_page_ready(b->dtype == 1 ? RECS_PG_SHOWS : RECS_PG_MOVIES);
}
static unsigned kindsAsk; /* bumped when Home's catalogues changed: the Shows / Movies rows leave out Home's */
void board_kinds_stale(void) {
  kindsAsk++;
}
/* a Shows / Movies board whose page has changed (or just become ready) since it was built */
static int kind_stale(const Board *b) {
  return kindb(b) && (b->libVer != lib_version() || (b->recsVer != recs_version() && (b->fy || fy_ok(b))) ||
                      (b->animeLibVer != lib_anime_version() && app_anime_on()) ||
                      ((b->dtype == 1 || b->dtype == 2) && b->kindsSeen != kindsAsk));
}
static void rows_window(Board *b) {
  int anchor = b->rowIdx;
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    anchor = b->winRow;
#endif
  b->winRow = anchor;
  if (kindb(b)) { /* (Cinemeta rows already loaded stay: freed ones could not come back without the network) */
    for (int i = 0; i < b->n; i++) {
      Row *r = &b->rows[i];
      int d = abs(i - anchor);
      if (d <= KIND_ASK)
        kind_ask(b, i);
      if (r->recsIdx < 0)
        continue;
      if (d <= WIN_LOAD)
        row_load(r);
      else if (d > WIN_DROP && r->items.n) {
        itemlist_clear(&r->items);
        prep_free(r);
      }
    }
    return;
  }
  if (b->kind != 0)
    return;
  home_ask(b, anchor);
  static int limited = -1;
  if (limited < 0 && !form_touch()) {
    int mem = plat_mem_total_mb();
    limited = mem > 0 && mem <= 2048;
  }
  if (limited > 0 && anchor >= 0 && anchor < b->n) {
    for (int dir = -1; dir <= 1; dir += 2) {
      int distance = 0;
      for (int i = anchor + dir; i >= 0 && i < b->n; i += dir) {
        Row *r = &b->rows[i];
        if (r->resolved && r->hidden)
          continue;
        if (++distance <= KIND_ASK + 2 || !r->lazyHome || !r->asked || !r->resolved || r->paging)
          continue;
        row_clear(r);
        r->homeRequest = 0;
        r->asked = r->resolved = r->more = 0;
        r->skipAt = 0;
        r->pageAt = 0;
      }
    }
  }
  for (int i = 0; i < b->n; i++) {
    Row *r = &b->rows[i];
    int d = abs(i - anchor);
    if (r->recsIdx < 0)
      continue;
    if (d <= WIN_LOAD)
      row_load(r);
    else if (d > WIN_DROP && r->items.n) {
      itemlist_clear(&r->items);
      prep_free(r);
    }
  }
}
/* the billboard's titles: the Top picks (none: no billboard, Home as before) */
static void bill_fill(Board *b, int first, int pg) {
  ItemList l;
  int n = recs_billboard_k(pg, &l);
  if (pg && n <= 0) { /* a tab's page with no billboard: the Cinemeta spotlight stays */
    itemlist_clear(&l);
    return;
  }
  b->nfeat = 0;
  for (int i = 0; i < n && b->nfeat < NFEAT; i++)
    b->feat[b->nfeat++] = l.items[i];
  itemlist_clear(&l);
  b->recsVer = recs_version();
  b->bill = b->nfeat > 0;
  if (!b->bill) {
    b->featOn = 0;
    return;
  }
  if (b->featIdx >= b->nfeat)
    b->featIdx = 0;
  for (int i = 0; i < NFEAT; i++)
    tween_set(&b->dotW[i], i == b->featIdx ? 34 : 10);
  /* Only the first build may choose the initial focus. A later refresh must not
     steal focus from a row the user is already browsing. */
  if (first && b->cine)
    b->featOn = 1;
}
/* ---- the Anime tab (dtype 4): the rows are planned by core/anime_page.c from AniList and the taste; this is only the
   board's side: Continue Watching of anime, the rows made and asked near the focus, the lists cleaned as they come ----
 */
static AnimeRow aniPlan[MAXROWS];
static int aniMode;
static unsigned aniSig, aniMetaV;
static double aniT0, aniPlanAt, aniAskAt, aniLogAt;
static int aniReq0 = -1;
static const char *const ANI_MODE[] = { "foryou", "popular", "kitsu" };
static unsigned aniMapV;
static unsigned char aniDirty[MAXROWS]; /* rows the map has news for (done once the focus is off them) */
static unsigned aniFeatTodo; /* the billboard's titles the same */
static int ani_same(const Item *a, const Item *b) {
  return !strcmp(a->id, b->id) || (a->name[0] && !strcasecmp(a->name, b->name));
}
/* the items of l that o also has, taken out of l */
static int ani_take_out(ItemList *l, const ItemList *o) {
  int old = l->n;
  int k = 0;
  for (int i = 0; i < l->n; i++) {
    int dup = 0;
    for (int j = 0; j < o->n && !dup; j++)
      dup = ani_same(&l->items[i], &o->items[j]);
    if (!dup)
      l->items[k++] = l->items[i];
  }
  l->n = k;
  return old != k;
}
/* Keep the first discovery rows distinct. Continue Watching and My List reflect the library as-is. */
static void on_anime(ItemList *l, int cached, void *ud) {
  uintptr_t t = (uintptr_t)ud;
  Board *b = &boards[(t >> 28) & 7];
  int row = t & 63;
  if ((b->gen & 0x3fffff) == ((t >> 6) & 0x3fffff) && row < b->n) {
    Row *r = &b->rows[row];
    if (aniPlan[r->alIdx1 - 1].src != AS_LIST && row < 6) {
      for (int j = 0; j < 6 && j < b->n; j++) {
        Row *o = &b->rows[j];
        if (j == row || !o->items.n || !o->alIdx1 || aniPlan[o->alIdx1 - 1].src == AS_LIST)
          continue;
        if (j < row)
          ani_take_out(l, &o->items);
        else if (j != b->rowIdx && ani_take_out(&o->items, l)) {
          prep_free(o);
          o->hidden = !o->items.n;
          if (o->col >= o->items.n)
            o->col = o->items.n ? o->items.n - 1 : 0;
        }
      }
    }
  }
  on_catalog(l, cached, ud);
}
static void ani_ask(Board *b, int ri) {
  Row *r = &b->rows[ri];
  if (!r->alIdx1 || r->asked)
    return;
  r->asked = 1;
  anime_page_ask(&aniPlan[r->alIdx1 - 1], on_anime, tok(b, ri));
}
static void ani_rows(Board *b) {
  int mem = plat_mem_total_mb(), cap = mem > 0 && mem <= 1200 ? 14 : 24;
  anime_page_open();
  aniT0 = app_now();
  if (aniReq0 < 0)
    aniReq0 = anilist_request_count(); /* (counted from the first time the tab is opened) */
  aniLogAt = aniT0 + 9;
  board_cw_row_kind(b, LIB_CW_ANIME);
  int previousMode = aniMode, n = anime_page_plan(aniPlan, cap - b->n, &aniMode);
  if (aniMode != previousMode) {
    b->nfeat = b->featLoad = b->bill = b->featIdx = 0;
  }
  aniSig = anime_page_sig();
  memset(aniDirty, 0, sizeof aniDirty);
  for (int i = 0; i < n; i++) {
    Row *r = row_add(b, aniPlan[i].title, 0, 0);
    if (!r)
      break;
    int ri = (int)(r - b->rows);
    r->poster =
        aniPlan[i].src == AS_KITSU; /* (AniList rows are drawn as Shows rows; only the Kitsu fallback has covers) */
    if (aniPlan[i].src == AS_KITSU) {
      if (!anime_page_def(&aniPlan[i], &r->def))
        continue; /* (the addon is not in yet: this row stays hidden) */
      r->hasDef = 1;
    } else
      r->alIdx1 = i + 1;
    if (ri < 6)
      kind_ask(b, ri);
  }
}
static double catAt; /* when the Catalogue last built: an empty page says so a moment after */
#define CATDEFS 60 /* the Catalogue: every installed catalogue of every addon, as many as fit the board's rows */
#define HOME_CATS CATDEFS /* a TV's Home: every installed catalogue, as many as the board's rows hold */
/* Catalogue filters: the Type (all, movies, series), the Catalogue (one of the installed add-ons' catalogues for that type)
   and its Genre (the options its manifest gives the "genre" property: a year, a country ... where the provider uses it
   so). Nothing picked: every compatible catalogue as a row, as the tab shows them without filters; a catalogue picked:
   that one as a row, asked with the genre. */
#define CAT_FILTER_MAX 160
#define CAT_GENRE_MAX 256
typedef struct {
  const cJSON *addon, *cat; /* (index zero: all the catalogues, none picked) */
  int ai, ci;               /* their places among the add-ons, and among that add-on's catalogues (the row's key) */
  char title[128];
} CatFilterChoice;
static CatFilterChoice catFilterChoices[CAT_FILTER_MAX];
static char catGenreText[CAT_GENRE_MAX][48];
static char catGenreKey[CAT_GENRE_MAX][48]; /* what a genre is known by whatever its language (see CAT_GENRES) */
static const char *catGenres[CAT_GENRE_MAX]; /* the picked catalogue's genre options; NULL first: none (an optional one) */
/* the filters of each tab that has them: 0 the Catalogue, 1 Series, 2 Movies (their Type is the tab's own) */
typedef struct {
  int type, choice, genre;
} CatFilterSt;
static CatFilterSt catSt[3];
static int catTabIdx;       /* the tab the state below speaks of: the one on screen, or the one a build is for */
static int catChoicesTab = -1; /* the tab the choices and genres below were made for (-1: to make again) */
#define catFilterType catSt[catTabIdx].type
#define catFilterChoice catSt[catTabIdx].choice
#define catFilterGenre catSt[catTabIdx].genre
static int catFilterN, catFilterFocus = -1; /* focus: 0 Type, 1 Catalogue, 2 Genre */
static int catGenreN, catGenreYear;         /* (a "genre" of only years is a Year) */
static int catGenrePending, catGenreScroll; /* panel cursor: browsing options never applies them */
static int catPanelOpen;
static double catPanelAt;
static int catFilterFirstRow = -1;
/* 0 no filters, 1 the bar above the first row, 2 the panel that opens from the left edge */
static int cat_tab_of(const Board *b) { /* 0 Catalogue, 1 Series, 2 Movies, -1 a board without filters */
  return b && b->kind == 1 ? (b->dtype == 3 ? 0 : b->dtype == 1 ? 1 : b->dtype == 2 ? 2 : -1) : -1;
}
static int cat_filter_mode(const Board *b) {
  int tab = cat_tab_of(b);
  if (tab < 0)
    return 0;
  const char *v = store_get("browseFilters", "auto"), *l = store_get("browseLayout", "original");
  if (!strcmp(v, "hide"))
    return 0;
  if (!strcmp(l, "sidebar"))
    return 2;
  if (tab > 0) /* Series and Movies: the panel only (the bar belongs to the Catalogue's page) */
    return 0;
  if (!strcmp(v, "show"))
    return 1;
  return strcmp(l, "original") != 0;
}
static int cat_filter_visible(const Board *b) {
  return cat_filter_mode(b) != 0;
}
#define CAT_FILTER_H 56.0f   /* the bar */
#define CAT_FILTER_GAP 12.0f /* between the bar and the first row under it */
#define CAT_FILTER_BAND (20.0f + CAT_FILTER_H + CAT_FILTER_GAP) /* what the first row gives up under the nav bar */
/* the bar sits above the first row, so that row docks lower while the bar shows (the rows are drawn after the bar: at the
   docked position of the cinematic layout, CINE_TOP, they would cover it); focus on a later row docks as always */
static int cat_filter_band(const Board *b) {
  return cat_filter_mode(b) == 1 && (catFilterFirstRow < 0 || b->rowIdx <= catFilterFirstRow);
}
static char cat_fold(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}
static int cat_same_title(const char *a, const char *b) {
  for (; *a && *b; a++, b++)
    if (cat_fold(*a) != cat_fold(*b))
      return 0;
  return !*a && !*b;
}
/* A genre goes by one name in each language the add-ons list it in ("Family" from Cinemeta, "Famiglia" from the Italian TMDB):
   the filter shows it once, in the app's language, and every catalogue is asked with the spelling it has itself.
   key: the English name the app's dictionaries translate; names: the spellings known for it, "|" apart (the app language's
   own comes from the dictionary); en, it: what shows when the dictionary has no translation of key. */
static const struct {
  const char *key, *names, *en, *it;
} CAT_GENRES[] = {
  { "Action", "Action|Azione|Acción|Ação|Aktion", "Action", NULL },
  { "Adventure", "Adventure|Avventura|Aventura|Aventure|Abenteuer", "Adventure", NULL },
  { "Animation", "Animation|Animazione|Animación|Animação", "Animation", NULL },
  { "Comedy", "Comedy|Commedia|Comedia|Comédie|Komödie|Comédia", "Comedy", NULL },
  { "Crime", "Crime|Crimine|Crimen|Krimi", "Crime", NULL },
  { "Documentary", "Documentary|Documentario|Documental|Documentaire|Dokumentarfilm|Documentário", "Documentary", NULL },
  { "Drama", "Drama|Dramma|Drammatico|Drame", "Drama", NULL },
  { "Family", "Family|Famiglia|Familia|Famille|Familie|Família", "Family", NULL },
  { "Fantasy", "Fantasy|Fantasia|Fantasía|Fantastique", "Fantasy", NULL },
  { "History", "History|Storia|Storico|Historia|Histoire|Historie|História", "History", NULL },
  { "Horror", "Horror|Terror|Horreur", "Horror", NULL },
  { "Music", "Music|Musica|Música|Musique|Musik", "Music", NULL },
  { "Musical", "Musical", "Musical", NULL },
  { "Mystery", "Mystery|Mistero|Misterio|Mystère|Mistério", "Mystery", NULL },
  { "Romance", "Romance|Sentimentale|Romantica|Romántica|Romantique|Romântico", "Romance", NULL },
  { "Sci-Fi", "Sci-Fi|Science Fiction|Fantascienza|Ciencia ficción|Science-Fiction|Sciencefiction|Ficção científica",
    "Science Fiction", NULL },
  { "Thriller", "Thriller", "Thriller", NULL },
  { "War", "War|Guerra|Guerre|Krieg", "War", NULL },
  { "Western", "Western|Faroeste", "Western", NULL },
  { "TV Movie", "TV Movie|televisione film|Film TV|Película de TV|Téléfilm|TV-Film|Filme de TV", "TV Movie", "Film TV" },
  { "Reality-TV", "Reality-TV|Reality", "Reality", NULL },
  { "Talk-Show", "Talk-Show|Talk Show|Talk", "Talk Show", NULL },
  { "Game-Show", "Game-Show|Game Show|Quiz", "Game Show", NULL },
  { "Kids", "Kids|Children|Bambini|Ragazzi|Niños|Enfants|Kinder|Crianças", "Kids", "Bambini" },
  { "News", "News|Notizie|Noticias|Actualités|Nachrichten|Notícias", "News", NULL },
  { "Biography", "Biography|Biografico|Biografia|Biografía|Biographie", "Biography", NULL },
  { "Sport", "Sport|Sports|Deporte|Deportes|Esporte", "Sport", NULL },
  { "Soap", "Soap|Soap Opera|Telenovela", "Soap", "Soap" },
  { "Film-Noir", "Film-Noir|Noir", "Film-Noir", NULL },
  { "Short", "Short|Cortometraggio|Cortometraje|Court métrage|Kurzfilm", "Short", NULL },
};
static int cat_genre_has_name(const char *names, const char *raw) {
  size_t n = strlen(raw);
  for (const char *p = names; *p;) {
    const char *e = strchr(p, '|');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == n && !strncasecmp(p, raw, n))
      return 1;
    p += l + (e ? 1 : 0);
  }
  return 0;
}
static int cat_genre_group(const char *raw) { /* its entry in CAT_GENRES, or -1: a genre only one language has */
  for (size_t i = 0; i < sizeof CAT_GENRES / sizeof CAT_GENRES[0]; i++)
    if (cat_genre_has_name(CAT_GENRES[i].names, raw) || !strcasecmp(raw, T(CAT_GENRES[i].key)))
      return (int)i;
  return -1;
}
static int cat_genre_is_year(const char *s) {
  if (!s || strlen(s) != 4)
    return 0;
  for (const char *p = s; *p; p++)
    if (*p < '0' || *p > '9')
      return 0;
  return 1;
}
/* what two spellings of one genre share */
static void cat_genre_key(const char *raw, char *out, size_t cap) {
  int g = cat_genre_is_year(raw) ? -1 : cat_genre_group(raw);
  if (g >= 0) {
    snprintf(out, cap, "%s", CAT_GENRES[g].key);
    return;
  }
  size_t i = 0;
  for (; raw[i] && i + 1 < cap; i++)
    out[i] = cat_fold(raw[i]);
  out[i] = 0;
}
/* how it shows: in the app's language (its dictionary, else what the table has for Italian, else English) */
static void cat_genre_display(const char *raw, char *out, size_t cap) {
  int g = cat_genre_is_year(raw) ? -1 : cat_genre_group(raw);
  if (g < 0) {
    snprintf(out, cap, "%s", cat_genre_is_year(raw) ? raw : T(raw));
    return;
  }
  const char *t = T(CAT_GENRES[g].key);
  if (strcmp(t, CAT_GENRES[g].key))
    snprintf(out, cap, "%s", t);
  else if (CAT_GENRES[g].it && !strncmp(i18n_lang(), "it", 2))
    snprintf(out, cap, "%s", CAT_GENRES[g].it);
  else
    snprintf(out, cap, "%s", CAT_GENRES[g].en);
}
/* the list being made takes a genre once, whichever language it comes in; returns whether it was new */
static int cat_genre_add(const char *raw) {
  char key[48];
  cat_genre_key(raw, key, sizeof key);
  for (int i = 0; i < catGenreN; i++)
    if (catGenres[i] && !strcmp(catGenreKey[(catGenres[i] - catGenreText[0]) / (int)sizeof catGenreText[0]], key))
      return 0;
  if (catGenreN >= CAT_GENRE_MAX)
    return 0;
  int gi = catGenreN++;
  cat_genre_display(raw, catGenreText[gi], sizeof catGenreText[0]); /* (a copy: the manifests can reload) */
  snprintf(catGenreKey[gi], sizeof catGenreKey[0], "%s", key);
  catGenres[gi] = catGenreText[gi];
  return 1;
}
static const char *cat_genre_key_of(int i) { /* (the list is sorted: the key is found from the text's place) */
  return catGenres[i] ? catGenreKey[(catGenres[i] - catGenreText[0]) / (int)sizeof catGenreText[0]] : NULL;
}
/* a genre as one catalogue spells it ("Action", "Azione"), or NULL when it has no such option: what a request asks with */
static const char *cat_genre_option(const cJSON *cat, const char *wantKey) {
  int req = 0;
  const cJSON *opts = NULL, *o;
  char key[48];
  if (!wantKey || !addon_cat_extra(cat, "genre", &req, &opts, NULL) || !opts)
    return NULL;
  cJSON_ArrayForEach(o, opts)
    if (cJSON_IsString(o) && o->valuestring[0]) {
      cat_genre_key(o->valuestring, key, sizeof key);
      if (!strcmp(key, wantKey))
        return o->valuestring;
    }
  return NULL;
}
static int cat_genre_sort(const void *a, const void *b) {
  const char *x = *(const char *const *)a, *y = *(const char *const *)b;
  int xy = cat_genre_is_year(x), yy = cat_genre_is_year(y);
  if (xy != yy)
    return xy - yy; /* genres first, years last */
  return xy ? strcmp(y, x) : strcasecmp(x, y); /* years newest first; genres A-Z */
}
/* a "genre" property that lists something else (the countries of an airing-today catalogue, Day / Week): not for the list
   of all the genres */
static int cat_genre_not_genres(const cJSON *opts) {
  const cJSON *o;
  int n = 0, other = 0;
  cJSON_ArrayForEach(o, opts) {
    if (!cJSON_IsString(o) || !o->valuestring[0])
      continue;
    const char *v = o->valuestring;
    n++;
    other += (strlen(v) == 2 && v[0] >= 'A' && v[0] <= 'Z' && v[1] >= 'A' && v[1] <= 'Z') || !strcmp(v, "Day") ||
             !strcmp(v, "Week") || !strcmp(v, "None");
  }
  return n > 0 && other == n;
}
/* "All" on each catalogue-type tab: unique genres from the catalogues it shows, with None first. */
static void cat_filter_genres_all(void) {
  int years = 1;
  catGenres[catGenreN++] = NULL;
  for (int c = 1; c < catFilterN; c++) {
    int req = 0;
    const cJSON *opts = NULL, *o;
    if (!addon_cat_extra(catFilterChoices[c].cat, "genre", &req, &opts, NULL) || !opts || cat_genre_not_genres(opts))
      continue;
    cJSON_ArrayForEach(o, opts) {
      if (!cJSON_IsString(o) || !o->valuestring[0])
        continue;
      if (cat_genre_add(o->valuestring) && !cat_genre_is_year(o->valuestring))
        years = 0;
    }
  }
  if (catGenreN <= 1) {
    catGenreN = 0;
    catFilterGenre = catGenrePending = catGenreScroll = 0;
    return;
  }
  qsort(catGenres + 1, (size_t)catGenreN - 1, sizeof catGenres[0], cat_genre_sort);
  catGenreYear = years;
  if (catFilterGenre < 0 || catFilterGenre >= catGenreN)
    catFilterGenre = 0;
  catGenrePending = catFilterGenre;
  catGenreScroll = 0;
}
/* what the picked catalogue lets be chosen as its genre (a year, a country ... by the provider): the options of its
   "genre" property, with None first when the property is not required; none declared: the control is off */
static void cat_filter_genres(void) {
  catGenreN = 0;
  catGenreYear = 0;
  if (catFilterChoice == 0 && catTabIdx >= 0 && catTabIdx <= 2) {
    cat_filter_genres_all();
    return;
  }
  if (catFilterChoice <= 0 || catFilterChoice >= catFilterN) {
    catFilterGenre = catGenrePending = catGenreScroll = 0;
    return;
  }
  int req = 0;
  const cJSON *opts = NULL, *o;
  if (!addon_cat_extra(catFilterChoices[catFilterChoice].cat, "genre", &req, &opts, NULL) || !opts) {
    catFilterGenre = catGenrePending = catGenreScroll = 0;
    return;
  }
  if (!req)
    catGenres[catGenreN++] = NULL;
  int years = 1, any = 0;
  cJSON_ArrayForEach(o, opts) {
    if (!cJSON_IsString(o) || !o->valuestring[0])
      continue;
    if (cat_genre_add(o->valuestring)) {
      any = 1;
      if (!cat_genre_is_year(o->valuestring))
        years = 0;
    }
  }
  if (!any) {
    catGenreN = 0;
    catFilterGenre = catGenrePending = catGenreScroll = 0;
    return;
  }
  int first = catGenres[0] == NULL ? 1 : 0;
  qsort(catGenres + first, (size_t)(catGenreN - first), sizeof catGenres[0], cat_genre_sort);
  catGenreYear = years;
  if (catFilterGenre < 0 || catFilterGenre >= catGenreN)
    catFilterGenre = 0;
  catGenrePending = catFilterGenre;
  catGenreScroll = 0;
}
/* the catalogues the picked type has, one by one (index zero: all of them, as the tab shows them without a filter) */
static void cat_filter_choices(void) {
  if (catTabIdx == 1)
    catFilterType = 2;
  else if (catTabIdx == 2)
    catFilterType = 1;
  catChoicesTab = catTabIdx;
  catFilterN = 1;
  catFilterChoices[0].addon = catFilterChoices[0].cat = NULL;
  catFilterChoices[0].ai = catFilterChoices[0].ci = 0;
  snprintf(catFilterChoices[0].title, sizeof catFilterChoices[0].title, "%s", T("All"));
  char dup[CAT_FILTER_MAX] = { 0 };
  cJSON *addons = sb_addons();
  const cJSON *ad;
  int ai = 0;
  if (addons)
    cJSON_ArrayForEach(ad, addons) {
      int thisAi = ai++; /* (every add-on counts, a switched off one too: the row keys of the build count the same) */
      if (!sb_addon_on(ad))
        continue;
      char addonKey[300];
      sb_addon_key(ad, addonKey, sizeof addonKey);
      if (!strcmp(addonKey, "io.github.better-stremio.whattowatchnext"))
        continue;
      const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *cat;
      int ci = 0;
      cJSON_ArrayForEach(cat, cats) {
        int thisCi = ci++;
        const char *type = js_str(cat, "type", ""), *id = js_str(cat, "id", "");
        char required[200];
        if (!*id || (strcmp(type, "movie") && strcmp(type, "series")) ||
            (catFilterType == 1 && strcmp(type, "movie")) || (catFilterType == 2 && strcmp(type, "series")) ||
            addon_cat_default_extra(cat, required, sizeof required) != 0)
          continue;
        if (catFilterN >= CAT_FILTER_MAX)
          break;
        CatFilterChoice *c = &catFilterChoices[catFilterN++];
        c->addon = ad;
        c->cat = cat;
        c->ai = thisAi;
        c->ci = thisCi;
        snprintf(c->title, sizeof c->title, "%s", js_str(cat, "name", id));
        if (catFilterType == 0) /* (both types: the title says which) */
          snprintf(c->title + strlen(c->title), sizeof c->title - strlen(c->title), " · %s",
                   !strcmp(type, "movie") ? T("Movies") : T("Series"));
      }
    }
  for (int i = 1; i < catFilterN; i++)
    for (int j = 1; j < catFilterN && !dup[i]; j++)
      dup[i] = j != i && cat_same_title(catFilterChoices[i].title, catFilterChoices[j].title);
  for (int i = 1; i < catFilterN; i++)
    if (dup[i]) { /* the same name from two add-ons: the add-on tells them apart */
      size_t l = strlen(catFilterChoices[i].title);
      snprintf(catFilterChoices[i].title + l, sizeof catFilterChoices[i].title - l, " (%s)",
               addon_name(catFilterChoices[i].addon));
    }
  if (catFilterChoice < 0 || catFilterChoice >= catFilterN)
    catFilterChoice = 0;
  cat_filter_genres();
}
/* the board in hand is the one the state speaks of, and the choices are made for it (a background build of another tab
   may have changed them) */
static void cat_filter_ready(const Board *b) {
  int t = cat_tab_of(b);
  if (t < 0)
    return;
  catTabIdx = t;
  if (catChoicesTab != t)
    cat_filter_choices();
}
/* what a catalogue is asked with: its required properties' first options, and the genre picked (instead of its own
   first option, when it is a required one); -1: a required property has no options to ask with */
static int cat_extra_string(const cJSON *cat, const char *genre, char *out, size_t cap) {
  const cJSON *ex = cJSON_GetObjectItemCaseSensitive(cat, "extra"), *e;
  if (!cJSON_IsArray(ex))
    return addon_cat_default_extra(cat, out, cap); /* (the old short form: no options to pick from) */
  out[0] = 0;
  cJSON_ArrayForEach(e, ex) {
    const char *nm = js_str(e, "name", "");
    const cJSON *o = js_arr(e, "options"), *f = o ? cJSON_GetArrayItem(o, 0) : NULL;
    const char *val = NULL;
    if (genre && !strcmp(nm, "genre"))
      val = genre;
    else if (js_bool(e, "isRequired", 0)) {
      if (!cJSON_IsString(f))
        return -1;
      val = f->valuestring;
    }
    if (val && *nm)
      addon_extra_add(out, cap, nm, val);
  }
  return 0;
}
static int cat_filter_def(CatalogDef *d, const cJSON *ad, const cJSON *cat, int addonIndex, int catalogIndex,
                          const char *genre) {
  const char *type = js_str(cat, "type", ""), *id = js_str(cat, "id", "");
  char extra[200], base[ADDON_URL_MAX], te[96], ie[300], tail[420], key[48], title[96], genreTitle[48];
  if (!*id || (!strcmp(type, "movie") && catFilterType == 2) ||
      (!strcmp(type, "series") && catFilterType == 1) ||
      (strcmp(type, "movie") && strcmp(type, "series")) ||
      cat_extra_string(cat, genre, extra, sizeof extra) < 0)
    return 0;
  const char *nm = js_str(cat, "name", id);
  snprintf(title, sizeof title, "%s%s%s", nm, *nm ? " · " : "",
           !strcmp(type, "movie") ? T("Movies") : T("Series"));
  if (genre && *genre) {
    size_t used = strlen(title);
    cat_genre_display(genre, genreTitle, sizeof genreTitle);
    snprintf(title + used, sizeof title - used, " · %s", genreTitle);
  }
  memset(d, 0, sizeof *d);
  snprintf(d->title, sizeof d->title, "%s", title);
  snprintf(d->type, sizeof d->type, "%s", type);
  addon_base(ad, base, sizeof base);
  addon_urlenc(type, te, sizeof te);
  addon_urlenc(id, ie, sizeof ie);
  snprintf(tail, sizeof tail, "/catalog/%s/%s", te, ie);
  addon_join(d->path, sizeof d->path, base, tail);
  snprintf(d->extra, sizeof d->extra, "%s", extra);
  snprintf(tail, sizeof tail, "%s%s.json", extra[0] ? "/" : "", extra);
  addon_join(d->url, sizeof d->url, d->path, tail);
  d->skip = addon_cat_extra(cat, "skip", NULL, NULL, NULL);
  snprintf(key, sizeof key, "a%d_%d", addonIndex, catalogIndex);
  if (genre) { /* (a genre's page is its own: the key is the page's cache; the genre itself, not its place in a list) */
    unsigned gh = 2166136261u;
    for (const char *gp = genre; *gp; gp++)
      gh = (gh ^ (unsigned char)cat_fold(*gp)) * 16777619u;
    snprintf(key + strlen(key), sizeof key - strlen(key), "_g%08x", gh);
  }
  snprintf(d->key, sizeof d->key, "%s", key);
  return 1;
}
/* the genre picked, as the catalogue in hand spells it (NULL: none picked, or the catalogue has no such option) */
static const char *cat_filter_genre_for(const cJSON *cat) {
  if (catGenreN <= 0 || !catGenres[catFilterGenre])
    return NULL;
  return cat_genre_option(cat, cat_genre_key_of(catFilterGenre));
}
/* every compatible catalogue of the tab's type, asked with the genre picked: the ones without it are left out */
static int cat_filter_all_defs(CatalogDef *defs, int max) {
  int picked = catGenreN > 0 && catGenres[catFilterGenre] != NULL, nd = 0, ai = 0;
  cJSON *addons = sb_addons();
  const cJSON *ad;
  cJSON_ArrayForEach(ad, addons) {
    int thisAi = ai++;
    if (!sb_addon_on(ad))
      continue;
    char addonKey[300];
    sb_addon_key(ad, addonKey, sizeof addonKey);
    if (!strcmp(addonKey, "io.github.better-stremio.whattowatchnext"))
      continue;
    const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *cat;
    int ci = 0;
    cJSON_ArrayForEach(cat, cats) {
      int thisCi = ci++;
      const char *g = cat_filter_genre_for(cat);
      if (picked && !g)
        continue;
      if (nd < max && cat_filter_def(&defs[nd], ad, cat, thisAi, thisCi, g))
        nd++;
    }
  }
  return nd;
}
static void load_catalog_rows(Board *b, int disc, int keep);
static void hero_soon(Board *b, int ms);
static void spot_leave(Board *b);
static void cat_filter_rebuild(Board *b) {
  cat_filter_ready(b);
  cat_filter_choices();
  b->built = 1;
  load_catalog_rows(b, 1, 0);
  int focus = -1;
  if (b == &boards[B_CATALOGUE]) {
    if (catFilterFirstRow >= 0 && catFilterFirstRow < b->n)
      focus = b->rowIdx = catFilterFirstRow;
  } else if ((catFilterChoice > 0 || (catGenreN > 0 && catGenres[catFilterGenre] != NULL)) && b->n > 0) {
    /* Series, Movies: the first row the filter made */
    focus = b->n - 1;
    for (int i = 0; i < b->n; i++)
      if (b->rows[i].hasDef) {
        focus = i;
        break;
      }
    if (spotOn(b))
      spot_leave(b);
    b->rowIdx = focus;
  } else {
    focus = first_visible_row(b, 0, 1);
    if (focus >= 0)
      b->rowIdx = focus;
  }
  /* A different filter is a new result set: begin at its first poster, not the old horizontal offset. */
  if (focus >= 0 && focus < b->n) {
    Row *r = &b->rows[focus];
    r->col = 0;
    tween_set(&r->off, 0);
    tween_set(&r->pos, 0);
    r->popCol = -1;
    memset(&r->nudge, 0, sizeof r->nudge);
  }
  rows_window(b);
  hero_soon(b, 70);
}
static int cat_filter_enabled(int i) { /* a control with nothing to pick from is off (Series, Movies: the Type is the tab's) */
  return (i == 0 && catTabIdx == 0) || (i == 1 && catFilterN > 1) || (i == 2 && catGenreN > 1);
}
static void cat_filter_move(int dir) { /* the focus to the next control that is on */
  for (int i = catFilterFocus + dir; i >= 0 && i < 3; i += dir)
    if (cat_filter_enabled(i)) {
      catFilterFocus = i;
      sound_focus();
      return;
    }
}
static void cat_filter_step(Board *b, int dir) {
  if (catFilterFocus == 0) {
    catFilterType += dir;
    if (catFilterType < 0) catFilterType = 2;
    if (catFilterType > 2) catFilterType = 0;
    catFilterChoice = 0;
    catFilterGenre = 0;
  } else if (catFilterFocus == 1 && catFilterN > 1) {
    catFilterChoice += dir;
    if (catFilterChoice < 0) catFilterChoice = catFilterN - 1;
    if (catFilterChoice >= catFilterN) catFilterChoice = 0;
    catFilterGenre = 0;
  } else if (catFilterFocus == 2 && catGenreN > 1) {
    catFilterGenre += dir;
    if (catFilterGenre < 0) catFilterGenre = catGenreN - 1;
    if (catFilterGenre >= catGenreN) catFilterGenre = 0;
  } else
    return;
  cat_filter_rebuild(b);
  sound_focus();
}
/* the panel that opens from the left edge (the Left menu + filters layout) */
static void cat_panel_open(const Board *b) {
  catChoicesTab = -1; /* (the add-ons may have changed since the page was built) */
  cat_filter_ready(b);
  catPanelOpen = 1;
  catPanelAt = app_now();
  catGenrePending = catFilterGenre;
  catGenreScroll = 0;
  catFilterFocus = cat_filter_enabled(0) ? 0 : 1;
  sound_focus();
}
static void cat_panel_close(void) {
  catPanelOpen = 0;
  catFilterFocus = -1;
  sound_focus();
}
static void cat_panel_move(Board *b, int dir) {
  if (catFilterFocus == 2 && catGenreN > 1) {
    int next = catGenrePending + dir;
    if (next < 0) {
      catFilterFocus = 1; /* the first genre sits immediately below Catalogue */
      sound_focus();
      return;
    }
    if (next >= catGenreN) {
      catFilterFocus = 3; /* Reset Filters follows the final genre */
      sound_focus();
      return;
    }
    catGenrePending = next;
    /* Keep the focused option inside the independently scrolling list. */
    const float py = CINE_TOP + 12, panelH = SB_H - py - 18;
    int nctl = (cat_filter_enabled(0) ? 1 : 0) + (cat_filter_enabled(1) ? 1 : 0);
    float genreHeadY = py + 92 + nctl * (84 + 14) + 2;
    float listY = genreHeadY + 34, resetY = py + panelH - 142;
    int visible = (int)((resetY - 22 - listY) / 44.0f);
    if (visible < 1) visible = 1;
    if (catGenrePending < catGenreScroll) catGenreScroll = catGenrePending;
    if (catGenrePending >= catGenreScroll + visible) catGenreScroll = catGenrePending - visible + 1;
    sound_focus();
    return;
  }
  int order[5], n = 0, first = catTabIdx == 0 ? 0 : 1;
  for (int i = first; i < 2; i++)
    if (cat_filter_enabled(i))
      order[n++] = i;
  if (cat_filter_enabled(2)) order[n++] = 2; /* the genre list */
  order[n++] = 3; /* Reset Filters */
  order[n++] = 4; /* Close */
  int at = 0;
  for (int i = 0; i < n; i++)
    if (order[i] == catFilterFocus) { at = i; break; }
  at += dir;
  if (at < 0) at = 0;
  if (at >= n) at = n - 1;
  if (catFilterFocus != order[at]) {
    catFilterFocus = order[at];
    sound_focus();
  }
  (void)b;
}
static void cat_panel_reset(Board *b) {
  if (!b)
    return;
  catFilterType = 0;
  catFilterChoice = 0;
  catFilterGenre = 0;
  cat_filter_rebuild(b);
  catGenrePending = catFilterGenre;
  catGenreScroll = 0;
  catFilterFocus = cat_filter_enabled(0) ? 0 : cat_filter_enabled(1) ? 1 : cat_filter_enabled(2) ? 2 : 3;
  sound_focus();
}
static void cat_panel_button_act(int a, int unused) {
  (void)unused;
  Board *b = cur();
  if (!b || cat_filter_mode(b) != 2 || !catPanelOpen)
    return;
  if (a == 3)
    cat_panel_reset(b);
  else if (a == 4)
    cat_panel_close();
}

static void build_catalog_rows_in(Board *b, int disc, int keep) {
  b->animeLibVer = lib_anime_version();
  b->kindsSeen = kindsAsk;
  if (b->kind == 2) {
    col_rows(b, colFolder);
    return;
  }
  double t0 = app_now();
  int hadN = b->n, oldRow = b->rowIdx;
  Item *was = NULL;
  int nwas = 0; /* Continue Watching as it was, to find one taken out of it */
  if (keep && !disc && b->n && b->rows[0].isCw && b->rows[0].items.n) {
    nwas = b->rows[0].items.n;
    was = malloc(sizeof(Item) * (size_t)nwas);
    if (was)
      memcpy(was, b->rows[0].items.items, sizeof(Item) * (size_t)nwas);
    else
      nwas = 0;
  }
  for (int i = 0; i < b->n; i++)
    row_clear(&b->rows[i]);
  b->n = 0;
  /* This boundary belongs to the Catalogue board. Other boards are rebuilt in the background too;
     letting one of those reset it makes UP navigation on the Catalogue intermittent. */
  if (b == &boards[B_CATALOGUE])
    catFilterFirstRow = -1;
  b->gen++;
  b->winRow = -1;
  if (!disc) {
    b->cine = b->kind == 0 && strcmp(store_get("homeLayout", "cinematic"), "classic");
    bill_fill(b, !keep && !hadN, 0);
    board_cw_row(b);
    home_recs_rows(b);
  }
  if (!disc && !was)
    pinned_rows(b);
  if (was) {
    Row *r = b->n && b->rows[0].isCw ? &b->rows[0] : NULL;
    if (r && r->items.n == nwas - 1)
      for (int i = 0; i < nwas; i++) {
        int in = 0;
        for (int j = 0; j < r->items.n && !in; j++)
          in = !strcmp(r->items.items[j].id, was[i].id);
        if (!in) {
          b->remIt = was[i];
          b->remRow = 0;
          b->remIdx = i;
          b->remAt = app_now();
          break;
        }
      }
    if (!r && nwas == 1) {
      Row *z =
          row_add(b, "Continue Watching", 1, 0); /* its last title taken out: the row stays a moment, the title fading
                                                    and shrinking in it, then closes as the rows under it move up */
      if (z) {
        z->isCw = 1;
        z->hidden = 0;
        z->closing = 1;
        z->closeAt = app_now();
        z->hk = 1;
        b->remIt = was[0];
        b->remRow = (int)(z - b->rows);
        b->remIdx = 0;
        b->remAt = app_now();
      }
    }
    free(was);
    pinned_rows(b);
  }
  if (disc) {
    b->cine = b->dtype && strcmp(store_get("homeLayout", "cinematic"), "classic");
    if (b->dtype == 0 || b->dtype == 3)
      col_disc_rows(b); /* (the collections live on the Catalogue now; phones' Discover keeps them) */
  }
  int kb = disc && (b->dtype == 1 || b->dtype == 2), an = disc && b->dtype == 4;
  int phCat = disc && b->dtype == 3 && form_touch(); /* (a phone's Catalogue asks its rows as they come near) */
  int fy = kb && fy_ok(b), pg = b->dtype == 1 ? RECS_PG_SHOWS : RECS_PG_MOVIES;
  int filt = 0; /* Series, Movies with a catalogue picked: that one in place of the recommendations and the catalogues */
  if (kb && cat_filter_mode(b) == 2) {
    cat_filter_choices();
    filt = catFilterChoice > 0 || (catGenreN > 0 && catGenres[catFilterGenre] != NULL);
  }
  b->fy = fy;
  if (kb)
    b->recsVer = recs_version();
  if (fy)
    bill_fill(b, !keep && !hadN, pg); /* the tab's own Top picks (Home's billboard behaviour) */
  static CatalogDef defs[CATDEFS]; /* (the main thread only; too big for a stack) */
  if (kb) {
    board_cw_row_kind(b, b->dtype == 1 ? LIB_CW_SERIES : LIB_CW_MOVIES);
    if (fy && !filt)
      kind_recs_rows(b, pg);
  }
  int lazyHome = !disc && !form_touch(); /* a TV's Home asks a catalogue row only as the focus nears it (rows_window) */
  int nd;
  if (an) {
    ani_rows(b);
    nd = 0;
  } else if (filt) {
    if (catFilterChoice > 0) { /* one catalogue, asked with the genre picked */
      const CatFilterChoice *c = &catFilterChoices[catFilterChoice];
      nd = cat_filter_def(&defs[0], c->addon, c->cat, c->ai, c->ci, cat_filter_genre_for(c->cat)) ? 1 : 0;
    } else /* All, with a genre: the catalogues that have it */
      nd = cat_filter_all_defs(defs, CATDEFS);
    for (int i = 0, hide = app_anime_on(); i < nd; i++)
      defs[i].noAnime = hide;
  } else if (fy)
    nd = 0;
  else if (kb) {
    int mem = plat_mem_total_mb();
    int low = mem > 0 && mem <= 1200;
    nd = sb_kind_defs(defs, (low ? 20 : 36) - b->n, b->dtype == 1 ? "series" : "movie", low);
    for (int i = 0, hide = app_anime_on(); i < nd; i++)
      defs[i].noAnime = hide;
  } else if (disc && b->dtype == 3 && cat_filter_visible(b)) {
    cat_filter_choices();
    if (b == &boards[B_CATALOGUE])
      catFilterFirstRow = b->n;
    nd = 0;
    if (catFilterChoice > 0) { /* one catalogue, asked with the genre in that provider's own spelling */
      const CatFilterChoice *c = &catFilterChoices[catFilterChoice];
      if (cat_filter_def(&defs[0], c->addon, c->cat, c->ai, c->ci, cat_filter_genre_for(c->cat)))
        nd = 1;
    } else /* All: every compatible catalogue that has the selected genre */
      nd = cat_filter_all_defs(defs, CATDEFS);
  } else
    nd = !disc           ? (lazyHome ? sb_home_defs_all(defs, HOME_CATS) : sb_home_defs(defs, 12))
         : b->dtype == 3 ? sb_all_defs(defs, CATDEFS)
                         : sb_disc_defs(defs, 12, NULL, 0);
  for (int d = 0; d < nd; d++) {
    Row *r = row_add(b, defs[d].title, 0, 0);
    if (!r)
      break;
    int ri = (int)(r - b->rows);
    r->def = defs[d];
    r->hasDef = 1;
    r->lazyHome = lazyHome;
    if (!kb && !phCat && !lazyHome) {
      r->asked = 1;
      sb_catalog(&defs[d], on_catalog, tok(b, ri));
    } else if (!lazyHome && ri < 6)
      kind_ask(b, ri);
  }
  if (keep) {
    b->rowIdx = oldRow < b->n ? oldRow : (b->n ? b->n - 1 : 0);
    if (b->rowIdx < b->n && b->rows[b->rowIdx].closing) {
      int nx = first_visible_row(b, b->rowIdx + 1, 1);
      if (nx >= 0)
        b->rowIdx = nx;
    } /* (never on the row closing) */
  } else
    b->rowIdx = 0;
  if (disc && b->dtype == 3 && cat_filter_visible(b) && catFilterFirstRow >= 0 && catFilterFirstRow < b->n)
    b->rowIdx = catFilterFirstRow;
  if (an)
    fprintf(stderr, "[anime] page: %d rows (%s) in %.0f ms\n", b->n, ANI_MODE[aniMode], (app_now() - t0) * 1000);
  if (disc && b->dtype && !an) {
    if (b->dtype == 3)
      catAt = app_now();
    fprintf(stderr, "[tabs] %s: %d rows (%s) in %.0f ms\n",
            b->dtype == 1   ? "Shows"
            : b->dtype == 2 ? "Movies"
                            : "Catalogue",
            b->n,
            fy              ? "foryou"
            : kb            ? "cinemeta"
            : b->dtype == 3 ? "addons"
                            : "mixed",
            (app_now() - t0) * 1000);
    if (kb && getenv("SB_ROWLOG"))
      for (int i = 0; i < b->n; i++)
        fprintf(stderr, "[tabs]   %2d %s\n", i + 1, b->rows[i].title);
  }
}
/* Restore by row title because adding or removing Continue Watching shifts all later rows. */
/* a board is built with its own tab's filters (a background build of another tab leaves the one on screen as it was) */
static void build_catalog_rows(Board *b, int disc, int keep) {
  int tab = cat_tab_of(b), was = catTabIdx;
  if (tab >= 0)
    catTabIdx = tab;
  build_catalog_rows_in(b, disc, keep);
  if (tab >= 0 && tab != was) {
    catTabIdx = was;
    catChoicesTab = -1;
  }
}
static void load_catalog_rows(Board *b, int disc, int keep) {
  static char titles[MAXROWS][96];
  int cols[MAXROWS], wasCw[MAXROWS], n = b->n, focused = b->rowIdx, hadRecs = 0, wheel = -1;
  char first[64] = "";
  float above = 0;
  unsigned char visible[MAXROWS];
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse && b->kind == 0 && !disc)
    wheel = b->winRow;
#endif
  for (int i = 0; i < n; i++) {
    Row *r = &b->rows[i];
    hadRecs |= r->recsIdx >= 0;
    visible[i] = !r->hidden;
    if (visible[i] && i < wheel)
      above += row_h(r);
    snprintf(titles[i], sizeof titles[i], "%s", r->title);
    cols[i] = r->col;
    wasCw[i] = r->isCw;
    if (r->items.n && r->isCw)
      snprintf(first, sizeof first, "%s", r->items.items[0].id);
  }
  build_catalog_rows(b, disc, keep);
  if (!n)
    return;
  for (int j = 0; j < b->n; j++) {
    Row *r = &b->rows[j];
    if (r->closing)
      continue;
    r->col = 0;
    for (int i = 0; i < n; i++) {
      if (strcmp(titles[i], r->title) || wasCw[i] != r->isCw)
        continue;
      titles[i][0] = 0;
      if (i == focused)
        b->rowIdx = j;
      if (wheel >= 0 && r->lazyHome && visible[i])
        r->hidden = 0;
      if (i == wheel)
        b->winRow = j;
      if (!r->isCw || (r->items.n && !strcmp(first, r->items.items[0].id))) {
        r->col = cols[i];
        int count = r->ntiles ? r->ntiles : row_n(r);
        if (count && r->col >= count)
          r->col = count - 1;
      }
      break;
    }
    tween_set(&r->off, r->col * step_of(r));
    tween_set(&r->pos, (float)r->col);
  }
  if (wheel >= 0 && b->winRow >= 0) {
    for (int i = 0; i < b->winRow; i++)
      if (!b->rows[i].hidden)
        above -= row_h(&b->rows[i]);
    tween_set(&b->hostY, b->hostY.v + above);
    rows_window(b);
  }
  if (b->rowIdx >= 0 && b->rowIdx < b->n && b->rows[b->rowIdx].hidden) {
    int next = first_visible_row(b, b->rowIdx + 1, 1);
    if (next < 0)
      next = first_visible_row(b, b->rowIdx - 1, -1);
    if (next >= 0)
      b->rowIdx = next;
  }
  if (!hadRecs && focused == 0 && b->kind == 0) {
    int nowRecs = 0;
    for (int j = 0; j < b->n; j++)
      nowRecs |= b->rows[j].recsIdx >= 0;
    if (nowRecs) {
      int top = first_visible_row(b, 0, 1);
      b->rowIdx = top >= 0 ? top : 0;
      /* If cinematic layout and billboard is now available, take focus to it (cold start:
         first build ran before recs page loaded, so Continue Watching got focus by default).
         Only if user was at the exact default position (row 0, col 0) - not horizontally browsing. */
      if (b->cine && b->bill && b->nfeat > 0 && cols[0] == 0) {
        b->featOn = 1;
        b->billBtn = 0;
        feat_arm(b);
      }
    }
  } /* For You's page came after Home was built and the focus had not left the top: the new rows go on top and the
       focus stays there. (Following the old first row's title took the focus below all 36 of them: Home looked as if
       it had no picks at all, and they were never loaded) */
}
/* ---- the spotlight's own picks: this year's new films and the trending series, alternating (not the first row again)
 * ---- */
static void hero_soon(Board *b, int ms);
static void logos_ahead(Board *b, int force);
static int feat_keep(const Item *it) {
  return it->id[0] && (it->background[0] || it->poster[0]);
}
static void feat_done(Board *b) {
  if (!b->featGotM || !b->featGotS || b->nfeat)
    return; /* both lists in, once (a cached list answers again when refreshed) */
  /* Discover: new films and trending series in turn; the Shows / Movies tab: only its own kind, eight of them */
  int lim = b->dtype ? NFEAT : 4, mmax = b->dtype == 1 ? 0 : lim, mv[NFEAT], sr[64], nm = 0, ns = 0;
  for (int i = 0; i < b->featM.n && nm < mmax; i++)
    if (feat_keep(&b->featM.items[i]))
      mv[nm++] = i;
  for (int i = 0; i < b->featS.n && ns < 64; i++)
    if (feat_keep(&b->featS.items[i]))
      sr[ns++] = i;
  int srr[64], k = 0;
  for (int i = 4; i < ns; i++)
    srr[k++] = sr[i];
  for (int i = 0; i < 4 && i < ns; i++)
    srr[k++] = sr[i]; /* a little further down the trending list than the row below */
  if (b->dtype == 2)
    k = 0;
  for (int i = 0; i < lim; i++) {
    if (i < nm && b->nfeat < NFEAT)
      b->feat[b->nfeat++] = b->featM.items[mv[i]];
    if (i < k && b->nfeat < NFEAT)
      b->feat[b->nfeat++] = b->featS.items[srr[i]];
  }
  itemlist_clear(&b->featM);
  itemlist_clear(&b->featS);
  if (!b->nfeat) {
    b->featLoad = 0;
    return;
  }
  if (b->cine) {
    b->bill = 1;
    if (b->rowIdx == 0 && !(b->n && b->rows[0].col)) {
      b->featOn = 1; /* the tab opens on its billboard, as Home does (unless the rows were already being browsed) */
      b->billBtn = 0;
    }
  }
  b->featIdx = 0;
  for (int i = 0; i < NFEAT; i++)
    tween_set(&b->dotW[i], i == 0 ? 34 : 10);
  logos_ahead(b, 1); /* the spotlight's text art, all of it, now: it shows each title's art the moment it comes round */
  if (b->featOn && cur() == b)
    hero_soon(b, 0);
}
static void on_feat(ItemList *l, int cached, void *ud) {
  (void)cached;
  uintptr_t token = (uintptr_t)ud;
  Board *b = &boards[(token >> 1) & 7];
  int series = (int)(token & 1);
  if ((b->featGen & 0xfffffff) != token >> 4 || b->nfeat || (series ? b->featGotS : b->featGotM)) {
    itemlist_free(l);
    return;
  }
  if (series) {
    b->featS = *l;
    b->featGotS = 1;
  } else {
    b->featM = *l;
    b->featGotM = 1;
  }
  free(l);
  feat_done(b);
}
/* the Anime billboard: top picks (or trending when there is no taste), taken once their lists are in; every title's
   Kitsu fanart and logo asked at once (8 small requests, cached) */
static void ani_feat_fill(Board *b) {
  if (b->nfeat)
    return;
  ItemList l = { 0 };
  if (!b->featLoad) {
    b->featLoad = 1;
    aniAskAt = 0;
  }
  if (anime_page_billboard(&l) <= 0) {
    if (app_now() - aniT0 > 7)
      b->featLoad = 0; /* (nothing came: no billboard, the rows as they are) */
    return;
  }
  for (int i = 0; i < l.n && b->nfeat < NFEAT; i++) {
    b->feat[b->nfeat++] = l.items[i];
    anime_meta_ask(l.items[i].type, l.items[i].id);
  }
  itemlist_clear(&l);
  if (b->cine) {
    b->bill = 1;
    if (b->rowIdx == 0 && !(b->n && b->rows[0].col)) {
      b->featOn = 1;
      b->billBtn = 0;
    }
  }
  b->featIdx = 0;
  for (int i = 0; i < NFEAT; i++)
    tween_set(&b->dotW[i], i == 0 ? 34 : 10);
  logos_ahead(b, 1);
  if (b->featOn && cur() == b)
    hero_soon(b, 0);
}
static void feat_fill(Board *b) {
  if (b->kind == 1 && b->dtype == 4) {
    ani_feat_fill(b);
    return;
  }
  if (b->kind != 1 || b->dtype == 3 || b->nfeat || b->featLoad)
    return;
  b->featLoad = 1;
  b->featGotM = b->featGotS = 0;
  time_t t = time(NULL);
  struct tm tm;
  localtime_r(&t, &tm);
  char u[200];
  snprintf(u, sizeof u, CINEMETA "/catalog/movie/year/genre=%d.json", tm.tm_year + 1900);
  uintptr_t token = ((uintptr_t)(b->featGen & 0xfffffff) << 4) | ((uintptr_t)(b - boards) << 1);
  void (*ask)(const char *, const char *, int, void (*)(ItemList *, int, void *), void *) =
      b->dtype && app_anime_on() ? sb_catalog_url_no_anime : sb_catalog_url;
  ask(u, "movie", 20, on_feat, (void *)token);
  ask(CINEMETA "/catalog/series/top.json", "series", 20, on_feat, (void *)(token | 1));
}
static void feat_arm(Board *b) {
  if (spotk(b))
    b->featAt = app_now() + (lay0(b) ? 8 : 4);
} /* it moves on by itself every 4 s while you rest on it */
static void feat_go(Board *b, int step) {
  int n = b->nfeat;
  if (!n)
    return;
  b->featIdx = (b->featIdx + step + n) % n;
  hero_soon(b, 1);
  feat_arm(b);
}
static int first_cards(Board *b, int count);
static int first_visible_row(Board *b, int from, int dir) {
  for (int i = from; i >= 0 && i < b->n; i += dir)
    if (!b->rows[i].hidden && !b->rows[i].closing)
      return i;
  return -1;
}

/* ---- the hero ---- */
static void hero_soon(Board *b, int ms) {
  b->heroAt = app_now() + ms / 1000.0;
  b->heroPending = 1;
  const Item *it = focused_of(b);
  if (it) {
    char pu[512], lu[512];
    accent_tint_fetch(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu));
  }
}
static Item *item_at(Board *b, int row, int col) {
  if (row == SPOT_ROW)
    return col < b->nfeat ? &b->feat[col] : NULL; /* a spotlight title */
  if (row >= b->n || col >= b->rows[row].items.n)
    return NULL;
  return &b->rows[row].items.items[col];
}
static void on_meta(cJSON *m, void *ud) {
  uintptr_t t = (uintptr_t)ud;
  Board *b = &boards[(t >> 28) & 7];
  int row = (t >> 0) & 255, col = (t >> 8) & 0xfff;
  unsigned gen = (t >> 20) & 0xff;
  if (!m || (b->gen & 0xff) != gen)
    return;
  Item *it = item_at(b, row, col);
  if (!it || (row != SPOT_ROW && b->rows[row].lazyHome && sb_meta_cached(it->type, it->id) != m))
    return;
  { /* (a late answer never lands on another title: the cards of a row can move while details are out) */
    const char *mid = js_str(m, "id", ""), *mim = js_str(m, "imdb_id", "");
    if (mid[0] && strcmp(mid, it->id) && strcmp(mim, it->id) && (sb_is_imdb(it->id) || sb_is_imdb(mid)))
      return;
  }
  { /* the title page's words when the catalogue gave none or fewer (a catalogue can cut a synopsis short, "...") */
    const char *d = cJSON_GetStringValue(cJSON_GetObjectItem(m, "description"));
    if (d && strlen(d) > strlen(it->description)) {
      snprintf(it->description, sizeof it->description, "%s", d);
      if (strlen(d) >= sizeof it->description) { /* (cut by the card's room: not in the middle of a letter) */
        size_t l = strlen(it->description);
        while (l && ((unsigned char)it->description[l - 1] & 0xC0) == 0x80)
          l--;
        if (l && (unsigned char)it->description[l - 1] >= 0xC0)
          l--;
        it->description[l] = 0;
      }
    }
  }
  if (b->dtype == 4 && !strncmp(it->id, "anilist:", 8)) { /* the Anime tab: the Kitsu meta gives the fanart, the logo
                                                             and IMDb; the line is anime's own (never seasons) */
    anime_meta_ask(it->type, it->id);
    ani_patch(it);
  } else
  /* the details' facts are what the title page shows (a catalog can list a series' total running time where the
     details give an episode's): the line follows them, keeping the catalog's rating when the details have none */
  {
    char dl[96];
    sb_meta_line(m, dl, sizeof dl);
    if (dl[0]) {
      const char *oi = strstr(it->metaLine, "IMDb ");
      if (!strstr(dl, "IMDb") && oi) {
        size_t l = strlen(dl);
        snprintf(dl + l, sizeof dl - l, "   %s", oi);
      }
      if (strcmp(dl, it->metaLine))
        snprintf(it->metaLine, sizeof it->metaLine, "%s", dl);
    }
  }
  if (b->heroSet && !strcmp(b->hero.id, it->id)) {
    snprintf(b->hero.description, sizeof b->hero.description, "%s", it->description);
    snprintf(b->hero.metaLine, sizeof b->hero.metaLine, "%s", it->metaLine);
    b->heroVer++;
  }
}
static void meta_ask(Board *b, int row, int col) {
  Item *it = item_at(b, row, col);
  if (!it || !it->id[0])
    return; /* (the details also when the catalog gave words: their facts are the title page's) */
  sb_meta(it->type, it->id, on_meta,
          (void *)(uintptr_t)(((uintptr_t)(b - boards) << 28) | ((uintptr_t)(b->gen & 0xff) << 20) |
                              ((uintptr_t)col << 8) | (uintptr_t)row));
}
static void logo_src(const Item *it, char *out, size_t cap) {
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->logo && L->logo[0])
    snprintf(out, cap, "%s", L->logo);
  else if (L && L->noLogo)
    out[0] = 0; /* only a logo in another script: the name */
  else
    sb_logo_of(it, out, cap);
}
/* 2 GB or less: fewer logos asked ahead. Decided once (an unknown size counts as large), never read again per frame */
static int small_tv(void) {
  static int v = -1;
  if (v < 0) {
    int mem = plat_mem_total_mb();
    v = mem > 0 && mem <= 2048;
  }
  return v;
}
/* the text art of the titles the hero may show next, asked for well before (at the exact size it is drawn: one
   decode, ready when the hero changes): every spotlight title, and the cards around the focus in its row and the
   rows next to it. Asked again every half second, so translated art that turns up later is fetched too and what
   is near stays recently used */
static void logos_ahead(Board *b, int force) {
  static double at[NBOARDS];
  double now = app_now();
  int bi = (int)(b - boards);
  if (!force && now - at[bi] < 0.5)
    return;
  at[bi] = now;
  char lu[512];
  int small = small_tv();
  /* a TV with 2 GB or less: the shown title's art and the next two (the billboard turns slowly), not every one */
  for (int k = 0, n = small && b->nfeat > 3 ? 3 : b->nfeat; k < n; k++) {
    logo_src(&b->feat[small ? (b->featIdx + k) % b->nfeat : k], lu, sizeof lu);
    if (lu[0])
      img_prefetch_pri(lu, 520, 175);
  }
  /* the focused row: the card and a few either side; the rows next to it: the card a move up or down lands on and the
     next. (It was 11 cards in 4 rows: up to 44 big logos, 300-500 KB PNGs each from metahub, asked at every move,
     ahead of the posters being looked at) */
  for (int ri = b->rowIdx - 1; ri <= b->rowIdx + 1; ri++) {
    if (ri < 0 || ri >= b->n || b->rows[ri].hidden)
      continue;
    Row *r = &b->rows[ri];
    int lo = ri == b->rowIdx ? r->col - 1 : r->col, hi = ri == b->rowIdx ? r->col + 3 : r->col + 1;
    if (small)
      hi = ri == b->rowIdx ? r->col + 1 : r->col; /* (the card and one either side; the card in the rows next to it) */
    for (int c = lo; c <= hi; c++) {
      if (c < 0 || c >= r->items.n)
        continue;
      logo_src(&r->items.items[c], lu, sizeof lu);
      if (lu[0])
        img_prefetch_pri(lu, 520, 175);
    }
  }
}
/* what the hero would show now (the translation and the logo as far as they are in) */
static void hero_view(Board *b, HeroView *v) {
  const Item *it = &b->hero;
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  snprintf(v->id, sizeof v->id, "%s", it->id);
  logo_src(it, v->logo, sizeof v->logo);
  v->wait = 0;
  if (v->logo[0]) {
    if (img_failed(v->logo))
      v->logo[0] = 0;
    else if (!img_loaded(v->logo)) {
      img_get(v->logo, 520, 175, NULL);
      v->wait = app_now() - b->heroT0 < 1.1;
      v->logo[0] = 0;
    }
  } /* no art by 1.1 s: the name */
  snprintf(v->name, sizeof v->name, "%s", L && L->name && L->name[0] ? L->name : it->name);
  snprintf(v->metaName, sizeof v->metaName, "%s",
           L && L->name && L->name[0] && !(L->logo && L->logo[0]) && strcmp(L->name, it->name) ? L->name : "");
  snprintf(v->metaLine, sizeof v->metaLine, "%s", it->metaLine);
  snprintf(v->desc, sizeof v->desc, "%s", L && L->overview && L->overview[0] ? L->overview : it->description);
  unsigned h = 2166136261u;
  const char *parts[6] = { v->logo, v->wait ? "W" : "T", v->logo[0] ? "" : v->name, v->metaName, v->metaLine, v->desc };
  for (int i = 0; i < 6; i++) {
    for (const char *p = parts[i]; *p; p++)
      h = (h ^ (unsigned char)*p) * 16777619u;
    h = (h ^ 0x1f) * 16777619u;
  }
  v->sig = h;
}
#define CINE_RICH_W (4.0f * fminf(290.0f, ((SB_W - 96.0f - 3.0f * 18.0f) * 0.25f)) + 3.0f * 18.0f) /* match the four-button row */
#define CINE_RICH_LINES 6 /* at most six lines of synopsis: the action row stays within the page */
#define CINE_RICH_ACTION_Y 240.0f /* final raised action-row position */
/* the selected provider catalogue in the filters: Shows/Movies can also have a spotlight and Continue Watching rows,
   but the focused catalogue itself still gets the expanded plot and metadata area */
static int cine_rich(const Board *b) {
  int tab = cat_tab_of(b);
  if (b != cur() || !b->cine || b->kind != 1 || tab < 0 || !cat_filter_visible(b) || catSt[tab].choice <= 0 ||
      b->rowIdx < 0 || b->rowIdx >= b->n)
    return 0;
  /* The selected provider catalogue is the rich row. Shows/Movies can also contain a spotlight and Continue Watching
     above it; counting every visible row incorrectly disables the details just because those independent rows exist. */
  const Row *r = &b->rows[b->rowIdx];
  return !r->hidden && !r->closing && !r->wide && !r->ntiles && r->hasDef;
}
/* the description's lines all rasterised, as each face draws it (the missing ones are asked for) */
static int desc_ready(Board *b, const char *d) {
  return !d[0] || (spot1(b)  ? text_wrapped_ready(d, 1080, 2, DESC_PX, 400, 0)
                   : b->cine ? (cine_rich(b) ? text_wrapped_ready(d, CINE_RICH_W, CINE_RICH_LINES, DESC_PX, 400, 0)
                                             : text_wrapped_ready(d, CINE_DESC_W, 2, DESC_PX, 400, 0))
                             : text_wrapped_ready(d, HERO_W, 3, DESC_PX, 400, 0));
}
static const char *hero_key(const Board *b) {
  static char k[80];
  snprintf(k, sizeof k, "logo:%s", b->hero.id);
  return k;
}
static void hero_put(Board *b) {
  int late = b->view.wait;
  hero_view(b, &b->view);
  b->viewVer++;
  b->inVer = b->heroVer - 1; /* the next idle frame compares once */
  if (late && b->view.logo[0]) {
    tween_set(&b->logoIn, 0);
    tween_to(&b->logoIn, 1, 0.3f, EASE_CSS_EASEOUT);
  } /* a logo that came late fades in */
  else if (spot1(b) && b->view.logo[0] && !sx_arrived(hero_key(b))) {
    tween_set(&b->logoIn, 0);
    tween_to(&b->logoIn, 1, 0.45f, EASE_CSS_EASE);
  } /* Discover's big logo: a soft fade of its own, never a pop over the picture */
  else
    tween_set(&b->logoIn, 1);
  b->heroSpot = spotOn(b);
  b->heroShown = 1;
  b->aheadBg = 0;
  b->aheadDone = 0; /* Discover's layouts come and go with the content, while the hero is invisible */
  if (desc_ready(b, b->view.desc)) {
    b->fadeHold = 0;
    tween_to(&b->heroA, 1, 0.20f, EASE_CSS_EASEOUT);
  } else
    b->fadeHold = app_now() + 0.15; /* every line in the same fade */
}
static void hero_apply(Board *b) {
  if (cur() != b)
    return;
  const Item *it = focused_of(b);
  if (!it) {
    tween_to(&b->heroA, 0, 0.12f, EASE_CSS_EASEIN);
    b->heroSet = 0;
    const ColFolder *tf = tile_cur(b);
    if (b->cine)
      bg_set(NULL, 0, NULL); /* the cinematic layout has no page backdrop, for a tile either */
    else if (tf && (tf->hero[0] || tf->cover[0]))
      bg_set(tf->hero[0] ? tf->hero : tf->cover, b->fastBg ? 0 : 400, tf->cover);
    b->fastBg = 0;
    return;
  } /* nothing to show yet: never the previous screen's title */
  int again = b->heroSet && b->heroShown && !strcmp(b->hero.id, it->id) && b->heroPhase == HP_IDLE &&
              b->heroSpot == spotOn(b); /* back from its page: it is already there */
  char bgu[512], pu[512];
  sb_bg_mid(it, bgu, sizeof bgu);
  sb_poster_of(it, pu, sizeof pu);
  int fast = b->fastBg;
  b->fastBg = 0; /* entering a board: show its backdrop right away */
  float idle = app_idle();
  int delay = (app_splash_done && !fast) ? (int)((0.4f - idle) * 1000) : 0;
  if (delay < 0)
    delay = 0;
  if (b->cine)
    bg_set(NULL, 0, NULL);
  else
    bg_set(bgu, delay, pu); /* shown ~0.4 s after the last move (the cinematic Home has none) */
  if (spotOn(b) && b->nfeat) {
    char lu[512];
    accent_scope(it->id, pu, sb_logo_of(it, lu, sizeof lu));
    snprintf(b->scoped, sizeof b->scoped, "%s", it->id);
  } /* the spotlight wears each title's colours; its dot moves in the same moment */
  {
    int sp = spotOn(b) && b->nfeat;
    meta_ask(b, sp ? SPOT_ROW : b->rowIdx, sp ? b->featIdx % b->nfeat : b->rows[b->rowIdx].col);
  }
  if (again) {
    b->hero = *it;
    b->heroVer++;
    return;
  }
  b->hero = *it;
  b->heroVer++;
  b->heroSet = 1;
  b->heroShown = 0;
  b->heroPhase = HP_GATHER;
  b->heroT0 = app_now();
  b->fadeHold = 0;
  tween_to(&b->heroA, 0, 0.12f, EASE_CSS_EASEIN);
  {
    char lu[512];
    logo_src(it, lu, sizeof lu);
    if (lu[0])
      img_prefetch_pri(lu, 520, 175);
  } /* (the view shown keeps its own logo until it has faded out: it swapped in under the old words) */
}
/* the neighbours' details and logos while the remote rests: the hero then shows them at once, in one fade. Their
   backdrops too, for the classic layout's page backdrop; the cinematic layout draws none (its billboard fetches
   its own next picture), so only the details page of the focused card wants one: that one, after a longer rest, so
   a run of moves decodes, uploads and encodes nothing for the cards passed */
static void hero_ahead(Board *b) {
  float idle = app_idle();
  if (b->rowIdx >= b->n)
    return;
  char bu[512];
  if (b->cine && b->aheadDone && !b->aheadBg && idle >= 1.0f && !spotOn(b)) {
    b->aheadBg = 1;
    Row *r = &b->rows[b->rowIdx];
    if (r->col >= 0 && r->col < r->items.n && sb_bg_mid(&r->items.items[r->col], bu, sizeof bu)[0])
      img_prefetch(bu, 1280, 720);
  }
  if (b->aheadDone || idle < 0.3f)
    return;
  b->aheadDone = 1;
  if (spotOn(b)) {
    if (b->nfeat > 1 && !b->cine) {
      const Item *nx = &b->feat[(b->featIdx + 1) % b->nfeat];
      if (sb_bg_mid(nx, bu, sizeof bu)[0])
        img_prefetch(bu, 1280, 720);
    }
    return;
  } /* the spotlight's next title, before it turns */
  Row *r = &b->rows[b->rowIdx];
  int small = small_tv(); /* (logos_ahead's window: one card either side) */
  for (int d = -2; d <= 3; d++) {
    int c = r->col + d;
    if (!d || c < 0 || c >= r->items.n)
      continue;
    const Item *it = &r->items.items[c];
    if (d >= -1) {
      meta_ask(b, b->rowIdx, c);
      char lu[512];
      if (!small || d <= 1) {
        logo_src(it, lu, sizeof lu);
        if (lu[0])
          img_prefetch_pri(lu, 520, 175);
      }
    }
    if (!b->cine && d <= 2 && sb_bg_mid(it, bu, sizeof bu)[0])
      img_prefetch(bu, 1280, 720);
  } /* the backdrops two either side, at the size the backdrop draws them */
}
static void hero_tick(Board *b, float dt) {
  tween_tick(&b->heroA, dt);
  tween_tick(&b->logoIn, dt);
  if (!b->heroSet)
    return;
  double now = app_now(), el = now - b->heroT0;
  if (b->fadeHold > 0 && (now >= b->fadeHold || desc_ready(b, b->view.desc))) {
    b->fadeHold = 0;
    tween_to(&b->heroA, 1, 0.20f, EASE_CSS_EASEOUT);
  }
  if (b->heroPhase == HP_GATHER) {
    const Item *it = &b->hero;
    char lu[512];
    logo_src(it, lu, sizeof lu);
    int loc = tmdb_wait(&b->hw, it->type, it->id, 1, TMDB_WAIT_HERO), logo = !lu[0] || img_loaded(lu) || img_failed(lu),
        meta = it->description[0] != 0 &&
               sb_meta_cached(it->type, it->id) !=
                   NULL; /* the details too: their facts, not the catalog's, so the line never changes after it shows */
    if (lu[0] && !logo)
      img_get(lu, 520, 175, NULL);
    if (loc && logo && meta) {
      const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
      meta = desc_ready(b, L && L->overview && L->overview[0] ? L->overview : it->description);
    } /* its lines rasterised while it is invisible */
    if (el >= 0.13 && ((loc && logo && meta) || el >= 0.45)) {
      b->heroPhase = HP_IDLE;
      hero_put(b);
    } /* the fade-out (0.12 s) is over first */
    return;
  }
  if (b->heroPhase == HP_IDLE && b->heroShown) {
    hero_ahead(b);
    /* what hero_view reads, cheaply; the view itself is made and compared only when one of them moved */
    const Item *it = &b->hero;
    const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
    const void *ln = L ? (const void *)L->name : NULL, *lo = L ? (const void *)L->overview : NULL,
               *ll = L ? (const void *)L->logo : NULL;
    int moved = b->inVer != b->heroVer || b->inL != L || b->inLn != ln || b->inLo != lo || b->inLl != ll;
    if (moved) {
      logo_src(it, b->inLogo, sizeof b->inLogo);
      b->inVer = b->heroVer;
      b->inL = L;
      b->inLn = ln;
      b->inLo = lo;
      b->inLl = ll;
    }
    int st = !b->inLogo[0]           ? 0
             : img_failed(b->inLogo) ? 1
             : img_loaded(b->inLogo) ? 2
                                     : 3,
        wait = st == 3 && app_now() - b->heroT0 < 1.1;
    if (st != b->inSt || wait != b->inWait) {
      b->inSt = st;
      b->inWait = wait;
      moved = 1;
    }
    if (moved) {
      HeroView v;
      hero_view(b, &v);
      if (v.sig != b->view.sig) {
        b->heroPhase = HP_LATER_WAIT;
        b->laterAt = now + 0.06;
      }
    } /* better data after it showed: one more fade */
    else if (st == 3)
      img_get(b->inLogo, 520, 175, NULL); /* still on its way: asked as the view asks */
    return;
  }
  if (b->heroPhase == HP_LATER_WAIT && now >= b->laterAt) {
    b->heroPhase = HP_LATER_OUT;
    b->putAt = now + 0.14;
    b->fadeHold = 0;
    tween_to(&b->heroA, 0, 0.12f, EASE_CSS_EASEIN);
    return;
  }
  if (b->heroPhase == HP_LATER_OUT && now >= b->putAt) {
    b->heroPhase = HP_IDLE;
    hero_put(b);
  }
}
/* a title's logo too dark for the billboard's shade (its pixels' lightness, weighted by how many there are, low):
   1 dark (the title in words instead), 0 fine or no logo, -1 not known yet (its colours come with its decode, asked
   for before it, so the same decode works them out) */
static int logo_dark(const char *u) {
  if (!u[0])
    return 1; /* no logo at all: the words */
  Palette pal;
  int r = img_palette(u, 520, 175, 1, &pal);
  if (r < 0)
    return 1; /* failed: the words */
  if (r == 0)
    return -1;
  const Swatch *sw[5] = { &pal.vibrant, &pal.dark, &pal.light, &pal.muted, &pal.darkMuted };
  float sum = 0, cnt = 0;
  for (int i = 0; i < 5; i++)
    if (sw[i]->ok && sw[i]->n > 0) {
      sum += sw[i]->l * sw[i]->n;
      cnt += sw[i]->n;
    }
  return cnt > 0 && sum / cnt < 0.30f;
}
/* the logo fitted in its box (never larger than it was drawn at: 520x175) */
static int logo_fit(const char *u, float maxW, float maxH, float *w, float *h, GLuint *t) {
  float asp = 0;
  *t = u[0] ? img_get(u, 520, 175, &asp) : 0;
  if (!*t || asp <= 0)
    return 0;
  float W = 520, H = W / asp;
  if (H > 175) {
    H = 175;
    W = H * asp;
  }
  if (W > maxW) {
    W = maxW;
    H = W / asp;
  }
  if (H > maxH) {
    H = maxH;
    W = H * asp;
  }
  *w = W;
  *h = H;
  return 1;
}
/* Discover's own face: everything centred over the picture; with the spotlight up a small accent label above the
   title, the dots under it, a soft dark glow behind the words and the rows lowered and dimmed */
static uint32_t acc_light(void) {
  return col_mix(ACC, 0xffffffffu, 0.2f);
}
static HeroLay *hero_lay(Board *b) {
  HeroLay *l = &b->lay;
  HeroView *v = &b->view;
  if (l->ver == b->viewVer && l->lg == i18n_gen() && l->spot == b->heroSpot)
    return l;
  l->ver = b->viewVer;
  l->lg = i18n_gen();
  l->spot = b->heroSpot;
  l->discName = text_wrap_count(v->name, 1500, 2, b->heroSpot ? 92 : 76, 700, -1.2f);
  l->discDesc = v->desc[0] ? text_wrap_count(v->desc, 1080, 2, DESC_PX, 400, 0) : 0;
  l->homeName = text_wrap_count(v->name, HERO_W, 2, 76, 700, -1.2f);
  meta_prep(&l->mp, v->metaLine, NULL, v->metaName, META_PX);
  return l;
}
static void hero_draw_disc(Board *b, float a) {
  int spot = b->heroSpot;
  float maxLogoH = spot ? 150 : 175, titlePx = spot ? 92 : 76, cx = SB_W / 2;
  HeroView *v = &b->view;
  HeroLay *hl = hero_lay(b);
  float lw = 0, lh = 0, headH;
  GLuint lt = 0;
  int drewLogo = logo_fit(v->logo, 520, maxLogoH, &lw, &lh, &lt);
  if (drewLogo)
    headH = lh;
  else
    headH = hl->discName * titlePx * 1.04f;
  int dl = hl->discDesc;
  float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34,
        bodyH = headH + 20 + metaH + (dl ? 16 + dl * DESC_LH : 0);
  float y =
      spot ? 214
           : 1080 - 622 -
                 bodyH; /* the spotlight's label and dots stay put; otherwise the face stands just above the rows */
  gfx_opacity_push(a);
  if (drewLogo) {
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", b->hero.id);
    sx_image(sk, lt, cx - lw / 2, y, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v)), 0, 0, 1, 1);
  } else if (!v->wait) {
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", b->hero.id);
    sx_text_wrapped(sk, v->name, cx, y, 1500, 2, (int)titlePx, 700, WHITE_A(255), -1.2f, ALIGN_CENTER, titlePx * 1.04f);
  } /* the name as text art moves across like a logo */
  y += headH + 20;
  meta_draw_p(&hl->mp, cx, y, WHITE_A(255), ALIGN_CENTER);
  y += metaH;
  if (dl)
    text_draw_wrapped(v->desc, cx, y + 16, 1080, 2, DESC_PX, 400, WHITE_A(204), 0, ALIGN_CENTER, DESC_LH);
  gfx_opacity_pop();
}
static void dots_draw(Board *b) {
  float da = b->dotsA.v;
  if (da <= 0.001f || !b->nfeat)
    return;
  int n = b->nfeat, f = !topNav.active, ci = b->featIdx % n;
  float tot = 0;
  for (int i = 0; i < n; i++)
    tot += b->dotW[i].v + 10;
  float x = SB_W / 2 - tot / 2 + 5, y = 214 + 392;
  uint32_t al = acc_light();
  gfx_opacity_push(da);
  for (int i = 0; i < n; i++) {
    int c = i == ci;
    float w = b->dotW[i].v;
    uint32_t col = c ? (f ? al : WHITE_A(179)) : (f ? WHITE_A(107) : WHITE_A(71));
    if (app_rtl())
      gfx_rrect(SB_W - x - w, y, w, 10, 5, col);
    else
      gfx_rrect(x, y, w, 10, 5, col);
    x += w + 10;
  }
  gfx_opacity_pop();
}
/* the glow behind the spotlight's words: an ellipse filling its box, .62 at the centre, .34 at 55%, nothing at the edge
 */
static GLuint scrim_tex(void) {
  static GLuint t;
  if (t)
    return t;
  const int N = 64;
  unsigned char px[64 * 64];
  for (int y = 0; y < N; y++)
    for (int x = 0; x < N; x++) {
      float dx = (x + .5f) / N * 2 - 1, dy = (y + .5f) / N * 2 - 1, d = sqrtf(dx * dx + dy * dy);
      float a = d < .55f ? .62f - (.62f - .34f) * d / .55f : d < 1 ? .34f * (1 - (d - .55f) / .45f) : 0;
      px[y * N + x] = (unsigned char)(a * 255 + .5f);
    }
  t = gfx_tex_create(px, N, N, 1, 1);
  return t;
}
/* the billboard's shading, painted once: dark on the left (under the words) and at the bottom */
static GLuint grad_tex(int vertical) {
  static GLuint t[2];
  if (t[vertical])
    return t[vertical];
  unsigned char px[64];
  for (int i = 0; i < 64; i++) {
    float x = (i + .5f) / 64;
    float a = vertical ? (x < .6f ? 0 : (x - .6f) / .4f * .70f)
                       : (x < .30f   ? .88f
                          : x < .50f ? .88f - (.88f - .50f) * (x - .30f) / .20f
                          : x < .78f ? .50f * (1 - (x - .50f) / .28f)
                                     : 0); /* dark under the words whatever the picture, gone by the subject */
    px[i] = (unsigned char)(a * 255 + .5f);
  }
  t[vertical] = vertical ? gfx_tex_create(px, 1, 64, 1, 1) : gfx_tex_create(px, 64, 1, 1, 1);
  return t[vertical];
}
static void bill_btn(float x, float y, float w, int play, int on, float a) {
  float h = 66; /* as the bar: the focused one light with dark words, the other grey (no ring) */
  gfx_rrect(x, y, w, h, h / 2, on ? RGBA(0xe5, 0xe5, 0xe5, (int)(255 * a)) : RGBA(0x6d, 0x6d, 0x70, (int)(178 * a)));
  uint32_t ink = on ? RGBA(0x14, 0x14, 0x14, (int)(255 * a)) : WHITE_A((int)(255 * a));
  (void)play;
  if (play)
    icon_draw("play", x + 34, y + h / 2 - 13, 26, ink);
  else {
    gfx_ring(x + 30, y + h / 2 - 14, 28, 28, 14, 2.5f, ink);
    text_draw("i", x + 44, y + h / 2 - 15, 20, 800, ink, 0, 0, ALIGN_CENTER);
  }
  text_draw(T(play ? "Play" : "More info"), x + 72, y + (h - text_line_height(28)) / 2, 28, 600, ink, 0, 0, ALIGN_LEFT);
}
static float bill_btn_w(int play) {
  return 72 + text_width(T(play ? "Play" : "More info"), 28, 600, 0) + 34;
}
static int bill_hi(void) {
  static int v = -1;
  if (v < 0)
    v = plat_mem_total_mb() > 2560; /* (was 1500: a 2 GB TV fetched TMDB's "original" backdrops, often 4K and 8-12 MB,
                                       that timed out on a slow line and took a decoder for a 4K JPEG while the rows'
                                       posters waited; the 1280 px one is a tenth of it) */
  return v;
}
static const char *bill_src(const Item *it, char *bu, size_t cap) {
  return bill_hi() ? sb_bg_large(it, bu, cap) : sb_bg_mid(it, bu, cap);
}
static GLuint bill_art(const char *url) {
  return url[0] ? img_get_shaped(url, bill_hi() ? (int)BILL_W : 1280, bill_hi() ? (int)BILL_H : 573,
                                 bill_hi() ? 28 : 20, 2)
                : 0;
}
#if SB_WINDOWED
static void bill_focus(int i, int c) {
  (void)c;
  Board *b = cur();
  if (!b || !spotOn(b))
    return;
  topnav_leave();
  if (b->billBtn != i) {
    b->billBtn = i;
    sound_focus();
  }
}
static void bill_open(int a, int c) {
  (void)a;
  (void)c;
  Board *b = cur();
  const Item *it = b && b->nfeat ? &b->feat[b->featIdx % b->nfeat] : NULL;
  if (it)
    app_open_item(it);
}
#endif
static void bill_draw(Board *b) {
  float a = b->spotA.v;
  if (a <= 0.002f || !b->nfeat)
    return;
  float dy = -60 * (1 - a), X = BILL_X, Y = BILL_Y + dy, W = BILL_W, H = BILL_H;
  int rtl = app_rtl();
  const Item *it = &b->feat[b->featIdx % b->nfeat];
  char bu[512];
  bill_src(it, bu, sizeof bu);
  /* (fit 2: a 16:9 picture is wider-cropped from the bottom only: faces are near the top of a backdrop, and the words
   * cover its bottom) */
  if (strcmp(bu, b->billCur)) {
    snprintf(b->billPrev, sizeof b->billPrev, "%s", b->billCur);
    snprintf(b->billCur, sizeof b->billCur, "%s", bu);
    b->billSwitch = app_now();
  }
  gfx_opacity_push(a);
  /* the picture at the size it is drawn, from the largest there is (a TV short of memory: 1280 wide, scaled up); the
   * last one under it while the new fades in */
  float k = clampf((float)((app_now() - b->billSwitch) / 0.45), 0, 1);
  GLuint cur = bill_art(b->billCur);
  if (cur && k >= 1 && b->nfeat > 1) {
    char nu[512];
    bill_art(bill_src(&b->feat[(b->featIdx + 1) % b->nfeat], nu, sizeof nu));
  } /* the next title's, decoded before it turns */
  if (!cur)
    k = 0;
  if (k < 1) {
    GLuint under = bill_art(b->billPrev);
    char small[512];
    if (!under && !cur && b->kind == 1 && sb_bg_small(it, small, sizeof small)[0] && strcmp(small, bu))
      under = img_get_shaped(small, 320, 144, 5, 2);
    if (under)
      ph_picture(under, X, Y, W, H, 28, WHITE_A(255));
    else
      ph_surface(X, Y, W, H, 28);
  }
  if (cur) {
    if (k < 1)
      gfx_opacity_push(ease_apply(EASE_CSS_EASE, k));
    ph_picture(cur, X, Y, W, H, 28, WHITE_A(255));
    if (k < 1)
      gfx_opacity_pop();
  }
  /* its preview plays inside it, under the words: the plane goes behind this rectangle and the window is see-through
   * there */
  if (board_on_billboard() && a > 0.99f) {
    btr_card_rect(X, Y, W, H);
    float va = btr_card_alpha();
    if (va > 0.001f)
      gfx_hole(X, Y, W, H, 28, va);
  }
  gfx_ring(X, Y, W, H, 28, 2, WHITE_A(70));
  if (rtl)
    gfx_alpha_tex_uv(grad_tex(0), X + W * 0.35f, Y, W * 0.65f, H, RGB(10, 10, 11), 1, 0, 0, 1);
  else
    gfx_alpha_tex(grad_tex(0), X, Y, W * 0.65f, H, RGB(10, 10, 11));
  gfx_alpha_tex(grad_tex(1), X, Y, W, H, RGB(10, 10, 11));
  /* the words: logo (or name), facts, Play / More info; they fade between titles with the hero */
  float ha = b->heroA.v, x = rtl ? X + W - 60 : X + 60, by = Y + H - 56 - 66;
  int align = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  if (b->heroSet && ha > 0.002f) {
    HeroView *v = &b->view;
    HeroLay *hl = hero_lay(b);
    float lw, lh;
    GLuint lt;
    float my = by - 30 - 34;
    gfx_opacity_push(ha);
    int dk = logo_dark(v->logo), lf = logo_fit(v->logo, 560, 160, &lw, &lh, &lt); /* (asked for either way) */
    if (dk == 0 && lf)
      gfx_image(lt, rtl ? x - lw : x, my - 26 - lh, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v)), 0, 0, 1, 1);
    else if (dk == 1 && !v->wait)
      text_draw_wrapped(v->name, x, my - 26 - 2 * 80, 900, 2, 76, 700, WHITE_A(255), -1.2f, align, 80);
    meta_draw_p(&hl->mp, x, my, WHITE_A(235), align);
    gfx_opacity_pop();
  }
  int f = spotOn(b) && !topNav.active;
  float pw = bill_btn_w(1), mw = bill_btn_w(0);
#if SB_WINDOWED
  if (spotOn(b) &&
      a > 0.99f) { /* a desktop: the picture opens the title, its buttons and dots are pointed at and clicked */
    hit_act(X, Y, W, H, bill_open, 0, 0);
    float px = rtl ? x - pw : x, mx = rtl ? x - pw - 18 - mw : x + pw + 18;
    hit_add(px, by, pw, 66, bill_focus, NULL, 0, 0);
    hit_add(mx, by, mw, 66, bill_focus, NULL, 1, 0);
  }
#endif
  if (rtl) {
    bill_btn(x - pw, by, pw, 1, f && b->billBtn == 0, 1);
    bill_btn(x - pw - 18 - mw, by, mw, 0, f && b->billBtn == 1, 1);
  } else {
    bill_btn(x, by, pw, 1, f && b->billBtn == 0, 1);
    bill_btn(x + pw + 18, by, mw, 0, f && b->billBtn == 1, 1);
  }
  gfx_opacity_pop();
}
/* The expanded filtered-row layout uses the whole width for the synopsis, then one centered action row. */
#define CINE_ACTION_W 290.0f
#define CINE_ACTION_H 62.0f
#define CINE_ACTION_GAP 18.0f

static int cine_actions_ready(Board *b) {
  /* The filter drawer is drawn over the board with a full-page shield. Do not leave
     invisible action targets active underneath it. */
  if (!b || b != cur() || catPanelOpen || !cine_rich(b) || b->rowIdx < 0 || b->rowIdx >= b->n)
    return 0;
  Row *r = &b->rows[b->rowIdx];
  const Item *it = focused_of(b);
  return !r->hidden && !r->closing && !r->wide && !r->ntiles && it && b->heroSet &&
         !strcmp(b->hero.id, it->id) && !strcmp(b->hero.type, it->type);
}
static void cine_action_label(const Item *it, int action, char *label, size_t cap, const char **icon) {
  cJSON *lib = lib_get(it->id);
  const cJSON *state = js_obj(lib, "state");
  const cJSON *m = sb_meta_cached(it->type, it->id);
  int episodic = !strcmp(it->type, "series");
  if (!episodic && m && strcmp(it->type, "movie") &&
      !js_str(js_obj(m, "behaviorHints"), "defaultVideoId", NULL)) {
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos"))
      if (*js_str(v, "id", "") && strcmp(js_str(v, "id", ""), it->id)) {
        episodic = 1;
        break;
      }
  }
  switch (action) {
  case DETAIL_BOARD_PLAY:
    *icon = "play";
    snprintf(label, cap, "%s", T(js_num(state, "timeOffset", 0) > 60000 ? "Resume" : "Play"));
    break;
  case DETAIL_BOARD_TRAILER:
    *icon = "trailer";
    snprintf(label, cap, "%s", T("Trailer"));
    break;
  case DETAIL_BOARD_LIBRARY: {
    int on = lib_has(it->id);
    *icon = on ? "check" : "plus";
    snprintf(label, cap, "%s", T(on ? "In Library" : "Add to Library"));
    break;
  }
  default: {
    int on = episodic ? (m ? lib_series_watched(lib, js_arr(m, "videos")) : 0) : lib_movie_watched(lib);
    *icon = on ? "eyeOff" : "eye";
    snprintf(label, cap, "%s", T(on ? "Mark as unwatched" : "Mark as watched"));
    break;
  }
  }
}
static void cine_action_focus(int ri, int action) {
  Board *b = cur();
  if (!b || ri != b->rowIdx || action < 0 || action > 3 || !cine_actions_ready(b))
    return;
  topnav_leave();
  catFilterFocus = -1; /* pointer hover moves the focus out of the Catalogue filter bar */
  if (b->actionFocus != action + 1) {
    b->actionFocus = action + 1;
    sound_focus();
  }
}
static void cine_action_click(int ri, int action) {
  Board *b = cur();
  if (!b || ri != b->rowIdx || action < 0 || action > 3 || !cine_actions_ready(b))
    return;
  topnav_leave();
  catFilterFocus = -1;
  b->actionFocus = action + 1;
  const Item *it = focused_of(b);
  if (it)
    detail_board_action(it, action);
}
static float cine_action_row_x(float *buttonW) {
  float available = SB_W - 96.0f;
  float w = fminf(CINE_ACTION_W, (available - 3.0f * CINE_ACTION_GAP) * 0.25f);
  if (w < 210.0f)
    return -1.0f;
  *buttonW = w;
  return 48.0f; /* align the action row with the synopsis column */
}
static void cine_actions_draw(Board *b, float y) {
  if (!cine_actions_ready(b))
    return;
  float bw = 0;
  float x = cine_action_row_x(&bw);
  if (x < 0)
    return;
  const Item *it = focused_of(b);
  if (!it)
    return;
  for (int i = 0; i < 4; i++) {
    char label[96];
    const char *icon = NULL;
    cine_action_label(it, i, label, sizeof label, &icon);
    float bx = x + i * (bw + CINE_ACTION_GAP);
    int focused = b->actionFocus == i + 1;
    float sx = bx, sy = y, ex = bx + bw, ey = y + CINE_ACTION_H;
    gfx_xform_point(&sx, &sy);
    gfx_xform_point(&ex, &ey);
    int hover = app_ptr_over(sx, sy, ex - sx, ey - sy);
    int lit = focused || hover;
    uint32_t fg = lit ? RGB(0x16, 0x18, 0x1d) : WHITE_A(238);
    gfx_rrect(bx, y, bw, CINE_ACTION_H, CINE_ACTION_H * 0.5f,
              lit ? col_alpha(RGB(0xe4, 0xe6, 0xeb), focused ? 0.94f : 0.84f) : RGBA(28, 31, 38, 190));
    gfx_ring(bx, y, bw, CINE_ACTION_H, CINE_ACTION_H * 0.5f, focused ? 2.0f : 1.0f,
             focused ? WHITE_A(235) : lit ? WHITE_A(190) : WHITE_A(48));
    icon_draw(icon, bx + 16, y + 16, 30, fg);
    text_draw(label, bx + 56, y + (CINE_ACTION_H - text_line_height(20)) * 0.5f, 20, 650, fg, 0, bw - 66,
              ALIGN_LEFT);
  }
}
/* Register after the row arrows as well: action hit targets must win over the card's earlier targets. */
static void cine_actions_hit(Board *b, float y) {
  if (!cine_actions_ready(b))
    return;
  float bw = 0;
  float x = cine_action_row_x(&bw);
  if (x < 0)
    return;
  for (int i = 0; i < 4; i++) {
    float bx = x + i * (bw + CINE_ACTION_GAP);
    hit_add(bx, y, bw, CINE_ACTION_H, cine_action_focus, cine_action_click, b->rowIdx, i);
  }
}
static float cine_details(Board *b, float x, float y, int rtl) {
  if (!b->heroSet || b->heroA.v <= 0.002f)
    return y;
  HeroView *v = &b->view;
  HeroLay *hl = hero_lay(b);
  int align = rtl ? ALIGN_RIGHT : ALIGN_LEFT, rich = cine_rich(b);
  gfx_opacity_push(b->heroA.v);
  meta_draw_p(&hl->mp, x, y, WHITE_A(230), align);
  float ny = y + 44;
  if (v->desc[0]) {
    float plotX = rich ? 48.0f : x;
    float plotAnchor = rich && rtl ? plotX + CINE_RICH_W : plotX;
    int nl = text_draw_wrapped(v->desc, plotAnchor, ny, rich ? CINE_RICH_W : CINE_DESC_W,
                               rich ? CINE_RICH_LINES : 2, DESC_PX, 400, WHITE_A(210), 0, align, DESC_LH);
    ny += nl * DESC_LH;
  }
  /* Credits are intentionally omitted; keep the actions fixed below the synopsis rather than following its length. */
  float actionsY = rich ? fmaxf(y + CINE_RICH_ACTION_Y, ny + 48.0f) : ny;
  if (rich)
    cine_actions_draw(b, actionsY);
  gfx_opacity_pop();
  return actionsY;
}
#define CROP_LOGO_W 260
#define CROP_LOGO_H 88
/* a poster card's logo (drawn 260 px wide): metahub's small one (299 px, 60-90 KB, from live.metahub: images.metahub's
   "small" is the 140-170 KB medium) and TMDB's 300 px one, not the 780 px / 300-500 KB PNG the open card needs */
static void url_swap(char *s, size_t cap, const char *from, const char *to) { /* the first `from` becomes `to` */
  char *p = strstr(s, from);
  size_t lf = strlen(from), lt = strlen(to), ls = strlen(s);
  if (!p || ls - lf + lt + 1 > cap)
    return;
  memmove(p + lt, p + lf, ls - (size_t)(p - s) - lf + 1);
  memcpy(p, to, lt);
}
static void card_logo_src(const Item *it, char *out, size_t cap) {
  logo_src(it, out, cap);
  url_swap(out, cap, "//images.metahub.space/logo/", "//live.metahub.space/logo/");
  url_swap(out, cap, "metahub.space/logo/medium/", "metahub.space/logo/small/");
  url_swap(out, cap, "image.tmdb.org/t/p/w500/", "image.tmdb.org/t/p/w300/");
}
/* a poster card cut from its wide picture: the title's logo at its foot (as Netflix's), over a soft shade; the name
   when there is no logo. Only over the cut picture (a card that fell back to its poster has its own words) */
static void crop_logo(const Item *it, const CardPrep *cp, float x, float y, float w, float h, float a) {
  if (!cp || !cp->crop || a <= 0.01f)
    return;
  char lu[512];
  card_logo_src(it, lu, sizeof lu);
  if (!(img_shaped_loaded(cp->art, (int)w, (int)h, CARD_R, 3) ||
        img_shaped_loaded(cp->pre, (int)w, (int)h, CARD_R, 3))) {
    if (lu[0] && img_seen_shaped(cp->art, (int)w, (int)h, CARD_R, 3) &&
        img_seen_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1))
      img_ahead_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0,
                       -1); /* a return: the logo is asked with its picture, not after it */
    return;
  }
  int rtl = app_rtl();
  float lw, lh;
  GLuint lt;
  gfx_rrect_v(x, y + h * 0.5f, w, h * 0.5f, CARD_R, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, (int)(175 * a)));
  float asp = 0;
  if (lu[0] && !img_shaped_loaded(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1) &&
      img_back_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1))
    img_ahead_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1); /* shown before: back at once, not when idle */
  lt = lu[0] && (img_idle() || img_shaped_loaded(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1) ||
                 img_back_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1))
           ? img_get_sized(lu, CROP_LOGO_W, CROP_LOGO_H, &asp)
           : 0; /* (asked while nothing
                                                                                                     waits) */ /* (a quarter of the open card's: a row of them) */
  fill_logo((lt && asp > 0 && gfx_tex_fade(lt) >= 1) || (!(lt && asp > 0) && (!lu[0] || img_failed(lu))));
  if (lt && asp > 0) {
    lw = w - 40;
    lh = lw / asp;
    if (lh > 110) {
      lh = 110;
      lw = lh * asp;
    }
    gfx_image(lt, rtl ? x + w - 20 - lw : x + 20, y + h - 22 - lh, lw, lh, 0, WHITE_A((int)(255 * a)), 0, 0, 1, 1);
  } else if (!lu[0] || img_failed(lu))
    text_draw(it->name, rtl ? x + w - 20 : x + 20, y + h - 22 - text_line_height(28), 28, 600, WHITE_A((int)(255 * a)),
              -0.2f, w - 40, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
}
/* the open card's own logo and badges (cinematic Home) */
static void cine_card_art(const Item *it, float ox, float cy, float ow, float ch, float ek, int rtl) {
  gfx_rrect_v(ox, cy + ch * 0.45f, ow, ch * 0.55f, CARD_R, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, (int)(190 * ek)));
  char lu[512];
  logo_src(it, lu, sizeof lu);
  float lw, lh;
  GLuint lt;
  if (logo_fit(lu, 360, 130, &lw, &lh, &lt))
    gfx_image(lt, rtl ? ox + ow - 28 - lw : ox + 28, cy + ch - 28 - lh, lw, lh, 0, WHITE_A((int)(255 * ek)), 0, 0, 1,
              1);
  else if ((!lu[0] || img_failed(lu)) && it->name[0])
    text_draw_wrapped(it->name, ox + 28, cy + ch - 28 - 2 * 44, ow - 56, 2, 40, 700, WHITE_A((int)(255 * ek)), -0.4f,
                      rtl ? ALIGN_RIGHT : ALIGN_LEFT,
                      44); /* no logo: the title in words (an anime without fanart, an Indian film metahub has no
                              logo for: the open card showed a picture and no name) */
  int bd = recs_badges(it);
  float bx = rtl ? ox + 22 : ox + ow - 22, byy = cy + ch - 22 - 42;
  for (int k = 0; k < 2; k++) {
    int on = k == 0 ? (bd & RECS_LOVE) : (bd & RECS_NEW);
    if (!on)
      continue;
    const char *t = T(k == 0 ? "We think you'll love this" : "Recently added");
    float tw = text_width(t, 21, 600, 0), w = tw + 62;
    float px = rtl ? bx : bx - w;
    gfx_rrect(px, byy, w, 42, 10, RGBA(18, 18, 20, (int)(220 * ek)));
    gfx_rrect(px + 12, byy + 10, 22, 22, 5,
              k == 0 ? RGBA(0xe8, 0xb0, 0x4a, (int)(255 * ek)) : RGBA(0xe5, 0x48, 0x4d, (int)(255 * ek)));
    text_draw(t, px + 44, byy + (42 - text_line_height(21)) / 2, 21, 600, WHITE_A((int)(255 * ek)), 0, 0, ALIGN_LEFT);
    byy -= 50;
  }
}
/* a Top 10 numeral: an outline (the number in light ink at eight offsets, then in the page colour on top) */
static void rank_draw(int n, float x, float y, float h) {
  char s[4];
  snprintf(s, sizeof s, "%d", n);
  int px = (int)(h * 0.92f);
  float lh = text_line_height(px), ty = y + h - lh * 0.86f;
  static const float o[8][2] = { { -4, 0 }, { 4, 0 }, { 0, -4 }, { 0, 4 }, { -3, -3 }, { 3, -3 }, { -3, 3 }, { 3, 3 } };
  for (int i = 0; i < 8; i++)
    text_draw(s, x + o[i][0], ty + o[i][1], px, 800, WHITE_A(150), -8, 0, ALIGN_RIGHT);
  text_draw(s, x, ty, px, 800, RGB(0x12, 0x12, 0x14), -8, 0, ALIGN_RIGHT);
}
#if SB_WINDOWED
static void spot_focus(int a, int c) {
  (void)a;
  (void)c;
  Board *b = cur();
  if (!b || !spotk(b) || !b->nfeat)
    return;
  topnav_leave();
  if (spotOn(b))
    return;
  b->featOn = 1;
  b->billBtn = 0;
  hero_soon(b, 150);
  feat_arm(b);
}
#endif
static void hero_draw(Board *b) {
  if (b->cine) {
    if (b->bill)
      bill_draw(b);
    return;
  } /* the cinematic Home: the billboard; the rows draw their own details */
  if (spot1(b) && b->spotA.v > 0.001f)
    gfx_alpha_tex(scrim_tex(), 260, 170, SB_W - 520, 460,
                  RGBA(18, 18, 20, (int)(255 * b->spotA.v))); /* painted once, one quad */
  if (spot1(b))
    dots_draw(b);
#if SB_WINDOWED
  if (spot1(b) && b->nfeat) {
    hit_add(260, 170, SB_W - 520, 460, spot_focus, NULL, 0, 0);
    if (!spotOn(b))
      hit_peek_last();
  } /* a desktop: the spotlight is clicked (from the rows: brought back first) */
#endif
  if (!b->heroSet)
    return;
  float a = b->heroA.v;
  if (a <= 0.001f && !(spot1(b) && b->heroSpot))
    return;
  /* first launch: the hero rises 18 px and fades in (no delay) */
  float rv = app_reveal_x(0, 0.5f), ry = 18 * (1 - ease_apply(EASE_WEB, rv)),
        ra = ease_apply(EASE_CSS_EASE, app_reveal_x(0, 0.45f));
  if (spot1(b)) {
    gfx_opacity_push(ra);
    gfx_offset_push(0, ry);
    hero_draw_disc(b, a);
    gfx_offset_pop();
    gfx_opacity_pop();
    return;
  }
  if (a <= 0.001f)
    return;
  gfx_opacity_push(a * ra);
  gfx_offset_push(0, ry);
  int rtl = app_rtl();
  float x = rtl ? SB_W - HERO_X : HERO_X, y = HERO_Y;
  int align = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  HeroView *v = &b->view;
  HeroLay *hl = hero_lay(b);
  float lw, lh;
  GLuint lt;
  if (logo_fit(v->logo, 480, 150, &lw, &lh, &lt)) {
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", b->hero.id);
    sx_image(sk, lt, rtl ? x - lw : x, y, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v)), 0, 0, 1, 1);
    y += lh;
  } /* a little smaller: the rows get room */
  else {
    int lines = v->wait ? hl->homeName
                        : sx_text_wrapped(hero_key(b), v->name, x, y, HERO_W, 2, 76, 700, WHITE_A(255), -1.2f, align,
                                          76 * 1.04f);
    y += lines * 76 * 1.04f;
  } /* text art on its way: the name waits unseen */
  y += 20;
  meta_draw_p(&hl->mp, x, y, WHITE_A(255), align);
  y += text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34;
  y += 16;
  text_draw_wrapped(v->desc, x, y, HERO_W, 3, DESC_PX, 400, WHITE_A(204), 0, align, DESC_LH);
  gfx_offset_pop();
  gfx_opacity_pop();
}

/* ---- the screen ---- */
static void board_enter_k(Board *b) {
  if (getenv("SB_TABLOG") && (b->kind == 0 || b->dtype == 1 || b->dtype == 2 || b->dtype == 4))
    b->tabReadyAt = app_now();
  int fresh =
          !b->built || (b->kind == 0 && (b->libVer != lib_version() || b->recsVer != recs_version())) || kind_stale(b),
      keep = b->n > 0;
  if (fresh) {
    b->built = 1;
    b->libVer = lib_version();
    load_catalog_rows(b, b->kind == 1, keep);
    rows_window(b);
  }
  if (b->kind == 1)
    feat_fill(b); /* (the Shows / Movies billboard: its titles on their way before it can show) */
  if (spotk(b)) {
    feat_fill(b);
    feat_arm(b);
    if (spotOn(b) && (b->nfeat > 0 || b->featLoad)) {
      tween_set(&b->spotY, lay0(b) ? HOME_SPOT_DY : 144);
      tween_set(&b->rowsA, spot1(b) ? 0.5f : 1);
      if (lay0(b)) {
        tween_set(&b->spotA, 1);
        tween_set(&b->topY, ROWS_TOP);
      }
    }
  } /* arriving on the spotlight: the rows start where they will rest (no slide down after) */
  if (app_splash_done)
    timer_start(&b->fade, 0.5f); /* every switch to this tab: the rows rise in one after another (row_in) */
#if SB_PRECISE_POINTER_NAV
  if (!b->pointerBrowse)
#endif
  for (int i = 0; i < b->n; i++) {
    slide_row(&b->rows[i]);
    tween_set(&b->rows[i].off, b->rows[i].off.to);
    tween_set(&b->rows[i].pos, b->rows[i].pos.to);
  }
#if SB_PRECISE_POINTER_NAV
  if (!b->pointerBrowse)
#endif
    tween_set(&b->hostY, 0);
  b->fastBg = 1;
  hero_soon(b, 70);
}
static void board_leave(void) {
  for (int i = 0; i < NBOARDS; i++) {
    Board *b = &boards[i];
    if (cur() == b)
      continue; /* another board: the last title leaves at once (its own will fade in) */
    tween_set(&b->heroA, 0);
    b->heroShown = 0;
    b->heroPhase = HP_IDLE;
    b->heroSet = 0;
    b->fadeHold = 0;
  }
}
static void enter_home(const void *p) {
  (void)p;
  board_leave();
  board_enter_k(&boards[0]);
}
int board_disc_type(void) {
  return boards[discBoard].dtype;
}
/* selects the board SCR_DISC shows; the other tabs' boards keep their rows (Shows -> Movies -> Shows builds nothing) */
void board_disc_type_set(int t) {
  int bi = t == 2 ? 3 : t == 3 ? B_CATALOGUE : t == 4 ? B_ANIME : 1;
  discBoard = bi;
  catFilterFocus = -1;
  catPanelOpen = 0;
  Board *b = &boards[bi];
  if (b->dtype == t)
    return;
  b->dtype = t; /* (only the Shows board, first used by the phones' mix, ever changes its kind) */
  for (int i = 0; i < b->n; i++)
    row_clear(&b->rows[i]);
  b->n = 0;
  b->gen++;
  b->rowIdx = 0;
  b->built = 0;
  b->nfeat = 0;
  b->featLoad = 0;
  b->bill = 0;
  b->featOn = 0;
  b->featIdx = 0;
  b->heroSet = 0;
}
static void enter_disc(const void *p) {
  (void)p;
  board_leave();
  if (discBoard == B_ANIME && boards[B_ANIME].built)
    anime_page_open();
  board_enter_k(&boards[discBoard]);
}
static void enter_col(const void *p) {
  if (p) {
    colFolder = *(const ColFolder *const *)p;
    boards[2].built = 0;
  }
  board_leave();
  board_enter_k(&boards[2]);
}
static unsigned colGen;
unsigned board_col_gen(void) {
  return colGen;
}
void board_col_tick(void) {
  static int once;
  if (!once) {
    once = 1;
    if (getenv("SB_HTTPDLOG")) {
      char u[600];
      httpd_url("/collections", u, sizeof u);
      fprintf(stderr, "[httpd] %s\n", u);
    }
  }
  char *t = httpd_take_collections();
  if (!t)
    return;
  if (*t)
    colstore_import(t);
  else
    colstore_clear();
  free(t);
  colGen++;
  boards[1].built = boards[B_CATALOGUE].built = 0;
  if (SCR == SCR_DISC)
    board_rebuild();
}
static int board_key(Board *b, int k);
static int key_col(int k) {
  return board_key(&boards[2], k);
}
/* the next page when the focus is a few cards from the row's end (the official apps load a catalog's pages the same
   way, with skip); a page that brings nothing new, a 404 or hasMore false ends it; a failed one is asked again later */
static void on_page(ItemList *l, int more, void *ud) {
  uintptr_t t = (uintptr_t)ud;
  Board *b = &boards[(t >> 28) & 7];
  int row = t & 63;
  unsigned gen = (t >> 6) & 0x3fffff;
  if ((b->gen & 0x3fffff) != gen || row >= b->n) {
    itemlist_free(l);
    return;
  }
  Row *r = &b->rows[row];
  if (!r->paging) {
    itemlist_free(l);
    return;
  }
  r->paging = 0; /* the row was filled again meanwhile */
  if (!l) {
    r->pageAt = app_now() + 10;
    return;
  }
  int add = 0;
  Item *grow = realloc(r->items.items, (size_t)(r->items.n + l->n) * sizeof(Item));
  if (grow) {
    r->items.items = grow;
    for (int i = 0; i < l->n; i++) {
      int dup = 0;
      for (int k = 0; k < r->items.n && !dup; k++)
        dup = !strcmp(r->items.items[k].id, l->items[i].id);
      if (!dup && l->items[i].id[0])
        r->items.items[r->items.n++] = l->items[i], add++;
    }
  }
  r->skipAt += l->total;
  if (!l->total || !add || more == 0 || r->items.n >= SEEALL_AT)
    r->more = 0;
  static int slowLog = -1;
  if (slowLog < 0)
    slowLog = getenv("SB_SLOWLOG") != NULL;
  if (slowLog)
    fprintf(stderr, "[cat] page of %s: %d new, %d in the row%s\n", r->title, add, r->items.n,
            r->more ? "" : " (the end)");
  itemlist_free(l);
}
static void on_home_page(ItemList *l, int more, void *ud) {
  void *reply = home_reply(ud);
  if (reply)
    on_page(l, more, reply);
  else
    itemlist_free(l);
}
static void row_more(Board *b, int ri) {
  if (ri < 0 || ri >= b->n)
    return;
  Row *r = &b->rows[ri];
  int col = r->col;
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    col = (int)r->pos.v;
#endif
  if (!r->more || r->paging || r->items.n - col > 8 || app_now() < r->pageAt)
    return;
  r->paging = 1;
  sb_catalog_page(&r->def, r->skipAt, r->lazyHome ? on_home_page : on_page,
                  r->lazyHome ? (void *)r->homeRequest : tok(b, ri));
}
static void move_h(Board *b, int dir) {
  Row *r = &b->rows[b->rowIdx];
  int old = r->col;
  r->col = dir > 0 ? (r->col < col_last(r) ? r->col + 1 : r->col) : (r->col > 0 ? r->col - 1 : 0);
  if (r->col == old) {
    if (dir > 0)
      row_more(b, b->rowIdx);
    nudge_start(&r->nudge, dir > 0 ? K_RIGHT : K_LEFT);
    return;
  } /* the row's end (a row that came back after being dropped has its first page only: the next one is asked here) */
  slide_row(r);
  hero_soon(b, 150);
  row_more(b, b->rowIdx);
}
static void spot_leave(Board *b) {
  b->featOn = 0;
  b->featAt = 0;
  if (b->scoped[0]) {
    b->scoped[0] = 0;
    accent_scope(NULL, NULL, NULL);
  }
}
#if SB_PRECISE_POINTER_NAV
static float home_rows_start(const Board *b) {
  return b->pointerBase + b->hostY.v;
}

static int home_visible_row(const Board *b) {
  float y = home_rows_start(b);
  int last = 0;
  for (int i = 0; i < b->n; i++) {
    const Row *r = &b->rows[i];
    if (r->hidden)
      continue;
    if (y + row_h(r) * 0.65f > CINE_TOP)
      return i;
    y += row_h(r);
    last = i;
  }
  return last;
}

static void home_bound_scroll(Board *b) {
  float total = 0;
  for (int i = 0; i < b->n; i++)
    if (!b->rows[i].hidden)
      total += row_h(&b->rows[i]);
  float bottom = fmaxf(0, b->pointerBase + total - SB_H);
  tween_set(&b->hostY, fmaxf(-bottom, fminf(0, b->hostY.v)));
}

void board_home_keyboard(void) {
  Board *b = &boards[0];
  if (SCR != SCR_HOME || !b->pointerBrowse)
    return;
  int row = home_visible_row(b);
  b->pointerBrowse = 0;
  if (spotOn(b) && b->hostY.v > -180)
    return;
  spot_leave(b);
  if (row >= b->n)
    return;
  b->rowIdx = row;
  Row *r = &b->rows[row];
  int last = col_last(r);
  r->col = last < 0 ? 0 : (int)clampf(ceilf(r->pos.v), 0, last);
  slide_row_k(r, 1);
  hero_soon(b, 70);
}
#endif

/* ---- no connection ---- */
/* Home, Shows or Movies when the network is what is missing: every catalogue came back empty, nothing but the local
   rows (Continue Watching, My List) is there, and the last requests all failed to connect. Returns why (NET_WHY_*),
   else 0; *retrying: Try again was pressed a moment ago and the answers have not come yet */
static int board_offline(const Board *b, int *retrying) {
  if (retrying)
    *retrying = 0;
  if (!b->built || !(b->kind == 0 || (b->kind == 1 && (b->dtype == 1 || b->dtype == 2))))
    return 0;
  int defs = 0, pending = 0;
  for (int i = 0; i < b->n; i++) {
    const Row *r = &b->rows[i];
    if (r->recsIdx >= 0 && !r->hidden)
      return 0;
    if (!r->hasDef)
      continue;
    defs++;
    if (!r->resolved)
      pending++;
    else if (!r->hidden && r->items.n)
      return 0;
  }
  if (!defs)
    return 0;
  if (b->retryAt > 0 && app_now() - b->retryAt < 5 && retrying && pending) {
    *retrying = 1;
    return NET_WHY_CONNECT;
  }
  return pending ? 0 : net_link_down();
}
static void board_retry(Board *b) {
  net_link_reset();
  b->retryAt = app_now();
  b->built = 0;
  board_enter_k(b);
}
static void offline_focus(int a, int c) {
  (void)a;
  (void)c;
  Board *b = cur();
  if (b)
    b->errOn = 1;
}
static void offline_click(int a, int c) {
  (void)a;
  (void)c;
  Board *b = cur();
  if (b && board_offline(b, NULL))
    board_retry(b);
}
/* what the card says under its title: the reason, in words the TV's owner can act on */
static const char *offline_reason(int why) {
  return why == NET_WHY_NAME      ? T("The TV cannot find the servers. Check the network and its DNS settings.")
         : why == NET_WHY_TIMEOUT ? T("The network answers too slowly. Check the Wi-Fi signal, then try again.")
         : why == NET_WHY_SECURE  ? T("The secure connection failed. Check the date and time of the TV.")
                                  : T("The connection failed. Check that the network works on this TV.");
}
/* under the last row (or in the middle of an empty Home): the title, the reason, the button */
static void offline_draw(Board *b, float y) {
  int retrying = 0, why = board_offline(b, &retrying);
  if (!why) {
    b->errOn = 0;
    return;
  }
  if (first_visible_row(b, 0, 1) < 0 && !topNav.active && !spotOn(b))
    b->errOn = 1; /* nothing else to focus: the button has it */
  float cy = y + 70 < SB_H * 0.36f ? SB_H * 0.36f : y + 70;
  if (cy > SB_H - 330)
    cy = SB_H - 330;
  text_draw(T("No connection"), SB_W / 2, cy, 44, 700, WHITE_A(235), 0, SB_W - 96, ALIGN_CENTER);
  text_draw_wrapped(retrying ? "" : offline_reason(why), SB_W / 2, cy + 74, 960, 3, 28, 400, WHITE_A(160), 0,
                    ALIGN_CENTER, 40);
  const char *lbl = retrying ? T("Trying again…") : T("Try again");
  float bw = text_width(lbl, 30, 600, 0) + 96, bh = 72, bx = (SB_W - bw) / 2, by = cy + 196;
  hit_add(bx, by, bw, bh, offline_focus, offline_click, 0, 0);
  gfx_rrect(bx, by, bw, bh, bh / 2, b->errOn ? WHITE_A(240) : WHITE_A(36));
  text_draw(lbl, SB_W / 2, by + (bh - text_line_height(30)) / 2, 30, 600, b->errOn ? BLACK_A(230) : WHITE_A(210), 0, bw,
            ALIGN_CENTER);
}
static int board_key(Board *b, int k) {
#if SB_PRECISE_POINTER_NAV
  if (k == K_BACK && b->pointerBrowse) {
    b->pointerBrowse = 0;
    if (spotk(b) && b->nfeat) {
      b->featOn = 1;
      b->billBtn = 0;
      feat_arm(b);
    }
    int first = first_visible_row(b, 0, 1);
    b->rowIdx = first >= 0 ? first : 0;
    hero_soon(b, 70);
    return 1;
  }
#endif
  if (cat_filter_mode(b) == 2 && catPanelOpen) { /* controls first, then Reset Filters and Close */
    cat_filter_ready(b);
    if (k == K_UP)
      cat_panel_move(b, -1);
    else if (k == K_DOWN)
      cat_panel_move(b, 1);
    else if (k == K_LEFT && catFilterFocus == 2) {
      catFilterFocus = 1; /* leave the list without applying its pending choice */
      sound_focus();
    } else if (k == K_LEFT && (catFilterFocus == 0 || catFilterFocus == 1))
      cat_filter_step(b, -1); /* previous Type/Catalogue value */
    else if (k == K_OK) {
      if (catFilterFocus == 0 || catFilterFocus == 1)
        cat_filter_step(b, 1);
      else if (catFilterFocus == 2 && catGenreN > 1) {
        if (catGenrePending != catFilterGenre) {
          catFilterGenre = catGenrePending;
          cat_filter_rebuild(b);
          sound_focus();
        }
      } else if (catFilterFocus == 3)
        cat_panel_reset(b);
      else if (catFilterFocus == 4)
        cat_panel_close();
    } else if (k == K_RIGHT || k == K_BACK)
      cat_panel_close();
    return 1;
  }
  if (cat_filter_mode(b) == 1 && catFilterFocus >= 0) {
    cat_filter_ready(b);
    if (k == K_LEFT || k == K_RIGHT) { /* between the controls (the bar is drawn left to right in every language) */
      cat_filter_move(k == K_RIGHT ? 1 : -1);
      return 1;
    }
    if (k == K_OK) { /* the next choice of the focused one */
      cat_filter_step(b, 1);
      return 1;
    }
    if (k == K_DOWN || k == K_BACK) {
      catFilterFocus = -1;
      sound_focus();
      return 1;
    }
    if (k == K_UP) {
      catFilterFocus = -1;
      topnav_focus();
      return 1;
    }
    return 1;
  }
  if (b->actionFocus && !cine_actions_ready(b))
    b->actionFocus = 0; /* the row or title changed while the strip had focus */
  if (b->actionFocus) {
    int idx = b->actionFocus - 1;
    if (k == K_BACK) {
      b->actionFocus = 0;
      sound_focus();
    } else if (k == K_LEFT) {
      if (idx > 0) {
        b->actionFocus = idx; /* move to the previous button in the horizontal row */
        sound_focus();
      }
    } else if (k == K_RIGHT) {
      if (idx < 3) {
        b->actionFocus = idx + 2; /* move to the next button in the horizontal row */
        sound_focus();
      }
    } else if (k == K_UP) {
      b->actionFocus = 0; /* return to the selected poster */
      sound_focus();
    } else if (k == K_DOWN) {
      int n = first_visible_row(b, b->rowIdx + 1, 1);
      if (n >= 0) {
        b->actionFocus = 0;
        b->rowIdx = n;
        hero_soon(b, 150);
      } else
        nudge_start(&b->rows[b->rowIdx].nudge, K_DOWN);
    } else if (k == K_OK || k == K_PLAY || k == K_PLAYPAUSE) {
      const Item *it = focused_of(b);
      if (it)
        detail_board_action(it, k == K_OK ? idx : DETAIL_BOARD_PLAY);
    }
    return 1;
  }
  if (spotOn(b) && lay0(b)) { /* the billboard: Play / More info; past them, the next or previous title */
    if (k == K_RIGHT) {
      if (b->billBtn == 0)
        b->billBtn = 1;
      else {
        b->billBtn = 0;
        feat_go(b, 1);
      }
      sound_focus();
      return 1;
    }
    if (k == K_LEFT) {
      if (b->billBtn == 1)
        b->billBtn = 0;
      else
        feat_go(b, -1);
      sound_focus();
      return 1;
    }
    if (k == K_DOWN) {
      if (b->n) {
        int n = first_visible_row(b, 0, 1);
        spot_leave(b);
        b->rowIdx = n >= 0 ? n : 0;
        hero_soon(b, 150);
      }
      return 1;
    }
    if (k == K_UP) {
      topnav_focus();
      return 1;
    }
    if (k == K_OK) {
      const Item *it = focused_of(b);
      if (!it)
        return 1;
      if (b->billBtn == 1) {
        app_open_item(it);
        return 1;
      }
      DetailParams p;
      memset(&p, 0, sizeof p);
      p.it = *it;
      p.openStreams = 1;
      app_go(SCR_DETAIL, &p, 0);
      return 1;
    } /* Play: its streams (one-click best picks on its own when on) */
    if (k == K_PLAY || k == K_PLAYPAUSE) {
      const Item *it = focused_of(b);
      if (it) {
        DetailParams p;
        memset(&p, 0, sizeof p);
        p.it = *it;
        p.openStreams = 1;
        app_go(SCR_DETAIL, &p, 0);
      }
      return 1;
    }
    return k != K_BACK;
  }
  if (spotOn(b)) {
    feat_fill(b);
    if (k == K_LEFT || k == K_RIGHT) {
      feat_go(b, k == K_RIGHT ? 1 : -1);
      sound_focus();
      return 1;
    } /* a move by hand taps; the dots stepping by themselves do not */
    if (k == K_DOWN) {
      if (b->n) {
        int n = first_visible_row(b, 0, 1);
        spot_leave(b);
        b->rowIdx = n >= 0 ? n : 0;
        hero_soon(b, 150);
      }
      return 1;
    }
    if (k == K_UP) {
      topnav_focus();
      return 1;
    }
    if (k == K_OK) {
      const Item *it = focused_of(b);
      if (it)
        app_open_item(it);
      return 1;
    }
    return k != K_BACK;
  }
  int offWhy = board_offline(b, NULL);
  if (!offWhy)
    b->errOn = 0;
  if (offWhy && b->errOn) { /* the offline card's button */
    if (k == K_OK)
      board_retry(b);
    else if (k == K_UP) {
      int n = first_visible_row(b, b->n - 1, -1);
      b->errOn = 0;
      if (n >= 0)
        b->rowIdx = n;
      else
        topnav_focus();
    } else if (k == K_BACK) {
      b->errOn = 0;
      return 0;
    }
    return 1;
  }
  if (offWhy && k == K_DOWN && first_visible_row(b, b->rowIdx + 1, 1) < 0) {
    b->errOn = 1;
    sound_focus();
    return 1;
  } /* (past the last row: the button) */
  if (!b->n || b->rowIdx >= b->n) {
    if (k == K_UP)
      topnav_focus();
    return k != K_BACK;
  } /* (no rows: Back still leaves) */
  Row *r = &b->rows[b->rowIdx];
  row_load(r); /* (the window has it loaded already: this is for a focus that landed some other way) */
  if (k == K_RIGHT)
    move_h(b, 1);
  else if (k == K_LEFT) {
    if (cat_filter_mode(b) == 2 && r->col <= 0 && !app_key_held())
      cat_panel_open(b); /* the docked filter panel takes Left before the upstream top-navigation shortcut */
    else if (r->col <= 0 && !app_key_held() &&
             (b->kind == 1 && (b->dtype == 1 || b->dtype == 2)))
      topnav_focus(); /* Shows, Movies: past the first card, the menu, from any row (a held Left stops there) */
    else
      move_h(b, -1);
  } else if (k == K_DOWN) {
    if (cine_actions_ready(b)) {
      b->actionFocus = 1; /* Down from the selected card enters Play */
      sound_focus();
      return 1;
    }
    int n = first_visible_row(b, b->rowIdx + 1, 1);
    if (n >= 0) {
      b->rowIdx = n;
      hero_soon(b, 150);
    } else
      nudge_start(&r->nudge, K_DOWN);
  } else if (k == K_UP) {
    if (cat_filter_mode(b) == 1 && catFilterFirstRow >= 0 && b->rowIdx <= catFilterFirstRow) {
      catFilterFocus = 0;
      sound_focus();
    } else {
      int n = first_visible_row(b, b->rowIdx - 1, -1);
      if (n >= 0) {
        b->rowIdx = n;
        hero_soon(b, 150);
      } else if (spotk(b) && b->nfeat) {
        b->featOn = 1;
        b->billBtn = 0;
        hero_soon(b, 150);
        feat_arm(b);
      } else
        topnav_focus();
    }
  } else if (k == K_OK) {
    const Item *it = focused_of(b);
    if (it)
      app_open_item(it);
    else if (r->ntiles && r->col < r->ntiles) {
      const ColFolder *f = &r->tiles[r->col];
      app_go(SCR_COL, &f, 0);
    } else if (see_all(r) && r->col == r->items.n)
      see_all_open(r);
  } else if (k == K_BACK) {
    if (lay0(b) && b->bill && b->nfeat) {
      int n = first_visible_row(b, 0, 1);
      b->rowIdx = n >= 0 ? n : 0;
      b->featOn = 1;
      b->billBtn = 0;
      hero_soon(b, 150);
      feat_arm(b);
    } /* Back from the rows: to the top, the billboard back in view, the focus going up to the bar (as Netflix) */
    return 0;
  }
  return 1;
}
static int key_home(int k) {
  return board_key(&boards[0], k);
}
static int key_disc(int k) {
  return board_key(&boards[discBoard], k);
}
static const Item *focused_cur(void) {
  Board *b = cur();
  if (b && (b->actionFocus || (catFilterFocus >= 0 && cat_filter_visible(b))))
    return NULL; /* app.c otherwise captures OK as a card press before board_key can handle the focused control */
  return b ? focused_of(b) : NULL;
}
/* the pointer on a card: the highlight moves there, the row follows as for the arrows */
static void card_focus(int r, int c) {
  Board *b = cur();
  if (!b || r >= b->n)
    return;
  b->actionFocus = 0;
  Row *row = &b->rows[r];
  if (c > col_last(row))
    return;
  int was = topNav.active;
  if (!was && !spotOn(b) && r == b->rowIdx && c == row->col)
    return;
  if (app_scroll_hold() && (spotOn(b) || r != b->rowIdx))
    return; /* a desktop's hover stays in the row in view (the others are only peeking) */
  topnav_leave();
  if (spotOn(b))
    spot_leave(b);
  if (r == b->rowIdx) {
    row->col = c;
    slide_row(row);
  } else {
    b->rowIdx = r;
    row->col = c;
    slide_row(row);
  }
  hero_soon(b, 150);
  row_more(b, r);
}
static void card_open_tick(Board *b, float dt) {
  const Row *r = b->rowIdx < b->n ? &b->rows[b->rowIdx] : NULL;
  int here = r && r->col < r->items.n && focusOn(b) && !app_overlay;
  if (here && b->exp.to >= 1 && b->expRow != b->rowIdx && !r->wide && !r->ntiles) {
    b->expRow = b->rowIdx;
    b->expCol = r->col;
    tween_set(&b->exp, 0);
    tween_to(&b->exp, 1, 0.2f, EASE_STD);
  } /* up or down from an open card: the new row's first place opens as the rows move (as Netflix's) */
  if (here && b->cine && !r->wide && !r->ntiles) {
    b->expRow = b->rowIdx;
    b->expCol = r->col;
    if (b->exp.v < 1 || b->exp.to < 1)
      tween_set(&b->exp, 1);
    return;
  } /* the cinematic Home's poster rows: the first place is open the moment the row has the focus (slot_row) */
  int along = here && b->exp.to >= 1 && b->expRow == b->rowIdx && !r->wide;
  if (along)
    b->expCol = r->col; /* as Netflix's: along the row the first place stays open (row_lay passes it on) */
  if (b->exp.v > 0.001f && (!here || b->expRow != b->rowIdx || b->expCol != r->col))
    tween_set(&b->exp, 0); /* moved: shut at once, the row must not lag behind the remote */
  if (here && (along || app_trailer_idle() > (b->cine ? cine_open_after() : CARD_OPEN_AFTER)) &&
      (b->cine || strcmp(store_get("bgTrailer", "true"),
                         "false"))) { /* (the setting read only once it could matter: not every frame) */
    if (b->exp.to < 1) {
      b->expRow = b->rowIdx;
      b->expCol = r->col;
      tween_to(&b->exp, 1, 0.28f, EASE_STD);
    }
  } else if (b->exp.to > 0)
    tween_set(&b->exp, 0);
  tween_tick(&b->exp, dt);
}
/* the Anime tab, once a frame: the Kitsu meta that came put into the cards, the details asked ahead of the focus, the
   plan looked at again (the taste or AniList's state moved: the rows are made again, only while the focus is at the
   top) */
static int ani_patch(Item *it) {
  return strncmp(it->id, "anilist:", 8) == 0 && anime_meta_apply(it);
}
static void ani_tick(Board *b) {
  double now = app_now();
  if (anime_meta_version() != aniMetaV) {
    aniMetaV = anime_meta_version();
    for (int i = 0; i < b->n; i++) {
      Row *r = &b->rows[i];
      if (!r->poster && !r->alIdx1)
        continue;
      for (int c = 0; c < r->items.n; c++)
        ani_patch(&r->items.items[c]);
    }
    for (int i = 0; i < b->nfeat; i++)
      ani_patch(&b->feat[i]);
    if (b->heroSet && ani_patch(&b->hero))
      b->heroVer++;
  }
  if (anime_map_version() !=
      aniMapV) { /* new AniList -> IMDb pairs: the cards that waited for them are made Shows cards */
    aniMapV = anime_map_version();
    for (int i = 0; i < b->n && i < MAXROWS; i++)
      aniDirty[i] = b->rows[i].alIdx1 && aniPlan[b->rows[i].alIdx1 - 1].src != AS_LIST;
    aniFeatTodo = b->nfeat >= 32 ? ~0u : (1u << b->nfeat) - 1;
  }
  for (int i = 0; i < b->n && i < MAXROWS; i++) {
    Row *r = &b->rows[i];
    if (!aniDirty[i] || i == b->rowIdx) /* (not under the focus: no card vanishes there) */
      continue;
    /* (the rows next to the focus have details out by position: only rewritten in place there; folded later, once
       the focus is further away) */
    int near = i >= b->rowIdx - 1 && i <= b->rowIdx + 1;
    if (near && aniDirty[i] == 2)
      continue;
    aniDirty[i] = near ? 2 : 0;
    if (r->items.n > 0 && anime_page_map_list_k(&r->items, !near)) {
      prep_free(r);
      r->hidden = !r->items.n;
      if (r->col >= r->items.n)
        r->col = r->items.n ? r->items.n - 1 : 0;
    }
  }
  if (aniFeatTodo) {
    int ch = 0;
    for (int i = 0; i < b->nfeat && i < 32; i++)
      if ((aniFeatTodo & (1u << i)) && i != b->featIdx % b->nfeat) {
        aniFeatTodo &= ~(1u << i);
        ItemList one = { &b->feat[i], 1, 1 }; /* (no fold: each stays where it is) */
        ch |= anime_page_map_list(&one) > 0;
      }
    if (ch)
      logos_ahead(b, 1);
  }
  if (now < aniAskAt)
    return;
  aniAskAt = now + 0.25;
  if (recs_on())
    anime_taste_begin();
  if (!b->nfeat)
    ani_feat_fill(b); /* (its lists may have come since) */
  int mem = plat_mem_total_mb(), ahead = mem > 0 && mem <= 1200 ? 2 : 4;
  for (int ri = b->rowIdx - 2; ri <= b->rowIdx + 2 && ri < b->n; ri++) {
    if (ri < 0 || b->rows[ri].hidden || (!b->rows[ri].poster && !b->rows[ri].alIdx1))
      continue;
    Row *r = &b->rows[ri];
    int d1 = ri == b->rowIdx ? r->col + ahead : r->col + 2;
    for (int c = ri == b->rowIdx && r->col > 0 ? r->col - 1 : r->col; c <= d1 && c < r->items.n; c++)
      anime_meta_ask(r->items.items[c].type, r->items.items[c].id);
  }
  if (aniLogAt && now >= aniLogAt) {
    aniLogAt = 0;
    fprintf(stderr, "[anime] anilist: %d requests since the tab was first opened (%d rows)\n",
            anilist_request_count() - aniReq0, b->n);
  }
  if (now >= aniPlanAt) {
    aniPlanAt = now + 1;
    if (anime_page_sig() != aniSig && b->rowIdx <= 1 && !b->rows[b->rowIdx < b->n ? b->rowIdx : 0].col)
      board_rebuild();
  }
}
/* the tab goes off: its rows, billboard and what the page keeps are let go */
void board_anime_off(void) {
  Board *b = &boards[B_ANIME];
  for (int i = 0; i < b->n; i++)
    row_clear(&b->rows[i]);
  b->n = 0;
  b->gen++;
  b->rowIdx = 0;
  b->built = 0;
  b->nfeat = 0;
  b->featLoad = 0;
  b->bill = 0;
  b->featOn = 1;
  b->heroSet = 0;
  anime_page_close();
}
void board_anime_changed(void) {
  Board *typed[] = { &boards[1], &boards[3] };
  for (size_t i = 0; i < sizeof typed / sizeof *typed; i++) {
    Board *b = typed[i];
    itemlist_clear(&b->featM);
    itemlist_clear(&b->featS);
    b->featGen++;
    b->gen++;
    b->built = b->nfeat = b->featLoad = b->bill = 0;
  }
  boards[B_CATALOGUE].built = 0;
}
static void board_tick(float dt) {
  Board *b = cur();
  if (!b)
    return;
  if (b->kind == 1 && b->dtype == 4)
    ani_tick(b);
  if (kindb(b) && b->n && b->rows[b->rowIdx].hidden) {
    int first = first_visible_row(b, 0, 1);
    if (first >= 0) {
      b->actionFocus = 0;
      b->rowIdx = first;
      hero_soon(b, 0);
    }
  }
  if (b->tabReadyAt && first_cards(b, 1)) {
    static const char *const names[] = { "Home", "Shows", "Movies", "Catalogue", "Anime" };
    fprintf(stderr, "[tabs] %s first row ready in %.0f ms\n", names[b->dtype], (app_now() - b->tabReadyAt) * 1000);
    b->tabReadyAt = 0;
  }
  card_open_tick(b, dt);
  timer_tick(&b->fade, dt);
  nudge_tick(&b->nudge, dt);
  { /* For You's ids come in quietly after its page (no version bump, so nothing jumps under the remote): a row asked
       before its cards had ids stayed empty, or was left out of Home, until a key moved the focus. Once a second:
       fill the empty rows near the focus, and while the remote rests, take in rows that have cards now */
    static double nextFill;
    double now = app_now();
    if (now >= nextFill && (b->kind == 0 || (kindb(b) && b->fy))) {
      nextFill = now + 1.0;
      int onBoard = 0;
      for (int i = 0; i < b->n; i++) {
        Row *r = &b->rows[i];
        if (r->recsIdx < 0)
          continue;
        onBoard++;
        if (!r->items.n && abs(i - b->rowIdx) <= WIN_LOAD)
          row_load(r);
      }
      static unsigned took[NBOARDS], tookN[NBOARDS];
      int si = (int)(b - boards);
      if (app_idle() > 2.0f && (took[si] != recs_version() || tookN[si] < 3)) {
        int pg = b->kind == 0 ? 0 : b->dtype == 1 ? RECS_PG_SHOWS : RECS_PG_MOVIES, ready = 0, rk, cnt;
        char t[160];
        for (int i = 0, n = recs_rows_k(pg); i < n; i++)
          ready += recs_row_info_k(pg, i, t, sizeof t, &rk, &cnt) && cnt > 0;
        if (ready > onBoard) {
          if (took[si] != recs_version())
            tookN[si] = 0;
          took[si] = recs_version();
          tookN[si]++; /* (at most 3 times a page: the ids come in waves) */
          board_rebuild(); /* (in place: the focused row is kept) */
        }
      }
    }
  }
  if (b->kind == 0 || (b->kind == 1 && b->dtype)) {
    static unsigned ser[NBOARDS]; /* (each board its own: the one not on screen sees the change when it comes back) */
    int si = (int)(b - boards);
    if (store_serial() != ser[si]) {
      ser[si] = store_serial();
      int c = strcmp(store_get("homeLayout", "cinematic"), "classic") != 0;
      if (c != b->cine)
        board_rebuild();
    }
  } /* Settings > Home layout */
  if ((b->kind == 0 && b->recsVer != recs_version()) || kind_stale(b)) {
    b->recsVer = recs_version();
    board_rebuild(); /* (a tab's page just became ready, or changed: the rows swap in place, the focus row kept) */
  } else if (b->cwStale || (b->kind == 0 && b->libVer != lib_version())) {
    if (b->kind == 0)
      b->libVer = lib_version();
    Row *cw = board_cw_find(b);
    board_cw_refresh(b);
    if (cw && &b->rows[b->rowIdx] == cw) {
      if (cw->hidden) {
        int next = first_visible_row(b, b->rowIdx + 1, 1);
        if (next < 0)
          next = first_visible_row(b, b->rowIdx - 1, -1);
        if (next >= 0)
          b->rowIdx = next;
      }
      hero_soon(b, 70);
    }
  }
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse) {
    int row = home_visible_row(b);
    if (b->winRow != row) {
      b->winRow = row;
      rows_window(b);
    }
  } else
#endif
  if ((b->kind == 0 || kindb(b)) && b->winRow != b->rowIdx)
    rows_window(b); /* (the focused row changed) */
  if (lay0(b)) { /* the focused row's details make room under it; the rows dock under the bar */
    int fo = focusOn(b);
    for (int i = 0; i < b->n; i++)
      b->rows[i].extra = b->cine && fo && i == b->rowIdx && b->rows[i].items.n && !b->rows[i].wide && !b->rows[i].ntiles
                             ? (cine_rich(b) ? CINE_RICH_DET_H : CINE_DET_H)
                             : 0;
    int dock = b->cine && !spotOn(b) && !(b->bill && topNav.active && !b->rowIdx);
    tween_to(&b->topY, dock ? CINE_TOP + (cat_filter_band(b) ? CAT_FILTER_BAND : 0) : ROWS_TOP, 0.32f, EASE_WEB);
    tween_tick(&b->topY, dt);
  }
  if (spotk(b)) {
    int sp = spotOn(b), hs = b->heroSet && b->heroSpot;
    /* the rows lower and dim with the spotlight's face (it changes while the hero is invisible); its dots come with it
     */
    int rs = sp && (hs || b->nfeat > 0 || b->featLoad);
    /* (the spotlight coming, or its list on its way: lowered already, not after its title has loaded) */ /* the
                                                                                                             rows
                                                                                                             follow
                                                                                                             the
                                                                                                             focus
                                                                                                             at
                                                                                                             once:
                                                                                                             leaving
                                                                                                             the
                                                                                                             dots,
                                                                                                             they
                                                                                                             rise
                                                                                                             and
                                                                                                             light
                                                                                                             up with
                                                                                                             the
                                                                                                             poster's
                                                                                                             own
                                                                                                             focus,
                                                                                                             not
                                                                                                             after
                                                                                                             the
                                                                                                             hero
                                                                                                             has
                                                                                                             changed
                                                                                                           */
    tween_to(&b->spotY, rs ? (lay0(b) ? HOME_SPOT_DY : 144) : 0, 0.45f, EASE_WEB);
    tween_to(&b->rowsA, rs && spot1(b) ? 0.5f : 1, 0.28f, EASE_CSS_EASE);
    tween_to(&b->spotA, (lay0(b) ? sp : hs) ? 1 : 0, 0.4f, EASE_CSS_EASE);
    int dOn = sp && hs && b->nfeat;
    if (dOn != b->dotsWant) {
      b->dotsWant = dOn;
      b->dotsGo = app_now() + (dOn ? 0.1 : 0);
    } /* in after a 0.1 s pause */
    if (app_now() >= b->dotsGo)
      tween_to(&b->dotsA, dOn ? 1 : 0, dOn ? 0.35f : 0.3f, EASE_CSS_EASE);
    tween_tick(&b->dotsA, dt);
    tween_tick(&b->spotY, dt);
    tween_tick(&b->rowsA, dt);
    tween_tick(&b->spotA, dt);
    for (int i = 0; i < b->nfeat; i++) {
      tween_to(&b->dotW[i], i == b->featIdx % b->nfeat ? 34 : 10, 0.45f, EASE_SNAP);
      tween_tick(&b->dotW[i], dt);
    }
    /* the spotlight's colours only while it has the focus */
    if (b->scoped[0] && (!sp || topNav.active)) {
      b->scoped[0] = 0;
      accent_scope(NULL, NULL, NULL);
    } else if (sp && b->nfeat && !topNav.active && !b->scoped[0] && b->heroSet && b->heroSpot) {
      const Item *it = &b->hero;
      char pu[512], lu[512];
      accent_scope(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu));
      snprintf(b->scoped, sizeof b->scoped, "%s", it->id);
    }
    if (b->featAt && app_now() >= b->featAt) {
      b->featAt = 0;
      if (sp && !topNav.active) {
        BgtState bs = bgt_state();
        if (app_idle() < 3.5f ||
            (lay0(b) && (pace_period() > 20 || bs == BGT_WAIT || bs == BGT_LOAD || bs == BGT_SHOW)))
          feat_arm(b); /* (its preview plays to the end before the billboard turns) */
        else {
          if (lay0(b))
            b->billBtn = 0;
          feat_go(b, 1);
        }
      }
    }
  } /* (Home's billboard waits while frames run late) */
  if (b->heroPending && app_now() >= b->heroAt) {
    b->heroPending = 0;
    hero_apply(b);
  }
  hero_tick(b, dt);
  logos_ahead(b, 0);
  /* the rows above the focused one scroll out of the way and fade as they go (0.14 s); only the focused row and
     the next one are shown, a row coming into view fades in (0.28 s) */
  int fo = focusOn(b), vi = fo ? b->rowIdx : first_visible_row(b, 0, 1);
  if (vi < 0)
    vi = 0;
  float y = 0;
  if (fo)
    for (int i = 0; i < b->rowIdx; i++)
      if (!b->rows[i].hidden)
        y += row_h(&b->rows[i]);
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    home_bound_scroll(b);
  else
#endif
  {
    tween_to(&b->hostY, -y, 0.22f, EASE_ROW);
    tween_tick(&b->hostY, dt);
  }
  int nx = first_visible_row(b, vi + 1, 1);
  for (int i = 0; i < b->n; i++) {
    Row *r = &b->rows[i];
    if (r->closing) {
      float k = (float)((app_now() - r->closeAt) / 0.45);
      if (k >= 1) {
        r->closing = 0;
        r->hidden = 1;
        r->hk = 1;
      } else
        r->hk = 1 - ease_apply(EASE_CSS_EASE, k);
    }
    tween_tick(&r->off, dt);
    tween_tick(&r->pos, dt);
    focus_tick(&r->pop, dt);
    nudge_tick(&r->nudge, dt);
    int gone = i < vi, show = i == vi || i == nx;
    if (r->closing)
      tween_to(&r->a, 0, 0.4f, EASE_CSS_EASEOUT); /* (its last title fades out with it, not in a flash) */
    else if (gone)
      tween_to(&r->a, 0, 0.14f, EASE_CSS_EASEOUT);
    else
      tween_to(&r->a, show ? 1 : 0, 0.28f, EASE_CSS_EASE);
    tween_tick(&r->a, dt);
  }
}
/* the art a card shows: the translated poster when there is one (a card near the cursor holds its English poster
   back for up to 0.7 s while the translation is on its way) */
static const char *card_art(Row *r, const Item *it, int near, char *buf, size_t cap, int *hold, int *final) {
  *hold = 0;
  *final = 1;
  if (r->wide || !tmdb_wanted(it->id))
    return NULL;
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->poster && L->poster[0]) {
    snprintf(buf, cap, "%s", L->poster);
    char *p = strstr(buf, "/t/p/w500/");
    if (p)
      memcpy(p, "/t/p/w342/", 10);
    return buf;
  }
  if (!L)
    *final = 0; /* nothing known yet (or nothing at all): asked again each frame, as before */
  if (near && !L && app_now() - r->locAt < TMDB_WAIT_CARD && tmdb_state(it->type, it->id, 1) == TMDB_PENDING)
    *hold = 1;
  return NULL;
}
/* the cards' resolved pictures and words start again when the items, the lookups or the language change */
static void prep_check(Row *r) {
  int pc = poster_cards_crop();
  if (r->cp && r->ncp == r->items.n && r->cpGen == tmdb_generation() && r->cpLg == i18n_gen() && r->cpCrop == pc)
    return;
  if (r->cp && r->ncp < r->items.n && r->cpGen == tmdb_generation() && r->cpLg == i18n_gen() &&
      r->cpCrop == pc) { /* a page came: the cards made so far stay */
    CardPrep *cp = realloc(r->cp, (size_t)r->items.n * sizeof *cp);
    unsigned char *st = cp ? realloc(r->cpSt, (size_t)r->items.n) : NULL;
    if (cp)
      r->cp = cp;
    if (st) {
      r->cpSt = st;
      memset(r->cp + r->ncp, 0, (size_t)(r->items.n - r->ncp) * sizeof *r->cp);
      memset(r->cpSt + r->ncp, 0, (size_t)(r->items.n - r->ncp));
      r->ncp = r->items.n;
      return;
    }
  }
  prep_free(r);
  if (!r->items.n)
    return;
  r->cp = calloc((size_t)r->items.n, sizeof *r->cp);
  r->cpSt = calloc((size_t)r->items.n, 1);
  if (!r->cp || !r->cpSt) {
    prep_free(r);
    return;
  }
  r->ncp = r->items.n;
  r->cpGen = tmdb_generation();
  r->cpLg = i18n_gen();
  r->cpCrop = pc;
}
static int card_cuttable(const Row *r, const Item *it) {
  return !r->wide && !r->ntiles && !r->poster && strncmp(it->id, "anilist:", 8);
}
/* the card shows its wide picture cut at the subject (pre: the small picture's crop first, fetched ahead; art: the
   sharp one when the queue is idle); 0 when the title has no wide picture */
static int card_cut(CardPrep *cp, const Item *it) {
  char bu[512];
  if (!sb_bg_card(it, bu, sizeof bu)[0])
    return 0;
  snprintf(cp->art, sizeof cp->art, "%s", bu);
  if (!sb_bg_small(it, cp->pre, sizeof cp->pre)[0])
    snprintf(cp->pre, sizeof cp->pre, "%s", bu);
  cp->crop = 1;
  return 1;
}
/* card i's prepared look (made the first time, again only when its translated poster comes); *changed: made now */
static const CardPrep *row_prep(Row *r, int i, int near, int *hold, int *changed) {
  *hold = 0;
  if (changed)
    *changed = 0;
  if (!r->cp || i < 0 || i >= r->ncp)
    return NULL;
  CardPrep *cp = &r->cp[i];
  if (r->cpSt[i] == 1) {
    if (!cp->crop && cp->art[0] && card_cuttable(r, &r->items.items[i]) &&
        img_shaped_failed(cp->art, (int)card_w(r), (int)card_h(r), CARD_R, 0) && card_cut(cp, &r->items.items[i]) &&
        changed)
      *changed = 1; /* the poster did not load: the title's wide picture takes its place */
    return cp;
  }
  char lb[512];
  int fin;
  const char *art = card_art(r, &r->items.items[i], near, lb, sizeof lb, hold, &fin);
  if (!r->cpSt[i] || art) {
    card_prep(cp, &r->items.items[i], r->wide, art);
    /* the addon's (or the translated) poster is drawn as it is; the wide picture cut at the subject, as Netflix's
       (opening uncovers the rest), is for a title without one or when Settings asks for it. The poster made up from the
       title's id (card_prep) is the last resort, after the wide picture */
    /* (an AniList cover is a portrait: it is not cut, and its thin banner is not a picture to cut) */
    if (card_cuttable(r, &r->items.items[i]) && (poster_cards_crop() || !(art || r->items.items[i].poster[0])))
      card_cut(cp, &r->items.items[i]);
    if (changed)
      *changed = 1;
  }
  r->cpSt[i] = fin ? 1 : 2;
  return cp;
}
/* posters asked for before they are needed (a request is a lookup once it is loading): the next cards to the right
   and a couple behind in rows near the focus, and the first screenful of rows just off screen, so moving never
   uncovers an empty card */
/* (asked once per range: a range that stays put asks again only for a card whose translated poster came since) */
static void row_prefetch(Row *r, int slot, int from, int to) {
  if (from < 0)
    from = 0;
  if (to > r->items.n - 1)
    to = r->items.n - 1;
  prep_check(r);
  int same = r->pf[slot][0] == from && r->pf[slot][1] == to;
  int again = app_now() >= r->pfAt[slot] &&
              img_has_room(); /* the same range, asked again every 0.75 s while there is room (the loader drops an ask
                                 left for 1.5 s; a full budget would only churn) */
  if (same && !r->pfWait[slot] && !again)
    return;
  if (again)
    r->pfAt[slot] = app_now() + 0.75;
  r->pf[slot][0] = from;
  r->pf[slot][1] = to;
  int wait = 0;
  int cw = (int)card_w(r), ch = (int)card_h(r), fit = r->wide ? 1 : 0;
  img_prefetch_mode(1);
  for (int i = from; i <= to; i++) {
    int hold, ch2;
    const CardPrep *cp = row_prep(r, i, 0, &hold, &ch2);
    if (!cp)
      continue;
    if (r->cpSt[i] != 1)
      wait = 1;
    int back =
        cp->crop && img_back_shaped(cp->art, cw, ch, CARD_R, 3); /* shown before: the sharp one comes straight back */
    if ((!same || ch2 || again) && cp->pre[0] && !(cp->crop && img_shaped_loaded(cp->art, cw, ch, CARD_R, 3)))
      img_get_shaped(back ? cp->art : cp->pre, cw, ch, CARD_R,
                     cp->crop ? 3 : fit); /* (not the quick crop once the sharp one is in) */
    if (cp->crop && ((img_idle() && img_shaped_loaded(cp->pre, cw, ch, CARD_R, 3)) || back)) {
      char lu[512];
      card_logo_src(&r->items.items[i], lu, sizeof lu);
      if (lu[0] && (img_idle() || img_back_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1)))
        img_get_sized(lu, CROP_LOGO_W, CROP_LOGO_H, NULL);
    } /* its logo too */
  }
  img_prefetch_mode(0);
  r->pfWait[slot] = (unsigned char)wait;
}
/* a row off screen within 3 of the focus (a few presses away, either way): what it showed before comes back ahead of
   the focus, so a return finds its cards final (sharp crop, logo, and the box picture of its card). Only pictures that
   were loaded before (img_back_shaped): a row never seen keeps the quick look-ahead. Asked every quarter second,
   farthest cards first (the last asked is taken first) */
static void row_far_ahead(Row *r) {
  if (fill_dev_no_ahead() || !r->items.n || r->ntiles || app_now() < r->farAt)
    return;
  r->farAt = app_now() + 0.25;
  prep_check(r);
  int cw = (int)card_w(r), ch = (int)card_h(r), n = r->items.n;
  int c0 = (int)(r->off.v / step_of(r)), c1 = c0 + 7 < n - 1 ? c0 + 7 : n - 1;
  img_prefetch_mode(1);
  int asked = 0, have = 0;
  for (int i = c1; i >= (c0 > 0 ? c0 - 1 : 0); i--) {
    int hold, chg;
    const CardPrep *cp = row_prep(r, i, 0, &hold, &chg);
    if (!cp || hold)
      continue;
    if (!cp->crop) {
      if (img_seen_shaped(cp->art, cw, ch, CARD_R, r->wide ? 1 : 0))
        img_ahead_shaped(cp->art, cw, ch, CARD_R, r->wide ? 1 : 0);
      continue;
    }
    if (img_seen_shaped(cp->art, cw, ch, CARD_R, 3)) {
      char lu[512];
      card_logo_src(&r->items.items[i], lu, sizeof lu);
      if (lu[0] && img_seen_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1))
        img_ahead_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1);
      img_ahead_shaped(cp->art, cw, ch, CARD_R, 3);
      asked++;
      have += img_shaped_loaded(cp->art, cw, ch, CARD_R, 3);
    }
  }
  if (r->col >= 0 && r->col < n) {
    char bu[512];
    int fw = r->wide ? cw : (int)CARD_OPEN_W;
    if (sb_bg_card(&r->items.items[r->col], bu, sizeof bu)[0] && img_seen_shaped(bu, fw, ch, CARD_R, 1))
      img_ahead_shaped(bu, fw, ch, CARD_R, 1); /* the one the box shows, including in landscape rows */
  }
  img_prefetch_mode(0);
  fill_far(asked, have);
}
/* the row being scrolled under the open box: the next cards' box picture, sharp crop and logo before anything else,
   asked every frame so a scroll never drops them (the rest of the row keeps the quick crops). 2 on a stick, 4 elsewhere
 */
static void row_ahead(Row *r, int cw, int ch) {
  if (fill_dev_no_ahead())
    return;
  static int n;
  if (!n) {
    int mb = plat_mem_total_mb();
    n = mb > 0 && mb <= 1200 ? 2 : 4; /* (0: not known, a computer) */
  }
  static const int far[] = { -1, 4, 3, 2, 1, 0 }; /* the last asked is taken first: the nearest last */
  for (int k = 0; k < (int)(sizeof far / sizeof *far); k++) {
    int d = far[k], i = r->col + d;
    if (d > n || i < 0 || i >= r->items.n)
      continue;
    int hold;
    const CardPrep *cp = row_prep(r, i, 1, &hold, NULL);
    if (cp && !cp->crop && !r->wide) {
      /* a poster drawn as it is (an addon's or AniList's cover, or any poster unless Settings asks for the cut): the
         open box's picture is asked ahead (the posters of the cards around are row_prefetch's, in no one's way); a
         neighbour's only while the picture memory is not small and has room, the focused card's always */
      char bu[512];
      if (d && (img_budget_mb() < 80 || !img_has_room()))
        continue;
      if (sb_bg_card(&r->items.items[i], bu, sizeof bu)[0])
        img_ahead_shaped(bu, (int)CARD_OPEN_W, ch, CARD_R, 1);
      continue;
    }
    if (!cp || !cp->crop)
      continue;
    if (d) {
      char lu[512];
      card_logo_src(&r->items.items[i], lu, sizeof lu);
      if (lu[0])
        img_ahead_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1);
      img_ahead_shaped(cp->art, cw, ch, CARD_R, 3);
    }
    img_ahead_shaped(cp->art, (int)CARD_OPEN_W, ch, CARD_R, 1); /* the one the box shows */
  }
}
/* "its trailer is playing": three slim bars rising and falling out of step, on a small glass chip in the card's
   top left corner (it comes and goes with the trailer) */
/* a desktop: a card the pointer may only bring into view by a click (another row, the spotlight in focus, or one
   whose opening would run past the screen's edge) */
static int slot_row(const Board *b, const Row *r, int ri);
#if SB_PRECISE_POINTER_NAV
static void home_card_click(int ri, int col) {
  Board *b = &boards[0];
  if (SCR != SCR_HOME || ri < 0 || ri >= b->n)
    return;
  Row *r = &b->rows[ri];
  if (r->hidden || col < 0 || col > col_last(r))
    return;
  clickedHomeRow = ri;
  clickedHomeCol = col;
  if (col < r->items.n)
    app_open_item(&r->items.items[col]);
  else if (col < r->ntiles) {
    const ColFolder *folder = &r->tiles[col];
    app_go(SCR_COL, &folder, 0);
  } else if (see_all(r) && col == r->items.n)
    see_all_open(r);
  clickedHomeRow = -1;
}
#endif

static void card_hit(float x, float y, float w, float h, int ri, int col) {
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME) {
    hit_add(x, y, w, h, card_focus, home_card_click, ri, col);
    extern void gfx_xform_point(float *x, float *y);
    float left = x, top = y, right = x + w, bottom = y + h;
    gfx_xform_point(&left, &top);
    gfx_xform_point(&right, &bottom);
    if (app_ptr_over(left, top, right - left, bottom - top))
      gfx_ring(x - 3, y - 3, w + 6, h + 6, CARD_R + 3, 2.5f, WHITE_A(200));
    return;
  }
#endif
  hit_add(x, y, w, h, card_focus, NULL, ri, col);
}

static void card_peek(Board *b, const Row *r, int ri, int i, float x, float cw, int opens) {
  if (i != r->col && slot_row(b, r, ri)) {
    hit_peek_last(); /* (the slot's row: a pointer brings a card into the box by a click, it never moves the row) */
    return;
  }
#if SB_WINDOWED
  int focused = focusOn(b) && ri == b->rowIdx && i == r->col;
  if (spotOn(b) || ri != b->rowIdx ||
      (opens && !focused && !r->wide && (app_rtl() ? x + cw - CARD_OPEN_W < 24 : x + CARD_OPEN_W > SB_W - 24)))
    hit_peek_last();
#elif SB_POINTER
  /* a TV's pointer: in the focused row, a card cut by the screen's edge or one whose opening would run past it */
  int focused = focusOn(b) && ri == b->rowIdx && i == r->col;
  if (ri == b->rowIdx && !focused &&
      (x < 0 || x + cw > SB_W ||
       (opens && !r->wide && (app_rtl() ? x + cw - CARD_OPEN_W < 24 : x + CARD_OPEN_W > SB_W - 24))))
    hit_peek_last();
#else
  (void)b;
  (void)r;
  (void)ri;
  (void)i;
  (void)x;
  (void)cw;
  (void)opens;
#endif
}
#if SB_WINDOWED || SB_POINTER
/* a pointer (a desktop, a TV's Magic Remote): round arrows at the ends of the row in view, while the pointer is over
   it; a click turns a page of cards, the first new one in the focused card's place */
static void row_page(int ri, int dir) {
  Board *b = cur();
  if (!b || ri >= b->n)
    return;
  Row *r = &b->rows[ri];
  if (!r->items.n && !r->ntiles)
    return;
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME) {
    board_home_wheel(ri, dir * (SB_W - 160) / 180, 0);
    return;
  }
#endif
  int vis = (int)((SB_W - 96) / step_of(r)), n = vis > 1 ? vis - 1 : 1, last = col_last(r),
      c = (int)(r->off.to / step_of(r) + 0.5f) + dir * n; /* (from the first card in view: a hover may have moved the
                                                               focus without moving the row) */
  if (c < 0)
    c = 0;
  if (c > last)
    c = last;
  float moved = r->off.to - c * step_of(r);
  if (c == r->col && moved < 0.5f && moved > -0.5f) {
    nudge_start(&r->nudge, dir > 0 ? K_RIGHT : K_LEFT);
    return;
  }
  topnav_leave();
  b->actionFocus = 0;
  if (ri != b->rowIdx)
    b->rowIdx = ri;
  r->col = c;
  slide_row_k(r, 1);
  hero_soon(b, 150);
  row_more(b, ri);
  sound_focus();
}
#if SB_PRECISE_POINTER_NAV
void board_home_wheel(int ri, float dx, float dy) {
  Board *b = &boards[0];
  if (SCR != SCR_HOME)
    return;
  if (!dy && (!dx || ri < 0 || ri >= b->n || b->rows[ri].hidden))
    return;
  if (!b->pointerBrowse && dy > 0 && b->hostY.v >= 0)
    return;
  if (!b->pointerBrowse) {
    b->pointerBase = b->topY.v + (spotk(b) ? b->spotY.v : 0);
    b->pointerBrowse = 1;
    b->winRow = -1;
  }
  topnav_leave();
  if (dy) {
    tween_set(&b->hostY, b->hostY.v + dy * 120);
    home_bound_scroll(b);
    return;
  }
  Row *r = &b->rows[ri];
  float step = step_of(r);
  float last = fmaxf(0, 96 + col_last(r) * step + card_w(r) - SB_W);
  float off = fmaxf(0, fminf(last, r->off.v + dx * 180));
  tween_set(&r->off, off);
  tween_set(&r->pos, off / step);
  row_more(b, ri);
}

static void home_wheel_area(int row, int unused) {
  (void)row;
  (void)unused;
}

int board_wheel_row(float x, float y) {
  const Hit *hit = hit_at(x, y);
  return cur() && hit &&
                 (hit->focus == card_focus || hit->act == row_page || hit->act == home_wheel_area)
             ? hit->a
             : -1;
}

void board_wheel_step(int ri, int dir) {
  Board *b = cur();
  if (!b || ri < 0 || ri >= b->n || b->rows[ri].hidden)
    return;
  Row *r = &b->rows[ri];
  if (ri == b->rowIdx)
    b->actionFocus = 0;
  int from = (int)(r->off.to / step_of(r) + 0.5f);
  int col = from + dir;
  if (col < 0 || col > col_last(r))
    return;
  r->col = col;
  slide_row_k(r, 1);
  if (ri == b->rowIdx && focusOn(b))
    hero_soon(b, 150);
  row_more(b, ri);
}
#endif
static void row_arrows(Board *b, Row *r, int ri, float cy, float ch) {
  (void)b;
  extern void gfx_xform_point(float *x, float *y);
  float sx = 0, sy = cy;
  gfx_xform_point(&sx, &sy);
  float opacity;
  int over = app_ptr_over(0, sy - 40, SB_W, ch + 80);
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME)
    opacity = over ? 1 : 0;
  else
#endif
  {
    static Tween show;
    static int showRow = -1;
    if (showRow != ri) {
      showRow = ri;
      tween_set(&show, 0);
    }
    tween_to(&show, over ? 1 : 0, 0.18f, EASE_CSS_EASE);
    tween_tick(&show, app_dt());
    opacity = show.v;
  }
  if (opacity <= 0.01f)
    return;
  int rtl = app_rtl();
  const float D = 72;
  float y = cy + ch / 2 - D / 2, step = step_of(r), end = 48 + (col_last(r) + 1) * step - r->off.to;
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME)
    end = 96 + col_last(r) * step + card_w(r) - r->off.to;
#endif
  for (int s = 0; s < 2; s++) {
    int fwd = s == 1;
    float rightEdge = SB_W - 40;
#if SB_PRECISE_POINTER_NAV
    if (SCR == SCR_HOME)
      rightEdge = SB_W + 0.5f;
#endif
    if (fwd ? end <= rightEdge : r->off.to <= 0.5f)
      continue;
    float x = fwd != rtl ? SB_W - 20 - D : 20;
    int lit = app_ptr_over(x, sy + (y - cy), D, D);
    hit_act(x, y, D, D, row_page, ri, fwd ? 1 : -1);
    gfx_opacity_push(opacity);
    gfx_rrect(x, y, D, D, D / 2, RGBA(14, 12, 22, lit ? 235 : 190));
    gfx_ring(x, y, D, D, D / 2, 1.5f, WHITE_A(lit ? 120 : 50));
    icon_draw(fwd != rtl ? "k_right" : "k_left", x + 18, y + 18, 36, WHITE_A(lit ? 255 : 210));
    gfx_opacity_pop();
  }
}
#endif
/* the row's cards as it slides (as Netflix's): the open card keeps the row's first place; while the row glides one card
   along, the card leaving that place closes as the one coming into it opens, so the place stays open throughout. pos
   between cards k and k+1 (t of the way): k is (1-t) open, k+1 t open, and the row has moved t of (a card and k's
   width then). A focus away from pos (a pointer's hover holds the row): that card opens where it stands */
typedef struct {
  float off; /* card i stands at 48 + lay_x(i) */
  int a, b; /* the cards open (b: -1 for none), and how wide they open beyond a card */
  float exA, exB, wA, wB;
  int slot; /* the cinematic Home's poster row in focus: a box open at the first place, the row moving under it */
  float shift; /* (slot) how far the row still has to go, the cards' glide */
} RowLay;
/* the cinematic Home's focused poster row, as Netflix's: its first place is a box that stays open (open the moment
   the row has the focus); left and right move the row under it, the box changes title in the same glide */
static int slot_row(const Board *b, const Row *r, int ri) {
  return b->cine && cur() == b && focusOn((Board *)b) && ri == b->rowIdx && !r->wide && !r->ntiles && b->expRow == ri &&
         b->exp.to >= 1;
}
static void row_lay(const Board *b, const Row *r, int ri, RowLay *L) {
  float step = step_of(r), p = r->pos.v, open = 0;
  if (cur() == b && focusOn((Board *)b) && ri == b->rowIdx && ri == b->expRow && !r->ntiles)
    open = b->exp.v;
  int k = (int)p;
  if (p < 0)
    p = 0, k = 0;
  float t = p - k;
  if (t < 1e-4f && r->col == k - 1) {
    k--;
    t = 1;
  } /* (the first moment of a step back) */
  float E = (r->wide ? 0 : CARD_OPEN_W - card_w(r)) * open;
  L->slot = slot_row(b, r, ri);
  L->shift = 0;
  if (L->slot) {
    L->a = r->col;
    L->b = -1;
    L->wA = 1;
    L->wB = 0;
    L->exA = CARD_OPEN_W - card_w(r);
    L->exB = 0;
    L->off = r->col * step;
    L->shift = (r->col - p) * step;
    return;
  }
  if (r->col == k || r->col == k + 1) {
    L->a = k;
    L->b = k + 1;
    L->wA = 1 - t;
    L->wB = t;
    L->off = k * step + t * (step + (1 - t) * E);
  } else {
    L->a = r->col;
    L->b = -1;
    L->wA = 1;
    L->wB = 0;
    L->off = p * step;
  }
  L->exA = L->wA * E;
  L->exB = L->wB * E;
}
static float lay_x(const RowLay *L, int i, float step) {
  if (L->slot)
    return i == L->a ? 0 : (i - L->a) * step + (i > L->a ? L->exA : 0) + L->shift;
  return i * step - L->off + (i > L->a ? L->exA : 0) + (L->b >= 0 && i > L->b ? L->exB : 0);
}
static float lay_ex(const RowLay *L, int i) {
  return i == L->a ? L->exA : i == L->b ? L->exB : 0;
}
static float lay_w(const RowLay *L, int i) {
  return i == L->a ? L->wA : i == L->b ? L->wB : 0;
}
/* a poster card opening (or, beside the focus as the row slides, closing): its picture as the card widens, ox..ox+ow,
   from x where it stood; the focused one times its sharp picture (the log, the soft fade-in) */
static void card_wide(Board *b, const Row *r, const Item *it, const CardPrep *cp, float x, float ox, float ow, float cy,
                      float cw, float ch, float ek, int rtl, int focused) {
  char bu[512];
  if (ek <= 0.001f || !sb_bg_card(it, bu, sizeof bu)[0]) {
    card_draw_prep(it, cp, x, cy, cw, ch, r->wide, row_label(r, it), 1);
    crop_logo(it, cp, x, cy, cw, ch, 1);
    if (focused) {
      b->wideReady = 0;
      b->wideSt = 0;
      b->wideKey = 0;
    }
    return;
  }

  /* a card cut from its wide picture opens as Netflix's: the same picture widens around the part it showed */
  int crop = cp && cp->crop && !r->wide;
  const char *cu = crop && img_shaped_loaded(cp->art, (int)cw, (int)ch, CARD_R, 3) ? cp->art : crop ? cp->pre : "";
  float fc = crop ? img_shaped_focal(cu, (int)cw, (int)ch, CARD_R, 3) : -1; /* (the same from either: 64 columns) */
  int fw = r->wide ? (int)cw : (int)CARD_OPEN_W;
  GLuint bt = img_get_shaped(bu, fw, (int)ch, CARD_R, 1);
  if (ph_hold())
    bt = 0;
  float fade = bt ? gfx_tex_fade(bt) : 0;
  char su[512];
  GLuint sm = 0;
  if (fade < 1 && !r->wide && sb_bg_small(it, su, sizeof su)[0] && strcmp(su, bu)) {
    sm = img_get_shaped(su, WIDE_SM_W, WIDE_SM_H, CARD_R * 0.4f, 1);
    if (ph_hold())
      sm = 0;
  }
  if (focused) {
    unsigned key = 2166136261u;
    for (const char *p = bu; *p; p++)
      key = (key ^ (unsigned char)*p) * 16777619u;
    if (key != b->wideKey) {
      b->wideKey = key;
      b->wideReady = bt != 0;
      b->wideSt = 0;
      if (ek >= 0.999f) {
        b->boxN++;
        b->boxReady += bt != 0;
        fill_box(bt != 0);
        fprintf(stderr, "[card] box: picture %s on arrival (%d of %d ready)\n", bt ? "ready" : "NOT ready", b->boxReady,
                b->boxN);
      }
    }
    if (sm && !b->wideSt)
      b->wideSt = app_trailer_idle() + 1e-3;
    if (bt && !b->wideReady) {
      b->wideReady = 1;
      fprintf(stderr, "[card] wide picture %.2f s after the key (stand-in %.2f s, card %s)\n", app_trailer_idle(),
              b->wideSt, ek >= 0.999f ? "already open" : "opening");
    }
    if (ek >= 0.999f) {
      fill_art(fade >= 1);
      if (fill_on() && fade < 1)
        fill_why(img_why_shaped(bu, fw, (int)ch, CARD_R, 1));
    }
  }

  float wx = rtl ? ox + ow - fw : ox, left = 0;
  if (fc >= 0) { /* keep the part shown on the poster under the opening card */
    float t = (float)fw > cw ? (ow - cw) / ((float)fw - cw) : 1;
    left = img_crop_left(fc, (float)fw, cw);
    wx = rtl ? ox + ow - fw + ((float)fw - cw - left) * (1 - t) : ox - left * (1 - t);
  }
  if (fade < 1 && (!sm || gfx_tex_fade(sm) < 1 || ek < 0.999f)) {
    if (img_shaped_failed(bu, fw, (int)ch, CARD_R, 1) && !ph_hold())
      ph_surface(ox, cy, ow, ch, CARD_R);
    else
      ph_box(ox, cy, ow, ch, CARD_R);
  }
  gfx_clip_push(ox, cy, ow, ch);
  if (sm)
    gfx_image(sm, wx, cy, (float)fw, ch, 0, WHITE_A((int)(255 * ek)), 0, 0, 1, 1);
  if (fc >= 0 && fade < 1 && ek < 0.999f && !ph_hold()) {
    GLuint ct = img_get_shaped(cu, (int)cw, (int)ch, CARD_R, 3);
    gfx_image(ct, wx + left, cy, cw, ch, 0, WHITE_A((int)(255 * (1 - ek))), 0, 0, 1, 1);
  }
  if (bt)
    gfx_image(bt, wx, cy, (float)fw, ch, 0, WHITE_A(255), 0, 0, 1, 1);
  if (!crop && !r->wide && cp && cp->art[0] && ek < 0.999f && !ph_hold() &&
      img_shaped_loaded(cp->art, (int)cw, (int)ch, CARD_R, 0)) /* the poster the card showed fades out as it opens */
    gfx_image(img_get_shaped(cp->art, (int)cw, (int)ch, CARD_R, 0), rtl ? ox + ow - cw : ox, cy, cw, ch, 0,
              WHITE_A((int)(255 * (1 - ek))), 0, 0, 1, 1);
  gfx_clip_pop();
  if (fc >= 0)
    crop_logo(it, cp, wx + left, cy, cw, ch, clampf(1 - 3 * ek, 0, 1));
}
static void row_draw(Board *b, Row *r, int ri, float y, int near, float rowA) {
  int rtl = app_rtl();
  float lh = text_line_height(31);
  int active = focusOn(b) && ri == b->rowIdx;
  /* first launch: each row rises 30 px and fades in, 60 ms after the one above */
  float d = 0.04f + (ri < 3 ? ri : 3) * 0.06f,
        rx = app_revealing() ? 30 * (1 - ease_apply(EASE_WEB, app_reveal_x(d, 0.5f))) : 0,
        ra = ease_apply(EASE_CSS_EASE, app_reveal_x(d, 0.4f)) * rowA;
  float ta = ra, ca = ra;
  if (ta <= 0.001f)
    return;
  if (!r->locAt && r->items.n && near)
    r->locAt = app_now();
  gfx_offset_push(nudge_x(&r->nudge), nudge_y(&r->nudge) + rx);
  if (ta < 1)
    gfx_opacity_push(ta);
  text_draw(T(r->title), rtl ? SB_W - 52 : 52, y + 18, 31, 600, RGB(0xe9, 0xe9, 0xee), 0, SB_W - 104,
            rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  if (ta < 1)
    gfx_opacity_pop();
  RowLay L;
  row_lay(b, r, ri, &L);
  float cy = y + 18 + lh + 26, step = step_of(r), off = L.off, cw = card_w(r), ch = card_h(r);
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME)
    hit_act(0, y, SB_W, cy + ch - y, home_wheel_area, ri, 0);
#endif
  int i0 = (int)(off / step) - 1, i1 = (int)((off + SB_W - 48) / step) + 1;
  if (i0 < 0)
    i0 = 0;
  if (i1 > r->items.n - 1)
    i1 = r->items.n - 1;
  float ek = active && ri == b->expRow && r->col == b->expCol && !r->ntiles
                 ? b->exp.v * (r->wide ? 1 : lay_w(&L, r->col))
                 : 0,
        ex = r->wide ? 0 : lay_ex(&L, r->col); /* the card open: this much wider; the ones after it make room */
  if (ca < 1)
    gfx_opacity_push(ca);
  prep_check(r);
  float rk = 1;
  int rem = b->remAt > 0 && ri == b->remRow && (rk = (float)((app_now() - b->remAt) / 0.38)) < 1;
  int actionHits = 0;
  float actionX = 0, actionY = 0;
  if (rem)
    rk = ease_apply(EASE_CSS_EASEOUT, rk);
  else if (ri == b->remRow)
    b->remAt = 0;
  if (rem) {
    float gx = 48 + b->remIdx * step - off;
    if (rtl)
      gx = SB_W - gx - cw;
    float s = 0.86f + 0.14f * (1 - rk); /* the one taken out: fading and shrinking where it was */
    gfx_opacity_push(1 - rk);
    gfx_scale_push(s, s, gx + cw / 2, cy + ch / 2);
    card_draw_wh(&b->remIt, gx, cy, cw, ch, r->wide, row_label(r, &b->remIt), 0);
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  float rk0 = r->rank ? RANK_W : 0;
  if (r->rank)
    for (int i = i0; i <= i1 && i < 10; i++) {
      float sx = 48 + lay_x(&L, i, step);
      rank_draw(i + 1, rtl ? SB_W - sx : sx + rk0 + 34, cy, ch);
    }
  int loadCol = r->col;
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    loadCol = (int)r->pos.v;
#endif
  for (int i = i0; i <= i1; i++) {
    float x = 48 + lay_x(&L, i, step) + rk0 + (rem && i >= b->remIdx ? step * (1 - rk) : 0);
    if (rtl)
      x = SB_W - x - cw; /* (the ones after it close the gap) */
    int load = near && i >= loadCol - 2 && i < loadCol + 9;
    if (active && i == r->col) {
      card_hit(rtl ? x - ex : x, cy, cw + ex, ch, ri, i);
      card_peek(b, r, ri, i, x, cw, 1);
      continue;
    }
    float exi = lay_ex(&L, i);
    if (exi > 0.5f) { /* beside the focus as the row slides: the card leaving the first place, closing */
      int hold;
      const CardPrep *cp = row_prep(r, i, load, &hold, NULL);
      float ox = rtl ? x - exi : x, ow = cw + exi, eki = exi / (CARD_OPEN_W - cw);
      card_hit(ox, cy, ow, ch, ri, i);
      gfx_rrect(ox, cy, ow, ch, CARD_R, RGB(0x12, 0x12, 0x14));
      card_wide(b, r, &r->items.items[i], cp, x, ox, ow, cy, cw, ch, eki, rtl, 0);
      if (b->cine)
        cine_card_art(&r->items.items[i], ox, cy, ow, ch, eki, rtl);
      continue;
    }
    card_hit(x, cy, cw, ch, ri, i);
    card_peek(b, r, ri, i, x, cw, 1); /* the focused card is drawn last, over its neighbours as it grows */
    int hold;
    const CardPrep *cp = row_prep(r, i, load, &hold, NULL);
    unsigned long long lk = lift_key(r, i);
    lift_begin(lk, 0, 0, x, cy, cw, ch, CARD_R); /* (the one the focus just left settles back) */
    fill_begin(r->items.items[i].id, r->wide ? 2 : 0, ri - b->rowIdx);
    card_draw_prep(&r->items.items[i], cp, x, cy, cw, ch, r->wide, row_label(r, &r->items.items[i]),
                   !hold && (load || near));
    if (hold || !cp)
      fill_why_prep();
    crop_logo(&r->items.items[i], cp, x, cy, cw, ch, 1);
    fill_card(r, i, x, cy, cw, ch, cp && cp->crop, 0);
    lift_end(lk, x, cy, cw, ch, CARD_R);
  }
  if (ca < 1)
    gfx_opacity_pop();
  if (near) {
    row_prefetch(r, 0, i1 + 1, i1 + 6);
    row_prefetch(r, 1, i0 - 2, i0 - 1);
  }
  if (near && !r->ntiles && r->items.n &&
      (r->pfOpen != (active ? r->col + 1 : 0) ||
       app_now() >= r->wideAt)) { /* the wide pictures: asked as the focus lands and again every half second (an ask
                                     nobody repeats for 1.5 s is dropped) */
    int landed = active && r->pfOpen != r->col + 1, fw0 = r->wide ? (int)cw : (int)CARD_OPEN_W;
    char wideSrc[512], smallSrc[512];
    r->pfOpen = active ? r->col + 1 : 0;
    r->wideAt = app_now() + 0.5;
    for (int d = active ? -1 : 0; d <= (active ? 6 : 2); d++) {
      int i = r->col + d;
      if (i < 0 || i >= r->items.n)
        continue;
      const Item *wi = &r->items.items[i];
      if (!sb_bg_card(wi, wideSrc, sizeof wideSrc)[0] || img_shaped_loaded(wideSrc, fw0, (int)ch, CARD_R, 1))
        continue;
      img_prefetch_mode(d != 0 || !active);
      if (!r->wide && sb_bg_small(wi, smallSrc, sizeof smallSrc)[0] && strcmp(smallSrc, wideSrc))
        img_get_shaped(smallSrc, WIDE_SM_W, WIDE_SM_H, CARD_R * 0.4f, 1);
      if (landed && d == 0)
        img_urgent_shaped(wideSrc, fw0, (int)ch, CARD_R, 1);
      else if (d == 0 || (active && d <= 2 && img_has_room()))
        img_get_shaped(wideSrc, fw0, (int)ch, CARD_R, 1);
    }
    img_prefetch_mode(0);
  }
  if (L.slot && near)
    row_ahead(r, (int)cw, (int)ch);
  if (active && r->col < r->items.n) {
    float x = 48 + lay_x(&L, r->col, step) + rk0 + (rem && r->col >= b->remIdx ? step * (1 - rk) : 0);
    if (rtl)
      x = SB_W - x - cw;
    float ox = rtl ? x - ex : x, ow = cw + ex; /* (mirrored, it opens to the left) */
    int hold;
    const CardPrep *cp = row_prep(r, r->col, 1, &hold, NULL);
    if (ra < 1)
      gfx_opacity_push(ra);
    float hp = app_hold_progress();
    unsigned long long lk = lift_key(r, r->col);
    lift_begin_z(lk, 1, hp, ox, cy, ow, ch, CARD_R,
                 0.06f * (1 - ek)); /* (still when open: the video's rectangle cannot scale with it) */
    if (ex > 0)
      gfx_rrect(ox, cy, ow, ch, CARD_R, RGB(0x12, 0x12, 0x14));
    float sd = L.slot ? (r->col - r->pos.v) : 0; /* the slot: the title before, under the new one fading in */
    int pv = r->col + (sd > 0 ? -1 : 1);
    sd = sd < 0 ? -sd : sd;
    sd = sd > 1 ? 1 : sd;
    if (sd > 0.01f && pv >= 0 && pv < r->items.n) {
      int hp2;
      const CardPrep *cpv = row_prep(r, pv, 1, &hp2, NULL);
      card_wide(b, r, &r->items.items[pv], cpv, x, ox, ow, cy, cw, ch, 1, rtl, 0);
      cine_card_art(&r->items.items[pv], ox, cy, ow, ch, sd, rtl);
      gfx_opacity_push(1 - sd);
    } else
      sd = 0;
    fill_begin(r->items.items[r->col].id, (r->wide ? 2 : 0) + (ek >= 0.999f), ri - b->rowIdx);
    if (hold || !cp)
      fill_why_prep();
    card_wide(b, r, &r->items.items[r->col], cp, x, ox, ow, cy, cw, ch, ek, rtl, 1);
    fill_card(r, r->col, ox, cy, ow, ch, cp && cp->crop && ek <= 0.001f,
              ek > 0.001f && ek < 0.999f); /* (the open box: its picture, no crop logo) */
    if (sd > 0)
      gfx_opacity_pop();
    if (hp > 0)
      hold_trace_draw(x, cy, cw, ch, CARD_R, ease_apply(EASE_IN_OUT, hp));
    lift_end(lk, ox, cy, ow, ch, CARD_R);
    if (b->cine && ek > 0.001f)
      cine_card_art(&r->items.items[r->col], ox, cy, ow, ch, ek * (1 - sd), rtl);
    if (ek >= 0.999f) {
      btr_card_rect(ox, cy + b->hostY.v + (spotk(b) ? b->spotY.v : 0), ow, ch);
      float va = btr_card_alpha();
      if (va > 0.001f) {
        gfx_hole(ox, cy, ow, ch, CARD_R, va);
        gfx_ring(ox, cy, ow, ch, CARD_R, 3, WHITE_A((int)(235 * va)));
      }
    } /* the video shows through, under the card's own edge */
    if (b->cine && r->extra > 0) {
      actionX = rtl ? ox + ow : ox;
      actionY = cine_details(b, actionX, cy + ch + 24, rtl);
      actionHits = b->heroSet && b->heroA.v > 0.002f && cine_actions_ready(b);
    }
    if (ra < 1)
      gfx_opacity_pop();
  }
  if (r->ntiles) {
    int a = (int)(off / step) - 1, z = (int)((off + SB_W - 48) / step) + 1, fit = r->wide ? 1 : 0;
    if (a < 0)
      a = 0;
    if (z > r->ntiles - 1)
      z = r->ntiles - 1;
    if (ca < 1)
      gfx_opacity_push(ca); /* a tile's own picture, with its name only when it asks for one or has none */
    for (int pass = 0; pass < 2; pass++)
      for (int i = a; i <= z; i++) {
        int on = active && i == r->col;
        if (on != pass)
          continue;
        const ColFolder *f = &r->tiles[i];
        float x = 48 + i * step - off;
        if (rtl)
          x = SB_W - x - cw;
        unsigned long long lk = lift_key(r, i);
        card_hit(x, cy, cw, ch, ri, i);
        card_peek(b, r, ri, i, x, cw, 0);
        lift_begin(lk, on, 0, x, cy, cw, ch, CARD_R);
        GLuint tx = f->cover[0] && near ? img_get_shaped(f->cover, (int)cw, (int)ch, CARD_R, fit) : 0;
        int pic = tx != 0;
        if (pic)
          ph_picture(tx, x, cy, cw, ch, CARD_R, WHITE_A(255));
        else
          ph_surface(x, cy, cw, ch, CARD_R);
        if (!f->hideTitle || !f->cover[0] ||
            (!pic && f->cover[0] && img_shaped_failed(f->cover, (int)cw, (int)ch, CARD_R, fit)))
          text_draw(f->title, x + cw / 2, cy + (ch - lh) / 2, 31, 600, WHITE_A(on ? 255 : 217), 0, cw - 32,
                    ALIGN_CENTER);
        lift_end(lk, x, cy, cw, ch, CARD_R);
      }
    if (ca < 1)
      gfx_opacity_pop();
  }
  if (see_all(r)) {
    int i = r->items.n, on = active && r->col == i;
    float x = 48 + i * step - off + ex;
    if (rtl)
      x = SB_W - x - cw;
    if (x + cw > 0 && x < SB_W) {
      unsigned long long lk = lift_key(r, i);
      card_hit(x, cy, cw, ch, ri, i);
      card_peek(b, r, ri, i, x, cw, 0);
      if (ca < 1)
        gfx_opacity_push(ca);
      lift_begin(lk, on, 0, x, cy, cw, ch, CARD_R);
      gfx_rrect(x, cy, cw, ch, CARD_R, WHITE_A(on ? 40 : 18));
      text_draw(T("See All"), x + cw / 2, cy + (ch - lh) / 2, 31, 600, WHITE_A(on ? 255 : 191), 0, cw - 32,
                ALIGN_CENTER);
      lift_end(lk, x, cy, cw, ch, CARD_R);
      if (ca < 1)
        gfx_opacity_pop();
    }
  }
#if SB_WINDOWED || SB_POINTER
  if ((active
#if SB_PRECISE_POINTER_NAV
       || SCR == SCR_HOME
#endif
       ) && ra > 0.5f)
    row_arrows(b, r, ri, cy, ch);
#endif
  if (actionHits)
    cine_actions_hit(b, actionY); /* the buttons win over every row/card hit registered earlier */
  gfx_offset_pop();
}
/* the first screen kept in memory (Home): the billboard's picture and the first cards (sharp crops and logos) of rows 0
   and 1, Continue Watching among them. Asked again every half second; the pictures eviction may take are the rest. A
   row whose items are not loaded (far rows are let go) leaves the last pins as they were */
static void home_pin(Board *b) {
  static double at;
  if (app_now() < at)
    return;
  at = app_now() + 0.5;
  Row *first[2];
  int nf = 0;
  for (int i = 0; i < b->n && nf < 2; i++)
    if (!b->rows[i].hidden)
      first[nf++] = &b->rows[i];
  for (int k = 0; k < nf; k++)
    if (!first[k]->items.n && !first[k]->ntiles)
      return;
  img_pin_begin();
  if (b->billCur[0]) {
    int hi = bill_hi();
    img_pin_shaped(b->billCur, hi ? (int)BILL_W : 1280, hi ? (int)BILL_H : 573, hi ? 28 : 20, 2);
  } /* (as bill_draw asks it) */
  for (int k = 0; k < nf; k++) {
    Row *r = first[k];
    int cw = (int)card_w(r), ch = (int)card_h(r);
    if (r->col >= 0 && r->col < r->items.n) {
      char bu[512];
      img_pin_shaped(sb_bg_card(&r->items.items[r->col], bu, sizeof bu), r->wide ? cw : (int)CARD_OPEN_W, ch, CARD_R,
                     1);
    }
    for (int c = 0; c < 14 && c < r->items.n; c++) {
      int hold;
      const CardPrep *cp = row_prep(r, c, 0, &hold, NULL);
      if (!cp)
        continue;
      if (cp->crop) {
        char lu[512];
        img_pin_shaped(cp->art, cw, ch, CARD_R, 3);
        card_logo_src(&r->items.items[c], lu, sizeof lu);
        img_pin_shaped(lu, CROP_LOGO_W, CROP_LOGO_H, 0, -1);
      } else
        img_pin_shaped(cp->art, cw, ch, CARD_R, r->wide ? 1 : 0);
    }
  }
}
static void cat_filter_hover(int i, int unused) { /* the pointer on a control */
  (void)unused;
  Board *b = cur();
  if (!b || !cat_filter_visible(b))
    return;
  cat_filter_ready(b);
  topnav_leave();
  if (catFilterFocus != i) {
    catFilterFocus = i;
    sound_focus();
  }
}
static void cat_filter_click(int i, int unused) { /* a click: the next choice of that control */
  (void)unused;
  Board *b = cur();
  if (!b || !cat_filter_visible(b))
    return;
  cat_filter_ready(b);
  topnav_leave();
  catFilterFocus = i;
  cat_filter_step(b, 1);
}
/* what a control shows: its label and its value (a control with nothing to pick from shows a dash) */
static void cat_filter_text(int i, const char **label, const char **value) {
  static const char *const types[] = { "All", "Movies", "Series" };
  if (i == 0) {
    *label = T("Type");
    *value = T(types[catFilterType]);
  } else if (i == 1) {
    *label = T("Catalogue");
    *value = catFilterN ? catFilterChoices[catFilterChoice].title : T("No providers");
  } else {
    *label = catGenreYear ? T("Year") : T("Genre");
    *value = catGenreN > 0 ? (catGenres[catFilterGenre] ? catGenres[catFilterGenre] : T("None")) : "–";
  }
}
/* One quiet, outlined control shared by the horizontal bar and the drawer. The selected state
   is a light neutral surface, like the focus treatment in Origin's existing navigation. */
static void cat_filter_control_draw(int i, float x, float y, float w, float h, int focused, int on, int compact) {
  const char *label, *value;
  cat_filter_text(i, &label, &value);
  float r = compact ? 13.0f : 17.0f;
  /* Match the profile menu's charcoal card and the top navigation's light focus pill.
     Avoid lglass_shell here: its global accent tint can turn the drawer blue/purple. */
  gfx_rrect(x, y, w, h, r,
            focused ? col_alpha(RGB(0xd9, 0xd9, 0xd9), compact ? 0.92f : 0.88f)
                    : RGBA(0x20, 0x20, 0x23, on ? 132 : 76));
  gfx_ring(x, y, w, h, r, focused ? 1.6f : 1.0f,
           focused ? WHITE_A(210) : WHITE_A(on ? 72 : 32));
  float a = on ? 1.0f : 0.42f;
  uint32_t fg = focused ? RGB(0x14, 0x14, 0x14) : WHITE_A(238);
  float lx = compact ? 16.0f : 18.0f;
  int labelPx = compact ? 14 : 15;
  int valuePx = compact ? 21 : 23;
  text_draw(label, x + lx, y + (compact ? 6.0f : 9.0f), labelPx, 600, col_alpha(fg, 0.66f * a), 0, w - lx * 2,
            ALIGN_LEFT);
  text_draw(value, x + lx, y + (compact ? 27.0f : 36.0f), valuePx, 650, col_alpha(fg, a), 0, w - lx * 2,
            ALIGN_LEFT);
}
static void cat_filter_draw(Board *b) {
  if (cat_filter_mode(b) != 1)
    return;
  cat_filter_ready(b);
  const float h = CAT_FILTER_H, gap = 14, x0 = 48;
  const float y = (lay0(b) ? b->topY.v : ROWS_TOP) - h - CAT_FILTER_GAP;
  const float widths[3] = { 190, 440, 260 };
  float x = x0;
  gfx_clip_push(0, CINE_TOP, SB_W, SB_H - CINE_TOP);
  for (int i = 0; i < 3; i++) {
    int focused = catFilterFocus == i, on = cat_filter_enabled(i);
    if (on && y + h > CINE_TOP + 8)
      hit_add(x, y, widths[i], h, cat_filter_hover, cat_filter_click, i, 0);
    cat_filter_control_draw(i, x, y, widths[i], h, focused, on, 1);
    x += widths[i] + gap;
  }
  gfx_clip_pop();
}
static void cat_panel_act(int a, int unused) { /* the edge's handle opens the panel, a click outside it closes it */
  (void)unused;
  Board *b = cur();
  if (!b || cat_filter_mode(b) != 2)
    return;
  if (a)
    cat_panel_open(b);
  else
    cat_panel_close();
}
static void cat_genre_hover(int i, int unused) {
  (void)unused;
  if (i < 0 || i >= catGenreN) return;
  if (catGenrePending != i) { catGenrePending = i; catFilterFocus = 2; sound_focus(); }
}
static void cat_genre_click(int i, int unused) {
  (void)unused;
  Board *b = cur();
  if (!b || i < 0 || i >= catGenreN) return;
  catGenrePending = i;
  catFilterFocus = 2;
  if (catFilterGenre != i) {
    catFilterGenre = i;
    cat_filter_rebuild(b);
    sound_focus();
  }
}
/* The genre list is a chooser, not a live filter: focus/scroll is cheap; OK (or a pointer click) applies it. */
static void cat_panel_draw(Board *b) {
  if (cat_filter_mode(b) != 2)
    return;
  if (!catPanelOpen) {
    const float hy = SB_H * 0.5f - 60;
    gfx_rrect(-12, hy, 26, 120, 10, WHITE_A(48));
    hit_act(0, hy - 20, 44, 160, cat_panel_act, 1, 0);
    return;
  }
  cat_filter_ready(b);
  float k = fminf(1.0f, fmaxf(0.0f, (float)((app_now() - catPanelAt) / 0.18)));
  k = 1 - (1 - k) * (1 - k) * (1 - k);
  const int first = catTabIdx == 0 ? 0 : 1;
  const float W = 430, x = -W * (1 - k), y = CINE_TOP + 12;
  const float panelH = SB_H - y - 18, pad = 24, bh = 84, gap = 14;
  /* The drawer dims the page only slightly; its charcoal surface stays translucent. */
  gfx_rrect(0, CINE_TOP, SB_W, SB_H - CINE_TOP, 0, RGBA(0, 0, 0, (int)(46 * k)));
  hit_act(0, CINE_TOP, SB_W, SB_H - CINE_TOP, cat_panel_act, 0, 0);
  /* Same neutral charcoal as the profile menu (CARD_C), kept translucent so the page
     remains visible without inheriting the user's blue/purple accent colour. */
  gfx_rrect(x, y, W, panelH, 22, RGBA(0x31, 0x31, 0x34, 222));
  gfx_ring(x, y, W, panelH, 22, 1.2f, WHITE_A(54));
  hit_shield(x, y, W, panelH);
  text_draw(T("Filters"), x + pad, y + 24, 28, 650, WHITE_A(238), 0, W - pad * 2, ALIGN_LEFT);
  const float bx = x + pad, bw = W - pad * 2, controlsY = y + 92;
  float cy = controlsY;
  for (int i = first; i < 2; i++) {
    int focused = catFilterFocus == i, on = cat_filter_enabled(i);
    if (!on) continue;
    if (k > 0.9f) hit_add(bx, cy, bw, bh, cat_filter_hover, cat_filter_click, i, 0);
    cat_filter_control_draw(i, bx, cy, bw, bh, focused, on, 0);
    cy += bh + gap;
  }
  const float genreHeadY = cy + 2;
  const float resetY = y + panelH - 142, closeY = y + panelH - 76;
  const float listY = genreHeadY + 34, listBottom = resetY - 22;
  const float itemH = 44, listH = fmaxf(0, listBottom - listY);
  const int visible = (int)(listH / itemH);
  text_draw(catGenreYear ? T("Year") : T("Genre"), bx + 4, genreHeadY, 19, 650, WHITE_A(218), 0,
            bw - 8, ALIGN_LEFT);
  if (catGenreN > 1 && visible > 0) {
    int maxScroll = catGenreN - visible;
    if (maxScroll < 0) maxScroll = 0;
    if (catGenreScroll > maxScroll) catGenreScroll = maxScroll;
    if (catGenreScroll < 0) catGenreScroll = 0;
    gfx_clip_push(bx, listY, bw, listH);
    for (int j = 0; j < visible && catGenreScroll + j < catGenreN; j++) {
      int gi = catGenreScroll + j;
      float gy = listY + j * itemH;
      int focused = catFilterFocus == 2 && catGenrePending == gi;
      int applied = catFilterGenre == gi;
      if (focused)
        gfx_rrect(bx + 2, gy + 2, bw - 4, itemH - 4, 12, col_alpha(RGB(0xd9, 0xd9, 0xd9), 0.90f));
      else
        gfx_rrect(bx + 2, gy + 2, bw - 4, itemH - 4, 12, WHITE_A(18));
      if (k > 0.9f)
        hit_add(bx + 2, gy + 2, bw - 4, itemH - 4, cat_genre_hover, cat_genre_click, gi, 0);
      const char *gv = catGenres[gi] ? catGenres[gi] : T("All");
      text_draw(gv, bx + 16, gy + 11, 19, 600, focused ? RGB(0x14, 0x14, 0x14) : WHITE_A(218), 0,
                bw - 64, ALIGN_LEFT);
      if (applied)
        text_draw("✓", bx + bw - 34, gy + 10, 20, 700, focused ? RGB(0x14, 0x14, 0x14) : WHITE_A(230), 0,
                  24, ALIGN_CENTER);
    }
    gfx_clip_pop();
  } else {
    text_draw("–", bx + 8, listY + 4, 19, 500, WHITE_A(125), 0, bw - 16, ALIGN_LEFT);
  }
  if (k > 0.9f) {
    hit_act(bx, resetY - 8, bw, 52, cat_panel_button_act, 3, 0);
    hit_act(bx, closeY - 8, bw, 52, cat_panel_button_act, 4, 0);
  }
  if (catFilterFocus == 3)
    gfx_rrect(bx + 8, resetY - 7, bw - 16, 48, 16, col_alpha(RGB(0xd9, 0xd9, 0xd9), 0.88f));
  if (catFilterFocus == 4)
    gfx_rrect(bx + 8, closeY - 7, bw - 16, 48, 16, col_alpha(RGB(0xd9, 0xd9, 0xd9), 0.88f));
  text_draw(T("Reset Filters"), bx + bw / 2, resetY, 21, 600,
            catFilterFocus == 3 ? RGB(0x14, 0x14, 0x14) : WHITE_A(190), 0, bw, ALIGN_CENTER);
  text_draw(T("Close"), bx + bw / 2, closeY, 21, 600,
            catFilterFocus == 4 ? RGB(0x14, 0x14, 0x14) : WHITE_A(175), 0, bw, ALIGN_CENTER);
}

static void board_draw(void) {
  Board *b = cur();
  if (!b)
    return;
  img_focus_row(b->rowIdx);
  fill_screen_ref();
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse) {
    if (home_rows_start(b) > CINE_TOP) {
      gfx_clip_push(0, CINE_TOP, SB_W, SB_H - CINE_TOP);
      gfx_offset_push(0, b->hostY.v);
      hero_draw(b);
      gfx_offset_pop();
      gfx_clip_pop();
    }
  } else
#endif
    hero_draw(b);
  cat_filter_draw(b);
  {
    const ColFolder *tf =
        focusOn(b) ? tile_cur(b) : NULL; /* a tile in focus: its logo, or its name, where a title's would be */
    if (tf && !(b->cine && !spotOn(b))) {
      int rtl = app_rtl();
      float lw, lh, x = rtl ? SB_W - HERO_X : HERO_X;
      GLuint lt;
      if (tf->logo[0] && logo_fit(tf->logo, 480, 150, &lw, &lh, &lt))
        gfx_image(lt, rtl ? x - lw : x, HERO_Y, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1);
      else if (!tf->logo[0] || img_failed(tf->logo))
        text_draw(tf->title, x, HERO_Y, 76, 700, WHITE_A(255), -1.2f, HERO_W, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      else
        img_get(tf->logo, 520, 175, NULL);
    }
  }
  if (b->kind == 2 && !b->n && colFolder && colFolder->nsrc) {
    char m[220];
    snprintf(m, sizeof m, "%s: %s", T("This needs an addon that is not installed"), colFolder->src[0].addonId);
    text_draw(m, SB_W / 2, SB_H / 2, 31, 600, WHITE_A(204), 0, SB_W - 96, ALIGN_CENTER);
  } /* no row could be made: why, rather than nothing found */
  if (b->kind == 2 && app_now() - colAt > 6) {
    int any = 0;
    for (int i = 0; i < b->n && !any; i++)
      any = !b->rows[i].hidden;
    if (!any)
      text_draw(T("Nothing found."), SB_W / 2, SB_H / 2, 31, 600, WHITE_A(204), 0, SB_W - 96, ALIGN_CENTER);
  }
  if (b->kind == 1 && b->dtype == 4 && b->n && app_now() - aniT0 > 6) {
    int any = 0;
    for (int i = 0; i < b->n && !any; i++)
      any = !b->rows[i].hidden;
    if (!any && !b->nfeat) {
      text_draw(T("Anime can't load right now"), SB_W / 2, SB_H / 2 - 40, 44, 700, WHITE_A(230), 0, SB_W - 96,
                ALIGN_CENTER);
      text_draw_wrapped(T("The lists come from AniList and the Anime Kitsu addon. Check the connection, then open "
                          "this tab again."),
                        SB_W / 2, SB_H / 2 + 24, 960, 3, 28, 400, WHITE_A(150), 0, ALIGN_CENTER, 40);
    }
  }
  if (b->kind == 1 && b->dtype == 3) {
    int any = 0;
    for (int i = 0; i < b->n && !any; i++)
      any = !b->rows[i].hidden;
    if (!any && (!b->n || app_now() - catAt > 6)) {
      text_draw(T("No catalogues yet"), SB_W / 2, SB_H / 2 - 40, 44, 700, WHITE_A(230), 0, SB_W - 96, ALIGN_CENTER);
      text_draw_wrapped(
          T("Addons you install in Stremio or Nuvio show their catalogues here. Collections imported from "
            "your phone show here too."),
          SB_W / 2, SB_H / 2 + 24, 960, 3, 28, 400, WHITE_A(150), 0, ALIGN_CENTER, 40);
    }
  }
  float top = lay0(b) ? b->topY.v : ROWS_TOP;
  float clipTop = top;
  float sy = spotk(b) ? b->spotY.v : 0, ra0 = spotk(b) ? b->rowsA.v : 1;
  int browse = 0, anchor = b->rowIdx;
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse) {
    browse = 1;
    anchor = home_visible_row(b);
    top = b->pointerBase;
    clipTop = CINE_TOP;
    sy = 0;
  }
#endif
  gfx_clip_push(0, clipTop, SB_W, SB_H - clipTop);
  gfx_offset_push(0, b->hostY.v + sy);
  float y = top;
  int vis = 0;
  for (int i = 0; i < b->n; i++) {
    Row *r = &b->rows[i];
    if (r->hidden)
      continue;
    float h = row_h(r);
    /* a tab switch: each row in view rises 28 px and fades in, 50 ms after the one above (0.32 s each, the glide's
     * curve) */
    float rk = 1, rdy = 0;
    if (b->fade.on) {
      float t = (timer_x(&b->fade) * 0.5f - 0.05f * (vis < 4 ? vis : 4)) / 0.38f;
      rk = ease_apply(EASE_CSS_EASEOUT, t < 0 ? 0 : t > 1 ? 1 : t);
      rdy = 28 * (1 - rk);
    }
    int inView = (browse || r->a.v > 0.001f) && y + b->hostY.v + sy < SB_H &&
                 y + h + b->hostY.v + sy > clipTop;
    img_ctx_row(i);
    if (inView) {
      vis++;
      if (rdy > 0.01f)
        gfx_offset_push(0, rdy);
      row_draw(b, r, i, y, abs(i - anchor) <= 3, browse ? rk : ra0 * rk * r->a.v);
      if (rdy > 0.01f)
        gfx_offset_pop();
    } else if (abs(i - anchor) <= 3) {
      int c0 = (int)(r->off.v / step_of(r));
      if (abs(i - b->rowIdx) <= 2)
        row_prefetch(r, 2, c0 - 1, c0 + 7);
      row_far_ahead(r);
    } /* off screen but a few presses away */
    y += h;
  }
  img_ctx_row(-1);
  offline_draw(b, y);
  if (SCR == SCR_HOME)
    home_pin(b);
  gfx_offset_pop();
  gfx_clip_pop();
  cat_panel_draw(b);
}
/* the first cards of the first rows (as drawn): asked for; whether all are in */
static int first_cards(Board *b, int nrows) {
  int seen = 0, want = 0, got = 0;
  if (!b->n)
    return 0;
  for (int r = 0; r < b->n && seen < nrows; r++) {
    Row *row = &b->rows[r];
    if (row->hidden || !row->items.n)
      continue;
    seen++;
    prep_check(row);
    for (int c = 0; c < 6 && c < row->items.n; c++) {
      want++;
      int hold;
      const CardPrep *cp = row_prep(row, c, 0, &hold, NULL);
      if (!cp || !cp->pre[0]) {
        got++;
        continue;
      }
      int cw = (int)card_w(row), ch = (int)card_h(row), fit = row->wide ? 1 : cp->crop ? 3 : 0;
      /* Once a sharp crop is ready, drawing drops the preview. Checking for that preview would keep loading it again.
       */
      const char *src = cp->crop && img_back_shaped(cp->art, cw, ch, CARD_R, 3) ? cp->art : cp->pre;
      if (img_shaped_loaded(src, cw, ch, CARD_R, fit) || img_shaped_failed(src, cw, ch, CARD_R, fit))
        got++;
      else
        img_get_shaped(src, cw, ch, CARD_R, fit);
    }
  }
  return seen && got >= want;
}
int board_home_ready(void) {
  Board *b = &boards[0];
  if (!first_cards(b, 2))
    return 0;
  if (!b->heroSet || !b->heroShown)
    return 0;
  if (b->cine)
    return 1; /* (no full-screen backdrop to wait for) */
  return bg_current()[0] && img_loaded(bg_current());
}
/* the scroll test, signed out: Home has rows but no billboard, so its first two rows with their cards are enough */
int board_home_rows_ready(void) {
  return first_cards(&boards[0], 2);
}
/* a tab not on screen made ready in the background: its rows (and Discover's spotlight) asked for, then what its
   first screen shows: the first title's details, translation, logo and backdrop, the first cards. 1 when all is in */
static int board_warm(Board *b) {
  if (cur() == b)
    return 1;
  if (!b->built) {
    b->built = 1;
    b->libVer = lib_version();
    load_catalog_rows(b, b->kind == 1, 0);
    if (b->kind == 0)
      rows_window(b);
    if (b->kind == 1)
      feat_fill(b);
    return 0;
  }
  const Item *it = focused_of(b);
  if (!it)
    return tile_cur(b) != NULL;
  if (b->kind == 1 && spotOn(b) && !b->nfeat)
    return 0; /* the spotlight's titles first */
  int sp = spotOn(b), row = sp ? SPOT_ROW : b->rowIdx, col = sp ? b->featIdx % b->nfeat : b->rows[b->rowIdx].col;
  if (!sb_meta_cached(it->type, it->id))
    meta_ask(b, row, col);
  int loc = !tmdb_wanted(it->id) || tmdb_loc(it->type, it->id, 1) != NULL; /* (asks for it) */
  char u[512];
  int pics = 1, cards = 1;
  /* pictures only where memory allows: on a small budget another tab's pictures would push out the ones on screen
     (they loaded again in view) */
  if (img_budget_mb() >= 80) {
    logo_src(it, u, sizeof u);
    if (u[0]) {
      img_prefetch_pri(u, 520, 175);
      pics = pics && (img_loaded(u) || img_failed(u));
    }
    if (b->cine && spotOn(b)) {
      bill_src(it, u, sizeof u);
      GLuint art = bill_art(u);
      pics = pics && (!u[0] || art || img_failed(u));
    } else if (sb_bg_mid(it, u, sizeof u)[0]) {
      img_get(u, 1280, 720, NULL);
      pics = pics && (img_loaded(u) || img_failed(u));
    } /* at the size the backdrop draws it */
    cards = first_cards(b, b->kind == 1 ? 1 : 2);
  }
  return loc && pics && cards && sb_meta_cached(it->type, it->id) != NULL;
}
/* right after start: Discover, Home and the Library get their first screen ready one after the other, a little
   at a time (every quarter second, never while the remote moves), so a tab switch never shows a first load; each
   gets 10 s at most */
void tabs_warm_tick(void) {
  static double t0, next, tabAt;
  static int step, nsteps, memKnown;
  static double memAt; /* (a failed RAM read is tried again once a second) */
  if (!nsteps || (!memKnown && step >= 3 && app_now() - memAt >= 1)) {
    memAt = app_now();
    int mem = plat_mem_total_mb();
    /* the Catalogue asks every addon catalog at once (up to 60): on a 2 GB TV that filled the request lane the screen
       in front of you waits on, and Shows and Movies "gave up" behind it. It loads when opened there instead */
    nsteps = form_touch() ? 3 : mem == 0 || mem > 2048 ? 5 : mem > 1200 ? 4 : 3;
#if defined(__ANDROID__) || SB_WEBOS
    memKnown = mem > 0 || form_touch();
#ifdef __ANDROID__
    memKnown = memKnown || getenv("SB_MEMMB"); /* (Android's SB_MEMMB=0, set on purpose: every step) */
#endif
#else
    memKnown = 1; /* (0 here is a computer: every step) */
#endif
  }
  if (step >= nsteps || (!memKnown && step >= 3) || !app_splash_done || SCR == SCR_LOGIN || player_open())
    return; /* (a TV whose RAM read failed: the first three only, Movies and the Catalogue once a read works) */
  double now = app_now();
  if (!t0) {
    t0 = now + 1.5;
    return;
  } /* the first screen settles first */
  if (now < t0 || now < next || app_idle() < 0.6f)
    return;
  next = now + 0.25;
  if (net_pending() > 8 && now - t0 < 6)
    return; /* the screen in front is still loading: a warm tab would only queue behind it, or ahead of it (6 s at
               most: a stream lookup or a stalled addon must not hold the warming off for good) */
  if (!tabAt)
    tabAt = now;
  /* Shows (the phones' mixed Discover on a phone), Home, the Library, then Movies and the Catalogue where memory is
     plentiful (a computer, or more than 1200 MB) */
  static const char *const nm[5] = { "Discover", "Home", "Library", "Movies", "Catalogue" };
  if (step == 0 && boards[1].dtype != 1) {
    boards[1].dtype = 1;
    boards[1].built = 0;
  }
  int done = step == 0   ? board_warm(&boards[1])
             : step == 1 ? board_warm(&boards[0])
             : step == 2 ? lib_warm()
             : step == 3 ? board_warm(&boards[3])
                         : board_warm(&boards[B_CATALOGUE]);
  if (done || now - tabAt > 10) {
    fprintf(stderr, "[warm] %s %s in %.1f s\n", nm[step], done ? "ready" : "gave up", now - tabAt);
    step++;
    tabAt = 0;
  }
}
void board_invalidate(void) {
  boards[0].built = 0;
}
void board_cw_stale(void) {
  for (int i = 0; i < NBOARDS; i++)
    if (boards[i].built && (boards[i].kind == 0 || kindb(&boards[i])))
      boards[i].cwStale = 1;
}
void board_invalidate_all(void) {
#if SB_PRECISE_POINTER_NAV
  boards[0].pointerBrowse = 0;
#endif
  for (int i = 0; i < NBOARDS; i++)
    boards[i].built = 0;
}
/* the bar hands the focus down: the first row (Discover: its spotlight) */
void board_from_bar(void) {
  Board *b = cur();
  if (!b)
    return;
  int n = first_visible_row(b, 0, 1);
  b->rowIdx = n >= 0 ? n : 0;
  if (spotk(b) && b->nfeat) {
    b->featOn = 1;
    b->billBtn = 0;
    feat_arm(b);
  }
  hero_soon(b, 150);
}
/* the titles of the moment for the screensaver: the spotlight, then the first rows of Home and Discover (6 of each) */
int board_saver_items(Item *out, int max) {
  int n = 0;
  Board *d = &boards[1];
#define TAKE(it)                                    \
  do {                                              \
    const Item *x_ = (it);                          \
    char bu_[512];                                  \
    int dup_ = 0;                                   \
    if (!x_->id[0] || n >= max)                     \
      break;                                        \
    for (int q_ = 0; q_ < n; q_++)                  \
      if (!strcmp(out[q_].id, x_->id))              \
        dup_ = 1;                                   \
    if (!dup_ && sb_bg_mid(x_, bu_, sizeof bu_)[0]) \
      out[n++] = *x_;                               \
  } while (0)
  for (int j = 0; j < d->nfeat && j < 6; j++)
    TAKE(&d->feat[j]);
  for (int bi = 0; bi < 2; bi++) {
    Board *b = &boards[bi];
    for (int r = 0, took = 0; r < b->n && took < 4; r++) {
      if (!b->rows[r].items.n)
        continue; /* (Discover's collections: tiles, no titles) */
      took++;
      for (int j = 0; j < b->rows[r].items.n && j < 6; j++)
        TAKE(&b->rows[r].items.items[j]);
    }
  }
#undef TAKE
  return n;
}
/* where the focused card is (a title page grows out of it) */
static int board_origin(float *x, float *y) {
  Board *b = cur();
  if (!b)
    return 0;
  int row = b->rowIdx, col = -1;
#if SB_PRECISE_POINTER_NAV
  if (SCR == SCR_HOME && clickedHomeRow >= 0) {
    row = clickedHomeRow;
    col = clickedHomeCol;
  } else if (b->pointerBrowse)
    return 0;
#endif
  if (row < 0 || row >= b->n || (col < 0 && (spotOn(b) || topNav.active)))
    return 0;
  Row *r = &b->rows[row];
  if (col < 0)
    col = r->col;
  if (col > col_last(r))
    return 0;
  float cy = (lay0(b) ? b->topY.v : ROWS_TOP) + b->hostY.v + (spotk(b) ? b->spotY.v : 0);
#if SB_PRECISE_POINTER_NAV
  if (b->pointerBrowse)
    cy = home_rows_start(b);
#endif
  for (int i = 0; i < row; i++)
    if (!b->rows[i].hidden)
      cy += row_h(&b->rows[i]);
  RowLay L;
  row_lay(b, r, row, &L);
  float cw = card_w(r), ch = card_h(r), cx = 48 + lay_x(&L, col, step_of(r)) + (r->rank ? RANK_W : 0);
  if (app_rtl())
    cx = SB_W - cx - cw;
  *x = cx + cw / 2;
  *y = cy + 18 + text_line_height(31) + 26 + ch / 2;
  return 1;
}
/* the library or the addon list changed under the board on screen: its rows reload where they stand, the
   highlight stays on the same row (found by its title: Continue Watching comes and goes) and card, and no
   entrance is replayed */
void board_rebuild(void) {
  Board *b = cur();
  if (!b)
    return;
  fill_rebuild();
  b->built = 1;
  b->libVer = lib_version();
  load_catalog_rows(b, b->kind == 1, 0);
  rows_window(b);
#if SB_PRECISE_POINTER_NAV
  if (!b->pointerBrowse)
#endif
  for (int i = 0; i < b->n; i++) {
    slide_row(&b->rows[i]);
    tween_set(&b->rows[i].off, b->rows[i].off.to);
    tween_set(&b->rows[i].pos, b->rows[i].pos.to);
  }
  hero_soon(b, 70);
}
void board_catalogue_filters_changed(void) {
  /* Layout/visibility affects Catalogue, Shows and Movies: a hidden filter must restore the tab's normal rows. */
  boards[B_CATALOGUE].built = boards[1].built = boards[3].built = 0;
  catFilterFocus = -1;
  catPanelOpen = 0;
  if (SCR == SCR_DISC && (discBoard == B_CATALOGUE || discBoard == 1 || discBoard == 3))
    board_rebuild();
}
void board_refresh_current(void) {
  Board *b = cur();
  if (b) {
    b->built = 0;
    board_enter_k(b);
  }
}
/* the library changed under the page (watched, added, removed): its rows take the change in place, nothing replays (the
   card that changed says so itself) */
void board_refresh_quiet(void) {
  Board *b = cur();
  if (!b)
    return;
  b->built = 1;
  b->libVer = lib_version();
  load_catalog_rows(b, b->kind == 1, b->n > 0);
}
Screen homeScreen = { enter_home, NULL, key_home, board_tick, board_draw, focused_cur, NULL, NULL, board_origin };
Screen colScreen = { enter_col, NULL, key_col, board_tick, board_draw, focused_cur, NULL, NULL, board_origin };
Screen discScreen = { enter_disc, NULL, key_disc, board_tick, board_draw, focused_cur, NULL, NULL, board_origin };
__attribute__((constructor)) static void board_kinds(void) {
  boards[0].kind = 0;
  boards[1].kind = 1;
  boards[2].kind = 2;
  boards[3].kind = boards[B_CATALOGUE].kind = 1;
  boards[3].dtype = 2;
  boards[B_CATALOGUE].dtype = 3;
  boards[B_ANIME].kind = 1;
  boards[B_ANIME].dtype = 4;
  boards[1].featOn = boards[3].featOn = boards[B_ANIME].featOn = 1;
  tween_set(&boards[B_ANIME].rowsA, 1);
  tween_set(&boards[1].rowsA, 1);
  tween_set(&boards[3].rowsA, 1);
  tween_set(&boards[B_CATALOGUE].rowsA, 1);
  tween_set(&boards[0].rowsA, 1);
  tween_set(&boards[0].topY, ROWS_TOP);
  tween_set(&boards[B_CATALOGUE].topY, ROWS_TOP);
  for (int i = 0; i < NBOARDS; i++)
    tween_set(&boards[i].logoIn, 1);
} /* Discover opens on its spotlight */
int board_sample(Item *out, int max, char *rowTitle, int cap) {
  int n = 0;
  if (cap > 0)
    rowTitle[0] = 0;
  for (int k = 0; k < 2 && !n; k++) {
    Board *b = &boards[k];
    for (int i = 0; i < b->n && n < max; i++) {
      const Row *r = &b->rows[i];
      if (r->wide || r->hidden)
        continue;
      if (cap > 0 && !rowTitle[0] && r->items.n)
        snprintf(rowTitle, (size_t)cap, "%s", T(r->title));
      for (int j = 0; j < r->items.n && n < max; j++)
        if (r->items.items[j].poster[0])
          out[n++] = r->items.items[j];
    }
  }
  return n;
}

/* ---- phones (screens/phone_home.c): the same rows and picks, read as data; the TV's focus, hero and card opening
   are not run there (a phone has no focus: the screen scrolls, a finger picks) ---- */
static Board *phb(int kind) {
  return &boards[kind == 1 ? discBoard : kind == 2 ? 2 : 0];
}
void board_ph_enter(int kind) {
  Board *b = phb(kind);
  if (b == &boards[1] && b->dtype != 1) { /* (the phones' Shows: set before its first use, not by the warm-up alone) */
    b->dtype = 1;
    b->built = 0;
  }
  if (b == &boards[B_ANIME] && b->built)
    anime_page_open();
  int fresh =
      !b->built || (b->kind == 0 && (b->libVer != lib_version() || b->recsVer != recs_version())) || kind_stale(b);
  if (fresh) {
    b->built = 1;
    b->libVer = lib_version();
    load_catalog_rows(b, b->kind == 1, b->n > 0);
  }
  if (b->kind == 1)
    feat_fill(b);
}
void board_ph_tick(int kind, int r0, int r1, float dt) {
  Board *b = phb(kind);
  if (b->kind == 0 && b->recsVer != recs_version()) {
    b->recsVer = recs_version();
    b->built = 1;
    b->libVer = lib_version();
    load_catalog_rows(b, 0, b->n > 0);
  }
  if (kind_stale(b)) {
    b->recsVer = recs_version();
    b->libVer = lib_version();
    load_catalog_rows(b, 1, b->n > 0);
  }
  if (b->cwStale || (b->kind == 0 && b->libVer != lib_version())) {
    if (b->kind == 0)
      b->libVer = lib_version();
    board_cw_refresh(b);
  }
  if (b->kind == 1 && (kindb(b) || b->dtype == 3 || b->dtype == 4)) {
    /* Ask visible rows and at most three unresolved rows after them. Resolved-empty rows do not consume the
       look-ahead, so a later populated row cannot be stranded behind them. Anime uses ani_ask through kind_ask. */
    int budget = 3;
    for (int i = r1 + 1; i < b->n; i++)
      if (b->rows[i].asked && !b->rows[i].resolved)
        budget--;
    for (int i = r0 > 0 ? r0 : 0; i < b->n; i++) {
      Row *r = &b->rows[i];
      if (i <= r1)
        kind_ask(b, i);
      else if (!r->asked && budget > 0) {
        kind_ask(b, i);
        if (r->asked)
          budget--;
      } else if (budget <= 0 && r->hasDef && !r->asked)
          break;
    }
  }
  if (b->kind == 1 && b->dtype == 4) { /* the Anime page's data half, its focus being the first row on screen */
    b->rowIdx = r0 >= 0 && r0 < b->n ? r0 : 0;
    ani_tick(b);
  }
  for (int i = 0; i < b->n; i++) {
    Row *r = &b->rows[i];
    if (!r->closing)
      continue;
    float k = (float)((app_now() - r->closeAt) / 0.45);
    if (k >= 1) {
      r->closing = 0;
      r->hidden = 1;
      r->hk = 1;
    } else
      r->hk = 1 - ease_apply(EASE_CSS_EASE, k);
  }
  if (b->kind == 0 || b->fy)
    for (int i = 0; i < b->n; i++) {
      Row *r = &b->rows[i];
      if (r->recsIdx < 0)
        continue; /* For You rows: their cards loaded while near the screen */
      if (i >= r0 - 1 && i <= r1 + 1)
        row_load(r);
      else if ((i < r0 - WIN_DROP || i > r1 + WIN_DROP) && r->items.n) {
        itemlist_clear(&r->items);
        prep_free(r);
      }
    }
  (void)dt;
}
unsigned board_ph_gen(int kind) {
  return phb(kind)->gen;
}
int board_ph_nrows(int kind) {
  return phb(kind)->n;
}
int board_ph_row(int kind, int i, BoardRow *o) {
  Board *b = phb(kind);
  if (i < 0 || i >= b->n)
    return 0;
  Row *r = &b->rows[i];
  memset(o, 0, sizeof *o);
  o->title = T(r->title);
  o->items = r->items.items;
  o->n = r->items.n;
  o->wide = r->wide;
  o->rank = r->rank;
  o->hidden = r->hidden;
  o->closing = r->closing ? r->hk : 0;
  o->tiles = r->tiles;
  o->ntiles = r->ntiles;
  o->seeAll = see_all(r);
  o->label = r->label;
  o->loading = r->hasDef && !r->items.n && !r->hidden;
  return 1;
}
int board_ph_feat(int kind, const Item **out, int max) {
  Board *b = phb(kind);
  int n = 0;
  for (int i = 0; i < b->nfeat && n < max; i++)
    out[n++] = &b->feat[i];
  return n;
}
int board_ph_empty(int kind) {
  Board *b = phb(kind);
  if (b->kind != 1 || b->dtype != 3)
    return 0;
  int eligible = 0;
  for (int i = 0; i < b->n; i++) {
    Row *r = &b->rows[i];
    if (!r->hasDef)
      continue;
    eligible++;
    if (!r->resolved || !r->hidden)
      return 0;
  }
  return (!eligible || app_now() - catAt > 6);
}
/* a row drawn up to this card: the Anime page asks its details a few cards ahead of the furthest one seen */
void board_ph_seen(int kind, int row, int col) {
  Board *b = phb(kind);
  if (b->dtype == 4 && row >= 0 && row < b->n && col > b->rows[row].col)
    b->rows[row].col = col < b->rows[row].items.n ? col : b->rows[row].items.n - 1;
}
/* a finger near a row's end: its next page */
void board_ph_near_end(int kind, int row, int col) {
  Board *b = phb(kind);
  if (row < 0 || row >= b->n)
    return;
  Row *r = &b->rows[row];
  if (col > r->col)
    r->col = col < r->items.n ? col : r->items.n - 1;
  row_more(b, row);
}
void board_ph_open(int kind, int row, int col) {
  Board *b = phb(kind);
  if (row < 0 || row >= b->n)
    return;
  Row *r = &b->rows[row];
  if (r->ntiles) {
    if (col >= 0 && col < r->ntiles) {
      const ColFolder *f = &r->tiles[col];
      app_go(SCR_COL, &f, 0);
    }
    return;
  }
  if (col >= 0 && col < r->items.n) {
    app_open_item(&r->items.items[col]);
    return;
  }
  if (see_all(r) && col == r->items.n)
    see_all_open(r);
}
