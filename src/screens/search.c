/* Search shows suggestions and results alongside the platform's available text input.
   IMDb answers first, then the installed catalogues. */
#include "screens/search.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/tedit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core/hit.h"
#include "core/httpd.h"
#include "core/tmdb.h"
#include "core/tmcol.h"
#include "ui/qr.h"
#include "core/net.h"
#include "core/store.h"
#include "core/recentq.h"
#include "platform/plat.h"
#include "ui/osk.h"
#include "core/form.h"
#include "core/gamepad.h"

#define NK keys_of()
#define NCAT 32 /* (on_cat's token keeps the catalog's number in 5 bits) */
#define SGC 4
#define SPITCH 420.0f /* a poster (354) and the space under it (66) */
#define LEFT_X 72.0f
#define TOP_Y 132.0f
#define RIGHT_X (72.0f + 620)
#define GRID_W (SB_W - 72 - RIGHT_X)
/* the Live TV scope: only the channels of the installed Live TV catalogues, no IMDb, in 16:9 tiles of 3 a row. Kept for
   the session (not across restarts) */
static int liveOnly; /* SEARCH_LIVE, or SEARCH_VIDEOS: the same page over the Videos tab's catalogues; 0 everything */
static int chipScope = SEARCH_LIVE; /* which of the two the chip turns on: the one Search was last opened from */
static unsigned channelSearchSerial;
#define LV_W 360.0f
#define LV_H 202.5f
#define LV_PX 388.0f /* a tile and the space beside it */
#define LV_PY 232.0f
typedef struct {
  int cols;
  float w, h, px, py, lead; /* a tile, the step to the next one across and down (a row's scroll is that step too), and
                               how much further it scrolls so that the name under the focused row is whole */
} Grid;
static const Grid GRID_POSTER = { SGC, 236, 354, 272, SPITCH, 36 };
static const Grid GRID_CHANNEL = { 3, LV_W, LV_H, LV_PX, LV_PY, 0 };
static const Grid *grid(void) {
  static Grid wide; /* a window wider than a TV's picture: as many more as fit */
  const Grid *g = liveOnly ? &GRID_CHANNEL : &GRID_POSTER;
  if (SB_W <= 1920)
    return g;
  wide = *g;
  wide.cols += (int)((SB_W - 1920) / g->px);
  return &wide;
}
static float tile_x(int i, int rtl) { /* the RTL mirror, once (tick() and draw() both place a tile by it) */
  const Grid *g = grid();
  float off = (i % g->cols) * g->px;
  return rtl ? SB_W - RIGHT_X - g->w - off : RIGHT_X + off;
}
static int scope_there(int s) {
  return s == SEARCH_VIDEOS ? app_disc_tab_on(6) && sb_video_search_available() : app_disc_tab_on(5);
}
int search_chip_scope(void) { /* what the chip stands for */
  int other = SEARCH_LIVE + SEARCH_VIDEOS - chipScope;
  return liveOnly ? liveOnly : scope_there(chipScope) ? chipScope : scope_there(other) ? other : SEARCH_LIVE;
}
const char *search_chip_label(void) {
  return search_chip_scope() == SEARCH_VIDEOS ? T("Only videos") : T("Live TV only");
}
/* the words of the scope: the field's, and an empty page's when no addon can search it (NULL: one can) */
const char *search_scope_hint(void) {
  return liveOnly == SEARCH_VIDEOS ? T("Search videos") : T("Search channels");
}
const char *search_scope_none(void) {
  return liveOnly == SEARCH_VIDEOS
             ? (sb_video_search_available() ? NULL : T("None of your video addons can search"))
             : (sb_live_search_available() ? NULL : T("None of your Live TV addons can search channels"));
}
static int chip_shown(void) {
  return liveOnly || scope_there(SEARCH_LIVE) || scope_there(SEARCH_VIDEOS);
}
enum { QUERY_FIELD = 3, LIVE_CHIP = 4, RETRY = 5 };
enum {
  FAIL_NONE,
  FAIL_ALL,
  FAIL_LINK, /* the network is gone: asked again by itself (link_again) */
  FAIL_ADDONS,
  FAIL_SOME
}; /* nothing to show, and IMDb, every addon, or some gave no answer */
static struct {
  int zone; /* 0 keyboard, 1 suggestions, 2 results, 3 native input field, 4 the Live TV chip, 5 Try again */
  int kr, kc, si, ri;
  char q[48];
  unsigned tok;
  int built;
  ItemList items;
  char sug[6][128];
  int nsug, recent; /* recent: they are the last searches (the box is empty), and the last one is Clear */
  int loading, final;
  ItemList top, cat[NCAT], col; /* IMDb's, the catalogs', and the TMDB collections whose name fits (cards, first) */
  int colDone;
  int topDone, ncat, catDone[NCAT], topFail, catFail[NCAT], fail; /* fail: FAIL_* */
  double liveAt, catAt;
  int livePending, catPending;
  int mixDue; /* catalogs answered since merge(): once for all that came in the same frame (tick) */
  Tween kfx, kfy, kfw, caretX;
  double caretAt;
  int caretSeen; /* (the text cursor's glide and breath) */
  Tween sugX;
  Ring ring;
  Tween gridY;
  Timer1 in;
  Timer1 gridIn;
  Nudge nudge;
  int kfShown;
  int drawn; /* a search ran once: the hint line speaks from then on */
  char qrUrl[300];
  int qrOk;
  double qrAt, typedAt;
  int seq, seqKnown, phone; /* typing on the phone */
  char (*pu)[512]; /* each result's poster address, resolved when the results change */
  int npu;
  unsigned shownTok, pickTok; /* the search the results on show are answers of; the one a result was moved to in */
  int hold; /* a phone: its results are scrolled or touched */
  unsigned reqSug, reqCol,
      reqCat[NCAT]; /* the requests out for the query asked (dropped from their queues when a newer one is asked) */
  char askedQ[48]; /* the query those answers are for */
  int catGone; /* its catalogs were asked (until then it is not whole) */
  int catCine[NCAT]; /* the catalog is Cinemeta's (English): the same title from another addon is shown as that one has
                        it */
  int tImdb, tFirst, tCats, tSlow, slowC,
      nEmpty; /* for the one line each search leaves in the log (ms after the last key) */
} S = { .kr = 1 }; /* the keyboard starts on Q, not 1: a search nearly always starts with a letter */
#define TYPE_PAUSE 0.15 /* IMDb is asked once the typing pauses this long (it answers in ~0.2 s and costs little) */
#define CAT_PAUSE 0.35 /* the catalogs (up to 32) once it pauses this long: not on every letter of a word typed */
/* SB_SLOWLOG: how long each part of a search took, counted from the key that made the query */
static double qAt;
static int qLogged;
static int slowlog(void) {
  static int v = -1;
  if (v < 0)
    v = getenv("SB_SLOWLOG") != NULL;
  return v;
}
#define SSTAT(...)                                                          \
  do {                                                                      \
    if (slowlog()) {                                                        \
      fprintf(stderr, "[sstat] +%4d ms ", (int)((app_now() - qAt) * 1000)); \
      fprintf(stderr, __VA_ARGS__);                                         \
      fputc('\n', stderr);                                                  \
    }                                                                       \
  } while (0)
/* the keyboard (search.h): where each row starts in SEARCH_KEYS, and how far in it sits, in keys */
static const int KROW0[SEARCH_KROWS + 1] = { 0, 10, 20, 29, 36 };
static const float KOFF[SEARCH_KROWS] = { 0, 0, 0.5f, 1.0f };
int search_key_row_len(int r) {
  return r < SEARCH_KROWS ? KROW0[r + 1] - KROW0[r] : 3;
}
int search_key_index(int r, int c) {
  return r < SEARCH_KROWS ? KROW0[r] + c : SEARCH_NK + c;
}
void search_key_rc(int ki, int *r, int *c) {
  if (ki >= SEARCH_NK) {
    *r = SEARCH_KROWS;
    *c = ki - SEARCH_NK;
    return;
  }
  int k = 0;
  while (k + 1 < SEARCH_KROWS && ki >= KROW0[k + 1])
    k++;
  *r = k;
  *c = ki - KROW0[k];
}
void search_key_pos(int ki, float *x, float *y, float *w) {
  int r, c;
  search_key_rc(ki, &r, &c);
  if (r < SEARCH_KROWS) {
    *x = (KOFF[r] + c) * SEARCH_KPITCH;
    *w = SEARCH_KW;
  } else {
    float bw = (9 * SEARCH_KPITCH + SEARCH_KW - 2 * 8) / 3;
    *x = c * (bw + 8);
    *w = bw;
  } /* Space, Backspace, Clear: a third each */
  *y = r * SEARCH_KROWH;
}
/* A language with an alphabet of its own (Russian, Arabic): its letters come first, and a fourth key in the last row
   changes to the Latin ones with the digits and back. The keys are then numbered on through those rows. */
static int latinKeys; /* kept for the session */
static int has_alphabet(void) {
  return osk_alphabet(0, 0) != NULL;
}
static int own_keys(void) {
  return !latinKeys && has_alphabet();
}
static int rows_of(void) {
  return SEARCH_KROWS;
}
static int row_len(int r) {
  if (r >= SEARCH_KROWS)
    return has_alphabet() ? 4 : 3;
  if (!own_keys())
    return search_key_row_len(r);
  int n = 0;
  for (const char *p = osk_alphabet(r, 0); *p; p++)
    n += (*p & 0xc0) != 0x80;
  return n;
}
static int keys_of(void) { /* the characters' keys: the last row's follow them */
  int n = 0;
  for (int r = 0; r < SEARCH_KROWS; r++)
    n += row_len(r);
  return n;
}
static int key_at(int r, int c) {
  int n = c < row_len(r) ? c : row_len(r) - 1; /* (the language, and so the keys, may have changed) */
  for (int i = 0; i < r; i++)
    n += row_len(i);
  return n;
}
static void key_rc(int ki, int *r, int *c) {
  *r = 0;
  while (*r < SEARCH_KROWS && ki >= row_len(*r))
    ki -= row_len((*r)++);
  *c = ki;
}
static void key_pos(int ki, float *x, float *y, float *w) {
  int r, c;
  if (!has_alphabet()) {
    search_key_pos(ki, x, y, w);
    return;
  }
  key_rc(ki, &r, &c);
  *w = SEARCH_KW;
  if (r < SEARCH_KROWS)
    *x = (own_keys() ? c : KOFF[r] + c) * SEARCH_KPITCH;
  else {
    *w = (9 * SEARCH_KPITCH + SEARCH_KW - 3 * 8) / 4;
    *x = c * (*w + 8);
  }
  *y = r * SEARCH_KROWH;
}
static void key_text(int ki, int up, char *out, size_t cap) { /* what a character's key types, or shows (up) */
  int r, c;
  key_rc(ki, &r, &c);
  if (!own_keys()) {
    char k = SEARCH_KEYS[search_key_index(r, c)];
    snprintf(out, cap, "%c", up && k >= 'a' ? k - 32 : k);
    return;
  }
  const char *p = osk_alphabet(r, up);
  for (;; c--) {
    int n = 1;
    while ((p[n] & 0xc0) == 0x80)
      n++;
    if (!c || !p[n]) {
      snprintf(out, cap, "%.*s", n, p);
      return;
    }
    p += n;
  }
}
/* Up or Down: the key in row r whose middle is nearest mx */
static int key_near(int r, float mx) {
  int best = 0;
  float bd = 1e9f;
  for (int c = 0; c < row_len(r); c++) {
    float x, y, w;
    key_pos(key_at(r, c), &x, &y, &w);
    float d = fabsf(x + w / 2 - mx);
    if (d < bd) {
      bd = d;
      best = c;
    }
  }
  return best;
}
static void live(void);
/* ---- the searches of this session, kept in memory: Backspace and a query typed again show their results at once ----
 */
typedef struct {
  char q[48];
  Item *items;
  int n;
  char sug[6][128];
  int nsug;
  unsigned storeSerial;
  double at;
} SMem;
static SMem smem[12];
static int smemN = -1, smemItems; /* how many searches, and how many titles they hold together (3 KB each) */
static void q_key(const char *q, char *out, size_t cap) { /* trimmed, lower case; a Live TV search is its own */
  while (*q == ' ')
    q++;
  size_t n = liveOnly ? 1 : 0, n0 = n;
  if (liveOnly)
    out[0] = (char)liveOnly;
  for (; *q && n + 1 < cap; q++)
    out[n++] = (*q >= 'A' && *q <= 'Z') ? *q + 32 : *q;
  while (n > n0 && out[n - 1] == ' ')
    n--;
  out[n > n0 ? n : 0] = 0;
}
static void smem_drop(SMem *m) {
  free(m->items);
  memset(m, 0, sizeof *m);
}
static void smem_put(const char *q, const ItemList *l) {
  if (smemN < 0) {
    int mb = plat_mem_total_mb();
    smemN = mb > 0 && mb < 1200 ? 6 : 12; /* (a Firestick keeps fewer) */
    smemItems = smemN == 6 ? 200 : 800;
  }
  char k[48];
  q_key(q, k, sizeof k);
  if (!*k || !l->n || l->n > smemItems || (liveOnly && channelSearchSerial != store_serial()))
    return;
  int at = 0;
  for (int i = 0; i < smemN; i++) {
    if (!strcmp(smem[i].q, k)) {
      at = i;
      break;
    }
    if (smem[i].at < smem[at].at)
      at = i;
  } /* the same query, else the oldest */
  SMem *m = &smem[at];
  smem_drop(m);
  for (;;) { /* room for it: the oldest ones go */
    int sum = l->n, old = -1;
    for (int i = 0; i < smemN; i++) {
      sum += smem[i].n;
      if (smem[i].n && (old < 0 || smem[i].at < smem[old].at))
        old = i;
    }
    if (sum <= smemItems || old < 0)
      break;
    smem_drop(&smem[old]);
  }
  m->items = malloc(l->n * sizeof(Item));
  if (!m->items)
    return;
  memcpy(m->items, l->items, l->n * sizeof(Item));
  m->n = l->n;
  snprintf(m->q, sizeof m->q, "%s", k);
  memcpy(m->sug, S.sug, sizeof m->sug);
  m->nsug = S.nsug;
  m->storeSerial = liveOnly ? channelSearchSerial : 0;
  m->at = app_now();
}
static const SMem *smem_get(const char *q) {
  char k[48];
  q_key(q, k, sizeof k);
  if (!*k)
    return NULL;
  for (int i = 0; i < 12; i++)
    if (smem[i].items && !strcmp(smem[i].q, k) && app_now() - smem[i].at < 600 &&
        (!liveOnly || smem[i].storeSerial == store_serial()))
      return &smem[i];
  return NULL;
} /* (10 minutes) */
/* a name holding every word of the query (any case): what is kept on screen while the new answers are on their way */
static int ci_has(const char *s, const char *w, size_t L) {
  for (; *s; s++)
    if (!strncasecmp(s, w, L))
      return 1;
  return 0;
}
static int name_fits(const char *name, const char *q) {
  for (const char *p = q; *p;) {
    while (*p == ' ')
      p++;
    const char *e = p;
    while (*e && *e != ' ')
      e++;
    if (e > p && !ci_has(name, p, (size_t)(e - p)))
      return 0;
    p = e;
  }
  return 1;
}
/* it stays while more is typed or taken off: its name still fits, or it was found by a name it is not shown with (the
   original of a translated title) */
static int still_fits(const char *name) {
  if (name_fits(name, S.q))
    return 1;
  size_t a = strlen(S.askedQ), b = strlen(S.q);
  return a && b && !strncasecmp(S.askedQ, S.q, a < b ? a : b) && !name_fits(name, S.askedQ);
}
static void results_draw_state(void);
static void keep_fitting(void) {
  int k = 0;
  for (int i = 0; i < S.items.n; i++)
    if (still_fits(S.items.items[i].name)) {
      if (k != i) {
        S.items.items[k] = S.items.items[i];
        if (i < S.npu)
          memcpy(S.pu[k], S.pu[i], sizeof S.pu[k]);
      }
      k++;
    }
  S.items.n = k;
  int j = 0;
  for (int i = 0; i < S.nsug; i++)
    if (still_fits(S.sug[i])) {
      if (j != i)
        memcpy(S.sug[j], S.sug[i], sizeof S.sug[j]);
      j++;
    }
  S.nsug = j;
  results_draw_state();
}
static void cancel_asked(void) {
  if (S.reqSug)
    net_cancel_queued(S.reqSug);
  S.reqSug = 0;
  if (S.reqCol)
    net_cancel_queued(S.reqCol);
  S.reqCol = 0;
  for (int c = 0; c < S.ncat && c < NCAT; c++) {
    if (S.reqCat[c])
      net_cancel_queued(S.reqCat[c]);
    S.reqCat[c] = 0;
  }
}
static void drop_asked(void) { /* nothing asked or answered stays: its token is dead, the lists are empty */
  cancel_asked();
  S.tok++;
  S.mixDue = 0;
  itemlist_clear(&S.top);
  itemlist_clear(&S.col);
  for (int c = 0; c < S.ncat; c++)
    itemlist_clear(&S.cat[c]);
  S.ncat = 0;
}
static void posters_resolve(void) {
  char(*pu)[512] = realloc(S.pu, (S.items.n + 1) * sizeof *pu);
  if (pu)
    S.pu = pu;
  S.npu = pu ? S.items.n : 0;
  for (int i = 0; i < S.npu; i++)
    sb_poster_of(&S.items.items[i], S.pu[i], sizeof S.pu[i]);
}
static int from_memory(void) {
  const SMem *m = smem_get(S.q);
  if (!m)
    return 0;
  drop_asked();
  S.livePending = S.catPending = 0;
  itemlist_clear(&S.items);
  S.items.items = malloc(m->n * sizeof(Item));
  memcpy(S.items.items, m->items, m->n * sizeof(Item));
  S.items.n = m->n;
  posters_resolve();
  if (liveOnly)
    channelSearchSerial = m->storeSerial;
  memcpy(S.sug, m->sug, sizeof S.sug);
  S.nsug = m->nsug;
  snprintf(S.askedQ, sizeof S.askedQ, "%s", S.q);
  S.topDone = 1;
  S.colDone = 1;
  S.topFail = 0;
  S.fail = FAIL_NONE;
  S.final = 1;
  S.loading = 0;
  S.drawn = 1;
  timer_start(&S.gridIn, 0.3f);
  results_draw_state();
  qLogged |= 5;
  SSTAT("from memory for \"%s\", %d results", S.q, m->n);
  return 1;
}
static size_t query_prefix(const char *text, size_t limit) {
  size_t len = strnlen(text, limit);
  while (len && ((unsigned char)text[len] & 0xc0) == 0x80)
    len--;
  return len;
}
static void copy_query(const char *query) {
  size_t len = query_prefix(query, 40);
  memmove(S.q, query, len);
  S.q[len] = 0;
  if (S.recent)
    S.recent = S.nsug = 0;
}
/* the box is empty: the last searches stand where the suggestions will, and Clear after them */
static void recent_show(void) {
  char w[RQ_MAX][RQ_CAP];
  _Static_assert(RQ_MAX < sizeof S.sug / sizeof *S.sug, "room for Clear");
  int n = liveOnly || S.q[0] ? 0 : rq_read(store_node(RQ_KEY), w);
  if (n || S.recent)
    S.nsug = 0;
  S.recent = n > 0;
  if (!n)
    return;
  for (int i = 0; i < n; i++)
    snprintf(S.sug[S.nsug++], sizeof *S.sug, "%s", w[i]);
  snprintf(S.sug[S.nsug++], sizeof *S.sug, "%s", T("Clear"));
  S.drawn = 1; /* (the line over them says what they are) */
}
static void set_q(const char *q) {
  copy_query(q);
  S.phone = 0; /* (typed here: the focus stays) */
  qAt = app_now();
  qLogged = 0;
  if (from_memory())
    return;
  if (liveOnly && channelSearchSerial != store_serial()) {
    drop_asked();
    itemlist_clear(&S.items);
    S.nsug = 0;
    S.ri = S.si = 0;
  }
  keep_fitting();
  S.liveAt = app_now() + TYPE_PAUSE;
  S.livePending = 1;
  S.catPending = 0;
} /* (live() asks for the catalogs again) */
static void type_key(int ki) {
  char q[64];
  snprintf(q, sizeof q, "%s", S.q);
  size_t n = strlen(q);
  if (ki < NK) {
    char k[8];
    key_text(ki, 0, k, sizeof k);
    if (n + strlen(k) <= 40)
      snprintf(q + n, sizeof q - n, "%s", k);
  } else if (ki == NK) {
    if (n && n < 40 && q[n - 1] != ' ') {
      q[n] = ' ';
      q[n + 1] = 0;
    }
  } /* space */
  else if (ki == NK + 1) {
    if (n) {
      n--;
      while (n && ((unsigned char)q[n] & 0xc0) == 0x80)
        n--;
      q[n] = 0;
    }
  } /* backspace */
  else if (ki == NK + 2)
    q[0] = 0; /* clear */
  else { /* the other letters: the ring stays on this key, the last of its row on both */
    latinKeys = own_keys();
    return;
  }
  set_q(q);
}
/* a keyboard: typed text goes straight into the query, Backspace ("\b") takes off a character; Enter after typing goes
   to the results instead of pressing the on-screen key under the highlight */
static int kbTyped;
static int nativeTyped; /* text came in since the system keyboard was opened */
static int native_field(void) {
#if SB_SEARCH_IME
  return !form_touch() && SDL_HasScreenKeyboardSupport();
#else
  return 0;
#endif
}
static int show_keys(void) {
#if SB_KEYS_NEED_GAMEPAD
  return gamepad_connected();
#else
  return 1;
#endif
}
/* the query box is the focus target (zone 3), not a row of keys: the system keyboard types it, or no keys are shown */
static int query_is_field(void) {
  return native_field() || !show_keys();
}
static void native_input(void) {
  nativeTyped = 0;
  nkb_open(S.q, KB_SEARCH);
}
static void cat_now(void);
static void submit_query(void) {
  kbTyped = 0;
  if (S.livePending) {
    S.livePending = 0;
    live();
  }
  cat_now();
  if (S.items.n) {
    S.zone = 2;
    S.ri = 0;
  }
}

/* Select All picks the whole query (the arrows here move over the keys, so there is no caret): the next typed text or
   Backspace replaces it, Copy and Cut take it. It holds only while the query is as it was when it was picked */
static char qSelQ[64];
static int qSel;
static int sel_on(void) {
  return qSel && S.q[0] && !strcmp(qSelQ, S.q);
}
static void text_in(const char *s) {
  if (s[0] == '\b') {
    if (sel_on()) {
      set_q("");
      kbTyped = 1;
      return;
    }
    type_key(NK + 1);
    kbTyped = 1;
    return;
  }
  char q[64];
  size_t n = sel_on() ? 0 : strlen(S.q), m = 0;
  while (m < 40 - n && (unsigned char)s[m] >= ' ')
    m++;
  m = query_prefix(s, m);
  if (!m)
    return;
  snprintf(q, sizeof q, "%.*s%.*s", (int)n, S.q, (int)m, s);
  set_q(q);
  S.zone = (native_field() && SDL_IsTextInputActive()) || !show_keys() ? QUERY_FIELD : 0; /* (a hardware keyboard on
                                                                                             Android TV still lands on the keys) */
  kbTyped = 1;
  nativeTyped = 1;
}
static int edit(int cmd) {
  char c[256];
  switch (cmd & ~TE_SEL) {
  case TE_PROBE:
    return 1;
  case TE_SELALL:
    if (S.q[0]) {
      qSel = 1;
      snprintf(qSelQ, sizeof qSelQ, "%s", S.q);
    }
    return 1;
  case TE_COPY:
  case TE_CUT:
    if (sel_on()) {
      SDL_SetClipboardText(S.q);
      if ((cmd & ~TE_SEL) == TE_CUT)
        text_in("\b");
    }
    return 1;
  case TE_PASTE: {
    if (!tedit_clipboard(c, sizeof c))
      return 1;
    size_t room = sel_on() ? 40 : 40 - strlen(S.q), m = strlen(c);
    if (m > room) { /* what fits, whole characters */
      m = room;
      while (m && ((unsigned char)c[m] & 0xc0) == 0x80)
        m--;
      c[m] = 0;
    }
    if (m)
      text_in(c);
    return 1;
  }
  case TE_BACKSPACE:
    text_in("\b");
    return 1;
  case TE_DELETE:
    if (sel_on())
      text_in("\b");
    return 1;
  case TE_DEL_LINE:
    set_q("");
    return 1;
  case TE_DEL_WORD: { /* the last word, or the whole selection (Command+A first) */
    if (sel_on()) {
      text_in("\b");
      return 1;
    }
    char q[64];
    snprintf(q, sizeof q, "%s", S.q);
    size_t n = strlen(q);
    while (n && q[n - 1] == ' ')
      n--;
    while (n && q[n - 1] != ' ')
      n--;
    q[n] = 0;
    set_q(q);
    return 1;
  }
  default:
    return 0; /* (the arrows move over the keys) */
  }
}
void search_start_typing(const char *s) {
  S.q[0] = 0;
  text_in(s);
} /* (typing on a tab opened Search) */
static void results_draw_state(void) {
  if (S.ri >= S.items.n)
    S.ri = S.items.n ? S.items.n - 1 : 0;
  if (S.si >= S.nsug)
    S.si = S.nsug ? S.nsug - 1 : 0;
  if (S.zone == 2 && !S.items.n)
    S.zone = 0;
  if (S.zone == 1 && !S.nsug)
    S.zone = 0;
  if (S.zone == LIVE_CHIP && !chip_shown())
    S.zone = 0;
  if (S.zone == RETRY && !search_failed() && !search_busy())
    S.zone = 0;
  if (S.zone == 0 && !show_keys())
    S.zone = QUERY_FIELD; /* (no keys drawn: a gamepad was unplugged, or the focus came back from the results) */
}
/* the same title from two sources (an IMDb id and another addon's id): the same kind, name and year */
static int same_title(const Item *a, const Item *b) {
  if (a->video || b->video)
    return !strcmp(a->id, b->id); /* (two videos may well have one name) */
  return !strcmp(a->id, b->id) ||
         (!strcmp(a->type, b->type) && !strcasecmp(a->name, b->name) && !strncmp(a->metaLine, b->metaLine, 4));
}
/* a notice an addon sends as a result (its search failing, a missing key): not a title. Its id says so, or a name
   saying so on an id that is no title's */
static int has_word(const char *s, const char *const *w, int n) { /* w lower-case */
  for (int i = 0; i < n; i++) {
    size_t L = strlen(w[i]);
    for (const char *p = s; *p; p++)
      if (!strncasecmp(p, w[i], L))
        return 1;
  }
  return 0;
}
static int notice_item(const Item *it) {
  static const char *const ID[] = { "error", "unavailable", "notice", "placeholder", "failed" },
                           *NM[] = { "unavailable", "error", "failed", "api key", "not configured", "try again" };
  static const char *const TP[] = { "tt", "tmdb:", "tvdb:", "kitsu:", "mal:", "anilist:", "anidb:", "imdb" };
  if (has_word(it->id, ID, 5))
    return 1;
  for (int i = 0; i < 8; i++)
    if (!strncmp(it->id, TP[i], strlen(TP[i])) && (i || (it->id[2] >= '0' && it->id[2] <= '9')))
      return 0;
  return has_word(it->name, NM, 6);
}
/* the results being put together: each with what makes it the same title as another (same_title), as two numbers, so
   that hundreds of them are compared quickly */
typedef struct {
  unsigned id, name;
  int cine;
} MKey;
typedef struct {
  Item *it;
  MKey *k;
  int n, cap, keep; /* keep: the first ones are on show and stay as they are */
} Mix;
static MKey mix_key(const Item *it, int cine) {
  MKey k = { 5381, 5381, cine };
  for (const char *p = it->id; *p; p++)
    k.id = k.id * 33 + (unsigned char)*p;
  for (const char *p = it->type; *p; p++)
    k.name = k.name * 33 + (unsigned char)*p;
  for (const char *p = it->name; *p; p++)
    k.name = k.name * 33 + (unsigned char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
  for (int i = 0; i < 4 && it->metaLine[i]; i++)
    k.name = k.name * 33 + (unsigned char)it->metaLine[i];
  return k;
}
static void mix_add(Mix *m, const Item *it, int cine) {
  if (!it->id[0] || (!tmcol_is(it) && notice_item(it)))
    return;
  MKey k = mix_key(it, cine);
  for (int d = 0; d < m->n; d++)
    if ((m->k[d].id == k.id || m->k[d].name == k.name) && same_title(&m->it[d], it)) {
      if (d >= m->keep && m->k[d].cine && !cine && !strcmp(m->it[d].id, it->id) && it->name[0]) {
        m->it[d] = *it;
        m->k[d] = k;
      }
      return;
    }
  if (m->n < m->cap) {
    m->k[m->n] = k;
    m->it[m->n++] = *it;
  }
}
/* all the answers so far in one list, and nothing left out. keep: that many of the titles on show stay first, as they
   are; what is new comes after them */
static ItemList mix_answers(int keep) {
  int cap = keep + S.col.n + S.top.n, most = 0;
  for (int c = 0; c < S.ncat; c++) {
    cap += S.cat[c].n;
    if (S.cat[c].n > most)
      most = S.cat[c].n;
  }
  ItemList out = { 0 };
  Mix m = { calloc(cap + 1, sizeof(Item)), malloc((cap + 1) * sizeof(MKey)), 0, cap, keep };
  if (!m.it || !m.k) {
    free(m.it);
    free(m.k);
    return out;
  }
  for (; m.n < keep; m.n++) {
    m.it[m.n] = S.items.items[m.n];
    m.k[m.n] = mix_key(&m.it[m.n], 0);
  }
  for (int i = 0; i < S.col.n; i++)
    mix_add(&m, &S.col.items[i], 0); /* a collection card goes first; the titles stay as they were */
  for (int i = 0; i < S.top.n; i++)
    mix_add(&m, &S.top.items[i], 0);
  for (int j = 0; j < most; j++)
    for (int c = 0; c < S.ncat; c++)
      if (j < S.cat[c].n)
        mix_add(&m, &S.cat[c].items[j], S.catCine[c]); /* the catalogs take turns */
  if (strcmp(S.askedQ, S.q)) {
    int k = keep;
    for (int i = keep; i < m.n; i++)
      if (still_fits(m.it[i].name))
        m.it[k++] = m.it[i];
    m.n = k;
  } /* typed on since: what still fits */
  free(m.k);
  out.n = m.n;
  out.items = realloc(m.it, (m.n + 1) * sizeof(Item));
  if (!out.items)
    out.items = m.it;
  return out;
}
/* the viewer is among the results: what is on show stays in its place. Results of the words before these are let go
   when the first answer comes, unless the viewer has moved to one of them since */
static int results_held(void) {
  return S.items.n && (S.hold || (S.zone == 2 && (S.shownTok == S.tok || S.pickTok == S.tok)));
}
static void merge(void) {
  S.mixDue = 0;
  int keep = results_held() ? S.items.n : 0;
  ItemList mix = mix_answers(keep);
  Item *out = mix.items;
  int n = mix.n;
  int changed = n != S.items.n;
  for (int i = 0; !changed && i < n; i++)
    if (strcmp(out[i].id, S.items.items[i].id))
      changed = 1;
  /* an answer that comes later puts its titles among the others: the focus stays on its title, not on its place */
  if (changed && S.zone == 2 && S.ri < S.items.n)
    for (int i = 0; i < n; i++)
      if (same_title(&out[i], &S.items.items[S.ri])) {
        S.ri = i;
        break;
      }
  itemlist_clear(&S.items);
  S.items.items = out;
  S.items.n = n;
  if (n)
    S.shownTok = S.tok;
  posters_resolve();
  if (changed && n && !keep)
    timer_start(&S.gridIn, 0.3f); /* new results fade in */
  int all = S.topDone && S.catGone;
  for (int c = 0; c < S.ncat; c++)
    all = all && S.catDone[c];
  S.final = all;
  S.loading = !S.final;
  int mine = !strcmp(S.askedQ, S.q); /* answers for the query on screen (not one typed over since) */
  if (mine && n && !(qLogged & 4)) {
    qLogged |= 4;
    S.tFirst = (int)((app_now() - qAt) * 1000);
    SSTAT("first results on screen, %d", n);
  }
  if (mine && all && !(qLogged & 1)) {
    qLogged |= 1;
    SSTAT("all answered, %d results", n);
    /* one line per search, always (Share logs): where the time went, counted from the last key */
    fprintf(
        stderr,
        "[search] took: imdb %d ms, first results %d ms, %d catalogs asked at %d ms, %d empty or failed, slowest %d ms (catalog %d), %d results (%d MB device)\n",
        S.tImdb, S.tFirst, S.ncat, S.tCats, S.nEmpty, S.tSlow, S.slowC, n, plat_mem_total_mb());
  }
  /* (the collections are an extra: kept once they answered, never waited for) */
  if (mine && all && S.colDone && !S.topFail)
    smem_put(S.q, &S.items);
  int lost = 0;
  for (int c = 0; c < S.ncat; c++)
    lost += S.catFail[c] != 0;
  S.fail = !all || n ? FAIL_NONE /* (said in the hint line, never as a card) */
           : (lost || S.topFail) && lost == S.ncat && (liveOnly || S.topFail) && net_link_down() ? FAIL_LINK
           : S.topFail && !liveOnly && sb_search_imdb()                                          ? FAIL_ALL
           : !lost                                                                               ? FAIL_NONE
           : lost == S.ncat                                                                      ? FAIL_ADDONS
                                                                                                 : FAIL_SOME;
  if (S.phone && n && SCR == SCR_SEARCH) {
    S.phone = 0;
    S.zone = 2;
    S.ri = 0;
    topNav.active = 0;
  } /* typed on the phone: the results take the focus */
  results_draw_state();
}
static void on_sug(ItemList *l, char names[6][128], int nn, void *ud) {
  if ((unsigned)(uintptr_t)ud != S.tok) {
    if (l)
      itemlist_free(l);
    return;
  }
  itemlist_clear(&S.top);
  S.topFail = !l || l->total < 0;
  if (l) {
    S.top = *l;
    free(l);
    if (!sb_search_imdb())
      itemlist_clear(&S.top); /* (only its words, then) */
  }
  S.nsug = 0;
  for (int i = 0; i < nn && S.nsug < 6; i++) {
    int dup = 0;
    for (int k = 0; k < S.nsug; k++)
      if (!strcasecmp(S.sug[k], names[i]))
        dup = 1;
    if (!dup && names[i][0])
      snprintf(S.sug[S.nsug++], 128, "%s", names[i]);
  }
  SSTAT("imdb %s, %d titles", S.topFail ? "failed" : "answered", S.top.n);
  S.tImdb = (int)((app_now() - qAt) * 1000);
  S.topDone = 1;
  merge();
}
/* the collections: a failed or empty answer leaves the results as they are (an extra, never an error) */
static void on_col(ItemList *l, void *ud) {
  if ((unsigned)(uintptr_t)ud != S.tok) {
    itemlist_free(l);
    return;
  }
  itemlist_clear(&S.col);
  if (l) {
    S.col = *l;
    free(l);
  }
  SSTAT("tmdb collections answered, %d", S.col.n);
  S.colDone = 1;
  merge();
}
/* a catalog's answer: the query's token above, the catalog's place in the low 5 bits */
static void on_cat(ItemList *l, int cached, void *ud) {
  (void)cached;
  uintptr_t t = (uintptr_t)ud;
  int c = (int)(t & 31);
  if ((unsigned)(t >> 5) != (S.tok & 0x7ffffff) || c >= S.ncat) {
    itemlist_free(l);
    return;
  }
  itemlist_clear(&S.cat[c]);
  ItemList none = { 0 }; /* no memory for the answer: the catalog counts as failed and empty */
  none.total = -1;
  if (!l)
    l = &none;
  S.catFail[c] = l->total < 0;
  if (!S.catFail[c]) {
    int k = 0;
    for (int i = 0; i < l->n; i++)
      if (!notice_item(&l->items[i]))
        k++;
      else
        fprintf(stderr, "[search] catalog %d sent a notice, left out: %s (%s)\n", c, l->items[i].name, l->items[i].id);
    S.catFail[c] = l->n > 0 && !k;
  } /* only notices: failed too */
  SSTAT("catalog %d %s, %d titles", c, S.catFail[c] ? "failed" : "answered", l->n);
  {
    int t = (int)((app_now() - qAt) * 1000);
    if (t > S.tSlow) {
      S.tSlow = t;
      S.slowC = c;
    }
    if (!l->n || S.catFail[c])
      S.nEmpty++;
  }
  S.cat[c] = *l;
  if (l != &none)
    free(l);
  S.catDone[c] = 1;
  S.mixDue = 1;
}
static void urlenc(const char *s, char *out, size_t cap) {
  size_t o = 0;
  for (; *s && o + 4 < cap; s++) {
    unsigned char c = *s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
      out[o++] = c;
    else
      o += snprintf(out + o, cap - o, "%%%02X", c);
  }
  out[o] = 0;
}
static void live(void) {
  char q[48];
  snprintf(q, sizeof q, "%s", S.q);
  char *e = q + strlen(q);
  while (e > q && e[-1] == ' ')
    *--e = 0;
  const char *p = q;
  while (*p == ' ')
    p++;
  cancel_asked();
  snprintf(S.askedQ, sizeof S.askedQ, "%s", S.q);
  S.catGone = 0;
  S.tImdb = S.tFirst = S.tCats = S.tSlow = S.nEmpty = 0;
  S.slowC = -1;
  S.tok++;
  S.mixDue = 0;
  S.topDone = 0;
  S.topFail = 0;
  S.fail = FAIL_NONE;
  S.colDone = 1;
  itemlist_clear(&S.col);
  for (int c = 0; c < S.ncat; c++) {
    S.catDone[c] = 0;
    S.catFail[c] = 0;
    itemlist_clear(&S.cat[c]);
  }
  S.ncat = 0;
  S.drawn = 1;
  if (!*p) {
    itemlist_clear(&S.items);
    S.nsug = 0;
    S.loading = 0;
    S.final = 1;
    recent_show();
    results_draw_state();
    return;
  }
  S.loading = 1;
  S.final = 0;
  if (liveOnly) { /* channels only: IMDb knows none */
    itemlist_clear(&S.top);
    S.nsug = 0;
    S.topDone = 1;
    S.reqSug = 0;
  } else {
    SSTAT("asked imdb for \"%s\"", p);
    S.reqSug = sb_suggest(p, on_sug, (void *)(uintptr_t)S.tok);
    /* the collections whose name fits, asked with the same pause as IMDb (not on a phone or tablet: their page is
       the TV's grid, which has no touch layout) */
    if (tmdb_has_key() && !form_touch()) {
      S.reqCol = tmcol_search(p, i18n_lang(), on_col, (void *)(uintptr_t)S.tok);
      S.colDone = S.reqCol == 0;
    }
  }
  S.catAt = qAt + CAT_PAUSE;
  S.catPending = 1; /* (cat_go at once when the query came whole: a suggestion, the phone, Enter) */
}
static void cat_go(void) {
  char q[48];
  snprintf(q, sizeof q, "%s", S.askedQ);
  char *e = q + strlen(q);
  while (e > q && e[-1] == ' ')
    *--e = 0;
  const char *p = q;
  while (*p == ' ')
    p++;
  CatalogDef *defs = malloc(NCAT * sizeof *defs); /* (4-5 KB each: not on the stack) */
  if (!defs) {
    drop_asked();
    S.catGone = 1;
    merge();
    return;
  }
  channelSearchSerial = store_serial();
  int n = sb_search_defs_chosen(p, defs, NCAT, liveOnly);
  if (!n && liveOnly) { /* no Live TV catalogue searches: nothing to ask (the page says so) */
    free(defs);
    drop_asked();
    S.catGone = 1;
    merge();
    return;
  }
  if (!n && !sb_search_defs_type(p, defs, 1, 0)) {
    char enc[200];
    urlenc(p, enc, sizeof enc);
    const char *ty[2] = { "movie", "series" }; /* no installed catalog searches: Cinemeta's */
    for (int i = 0; i < 2; i++) {
      memset(&defs[n], 0, sizeof defs[n]);
      snprintf(defs[n].type, sizeof defs[n].type, "%s", ty[i]);
      snprintf(defs[n].url, sizeof defs[n].url, CINEMETA "/catalog/%s/top/search=%s.json", ty[i], enc);
      n++;
    }
  }
  for (int c = 0; c < S.ncat; c++)
    itemlist_clear(&S.cat[c]);
  S.ncat = n;
  S.catGone = 1;
  S.tCats = (int)((app_now() - qAt) * 1000);
  for (int c = 0; c < n; c++)
    S.catDone[c] = S.catFail[c] = 0;
  for (int c = 0; c < n; c++)
    S.catCine[c] = !strncmp(defs[c].url, CINEMETA, strlen(CINEMETA));
  fprintf(stderr, "[search] \"%s\" in %d catalog(s)%s\n", p, n,
          n == NCAT ? " (the most asked: any more that search are left out)" : "");
  SSTAT("asked %d catalog(s)", n);
  int mb = plat_mem_total_mb(), two = !(mb > 0 && mb < 1200); /* a small device (Firestick): its previews' lane keeps no
                                                                 connections, so everything stays on the quick one */
  int most = (two ? 640 : 320) / (n ? n : 1); /* titles kept of each answer: 20 to 100, about 2 MB in all */
  most = most < 20 ? 20 : most > 100 ? 100 : most;
  for (int c = 0; c < n; c++)
    S.reqCat[c] = sb_search_catalog(
        defs[c].url, defs[c].type, most, two && (c & 1), on_cat,
        (void *)(uintptr_t)(((uintptr_t)(S.tok & 0x7ffffff) << 5) |
                            (uintptr_t)c)); /* else every other one on the previews' lane: idle on Search */
  free(defs);
  if (!n)
    merge(); /* only IMDb is asked: it is whole with IMDb's answer, which may be here already */
}
static void cat_now(void) {
  if (S.catPending) {
    S.catPending = 0;
    cat_go();
  }
}
/* the QR for typing on the phone, and what arrives from it (asked only while Search is up) */
static void phone_ask(void) {
  if (!SB_PHONE_TYPE || form_touch())
    return; /* (a phone types on itself) */
  if (S.qrOk) {
    httpd_start();
    return;
  }
  S.qrAt = app_now();
  S.qrOk = httpd_url("", S.qrUrl, sizeof S.qrUrl);
}
static void phone_tick(void) {
  double now = app_now();
  if (!SB_PHONE_TYPE)
    return;
  if (!S.qrOk && now - S.qrAt >= 2.5)
    phone_ask(); /* no network address yet: again in a moment */
  if (!S.qrOk || now - S.typedAt < 0.1)
    return;
  S.typedAt = now; /* (a lock and a number: cheap. Every 2 s, as it was, a phone's search started up to 2 s late) */
  char t[96];
  int sq = httpd_typed(S.seqKnown ? S.seq : 0, t, sizeof t);
  if (!S.seqKnown) {
    S.seqKnown = 1;
    S.seq = sq;
    return;
  } /* what was typed before this visit stays out */
  if (sq > S.seq) {
    S.seq = sq;
    S.phone = 1;
    app_glow_kick();
    copy_query(t);
    qAt = app_now();
    qLogged = 0;
    S.livePending = 0;
    if (!from_memory()) {
      keep_fitting(); /* (what the results hold on to is never another query's) */
      live();
      cat_now();
    }
  }
}
/* Search opened: one small request to IMDb and to each searching addon's host, so the lookup and the TLS handshake are
   done before the first letter (the workers share DNS answers and TLS sessions). At most once a minute */
static void warm_done(int st, const unsigned char *b, size_t n, void *ud) {
  (void)st;
  (void)b;
  (void)n;
  (void)ud;
}
static void warm_hosts(void) {
  static double imdbAt = -100, catalogAt[3] = { -100, -100, -100 };
  double now = app_now();
  if (!liveOnly && now - imdbAt >= 60) {
    imdbAt = now;
    net_get_bg("https://v3.sg.media-imdb.com/suggestion/a/a.json", 5000, warm_done, NULL);
  }
  if (now - catalogAt[liveOnly] < 60)
    return;
  catalogAt[liveOnly] = now;
  CatalogDef *d = malloc(NCAT * sizeof *d);
  int n = d ? sb_search_defs_chosen("a", d, NCAT, liveOnly) : 0;
  char seen[8][128];
  int ns = 0;
  for (int i = 0; i < n && ns < 8; i++) {
    const char *h = strstr(d[i].path, "://");
    if (!h)
      continue;
    h += 3;
    size_t L = strcspn(h, "/");
    if (L >= 128)
      continue;
    int dup = 0;
    for (int k = 0; k < ns; k++)
      if (strlen(seen[k]) == L && !strncmp(seen[k], h, L))
        dup = 1;
    if (dup)
      continue;
    snprintf(seen[ns++], 128, "%.*s", (int)L, h);
    char u[ADDON_URL_MAX];
    const char *c = strstr(d[i].path, "/catalog/"), *q = strchr(d[i].path, '?');
    snprintf(u, sizeof u, "%.*s/manifest.json%s",
             c   ? (int)(c - d[i].path)
             : q ? (int)(q - d[i].path)
                 : (int)strlen(d[i].path),
             d[i].path, q ? q : "");
    net_get_bg(u, 5000, warm_done, NULL);
  }
  free(d);
}
static void enter(const void *p) {
  (void)p;
  warm_hosts();
  if (liveOnly && channelSearchSerial != store_serial())
    set_q(S.q);
  recent_show(); /* (another profile's, or one more since) */
  S.zone = (S.zone == 2 && S.items.n) ? 2 : query_is_field() ? QUERY_FIELD : 0;
  timer_start(&S.in, 0.42f);
  results_draw_state();
  S.typedAt = app_now() - 0.8;
  phone_ask();
}
static void leave(void) {
  if (native_field() && SDL_IsTextInputActive())
    SDL_StopTextInput();
} /* Search keeps its query and results for when you come back */
static const Item *focused(void) {
  return S.zone == 2 && S.ri < S.items.n ? &S.items.items[S.ri] : NULL;
}
/* from the keys, the words or the chip into what is under them: the results, or Try again where there are none */
static int to_results(void) {
  if (S.items.n) {
    S.zone = 2;
    S.ri = 0;
    S.pickTok = S.tok;
  } else if (search_failed())
    S.zone = RETRY;
  else
    return 0;
  return 1;
}
static void again(void) {
  if (!search_failed())
    return;
  S.phone = 1; /* (the results take the focus when they come) */
  search_now();
}
int search_erasing(void) { /* the ring is on Backspace: a held OK goes on erasing */
  return S.zone == 0 && !topNav.active && key_at(S.kr, S.kc) == NK + 1;
}
static int key(int k) {
  int rows = rows_of(), C = grid()->cols;
  int z0 = S.zone, kr0 = S.kr, kc0 = S.kc, si0 = S.si, ri0 = S.ri;
  if (native_field() && SDL_IsTextInputActive()) {
    if (k == K_OK || k == K_BACK) {
      SDL_StopTextInput();
      if (k == K_OK)
        submit_query();
      return 1;
    }
    /* A D-pad key that gets here was not eaten by the system keyboard: it was dismissed some other way (Android and
       tvOS leave SDL's text input on) or never showed, so the keys must not stay dead until Back.
       "Shown" only counts once text came in: before the first character the flag can be stale (the keyboard is still
       animating in or was dismissed with text input left on), so an arrow then ends the input instead of staying dead.
       Once something was typed the keyboard is really up and the arrow belongs to it. */
    int arrow = k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT;
    if (!arrow || (nativeTyped && SDL_IsScreenKeyboardShown(SDL_GetKeyboardFocus())))
      return 1;
    SDL_StopTextInput();
  }
  results_draw_state(); /* (the keys may have gone since the last key) */
  if (S.zone == QUERY_FIELD) {
    if (k == K_OK) {
      if (native_field())
        native_input();
      else
        submit_query();
    } else if (k == K_UP) {
      topnav_focus();
    } else if (k == K_DOWN && show_keys()) {
      S.zone = 0;
      S.kr = 1; /* (on Q) */
      S.kc = 0;
    } else if (k == K_DOWN || k == K_RIGHT) {
      if (S.nsug) {
        S.zone = 1;
        S.si = 0;
      } else
        to_results();
    } else if (k == K_BACK) {
      return 0;
    }
    return 1;
  }
  if (kbTyped && k == K_OK && S.zone == 0) {
    submit_query();
    return 1;
  }
  if (k != K_OK)
    kbTyped = 0;
  if (S.zone == 0) {
    /* the keys keep their left-to-right order in every language, so the arrows move the way they look; the side
       toward the results is the right (the left in a right-to-left language, where the keyboard sits on the right) */
    int rtl = app_rtl(), vk = rtl ? app_mirror_key(k) : k, last = row_len(S.kr) - 1;
    int out = rtl ? (vk == K_LEFT && S.kc == 0) : (vk == K_RIGHT && S.kc == last);
    float x, y, w;
    if (S.kc > last)
      S.kc = last;
    key_pos(key_at(S.kr, S.kc), &x, &y, &w);
    float mx = x + w / 2;
    if (out) {
      if (S.nsug) {
        S.zone = 1;
        S.si = 0;
      } else if (!to_results() && chip_shown())
        S.zone = LIVE_CHIP;
    } else if (vk == K_LEFT) {
      if (S.kc > 0)
        S.kc--;
    } else if (vk == K_RIGHT) {
      if (S.kc < last)
        S.kc++;
    } else if (k == K_UP) {
      if (S.kr > 0) {
        S.kr--;
        S.kc = key_near(S.kr, mx);
      } else if (query_is_field()) {
        S.zone = QUERY_FIELD;
      } else {
        topnav_focus();
        return 1;
      }
    } else if (k == K_DOWN) {
      if (S.kr < rows) {
        S.kr++;
        S.kc = key_near(S.kr, mx);
      }
    } else if (k == K_OK)
      type_key(key_at(S.kr, S.kc));
    else if (k == K_BACK)
      return 0;
    if (k != K_OK && z0 == S.zone && kr0 == S.kr && kc0 == S.kc)
      nudge_start(&S.nudge, k); /* the key with its ring */
  } else if (S.zone == 1) {
    if (k == K_LEFT) {
      if (S.si > 0)
        S.si--;
      else
        S.zone = 0;
    } else if (k == K_RIGHT) {
      if (S.si < S.nsug - 1)
        S.si++;
    } else if (k == K_DOWN) {
      to_results();
    } else if (k == K_UP) {
      if (chip_shown())
        S.zone = LIVE_CHIP;
      else {
        topnav_focus();
        return 1;
      }
    } else if (k == K_OK && search_recent_clear(S.si)) {
      return 1;
    } else if (k == K_OK) {
      int again = S.recent;
      copy_query(S.sug[S.si]);
      qAt = app_now();
      qLogged = 0;
      S.livePending = 0;
      if (from_memory()) {
        if (again && S.items.n) {
          S.zone = 2;
          S.ri = 0;
        }
      } else {
        S.phone = again; /* (a search made before: the results take the focus when they come) */
        keep_fitting();
        live();
        cat_now();
      }
    } else if (k == K_BACK) {
      S.zone = 0;
      return 1;
    }
    if (k != K_OK && z0 == S.zone && si0 == S.si)
      nudge_start(&S.nudge, k);
  } else if (S.zone == LIVE_CHIP) { /* the Live TV scope's chip, above the suggestions */
    if (k == K_LEFT)
      S.zone = 0;
    else if (k == K_DOWN) {
      if (S.nsug) {
        S.zone = 1;
        S.si = 0;
      } else if (!to_results())
        nudge_start(&S.nudge, k);
    } else if (k == K_UP) {
      topnav_focus();
      return 1;
    } else if (k == K_OK)
      search_set_live_only(liveOnly ? 0 : search_chip_scope());
    else if (k == K_BACK) {
      S.zone = 0;
      return 1;
    } else
      nudge_start(&S.nudge, k);
  } else if (S.zone == RETRY) {
    if (k == K_OK) {
      again();
      return 1;
    }
    if (k == K_LEFT || k == K_BACK)
      S.zone = 0;
    else if (k == K_UP && S.nsug)
      S.zone = 1;
    else if (k == K_UP && chip_shown())
      S.zone = LIVE_CHIP;
    else if (k == K_UP)
      topnav_focus();
    else
      nudge_start(&S.nudge, k);
    if (S.zone != RETRY)
      S.phone = 0; /* (gone elsewhere: the focus stays there) */
  } else {
    S.pickTok = S.tok;
    int r = S.ri / C, c = S.ri % C;
    if (k == K_LEFT) {
      if (c > 0)
        S.ri--;
      else
        S.zone = 0;
    } else if (k == K_RIGHT) {
      if (c < C - 1 && S.ri < S.items.n - 1)
        S.ri++;
    } else if (k == K_UP) {
      if (r > 0)
        S.ri -= C;
      else if (S.nsug)
        S.zone = 1;
      else if (chip_shown())
        S.zone = LIVE_CHIP;
      else {
        topnav_focus();
        return 1;
      }
    } else if (k == K_DOWN) {
      if (S.ri + C < S.items.n)
        S.ri += C;
      else if (r < (S.items.n - 1) / C)
        S.ri = S.items.n - 1;
    } else if (k == K_OK) {
      app_open_item(&S.items.items[S.ri]);
      return 1;
    } else if (k == K_BACK) {
      S.zone = 0;
      return 1;
    }
    if (z0 == S.zone && ri0 == S.ri)
      nudge_start(&S.nudge, k);
  }
  return 1;
}
static void key_rect(int ki, float *x, float *y, float *w) {
  key_pos(ki, x, y, w);
  *x += app_rtl() ? SB_W - LEFT_X - 552 : LEFT_X;
  *y += TOP_Y + 76 + 18; /* (on the right in a right-to-left language, the keys in the same order) */
}
/* the text art of the results around the focus, for their pages (drawn there at 520x175): ready when one opens */
static void logos_ahead(void) {
  static double at0;
  double now = app_now();
  if (now - at0 < 0.5 || S.zone != 2 || liveOnly)
    return;
  at0 = now;
  for (int i = S.ri - grid()->cols; i <= S.ri + grid()->cols; i++) {
    if (i < 0 || i >= S.items.n)
      continue;
    char lu[512];
    sb_logo_of(&S.items.items[i], lu, sizeof lu);
    if (lu[0])
      img_prefetch_pri(lu, 520, 175);
  }
}
/* no results, because the network is gone: the same search again after 5 s, 10, 20 and then every 30 */
static void link_again(void) {
  static double at;
  static int tries;
  static char q[sizeof S.q];
  if (strcmp(q, S.q)) {
    snprintf(q, sizeof q, "%s", S.q);
    at = 0;
    tries = 0;
  }
  if (!search_failed() || S.fail != FAIL_LINK)
    return;
  if (!at)
    at = app_now() + (tries < 3 ? 5 << tries : 30);
  if (app_now() < at)
    return;
  at = 0;
  tries++;
  search_now();
}
static void tick(float dt) {
  {
    static unsigned seen;
    unsigned h = httpd_hits();
    if (h != seen) {
      if (seen && SCR == SCR_SEARCH)
        app_glow_kick();
      seen = h;
    }
  } /* the phone opened the page: the glows feel it */
  logos_ahead();
  timer_tick(&S.in, dt);
  timer_tick(&S.gridIn, dt);
  nudge_tick(&S.nudge, dt);
  tween_tick(&S.kfx, dt);
  tween_tick(&S.caretX, dt);
  tween_tick(&S.kfy, dt);
  tween_tick(&S.kfw, dt);
  tween_tick(&S.sugX, dt);
  ring_tick(&S.ring, dt);
  tween_tick(&S.gridY, dt);
  if (S.livePending && app_now() >= S.liveAt) {
    S.livePending = 0;
    live();
  }
  if (S.catPending && app_now() >= S.catAt) {
    S.catPending = 0;
    cat_go();
  }
  if (S.mixDue)
    merge();
  link_again();
  phone_tick();
  int act = !topNav.active;
  float x, y, w;
  key_rect(key_at(S.kr, S.kc), &x, &y, &w);
  if (!S.kfShown) {
    tween_set(&S.kfx, x);
    tween_set(&S.kfy, y);
    tween_set(&S.kfw, w);
    S.kfShown = 1;
  } else {
    tween_to(&S.kfx, x, 0.14f, EASE_OUT);
    tween_to(&S.kfy, y, 0.14f, EASE_OUT);
    tween_to(&S.kfw, w, 0.14f, EASE_OUT);
  }
  const Grid *g = grid();
  int row = S.ri / g->cols;
  if (!app_scroll_hold())
    tween_to(&S.gridY, -(row > 1 ? (row - 1) * g->py + g->lead : 0), 0.3f,
             EASE_OUT); /* (a desktop's hover: the results stay put) */
  if (act && S.zone == 2 && S.ri < S.items.n) {
    float gx = tile_x(S.ri, app_rtl()), gy = row * g->py;
    ring_to(&S.ring, gx, gy, 0);
  } else
    ring_hide(&S.ring);
}
static void ptr_off(void) {
  topnav_leave();
}
static void key_focus(int ki, int b) {
  (void)b;
  int kr, kc;
  key_rc(ki, &kr, &kc);
  ptr_off();
  if (S.zone != 0 || S.kr != kr || S.kc != kc) {
    S.zone = 0;
    S.kr = kr;
    S.kc = kc;
  }
}
static void sug_focus(int i, int b) {
  (void)b;
  ptr_off();
  if (S.zone != 1 || S.si != i) {
    S.zone = 1;
    S.si = i;
  }
}
static void chip_focus(int i, int b) {
  (void)i;
  (void)b;
  ptr_off();
  S.zone = LIVE_CHIP;
}
static void chip_click(int i, int b) {
  (void)i;
  (void)b;
  ptr_off();
  S.zone = LIVE_CHIP;
  search_set_live_only(liveOnly ? 0 : search_chip_scope());
}
static void res_focus(int i, int b) {
  (void)b;
  ptr_off();
  S.pickTok = S.tok;
  if (S.zone != 2 || S.ri != i) {
    S.zone = 2;
    S.ri = i;
  }
}
static void retry_focus(int a, int b) {
  (void)a;
  (void)b;
  ptr_off();
  S.zone = RETRY;
}
static void query_focus(int a, int b) {
  (void)a;
  (void)b;
  ptr_off();
  S.zone = query_is_field() ? QUERY_FIELD : 0;
}
static void query_activate(int a, int b) {
  query_focus(a, b);
  if (native_field())
    native_input();
}
static void query_clear(int a, int b) {
  query_focus(a, b);
  type_key(NK + 2);
}
static void draw(void) {
  int rtl = app_rtl();
  float ia = ease_apply(EASE_CSS_EASE, timer_x(&S.in)), iy = 22 * (1 - ia);
  int act = !topNav.active;
  gfx_opacity_push(S.in.on ? ia : 1);
  gfx_offset_push(0, S.in.on ? iy : 0); /* the pieces rise in; the grid only fades (its own scroll stays) */
  /* the query box */
  float qx = rtl ? SB_W - LEFT_X - 552 : LEFT_X, qy = TOP_Y;
  gfx_rrect(qx, qy, 552, 76, 20, WHITE_A(18));
  int keys = show_keys();
  gfx_ring(qx, qy, 552, 76, 20, act && S.zone == QUERY_FIELD ? 3 : 1, act && S.zone == QUERY_FIELD ? ACC : WHITE_A(26));
  if (query_is_field()) {
    hit_add(qx, qy, 552, 76, query_focus, query_activate, 0, 0);
    hit_text_last();
  }
  if (!keys && S.q[0]) {
    float bx = rtl ? qx : qx + 500;
    icon_draw("ph_close", bx + 14, qy + 26, 24, WHITE_A(191));
    hit_act(bx, qy, 52, 76, query_clear, 0, 0);
  }
  icon_draw("search_box", rtl ? qx + 552 - 24 - 32 : qx + 24, qy + 22, 32, WHITE_A(153));
  float tx = rtl ? qx + 552 - 24 - 32 - 16 : qx + 24 + 32 + 16, th = text_line_height(32);
  /* the text cursor: rounded, gliding to where the next letter goes, solid while typing, else a soft slow breath */
  float cw = 0;
  if (sel_on() && !rtl) {
    float sw = text_width(S.q, 32, 600, 0);
    gfx_rect(tx, qy + 20, sw < 552 - 120 ? sw : 552 - 120, 36, col_alpha(ACC | 0xff000000u, 0.4f));
  }
  if (S.q[0])
    cw = text_draw(S.q, tx, qy + (76 - th) / 2, 32, 600, WHITE_A(255), 0, 552 - 120, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  else
    text_draw(liveOnly ? search_scope_hint() : T("Search films and series"), rtl ? tx - 14 : tx + 14,
              qy + (76 - th) / 2, 32, 500, WHITE_A(133), 0, 552 - 120, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  {
    float want = S.q[0] ? cw + 4 : 0;
    if (S.caretX.to != want) {
      if (!S.caretSeen)
        tween_set(&S.caretX, want);
      else
        tween_to(&S.caretX, want, 0.12f, EASE_OUT);
      S.caretAt = app_now();
    }
    S.caretSeen = 1;
    double since = app_now() - S.caretAt;
    float ca = since < 0.6 ? 1 : 0.35f + 0.65f * (0.5f + 0.5f * cosf((float)((since - 0.6) * 6.2832 / 1.1)));
    float cx = rtl ? tx - S.caretX.v - 3 : tx + S.caretX.v;
    gfx_rrect(cx, qy + 20, 3, 36, 1.5f, col_alpha(ACC2 | 0xff000000u, ca));
  }
  if (keys) {
    /* the keyboard: the accent block slides under the focused key */
    int all = NK + row_len(SEARCH_KROWS);
    for (int i = 0; i < all; i++) {
      float x, y, w;
      key_rect(i, &x, &y, &w);
      hit_add(x, y, w, 66, key_focus, NULL, i, 0);
      gfx_rrect(x, y, w, 66, 14, WHITE_A(15));
    } /* every key's plate, under the accent too: no hole where it glides to */
    if (act && S.zone == 0) {
      gfx_offset_push(nudge_x(&S.nudge), nudge_y(&S.nudge));
      gfx_rrect(S.kfx.v, S.kfy.v, S.kfw.v, 66, 14, ACC);
      gfx_offset_pop();
    }
    for (int i = 0; i < all; i++) {
      float x, y, w;
      key_rect(i, &x, &y, &w);
      int f = act && S.zone == 0 && key_at(S.kr, S.kc) == i;
      float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
      uint32_t fg = f ? ACC_FG : WHITE_A(219);
      if (i < NK) {
        char s[8];
        key_text(i, 1, s, sizeof s);
        text_draw(s, x + w / 2 + nx, y + (66 - text_line_height(28)) / 2 + ny, 28, 700, fg, 0, 0, ALIGN_CENTER);
      } else if (i == NK + 3) {
        char s[32] = "abc";
        if (!own_keys())
          osk_page_name(s, sizeof s);
        text_draw(s, x + w / 2 + nx, y + (66 - text_line_height(24)) / 2 + ny, 24, 700, fg, 0, w - 16, ALIGN_CENTER);
      } else if (i == NK + 2)
        text_draw(T("Clear"), x + w / 2 + nx, y + (66 - text_line_height(24)) / 2 + ny, 24, 700, fg, 0.4f, w - 16,
                  ALIGN_CENTER);
      else if (i == NK)
        text_draw(T("Space"), x + w / 2 + nx, y + (66 - text_line_height(24)) / 2 + ny, 24, 700, fg, 0.4f, w - 16,
                  ALIGN_CENTER);
      else
        icon_draw("backspace", x + w / 2 - 15 + nx, y + 18 + ny, 30, fg);
    }
  }
  /* the QR for typing on the phone, under the keyboard (the code only where the TV has a network address) */
  if (S.qrOk) {
    float qy = TOP_Y + 76 + 18 + (keys ? (rows_of() + 1) * 74 : 0) + 30, qx = rtl ? SB_W - LEFT_X - 150 : LEFT_X;
    if (!qr_draw(S.qrUrl, qx, qy, 150, 14, 8))
      gfx_rrect(qx, qy, 150, 150, 14, WHITE_A(20));
    const char *t1 = T("Type on your phone"), *t2 = T("Scan to type or dictate on your phone");
    float tw = 552 - 150 - 22, lh2 = 31;
    static int n2;
    static unsigned n2Lg;
    if (n2Lg != i18n_gen()) {
      n2Lg = i18n_gen();
      n2 = text_wrap_count(t2, tw, 3, 23, 400, 0);
    } /* once per language */
    float th = text_line_height(24) + 6 + n2 * lh2, ty = qy + 75 - th / 2, tx = rtl ? qx - 22 : qx + 150 + 22;
    text_draw(t1, tx, ty, 24, 700, WHITE_A(255), 0, tw, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    text_draw_wrapped(t2, tx, ty + text_line_height(24) + 6 + (lh2 - text_line_height(23)) / 2, tw, 3, 23, 400,
                      WHITE_A(191), 0, rtl ? ALIGN_RIGHT : ALIGN_LEFT, lh2);
  }
  /* the right side: hint, suggestions, the grid */
  float rx = rtl ? SB_W - RIGHT_X : RIGHT_X, ry = TOP_Y;
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  int busy = search_busy(); /* (typing's pause before the search, or answers still out) */
  float chipW = chip_shown() ? text_width(search_chip_label(), 24, 600, 0) + 56 : 0; /* (the hint leaves room for it) */
  if (S.drawn || busy) {
    static char h[160], hq[48];
    static int hn = -1, hLive, hFail;
    static unsigned hLg; /* the hint line: made when the query, the results, the busy state or the language change */
    int noLive = liveOnly && search_scope_none();
    int hs = noLive ? 5 : S.recent ? 6 : !S.q[0] ? 0 : S.items.n ? 1 : busy ? 3 : S.fail ? 2 : 4;
    if (hLg != i18n_gen() || hn != hs || hLive != liveOnly || hFail != S.fail || strcmp(hq, S.q)) {
      hLg = i18n_gen();
      hFail = S.fail;
      hn = hs;
      hLive = liveOnly;
      snprintf(hq, sizeof hq, "%s", S.q);
      if (hs == 5)
        h[0] = 0; /* the empty state below says it */
      else if (hs == 0)
        snprintf(h, sizeof h, "%s", liveOnly ? search_scope_hint() : T("Type to search films and series"));
      else if (hs == 6)
        snprintf(h, sizeof h, "%s", T("Recent searches"));
      else if (hs == 3)
        snprintf(h, sizeof h, "%s", T("Searching…"));
      else if (hs == 2)
        snprintf(h, sizeof h, "%s", search_failed_words());
      else
        snprintf(h, sizeof h, "%s", T1(hs == 1 ? "Results for “{q}”" : "No results for “{q}”", "q", S.q));
    }
    text_draw(h, rx, ry, 24, 600, WHITE_A(191), 0, GRID_W - (chipW ? chipW + 16 : 0), al);
  }
  if (chip_shown()) { /* the Live TV or Videos scope: a chip at the end of the hint's line */
    const char *cl = search_chip_label();
    float cwid = chipW, chh = 20 + text_line_height(24) + 4;
    float cx = rtl ? rx - GRID_W : rx + GRID_W - cwid, cy = ry - 12;
    int f = act && S.zone == LIVE_CHIP;
    float nx = f ? nudge_x(&S.nudge) : 0;
    hit_add(cx, cy, cwid, chh, chip_focus, chip_click, 0, 0);
    gfx_rrect(cx + nx, cy, cwid, chh, chh / 2, liveOnly ? ACC : WHITE_A(18));
    if (f)
      gfx_ring(cx + nx - 3, cy - 3, cwid + 6, chh + 6, chh / 2 + 3, 3, WHITE_A(255));
    text_draw(cl, cx + nx + cwid / 2, cy + (chh - text_line_height(24)) / 2, 24, 600, liveOnly ? ACC_FG : WHITE_A(209),
              0, cwid - 24, ALIGN_CENTER);
  }
  ry += text_line_height(24) + 18 + (chip_shown() ? 8 : 0);
  if (S.nsug) {
    float cx = 0, xs[6], ws[6];
    static char sw[6][128];
    static float swW[6]; /* each suggestion measured once (per Text size and language) */
    static unsigned swG;
    if (swG != i18n_gen())
      memset(sw, 0, sizeof sw);
    swG = i18n_gen();
    for (int i = 0; i < S.nsug; i++) {
      if (strcmp(sw[i], S.sug[i])) {
        snprintf(sw[i], sizeof sw[i], "%s", S.sug[i]);
        swW[i] = text_width(S.sug[i], 24, 600, 0);
      }
      ws[i] = swW[i] + 40;
      if (ws[i] > 340)
        ws[i] = 340;
      xs[i] = cx;
      cx += ws[i] + 12;
    }
    float want = S.sugX.v;
    if (S.zone == 1) {
      float L = xs[S.si] + want;
      if (L < 0)
        want -= L;
      else if (L + ws[S.si] > GRID_W)
        want -= L + ws[S.si] - GRID_W;
    }
    tween_to(&S.sugX, want, 0.25f, EASE_OUT); /* the focused one whole */
    gfx_clip_push(rtl ? rx - GRID_W : rx, ry, GRID_W, 60);
    for (int i = 0; i < S.nsug; i++) {
      int f = act && S.zone == 1 && i == S.si;
      float x = rtl ? rx - xs[i] - S.sugX.v - ws[i] : rx + xs[i] + S.sugX.v, h = 20 + text_line_height(24);
      float nx = f ? nudge_x(&S.nudge) : 0;
      hit_add(x, ry, ws[i], h, sug_focus, NULL, i, 0);
      if (!f && S.recent && i == S.nsug - 1) /* Clear: not one of the searches */
        gfx_ring(x + nx, ry, ws[i], h, 24, 1.5f, WHITE_A(60));
      else
        gfx_rrect(x + nx, ry, ws[i], h, 24, f ? WHITE_A(255) : WHITE_A(18));
      text_draw(S.sug[i], x + 20 + nx, ry + 10, 24, 600, f ? RGB(17, 17, 17) : WHITE_A(209), 0, ws[i] - 40, ALIGN_LEFT);
    }
    gfx_clip_pop();
    ry += 60;
  }
  if (search_failed() || S.zone == RETRY) { /* (it stays while it is asked again, with the focus on it) */
    const char *b = T("Try again");
    float bw = text_width(b, 26, 600, 0) + 56, bh = 60, bx = rtl ? rx - bw : rx, by = ry + 22;
    int f = act && S.zone == RETRY;
    float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    gfx_rrect(bx + nx, by + ny, bw, bh, bh / 2, f ? ACC : WHITE_A(26));
    text_draw(b, bx + bw / 2 + nx, by + (bh - text_line_height(26)) / 2 + ny, 26, 600, f ? ACC_FG : WHITE_A(230), 0, 0,
              ALIGN_CENTER);
    hit_add(bx, by, bw, bh, retry_focus, NULL, 0, 0);
  }
  gfx_offset_pop();
  gfx_offset_push(0, 0); /* the grid: no rise, it only fades in with the screen */
  float gy = ry + 10;
  gfx_clip_push(rtl ? rx - GRID_W - 22 : rx - 22, gy - 8, GRID_W + 44, 828); /* (room for the focused poster to grow) */
  float ga = S.gridIn.on ? 1 - powf(1 - timer_x(&S.gridIn), 2) : 1;
  gfx_opacity_push(ga);
  gfx_offset_push(nudge_x(&S.nudge) * (S.zone == 2), nudge_y(&S.nudge) * (S.zone == 2) + gy + 12 + S.gridY.v);
  int fi = act && S.zone == 2 && S.ri < S.items.n ? S.ri : -1;
  float hp = app_hold_progress();
  const Grid *g = grid();
  /* only the rows in view, and one more on each side so that its pictures are there when it comes */
  int r0 = (int)(-S.gridY.v / g->py) - 1, r1 = (int)((-S.gridY.v + 828) / g->py) + 1;
  int from = r0 > 0 ? r0 * g->cols : 0, to = (r1 + 1) * g->cols;
  if (to > S.items.n)
    to = S.items.n;
  for (int pass = 0; pass < 2; pass++)
    for (int i = from; i < to; i++) {
      if ((i == fi) != pass)
        continue; /* the focused poster last, over its neighbours as it grows */
      float tw = g->w, th = g->h, x = tile_x(i, rtl), y = i / g->cols * g->py;
      const Item *it = &S.items.items[i];
      if (liveOnly) { /* a channel: its 16:9 tile, the logo on its plate and the name in the band (as the rows') */
        unsigned long long lk = lift_key(&S, i);
        lift_begin(lk, pass, pass ? hp : 0, x, y, tw, th, 16);
        card_draw_wh(it, x, y, tw, th, 1, 1, 1);
        if (pass && hp > 0)
          hold_trace_draw(x, y, tw, th, 16, ease_apply(EASE_IN_OUT, hp));
        lift_end(lk, x, y, tw, th, 16);
        hit_add(x, y, tw, th, res_focus, NULL, i, 0);
        continue;
      }
      const TmdbLoc *L = tmdb_loc(it->type, it->id, 1); /* translated poster and name, in place when they land */
      const char *src = L && L->poster && L->poster[0] ? L->poster : i < S.npu ? S.pu[i] : "";
      unsigned long long lk = lift_key(&S, i);
      lift_begin(lk, pass, pass ? hp : 0, x, y, tw, th, 16);
      GLuint t = src && *src ? img_get_shaped(src, tw, th, 16, card_fit(it, 0)) : 0;
      if (t && i == 0 && (qLogged & 6) == 4) {
        qLogged |= 2;
        SSTAT("first poster on screen");
      }
      if (!t && (!src || !*src || img_shaped_failed(src, tw, th, 16, card_fit(it, 0))))
        ph_surface(x, y, tw, th, 16);
      else {
        if (t && card_fit(it, 0) == FIT_CONTAIN)
          ph_surface(x, y, tw, th, 16);
        ph_picture(t, x, y, tw, th, 16, WHITE_A(255));
      }
      if (tmcol_is(it))
        card_ep_badge(T("Collection"), x, y, tw, 0, 1);
      if (pass && hp > 0)
        hold_trace_draw(x, y, tw, th, 16, ease_apply(EASE_IN_OUT, hp));
      lift_end(lk, x, y, tw, th, 16);
      hit_add(x, y, tw, th + 28, res_focus, NULL, i,
              0); /* (all of the second row's is in sight: one cut by the edge takes a first click to bring it in) */
      text_draw(L && L->name && L->name[0] ? L->name : it->name, rtl ? x + tw - 2 : x + 2, y + th + 12, 25, 600,
                pass ? WHITE_A(255) : WHITE_A(217), 0, 232, al);
    }

  gfx_offset_pop();
  gfx_opacity_pop();
  gfx_clip_pop();
  gfx_offset_pop();
  gfx_opacity_pop();
  if (liveOnly && search_scope_none()) { /* nothing to ask: said, not an empty page */
    text_draw_wrapped(search_scope_none(), rx, TOP_Y + 120, GRID_W - 80, 3, 30, 600, WHITE_A(191), 0, al, 40);
  }
}
Screen searchScreen = { enter, leave, key, tick, draw, focused, NULL, text_in, NULL, NULL, NULL, edit };

/* ---- phones (screens/phone_search.c): the same search, typed on the system's keyboard ---- */
int search_live_only(void) {
  return liveOnly;
}
void search_set_live_only(int on) {
  if (on)
    chipScope = on == SEARCH_VIDEOS ? SEARCH_VIDEOS : SEARCH_LIVE;
  on = on ? chipScope : 0;
  if (on == liveOnly)
    return;
  liveOnly = on;
  if (SCR == SCR_SEARCH)
    warm_hosts();
  drop_asked();
  itemlist_clear(&S.items);
  S.nsug = 0;
  S.ri = S.si = 0;
  if (S.zone == 1 || S.zone == 2)
    S.zone = 0;
  set_q(S.q); /* the same words in the new scope */
}
const char *search_query(void) {
  return S.q;
}
void search_forget(void) {
  for (int i = 0; i < 12; i++)
    smem_drop(&smem[i]);
  drop_asked();
  itemlist_clear(&S.items);
  S.askedQ[0] = 0;
  S.zone = S.ri = S.si = S.nsug = 0;
  if (S.q[0])
    set_q("");
}
void search_set_query(const char *q) {
  set_q(q ? q : "");
}
const ItemList *search_results(void) {
  return &S.items;
}
int search_busy(void) {
  return S.q[0] && (S.livePending || S.catPending || S.loading);
}
int search_sug_list(const char **out, int max) {
  int n = 0;
  for (int i = 0; i < S.nsug && n < max; i++)
    out[n++] = S.sug[i];
  return n;
}
int search_recent(void) {
  return S.recent;
}
int search_recent_clear(int i) {
  if (!S.recent || i != S.nsug - 1)
    return 0;
  store_remove(RQ_KEY);
  recent_show();
  results_draw_state();
  return 1;
}
void search_opened(const Item *it) {
  if (liveOnly || !S.q[0])
    return;
  char w[RQ_CAP];
  rq_words(S.q, it->name, name_fits(it->name, S.q), w);
  cJSON *l = rq_with(store_node(RQ_KEY), w);
  if (l)
    store_set_node(RQ_KEY, l);
}
int search_failed(void) {
  return S.q[0] && S.fail && !search_busy() && !S.items.n;
}
const char *search_failed_words(void) {
  return S.fail == FAIL_LINK     ? T("No internet connection")
         : S.fail == FAIL_ADDONS ? T("Your addons did not answer")
         : S.fail == FAIL_SOME   ? T("Some of your addons did not answer")
                                 : T("Search is unavailable right now. Try again in a moment");
}
void search_hold(int on) {
  S.hold = on;
}
void search_now(void) {
  if (S.livePending || search_failed()) {
    S.livePending = 0;
    live();
  }
  cat_now();
}
