/* The watched badge of a series whose episode list left memory: the kept answer is asked for every card in every
   frame, so it must not read the library again until the store moves or its next episode airs. And Continue Watching:
   the series whose next episode is not out yet, after what can be played, until it airs; and a long history, whose
   episode lists are asked for in turn without the row being built for each. */
#include "core/net.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/stremio.h"
#include "core/upnext.h"
#include <SDL2/SDL.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <SDL2/SDL_timer.h>
#include <sys/wait.h>

static cJSON *lib, *dismissed, *kept, *aliases, *addons, *takenOut;
static const char *cwUpcoming, *cwNext, *acctKind;
static Uint32 ticks = 1000;
static int cwStale;
static unsigned serial = 1;
static int libReads;
static NetCb pendCb;
static struct {
  char url[256];
  NetCb cb;
  void *ud;
} pend[64]; /* all asked, in order */
static int npend;
static void *pendUd;
static cJSON *drops;
static double nowS;
Uint32 SDL_GetTicks(void) {
  return ticks;
}
cJSON *store_branch(const char *key, int create) {
  (void)create;
  if (!strcmp(key, "lib")) {
    libReads++;
    return lib;
  }
  if (!strcmp(key, "idAliases"))
    return aliases;
  if (!strcmp(key, "wetrakrRemoved"))
    return takenOut ? takenOut : (takenOut = cJSON_CreateObject());
  if (!strcmp(key, "wetrakrDropsSeen"))
    return drops ? drops : (drops = cJSON_CreateObject());
  return !strcmp(key, "cwDismissed") ? dismissed : NULL;
}
static cJSON *tellSince, *takenBack;
cJSON *store_node(const char *key) {
  return !strcmp(key, "lib")                ? lib
         : !strcmp(key, "cwDismissed")      ? dismissed
         : !strcmp(key, "seriesKept")       ? kept
         : !strcmp(key, "wetrakrDropsSeen") ? drops
         : !strcmp(key, "wetrakrTellSince") ? tellSince
         : !strcmp(key, "wetrakrTakenBack") ? takenBack
         : !strcmp(key, "wetrakrRemoved")   ? takenOut
         : !strcmp(key, "idAliases")        ? aliases
         : !strcmp(key, "addons")           ? addons
                                            : NULL;
}
int store_set_node(const char *key, cJSON *n) {
  if (!strcmp(key, "wetrakrTakenBack")) {
    cJSON_Delete(takenBack);
    takenBack = n;
  }
  if (!strcmp(key, "wetrakrTellSince")) {
    cJSON_Delete(tellSince);
    tellSince = n;
  }
  if (!strcmp(key, "seriesKept")) {
    cJSON_Delete(kept);
    kept = n;
  }
  serial++;
  return 1;
}
void store_remove(const char *key) {
  (void)key;
  serial++;
}
void store_touch_lazy(void) {
  serial++;
}
void nv_push_soon(void) {}
int sp_local_only(void) {
  return 0;
}
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud) {
  (void)url;
  (void)json;
  (void)cb;
  (void)ud;
  return 0;
}
const char *store_get(const char *key, const char *fallback) {
  if (!strcmp(key, "acctKind") && acctKind)
    return acctKind;
  if (!strcmp(key, "cwNext") && cwNext)
    return cwNext;
  return !strcmp(key, "cwUpcoming") && cwUpcoming ? cwUpcoming : fallback;
}
void app_cw_stale(void) {
  cwStale++;
}
int app_anime_on(void) {
  return 0;
}
int anime_map_alid(const char *imdb) {
  (void)imdb;
  return 0;
}
void store_set(const char *key, const char *value) {
  (void)key;
  (void)value;
}
unsigned store_serial(void) {
  return serial;
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
/* Live TV playlists (core/iptv.c, core/iptv_lists.c, not linked): no playlist channels here */
int iptv_is_id(const char *id) {
  return id && !strncmp(id, "iptv:", 5);
}
int iptv_allowed(const char *channelId) {
  (void)channelId;
  return 1;
}
cJSON *iptv_meta(const char *id) {
  (void)id;
  return NULL;
}
unsigned iptv_meta_rev(void) {
  return 0;
}
const char *T(const char *en) {
  return en;
}
/* the app's clock (run.sh: -Dtime=t_time), moved forward by a test */
static time_t shift;
time_t t_time(time_t *out) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  if (out)
    *out = ts.tv_sec + shift;
  return ts.tv_sec + shift;
}
double app_now(void) {
  return nowS;
}
void audiolang_alias(const char *id, const char *imdb) {
  (void)id;
  (void)imdb;
}
int cache_file(const char *key, long maxAge, char *path, size_t cap) {
  (void)key;
  (void)maxAge;
  (void)path;
  (void)cap;
  return 0;
}
int cache_known(const char *key, long maxAge) {
  (void)key;
  (void)maxAge;
  return 0;
}
unsigned char *cache_read(const char *key, long maxAge, size_t *n) {
  (void)key;
  (void)maxAge;
  (void)n;
  return NULL;
}
void cache_write(const char *key, const unsigned char *data, size_t n) {
  (void)key;
  (void)data;
  (void)n;
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  pendCb = cb;
  pendUd = ud;
  if (npend < 64) {
    snprintf(pend[npend].url, sizeof pend[0].url, "%s", url);
    pend[npend].cb = cb;
    pend[npend++].ud = ud;
  }
  return 1;
}
unsigned net_get_timeout(const char *url, int timeoutMs, NetCb cb, void *ud) {
  (void)url, (void)timeoutMs, (void)cb, (void)ud;
  return 0;
}
/* what Up next asked for, in order */
static struct {
  char id[16];
  NetCb cb;
  void *ud;
} lined[80];
static int nLined, nAnswered;
unsigned net_get_bg_max(const char *url, int timeoutMs, size_t maxBody, NetCb cb, void *ud) {
  (void)timeoutMs;
  (void)maxBody;
  net_get(url, cb, ud);
  if (nLined < 80) {
    snprintf(lined[nLined].id, sizeof lined[0].id, "%.9s", strrchr(url, '/') + 1);
    lined[nLined].cb = cb;
    lined[nLined++].ud = ud;
  }
  return 1;
}
unsigned net_file(const char *path, NetCb cb, void *ud) {
  (void)path;
  (void)cb;
  (void)ud;
  return 0;
}
static void meta_cb(cJSON *m, void *ud) {
  (void)m;
  (void)ud;
}
/* the title's metadata comes from the (stubbed) addon and lands in the app's memory */
static const char *metaStatus = "Continuing";
static void load_meta(const char *id, const char *videos) {
  char body[2048];
  snprintf(body, sizeof body, "{\"meta\":{\"id\":\"%s\",\"type\":\"series\",\"status\":\"%s\",\"videos\":[%s]}}", id,
           metaStatus, videos);
  pendCb = NULL;
  sb_meta("series", id, meta_cb, NULL);
  assert(pendCb);
  pendCb(200, (const unsigned char *)body, strlen(body), pendUd);
}
static int caught(void) {
  Item it = { .id = "tt0000001", .type = "series" };
  return lib_item_caught_up(&it);
}

/* a talk show of 1300 episodes watched up to number 1200: read as such, and one more marked keeps the rest */
static void long_series(void) {
  enum { N = 1300 };
  cJSON *videos = cJSON_CreateArray();
  static int f[N];
  char id[32];
  for (int i = 0; i < N; i++) {
    cJSON *v = cJSON_CreateObject();
    snprintf(id, sizeof id, "tt9:1:%d", i + 1);
    cJSON_AddStringToObject(v, "id", id);
    cJSON_AddNumberToObject(v, "season", 1);
    cJSON_AddNumberToObject(v, "episode", i + 1);
    cJSON_AddStringToObject(v, "released", "2020-01-01T00:00:00.000Z");
    cJSON_AddItemToArray(videos, v);
    f[i] = i < 1200;
  }
  char *bits = sb_watched_bits(videos, f);
  cJSON *l = cJSON_Parse("{\"_id\":\"tt9\",\"type\":\"series\",\"state\":{}}");
  cJSON *s = cJSON_GetObjectItem(l, "state");
  cJSON_AddStringToObject(s, "watched", bits);
  free(bits);
  const char *one[1] = { "tt9:1:1201" };
  lib_set_eps_watched(l, videos, one, 1, 1);
  f[1200] = 1;
  bits = sb_watched_bits(videos, f);
  assert(!strcmp(cJSON_GetObjectItem(s, "watched")->valuestring, bits));
  free(bits);
  assert(!lib_series_watched(l, videos));
  lib_set_series_aired(l, videos, 1); /* Watched on the whole series: all of it, and the button then offers to undo */
  assert(lib_series_watched(l, videos));
  lib_set_series_aired(l, videos, 0);
  assert(!sb_watched_bits_any(cJSON_GetObjectItem(s, "watched")->valuestring));
  cJSON_Delete(l);
  cJSON_Delete(videos);
}

/* a download seen without a network: its show's list of episodes may be nowhere, and the mark is kept all the same */
static void one_episode(void) {
  const char *text = "{\"id\":\"tt8:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"},"
                     "{\"id\":\"tt8:1:2\",\"season\":1,\"episode\":2,\"released\":\"2020-01-08T00:00:00.000Z\"},"
                     "{\"id\":\"tt8:1:3\",\"season\":1,\"episode\":3,\"released\":\"2020-01-15T00:00:00.000Z\"}";
  char b[1024];
  snprintf(b, sizeof b, "[%s]", text);
  cJSON *videos = cJSON_Parse(b);
  int f[3] = { 1, 0, 0 };
  char *bits = sb_watched_bits(videos, f);
  cJSON *l =
      cJSON_Parse("{\"_id\":\"tt8\",\"type\":\"series\",\"state\":{\"video_id\":\"tt8:1:2\",\"timeOffset\":9000}}");
  cJSON *s = cJSON_GetObjectItem(l, "state");
  cJSON_AddStringToObject(s, "watched", bits);
  free(bits);
  assert(lib_watched_at(l) == 0);
  lib_set_ep_watched(l, "tt8:1:2", 1, 2);
  lib_set_ep_watched(l, "tt8:1:2", 1, 2);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(s, "watchedEpisodes")) == 1);
  assert(cJSON_GetObjectItem(s, "timeOffset")->valuedouble == 0);
  assert(time(NULL) * 1000.0 - lib_watched_at(l) < 5000);
  lib_ep_watched_map(l, videos, f);
  assert(f[0] && f[1] && !f[2]); /* beside what the account had */
  /* with the list at hand it goes where the other apps read it, and takes the noted one along */
  load_meta("tt8", text);
  lib_set_ep_watched(l, "tt8:1:3", 1, 3);
  assert(!cJSON_GetObjectItem(s, "watchedEpisodes"));
  memset(f, 0, sizeof f);
  lib_ep_watched_map(l, videos, f);
  assert(f[0] && f[1] && f[2]);
  cJSON_Delete(l);
  cJSON_Delete(videos);
}

/* a series with its first episode finished `ago` seconds ago and its second out at `next` */
static void cw_series(const char *id, long ago, time_t next) {
  char when[40], seen[40], b[1024];
  time_t t = time(NULL) - ago;
  strftime(seen, sizeof seen, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t));
  strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&next));
  snprintf(b, sizeof b,
           "{\"_id\":\"%s\",\"type\":\"series\",\"name\":\"%s\",\"state\":{\"lastWatched\":\"%s\",\"timeOffset\":0,"
           "\"duration\":1000,\"video_id\":\"%s:1:1\",\"watchedEpisodes\":[\"%s:1:1\"]}}",
           id, id, seen, id, id);
  cJSON_DeleteItemFromObject(lib, id);
  cJSON_AddItemToObject(lib, id, cJSON_Parse(b));
  serial++; /* (as the app does whenever it swaps a title) */
  snprintf(b, sizeof b,
           "{\"id\":\"%s:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"},"
           "{\"id\":\"%s:1:2\",\"season\":1,\"episode\":2,\"released\":\"%s\"}",
           id, id, when);
  load_meta(id, b);
}
/* the row's titles in order, those still to air in brackets */
static const char *cw_row(int kind) {
  static char out[256];
  ItemList l = { 0 };
  lib_cw_items_k(&l, kind);
  out[0] = 0;
  for (int i = 0; i < l.n; i++) {
    const Item *it = &l.items[i];
    size_t n = strlen(out);
    snprintf(out + n, sizeof out - n, it->airs ? "[%s]" : "%s ", it->id);
    assert(it->up && it->upSe == 1 && it->upEp == 2 && it->progress == 0);
    /* an episode that is not out is nowhere in the item as one to play */
    assert(!strcmp(strrchr(it->videoId, ':'), it->airs ? ":1" : ":2"));
  }
  free(l.items);
  return out;
}
static void upcoming(void) {
  time_t now = time(NULL), soon = now + 3;
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  cw_series("tta", 100, now + 9 * 86400);
  cw_series("ttb", 200, soon);
  cw_series("ttc", 300, now - 86400);
  cw_series("ttd", 400, now + 40 * 86400);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttc [ttb][tta]"));
  assert(!strcmp(cw_row(LIB_CW_SERIES | LIB_CW_UPCOMING), "ttc [ttb][tta]"));
  assert(!strcmp(cw_row(LIB_CW_MOVIES | LIB_CW_UPCOMING), ""));
  assert(!strcmp(cw_row(LIB_CW_ALL), "ttc ")); /* a list to play from */
  cwUpcoming = "false";
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttc "));
  cwUpcoming = NULL;
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttc [ttb][tta]"));
  /* it airs: the rows are told once, and it is the next episode, in its own place */
  cwStale = 0;
  lib_cw_tick();
  assert(!cwStale || time(NULL) >= soon);
  while (time(NULL) < soon)
    usleep(100000);
  cwStale = 0;
  lib_cw_tick();
  lib_cw_tick();
  assert(cwStale == 1);
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttb ttc [tta]"));
  /* the same with its list out of memory */
  for (int i = 100; i < 142; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    load_meta(id, "");
  }
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttb ttc [tta]"));
  /* taken out of the row, it stays out (the library moved: the lists are read again) */
  cw_series("ttb", 200, soon);
  cw_series("ttc", 300, now - 86400);
  cw_series("tta", 100, now + 9 * 86400);
  assert(lib_cw_remove("tta"));
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttb ttc "));
  /* ... until it is put back */
  assert(!lib_cw_put_back("ttb", 0) && lib_cw_put_back("tta", 1));
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "ttb ttc "));
  assert(lib_cw_put_back("tta", 0) && !lib_cw_put_back("tta", 1) && !lib_cw_put_back("none", 0));
  assert(strstr(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING), "[tta]"));
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
/* Stremio's one date for a series moves to today when an old episode is marked: WeTrakr's date of it counts there */
static void wt_date(const char *id, double daysAgo, int duration) {
  cJSON *s = cJSON_GetObjectItem(lib_get(id), "state"), *o = cJSON_AddObjectToObject(s, "wetrakrOwnership");
  cJSON *e = cJSON_AddObjectToObject(o, "episode:1:1"), *p = cJSON_AddArrayToObject(e, "play_ids");
  cJSON_AddItemToArray(p, cJSON_CreateString("1"));
  cJSON_AddNumberToObject(e, "at", ((double)time(NULL) - daysAgo * 86400) * 1000);
  cJSON_DeleteItemFromObject(s, "duration");
  cJSON_AddNumberToObject(s, "duration", duration);
  /* (its mark as the account keeps it: one noted by its id is not counted) */
  char v[200];
  snprintf(v, sizeof v,
           "[{\"id\":\"%s:1:1\",\"season\":1,\"episode\":1},{\"id\":\"%s:1:2\",\"season\":1,\"episode\":2}]", id, id);
  cJSON *videos = cJSON_Parse(v);
  const int f[2] = { 1, 0 };
  char *w = sb_watched_bits(videos, f);
  cJSON_DeleteItemFromObject(s, "watchedEpisodes");
  cJSON_AddStringToObject(s, "watched", w);
  free(w);
  cJSON_Delete(videos);
}
static void next_by_wetrakr(void) {
  time_t now = time(NULL);
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  cw_series("ttw1", 10 * 86400, now - 86400);
  cw_series("ttw2", 9 * 86400, now - 86400);
  cw_series("ttw3", 8 * 86400, now - 86400);
  cw_series("ttw4", 3600, now - 86400);
  cw_series("ttw5", 180 * 86400, now - 86400);
  lib_invalidate();
  cwNext = "90";
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttw4 ttw3 ttw2 ttw1 "));
  wt_date("ttw2", 170, 0); /* watched in summer, marked last week: out */
  wt_date("ttw3", 40, 0); /* in its own place by WeTrakr's date */
  wt_date("ttw4", 170, 3000000); /* played an hour ago: WeTrakr may not have it yet */
  wt_date("ttw5", 5, 0); /* an episode marked since, which only WeTrakr told of: in */
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttw4 ttw5 ttw1 ttw3 "));
  cwNext = "365";
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttw4 ttw5 ttw1 ttw3 ttw2 "));
  /* a Nuvio account has the same row */
  cJSON *l;
  cJSON_ArrayForEach(l, lib)
    cJSON_AddItemToArray(cJSON_AddArrayToObject(cJSON_GetObjectItem(l, "state"), "nvEps"), cJSON_CreateString("1:1"));
  acctKind = "nuvio";
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttw4 ttw5 ttw1 ttw3 ttw2 "));
  cwNext = "90";
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttw4 ttw5 ttw1 ttw3 "));
  cwNext = acctKind = NULL;
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
/* the setting's time: a finished episode's next one stays for that long after it was watched */
static void next_kept_for(void) {
  time_t now = time(NULL);
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  cw_series("ttn1", 10 * 86400, now - 86400);
  cw_series("ttn2", 200 * 86400L, now - 86400);
  cw_series("ttn3", 3000 * 86400L, now - 86400);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_ALL), "ttn1 ttn2 ")); /* a year, unless chosen */
  cwNext = "90";
  assert(!strcmp(cw_row(LIB_CW_ALL), "ttn1 "));
  cwNext = "36500";
  assert(!strcmp(cw_row(LIB_CW_ALL), "ttn1 ttn2 ttn3 "));
  cwNext = "0";
  assert(!strcmp(cw_row(LIB_CW_ALL), ""));
  /* a row of their own: there with "off" too, as for a year, and gone from Continue Watching */
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttn1 ttn2 "));
  cwNext = NULL;
  cw_series("ttn4", 5 * 86400, now + 3 * 86400);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttn1 ttn2 "));
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING | LIB_CW_NO_NEXT), "[ttn4]"));
  const cJSON *l = cJSON_GetObjectItem(lib, "ttn1");
  assert(!lib_cw_dismissed(l));
  assert(lib_cw_remove("ttn1") && lib_cw_dismissed(l));
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
/* a series only marked watched, never played here (a Nuvio account, WeTrakr's history): its next one is there too */
static cJSON *marked_only(const char *id, long ago, time_t next, const char *marks) {
  cw_series(id, ago, next);
  cJSON *l = cJSON_GetObjectItem(lib, id), *s = cJSON_GetObjectItem(l, "state");
  cJSON_ReplaceItemInObject(s, "video_id", cJSON_CreateString(""));
  cJSON_DeleteItemFromObject(s, "watchedEpisodes");
  cJSON_AddItemToObject(s, "nvEps", cJSON_Parse(marks));
  return l;
}
static void next_marked_only(void) {
  time_t now = time(NULL);
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  acctKind = "nuvio";
  cw_series("ttm1", 100, now - 86400);
  marked_only("ttm2", 200, now - 86400, "[\"1:1\"]");
  marked_only("ttm3", 300, now - 86400, "[]"); /* nothing of it marked */
  marked_only("ttm4", 400, now - 86400, "[\"1:1\",\"1:2\"]"); /* all of it */
  marked_only("ttm5", 500, now + 3 * 86400, "[\"1:1\"]"); /* the next one is not out */
  cJSON_AddBoolToObject(marked_only("ttm6", 600, now - 86400, "[\"1:1\"]"), "removed", 1); /* not saved */
  cJSON_AddBoolToObject(cJSON_GetObjectItem(lib, "ttm6"), "temp", 1);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttm1 ttm2 "));
  assert(!strcmp(cw_row(LIB_CW_ALL | LIB_CW_UPCOMING | LIB_CW_NO_NEXT), ""));
  /* taken out of the row: back when more of it is watched */
  assert(lib_cw_remove("ttm2") && !strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttm1 "));
  cJSON *s = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "ttm2"), "state");
  cJSON_ReplaceItemInObject(s, "lastWatched", cJSON_CreateString("2999-01-01T00:00:00.000Z"));
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "ttm2 ttm1 "));
  acctKind = NULL;
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
static void push_40(int from) {
  for (int i = from; i < from + 40; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt88%05d", i);
    load_meta(id, "");
  }
  npend = 0;
}
static void list_comes(const char *id) { /* the oldest ask is answered with two episodes, both out */
  assert(npend > 0 && strstr(pend[0].url, id));
  NetCb cb = pend[0].cb;
  void *ud = pend[0].ud;
  memmove(pend, pend + 1, sizeof pend[0] * (size_t)--npend);
  char b[600];
  snprintf(b, sizeof b,
           "{\"meta\":{\"id\":\"%s\",\"type\":\"series\",\"videos\":["
           "{\"id\":\"%s:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"},"
           "{\"id\":\"%s:1:2\",\"season\":1,\"episode\":2,\"released\":\"2020-01-08T00:00:00.000Z\"}]}}",
           id, id, id);
  cb(200, (const unsigned char *)b, strlen(b), ud);
}
/* the Next episodes row while other titles' details push the lists out of memory and the library changes */
static void next_row_stays(void) {
  time_t now = time(NULL);
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\","
                       "\"types\":[\"series\"],\"resources\":[\"meta\"]}}]");
  cw_series("tt7000001", 100, now - 86400);
  cw_series("tt7000002", 200, now - 86400);
  cw_series("tt7000003", 300, now - 86400);
  push_40(0);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "") && npend == 2);
  list_comes("tt7000001");
  list_comes("tt7000002");
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 ") && npend == 1);
  list_comes("tt7000003");
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 tt7000003 "));
  push_40(100);
  lib_invalidate(); /* (something else was saved) */
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 tt7000003 ") && !npend);
  /* one of them changed: its list is asked for at once, though it was a moment ago */
  cJSON_AddStringToObject(cJSON_GetObjectItem(lib, "tt7000002"), "_mtime", "2026-02-02T00:00:00.000Z");
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000003 ") && npend == 1);
  list_comes("tt7000002");
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 tt7000003 "));
  /* one whose list does not come is not asked for on every build */
  cw_series("tt7000004", 400, now - 86400);
  push_40(200);
  lib_invalidate();
  assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 tt7000003 ") && npend == 1);
  while (npend) { /* (each addon in turn) */
    NetCb cb = pend[0].cb;
    void *ud = pend[0].ud;
    npend = 0;
    cb(0, NULL, 0, ud);
  }
  for (int i = 0; i < 3; i++) {
    lib_invalidate();
    assert(!strcmp(cw_row(LIB_CW_NEXT_ONLY), "tt7000001 tt7000002 tt7000003 ") && !npend);
  }
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  cJSON_Delete(addons);
  lib = dismissed = addons = NULL;
}
/* one title under two catalogues' ids is one, once its details said so; the seasons of an anime stay apart */
static void one_title(void) {
  lib = cJSON_Parse("{\"tmdb:7\":{\"_id\":\"tmdb:7\"},\"tt0000077\":{\"_id\":\"tt0000077\"},"
                    "\"kitsu:1\":{\"_id\":\"kitsu:1\"},\"kitsu:2\":{\"_id\":\"kitsu:2\"}}");
  aliases = cJSON_CreateObject();
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\","
                       "\"types\":[\"series\"],\"resources\":[\"meta\"]}}]");
  lib_invalidate();
  LibGroups *g = lib_groups_new(4);
  assert(lib_group(g, "series", "tmdb:7") != lib_group(g, "series", "tt0000077"));
  lib_groups_free(g);
  const char *ids[] = { "tmdb:7", "kitsu:1", "kitsu:2" };
  for (int i = 0; i < 3; i++) {
    char body[200];
    snprintf(body, sizeof body, "{\"meta\":{\"id\":\"%s\",\"type\":\"series\",\"imdb_id\":\"tt0000077\"}}", ids[i]);
    pendCb = NULL;
    sb_meta("series", ids[i], meta_cb, NULL);
    assert(pendCb);
    pendCb(200, (const unsigned char *)body, strlen(body), pendUd);
  }
  g = lib_groups_new(4);
  int a = lib_group(g, "series", "tmdb:7");
  assert(a >= 0 && lib_group(g, "series", "tt0000077") == a && lib_group(g, "series", "tmdb:7") == a);
  assert(lib_group(g, "movie", "tmdb:7") != a);
  assert(lib_group(g, "series", "kitsu:1") != a);
  assert(lib_group(g, "series", "kitsu:1") != lib_group(g, "series", "kitsu:2"));
  assert(lib_group(g, "series", "") == -1 && lib_group(NULL, "series", "tt1") == -1);
  lib_groups_free(g);
  cJSON_Delete(lib);
  cJSON_Delete(aliases);
  cJSON_Delete(addons);
  lib = aliases = addons = NULL;
}
#define KEPT_LIB                                                                                                       \
  "{\"tt0000001\":{\"_id\":\"tt0000001\",\"type\":\"series\",\"_mtime\":\"2026-01-01T00:00:00Z\","                       \
  "\"state\":{\"watchedEpisodes\":[\"tt0000001:1:1\"]}}}"
/* the answer kept over a restart: another process reads the episodes and writes what it found, this one only gets that */
static void restart(void) {
  char path[] = "/tmp/libwatch-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0);
  lib = cJSON_Parse(KEPT_LIB);
  pid_t child = fork();
  if (!child) {
    load_meta("tt0000001", "{\"id\":\"tt0000001:1:1\",\"season\":1,\"episode\":1,"
                           "\"released\":\"2020-01-01T00:00:00.000Z\"}");
    if (caught() != 1 || !lib_series_fresh("tt0000001"))
      _exit(1);
    ticks = 1000;
    lib_answers_tick(9, 1);
    if (kept)
      _exit(2); /* (not at once: the others' lists are on their way) */
    ticks = 32000;
    lib_answers_tick(9, 1); /* (whether the Anime tab is on or not) */
    char *t = cJSON_PrintUnformatted(kept);
    _exit(t && write(fd, t, strlen(t)) == (ssize_t)strlen(t) ? 0 : 3);
  }
  int st = -1;
  assert(waitpid(child, &st, 0) == child && WIFEXITED(st) && !WEXITSTATUS(st));
  char b[512] = "";
  assert(pread(fd, b, sizeof b - 1, 0) > 0);
  close(fd);
  unlink(path);
  kept = cJSON_Parse(b);
  assert(kept && caught() == 1 && lib_series_fresh("tt0000001"));
  /* another episode marked meanwhile: the list is wanted again */
  cJSON *e = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt0000001"), "state"), "watchedEpisodes");
  cJSON_AddItemToArray(e, cJSON_CreateString("tt0000001:1:2"));
  serial++;
  assert(!lib_series_fresh("tt0000001"));
  /* and until it is read, the answer from before stands: it does not go back to Not watched */
  int on, upTo, begun;
  assert(lib_series_answer(cJSON_GetObjectItem(lib, "tt0000001"), &on, &upTo, &begun) == 1 && upTo && begun && !on);
  sb_account_moved(); /* (not another account's) */
  assert(lib_series_answer(cJSON_GetObjectItem(lib, "tt0000001"), &on, &upTo, &begun) == 0 && !upTo && begun);
  lib_forget_kept();
  cJSON_Delete(lib);
  lib = NULL;
}
/* the answers My List needs, asked for in the background: only for what needs one, a few at a time, the details let go */
static void background(void) {
  lib = cJSON_Parse("{\"tt0000011\":{\"_id\":\"tt0000011\",\"type\":\"series\",\"_mtime\":\"1\",\"state\":{\"watchedEpisodes\":[\"tt0000011:1:1\"]}},"
                    "\"tt0000012\":{\"_id\":\"tt0000012\",\"type\":\"series\",\"_mtime\":\"1\",\"state\":{}},"
                    "\"tt0000013\":{\"_id\":\"tt0000013\",\"type\":\"movie\",\"_mtime\":\"1\",\"state\":{}},"
                    "\"tmdb:14\":{\"_id\":\"tmdb:14\",\"type\":\"movie\",\"_mtime\":\"1\",\"state\":{}},"
                    "\"tmdb:15\":{\"_id\":\"tmdb:15\",\"type\":\"movie\",\"_mtime\":\"1\",\"state\":{}}}");
  aliases = cJSON_CreateObject();
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\","
                       "\"types\":[\"series\",\"movie\"],\"resources\":[\"meta\"]}}]");
  lib_invalidate();
  int on, upTo, begun;
  assert(lib_series_answer(lib->child, &on, &upTo, &begun) == 0 && begun);
  assert(lib_series_answer(lib->child->next, &on, &upTo, &begun) == 2 && !begun); /* nothing marked: no list needed */
  static const char *const body[] = {
    "{\"meta\":{\"id\":\"tt0000011\",\"status\":\"Ended\",\"videos\":[{\"id\":\"tt0000011:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"}]}}",
    "{\"meta\":{\"id\":\"tmdb:14\",\"imdb_id\":\"tt0000013\"}}", "{\"meta\":{\"id\":\"tmdb:15\"}}"
  };
  lib_answers_tick(9, 1); /* (what the test before learned) */
  unsigned metas = sb_meta_version(), who = lib_identity_version();
  int asked = 0;
  for (int i = 0; i < 40; i++) {
    ticks += 1000;
    pendCb = NULL;
    lib_answers_tick(9, 1);
    assert(!pendCb); /* nothing while something plays */
    lib_answers_tick(0, 0);
    if (pendCb) {
      assert(asked < 3);
      NetCb cb = pendCb;
      pendCb = NULL;
      lib_answers_tick(0, 0);
      assert(!pendCb); /* one at a time while the remote is in use */
      cb(200, (const unsigned char *)body[asked], strlen(body[asked]), pendUd);
      asked++;
    }
  }
  assert(asked == 3); /* each once, the one no IMDb title is named for as well */
  assert(lib_series_answer(lib->child, &on, &upTo, &begun) == 2 && on && !upTo);
  assert(lib_id_alias("movie", "tmdb:14") && !strcmp(lib_id_alias("movie", "tmdb:14"), "tt0000013"));
  assert(!lib_id_alias("movie", "tmdb:15"));
  assert(sb_meta_version() == metas && !sb_meta_cached("series", "tt0000011")); /* the 40 in memory were left alone */
  assert(lib_identity_version() == who + 1); /* the lists heard of it once */
  lib_forget_kept();
  cJSON_Delete(lib);
  cJSON_Delete(aliases);
  cJSON_Delete(addons);
  lib = aliases = addons = NULL;
}
static void push_out(int from);
/* an addon that does not say whether a series is over: Cinemeta is asked for that, and the answer is kept */
static void is_it_over(void) {
  lib = cJSON_Parse(
      "{\"tt0000021\":{\"_id\":\"tt0000021\",\"type\":\"series\",\"_mtime\":\"1\",\"state\":{\"watchedEpisodes\":[\"tt0000021:1:1\"]}},"
      "\"tt0000022\":{\"_id\":\"tt0000022\",\"type\":\"series\",\"_mtime\":\"1\",\"state\":{\"watchedEpisodes\":[\"tt0000022:1:1\"]}},"
      "\"tt0000023\":{\"_id\":\"tt0000023\",\"type\":\"series\",\"_mtime\":\"1\",\"state\":{\"watchedEpisodes\":[\"tt0000023:1:1\"]}}}");
  aliases = cJSON_CreateObject();
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\","
                       "\"types\":[\"series\",\"movie\"],\"resources\":[\"meta\"]}}]");
  lib_forget_kept();
  lib_invalidate();
  int on, upTo, begun, quiet = 0, done = 0, lists = 0, cine = 0;
  npend = 0;
  for (int i = 0; i < 400 && quiet < 130; i++) { /* (every place is looked at) */
    ticks += 11000;
    lib_answers_tick(0, 0);
    if (done == npend) {
      quiet++;
      continue;
    }
    quiet = 0;
    const char *url = pend[done].url;
    NetCb cb = pend[done].cb;
    void *ud = pend[done++].ud;
    char id[16], b[512];
    const char *at = strstr(url, "tt00000");
    assert(at);
    snprintf(id, sizeof id, "%.9s", at);
    int c = strstr(url, "cinemeta") != NULL;
    c ? cine++ : lists++;
    assert(!c || strcmp(id, "tt0000023")); /* its addon says it goes on: nobody else is asked */
    if (c && cine == 1) { /* no answer: asked again later */
      cb(0, NULL, 0, ud);
      continue;
    }
    snprintf(
        b, sizeof b,
        "{\"meta\":{\"id\":\"%s\",%s\"releaseInfo\":\"2019\",\"videos\":[{\"id\":\"%s:1:1\",\"season\":1,\"episode\":1,"
        "\"released\":\"2020-01-01T00:00:00.000Z\"}]}}",
        id,
        c                          ? !strcmp(id, "tt0000021") ? "\"status\":\"Ended\"," : "\"status\":\"Continuing\","
        : !strcmp(id, "tt0000023") ? "\"status\":\"Returning Series\","
                                   : "",
        id);
    cb(200, (const unsigned char *)b, strlen(b), ud);
  }
  assert(lists == 3 && cine == 3);
  assert(lib_series_answer(lib_get("tt0000021"), &on, &upTo, &begun) == 2 && on && !upTo);
  assert(lib_series_answer(lib_get("tt0000022"), &on, &upTo, &begun) == 2 && !on && upTo);
  assert(lib_series_answer(lib_get("tt0000023"), &on, &upTo, &begun) == 2 && !on && upTo);
  /* its list read again, still not saying: it stays watched */
  metaStatus = "";
  load_meta("tt0000021",
            "{\"id\":\"tt0000021:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"}");
  assert(lib_series_answer(lib_get("tt0000021"), &on, &upTo, &begun) == 2 && on && !upTo);
  push_out(302); /* out of memory */
  /* a new season is announced: it goes on, whatever was said */
  load_meta("tt0000021",
            "{\"id\":\"tt0000021:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"},"
            "{\"id\":\"tt0000021:2:1\",\"season\":2,\"episode\":1,\"released\":\"2999-01-01T00:00:00.000Z\"}");
  assert(lib_series_answer(lib_get("tt0000021"), &on, &upTo, &begun) == 2 && !on && upTo);
  metaStatus = "Continuing";
  lib_forget_kept();
  cJSON_Delete(lib);
  cJSON_Delete(aliases);
  cJSON_Delete(addons);
  lib = aliases = addons = NULL;
}
static void push_out(int from) {
  for (int i = from; i < from + 40; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    load_meta(id, "");
  }
}
/* another account's marks of the same series, with the same answer: My List, which waits for it, hears of it */
static void other_account(void) {
  lib = cJSON_Parse("{\"tt0000091\":{\"_id\":\"tt0000091\",\"type\":\"series\",\"_mtime\":\"1\","
                    "\"state\":{\"watchedEpisodes\":[\"tt0000091:1:1\"]}}}");
  lib_forget_kept();
  lib_invalidate();
  int on, upTo, begun;
  const char *list = "{\"id\":\"tt0000091:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"}";
  load_meta("tt0000091", list);
  assert(lib_series_answer(lib->child, &on, &upTo, &begun) == 2 && upTo);
  sb_account_moved();
  for (int i = 200; i < 241; i++) { /* (its list is no longer in memory) */
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    load_meta(id, "");
  }
  cJSON_AddItemToArray(cJSON_GetObjectItem(cJSON_GetObjectItem(lib->child, "state"), "watchedEpisodes"),
                       cJSON_CreateString("tt0000091:1:2"));
  serial++;
  assert(lib_series_answer(lib->child, &on, &upTo, &begun) == 0);
  unsigned told = lib_answers_version();
  load_meta("tt0000091", list);
  assert(lib_series_answer(lib->child, &on, &upTo, &begun) == 2 && upTo && !on);
  assert(lib_answers_version() != told);
  lib_forget_kept();
  cJSON_Delete(lib);
  lib = NULL;
}
/* 60 series finished lately, none of their lists in memory (which holds 40) */
static void long_history(void) {
  enum { N = 60 };
  char b[1024], id[16], seen[40];
  lib = cJSON_CreateObject();
  for (int i = 0; i < N; i++) {
    time_t t = time(NULL) - 100 * (i + 1);
    strftime(seen, sizeof seen, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t));
    snprintf(id, sizeof id, "tt%07d", 5000 + i);
    snprintf(b, sizeof b,
             "{\"_id\":\"%s\",\"type\":\"series\",\"name\":\"%s\",\"state\":{\"lastWatched\":\"%s\",\"timeOffset\":0,"
             "\"duration\":1000,\"video_id\":\"%s:1:1\",\"watchedEpisodes\":[\"%s:1:1\"]}}",
             id, id, seen, id, id);
    cJSON_AddItemToObject(lib, id, cJSON_Parse(b));
  }
  lib_invalidate();
  ItemList l = { 0 };
  nLined = cwStale = 0;
  assert(lib_cw_items_k(&l, LIB_CW_ALL) == 0 && nLined == 2 && !cwStale);
  free(l.items);
  while (nAnswered < nLined) {
    const char *s = lined[nAnswered].id;
    snprintf(id, sizeof id, "tt%07d", 5000 + nAnswered);
    assert(!strcmp(s, id)); /* the one watched last first, each once */
    snprintf(b, sizeof b,
             "{\"meta\":{\"id\":\"%s\",\"type\":\"series\",\"videos\":[{\"id\":\"%s:1:1\",\"season\":1,\"episode\":1,"
             "\"released\":\"2020-01-01T00:00:00.000Z\"},{\"id\":\"%s:1:2\",\"season\":1,\"episode\":2,\"released\":"
             "\"2020-01-08T00:00:00.000Z\"}]}}",
             s, s, s);
    int none = nAnswered == 7; /* (its addon has no list of it) */
    if (nAnswered == 30)
      ticks += 300;
    lined[nAnswered].cb(none ? 404 : 200, (const unsigned char *)b, none ? 0 : strlen(b), lined[nAnswered].ud);
    nAnswered++;
    assert(nLined - nAnswered == (N - nAnswered < 2 ? N - nAnswered : 2)); /* two at a time, without a build between */
    /* the row is told at the first answer, 300 ms on, and at the end */
    assert(cwStale == 1 + (nAnswered > 30) + (nAnswered == N));
  }
  assert(nLined == N);
  assert(lib_cw_items_k(&l, LIB_CW_ALL) == N - 1 && nLined == N && cwStale == 3);
  for (int i = 0; i < l.n; i++) {
    snprintf(id, sizeof id, "tt%07d", 5000 + i + (i >= 7));
    assert(!strcmp(l.items[i].id, id) && l.items[i].upEp == 2);
  }
  free(l.items);
  cJSON_Delete(lib);
  lib = NULL;
}
/* the network comes after the app: a series whose list nobody answered is asked for again soon, and the row is built
   again for it; one that an addon has no list of is not */
static void late_network(void) {
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  cw_series("ttn", 100, time(NULL) - 86400);
  for (int i = 200; i < 242; i++) { /* (its list out of memory) */
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    load_meta(id, "");
  }
  lib_invalidate();
  static const int wait[] = { 30, 60, 120, 240, 480, 600, 600 };
  for (int i = 0; i < 7; i++) {
    pendCb = NULL;
    assert(!strcmp(cw_row(LIB_CW_ALL), "") && pendCb);
    pendCb(i == 1 ? 503 : 0, NULL, 0, pendUd);
    pendCb = NULL;
    cwStale = 0;
    shift += wait[i] - 2;
    lib_cw_tick();
    assert(!cwStale && !strcmp(cw_row(LIB_CW_ALL), "") && !pendCb);
    shift += 3;
    lib_cw_tick();
    assert(cwStale == 1);
  }
  assert(!strcmp(cw_row(LIB_CW_ALL), "") && pendCb);
  static const char none[] = "{\"meta\":{}}";
  pendCb(200, (const unsigned char *)none, sizeof none - 1, pendUd);
  pendCb = NULL;
  cwStale = 0;
  shift += 590;
  lib_cw_tick();
  assert(!cwStale && !strcmp(cw_row(LIB_CW_ALL), "") && !pendCb);
}
/* a channel whose id is a whole address, with a place another app of the account kept (its video is the channel
   itself): it plays from Continue Watching as from its row, stays out when taken out, and what is kept has the real id
 */
static void long_channel(void) {
  static const char ID[] =
      "cnc:VGFtaWxVbHRyYVByb3ZpZGVyOjpodHRwczovL3R2LmV4YW1wbGUubmV0L2NoYW5uZWxzL29uZS9pbmRleC5tM3U4";
  char b[700];
  snprintf(
      b, sizeof b,
      "{\"_id\":\"%s\",\"type\":\"tv\",\"name\":\"One\",\"removed\":false,\"temp\":false,\"state\":{\"video_id\":\"%s\","
      "\"timeOffset\":400,\"duration\":1000,\"lastWatched\":\"2026-01-01T00:00:00Z\"}}",
      ID, ID);
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  cJSON_AddItemToObject(lib, ID, cJSON_Parse(b));
  lib_invalidate();
  ItemList l = { 0 };
  assert(lib_cw_items_k(&l, LIB_CW_ALL) == 1);
  Item card = l.items[0];
  free(l.items);
  CwInfo ci;
  assert(strcmp(card.id, ID) && !strcmp(card.videoId, card.id));
  assert(lib_cw_info(&card, &ci) && !strcmp(ci.vid, card.id));
  assert(lib_cw_remove(card.id) && cJSON_GetObjectItem(dismissed, ID));
  assert(!lib_cw_items_k(&l, LIB_CW_ALL));
  free(l.items);
  lib_set_progress(card.id, &card, card.videoId, 500, 1000, 1);
  const cJSON *st = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, ID), "state");
  assert(!strcmp(cJSON_GetObjectItem(st, "video_id")->valuestring, ID) && !cJSON_GetObjectItem(dismissed, ID));
  /* a stand-in whose id was pushed out by many others is kept nowhere */
  Item lost = { .id = "cnc:VGFtaWxVbHRyYVByb3ZpZGVyOjpodHRwczovL3R2~~0123456789abcdef", .type = "tv", .name = "Lost" };
  assert(!lib_new_item(&lost) && !lib_toggle(&lost));
  lib_toggle_watched(&lost, NULL);
  lib_set_progress(lost.id, &lost, lost.id, 400, 1000, 1);
  assert(cJSON_GetArraySize(lib) == 1);
  /* a video's own id, longer than a card's and not than a video's, stays whole */
  static const char VID[] = "YouTube:a-video-with-an-id-of-its-own-that-is-a-little-longer-than-a-card-s";
  assert(strlen(VID) > 63 && strlen(VID) < sizeof card.videoId);
  cJSON *v = cJSON_Duplicate(cJSON_GetObjectItem(lib, ID), 1);
  cJSON_ReplaceItemInObject(v, "_id", cJSON_CreateString(VID));
  cJSON_ReplaceItemInObject(v, "type", cJSON_CreateString("YouTube"));
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(v, "state"), "video_id", cJSON_CreateString(VID));
  cJSON_DeleteItemFromObject(lib, ID);
  cJSON_AddItemToObject(lib, VID, v);
  lib_invalidate();
  assert(lib_cw_items_k(&l, LIB_CW_ALL) == 1 && !strcmp(l.items[0].videoId, VID));
  free(l.items);
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
void cwother_settle(void) {}
int player_open(void) {
  return 0;
}
static int on_row(const char *id) {
  ItemList l = { 0 };
  int f = 0;
  lib_cw_items_k(&l, LIB_CW_ALL);
  for (int i = 0; i < l.n; i++)
    f |= !strcmp(l.items[i].id, id);
  free(l.items);
  return f;
}
/* taken off the row, a title's place goes from the account too: Stremio's own app shows a title that has one */
static void place_goes(void) {
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = cJSON_Parse(
      "{\"ttf\":{\"_id\":\"ttf\",\"type\":\"movie\",\"name\":\"F\",\"_mtime\":\"2026-01-01T00:00:00Z\",\"state\":{"
      "\"lastWatched\":\"2026-01-01T00:00:00Z\",\"timeOffset\":5000,\"duration\":100000,\"timesWatched\":1,"
      "\"video_id\":\"ttf\"}},"
      "\"ttg\":{\"_id\":\"ttg\",\"type\":\"movie\",\"name\":\"G\",\"_mtime\":\"2026-01-01T00:00:00Z\",\"state\":{"
      "\"lastWatched\":\"2026-01-01T00:00:00Z\",\"timeOffset\":5000,\"duration\":100000,\"video_id\":\"ttg\"}},"
      "\"tth\":{\"_id\":\"tth\",\"type\":\"movie\",\"name\":\"H\",\"_mtime\":\"2026-01-01T00:00:00Z\",\"state\":{"
      "\"lastWatched\":\"2026-01-01T00:00:00Z\",\"timeOffset\":98000,\"duration\":100000,\"timesWatched\":1,"
      "\"video_id\":\"tth\"}},"
      "\"tti\":{\"_id\":\"tti\",\"type\":\"movie\",\"name\":\"I\",\"_mtime\":\"2026-01-01T00:00:00Z\",\"state\":{"
      "\"lastWatched\":\"2026-01-01T00:00:00Z\",\"timeOffset\":98000,\"duration\":100000,\"video_id\":\"tti\"}}}");
  dismissed = cJSON_Parse("{\"ttg\":{\"at\":1767312000000,\"offset\":5000,\"vid\":\"ttg\"}}");
  serial++;
  lib_invalidate();
#define AT(id) cJSON_GetObjectItem(cJSON_GetObjectItem(lib_get(id), "state"), "timeOffset")->valuedouble
  assert(on_row("ttf") && !on_row("ttg") && !on_row("tth"));
  lib_cw_settle(); /* dismissed by an older version, and finished: both go; not seen to the end and not marked: stays */
  assert(AT("ttf") == 5000 && AT("ttg") == 0 && AT("tth") == 0 && AT("tti") == 98000);
  assert(lib_cw_remove("ttf") && AT("ttf") == 0 && !on_row("ttf"));
  assert(lib_cw_put_back("ttf", 0) && AT("ttf") == 5000 && on_row("ttf") && !on_row("ttg") && !on_row("tth"));
  /* a series, as another device gets it from the account: its next episode does not take the card's place */
  cw_series("tts", 100, time(NULL) - 86400);
  assert(on_row("tts"));
  assert(lib_cw_remove("tts"));
  cJSON_DeleteItemFromObject(dismissed, "tts");
  lib_invalidate();
  assert(!on_row("tts"));
  cw_series("ttu", -100, time(NULL) - 86400); /* (played since) */
  cJSON_AddNumberToObject(cJSON_GetObjectItem(lib_get("ttu"), "state"), "cwOff", (double)time(NULL) * 1000);
  lib_invalidate();
  assert(on_row("ttu"));
  cJSON_Delete(lib);
  cJSON_Delete(dismissed);
  lib = dismissed = NULL;
}
int main(void) {
  restart();
  long_channel();
  lib = cJSON_Parse("{\"tt0000001\":{\"_id\":\"tt0000001\",\"type\":\"series\",\"_mtime\":\"2026-01-01T00:00:00Z\","
                    "\"state\":{\"watchedEpisodes\":[\"tt0000001:1:1\",\"tt0000001:1:2\"]}}}");
  assert(lib);
  /* two aired episodes, both seen, and a third out in 2 s */
  char videos[512], when[32];
  time_t at = time(NULL) + 2;
  strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&at));
  snprintf(videos, sizeof videos,
           "{\"id\":\"tt0000001:1:1\",\"season\":1,\"episode\":1,\"released\":\"2020-01-01T00:00:00.000Z\"},"
           "{\"id\":\"tt0000001:1:2\",\"season\":1,\"episode\":2,\"released\":\"2020-01-08T00:00:00.000Z\"},"
           "{\"id\":\"tt0000001:1:3\",\"season\":1,\"episode\":3,\"released\":\"%s\"}",
           when);
  load_meta("tt0000001", videos);
  assert(caught() == 1);
  push_out(2); /* 40 other titles push its list out of memory */
  assert(caught() == 1); /* the kept answer */
  int reads = libReads;
  for (int i = 0; i < 100; i++)
    assert(caught() == 1);
  assert(libReads == reads); /* asked again, nothing moved: the library is not read */
  serial++;
  assert(caught() == 1 && libReads > reads); /* the store moved: looked at again, still the same */
  /* the title itself changed (another device marked an episode unwatched): the kept answer is no longer sure,
     and stands only until the list is read again */
  cJSON *st = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt0000001"), "state");
  cJSON_DeleteItemFromArray(cJSON_GetObjectItem(st, "watchedEpisodes"), 1);
  serial++;
  int on, upTo, begun;
  assert(lib_series_answer(lib_get("tt0000001"), &on, &upTo, &begun) == 1 && !lib_series_fresh("tt0000001"));
  load_meta("tt0000001", videos);
  assert(caught() == 0);
  push_out(102);
  /* kept again, then its next episode airs: the kept answer no longer holds */
  cJSON_AddItemToArray(cJSON_GetObjectItem(st, "watchedEpisodes"), cJSON_CreateString("tt0000001:1:2"));
  serial++;
  load_meta("tt0000001", videos);
  assert(caught() == 1);
  for (int i = 2; i < 42; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    load_meta(id, "");
  }
  assert(caught() == 1);
  while (time(NULL) <= at)
    sleep(1);
  assert(caught() == 0);
  cJSON_Delete(lib);
  lib = NULL;
  long_series();
  one_episode();
  late_network();
  long_history();
  next_kept_for();
  next_by_wetrakr();
  next_marked_only();
  next_row_stays();
  one_title();
  place_goes();
  background();
  is_it_over();
  other_account();
  upcoming(); /* (leaves an ask without its answer) */
  puts("library watched badge passed");
  return 0;
}
