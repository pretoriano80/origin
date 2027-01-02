/* One device against a made-up Nuvio server, a sync at a time: src/core/nuvio.c, nuvio_merge.c and the library of
   stremio.c over the real store, with a clock the test moves (run.sh builds with time as t_time). "The phone" is
   whatever writes to the server without this device: what it did must survive what is done here, and the reverse. */
#include "core/app.h"
#include "core/iptv.h"
#include "core/json.h"
#include "core/net.h"
#include "core/nuvio.h"
#include "core/store.h"
#include "core/stremio.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define CHECK(c)                                          \
  do {                                                    \
    if (!(c)) {                                           \
      fails++;                                            \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    }                                                     \
  } while (0)

/* ---- the clock: real seconds, plus how wrong this device's own is ---------------------------------------------- */
static long long T0 = 1800000000, wrong;
static Uint32 ticks = 1000;
time_t t_time(time_t *o) {
  time_t t = (time_t)(T0 + wrong + ticks / 1000);
  if (o)
    *o = t;
  return t;
}
Uint32 SDL_GetTicks(void) {
  return ticks;
}
static double real_ms(void) {
  return (double)(T0 + ticks / 1000) * 1000;
}
static void wait_s(int s) {
  ticks += (Uint32)s * 1000;
}

/* ---- the server: three lists, and one call it can be told to refuse --------------------------------------------- */
static cJSON *sLib, *sProg, *sWat;
static const char *refuse;
static int deletes; /* marks this device had deleted */
static int same_row(const cJSON *a, const cJSON *b) {
  return !strcmp(js_str(a, "content_id", ""), js_str(b, "content_id", "")) &&
         js_num(a, "season", -1) == js_num(b, "season", -1) && js_num(a, "episode", -1) == js_num(b, "episode", -1);
}
static void drop(cJSON *arr, const cJSON *row) {
  cJSON *e;
  cJSON_ArrayForEach(e, arr)
    if (same_row(e, row)) {
      cJSON_Delete(cJSON_DetachItemViaPointer(arr, e));
      return;
    }
}
static void put(cJSON *arr, const cJSON *row) {
  drop(arr, row);
  cJSON_AddItemToArray(arr, cJSON_Duplicate(row, 1));
}
static char *serve(const char *url, const char *body) {
  cJSON *b = cJSON_Parse(body), *e;
  char *r = NULL;
  if (strstr(url, "sync_pull_library"))
    r = cJSON_PrintUnformatted(sLib);
  else if (strstr(url, "sync_pull_watch_progress"))
    r = cJSON_PrintUnformatted(sProg);
  else if (strstr(url, "sync_pull_watched_items"))
    r = cJSON_PrintUnformatted(sWat);
  else if (strstr(url, "sync_push_library_items"))
    cJSON_ArrayForEach(e, js_arr(b, "p_items"))
      put(sLib, e);
  else if (strstr(url, "sync_delete_library_items"))
    cJSON_ArrayForEach(e, js_arr(b, "p_keys"))
      drop(sLib, e);
  else if (strstr(url, "sync_push_watch_progress"))
    cJSON_ArrayForEach(e, js_arr(b, "p_entries"))
      put(sProg, e);
  else if (strstr(url, "sync_push_watched_items"))
    cJSON_ArrayForEach(e, js_arr(b, "p_items"))
      put(sWat, e);
  else if (strstr(url, "sync_delete_watch_progress")) {
    cJSON *k, *n;
    cJSON_ArrayForEach(k, js_arr(b, "p_keys"))
      for (e = sProg->child; e; e = n) {
        n = e->next;
        if (!strcmp(js_str(e, "progress_key", ""), k->valuestring))
          cJSON_Delete(cJSON_DetachItemViaPointer(sProg, e));
      }
  } else if (strstr(url, "sync_delete_watched_items"))
    cJSON_ArrayForEach(e, js_arr(b, "p_keys")) {
      drop(sWat, e);
      deletes++;
    }
  cJSON_Delete(b);
  return r ? r : strdup("[]");
}
static struct {
  char url[256], *body;
  NetCb cb;
  void *ud;
} q[64];
static int nq;
unsigned net_post_hdr_t(const char *url, const char *body, const char *type, const char *headers, int timeoutMs,
                        NetCb cb, void *ud) {
  (void)type;
  (void)headers;
  (void)timeoutMs;
  snprintf(q[nq].url, sizeof q[nq].url, "%s", url);
  q[nq].body = strdup(body ? body : "{}");
  q[nq].cb = cb;
  q[nq].ud = ud;
  return (unsigned)++nq;
}
unsigned net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs,
                  NetCb cb, void *ud) {
  (void)method;
  (void)len;
  return net_post_hdr_t(url, body, "", headers, timeoutMs, cb, ud);
}
static void pump(void) {
  while (nq) {
    char url[256], *body = q[0].body;
    NetCb cb = q[0].cb;
    void *ud = q[0].ud;
    snprintf(url, sizeof url, "%s", q[0].url);
    memmove(q, q + 1, sizeof q[0] * (size_t)--nq);
    int no = refuse && strstr(url, refuse);
    char *r =
        no ? strdup("")
        : strstr(url, "grant_type=password")
            ? strdup(
                  "{\"access_token\":\"a\",\"refresh_token\":\"r\",\"expires_in\":99999999,\"user\":{\"id\":\"u1\"}}")
            : serve(url, body);
    if (cb)
      cb(no ? 500 : 200, (const unsigned char *)r, strlen(r), ud);
    free(r);
    free(body);
  }
}

/* ---- the rest of the app ---------------------------------------------------------------------------------------- */
int sp_local_only(void) {
  return 0;
}
void sp_forget(void) {}
int device_kids_active(void) {
  return 0;
}
int iptv_is_id(const char *id) {
  (void)id;
  return 0;
}
int iptv_allowed(const char *country) {
  (void)country;
  return 1;
}
unsigned iptv_meta_rev(void) {
  return 0;
}
cJSON *iptv_meta(const char *id) {
  (void)id;
  return NULL;
}
const char *T(const char *en) {
  return en;
}
int plat_random(void *buf, int n) {
  memset(buf, 0xab, (size_t)n);
  return 1;
}
void plat_thread_background(int s) {
  (void)s;
}
void recs_account_changed(void) {}
int player_open(void) {
  return 0;
}
cJSON *net_json(const unsigned char *b) {
  return cJSON_Parse((const char *)b);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud) {
  return net_post_hdr_t(url, json, "", "", 0, cb, ud);
}
unsigned net_get_bg_max(const char *url, int timeoutMs, size_t max, NetCb cb, void *ud) {
  (void)url;
  (void)timeoutMs;
  (void)max;
  (void)cb;
  (void)ud;
  return 0;
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  return net_get_bg_max(url, 0, 0, cb, ud);
}
unsigned net_file(const char *url, NetCb cb, void *ud) {
  return net_get_bg_max(url, 0, 0, cb, ud);
}
int anime_addon_is_local(const cJSON *a) {
  (void)a;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
int anime_map_alid(const char *imdb) {
  (void)imdb;
  return 0;
}
int app_anime_on(void) {
  return 0;
}
void app_cw_stale(void) {}
double app_now(void) {
  return ticks / 1000.0;
}
void audiolang_alias(const char *a, const char *b) {
  (void)a;
  (void)b;
}
void sync_addons_again(void) {}
void cwother_settle(void) {}

/* ---- what the tests do ------------------------------------------------------------------------------------------- */
static int ended;
static void on_end(int changed, void *ud) {
  (void)changed;
  (void)ud;
  ended = 1;
}
static void (*during)(void); /* what happens here after the lists came down and before the end of the sync */
static void sync_now(void) {
  void (*d)(void) = during;
  during = NULL;
  ended = 0;
  nv_sync_library(on_end, NULL);
  pump();
  if (d)
    d();
  for (int i = 0; i < 5000 && !ended; i++) {
    nv_tick();
    pump();
    usleep(500);
  }
  pump();
  CHECK(ended);
}
static Item title(const char *id, const char *type) {
  Item it = { 0 };
  snprintf(it.id, sizeof it.id, "%s", id);
  snprintf(it.name, sizeof it.name, "N %s", id);
  snprintf(it.type, sizeof it.type, "%s", type);
  return it;
}
static void play(const char *id, const char *vid, int min) { /* the player saves its place */
  Item it = title(id, strcmp(id, vid) ? "series" : "movie");
  lib_set_progress(id, &it, vid, min * 60000.0, 6000000, 1);
}
static void toggle(const char *id) {
  Item it = title(id, "movie");
  lib_toggle(&it);
}
static void mark_ep(const char *id, int ep, int on) { /* the viewer (or the end of an episode) marks S1E<ep> */
  static cJSON *videos;
  if (!videos)
    videos = cJSON_Parse("[{\"id\":\"tt9:1:1\",\"season\":1,\"episode\":1},{\"id\":\"tt9:1:2\",\"season\":1,"
                         "\"episode\":2},{\"id\":\"tt9:1:3\",\"season\":1,\"episode\":3}]");
  char vid[32];
  snprintf(vid, sizeof vid, "tt9:1:%d", ep);
  const char *ids[1] = { vid };
  lib_set_eps_watched(lib_get(id), videos, ids, 1, on);
}
static cJSON *row(const char *id, int ep) {
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "content_id", id);
  cJSON_AddStringToObject(r, "content_type", ep ? "series" : "movie");
  if (ep) {
    cJSON_AddNumberToObject(r, "season", 1);
    cJSON_AddNumberToObject(r, "episode", ep);
  } else {
    cJSON_AddNullToObject(r, "season");
    cJSON_AddNullToObject(r, "episode");
  }
  return r;
}
static void phone_marks(const char *id, int ep, int on) {
  cJSON *r = row(id, ep);
  cJSON_AddNumberToObject(r, "watched_at", real_ms());
  if (on)
    put(sWat, r);
  else
    drop(sWat, r);
  cJSON_Delete(r);
}
static void phone_plays(const char *id, int min) {
  cJSON *r = row(id, 0);
  cJSON_AddStringToObject(r, "video_id", id);
  cJSON_AddNumberToObject(r, "position", min * 60000.0);
  cJSON_AddNumberToObject(r, "duration", 6000000);
  cJSON_AddNumberToObject(r, "last_watched", real_ms() + 700); /* (whole seconds are all the library keeps) */
  cJSON_AddStringToObject(r, "progress_key", id);
  put(sProg, r);
  cJSON_Delete(r);
}
static void phone_saves(const char *id, int on) {
  cJSON *r = row(id, 0);
  cJSON_AddNumberToObject(r, "added_at", real_ms());
  if (on)
    put(sLib, r);
  else
    drop(sLib, r);
  cJSON_Delete(r);
}
static const cJSON *state(const char *id) {
  return js_obj(lib_get(id), "state");
}
static int marks_here(const char *id) {
  return cJSON_GetArraySize(js_arr(state(id), "nvEps"));
}
static int marks_there(void) {
  return cJSON_GetArraySize(sWat);
}
static double min_here(const char *id) {
  return js_num(state(id), "timeOffset", -1) / 60000;
}
static double min_there(void) {
  return js_num(cJSON_GetArrayItem(sProg, 0), "position", -60000) / 60000;
}
static int in_cw(const char *id) {
  ItemList l = { 0 };
  int f = 0;
  lib_cw_items(&l);
  for (int i = 0; i < l.n; i++)
    f |= !strcmp(l.items[i].id, id);
  free(l.items);
  return f;
}
static void begin(const char *what) { /* an account with nothing on it, synced long ago */
  printf("%s\n", what);
  refuse = NULL;
  wrong = 0;
  wait_s(1000000);
  cJSON_Delete(sLib);
  cJSON_Delete(sProg);
  cJSON_Delete(sWat);
  sLib = cJSON_CreateArray();
  sProg = cJSON_CreateArray();
  sWat = cJSON_CreateArray();
  store_set_node("lib", cJSON_CreateObject());
  store_set_node("cwDismissed", cJSON_CreateObject());
  lib_invalidate();
  sync_now();
  deletes = 0;
  wait_s(60);
}

/* ---- the watched marks of the account ---------------------------------------------------------------------------- */
static void saves_place(void) {
  wait_s(2);
  play("tt9", "tt9:2:1", 3);
}
static void playing_series(void) { /* S2E1 of tt9 begun here and synced, then S1E1 to S1E3 marked on the phone */
  play("tt9", "tt9:2:1", 1);
  sync_now();
  wait_s(180);
  for (int e = 1; e <= 3; e++)
    phone_marks("tt9", e, 1);
  play("tt9", "tt9:2:1", 2);
}
static void later(void) { /* the player saves again, and the next two syncs */
  for (int i = 0; i < 2; i++) {
    wait_s(180);
    play("tt9", "tt9:2:1", 5 + i);
    sync_now();
  }
}
static void t_marks_while_playing(void) {
  begin("marks made on the phone while this device plays the series");
  playing_series();
  during = saves_place;
  sync_now();
  CHECK(marks_here("tt9") == 3 && min_here("tt9") == 3); /* (and its own place stays) */
  later();
  CHECK(deletes == 0 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void ends_episode(void) {
  wait_s(2);
  mark_ep("tt9", 1, 1);
}
static void t_marks_while_marking(void) {
  begin("the same, and an episode ends here during the sync");
  playing_series();
  during = ends_episode;
  sync_now();
  later();
  CHECK(deletes == 0 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void t_marks_app_dies(void) {
  begin("the app dies after the sync, before the library reached the disk");
  playing_series();
  mark_ep("tt9", 1, 1);
  cJSON *lib = cJSON_Duplicate(lib_all(), 1);
  char last[40];
  snprintf(last, sizeof last, "%s", store_get("nvLastSync", ""));
  sync_now();
  store_set_node("lib", lib);
  store_set("nvLastSync", last);
  lib_invalidate();
  later();
  CHECK(deletes == 0 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void other_profile(void) { /* with the merge done and its lists kept, before anything reached the library */
  nv_tick();
  usleep(100000);
  nv_profile_select(2);
}
static void t_marks_profile_change(void) {
  begin("the profile changes during the sync");
  playing_series();
  mark_ep("tt9", 1, 1);
  during = other_profile;
  sync_now();
  nv_profile_select(1);
  later();
  CHECK(deletes == 0 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void t_marks_old_list(const char *dir) {
  begin("the list an older version kept names marks that never reached this library");
  playing_series();
  char p[1200];
  snprintf(p, sizeof p, "%s/acct/nv-u1-p1.keys.json", dir);
  FILE *f = fopen(p, "wb");
  CHECK(f);
  if (f) {
    fputs("{\"ids\":[],\"localIds\":[],\"w\":[\"tt9|1|1\",\"tt9|1|2\",\"tt9|1|3\"]}", f);
    fclose(f);
  }
  cJSON_DeleteItemFromObject(lib_get("tt9"), "nvAt"); /* (nor did it date the change of its own) */
  sync_now();
  later();
  CHECK(deletes == 0 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void t_unmark_here(void) {
  begin("a mark taken off here goes from the account, also when the first try is refused");
  playing_series();
  sync_now();
  wait_s(60);
  mark_ep("tt9", 2, 0);
  refuse = "sync_delete_watched";
  sync_now();
  CHECK(marks_there() == 3 && marks_here("tt9") == 2);
  refuse = NULL;
  later();
  CHECK(deletes == 1 && marks_there() == 2 && marks_here("tt9") == 2);
  CHECK(!js_obj(state("tt9"), "nvMine")->child); /* (nothing left to tell) */
  phone_marks("tt9", 2, 1); /* watched after all, on the phone */
  during = saves_place;
  sync_now();
  later();
  CHECK(deletes == 1 && marks_there() == 3 && marks_here("tt9") == 3);
}
static void t_unmark_film_here(void) {
  begin("the same for a film");
  play("tt5", "tt5", 10);
  lib_set_movie_watched(lib_get("tt5"), 1);
  sync_now();
  CHECK(marks_there() == 1);
  wait_s(60);
  lib_set_movie_watched(lib_get("tt5"), 0);
  sync_now();
  CHECK(deletes == 1 && marks_there() == 0);
  wait_s(60);
  phone_marks("tt5", 0, 1);
  sync_now();
  CHECK(lib_movie_watched(lib_get("tt5")) && marks_there() == 1);
}
static void t_unmark_phone(void) {
  begin("a mark taken off on the phone while this device plays the series");
  playing_series();
  sync_now();
  CHECK(marks_here("tt9") == 3);
  phone_marks("tt9", 2, 0);
  later();
  CHECK(marks_there() == 2 && marks_here("tt9") == 2);
  phone_marks("tt9", 3, 0); /* and during a sync the player saves in */
  during = saves_place;
  sync_now();
  later();
  CHECK(marks_there() == 1 && marks_here("tt9") == 1 && deletes == 0);
}
static void takes_off_3(void) {
  mark_ep("tt9", 3, 0);
}
static void t_unmark_during(void) {
  begin("a mark taken off here during a sync that brings others");
  playing_series();
  sync_now();
  phone_marks("tt9", 1, 0);
  during = takes_off_3;
  sync_now();
  CHECK(marks_here("tt9") == 1);
  later();
  CHECK(marks_there() == 1 && marks_here("tt9") == 1 && deletes == 1);
}
static void t_mark_refused(void) {
  begin("a mark made here that the server refused goes up at the next sync");
  play("tt9", "tt9:2:1", 1);
  mark_ep("tt9", 1, 1);
  refuse = "sync_push_watched";
  sync_now();
  refuse = NULL;
  later();
  CHECK(marks_there() == 1 && marks_here("tt9") == 1);
}

/* ---- places and Continue Watching ---------------------------------------------------------------------------------
 */
static void t_marked_elsewhere(void) {
  begin("half watched here, marked as watched elsewhere: out of Continue Watching");
  play("tt5", "tt5", 50);
  play("tt9", "tt9:1:1", 50);
  sync_now();
  CHECK(in_cw("tt5") && in_cw("tt9"));
  wait_s(3600);
  cJSON_Delete(sProg); /* (Origin deletes the place and adds the mark) */
  sProg = cJSON_CreateArray();
  phone_marks("tt5", 0, 1);
  phone_marks("tt9", 1, 1);
  sync_now();
  CHECK(!in_cw("tt5") && min_here("tt5") == 0 && min_here("tt9") == 0);
  wait_s(3600);
  sync_now();
  CHECK(!in_cw("tt5") && cJSON_GetArraySize(sProg) == 0);
}
static void t_marked_other_episode(void) {
  begin("a mark for another episode, or an older one, leaves the place");
  phone_marks("tt5", 0, 1);
  wait_s(60);
  play("tt5", "tt5", 50);
  play("tt9", "tt9:2:1", 50);
  phone_marks("tt9", 1, 1);
  sync_now();
  CHECK(min_here("tt5") == 50 && min_here("tt9") == 50);
}

/* ---- wrong clocks ---------------------------------------------------------------------------------------------------
 */
static void t_clock_behind(void) {
  begin("this device's clock is 2 hours behind: its later place wins");
  wrong = -7200;
  phone_plays("ttA", 30);
  wait_s(60);
  sync_now();
  CHECK(min_here("ttA") == 30);
  wait_s(1800);
  play("ttA", "ttA", 80);
  wait_s(10);
  sync_now();
  CHECK(min_here("ttA") == 80 && min_there() == 80);
  wait_s(60);
  phone_plays("ttA", 90); /* and the phone's, after that */
  sync_now();
  CHECK(min_here("ttA") == 90 && min_there() == 90);
}
static void t_clock_was_ahead(void) {
  begin("the clock was 2 days ahead for one sync, then put right");
  wrong = 2 * 86400;
  toggle("tt7");
  sync_now();
  wrong = 0;
  wait_s(600);
  play("tt6", "tt6", 50);
  toggle("tt7");
  wait_s(10);
  sync_now();
  CHECK(cJSON_GetArraySize(sProg) == 1 && !lib_has("tt7") && cJSON_GetArraySize(sLib) == 0);
  wait_s(60);
  phone_saves("tt7", 1); /* saved again on the phone: it is not taken off a second time */
  sync_now();
  CHECK(lib_has("tt7") && cJSON_GetArraySize(sLib) == 1);
  play("tt9", "tt9:2:1", 5);
  mark_ep("tt9", 1, 1);
  sync_now();
  CHECK(marks_there() == 1);
  wait_s(60);
  mark_ep("tt9", 1, 0);
  sync_now();
  CHECK(marks_there() == 0);
}

/* ---- My List --------------------------------------------------------------------------------------------------------
 */
static void saves_film(void) {
  wait_s(2);
  play("tt8", "tt8", 4);
}
static void t_removed_then_played(void) {
  begin("removed from My List here, then played before the sync");
  toggle("tt8");
  sync_now();
  CHECK(cJSON_GetArraySize(sLib) == 1);
  wait_s(100);
  toggle("tt8");
  wait_s(2);
  play("tt8", "tt8", 1);
  refuse = "sync_delete_library";
  sync_now();
  CHECK(!lib_has("tt8"));
  refuse = NULL;
  wait_s(200);
  sync_now();
  CHECK(!lib_has("tt8") && cJSON_GetArraySize(sLib) == 0 && min_there() == 1);
  wait_s(60);
  phone_saves("tt8", 1);
  sync_now();
  CHECK(lib_has("tt8"));
  wait_s(60);
  phone_saves("tt8", 0); /* and removed on the phone while it plays here */
  play("tt8", "tt8", 2);
  during = saves_film;
  sync_now();
  CHECK(!lib_has("tt8") && cJSON_GetArraySize(sLib) == 0);
  wait_s(60);
  sync_now();
  CHECK(!lib_has("tt8") && cJSON_GetArraySize(sLib) == 0 && min_there() == 4);
}

static void signed_in(int ok, const char *err, void *ud) {
  (void)err;
  (void)ud;
  CHECK(ok);
}
/* ---- removed from Continue Watching ------------------------------------------------------------------------------ */
static int at_nuvio(const char *key) {
  const cJSON *r;
  cJSON_ArrayForEach(r, sProg)
    if (!strcmp(js_str(r, "progress_key", ""), key))
      return 1;
  return 0;
}
static void t_cw_removed(void) {
  begin("removed from Continue Watching here: its place leaves the account, and comes back when it is put back");
  play("tt1", "tt1", 20);
  play("tt9", "tt9:1:1", 10);
  sync_now();
  wait_s(60);
  play("tt9", "tt9:1:2", 30);
  sync_now();
  CHECK(at_nuvio("tt1") && at_nuvio("tt9_s1e1") && at_nuvio("tt9_s1e2"));
  wait_s(60);
  CHECK(lib_cw_remove("tt1") && lib_cw_remove("tt9") && !in_cw("tt1") && !in_cw("tt9"));
  sync_now();
  CHECK(!cJSON_GetArraySize(sProg)); /* (the series' older episode too) */
  wait_s(60);
  sync_now();
  CHECK(!in_cw("tt1") && !in_cw("tt9") && min_here("tt1") == 0);
  CHECK(lib_cw_put_back("tt9", 0) && in_cw("tt9") && min_here("tt9") == 30);
  sync_now();
  wait_s(60);
  sync_now();
  CHECK(at_nuvio("tt9_s1e2") && !at_nuvio("tt1") && in_cw("tt9") && min_here("tt9") == 30);
}
static void t_cw_removed_elsewhere(void) {
  begin("removed on another device: it leaves here too, but not when the whole list is gone");
  play("tt1", "tt1", 20);
  play("tt2", "tt2", 20);
  play("tt9", "tt9:1:2", 30);
  sync_now();
  wait_s(60);
  cJSON *r = row("tt1", 0);
  drop(sProg, r);
  cJSON_Delete(r);
  r = row("tt9", 2);
  drop(sProg, r);
  cJSON_Delete(r);
  CHECK(cJSON_GetArraySize(sProg) == 1);
  sync_now();
  CHECK(min_here("tt1") == 0 && !in_cw("tt1") && min_here("tt9") == 0 && !in_cw("tt9") && in_cw("tt2"));
  wait_s(60);
  cJSON_Delete(sProg);
  sProg = cJSON_CreateArray();
  sync_now();
  CHECK(in_cw("tt2"));
}
static void t_cw_removed_before(void) {
  begin("removed with an older version: the place the account kept goes at the next syncs");
  play("tt1", "tt1", 20);
  play("tt2", "tt2", 20);
  sync_now();
  wait_s(60);
  char t[120];
  snprintf(t, sizeof t, "{\"tt1\":{\"at\":%.0f,\"offset\":1200000,\"vid\":\"tt1\"}}", real_ms());
  store_set_node("cwDismissed", cJSON_Parse(t));
  CHECK(!in_cw("tt1") && in_cw("tt2"));
  sync_now();
  wait_s(60);
  sync_now();
  CHECK(!at_nuvio("tt1") && at_nuvio("tt2") && !in_cw("tt1") && in_cw("tt2"));
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  setenv("SB_NV_URL", "http://nuvio.test", 1);
  store_init(argv[1]);
  sLib = cJSON_CreateArray();
  sProg = cJSON_CreateArray();
  sWat = cJSON_CreateArray();
  nv_login_email("a", "x", signed_in, NULL);
  pump();
  store_set("acctKind", "nuvio");
  store_set("nvProfile", "1");
  store_set("nvOwner", "u1");
  t_marks_while_playing();
  t_marks_while_marking();
  t_marks_app_dies();
  t_marks_profile_change();
  t_marks_old_list(argv[1]);
  t_unmark_here();
  t_unmark_film_here();
  t_unmark_phone();
  t_unmark_during();
  t_mark_refused();
  t_marked_elsewhere();
  t_marked_other_episode();
  t_clock_behind();
  t_clock_was_ahead();
  t_removed_then_played();
  t_cw_removed();
  t_cw_removed_elsewhere();
  t_cw_removed_before();
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
