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
#include "homecards.h"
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
/* a title a line (plat_watch_next says the fields) */
static void row_make(char *out, size_t cap) {
  ItemList l = { 0 };
  lib_cw_items(&l);
  int kept = 0;
#if SB_WEBOS
  int *order = malloc(sizeof *order * (size_t)(l.n + 1));
  unsigned char *up = calloc((size_t)l.n + 1, 1);
  for (int i = 0; up && i < l.n; i++)
    up[i] = (unsigned char)l.items[i].up;
  if (order && up)
    homecards_order(up, l.n, order);
  else
    l.n = 0;
  free(up);
#endif
  for (int i = 0; i < l.n && kept < ROW_MAX; i++) {
#if SB_WEBOS
    const Item *it = &l.items[order[i]];
#else
    const Item *it = &l.items[i];
#endif
    const cJSON *s = js_obj(lib_get(it->id), "state");
    if (!s || !linkable(it->type) || !linkable(it->id) || strlen(out) + 1400 > cap)
      continue;
    kept++;
    char b[700];
    int se = 0, ep = 0, film = !strcmp(it->type, "movie");
    if (film || !strcmp(it->videoId, it->id) || !ep_parse(it->videoId, it->up, it->upSe, it->upEp, &se, &ep))
      se = ep = 0;
    if (lib_id_is_anime(it->type, it->id) && !it->up)
      se = 0; /* (numbered without seasons: kitsu:42:17) */
    put(out, cap, it->id, '\t');
    snprintf(b, sizeof b, "origin://detail/%s/%s", it->type, it->id);
    put(out, cap, b, '\t');
    put(out, cap, it->name, '\t');
    int wide = picture(it, b, sizeof b);
    put(out, cap, b, '\t');
    put(out, cap, js_str(s, "lastWatched", ""), '\t');
    double at = it->up ? 0 : js_num(s, "timeOffset", 0), dur = it->up ? 0 : js_num(s, "duration", 0);
    snprintf(b, sizeof b, "%d\t%d\t%d\t%d\t%d\t%.0f\t%.0f", film, it->up, wide, se, ep, at, dur);
    size_t n = strlen(out);
    snprintf(out + n, cap - n, "%s\n", b); /* (numbers: it fits, 1400 were free) */
  }
#if SB_WEBOS
  free(order);
#endif
  itemlist_clear(&l);
}
/* "watchNextPut": the launcher has titles of ours, from this run or an earlier one. Without it an empty row is not told
   at all: with the setting never on, the system's TV provider is left alone */
static int have_put(void) {
  return !strcmp(store_get("watchNextPut", ""), "1");
}
void watchnext_tick(int away) {
  static Uint32 at;
  static struct {
    unsigned lib, next;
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
#endif
  /* a film that plays moves its own place all the time: told when it closes, or as the app leaves */
  if (!away && ((at && now - at < 2000) || player_open()))
    return;
  at = now | 1;
  int open = open_to_all();
  if ((!open && !have_put()) || !plat_watch_next_ok())
    return;
  if (was.set && was.lib == lib_version() && was.next == app_cw_version() && was.prof == prof_current() &&
      was.open == open)
    return;
  int first = !was.set;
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
