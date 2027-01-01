/* The Library, built for the couch: the focused title on top as on Home (its logo, its facts, two lines about it,
   over its own backdrop), the categories and the sort as one row of round buttons (the focused one opens into a
   pill with its name and count, the current category stays open on a quiet surface, the sort always shows its
   order), and a grid of large posters under them, the focused row on top. */
#include "screens/board.h"
#include "screens/lib.h"
#include "core/form.h"
#include "screens/faces.h"
#include "core/videos.h"
#include "core/pickone.h"
#include "core/keys.h"
#include "core/addons.h"
#include "core/i18n.h"
#include "core/iptv_lists.h"
#include "core/isodate.h"
#include "core/json.h"
#include "core/store.h"
#include "core/debuglog.h"
#include "ui/shared.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include "core/hit.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stddef.h>

#define CHANNELS 6
#define NF 7
#define NB (NF + 3) /* the categories, then the type, Pick for me and the sort */
#define TYB NF /* the type: All, Movies or Shows, with the filters that are not a type themselves */
#define PICK (NF + 1) /* Pick for me: its icon alone, its words while it has the focus */
#define LW 300.0f /* the posters */
#define LSTEP 352.0f
#define COLS lib_cols()
/* five posters a row, and one more for each that fits in a window wider than a TV's picture */
static int lib_cols(void) {
  return SB_W > 1920 ? 5 + (int)((SB_W - 1920) / LSTEP) : 5;
}
#define GRID_X 62.0f
#define GRID_TOP 300.0f
#define ROW0_Y (GRID_TOP + 36)
#define RAIL_X 48.0f
#define RAIL_Y 212.0f
#define PILL_H 60.0f /* as the top bar's */
static const char *F_LB[NF] = { "All", "Movies", "Shows", "In progress", "Watched", "Not watched", "TV Channels" };
static const char *T_KEY[3] = { "all", "movie", "series" };
static const char *T_LB[3] = { "All", "Movies", "Shows" };
static const char *T_IC[3] = { "lib_all", "lib_movie", "lib_series" };
static const char *S_KEY[4] = { "added", "watched", "az", "year" };
static const char *S_LB[4] = { "Recently added", "Recently watched", "A\xe2\x80\x93Z", "Newest" };

typedef struct {
  Item it;
  int cw, done;
  float pct;
  char poster[512];
} LibIt; /* a card: what is drawn. Made for those in view (at): a record like this for every title was 4 KB of each,
            megabytes filled again at every change. poster: the address the card draws */
/* what the filters and the order go by, one of these for every title */
typedef struct {
  double added, seen;
  int year, group; /* group: the title it is, the same for one saved under two catalogues' ids (-1: its own) */
  float pct, left;
  char id[64], name[48]; /* name: its start, for the A-Z order */
  unsigned char type; /* 0 a film, 1 a series, 2 anything else */
  unsigned char tv; /* a channel */
  unsigned char begun, off; /* off: dismissed from Continue Watching, so not In progress either */
  unsigned char part; /* a film left part played */
  unsigned char cw, hist; /* hist: played but never saved, shown only under In progress and Watched */
  unsigned char seenAll, upTo, unknown; /* its own marks' answer: seen; a series still going with every aired episode
                                           seen; no answer yet, its episode list is on its way */
  /* the title's, the same for all its copies: seen under one id is seen */
  unsigned char done, going, wait;
  short card; /* its place in L.cards, if it is still there */
} Row;
#define CARDS 128 /* more than any screen shows */
/* the head's words: its facts (they can come a moment later than the title, then they crossfade in place); mp and
   lftW: the meta line and the time left, measured when the facts are made */
typedef struct {
  int left;
  float pct;
  char meta[200], gen[200], bits[120], lft[80], desc[1024];
  int measured;
  float lftW;
  MetaParts mp;
} Facts;
#define FACTS_WORDS offsetof(Facts, measured) /* what is compared: the words, not their measures */
typedef struct {
  Item it;
  int on;
  char logo[512];
  Facts f;
} Head;
static struct {
  Tween sortDot; /* the lit dot of the sort pill (glides to the order chosen) */
  int built;
  unsigned ver;
  Row *all;
  int nall, capall;
  struct {
    LibIt it;
    int row; /* -1: free */
    unsigned use;
  } *cards;
  unsigned cardUse;
  int waiting; /* titles whose answer is on its way: the counts that hang on it wait too */
  int moved; /* an answer changed and the grid was not made again yet */
  unsigned ans; /* lib_answers_version() the rows were read at */
  double ansAt, loadAt;
  int *items;
  int n;
  int counts[NF];
  int zone; /* 0 the rail, 1 the grid */
  int tab, ri, idx;
  /* the rail: each button glides to its place, its label fades in as it opens; three pills (current, sort, focus) */
  float lw[NB];
  int cntOn, sortWords; /* the filters' counts and the order's words are shown: there is room */
  char lbl[NB][96], cnt[NF][12];
  Tween bx[NB], la[NB], bw[NB]; /* bw: each button's width, gliding as it opens into a pill with its name */
  Pill pc, ps, pf, pt;
  Timer1 press;
  Nudge nudge;
  int laid;
  /* the grid */
  Tween gridY, fsc, osc;
  int fcur, fold;
  Timer1 ringPop, gridIn;
  Tween ringA; /* the focused poster lifts (1.05), the one left settles back */
  /* the head: what is shown, what it replaces (held until the crossfade is over), and what comes next */
  Head cur, prev;
  Facts fprev;
  Timer1 headIn, factsIn;
  char hLogo[512];
  char wantId[64], shownId[64];
  int wantIdx, wantStage;
  double wantAt, logoDeadline, metaDeadline;
  LibIt remIt;
  int remIdx;
  double remAt; /* one just taken out: it fades and shrinks where it was while the ones after move back a place */
} L;

int lib_ph_channels(void) {
  return L.tab == CHANNELS;
}
/* Settings > Tabs > Live TV off takes the channels' filter away too, unless a channel is saved (All does not show
   those, so they would be out of reach) or it is the one open */
static int channels_wanted(void) {
  return L.counts[CHANNELS] > 0 || !strcmp(store_get("liveTab", "false"), "true");
}
static int pick_wanted(void) { /* Settings > Tabs and search > Pick for me */
  return strcmp(store_get("libPick", "true"), "false") != 0;
}
static int filter_on(int i) {
  if (i == PICK)
    return pick_wanted();
  return i != CHANNELS || L.tab == CHANNELS || channels_wanted();
}
static float card_h(void) {
  return lib_ph_channels() ? LW : 450.0f;
}
static float row_h(void) {
  return lib_ph_channels() ? LW + 80 : 486.0f;
}
/* a card's picture: a poster, a channel's square, a video's own 16:9 (these two with their name under it) */
static float pic_h(const Item *it) {
  return it->video == VID_VIDEO ? LW * 9 / 16 : card_is_channel(it) ? LW : card_h();
}

/* ---- the data ---- */
/* the library, or a playlist's lock (its saved channels are listed only while it is open) */
static unsigned lib_ver(void) {
  return lib_version() + iptv_meta_rev();
}
/* a resume point that is not at the very end (Continue Watching's rule; the length may be unknown) */
static int playing(const cJSON *st) {
  double to = js_num(st, "timeOffset", 0), d = js_num(st, "duration", 0);
  return to > 0 && !(d > 0 && to > d * 0.96);
}
/* "2026-01-31T12:34:56.789Z", as nearly every date here: read by hand, sscanf and timegm took most of a rebuild */
static double when_ms(const cJSON *v) {
  const char *s = cJSON_IsString(v) ? v->valuestring : NULL;
  static const char shape[] = "0000-00-00T00:00:00";
  int f[6] = { 0 }, k = 0, i = 0;
  for (; s && shape[i]; i++) {
    if (shape[i] != '0') {
      if (s[i] != shape[i])
        break;
      k++;
    } else if (s[i] >= '0' && s[i] <= '9')
      f[k] = f[k] * 10 + (s[i] - '0');
    else
      break;
  }
  if (!s || shape[i] || f[1] < 1 || f[1] > 12)
    return sb_iso_ms(v);
  double ms = 0, part = 100; /* (a fraction, however many digits: Stremio writes nine) */
  for (const char *c = s + 20; s[19] == '.' && *c >= '0' && *c <= '9' && part >= 1; c++, part /= 10)
    ms += (*c - '0') * part;
  long y = f[0] - (f[1] <= 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400,
       doy = (153 * (f[1] + (f[1] > 2 ? -3 : 9)) + 2) / 5 + f[2] - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return ((double)(era * 146097 + doe - 719468) * 86400 + f[3] * 3600 + f[4] * 60 + f[5]) * 1000 + ms;
}
/* a series' own answer; 1: it moved */
static int answer(Row *o, const cJSON *l) {
  int on, caught, begun, sure = lib_series_answer(l, &on, &caught, &begun), wait = !sure && lib_answer_coming(o->id);
  int moved = o->seenAll != on || o->upTo != caught || o->unknown != wait || o->begun != begun;
  o->seenAll = (unsigned char)on;
  o->upTo = (unsigned char)caught;
  o->unknown = (unsigned char)wait;
  o->begun = (unsigned char)begun;
  return moved;
}
/* the copies of one title (two catalogues' ids) answer together, and which copies are one is looked up again */
static void settle(void) {
  LibGroups *g = lib_groups_new(L.nall);
  unsigned char *all = calloc((size_t)(L.nall ? L.nall : 1), 1);
  enum { SEEN = 1, GOING = 2, WAIT = 4 };
  static const char *TY[3] = { "movie", "series", "" };
  L.waiting = 0;
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < L.nall; i++) {
      Row *o = &L.all[i];
      int is = (o->seenAll ? SEEN : 0) | (o->unknown ? WAIT : 0) |
               ((o->cw || o->upTo || (o->type == 1 && o->begun) || o->part) && !o->off ? GOING : 0);
      if (!pass)
        o->group = o->type < 2 && g ? lib_group(g, TY[o->type], o->id) : -1;
      int one = all && o->group >= 0 && o->group < L.nall;
      if (!pass) {
        if (one)
          all[o->group] |= (unsigned char)is;
        continue;
      }
      if (one)
        is = all[o->group];
      o->done = (is & SEEN) != 0;
      o->wait = !o->done && (is & WAIT);
      o->going = !o->done && (is & GOING);
      L.waiting += o->wait;
    }
  free(all);
  lib_groups_free(g);
}
static void load(void) {
  L.nall = 0;
  L.ans = lib_answers_version();
  L.ansAt = L.loadAt = app_now();
  cJSON *lib = store_node("lib");
  int cap = cJSON_IsObject(lib) ? cJSON_GetArraySize(lib) : 0;
  if (!cap)
    return;
  if (cap > L.capall) {
    Row *r = realloc(L.all, (size_t)(cap + cap / 8) * sizeof *r);
    if (!r)
      return;
    L.all = r;
    L.capall = cap + cap / 8;
  }
  const cJSON *x;
  cJSON_ArrayForEach(x, lib) {
    const char *id = js_str(x, "_id", ""), *name = js_str(x, "name", "");
    if (!name[0] || iptv_hidden(id))
      continue;
    const cJSON *st = js_obj(x, "state");
    const char *type = js_str(x, "type", "");
    int movie = !strcmp(type, "movie"), series = !strcmp(type, "series"), hist = js_bool(x, "removed", 0);
    if (hist && (!js_bool(x, "temp", 0) || !(movie || series)))
      continue;
    Row *o = &L.all[L.nall];
    memset(o, 0, sizeof *o);
    if (strcmp(type, "tv"))
      snprintf(o->id, sizeof o->id, "%s", id);
    else
      addon_id_short(id, o->id, sizeof o->id); /* (as sb_item_id) */
    if (series)
      answer(o, x);
    else
      o->seenAll = (unsigned char)lib_movie_watched(x);
    /* a title played but never saved is kept removed + temp (Continue Watching reads those): it counts as watched or in
       progress here too. One taken out of the list (removed, not temp) stays out */
    int play = playing(st);
    if (hist && !(o->begun || play || (movie && o->seenAll)))
      continue;
    int video = vid_kind(type, id, js_str(x, "posterShape", NULL)), channel = video || sb_type_channel(type);
    o->type = channel ? 2 : series ? 1 : 0;
    o->tv = channel && !video; /* (a video site's channel goes with the videos) */
    o->hist = (unsigned char)hist;
    o->part = movie && play;
    snprintf(o->name, sizeof o->name, "%s", name);
    o->year = atoi(js_str(x, "year", ""));
    if (!o->year)
      o->year = atoi(js_str(x, "releaseInfo", ""));
    o->added = when_ms(cJSON_GetObjectItemCaseSensitive(x, "_ctime"));
    if (!o->added)
      o->added = when_ms(cJSON_GetObjectItemCaseSensitive(x, "_mtime"));
    o->seen = when_ms(cJSON_GetObjectItemCaseSensitive(st, "lastWatched"));
    double to = js_num(st, "timeOffset", 0), d = js_num(st, "duration", 0);
    if (to > 0 && d > 0 && to <= d * 0.96 && (!series || js_str(st, "video_id", "")[0])) { /* (lib_cw_info's rule) */
      o->cw = 1;
      o->pct = (float)(to / d);
      o->left = (float)((d - to) / 60000.0);
    }
    if ((o->cw || o->begun || o->upTo || o->part) && !o->seenAll)
      o->off = (unsigned char)lib_cw_dismissed(x);
    if (!o->seenAll && !o->cw && !o->upTo && !o->begun && !o->part && !channel &&
        !(js_num(st, "timesWatched", 0) > 0) && !(js_num(st, "timeOffset", 0) > 0) &&
        !(js_num(st, "overallTimeWatched", 0) > 0))
      o->seen = 0; /* (adding a title sets its lastWatched as well: nothing of it was watched) */
    o->card = -1;
    L.nall++;
    if (hist && !o->seenAll && !o->cw && !o->upTo && !(series && o->begun) && !o->part && !o->unknown)
      L.nall--; /* (a film played to its very end without being marked: as Continue Watching, not shown) */
  }
  for (int i = 0; L.cards && i < CARDS; i++)
    L.cards[i].row = -1;
  settle();
}
static int type_key(void) {
  const char *s = store_get("libType", "all");
  for (int i = 0; i < 3; i++)
    if (!strcmp(s, T_KEY[i]))
      return i;
  return 0;
}
static int g_ty; /* the type chosen (the Movies, Shows and TV Channels filters say theirs themselves) */
static int pass(const Row *o, int f) {
  if (f == CHANNELS || o->tv)
    return f == CHANNELS && o->tv;
  if (o->hist && f != 3 && f != 4)
    return 0; /* played, never saved: My List itself is what was saved */
  if (g_ty && f != 1 && f != 2 && o->type != g_ty - 1)
    return 0;
  switch (f) {
  case 0:
    return 1;
  case 1:
    return o->type == 0; /* (and an addon's own types: "other", "anime") */
  case 2:
    return o->type == 1;
  case 3:
    return o->going && !o->wait;
  case 4:
    return o->done;
  default:
    return !o->done && !o->going && !o->wait; /* (one dismissed from Continue Watching is here: In progress leaves it out) */
  }
}
/* of two entries of one title: the one with the place it was left at (In progress), then a saved one, then the last
   added */
static int better(const Row *a, const Row *b, int f) {
  if (f == 3 && a->cw != b->cw)
    return a->cw;
  if (a->hist != b->hist)
    return b->hist;
  return a->added > b->added;
}
/* the titles of a filter into out, each once */
static int filtered(int f, int *out, int *best) {
  int n = 0;
  for (int i = 0; best && i < L.nall; i++)
    best[i] = -1;
  for (int j = 0; j < L.nall; j++) {
    if (!pass(&L.all[j], f))
      continue;
    int g = L.all[j].group;
    if (!best || g < 0 || g >= L.nall || best[g] < 0) {
      if (best && g >= 0 && g < L.nall)
        best[g] = n;
      out[n++] = j;
    } else if (better(&L.all[j], &L.all[out[best[g]]], f))
      out[best[g]] = j;
  }
  return n;
}
static int sort_key(void) {
  const char *s = store_get("libSort", "added");
  for (int i = 0; i < 4; i++)
    if (!strcmp(s, S_KEY[i]))
      return i;
  return 0;
}
static int g_sk;
static int cmp(const void *a, const void *b) {
  const Row *x = &L.all[*(const int *)a], *y = &L.all[*(const int *)b];
  double d;
  if (g_sk == 2 && (d = name_cmp(x->name, y->name)) != 0)
    return d > 0 ? 1 : -1;
  if (g_sk == 3 && y->year != x->year)
    return y->year - x->year;
  if (g_sk == 1 && (d = y->seen - x->seen) != 0)
    return d > 0 ? 1 : -1;
  d = y->added - x->added;
  return d > 0 ? 1 : d < 0 ? -1 : 0;
}
static void head_want(void);
/* the debug log: the series In progress, and why each is there. Once for each number of them */
static void begun_log(void) {
  static int told = -1;
  int n = 0;
  if (!debug_logs_on() || L.waiting)
    return;
  for (int i = 0; i < L.nall; i++)
    n += L.all[i].type == 1 && L.all[i].going;
  if (n == told)
    return;
  told = n;
  fprintf(stderr, "[lib] series in progress: %d\n", n);
  for (int i = 0; i < L.nall; i++) {
    const Row *o = &L.all[i];
    if (o->type != 1 || !o->going)
      continue;
    const cJSON *l = lib_get(o->id), *s = js_obj(l, "state"), *e;
    int eps = 0;
    cJSON_ArrayForEach(e, js_obj(s, "wetrakrOwnership"))
      eps += cJSON_GetArraySize(js_arr(e, "play_ids")) > 0 || js_num(e, "unmapped", 0) > 0;
    fprintf(stderr,
            "[lib]   %s (%s): %s, %s, WeTrakr has %d episode(s) of it, last watched %.10s, place %.0f of %.0f s\n",
            o->name, o->id, o->hist ? "not in My List" : "in My List",
            o->upTo ? "every episode out so far is watched, the series is not over"
            : !js_str(s, "watched", "")[0] && !js_arr(s, "watchedEpisodes") && !js_arr(s, "nvEps")
                ? "begun, but no episode is marked as watched"
            : lib_series_fresh(o->id)        ? "episodes left to watch"
            : js_num(s, "timeOffset", 0) > 0 ? "stopped in an episode"
                                             : "its episode list could not be read or is old",
            eps, js_str(s, "lastWatched", "-"), js_num(s, "timeOffset", 0) / 1000, js_num(s, "duration", 0) / 1000);
  }
}
static void render_list(int rise) {
  free(L.items);
  L.items = NULL;
  L.n = 0;
  g_sk = sort_key();
  g_ty = type_key();
  size_t cap = (size_t)(L.nall ? L.nall : 1);
  int *tmp = malloc(cap * sizeof *tmp), *best = malloc(cap * sizeof *best), m = 0;
  for (int t = 0; t < NF; t++) {
    L.counts[t] = tmp ? filtered(t, tmp, best) : 0;
    if (L.waiting && t >= 3 && t <= 5)
      snprintf(L.cnt[t], sizeof L.cnt[t], "\xe2\x80\xa6"); /* (a number that would only change is not shown) */
    else
      snprintf(L.cnt[t], sizeof L.cnt[t], "%d", L.counts[t]);
  }
  if (tmp)
    m = filtered(L.tab, tmp, best);
  free(best);
  if (m)
    qsort(tmp, (size_t)m, sizeof *tmp, cmp);
  L.n = m; /* (every one: the watch history can run past a few hundred; only the rows in view are drawn) */
  L.items = tmp;
  if (L.idx > L.n - 1)
    L.idx = L.n ? L.n - 1 : 0;
  begun_log();
  if (rise)
    timer_start(&L.gridIn, 0.3f + 0.12f);
  /* (the pill row keeps its motion: a filter applied on the move must not snap it) */ /* a new filter or order: the
                                                                                          cards rise into place one
                                                                                          column after another */
}
static void render(void) {
  render_list(1);
}
/* the card of row r, made when it is first looked at and kept while it is among the last CARDS used */
static const LibIt *card_of(int r) {
  int k = L.all[r].card;
  if (!L.cards) {
    if (!(L.cards = calloc(CARDS, sizeof *L.cards)))
      return NULL;
    for (int j = 0; j < CARDS; j++)
      L.cards[j].row = -1;
  }
  if (k >= 0 && L.cards[k].row == r) {
    L.cards[k].use = ++L.cardUse;
    return &L.cards[k].it;
  }
  k = 0;
  for (int j = 0; j < CARDS && L.cards[k].row >= 0; j++)
    if (L.cards[j].row < 0 || L.cards[j].use < L.cards[k].use)
      k = j;
  Row *o = &L.all[r];
  LibIt *c = &L.cards[k].it;
  Item *it = &c->it;
  const cJSON *x = lib_get(o->id);
  const char *type = js_str(x, "type", ""), *vid = lib_vid(x);
  memset(c, 0, sizeof *c);
  snprintf(it->id, sizeof it->id, "%s", o->id);
  it->video = vid_kind(type, it->id, js_str(x, "posterShape", NULL));
  it->crop = sb_shape_crop(it, js_str(x, "posterShape", NULL));
  snprintf(it->type, sizeof it->type, "%s", /* (its own: its addon answers to no other) */
           *type          ? type
           : o->type == 1 ? "series"
                          : "movie");
  snprintf(it->name, sizeof it->name, "%s", js_str(x, "name", o->name));
  snprintf(it->poster, sizeof it->poster, "%s", js_str(x, "poster", ""));
  snprintf(it->background, sizeof it->background, "%s", js_str(x, "background", ""));
  snprintf(it->logo, sizeof it->logo, "%s", js_str(x, "logo", ""));
  snprintf(it->videoId, sizeof it->videoId, "%s", *vid ? vid : it->id);
  c->cw = o->cw;
  c->done = o->done;
  if (o->cw) {
    it->progress = c->pct = o->pct;
    it->left = o->left;
  }
  sb_poster_of(it, c->poster, sizeof c->poster);
  L.cards[k].row = r;
  L.cards[k].use = ++L.cardUse;
  o->card = (short)k;
  return c;
}
static const LibIt *at(int i) { /* the i-th of the grid */
  return i < 0 || i >= L.n ? NULL : card_of(L.items[i]);
}

/* the grid made again under the viewer: the focus stays on its title */
static void render_kept(const char *id, int rise) {
  render_list(rise);
  for (int i = 0; id[0] && i < L.n; i++)
    if (!strcmp(L.all[L.items[i]].id, id)) {
      L.idx = i;
      break;
    }
}
/* ---- the rail ---- */
static int is_open(int i) {
  return i < NF || (i != PICK && L.sortWords);
} /* every filter shows its words (3.0.0: no icon-only filters); "Pick for me" has them over it, with the focus */
/* the words are never cut to fit: the room around them goes first, then the counts, then the words of the type and the
   order */
static void rail_labels(void) {
  const float ICON = 24 + 30 + 24, PAD = 28, PAD_MIN = 11;
  float words = 0, counts = 0, pad = 0, last = 0;
  int nf = 0;
  for (int i = 0; i < NB; i++) {
    snprintf(L.lbl[i], sizeof L.lbl[i], "%s",
             T(i < NF      ? F_LB[i]
               : i == PICK ? "Pick for me"
               : i == TYB  ? T_LB[type_key()]
                           : S_LB[sort_key()]));
    L.lw[i] = text_width(L.lbl[i], 26, 500, 0);
    if (i < NF && filter_on(i)) {
      nf++;
      words += L.lw[i];
      counts += 10 + text_width(L.cnt[i], 26, 500, 0);
    } else if (i == TYB || i == NB - 1)
      last += L.lw[i] = 24 + 30 + 10 + L.lw[i] + 28; /* (an icon, then the words) */
  }
  for (int step = 0; step < 3; step++) {
    L.cntOn = step == 0;
    L.sortWords = step < 2;
    float room = SB_W - 2 * RAIL_X - ICON - (L.sortWords ? last : 2 * ICON) - (nf + 2) * 16;
    pad = (room - words - (L.cntOn ? counts : 0)) / (2 * nf);
    if (pad >= PAD_MIN)
      break;
  }
  pad = clampf(pad, 0, PAD);
  for (int i = 0; i < NF; i++)
    L.lw[i] += 2 * pad + (L.cntOn ? 10 + text_width(L.cnt[i], 26, 500, 0) : 0);
  L.lw[PICK] = pick_wanted() ? ICON : -16; /* (gone with the gap beside it) */
  if (!L.sortWords)
    L.lw[TYB] = L.lw[NB - 1] = ICON;
}
static float btn_w(int i) {
  return L.lw[i];
}
static void rail_paint(int snap) {
  rail_labels();
  float x = 0;
  int fi = L.zone == 0 ? L.ri : -1; /* the bar taking the focus leaves the pill where it was, as the page does */
  float px[NB], pw[NB];
  for (int i = 0; i < NB; i++) {
    float w = btn_w(i);
    if (!filter_on(i)) { /* (its place, for the day it comes back) */
      px[i] = x;
      pw[i] = w;
      tween_set(&L.bx[i], x);
      tween_set(&L.bw[i], w);
      continue;
    }
    if (i == TYB) /* these three sit apart at the far end: they do not filter by category */
      x = SB_W - 2 * RAIL_X - btn_w(NB - 1) - 16 - btn_w(PICK) - 16 - w;
    px[i] = x;
    pw[i] = w;
    if (snap || !L.laid) {
      tween_set(&L.bx[i], x);
      tween_set(&L.bw[i], w);
    } else {
      tween_to(&L.bx[i], x, GLIDE_DUR, GLIDE_EASE);
      tween_to(&L.bw[i], w, GLIDE_DUR, GLIDE_EASE);
    }
    tween_to(&L.la[i], is_open(i) ? 1 : 0, snap ? 0 : 0.18f, EASE_IN_OUT);
    if (snap || !L.laid)
      tween_set(&L.la[i], is_open(i) ? 1 : 0);
    x += w + 16;
  }
  L.laid = 1;
  if (fi != L.tab)
    pill_to(&L.pc, px[L.tab], RAIL_Y, pw[L.tab], PILL_H);
  else
    pill_hide(&L.pc);
  if (fi != NB - 1)
    pill_to(&L.ps, px[NB - 1], RAIL_Y, pw[NB - 1], PILL_H);
  else
    pill_hide(&L.ps);
  if (fi != TYB)
    pill_to(&L.pt, px[TYB], RAIL_Y, pw[TYB], PILL_H);
  else
    pill_hide(&L.pt);
  if (fi >= 0)
    pill_to(&L.pf, px[fi], RAIL_Y, pw[fi], PILL_H);
  else
    pill_hide(&L.pf);
}

/* ---- 3.0.0: My List has no head (a title's backdrop and details over the grid); the grid is the page ---- */
static void head_want(void) {
  L.cur.on = L.prev.on = 0;
  L.wantStage = 0;
}
/* ---- Pick for me: the page of a title of the category shown, at random; one that is not begun or watched yet while
   there are any. A category with none (or the channels, the last one passed on the way to the button) picks from all.
   Back is here again, where OK picks another ---- */
static int pickable(const Row *o, int fresh) {
  return o->type != 2 && (!fresh || (!o->done && !o->going && !o->wait)); /* (a video would start playing) */
}
int lib_pick(void) {
  static Picks picks;
  size_t cap = (size_t)L.nall + 1;
  int *who = malloc(cap * sizeof *who), *best = malloc(cap * sizeof *best), n = 0;
  unsigned *key = malloc(cap * sizeof *key);
  for (int t = L.tab == CHANNELS ? 2 : 0; who && best && key && !n && t < 4; t++) {
    int m = filtered(t < 2 ? L.tab : 0, who, best);
    for (int i = 0; i < m; i++)
      if (pickable(&L.all[who[i]], !(t & 1))) {
        unsigned h = 2166136261u;
        for (const char *c = L.all[who[i]].id; *c; c++)
          h = (h ^ (unsigned char)*c) * 16777619u;
        key[n] = h;
        who[n++] = who[i];
      }
  }
  free(best);
  unsigned r = (unsigned)(SDL_GetPerformanceCounter() * 2654435769u) >> 8;
  int i = n ? pick_one(&picks, key, n, r) : -1;
  const LibIt *c = i >= 0 ? card_of(who[i]) : NULL;
  if (c) {
    Item it = c->it;
    it.cw = 0; /* (its page, never straight into the film) */
    app_open_item(&it);
  }
  free(who);
  free(key);
  return c != NULL;
}
/* ---- the screen ---- */
static void lift(int i) {
  if (i == L.fcur)
    return;
  L.fold = L.fcur;
  tween_set(&L.osc, L.fsc.v);
  tween_to(&L.osc, 1, 0.24f, EASE_OUT);
  L.fcur = i;
  tween_set(&L.fsc, 1);
  if (i >= 0) {
    tween_to(&L.fsc, 1.05f, 0.24f, EASE_OUT);
    static double last;
    if (focus_pops(&last))
      timer_start(&L.ringPop, 0.2f);
    else
      L.ringPop.on = 0;
  }
} /* held: no pop, the outline stays lit on the poster */
static void paint(void) {
  rail_paint(0);
  head_want();
  lift(L.zone == 1 ? L.idx : -1);
  tween_to(&L.ringA, L.zone == 1 ? 1 : 0, 0.16f, EASE_IN_OUT);
  int row = L.zone == 1 ? L.idx / COLS : 0;
  if (!app_scroll_hold())
    tween_to(&L.gridY, -row * row_h(), 0.32f, EASE_OUT);
} /* (a desktop's hover: the grid stays put) */
static void enter(const void *p) {
  (void)p;
  int keep = L.built && L.ver == lib_ver();
  if (!L.built)
    L.zone = 1; /* the first visit opens on the grid */
  L.built = 1;
  if (!keep) {
    L.ver = lib_ver();
    char id[64] =
        ""; /* the focus stays on its title (at the first one: a new one before it is what one comes to see) */
    if (L.zone == 1 && L.idx > 0 && L.idx < L.n)
      snprintf(id, sizeof id, "%s", L.all[L.items[L.idx]].id);
    load();
    render_kept(id, 1);
  }
  if (L.tab == CHANNELS && !channels_wanted()) { /* Live TV was turned off since */
    L.tab = L.idx = 0;
    render();
  }
  L.pc.dur = L.ps.dur = L.pf.dur = L.pt.dur = GLIDE_DUR;
  bg_set(NULL, 0, NULL); /* no backdrop behind My List */
  L.cur.on = L.cur.on && L.shownId[0];
  L.prev.on = 0;
  L.headIn.on = L.factsIn.on = 0;
  rail_paint(1);
  if (!L.n && L.zone) { /* (already on the buttons: it stays there) */
    L.zone = 0;
    L.ri = L.tab;
  }
  L.fcur = L.fold = -1;
  paint();
  tween_set(&L.gridY, L.gridY.to);
  timer_start(&L.gridIn, 0.3f + 0.12f);
  if (L.cur.on)
    timer_start(&L.headIn, 0.35f); /* every visit: the cards rise in and the head fades up again, not only the first */
}
/* before the first visit: the titles sorted, the first two rows of posters (as drawn) and the first title's
   backdrop, logo and details */
int lib_warm(void) {
  if (SCR == SCR_LIB)
    return 1;
  if (!L.built) {
    L.zone = 1;
    L.built = 1;
    L.ver = lib_ver();
    load();
    render();
    return 0;
  }
  int ok = 1;
  if (img_budget_mb() < 80) {
    const LibIt *o = at(0);
    if (o)
    return !o || sb_meta_cached(o->it.type, o->it.id) != NULL;
  } /* a small picture budget: the data only (see board_warm) */
  for (int i = 0; i < COLS * 2 && i < L.n; i++) {
    const char *src = at(i)->poster;
    if (!src[0])
      continue;
    int fit = card_fit(&at(i)->it, 0), h = (int)pic_h(&at(i)->it);
    img_get_shaped(src, (int)LW, h, CARD_R, fit);
    if (!img_shaped_loaded(src, (int)LW, h, CARD_R, fit) && !img_shaped_failed(src, (int)LW, h, CARD_R, fit))
      ok = 0;
  }
  const LibIt *o = at(0);
  if (!o)
    return ok;
  char bu[512];
  const char *b = sb_bg_mid(&o->it, bu, sizeof bu);
  if (b && *b) {
    img_get(b, 1280, 720, NULL);
    if (!img_loaded(b) && !img_failed(b))
      ok = 0;
  }
  return ok && sb_meta_cached(o->it.type, o->it.id) != NULL;
}
void lib_from_bar(void) {
  L.zone = 0;
  L.ri = L.tab;
  paint();
}
static const Item *focused(void) {
  const LibIt *o = L.zone == 1 ? at(L.idx) : NULL;
  return o ? &o->it : NULL;
}
static int key(int k) {
  if (L.zone == 0) {
    int r0 = L.ri;
    if (k == K_RIGHT) {
      if (L.ri < NB - 1)
        L.ri += filter_on(L.ri + 1) ? 1 : 2; /* (the channels' is never the last: the type and the sort follow) */
      else
        nudge_start(&L.nudge, k);
    } else if (k == K_LEFT) {
      if (L.ri > 0)
        L.ri -= filter_on(L.ri - 1) ? 1 : 2;
      else
        nudge_start(&L.nudge, k);
    }
    if (L.ri != r0)
      sound_play(SND_FILTER); /* the filters' own tap */
    if ((k == K_RIGHT || k == K_LEFT) && L.ri < NF && L.ri != L.tab) {
      L.tab = L.ri;
      L.idx = 0;
      render();
    } /* a filter applies as the focus lands on it */
    else if (k == K_UP) {
      topnav_focus();
      rail_paint(0);
      return 1;
    } else if (k == K_OK && L.ri == TYB) {
      store_set("libType", T_KEY[(type_key() + 1) % 3]);
      sound_play(SND_FILTER);
      L.idx = 0;
      timer_start(&L.press, 0.25f);
      render();
      paint();
      return 1;
    } /* OK on the type: the next one */
    else if (k == K_OK && L.ri == NB - 1) {
      int si = (sort_key() + 1) % 4;
      store_set("libSort", S_KEY[si]);
      sound_play(SND_FILTER);
      L.idx = 0;
      timer_start(&L.press, 0.25f);
      render();
      paint();
      return 1;
    } /* OK on the sort: the next order */
    else if (k == K_OK && L.ri == PICK) {
      timer_start(&L.press, 0.25f);
      if (!lib_pick())
        nudge_start(&L.nudge, k);
      return 1;
    } else if (k == K_OK && L.ri < NF && L.ri != L.tab) {
      L.tab = L.ri;
      L.idx = 0;
      sound_play(SND_FILTER);
      render();
    } /* a click on another filter: that one (the keys apply it as they land) */
    else if (k == K_DOWN || (k == K_OK && L.ri < NF)) {
      L.ri = L.tab;
      if (L.n)
        L.zone = 1;
      else
        nudge_start(&L.nudge, k);
    } /* down (or OK) into the titles */
    else if (k == K_BACK)
      return 0;
    paint();
    return 1;
  }
  int i0 = L.idx;
  if (k == K_RIGHT) {
    if (L.idx % COLS < COLS - 1 && L.idx < L.n - 1)
      L.idx++;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_LEFT) {
    if (L.idx % COLS > 0)
      L.idx--;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_DOWN) {
    if (L.idx + COLS < L.n)
      L.idx += COLS;
    else if (L.idx / COLS < (L.n - 1) / COLS)
      L.idx = L.n - 1;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_UP) {
    if (L.idx >= COLS)
      L.idx -= COLS;
    else {
      L.zone = 0;
      L.ri = L.idx == COLS - 1 ? (pick_wanted() ? PICK : TYB)
                               : L.tab; /* (above the last column: the way there that keeps the category) */
    }
  } else if (k == K_BACK)
    return 0;
  (void)i0;
  paint();
  return 1;
}
/* the answers that came since the rows were read (lib_answers_tick finds them): each series is asked again, the rest of
   the rows stays. The grid is made again once no answer is awaited, so the counts settle in one step. 1: it was */
static int answers_in(void) {
  if (!L.built || L.ans == lib_answers_version() || app_now() - L.ansAt < 1)
    return 0;
  L.ansAt = app_now();
  int moved = 0;
  for (int i = 0, k = 0; i < L.nall; i++) /* (the first one still awaited: nothing to do yet) */
    if (L.all[i].unknown) {
      const cJSON *l = lib_get(L.all[i].id);
      if (l)
        L.moved |= answer(&L.all[i], l);
      if (L.all[i].unknown || ++k >= 64)
        return 0;
    }
  if (L.waiting && lib_answers_busy() && app_now() - L.loadAt < 20)
    return 0; /* (which films are one title is being asked too: both at once, unless that takes long) */
  L.ans = lib_answers_version();
  for (int i = 0; i < L.nall; i++) {
    Row *o = &L.all[i];
    if (o->type != 1)
      continue;
    const cJSON *l = lib_get(o->id);
    if (l)
      moved |= answer(o, l);
  }
  L.moved |= moved;
  if (!L.moved)
    return 0;
  L.moved = 0;
  settle();
  for (int i = 0; L.cards && i < CARDS; i++)
    L.cards[i].row = -1;
  return 1;
}
static void tick(float dt) {
  static int cols; /* the window got wider or narrower: the poster in focus is in another row */
  if (cols != COLS) {
    cols = COLS;
    if (L.zone == 1)
      tween_set(&L.gridY, -(L.idx / cols) * row_h());
  }
  int changed = L.built && L.ver != lib_ver();
  if (changed && app_now() - L.loadAt < (app_idle() < 0.6f ? 0.2 : 1.5))
    changed = 0; /* a sync writes title after title: the grid follows at its own pace, the viewer's own change soon */
  if (changed || answers_in()) {
    char id[64] = "";
    LibIt was;
    int nw = L.n, wi = L.idx, had = at(wi) != NULL;
    if (had) {
      was = *at(wi); /* the focused card: the one that may be taken out */
      snprintf(id, sizeof id, "%s", was.it.id);
    }
    if (changed) {
      L.ver = lib_ver();
      load();
    }
    render_kept(id, 0); /* (the same page brought up to date: the cards stay where they are) */
    if (changed && had && L.n == nw - 1 && (!at(wi) || strcmp(at(wi)->it.id, id)) &&
        (!at(L.idx) || strcmp(at(L.idx)->it.id, id))) {
      L.remIt = was;
      L.remIdx = wi;
      L.remAt = app_now();
    }
    if (!L.n) {
      L.zone = 0;
      L.ri = L.tab;
    }
    paint();
  } /* the library changed (the card menu, a sync) */
  for (int i = 0; i < NB; i++) {
    tween_tick(&L.bx[i], dt);
    tween_tick(&L.la[i], dt);
    tween_tick(&L.bw[i], dt);
  }
  pill_tick(&L.pc, dt);
  pill_tick(&L.ps, dt);
  pill_tick(&L.pt, dt);
  pill_tick(&L.pf, dt);
  timer_tick(&L.press, dt);
  nudge_tick(&L.nudge, dt);
  tween_tick(&L.gridY, dt);
  tween_tick(&L.sortDot, dt);
  tween_tick(&L.fsc, dt);
  tween_tick(&L.osc, dt);
  tween_tick(&L.ringA, dt);
  timer_tick(&L.ringPop, dt);
  timer_tick(&L.gridIn, dt);
  timer_tick(&L.headIn, dt);
  timer_tick(&L.factsIn, dt);
}
static float col_x(int c) {
  float x = GRID_X + c * LSTEP;
  return app_rtl() ? SB_W - x - LW : x;
}
/* the pointer: on a category or the sort, on a poster */
static void rail_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topnav_leave();
  if (was || L.zone != 0 || L.ri != i) {
    L.zone = 0;
    L.ri = i;
    paint();
  }
}
static void card_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topnav_leave();
  if (was || L.zone != 1 || L.idx != i) {
    L.zone = 1;
    L.idx = i;
    paint();
  }
}
static void draw_card(const LibIt *o, float x, float y, int load) {
  const char *src = o->poster;
  int fit = card_fit(&o->it, 0);
  float H = pic_h(&o->it);
  GLuint t = src[0] && (load || img_shaped_loaded(src, (int)LW, (int)H, CARD_R, fit))
                 ? img_get_shaped(src, (int)LW, (int)H, CARD_R, fit)
                 : 0;
  int failed = !t && (!src[0] || img_shaped_failed(src, (int)LW, (int)H, CARD_R, fit));
  if (card_is_channel(&o->it) && !o->it.video) {
    ph_surface(x, y, LW, LW, CARD_R);
    if (t)
      ph_picture(t, x, y, LW, LW, CARD_R, WHITE_A(255));
    text_draw(o->it.name, x + LW / 2, y + LW + 10, 25, 500, WHITE_A(240), 0, LW, ALIGN_CENTER);
    return;
  }
  if (!failed && fit == FIT_CONTAIN && t)
    ph_surface(x, y, LW, H, CARD_R);
  if (!failed)
    ph_picture(t, x, y, LW, H, CARD_R,
               WHITE_A(255)); /* the waiting look until the poster has faded in over it (corners are in the picture) */
  else {
    ph_surface(x, y, LW, H, CARD_R);
    text_draw_wrapped(o->it.name, app_rtl() ? x + LW - 16 : x + 16, y + 16, LW - 32, 6, 28, 400, WHITE_A(230), 0,
                      ALIGN_START, 28 * 1.3f);
  } /* the title only when the art failed */
  if (o->it.video && !failed)
    text_draw_wrapped(o->it.name, x + LW / 2, y + H + 10, LW, H > LW * 0.9f ? 2 : 3, 25, 500, WHITE_A(240), 0,
                      ALIGN_CENTER, 33);
  if (o->done) {
    float bx = app_rtl() ? x + 12 : x + LW - 12 - 46;
    gfx_shadow(bx, y + 14, 46, 46, 23, 10, BLACK_A(140));
    gfx_circle(bx + 23, y + 12 + 23, 23, acc_a(0.96f));
    icon_draw("check", bx + 9, y + 12 + 9, 28, WHITE_A(255));
  }
  if (o->cw) {
    gfx_rrect(x + 12, y + H - 12 - 5, LW - 24, 5, 2.5f, WHITE_A(64));
    float pw = (LW - 24) * clampf(o->pct, 0, 1);
    if (pw > 1)
      gfx_rrect(app_rtl() ? x + LW - 12 - pw : x + 12, y + H - 12 - 5, pw, 5, 2.5f, WHITE_A(255));
  }
}
static void facts_draw(Facts *F, float hx, float y, int al, int rtl) {
  float mw;
  if (!F->measured || ((F->meta[0] || F->gen[0]) && meta_stale(&F->mp))) {
    F->measured = 1; /* on the first frame they show */
    if (F->meta[0] || F->gen[0])
      meta_prep(&F->mp, F->meta, F->gen, NULL, 25);
    F->lftW = F->lft[0] ? text_width(F->lft, 25, 600, 0) : 0;
  }
  if (F->meta[0] || F->gen[0])
    mw = meta_draw_p(&F->mp, hx, y, WHITE_A(255), al);
  else
    mw = text_draw(F->bits, hx, y, 25, 600, WHITE_A(255), 0, 0, al);
  if (F->lft[0]) {
    float lx = mw > 0 ? 22 : 0, tw = F->lftW;
    text_draw(F->lft, rtl ? hx - mw - lx : hx + mw + lx, y, 25, 600, WHITE_A(255), 0, 0, al);
    if (F->left) {
      float bx = rtl ? hx - mw - lx - tw - 18 - 200 : hx + mw + lx + tw + 18, by = y + text_line_height(25) / 2 - 3;
      gfx_rrect(bx, by, 200, 6, 3, WHITE_A(64));
      float pw = 200 * clampf(F->pct, 0, 1);
      gfx_rrect(rtl ? bx + 200 - pw : bx, by, pw, 6, 3, WHITE_A(255));
    }
  }
  y += text_line_height(25) + 12;
  if (F->desc[0])
    text_draw_wrapped(F->desc, hx, y, 1150, 2, 27, 400, WHITE_A(209), 0, al, 40);
}
/* one title in the head at alpha a; old = the facts it had a moment ago, still fading out under the new ones (fk) */
static void draw(void) {
  int rtl = app_rtl();
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float hx = rtl ? SB_W - 48 : 48;
  /* the page's name, as Netflix's My List: no backdrop, no title's details over the grid */
  text_draw(T("My List"), hx, 118, 44, 600, WHITE_A(255), -0.4f, 0, al);
  /* the rail: pills under the buttons */
  float nx = L.zone == 0 ? nudge_x(&L.nudge) : 0, ny = L.zone == 0 ? nudge_y(&L.nudge) : 0;
#define RX(px, w) (rtl ? SB_W - RAIL_X - (px) - (w) : RAIL_X + (px))
  {
    const Pill *ps[3] = { &L.pc, &L.ps, &L.pt };
    for (int k = 0; k < 3; k++) {
      const Pill *p = ps[k];
      if (p->a.v > 0.001f) {
        gfx_opacity_push(p->a.v);
        gfx_rrect(RX(p->x.v, p->w.v), RAIL_Y, p->w.v, PILL_H, PILL_H / 2, WHITE_A(46));
        gfx_opacity_pop();
      }
    }
  }
  if (L.pf.a.v > 0.001f) {
    float pk = L.press.on ? (timer_x(&L.press) < 0.36f ? 1 - 0.04f * timer_x(&L.press) / 0.36f
                                                       : 0.96f + 0.04f * (timer_x(&L.press) - 0.36f) / 0.64f)
                          : 1; /* OK: the highlight gives under the press */
    float px = RX(L.pf.x.v, L.pf.w.v) + nx;
    gfx_opacity_push(L.pf.a.v);
    gfx_scale_push(pk, pk, px, RAIL_Y + PILL_H / 2);
    gfx_rrect(px, RAIL_Y + ny, L.pf.w.v, PILL_H, PILL_H / 2, RGB(0xe5, 0xe5, 0xe5));
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  for (int i = 0; i < NB; i++) {
    if (!filter_on(i))
      continue;
    int f = L.zone == 0 && i == L.ri, open = is_open(i);
    float w = L.bw[i].v > 1 ? L.bw[i].v : btn_w(i), x = RX(L.bx[i].v, w), bxn = f ? nx : 0, byn = f ? ny : 0;
    hit_add(x, RAIL_Y, w, PILL_H, rail_focus, NULL, i, 0);
    uint32_t fg = f ? RGB(0x14, 0x14, 0x14) : WHITE_A(235);
    float cw = L.cntOn && i < NF ? 10 + text_width(L.cnt[i], 26, 500, 0) : 0;
    float pad = i < NF ? fmaxf(0, (w - text_width(L.lbl[i], 26, 500, 0) - cw) / 2) : 28;
    float ty = RAIL_Y + PILL_H / 2 - text_line_height(26) / 2.0f + byn;
    if (i >= NF) { /* an icon, then the words (OK on the type or the sort moves to the next one) */
      icon_draw(i == TYB    ? T_IC[type_key()]
                : i == PICK ? "shuffle"
                            : "lib_sort",
                (rtl ? x + w - 24 - 30 : x + 24) + bxn, RAIL_Y + 15 + byn, 30, fg);
      pad = 24 + 30 + 10;
    }
    gfx_clip_push(x, RAIL_Y, w, PILL_H);
    float tx = (rtl ? x + w - pad : x + pad) + bxn;
    float tw = L.la[i].v > 0.01f ? text_draw(L.lbl[i], tx, ty, 26, 500, col_alpha(fg, L.la[i].v), 0, 0, al) : 0;
    if (cw > 0)
      text_draw(L.cnt[i], rtl ? tx - tw - 10 : tx + tw + 10, ty, 26, 500, col_alpha(fg, 0.6f), 0, 0, al);
    gfx_clip_pop();
    if (f && !open) { /* an icon alone says its words over it, to the edge of the page */
      float lx = rtl ? RAIL_X : SB_W - RAIL_X, half = text_width(L.lbl[i], 24, 500, 0) / 2, cx = x + w / 2;
      cx = rtl ? fmaxf(cx, lx + half) : fminf(cx, lx - half);
      text_draw(L.lbl[i], cx, RAIL_Y - 14 - text_line_height(24), 24, 500, WHITE_A(235), 0, 0, ALIGN_CENTER);
    }
  }
#undef RX
  /* the grid: the focused row on top, the rows around it */
  gfx_clip_push(34, GRID_TOP, SB_W - 34, SB_H - GRID_TOP);
  if (!L.n) {
    float y = GRID_TOP + 14 + 30;
    int any = L.nall > 0;
    text_draw(any ? T("Nothing here yet") : T("Your library is empty."), hx, y, 30, 600, WHITE_A(217), 0, SB_W - 96,
              al);
    text_draw(any ? T("Try another filter")
                  : FORM_SAYS(T("Hold OK on any title (or use + Library) to add it here."),
                              T("Right-click any title (or use + Library) to add it here."),
                              T("Hold OK on any title (or use + Library) to add it here.")),
              hx, y + text_line_height(30) + 10, 25, 400, WHITE_A(191), 0, SB_W - 96, al);
  }

  float gy = L.gridY.v;
  int r0 = (int)(-gy / row_h() + 0.5f), fr = L.idx / COLS, rows = (L.n + COLS - 1) / COLS;
  float gx = L.zone == 1 ? nudge_x(&L.nudge) : 0, gyn = L.zone == 1 ? nudge_y(&L.nudge) : 0, y0;
  float rk = L.remAt > 0 ? (float)((app_now() - L.remAt) / 0.4) : 1;
  int rem = rk < 1;
  if (rem)
    rk = 1 - powf(1 - rk, 3);
  else
    L.remAt = 0;
  if (rem) {
    int j = L.remIdx;
    float sx = col_x(j % COLS), sy = ROW0_Y + (j / COLS) * row_h() + gy,
          s = 0.86f + 0.14f * (1 - rk); /* the one taken out, fading and shrinking where it was */
    gfx_opacity_push(1 - rk);
    gfx_scale_push(s, s, sx + LW / 2, sy + card_h() / 2);
    draw_card(&L.remIt, sx, sy, 0);
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  for (int pass = 0; pass < 2; pass++) /* the focused poster last, over its neighbours as it grows */
    for (int r = r0 - 1; r < rows; r++) {
      if (r < 0)
        continue;
      float y = ROW0_Y + r * row_h() + gy;
      if (y > SB_H)
        break;
      if (y + card_h() < GRID_TOP)
        continue;
      int near = r >= fr - 1 && r <= fr + 3;
      for (int c = 0; c < COLS; c++) {
        int i = r * COLS + c;
        if (i >= L.n)
          break;
        const LibIt *o = at(i);
        float x = col_x(c);
        if (rem && i >= L.remIdx) {
          int j = i + 1;
          float ox = col_x(j % COLS), oy = ROW0_Y + (j / COLS) * row_h() + gy;
          x = ox + (x - ox) * rk;
          y0 = oy + (y - oy) * rk;
        } else
          y0 = y; /* (one taken out before it: from its old place to its new one) */
        int isF = L.zone == 1 && i == L.idx;
        if (isF != pass)
          continue;
        hit_add(x, y0, LW, card_h(), card_focus, NULL, i, 0);
        float ia = 1, iy = 0;
        if (L.gridIn.on) {
          float t = L.gridIn.t - (c < 4 ? c * 0.03f : 0.12f);
          float k = clampf(t / 0.3f, 0, 1);
          k = 1 - powf(1 - k, 5);
          ia = k;
          iy = 26 * (1 - k);
        }
        if (ia < 1)
          gfx_opacity_push(ia);
        float hold = isF ? app_hold_progress() : 0;
        unsigned long long lk = lift_key(&L, i);
        gfx_offset_push(isF ? gx : 0, (isF ? gyn : 0) + iy);
        lift_begin(lk, isF, hold, x, y0, LW, pic_h(&at(i)->it), CARD_R);
        draw_card(o, x, y0, isF || near);
        if (hold > 0)
          hold_trace_draw(x, y0, LW, pic_h(&at(i)->it), CARD_R, ease_apply(EASE_IN_OUT, hold));
        lift_end(lk, x, y0, LW, pic_h(&at(i)->it), CARD_R);
        gfx_offset_pop();
        if (ia < 1)
          gfx_opacity_pop();
      }
    }
  gfx_clip_pop();
}
static int origin(float *x, float *y) {
  if (L.zone != 1 || !L.n || topNav.active)
    return 0;
  int c = L.idx % COLS, r = L.idx / COLS;
  *x = col_x(c) + LW / 2;
  *y = ROW0_Y + r * row_h() + L.gridY.v + card_h() / 2;
  return 1;
}
Screen libScreen = { enter, NULL, key, tick, draw, focused, NULL, NULL, origin };

/* ---- phones (screens/phone_lib.c): the same titles, filters and orders, read as data ---- */
void lib_ph_refresh(void) {
  if (L.built && L.ver != lib_ver() && app_now() - L.loadAt < 0.5)
    return; /* (as the TV's grid: a sync writes title after title) */
  if (!L.built || L.ver != lib_ver()) {
    L.built = 1;
    L.ver = lib_ver();
    load();
    render();
  } else if (answers_in())
    render();
}
int lib_ph_count(void) {
  return L.n;
}
const Item *lib_ph_item(int i) {
  const LibIt *o = at(i);
  return o ? &o->it : NULL;
}
int lib_ph_filter(void) {
  return L.tab;
}
void lib_ph_set_filter(int f) {
  if (f >= 0 && f < NF && f != L.tab) {
    L.tab = f;
    render();
  }
}
int lib_ph_filters(const char **labels, int *counts, int max) {
  int n = 0;
  for (int i = 0; i < NF && n < max;
       i++) { /* (a filter is asked for by its place here: only the last may be left out) */
    if (!filter_on(i))
      continue;
    labels[n] = T(F_LB[i]);
    counts[n] = L.waiting && i >= 3 && i <= 5 ? -1 : L.counts[i];
    n++;
  }
  return n;
}
int lib_ph_sort(void) {
  return sort_key();
}
void lib_ph_next_sort(void) {
  int si = (sort_key() + 1) % 4;
  store_set("libSort", S_KEY[si]);
  render();
}
const char *lib_ph_sort_label(void) {
  return T(S_LB[sort_key()]);
}
