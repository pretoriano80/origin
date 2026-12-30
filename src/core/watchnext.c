#include "core/watchnext.h"
#if SB_WATCH_NEXT
#include "core/app.h"
#include "core/eptag.h"
#include "core/json.h"
#include "core/prof.h"
#include "core/store.h"
#include "core/stremio.h"
#include "platform/plat.h"
#include "screens/player.h"
#include "screens/profiles.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if SB_WEBOS
#include "core/debuglog.h"
#include "core/homerows.h"
#include "core/i18n.h"
#include "core/recs.h"
#include "homecards.h"
#include "screens/board.h"
#define ROW_MAX 16 /* (as many of one app as LG's Home shows) */
#else
#define ROW_MAX 10
#endif
/* the app opened now shows its Home, with nothing asked first */
static int open_to_all(void) {
  if (!sb_signed_in() || kids_active() || strcmp(store_get("watchNextRow", "false"), "true"))
    return 0;
  NvProfile p;
  int n = prof_count();
  if (n == 0)
    return !acct_is_nuvio(); /* (a Nuvio account always has profiles: theirs are not in yet) */
  if (n > 1 && strcmp(store_get("askProfile", "true"), "false"))
    return 0;
  for (int i = 0; i < n; i++)
    if (prof_get(i, &p) && p.index == prof_current())
      return !p.pin;
  return 0;
}
/* one field, then a tab: nothing in it that would end it early */
static void put(char *out, size_t cap, const char *s, char end) {
  size_t n = strlen(out);
  for (; *s && n + 2 < cap; s++)
    out[n++] = (unsigned char)*s < ' ' ? ' ' : *s;
  if (n + 1 < cap)
    out[n++] = end;
  out[n] = 0;
}
static int linkable(const char *s) { /* what app_link takes in an id */
  if (!*s)
    return 0;
  for (; *s; s++)
    if (!isalnum((unsigned char)*s) && !strchr(":._-", *s))
      return 0;
  return 1;
}
/* The launcher is another app, and some picture addresses carry a key of the viewer's own (a service that draws ratings
   on posters): only public picture servers' are given (as to Discord: core/discord_msg.c, a computer's only) */
static int public_picture(const char *url) {
  static const char *const HOST[] = { "images.metahub.space", "live.metahub.space",   "image.tmdb.org",
                                      "m.media-amazon.com",   "artworks.thetvdb.com", "media.kitsu.app",
                                      "media.kitsu.io",       "s4.anilist.co",        "cdn.myanimelist.net" };
  if (!url || strncmp(url, "https://", 8) || strpbrk(url, " \"\\<>?#"))
    return 0;
  size_t n = strcspn(url + 8, "/");
  for (size_t i = 0; i < sizeof HOST / sizeof *HOST; i++)
    if (strlen(HOST[i]) == n && !strncmp(url + 8, HOST[i], n))
      return 1;
  return 0;
}
/* the title's wide picture, its poster, or the public poster of its IMDb id; "" when none may be given. 1: a wide one
 */
static int picture(const Item *it, char *out, size_t cap) {
  char b[700];
  const char *wide = sb_bg_card(it, b, sizeof b);
  if (public_picture(wide)) {
    snprintf(out, cap, "%s", wide);
    return 1;
  }
  out[0] = 0;
  if (public_picture(it->poster))
    snprintf(out, cap, "%s", it->poster);
  else if (sb_is_imdb(it->id))
    snprintf(out, cap, "https://images.metahub.space/poster/medium/%.*s/img", (int)strcspn(it->id, ":"), it->id);
  return 0;
}
/* a title a line (plat_watch_next says the fields). st: its library entry's state, NULL without one; row: the name of
   the row it is of, NULL where the launcher has none. 0: it cannot be a card, or there is no room */
static int put_title(char *out, size_t cap, const Item *it, const cJSON *st, const char *row, int play) {
  if (!linkable(it->type) || !linkable(it->id) || strlen(out) + 1400 > cap)
    return 0;
  char b[700];
  int se = 0, ep = 0, film = !strcmp(it->type, "movie");
  if (film || !st || !strcmp(it->videoId, it->id) || !ep_parse(it->videoId, it->up, it->upSe, it->upEp, &se, &ep))
    se = ep = 0;
  if (lib_id_is_anime(it->type, it->id) && !it->up)
    se = 0; /* (numbered without seasons: kitsu:42:17) */
  put(out, cap, it->id, '\t');
  snprintf(b, sizeof b, "origin://detail/%s/%s%s", it->type, it->id, play ? "?play" : "");
  put(out, cap, b, '\t');
  put(out, cap, it->name, '\t');
  int wide = picture(it, b, sizeof b);
  put(out, cap, b, '\t');
  put(out, cap, js_str(st, "lastWatched", ""), '\t');
  double at = it->up ? 0 : js_num(st, "timeOffset", 0), dur = it->up ? 0 : js_num(st, "duration", 0);
  snprintf(b, sizeof b, "%d\t%d\t%d\t%d\t%d\t%.0f\t%.0f", film, it->up, wide, se, ep, at, dur);
  size_t n = strlen(out);
  n += (size_t)snprintf(out + n, cap - n, "%s%s", b, row ? "\t" : "\n"); /* (numbers: it fits, 1400 were free) */
  if (row)
    put(out, cap, row, '\n');
  return 1;
}
#if SB_WEBOS
/* The rows that give cards (Settings > TV's home screen): what was begun, the next episodes, For You, the titles saved
   and not begun, and the catalogues of Home that were ticked. Those are asked for here, one at a time, as Home itself
   asks for a row only when it is scrolled to. */
#define ROWS_AT_ONCE 12 /* the cards a launcher may show of one app (Glasshouse): shared out among the rows */
#define CATS_AFTER 6000 /* ms after the start: Home's own rows first */
#define CATS_AGAIN (6 * 3600 * 1000) /* an answer is asked for again (its kept copy counts for 12 h) */
#define CATS_RETRY (10 * 60 * 1000)
#define CATS_WAIT 20000 /* the first cards of a run wait this long for all rows: the TV still has the last run's */
typedef struct {
  char id[HOMEROW_ID];
  CatalogDef def;
  ItemList l;
  unsigned tok; /* the request out for it; its answers carry it */
  Uint32 at;
  int asked, done;
} Shelf;
static Shelf shelf[WATCHNEXT_CATS];
static int nshelf;
static unsigned shelfGen; /* moves when what the shelves hold did */
static int row_on(const char *key, const char *unset) {
  return !strcmp(store_get(key, unset), "true");
}
static const char *chosen(void) {
  return store_get("watchNextCats", "");
}
static int can_give(const CatalogDef *d) { /* (a channel or a video is no title with a page of its own) */
  return !d->video && !sb_type_channel(d->type);
}
/* Home's catalogues (malloc'd), NULL without any */
static CatalogDef *home_defs(int *n) {
  enum { MAX = 64 };
  CatalogDef *d = malloc(sizeof *d * MAX);
  *n = d ? sb_home_defs_all(d, MAX) : 0;
  return d;
}
int watchnext_catalogues(HomeRow *out, int max) {
  int nd, k = 0, n = sb_home_order(ROWS_HOME, out, max);
  CatalogDef *d = home_defs(&nd);
  for (int i = 0; i < n; i++) {
    int ok = 0;
    for (int j = 0; j < nd && !ok; j++) {
      char id[HOMEROW_ID];
      homerow_id(d[j].path, id);
      ok = !strcmp(id, out[i].id) && can_give(&d[j]);
    }
    if (ok)
      out[k++] = out[i];
  }
  free(d);
  return k;
}
int watchnext_catalogue_on(const char *id) {
  return homecards_has(chosen(), id);
}
void watchnext_catalogue_set(const char *id, int on) {
  char now[600], v[600];
  snprintf(now, sizeof now, "%s", chosen());
  if (homecards_with(now, id, on, v, sizeof v))
    store_set("watchNextCats", v);
}
static void shelves_clear(void) {
  shelfGen += nshelf > 0;
  while (nshelf)
    itemlist_clear(&shelf[--nshelf].l);
}
/* the shelves are the catalogues ticked that Home shows now, in its order; one that stays keeps what it holds */
static void shelves_follow(void) {
  static Shelf was[WATCHNEXT_CATS];
  static unsigned seen;
  static int any;
  if (any && seen == store_serial())
    return;
  any = 1;
  seen = store_serial();
  if (!*chosen()) {
    shelves_clear();
    return;
  }
  int nd, nwas = nshelf, same = 1, n = 0;
  CatalogDef *d = home_defs(&nd);
  if (!d)
    return;
  memcpy(was, shelf, sizeof was);
  for (int i = 0; i < nd && n < WATCHNEXT_CATS; i++) {
    char id[HOMEROW_ID];
    homerow_id(d[i].path, id);
    if (!homecards_has(chosen(), id) || !can_give(&d[i]))
      continue;
    int k = 0;
    while (k < nwas && strcmp(was[k].id, id))
      k++;
    same &= k == n && k < nwas && !strcmp(was[k].def.title, d[i].title);
    if (k < nwas) {
      shelf[n] = was[k];
      was[k].id[0] = 0; /* (taken) */
    } else {
      memset(&shelf[n], 0, sizeof *shelf);
      snprintf(shelf[n].id, sizeof shelf[n].id, "%s", id);
    }
    shelf[n++].def = d[i];
  }
  for (int k = 0; k < nwas; k++)
    if (was[k].id[0])
      itemlist_clear(&was[k].l);
  shelfGen += !same || n != nwas;
  nshelf = n;
  free(d);
}
static void on_shelf(ItemList *l, int cached, void *ud) {
  (void)cached;
  for (int i = 0; i < nshelf; i++) {
    Shelf *h = &shelf[i];
    if (h->tok != (unsigned)(uintptr_t)ud)
      continue;
    h->done = 1;
    if (l && l->n) { /* (no answer: what it holds stays) */
      itemlist_clear(&h->l);
      h->l = *l;
      l->items = NULL;
      l->n = 0;
      shelfGen++;
    }
    break;
  }
  if (l)
    itemlist_free(l);
}
static void shelves_tick(Uint32 now) {
  static unsigned toks;
  shelves_follow();
  for (int i = 0; i < nshelf && now > CATS_AFTER; i++) {
    Shelf *h = &shelf[i];
    if (h->asked && now - h->at < (h->l.n ? CATS_AGAIN : CATS_RETRY))
      continue;
    h->asked = 1;
    h->at = now;
    h->tok = ++toks;
    sb_catalog(&h->def, on_shelf, (void *)(uintptr_t)h->tok); /* (a kept copy answers before this returns) */
    return;
  }
}
static int rows_coming(void) { /* a row that was chosen has nothing yet, and may in a moment */
  shelves_follow();
  for (int i = 0; i < nshelf; i++)
    if (!shelf[i].done)
      return 1;
  return row_on("watchNextRecs", "false") && recs_on() && !recs_page_ready(RECS_PG_HOME);
}
/* what else the cards are made of: the choices, the language of the rows' names, the suggestions, the shelves */
static unsigned rows_state(void) {
  unsigned h = 5381 + i18n_gen() * 31 + shelfGen * 1009;
  static const char *const KEYS[] = { "watchNextOpen", "watchNextCw", "watchNextEp", "watchNextRecs", "watchNextList" };
  for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) {
    for (const char *p = store_get(KEYS[i], ""); *p; p++)
      h = h * 33 + (unsigned char)*p;
    h = h * 33 + 1;
  }
  return row_on("watchNextRecs", "false") ? h * 33 + recs_version() : h;
}
typedef struct {
  char name[96];
  int mine, n; /* mine: of Continue Watching or Next episodes, which can play at once */
  Item it[ROW_MAX];
} CardRow;
enum { CARD_ROWS = 4 + WATCHNEXT_CATS };
enum { TAKE_ALL, TAKE_BEGUN, TAKE_NEXT };
/* the list's titles into the last row, each in one row only */
static void row_take(CardRow *rows, int nrows, const ItemList *l, int what) {
  CardRow *r = &rows[nrows - 1];
  for (int i = 0; i < l->n && r->n < ROW_MAX; i++) {
    const Item *it = &l->items[i];
    int had = !linkable(it->type) || !linkable(it->id) || !it->name[0] || it->video || sb_type_channel(it->type) ||
              (what && !it->up != (what == TAKE_BEGUN)) || (what && !lib_get(it->id));
    for (int k = 0; k < nrows && !had; k++)
      for (int j = 0; j < rows[k].n && !had; j++)
        had = !strcmp(rows[k].it[j].id, it->id);
    if (!had)
      r->it[r->n++] = *it;
  }
}
static CardRow *row_new(CardRow *rows, int *n, const char *name, int mine) {
  CardRow *r = &rows[(*n)++];
  snprintf(r->name, sizeof r->name, "%s", name);
  r->mine = mine;
  return r;
}
static void row_make(char *out, size_t cap) {
  CardRow *rows = calloc(CARD_ROWS, sizeof *rows);
  int n = 0, have[CARD_ROWS], first[CARD_ROWS], all[CARD_ROWS];
  ItemList l = { 0 };
  if (!rows)
    return;
  int cw = row_on("watchNextCw", "true"), next = row_on("watchNextEp", "true");
  if (cw || next)
    lib_cw_items(&l);
  if (cw) {
    row_new(rows, &n, T("Continue Watching"), 1);
    row_take(rows, n, &l, TAKE_BEGUN);
  }
  if (next) {
    row_new(rows, &n, T("Next episodes"), 1);
    row_take(rows, n, &l, TAKE_NEXT);
  }
  itemlist_clear(&l);
  if (row_on("watchNextRecs", "false")) { /* Top picks, then the first rows made for the viewer (no Top 10) */
    row_new(rows, &n, T("For You"), 0);
    recs_billboard(&l);
    row_take(rows, n, &l, TAKE_ALL);
    itemlist_clear(&l);
    for (int i = 0, read = 0; i < recs_rows() && read < 3 && rows[n - 1].n < ROW_MAX; i++) {
      char t[96];
      int rank = 0, cnt = 0;
      if (!recs_row_info(i, t, sizeof t, &rank, &cnt) || rank)
        continue;
      read++;
      recs_row_items(i, &l);
      row_take(rows, n, &l, TAKE_ALL);
      itemlist_clear(&l);
    }
  }
  if (row_on("watchNextList", "false")) {
    row_new(rows, &n, T("My List"), 0);
    board_saved_items(&l, ROW_MAX * 4);
    row_take(rows, n, &l, TAKE_ALL);
    itemlist_clear(&l);
  }
  for (int i = 0; i < nshelf; i++) {
    row_new(rows, &n, T(shelf[i].def.title), 0);
    row_take(rows, n, &shelf[i].l, TAKE_ALL);
  }
  int play = !strcmp(store_get("watchNextOpen", "page"), "play");
  for (int i = 0; i < n; i++)
    have[i] = rows[i].n;
  homecards_share(have, n, ROWS_AT_ONCE, first);
  homecards_share(have, n, ROW_MAX, all);
  for (int late = 0; late < 2; late++)
    for (int i = 0; i < n; i++)
      for (int j = late ? first[i] : 0; j < (late ? all[i] : first[i]); j++) {
        const Item *it = &rows[i].it[j];
        put_title(out, cap, it, rows[i].mine ? js_obj(lib_get(it->id), "state") : NULL, rows[i].name,
                  play && rows[i].mine);
      }
  if (debug_logs_on())
    for (int i = 0; i < n; i++)
      fprintf(stderr, "[homecards] %s: %d cards of %d titles\n", rows[i].name, all[i], have[i]);
  free(rows);
}
int watchnext_play(const char *type, const char *id) {
  if (kids_active() || strcmp(store_get("watchNextOpen", "page"), "play"))
    return 0;
  ItemList l = { 0 };
  lib_cw_items(&l);
  DetailParams p;
  memset(&p, 0, sizeof p);
  for (int i = 0; i < l.n && !p.it.id[0]; i++)
    if (!strcmp(l.items[i].id, id) && !strcmp(l.items[i].type, type))
      p.it = l.items[i];
  itemlist_clear(&l);
  if (!p.it.id[0] || p.it.airs || p.it.video)
    return 0; /* (finished or taken off since, or not out yet: its page) */
  Item it = p.it;
  app_go(SCR_DETAIL, &p, 0); /* (under the film: there when nothing can be played, and when the film closes) */
  Stream st;
  const char *vid = it.videoId[0] ? it.videoId : it.id;
  int kept = !it.up && sb_resume_stream(it.id, vid, &st);
  fprintf(stderr, "[link] playing it at once: %s\n",
          kept    ? "the source used before"
          : it.up ? "the next episode, the best source"
                  : "the best source");
  if (kept)
    app_play_auto(&st, it.type, it.id, vid, 0);
  else
    player_choose_best(it.type, it.id, vid);
  return 1;
}
#else
static void row_make(char *out, size_t cap) {
  ItemList l = { 0 };
  lib_cw_items(&l);
  for (int i = 0, kept = 0; i < l.n && kept < ROW_MAX; i++) {
    const cJSON *s = js_obj(lib_get(l.items[i].id), "state");
    kept += s && put_title(out, cap, &l.items[i], s, NULL, 0);
  }
  itemlist_clear(&l);
}
#endif
/* "watchNextPut": the launcher has titles of ours, from this run or an earlier one. Without it an empty row is not told
   at all: with the setting never on, the system's TV provider is left alone */
static int have_put(void) {
  return !strcmp(store_get("watchNextPut", ""), "1");
}
void watchnext_tick(int away) {
  static Uint32 at;
  static struct {
    unsigned lib, next, rows;
    int prof, open, set;
  } was;
  static char told[ROW_MAX * 1500], row[sizeof told];
  Uint32 now = SDL_GetTicks();
#if SB_WEBOS
  static int clearing; /* "watchNextPut" stays until the TV has taken the cards off: else the next start asks again */
  if (clearing && plat_watch_next_told()) {
    clearing = 0;
    store_remove("watchNextPut");
  }
  static Uint32 rowsAt;
  if (!away && now - rowsAt >= 1000 && app_splash_done) {
    rowsAt = now;
    if (open_to_all())
      shelves_tick(now);
    else
      shelves_clear();
  }
#endif
  /* a film that plays moves its own place all the time: told when it closes, or as the app leaves */
  if (!away && ((at && now - at < 2000) || player_open()))
    return;
  at = now | 1;
  int open = open_to_all();
  if ((!open && !have_put()) || !plat_watch_next_ok())
    return;
  unsigned rows = 0;
#if SB_WEBOS
  static Uint32 from;
  from = from ? from : now;
  if (!was.set && open && rows_coming() && now - from < CATS_WAIT)
    return;
  rows = rows_state();
#endif
  if (was.set && was.rows == rows && was.lib == lib_version() && was.next == app_cw_version() &&
      was.prof == prof_current() && was.open == open)
    return;
  int first = !was.set;
  was.rows = rows;
  was.lib = lib_version();
  was.next = app_cw_version(); /* (before the list is made: making it can ask for another pass) */
  was.prof = prof_current();
  was.open = open;
  was.set = 1;
  row[0] = 0;
  if (open)
    row_make(row, sizeof row);
  if ((!first && !strcmp(row, told)) || (!*row && !have_put()))
    return;
  memcpy(told, row, sizeof told);
  if (*row && !have_put())
    store_set("watchNextPut", "1");
  plat_watch_next(told);
#if SB_WEBOS
  clearing = !*row;
#else
  if (!*row)
    store_remove("watchNextPut");
#endif
}
#endif
