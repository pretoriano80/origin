/* The library's side of WeTrakr: what the viewer changes is noted and queued, an import is not, and what WeTrakr knows
   is applied to all of a batch or to none of it. */
#define main libwatch_main
#include "../libwatch/libwatch_test.c"
#undef main
#include "core/wetrakr.h"
#include "core/wetrakr_history_resolver.h"
#include "core/json.h"

static int connected, configured, added, places, syncs, planningOut, showsOut;
static char watched[256]; /* the last change queued, as text */
static char day[48]; /* and the date it went with */
static int queued, refuse, arrivals, again;
void wetrakr_history_again(void) {
  again++;
}
void wetrakr_marks_arrived(void) {
  arrivals++;
}
int wetrakr_configured(void) {
  return configured;
}
int wetrakr_connected(void) {
  return connected;
}
void wetrakr_library_changed(void) {
  added++;
}
void wetrakr_progress_changed(void) {
  places++;
}
void wetrakr_sync_request(void) {
  syncs++;
}
int wetrakr_local_remove_planning_movie(const cJSON *ids) {
  (void)ids;
  return ++planningOut;
}
int wetrakr_local_remove_planning_show(const cJSON *ids) {
  (void)ids;
  return ++showsOut;
}
static int droppedOut;
int wetrakr_local_remove_dropped_movie(const cJSON *ids) {
  (void)ids;
  return ++droppedOut;
}
int wetrakr_local_remove_dropped_show(const cJSON *ids) {
  (void)ids;
  return ++droppedOut;
}
int wetrakr_local_watch_movie(const cJSON *ids, int on, const char *at) {
  if (refuse)
    return 0;
  queued++;
  snprintf(day, sizeof day, "%s", at ? at : "");
  snprintf(watched, sizeof watched, "%s %d %d", cJSON_GetObjectItem(ids, "imdb") ? cJSON_GetObjectItem(ids, "imdb")->valuestring : "-",
           on, at && *at);
  return 1;
}
int wetrakr_local_watch_episodes(const cJSON *ids, const cJSON *eps, int on, const char *at) {
  if (refuse)
    return 0;
  queued++;
  snprintf(day, sizeof day, "%s", at ? at : "");
  char *t = cJSON_PrintUnformatted(eps);
  snprintf(watched, sizeof watched, "%s %d %d %s", cJSON_GetObjectItem(ids, "imdb")->valuestring, on, at && *at, t);
  free(t);
  return 1;
}
int debug_logs_on(void) {
  return 0;
}
static cJSON *at(const char *id) {
  return cJSON_GetObjectItem(lib, id);
}
float app_idle(void) {
  return 10;
}
static cJSON *tracking;
const cJSON *wetrakr_tracking_list(void) {
  return tracking;
}
const char *wetrakr_tracking_status(const char *type, const cJSON *ids) {
  const cJSON *e;
  if (!tracking)
    return NULL;
  cJSON_ArrayForEach(e, tracking)
    if (!strcmp(js_str(e, "type", ""), strcmp(type, "movie") ? "show" : "movie") &&
        !strcmp(js_str(cJSON_GetObjectItem(e, "ids"), "imdb", "-"), js_str(ids, "imdb", "")))
      return js_str(e, "status", "");
  return "none";
}
static const char *scopeNow = "stremio|u1";
int wetrakr_origin_scope(char *out, size_t cap) {
  snprintf(out, cap, "%s", scopeNow);
  return 1;
}
static int import_run(int *unnamed) { /* until it ends; how many ticks later */
  int done = 0, full = 0;
  static time_t now = 2000000000;
  for (int i = 1; i < 200; i++, now++)
    if (lib_wetrakr_import_tick(now, 0, &done, unnamed, &full)) {
      assert(!full && !lib_wetrakr_import_state(NULL));
      return done;
    } else {
      lib_history_names_tick(now, 0);
      NetCb cb = pendCb; /* (no addon has the details) */
      pendCb = NULL;
      if (cb)
        cb(404, NULL, 0, pendUd);
    }
  return -1;
}
static int marked(const char *id, const char *k) {
  return cJSON_IsTrue(cJSON_GetObjectItem(at(id), k));
}
static int flushes;
int store_flush(void) {
  flushes++;
  return 1;
}
static double st(const char *id, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(at(id), "state"), k);
  return v ? v->valuedouble : 0;
}
static int pending(const char *id) {
  return cJSON_IsTrue(cJSON_GetObjectItem(at(id), "_wetrakrPlanningPending"));
}
static cJSON *own(const char *id, const char *k) {
  return cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(at(id), "state"), "wetrakrOwnership"), k);
}
static int apply(const char *json) {
  cJSON *u = cJSON_Parse(json);
  assert(u);
  int n = lib_history_apply_batch(u);
  cJSON_Delete(u);
  return n;
}
static int places_apply(const char *json) {
  cJSON *u = cJSON_Parse(json);
  assert(u);
  int n = lib_history_apply_progress_batch(u);
  cJSON_Delete(u);
  return n;
}
/* the show's second episode as WeTrakr has it: which episodes are watched then, a bit each */
static int episode_from(const cJSON *videos, const char *on, const char *plays) {
  char b[400];
  int f[2];
  snprintf(b, sizeof b,
           "[{\"_id\":\"tt0000002\",\"type\":\"series\",\"lastWatched\":\"2026-01-02T00:00:00.000Z\",\"episodes\":[{"
           "\"season\":1,\"episode\":2,\"watched\":%s,\"play_ids\":%s,\"unmappedPlays\":0}]}]",
           on, plays);
  cJSON *u = cJSON_Parse(b);
  cJSON_AddItemToObject(u->child, "videos", cJSON_Duplicate(videos, 1));
  assert(lib_history_apply_batch(u) == 1);
  cJSON_Delete(u);
  lib_ep_watched_map(at("tt0000002"), videos, f);
  return f[0] | f[1] << 1;
}
/* a copy of the title comes from the account, as its own app wrote it: without the marks WeTrakr's side keeps */
static void account_copy(const char *id, int plays, const char *bits, const char *last) {
  cJSON *was = at(id), *in;
  char b[400];
  snprintf(b, sizeof b,
           "{\"_id\":\"%s\",\"type\":\"%s\",\"name\":\"T\",\"removed\":%s,\"temp\":false,\"state\":{"
           "\"timesWatched\":%d,\"lastWatched\":\"%s\"}}",
           id, bits ? "series" : "movie", cJSON_IsTrue(cJSON_GetObjectItem(was, "removed")) ? "true" : "false", plays,
           last);
  in = cJSON_Parse(b);
  if (bits)
    cJSON_AddStringToObject(cJSON_GetObjectItem(in, "state"), "watched", bits);
  libHooks->pulled(was, in);
  if (was)
    cJSON_ReplaceItemInObject(lib, id, in);
  else
    cJSON_AddItemToObject(lib, id, in);
  lib_invalidate();
}
static int noted(const char *id) {
  return cJSON_GetObjectItem(at(id), "_wetrakrTell") != NULL;
}
/* WeTrakr's history was read again by a sync that began then: what went; -1: something is still waited for */
static int untold(void) { /* (-1 until the index of ids is ready) */
  int n;
  while ((n = lib_wetrakr_untold_log()) < 0) lib_history_resolver_tick();
  return n;
}
static int tell_run(double started) {
  static time_t clock = 2200000000;
  int before = queued;
  lib_wetrakr_tell_ready(started);
  for (int i = 0; i < 90; i++, clock++) {
    lib_wetrakr_tell_tick(clock, 0);
    lib_history_resolver_tick();
  }
  return queued - before;
}
/* saved in the account's own app */
static void account_save(const char *id, const char *type, int removed, const char *made) {
  cJSON *was = at(id), *in;
  char b[300];
  snprintf(
      b, sizeof b,
      "{\"_id\":\"%s\",\"type\":\"%s\",\"name\":\"T\",\"removed\":%s,\"temp\":false,\"_ctime\":\"%s\",\"state\":{}}",
      id, type, removed ? "true" : "false", made);
  in = cJSON_Parse(b);
  libHooks->pulled(was, in);
  if (was)
    cJSON_ReplaceItemInObject(lib, id, in);
  else
    cJSON_AddItemToObject(lib, id, in);
  lib_invalidate();
}
static void saved_test(double later) { /* (from tell_test: the account is known since 2026-01-06) */
  const char *old = "2026-01-01T00:00:00.000Z", *new = "2026-02-01T00:00:00.000Z";
  account_save("tt0000301", "movie", 0, old);
  assert(!noted("tt0000301")); /* from before: only listed */
  account_save("tt0000302", "movie", 0, new);
  account_save("tt0000303", "series", 0, new);
  assert(noted("tt0000302") && noted("tt0000303"));
  int asked = added;
  queued = 0;
  assert(!tell_run(later) && added == asked + 2 && !noted("tt0000302"));
  assert(lib_wetrakr_planning_wanted(at("tt0000302")) && lib_wetrakr_planning_wanted(at("tt0000303")));
  /* it went; taken out of Planning at WeTrakr after that, a copy that is only still saved does not bring it back */
  cJSON_DeleteItemFromObject(at("tt0000302"), "_wetrakrPlanningPending");
  account_save("tt0000302", "movie", 0, new);
  assert(!noted("tt0000302") && !tell_run(later) && !lib_wetrakr_planning_wanted(at("tt0000302")));
  /* removed there, and saved again: it does. (An old title too) */
  account_save("tt0000301", "movie", 1, old);
  assert(lib_wetrakr_taken_out(at("tt0000301")));
  account_save("tt0000301", "movie", 0, old);
  assert(noted("tt0000301"));
  account_save("tt0000301", "movie", 1, old); /* changed their mind before it went */
  assert(!tell_run(later) && !lib_wetrakr_planning_wanted(at("tt0000301")));
  /* seen at WeTrakr, which this device learns before it tells: not planned */
  account_save("tt0000304", "movie", 0, new);
  assert(apply("[{\"_id\":\"tt0000304\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"z\"],\"unmappedPlays\":0,"
               "\"lastWatched\":\"2026-01-09T00:00:00.000Z\"}]") == 1);
  assert(!tell_run(later) && !noted("tt0000304") && !lib_wetrakr_planning_wanted(at("tt0000304")));
  /* in Planning already; dropped there and not dealt with here yet */
  tracking = cJSON_Parse("[{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000305\"}},"
                         "{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000306\"}}]");
  account_save("tt0000305", "movie", 0, new);
  account_save("tt0000306", "movie", 0, new);
  assert(!tell_run(later) && !lib_wetrakr_planning_wanted(at("tt0000305")) &&
         !lib_wetrakr_planning_wanted(at("tt0000306")));
  cJSON_Delete(tracking);
  tracking = NULL;
  /* saved and watched there: the play goes, Planning does not */
  account_save("tt0000307", "movie", 0, new);
  account_copy("tt0000307", 1, NULL, "2026-02-02T00:00:00.000Z");
  assert(tell_run(later) == 1 && !lib_wetrakr_planning_wanted(at("tt0000307")) && !noted("tt0000307"));
  connected = 0;
  account_save("tt0000308", "movie", 0, new);
  assert(!noted("tt0000308"));
  connected = 1;
}
static void film_plays(const char *id, const char *plays, int n) { /* what WeTrakr has of a film, read again */
  char b[400];
  snprintf(b, sizeof b,
           "[{\"_id\":\"%s\",\"type\":\"movie\",\"timesWatched\":%d,\"play_ids\":[%s],\"unmappedPlays\":0,\"lastWatched\":\"%s\"}]",
           id, n, plays, n ? "2026-01-09T00:00:00.000Z" : "");
  assert(apply(b) == 1);
}
static void film_begin(const char *id, const char *plays, int n) { /* watched, by the account and WeTrakr alike */
  account_copy(id, 1, NULL, "2026-01-01T00:00:00.000Z");
  film_plays(id, plays, n);
  assert(st(id, "timesWatched") == n && !noted(id));
}
static void twin_begin(const char *hidden, const char *id, const char *plays) {
  char key[64];
  if (!aliases) aliases = cJSON_CreateObject();
  snprintf(key, sizeof key, "movie_%s", id);
  cJSON_AddStringToObject(aliases, key, hidden);
  account_copy(hidden, 1, NULL, "2026-01-01T00:00:00.000Z");
  cJSON_ReplaceItemInObject(at(hidden), "removed", cJSON_CreateTrue());
  cJSON_DeleteItemFromObject(at(hidden), "_wetrakrTell");
  film_begin(id, plays, 1);
  lib_forget_kept();
  lib_invalidate();
}
/* marked not watched in the account's own app (from tell_test) */
static void undone_test(double later) {
  const char *day9 = "2026-01-09T00:00:00.000Z";
  film_begin("tt0000401", "\"u1\"", 1);
  account_copy("tt0000401", 0, NULL, day9);
  assert(noted("tt0000401"));
  film_plays("tt0000401", "\"u1\"", 1); /* the history is read before WeTrakr is told: it does not come back */
  assert(!st("tt0000401", "timesWatched"));
  queued = again = 0;
  assert(tell_run(later) == 1 && !strcmp(watched, "tt0000401 0 0") && !again && !noted("tt0000401"));
  assert(cJSON_GetObjectItem(takenBack, "u1"));
  film_plays("tt0000401", "\"u1\"", 1); /* nor while that waits to be sent */
  assert(!st("tt0000401", "timesWatched"));
  film_plays("tt0000401", "", 0);
  assert(!st("tt0000401", "timesWatched") && tell_run(later) == 0);
  film_plays("tt0000401", "\"u2\"", 1); /* watched later on: that counts */
  assert(st("tt0000401", "timesWatched") == 1);

  /* the other account: its own mark and WeTrakr's play were there from the start. Taken back from here, it goes; by
     someone else, the mark is kept, as ever */
  film_begin("tt0000402", "\"v1\"", 1);
  film_begin("tt0000403", "\"v2\"", 1);
  cJSON *b = cJSON_Duplicate(takenBack, 1);
  cJSON_AddNumberToObject(b, "v1", 5);
  store_set_node("wetrakrTakenBack", b);
  film_plays("tt0000402", "", 0);
  film_plays("tt0000403", "", 0);
  assert(!st("tt0000402", "timesWatched") && st("tt0000403", "timesWatched") == 1);

  /* a newer play came to WeTrakr meanwhile: nothing is taken back, and it is watched */
  film_begin("tt0000404", "\"w1\"", 1);
  account_copy("tt0000404", 0, NULL, day9);
  film_plays("tt0000404", "\"w1\",\"w2\"", 2);
  queued = again = 0;
  assert(!tell_run(later) && !queued && again == 1);
  film_plays("tt0000404", "\"w1\",\"w2\"", 2);
  assert(st("tt0000404", "timesWatched") == 2);
  /* two plays: the last is taken back, the older one keeps it watched (as when it is unmarked here) */
  film_begin("tt0000405", "\"x1\",\"x2\"", 2);
  account_copy("tt0000405", 0, NULL, day9);
  again = 0;
  assert(tell_run(later) == 1 && again == 1 && !cJSON_GetObjectItem(takenBack, "x1"));
  film_plays("tt0000405", "\"x1\"", 1);
  assert(st("tt0000405", "timesWatched") == 1);
  /* an older copy of it written over the title, and one WeTrakr has no play of */
  film_begin("tt0000406", "\"y1\"", 1);
  account_copy("tt0000406", 0, NULL, "2026-01-02T00:00:00.000Z");
  assert(!noted("tt0000406"));
  account_copy("tt0000407", 1, NULL, "2026-01-01T00:00:00.000Z");
  account_copy("tt0000407", 0, NULL, "2026-01-01T00:00:00.000Z");
  queued = 0;
  assert(!tell_run(later) && !queued && !noted("tt0000407"));
  /* could not be queued: another day */
  film_begin("tt0000408", "\"z1\"", 1);
  account_copy("tt0000408", 0, NULL, day9);
  refuse = 1;
  assert(!tell_run(later) && noted("tt0000408"));
  refuse = 0;
  assert(tell_run(later) == 1 && !noted("tt0000408"));
  /* six at once: none, and WeTrakr's plays mark them again */
  for (int i = 0; i < 6; i++) {
    char id[24], p[24];
    snprintf(id, sizeof id, "tt000042%d", i);
    snprintf(p, sizeof p, "\"q%d\"", i);
    film_begin(id, p, 1);
    account_copy(id, 0, NULL, day9);
    film_plays(id, p, 1);
  }
  queued = again = 0;
  assert(!tell_run(later) && !queued && again == 6);
  for (int i = 0; i < 6; i++) {
    char id[24], p[24];
    snprintf(id, sizeof id, "tt000042%d", i);
    snprintf(p, sizeof p, "\"q%d\"", i);
    assert(!noted(id));
    film_plays(id, p, 1);
    assert(st(id, "timesWatched") == 1);
  }
  /* what is left of too many, for another round, is not taken for a few */
  for (int i = 0; i < 6; i++) {
    char id[24], p[24];
    snprintf(id, sizeof id, "tt000043%d", i);
    snprintf(p, sizeof p, "\"r%d\"", i);
    film_begin(id, p, 1);
    account_copy(id, 0, NULL, day9);
  }
  lib_wetrakr_tell_ready(later);
  for (time_t c = 2300000000; noted("tt0000430"); c++) {
    lib_wetrakr_tell_tick(c, 0);
    lib_history_resolver_tick();
  }
  assert(noted("tt0000435") && !tell_run(later) && !queued && !noted("tt0000435"));

  /* a film under two ids, one of them out of My List: WeTrakr's play is with the other. Unmarked in the account under
     the first: both go */
  twin_begin("tt0000440", "tmdb:440", "\"t1\"");
  account_copy("tt0000440", 0, NULL, "2026-01-01T00:00:00.000Z");
  assert(noted("tt0000440"));
  queued = 0;
  tell_run(later);
  assert(queued == 1 && !st("tmdb:440", "timesWatched") && cJSON_GetObjectItem(takenBack, "t1"));
  /* in the other account: its play is gone, and the mark under its second id goes with it, untold */
  twin_begin("tt0000441", "tmdb:441", "\"t2\"");
  assert(st("tt0000441", "timesWatched") == 1);
  b = cJSON_Duplicate(takenBack, 1);
  cJSON_AddNumberToObject(b, "t2", 5);
  store_set_node("wetrakrTakenBack", b);
  film_plays("tmdb:441", "", 0);
  queued = 0;
  tell_run(later);
  assert(!st("tmdb:441", "timesWatched") && !st("tt0000441", "timesWatched") && !queued);

  /* unmarked here: the play is remembered for the other account; marked again, it is forgotten */
  film_begin("tt0000409", "\"k1\"", 1);
  lib_set_movie_watched(at("tt0000409"), 0);
  assert(cJSON_GetObjectItem(takenBack, "k1"));
  lib_set_movie_watched(at("tt0000409"), 1);
  assert(!cJSON_GetObjectItem(takenBack, "k1"));

  /* a series of a Stremio account */
  const cJSON *videos = cJSON_GetObjectItem(sb_meta_cached("series", "tt0000210"), "videos");
  int f3[5] = { 1, 1, 1 }, f1[5] = { 1 };
  char *three = sb_watched_bits(videos, f3), *one = sb_watched_bits(videos, f1), text[900];
  cJSON *u = cJSON_Parse("[{\"_id\":\"tt0000210\",\"type\":\"series\",\"lastWatched\":\"\",\"episodes\":["
                         "{\"season\":1,\"episode\":2,\"watched\":true,\"play_ids\":[\"e2\"],\"unmappedPlays\":0},"
                         "{\"season\":1,\"episode\":3,\"watched\":true,\"play_ids\":[\"e3\"],\"unmappedPlays\":0}]}]");
  cJSON_AddItemToObject(u->child, "videos", cJSON_Duplicate(videos, 1));
  account_copy("tt0000210", 0, three, day9);
  assert(tell_run(later) >= 0 && lib_history_apply_batch(u) == 1);
  cJSON_DeleteItemFromObject(at("tt0000210"), "_wetrakrTell");
  account_copy("tt0000210", 0, one, cJSON_GetObjectItem(cJSON_GetObjectItem(at("tt0000210"), "state"), "lastWatched")->valuestring);
  assert(noted("tt0000210") && lib_history_apply_batch(u) == 1);
  assert(sb_watched_bits_count(cJSON_GetObjectItem(cJSON_GetObjectItem(at("tt0000210"), "state"), "watched")->valuestring) == 1);
  assert(tell_run(later) == 1 && !noted("tt0000210"));
  snprintf(text, sizeof text, "tt0000210 0 0 [{\"season\":1,\"episode\":2},{\"season\":1,\"episode\":3}]");
  assert(!strcmp(watched, text) && cJSON_GetObjectItem(takenBack, "e2") && cJSON_GetObjectItem(takenBack, "e3"));
  cJSON_Delete(u);
  free(three);
  free(one);
}
static void taken_test(double later) { /* taken out of My List in the account's own app */
  tracking = cJSON_Parse("[{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000501\"}},"
                         "{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000502\"}}]");
  const char *old = "2026-01-01T00:00:00.000Z";
  account_save("tt0000501", "movie", 0, old);
  account_save("tt0000502", "movie", 0, old);
  account_save("tt0000503", "movie", 0, old);
  account_save("tt0000501", "movie", 1, old);
  account_save("tt0000503", "movie", 1, old); /* not in Planning */
  assert(lib_wetrakr_taken_out(at("tt0000501")) && !lib_wetrakr_taken_out(at("tt0000502")));
  int out = planningOut;
  tell_run(later);
  assert(planningOut == out + 1 && !noted("tt0000501") && !noted("tt0000503"));
  account_save("tt0000502", "movie", 1, old);
  account_save("tt0000502", "movie", 0, old); /* and back: not taken out, and there already */
  tell_run(later);
  assert(planningOut == out + 1 && !noted("tt0000502"));
  cJSON_Delete(tracking);
  tracking = NULL;
}
/* taken out of My List in one account: out of the other's (from tell_test) */
static void other_test(double later) {
  const char *old = "2026-01-01T00:00:00.000Z";
  char id[16];
  cJSON *mine = lib, *other = cJSON_CreateObject();
  cJSON_Delete(takenOut);
  takenOut = NULL;
  for (int i = 0; i < 6; i++) { /* the same six films and a series saved in both */
    snprintf(id, sizeof id, "tt000060%d", i);
    account_save(id, "movie", 0, old);
    lib = other;
    account_save(id, "movie", 0, old);
    lib = mine;
    lib_invalidate();
  }
  lib = other;
  cJSON *begun = cJSON_GetObjectItem(at("tt0000602"), "state");
  cJSON_AddNumberToObject(begun, "timeOffset", 600000); /* begun on the other one */
  lib = mine;
  /* one in the account's own app, the others here; one of those is saved again */
  tracking = cJSON_Parse("[{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000600\"}},"
                         "{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000604\"}}]");
  account_save("tt0000600", "movie", 1, old);
  tell_run(later);
  for (int i = 1; i < 5; i++) {
    Item it = { .type = "movie", .name = "T" };
    snprintf(it.id, 16, "tt000060%d", i % 10);
    lib_toggle(&it);
    assert(!lib_has(it.id));
    if (i == 3)
      assert(lib_toggle(&it) && lib_has(it.id));
  }
  assert(cJSON_GetArraySize(takenOut) == 4);
  assert(!lib_wetrakr_removed_apply()); /* the account it was done in */
  lib = other;
  lib_forget_kept();
  lib_invalidate();
  scopeNow = "nuvio|tell";
  /* WeTrakr still has 600 and 604 in Planning: they wait, or the import would bring them back */
  assert(lib_wetrakr_removed_apply() == 1);
  assert(lib_has("tt0000600") && !lib_has("tt0000601") && lib_has("tt0000602") && lib_has("tt0000603") &&
         lib_has("tt0000605"));
  cJSON_DeleteItemFromArray(tracking, 0);
  assert(lib_wetrakr_removed_apply() == 1 && !lib_has("tt0000600") && lib_has("tt0000604"));
  assert(!lib_wetrakr_removed_apply());
  /* saved again here: it stays */
  Item it = { .id = "tt0000601", .type = "movie", .name = "T" };
  assert(lib_toggle(&it) && !lib_wetrakr_removed_apply() && lib_has("tt0000601"));
  /* still in Planning a day later: planned again, so it is not taken out, then or later */
  cJSON *e = cJSON_GetObjectItem(takenOut, "movie tt0000604");
  cJSON_ReplaceItemInObject(e, "at", cJSON_CreateNumber(((double)time(NULL) - 2 * 86400) * 1000));
  assert(!lib_wetrakr_removed_apply() && !cJSON_GetObjectItem(takenOut, "movie tt0000604"));
  cJSON_DeleteItemFromArray(tracking, 0);
  assert(!lib_wetrakr_removed_apply() && lib_has("tt0000604"));
  scopeNow = "stremio|tell";
  cJSON_Delete(tracking);
  tracking = NULL;
  cJSON_Delete(other);
  lib = mine;
  lib_forget_kept();
  lib_invalidate();
}
static void tell_test(void) {
  const double later = ((double)time(NULL) + 100) * 1000;
  cJSON *rest = lib;
  lib = cJSON_CreateObject();
  sb_account_moved();
  syncs--;
  scopeNow = "stremio|tell";
  connected = 1;
  queued = arrivals = 0;
  /* an account seen for the first time: what was watched before that is not sent */
  account_copy("tt0000201", 1, NULL, "2026-01-05T10:00:00.000Z");
  assert(!noted("tt0000201") && !arrivals && !tellSince);
  assert(!untold());
  assert(tell_run(1767700000000.0) == 0 && cJSON_GetArraySize(tellSince) == 1); /* 2026-01-06 */
  assert(untold() == 1); /* (told in the log) */
  /* since then: a film never here, one watched again; with the day it was watched, and once */
  account_copy("tt0000202", 1, NULL, "2026-01-07T10:20:30.500Z");
  assert(noted("tt0000202") && arrivals == 1);
  assert(tell_run(1000) == 0 && noted("tt0000202")); /* WeTrakr's history is from before it came */
  refuse = 1;
  assert(tell_run(later) == 0 && noted("tt0000202"));
  refuse = 0;
  assert(tell_run(later) == 1 && !strcmp(watched, "tt0000202 1 1") && !strcmp(day, "2026-01-07T10:20:30.500Z"));
  assert(!noted("tt0000202") && own("tt0000202", "movie") && tell_run(later) == 0);
  const char *f2 = "[{\"_id\":\"tt0000202\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"a\"],"
                   "\"unmappedPlays\":0,\"lastWatched\":\"2026-01-07T10:20:30.500Z\"}]";
  assert(apply(f2) == 1 && st("tt0000202", "timesWatched") == 1); /* its own play come back is not a second one */
  account_copy("tt0000202", 1, NULL, "2026-01-07T10:20:30.500Z"); /* only another place, say */
  assert(!noted("tt0000202") && cJSON_GetArraySize(cJSON_GetObjectItem(own("tt0000202", "movie"), "play_ids")) == 1);
  account_copy("tt0000202", 2, NULL, "2026-01-08T00:00:00.000Z");
  assert(noted("tt0000202") && tell_run(later) == 1 && !strcmp(day, "2026-01-08T00:00:00.000Z"));
  assert(st("tt0000202", "timesWatched") == 2);
  /* the other device told WeTrakr itself: nothing is sent twice */
  account_copy("tt0000203", 0, NULL, "");
  account_copy("tt0000203", 1, NULL, "2026-01-09T00:00:00.000Z");
  assert(noted("tt0000203"));
  assert(apply("[{\"_id\":\"tt0000203\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"b\"],\"unmappedPlays\":0,"
               "\"lastWatched\":\"2026-01-09T00:00:00.000Z\"}]") == 1);
  assert(st("tt0000203", "timesWatched") == 1 && tell_run(later) == 0 && !noted("tt0000203"));
  /* its play is taken back at WeTrakr: the old mark an account still has does not bring it back there. Watched after
     that, it goes */
  account_copy("tt0000205", 0, NULL, "");
  assert(apply("[{\"_id\":\"tt0000205\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"d\"],\"unmappedPlays\":0,"
               "\"lastWatched\":\"2026-01-09T00:00:00.000Z\"}]") == 1 &&
         st("tt0000205", "timesWatched") == 1);
  assert(apply("[{\"_id\":\"tt0000205\",\"type\":\"movie\",\"timesWatched\":0,\"play_ids\":[],\"unmappedPlays\":0,"
               "\"lastWatched\":\"\"}]") == 1);
  assert(cJSON_GetObjectItem(own("tt0000205", "movie"), "gone"));
  assert(!st("tt0000205", "timesWatched"));
  account_copy("tt0000205", 1, NULL, "2026-01-09T00:00:00.000Z");
  assert(tell_run(later) == 0 && !noted("tt0000205"));
  lib_set_movie_watched(at("tt0000205"), 0); /* the same for one marked not watched here */
  queued = 0;
  account_copy("tt0000205", 1, NULL, "2026-01-08T00:00:00.000Z");
  assert(noted("tt0000205"));
  assert(tell_run(later) == 0);
  lib_set_movie_watched(at("tt0000205"), 0);
  queued = 0;
  account_copy("tt0000205", 1, NULL, "2098-01-08T00:00:00.000Z"); /* (a clock ahead: now) */
  assert(tell_run(later) == 1 && strncmp(day, "2098", 4) < 0);
  /* not connected: nothing is noted */
  connected = 0;
  account_copy("tt0000204", 1, NULL, "2026-01-09T00:00:00.000Z");
  assert(!noted("tt0000204"));
  connected = 1;
  saved_test(later);
  /* what goes to the account has no note */
  cJSON *copy = cJSON_Parse("{\"_wetrakrTell\":{}}");
  libHooks->sending(copy);
  assert(!cJSON_GetArraySize(copy));
  cJSON_Delete(copy);

  /* a series: only the episodes marked since, but for the one WeTrakr has and the one taken back there */
  const char *vtext = "[{\"id\":\"tt0000210:1:1\",\"season\":1,\"episode\":1},{\"id\":\"tt0000210:1:2\",\"season\":1,"
                      "\"episode\":2},{\"id\":\"tt0000210:1:3\",\"season\":1,\"episode\":3},{\"id\":\"tt0000210:1:4\","
                      "\"season\":1,\"episode\":4},{\"id\":\"tt0000210:1:5\",\"season\":1,\"episode\":5}]";
  cJSON *videos = cJSON_Parse(vtext);
  int f1[5] = { 1 }, all[5] = { 1, 1, 1, 1, 1 };
  char *one = sb_watched_bits(videos, f1), *five = sb_watched_bits(videos, all);
  assert(sb_watched_bits_count(one) == 1 && sb_watched_bits_count(five) == 5 && !sb_watched_bits_count("") &&
         sb_watched_bits_any(one));
  cJSON_AddItemToObject(
      lib, "tt0000210",
      cJSON_Parse(
          "{\"_id\":\"tt0000210\",\"type\":\"series\",\"name\":\"S\","
          "\"removed\":false,\"temp\":false,\"state\":{\"lastWatched\":\"2026-01-01T00:00:00.000Z\",\"wetrakrOwnership\":{"
          "\"episode:1:3\":{\"play_ids\":[],\"unmapped\":0,\"local_base\":0,\"known\":true,\"episode\":true,"
          "\"local_watched\":false,\"suppress_remote\":false,\"gone\":5}}}}"));
  cJSON_AddStringToObject(cJSON_GetObjectItem(at("tt0000210"), "state"), "watched", one);
  lib_invalidate();
  account_copy("tt0000210", 1, one, "2026-01-10T00:00:00.000Z");
  assert(!noted("tt0000210"));
  account_copy("tt0000210", 1, five, "2026-01-10T00:00:00.000Z");
  assert(noted("tt0000210") && own("tt0000210", "episode:1:3")); /* (whose plays they are is not lost) */
  cJSON *e2 = cJSON_Parse(
      "[{\"_id\":\"tt0000210\",\"type\":\"series\",\"lastWatched\":\"2026-01-10T00:00:00.000Z\","
      "\"episodes\":[{\"season\":1,\"episode\":2,\"watched\":true,\"play_ids\":[\"c\"],\"unmappedPlays\":0}]}]");
  cJSON_AddItemToObject(e2->child, "videos", cJSON_Duplicate(videos, 1));
  assert(lib_history_apply_batch(e2) == 1);
  cJSON_Delete(e2);
  queued = 0;
  pendCb = NULL;
  assert(tell_run(later) == 0 && noted("tt0000210")); /* its episodes could not be had: another day */
  assert(pendCb);
  char body[900];
  snprintf(body, sizeof body, "{\"meta\":{\"id\":\"tt0000210\",\"type\":\"series\",\"name\":\"S\",\"videos\":%s}}",
           vtext);
  NetCb cb = pendCb;
  pendCb = NULL;
  cb(200, (const unsigned char *)body, strlen(body), pendUd);
  assert(sb_meta_cached("series", "tt0000210"));
  assert(tell_run(later) == 1 && !noted("tt0000210"));
  assert(!strcmp(watched, "tt0000210 1 1 [{\"season\":1,\"episode\":4},{\"season\":1,\"episode\":5}]") &&
         !strcmp(day, "2026-01-10T00:00:00.000Z"));
  free(one);
  free(five);
  cJSON_Delete(videos);

  undone_test(later);
  taken_test(later);
  other_test(later);

  /* Nuvio's note (nuvio_merge.c): each episode with its own day; one unmarked since is left out */
  acctKind = "nuvio";
  cJSON_AddItemToObject(
      lib, "tt0000211",
      cJSON_Parse(
          "{\"_id\":\"tt0000211\",\"type\":\"series\",\"name\":\"S\","
          "\"removed\":false,\"temp\":false,\"_wetrakrTell\":{\"at\":5,\"eps\":{\"1:1\":1700000000000,\"1:2\":1700000100000,"
          "\"1:3\":1700000000000,\"1:4\":1700000000000}},\"state\":{\"nvEps\":[\"1:1\",\"1:2\",\"1:3\"]}}"));
  lib_invalidate();
  queued = 0;
  assert(tell_run(later) == 2 && !noted("tt0000211") && !strcmp(day, "2023-11-14T22:15:00.000Z"));
  assert(own("tt0000211", "episode:1:1") && own("tt0000211", "episode:1:3") && !own("tt0000211", "episode:1:4"));
  cJSON_AddItemToObject(lib, "tt0000212", cJSON_Parse("{\"_id\":\"tt0000212\",\"type\":\"series\",\"name\":\"S\","
      "\"removed\":false,\"temp\":false,\"_wetrakrTell\":{\"at\":5,\"undo\":{\"episode:1:1\":[\"n1\"],\"episode:1:2\":[\"n2\"]}},"
      "\"state\":{\"nvEps\":[\"1:2\"],\"wetrakrOwnership\":{"
      "\"episode:1:1\":{\"play_ids\":[\"n1\"],\"unmapped\":0,\"local_base\":0,\"known\":true,\"episode\":true,\"local_watched\":false,\"suppress_remote\":false},"
      "\"episode:1:2\":{\"play_ids\":[\"n2\"],\"unmapped\":0,\"local_base\":0,\"known\":true,\"episode\":true,\"local_watched\":false,\"suppress_remote\":false}}}}"));
  lib_invalidate();
  assert(tell_run(later) == 1 && !strcmp(watched, "tt0000212 0 0 [{\"season\":1,\"episode\":1}]"));
  acctKind = NULL;
  cJSON_Delete(lib);
  lib = rest;
  scopeNow = "stremio|u1";
  sb_account_moved();
  syncs--;
}
int main(void) {
  Item film = { .id = "tt0000001", .type = "movie", .name = "Film" };
  Item show = { .id = "tt0000002", .type = "series", .name = "Show" };
  Item other = { .id = "tt0000003", .type = "movie", .name = "Other" };
  lib = cJSON_CreateObject();
  dismissed = cJSON_CreateObject();
  aliases = cJSON_CreateObject();

  /* right after a start, before anything moved the library's version, the index is made all the same */
  char first[64] = "";
  cJSON *fids = cJSON_Parse("{\"imdb\":\"tt0000001\"}");
  assert(lib_identity_version() == 0 && sb_account_generation() == 0);
  assert(lib_history_resolve_id("movie", fids, first, sizeof first) == WETRAKR_RESOLVE_PENDING);
  lib_history_resolver_tick();
  assert(lib_history_resolve_id("movie", fids, first, sizeof first) == WETRAKR_RESOLVE_MISSING);
  cJSON_Delete(fids);
  lib_invalidate();

  /* a build without WeTrakr: nothing is noted */
  wetrakr_lib_init();
  assert(!libHooks);
  lib_toggle(&other);
  assert(at("tt0000003") && !pending("tt0000003") && !added);

  configured = 1;
  wetrakr_lib_init();
  assert(libHooks);

  /* the viewer's own addition waits for Planning; one that came from WeTrakr does not */
  lib_toggle(&film);
  assert(pending("tt0000001") && lib_wetrakr_planning_wanted(at("tt0000001")) && added == 1);
  lib_add(&show);
  assert(at("tt0000002") && !pending("tt0000002") && added == 1);

  /* confirmed by WeTrakr: a batch with one unknown title changes nothing */
  cJSON *e = cJSON_Parse("[{\"id\":\"tt0000001\",\"type\":\"movie\"},{\"id\":\"tt0000009\",\"type\":\"movie\"}]");
  assert(!lib_wetrakr_planning_pending_clear(e) && pending("tt0000001"));
  cJSON_DeleteItemFromArray(e, 1);
  assert(lib_wetrakr_planning_pending_clear(e) == 1 && !pending("tt0000001"));
  cJSON_Delete(e);

  /* a film watched, twice, then taken back: connected, only the last play goes */
  connected = 1;
  lib_set_movie_watched(at("tt0000001"), 1);
  assert(!strcmp(watched, "tt0000001 1 1") && !pending("tt0000001") && own("tt0000001", "movie"));
  assert(st("tt0000001", "timesWatched") == 1);
  assert(apply("[{\"_id\":\"tt0000001\",\"type\":\"movie\",\"timesWatched\":2,\"play_ids\":[\"11\",\"12\"],"
               "\"unmappedPlays\":0,\"lastWatched\":\"2026-01-02T00:00:00.000Z\",\"status\":\"watched\"}]") == 1);
  double plays = st("tt0000001", "timesWatched");
  assert(plays >= 2);
  assert(!strcmp(lib_history_get_tracking_status("tt0000001"), "watched"));
  assert(!flushes); /* a TV's flash can hold the picture for seconds: nothing here waits for it */
  /* the same again is not counted again */
  assert(apply("[{\"_id\":\"tt0000001\",\"type\":\"movie\",\"timesWatched\":2,\"play_ids\":[\"11\",\"12\"],"
               "\"unmappedPlays\":0,\"lastWatched\":\"2026-01-02T00:00:00.000Z\"}]") == 1);
  assert(st("tt0000001", "timesWatched") == plays);
  lib_set_movie_watched(at("tt0000001"), 0);
  assert(!strcmp(watched, "tt0000001 0 0") && st("tt0000001", "timesWatched") == plays - 1);
  connected = 0;
  lib_set_movie_watched(at("tt0000001"), 0); /* not connected: all of them, as the app always did */
  assert(st("tt0000001", "timesWatched") == 0 && pending("tt0000001"));

  /* a batch with a title that is not in the library: none of it */
  assert(apply("[{\"_id\":\"tt0000001\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"13\"],"
               "\"unmappedPlays\":0,\"lastWatched\":\"\"},{\"_id\":\"tt0000009\",\"type\":\"movie\","
               "\"timesWatched\":1,\"play_ids\":[\"14\"],\"unmappedPlays\":0,\"lastWatched\":\"\"}]") == LIB_HISTORY_REFUSED);
  assert(st("tt0000001", "timesWatched") == 0);

  /* episodes: only those that changed are queued. A show with one seen is never sent to Planning, which would take it
     out of WeTrakr's Watching or Waiting; with every one taken back it is planned again */
  connected = 1;
  cJSON *videos = cJSON_Parse("[{\"id\":\"tt0000002:1:1\",\"season\":1,\"episode\":1},"
                              "{\"id\":\"tt0000002:1:2\",\"season\":1,\"episode\":2}]");
  const char *both[] = { "tt0000002:1:1", "tt0000002:1:2" };
  lib_set_eps_watched(at("tt0000002"), videos, both, 1, 1);
  assert(!strcmp(watched, "tt0000002 1 1 [{\"season\":1,\"episode\":1}]") && !pending("tt0000002"));
  cJSON_AddTrueToObject(at("tt0000002"), "_wetrakrPlanningPending"); /* a mark an older build left, or saved since */
  assert(!lib_wetrakr_planning_wanted(at("tt0000002")));
  lib_set_eps_watched(at("tt0000002"), videos, both, 2, 1);
  assert(!strcmp(watched, "tt0000002 1 1 [{\"season\":1,\"episode\":2}]") && !pending("tt0000002"));
  lib_set_eps_watched(at("tt0000002"), videos, both + 1, 1, 0);
  assert(!strcmp(watched, "tt0000002 0 0 [{\"season\":1,\"episode\":2}]") && !pending("tt0000002"));
  cJSON *mine = cJSON_Duplicate(at("tt0000002"), 1);
  lib_set_eps_watched(at("tt0000002"), videos, both, 1, 0);
  assert(pending("tt0000002") && lib_wetrakr_planning_wanted(at("tt0000002")));
  cJSON_ReplaceItemInObject(lib, "tt0000002", mine);
  assert(own("tt0000002", "episode:1:1") && own("tt0000002", "episode:1:2"));
  /* just marked not watched: the play WeTrakr still has does not bring the mark back until it is gone there too */
  assert(episode_from(videos, "true", "[\"21\"]") == 1);
  assert(episode_from(videos, "false", "[]") == 1);
  assert(episode_from(videos, "true", "[\"22\"]") == 3);
  /* an episode the addon does not list keeps nothing back */
  const char *extra = "[{\"_id\":\"tt0000002\",\"type\":\"series\",\"lastWatched\":\"2026-01-03T00:00:00.000Z\","
                      "\"episodes\":[{\"season\":9,\"episode\":9,\"watched\":true,\"play_ids\":[\"31\"],\"unmappedPlays\":0}]}]";
  cJSON *eu = cJSON_Parse(extra);
  cJSON_AddItemToObject(eu->child, "videos", cJSON_Duplicate(videos, 1));
  assert(lib_history_apply_batch(eu) == 1);
  cJSON_Delete(eu);

  /* places: a newer one is taken, an older one is not */
  assert(places_apply("[{\"_id\":\"tt0000003\",\"type\":\"movie\",\"video_id\":\"tt0000003\",\"position_ms\":600000,"
                      "\"duration_ms\":6000000,\"lastWatched\":\"2099-01-01T00:00:00.000Z\"}]") == 1);
  assert(st("tt0000003", "timeOffset") == 600000);
  assert(places_apply("[{\"_id\":\"tt0000003\",\"type\":\"movie\",\"video_id\":\"tt0000003\",\"position_ms\":900000,"
                      "\"duration_ms\":6000000,\"lastWatched\":\"2020-01-01T00:00:00.000Z\"}]") == 0);
  assert(st("tt0000003", "timeOffset") == 600000);

  /* half watched here and finished on the other account: the place goes with the mark, on Nuvio for its next sync too.
     A place later than the play, or in another episode, stays */
  for (int on = 0; on < 2; on++) {
    static const struct { const char *vid, *here, *play; int ep, left; } P[] = {
      { "tt0000060:1:2", "2026-01-01T00:00:00.000Z", "2026-01-02T00:00:00.000Z", 2, 0 },
      { "tt0000060:1:2", "2026-01-02T00:00:00.000Z", "2026-01-02T00:00:00.000Z", 2, 0 }, /* (an older build took the date) */
      { "tmdb:60:1:2", "2026-01-01T00:00:00.000Z", "2026-01-02T00:00:00.000Z", 2, 0 },
      { "tt0000060:1:2", "2026-01-03T00:00:00.000Z", "2026-01-02T00:00:00.000Z", 2, 600000 },
      { "tt0000060:1:1", "2026-01-01T00:00:00.000Z", "2026-01-02T00:00:00.000Z", 2, 600000 },
    };
    acctKind = on ? "nuvio" : NULL;
    for (size_t i = 0; i < sizeof P / sizeof *P; i++)
      for (int again = 0; again < 2; again++) { /* (again: the mark is here already, only the place is left) */
        char b[700];
        if (!again) {
          snprintf(b, sizeof b,
                   "{\"_id\":\"tt0000060\",\"type\":\"series\",\"name\":\"P\",\"removed\":false,\"temp\":false,\"_mtime\":"
                   "\"2026-01-01T00:00:00.000Z\",\"_ctime\":\"2025-01-01T00:00:00.000Z\",\"state\":{\"timeOffset\":600000,"
                   "\"duration\":1200000,\"video_id\":\"%s\",\"lastWatched\":\"%s\"}}",
                   P[i].vid, P[i].here);
          cJSON_DeleteItemFromObject(lib, "tt0000060");
          cJSON_AddItemToObject(lib, "tt0000060", cJSON_Parse(b));
          lib_invalidate();
        } else if (!P[i].left)
          cJSON_SetNumberValue(cJSON_GetObjectItem(cJSON_GetObjectItem(at("tt0000060"), "state"), "timeOffset"), 600000);
        snprintf(b, sizeof b,
                 "[{\"_id\":\"tt0000060\",\"type\":\"series\",\"lastWatched\":\"%s\",\"videos\":[{\"id\":\"tt0000060:1:1\","
                 "\"season\":1,\"episode\":1},{\"id\":\"tt0000060:1:2\",\"season\":1,\"episode\":2}],\"episodes\":[{\"season\":1,"
                 "\"episode\":%d,\"watched\":true,\"play_ids\":[\"61\"],\"unmappedPlays\":0,\"lastWatched\":\"%s\"}]}]",
                 P[i].play, P[i].ep, P[i].play);
        assert(apply(b) == 1);
        assert(st("tt0000060", "timeOffset") == P[i].left);
        assert((st("tt0000060", "nvPlayed") > 1) == (on && !P[i].left));
      }
    cJSON_DeleteItemFromObject(lib, "tt0000060");
    lib_invalidate();
  }
  acctKind = NULL;
  /* a film: the same */
  for (int later = 0; later < 2; later++) {
    char b[500];
    snprintf(b, sizeof b,
             "{\"_id\":\"tt0000061\",\"type\":\"movie\",\"name\":\"F\",\"removed\":false,\"temp\":false,\"_mtime\":"
             "\"2026-01-01T00:00:00.000Z\",\"_ctime\":\"2025-01-01T00:00:00.000Z\",\"state\":{\"timeOffset\":600000,\"duration\":"
             "6000000,\"video_id\":\"tt0000061\",\"lastWatched\":\"2026-01-0%dT00:00:00.000Z\"}}",
             later ? 3 : 1);
    cJSON_DeleteItemFromObject(lib, "tt0000061");
    cJSON_AddItemToObject(lib, "tt0000061", cJSON_Parse(b));
    lib_invalidate();
    assert(apply("[{\"_id\":\"tt0000061\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[\"62\"],"
                 "\"unmappedPlays\":0,\"lastWatched\":\"2026-01-02T00:00:00.000Z\"}]") == 1);
    assert(st("tt0000061", "timesWatched") == 1 && st("tt0000061", "timeOffset") == (later ? 600000 : 0));
  }
  cJSON_DeleteItemFromObject(lib, "tt0000061");
  lib_invalidate();

  /* the ids WeTrakr has for a title find it here; a title that comes makes the index again */
  char id[64] = "";
  cJSON *ids = cJSON_Parse("{\"imdb\":\"tt0000002\"}");
  int r;
  for (int i = 0; (r = lib_history_resolve_id("show", ids, id, sizeof id)) == WETRAKR_RESOLVE_PENDING && i < 20; i++)
    lib_history_resolver_tick();
  if (r == WETRAKR_RESOLVE_INVALID)
    for (int i = 0; (r = lib_history_resolve_id("series", ids, id, sizeof id)) == WETRAKR_RESOLVE_PENDING && i < 20; i++)
      lib_history_resolver_tick();
  assert(!strcmp(id, "tt0000002"));
  cJSON_Delete(ids);
  unsigned who = lib_identity_version();
  lib_set_movie_watched(at("tt0000001"), 1);
  assert(lib_identity_version() == who); /* a mark is no new title */

  /* a film that is not in the library: its mark is kept, My List is not touched, and it is found again at once */
  char made[64] = "";
  cJSON *nids = cJSON_Parse("{\"imdb\":\"tt0000050\",\"tmdb\":50}");
  for (int i = 0; (r = lib_history_resolve_id("movie", nids, made, sizeof made)) == WETRAKR_RESOLVE_PENDING && i < 20; i++)
    lib_history_resolver_tick();
  assert(r == WETRAKR_RESOLVE_MISSING);
  assert(lib_history_title_new("movie", "tt0000050", nids, NULL, made, sizeof made) == 1 && !strcmp(made, "tt0000050"));
  assert(lib_history_title_new("movie", "tt0000050", nids, NULL, made, sizeof made) == 2);
  assert(!lib_history_title_new("series", "tt0000050", nids, NULL, made, sizeof made));
  made[0] = 0;
  assert(lib_history_resolve_id("movie", nids, made, sizeof made) == WETRAKR_RESOLVE_FOUND && !strcmp(made, "tt0000050"));
  cJSON_Delete(nids);
  const char *plays50 = "[{\"_id\":\"tt0000050\",\"type\":\"movie\",\"timesWatched\":2,\"play_ids\":[\"51\",\"52\"],"
                        "\"unmappedPlays\":0,\"lastWatched\":\"2024-01-02T00:00:00.000Z\"}]";
  assert(apply(plays50) == 1);
  Item fifty = { .id = "tt0000050", .type = "movie" };
  assert(lib_item_watched(&fifty) && !lib_has("tt0000050") && !pending("tt0000050"));
  assert(cJSON_IsTrue(cJSON_GetObjectItem(at("tt0000050"), "temp")) && st("tt0000050", "timesWatched") == 2);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(at("tt0000050"), "state"), "lastWatched")->valuestring,
                 "2024-01-02T00:00:00.000Z"));
  /* the same history again writes nothing */
  unsigned same = lib_version();
  assert(apply(plays50) == 1 && lib_version() == same);
  /* its name comes later, and only where there is none */
  cJSON *nm = cJSON_Parse("{\"id\":\"tt0000050\",\"name\":\"Fifty\",\"poster\":\"p\"}");
  assert(lib_history_title_details("tt0000050", nm) == 1 && !lib_history_title_details("tt0000050", nm));
  assert(!strcmp(cJSON_GetObjectItem(at("tt0000050"), "name")->valuestring, "Fifty"));
  cJSON_Delete(nm);
  /* in progress: in Continue Watching, still not in My List */
  assert(places_apply("[{\"_id\":\"tt0000050\",\"type\":\"movie\",\"video_id\":\"tt0000050\",\"position_ms\":600000,"
                      "\"duration_ms\":6000000,\"lastWatched\":\"2024-02-01T00:00:00.000Z\"}]") == 1);
  ItemList cw;
  int in = 0;
  lib_cw_items(&cw);
  for (int i = 0; i < cw.n; i++)
    in |= !strcmp(cw.items[i].id, "tt0000050");
  free(cw.items);
  assert(in && !lib_has("tt0000050"));
  /* taken out of the library by the viewer: only what was played since comes back */
  Item gone = { .id = "tt0000051", .type = "movie", .name = "Gone" };
  lib_add(&gone);
  cJSON_ReplaceItemInObject(at("tt0000051"), "removed", cJSON_CreateTrue());
  cJSON_ReplaceItemInObject(at("tt0000051"), "_mtime", cJSON_CreateString("2024-01-01T00:00:00.000Z"));
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(at("tt0000051"), "state"), "lastWatched", cJSON_CreateString(""));
  assert(places_apply("[{\"_id\":\"tt0000051\",\"type\":\"movie\",\"video_id\":\"tt0000051\",\"position_ms\":600000,"
                      "\"duration_ms\":6000000,\"lastWatched\":\"2023-02-01T00:00:00.000Z\"}]") == 0);
  assert(!cJSON_IsTrue(cJSON_GetObjectItem(at("tt0000051"), "temp")));
  assert(places_apply("[{\"_id\":\"tt0000051\",\"type\":\"movie\",\"video_id\":\"tt0000051\",\"position_ms\":600000,"
                      "\"duration_ms\":6000000,\"lastWatched\":\"2024-02-01T00:00:00.000Z\"}]") == 1);
  assert(cJSON_IsTrue(cJSON_GetObjectItem(at("tt0000051"), "temp")) && !lib_has("tt0000051"));
  lib_history_push_flush();
  who = lib_identity_version();

  /* removed here: an unwatched title leaves Planning too, a watched one keeps its place in WeTrakr */
  planningOut = 0;
  lib_toggle(&film);
  assert(!planningOut && lib_identity_version() != who);
  lib_toggle(&other);
  assert(planningOut == 1);
  cJSON_Delete(videos);

  /* Import from WeTrakr. tt50: watched there; tt51: removed by hand once, then played; tt60: dropped there; tt61: saved
     here as tmdb:61; tt62: no name to be had; tt63: played here alone, long finished */
  static const char *const more[] = { "tt0000060", "tt0000061", "tt0000062", "tt0000063" };
  for (int i = 0; i < 4; i++) {
    cJSON *mids = cJSON_CreateObject();
    cJSON_AddStringToObject(mids, "imdb", more[i]);
    assert(lib_history_title_new("movie", more[i], mids, NULL, made, sizeof made) == 1);
    cJSON_Delete(mids);
    char u[300];
    snprintf(u, sizeof u,
             "[{\"_id\":\"%s\",\"type\":\"movie\",\"timesWatched\":1,\"play_ids\":[%s],\"unmappedPlays\":0,"
             "\"lastWatched\":\"2023-05-0%dT00:00:00.000Z\"}]", more[i], i == 3 ? "" : "\"7\"", i + 1);
    assert(apply(u) == 1);
    if (i != 2) {
      cJSON *n = cJSON_Parse("{\"name\":\"N\"}");
      assert(lib_history_title_details(more[i], n));
      cJSON_Delete(n);
    }
  }
  cJSON_AddTrueToObject(at("tt0000051"), "_wetrakrTakenOut");
  Item same61 = { .id = "tmdb:61", .type = "movie", .name = "N" };
  lib_add(&same61);
  cJSON_AddStringToObject(aliases, "movie_tmdb:61", "tt0000061");
  lib_invalidate();
  assert(lib_wetrakr_import_count() == -1); /* what was dropped is not known */
  tracking = cJSON_Parse("[{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000060\"}},"
                         "{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000050\"}}]");
  assert(lib_wetrakr_import_count() == 2 && !lib_has("tt0000050")); /* tt50 and the one without a name */
  added = planningOut = 0;
  int left = 0;
  lib_wetrakr_import_start(WETRAKR_IMPORT_ADDING);
  assert(lib_wetrakr_import_state(NULL) == WETRAKR_IMPORT_ADDING);
  assert(import_run(&left) == 1 && left == 1);
  assert(lib_has("tt0000050") && marked("tt0000050", "_wetrakrImported") && !marked("tt0000050", "temp"));
  assert(!strcmp(cJSON_GetObjectItem(at("tt0000050"), "_ctime")->valuestring, "2024-02-01T00:00:00.000Z"));
  assert(st("tt0000050", "timesWatched") == 2 && st("tt0000050", "timeOffset") == 600000);
  assert(!lib_has("tt0000051") && !lib_has("tt0000060") && !lib_has("tt0000061") && !lib_has("tt0000062") &&
         !lib_has("tt0000063"));
  assert(!added && !pending("tt0000050")); /* nothing of it goes to Planning */
  assert(lib_wetrakr_imported() == 1);
  /* again: only the one without a name is left */
  assert(lib_wetrakr_import_count() == 1);
  /* taken back: kept for its history, as before */
  lib_wetrakr_import_start(WETRAKR_IMPORT_UNDOING);
  assert(import_run(&left) == 1 && !lib_wetrakr_imported());
  assert(!lib_has("tt0000050") && marked("tt0000050", "temp") && !marked("tt0000050", "_wetrakrImported"));
  assert(st("tt0000050", "timesWatched") == 2 && !planningOut && lib_has("tmdb:61"));
  /* and in again; one removed by hand then stays out */
  lib_wetrakr_import_start(WETRAKR_IMPORT_ADDING);
  assert(import_run(&left) == 1 && lib_has("tt0000050"));
  lib_toggle(&fifty);
  assert(!lib_has("tt0000050"));
  cJSON_ReplaceItemInObject(at("tt0000050"), "temp", cJSON_CreateTrue());
  assert(lib_wetrakr_import_count() == 1);
  lib_wetrakr_import_start(WETRAKR_IMPORT_UNDOING);
  assert(import_run(&left) == 0);

  /* the same after a sync, by itself: not shown as the viewer's import, the ones without a name are not waited for, what
     was removed by hand stays out, and the viewer's own goes before it */
  cJSON_ReplaceItemInObject(at("tt0000050"), "_wetrakrTakenOut", cJSON_CreateFalse());
  lib_wetrakr_import_auto();
  assert(lib_wetrakr_import_automatic() && lib_wetrakr_import_state(NULL) == WETRAKR_IMPORT_NONE);
  assert(import_run(&left) == 1 && lib_has("tt0000050") && !lib_wetrakr_import_automatic());
  assert(!lib_has("tt0000051") && !lib_has("tt0000060") && lib_wetrakr_imported() == 1);
  lib_wetrakr_import_auto();
  assert(import_run(&left) == 0 && !lib_wetrakr_import_automatic() && lib_wetrakr_imported() == 1); /* nothing new */
  lib_wetrakr_import_auto();
  lib_wetrakr_import_start(WETRAKR_IMPORT_UNDOING);
  assert(!lib_wetrakr_import_automatic() && lib_wetrakr_import_state(NULL) == WETRAKR_IMPORT_UNDOING);
  lib_wetrakr_import_auto();
  assert(lib_wetrakr_import_state(NULL) == WETRAKR_IMPORT_UNDOING);
  assert(import_run(&left) == 1 && !lib_has("tt0000050"));

  /* the debug log: what one account has saved, or begun, and the other does not; a title under two ids is one */
  cJSON *wholeLib = lib, *stremioLib = cJSON_Parse(
      "{\"tt0000101\":{\"_id\":\"tt0000101\",\"type\":\"movie\",\"name\":\"A\",\"removed\":false,\"temp\":false,\"state\":{}},"
      "\"tmdb:102\":{\"_id\":\"tmdb:102\",\"type\":\"movie\",\"name\":\"B\",\"removed\":false,\"temp\":false,\"state\":{}},"
      "\"tt0000103\":{\"_id\":\"tt0000103\",\"type\":\"series\",\"name\":\"C\",\"removed\":false,\"temp\":false,"
      "\"state\":{\"timeOffset\":60000,\"duration\":600000,\"video_id\":\"tt0000103:1:1\"}}}");
  cJSON *nuvioLib = cJSON_Parse(
      "{\"tt0000102\":{\"_id\":\"tt0000102\",\"type\":\"movie\",\"name\":\"B\",\"removed\":false,\"temp\":false,\"state\":{}},"
      "\"tt0000101\":{\"_id\":\"tt0000101\",\"type\":\"movie\",\"name\":\"A\",\"removed\":true,\"temp\":true,"
      "\"_wetrakrTakenOut\":true,\"state\":{}},"
      "\"tt0000103\":{\"_id\":\"tt0000103\",\"type\":\"series\",\"name\":\"C\",\"removed\":false,\"temp\":false,\"state\":{}}}");
  cJSON_AddStringToObject(aliases, "movie_tmdb:102", "tt0000102");
  sb_account_moved(); /* (the ids are read again) */
  syncs--;
  lib = stremioLib;
  lib_invalidate();
  assert(!lib_wetrakr_lists_log()); /* no other account seen yet */
  scopeNow = "nuvio|u2|profile:1";
  lib = nuvioLib;
  lib_invalidate();
  assert(lib_wetrakr_lists_log() == 2); /* A is not saved, C not begun; B is there under its other id */
  cJSON_ReplaceItemInObject(at("tt0000101"), "removed", cJSON_CreateFalse());
  assert(lib_wetrakr_lists_log() == 1);
  /* a film saved in both, watched or begun in one of them only: under its other id it is the same film */
  cJSON *b2 = cJSON_GetObjectItem(at("tt0000102"), "state");
  cJSON_AddNumberToObject(b2, "timeOffset", 60000);
  cJSON_AddNumberToObject(b2, "duration", 600000);
  assert(lib_wetrakr_lists_log() == 2);
  cJSON_AddNumberToObject(b2, "timesWatched", 1);
  assert(lib_wetrakr_lists_log() == 2);
  cJSON_DeleteItemFromObject(b2, "timesWatched");
  cJSON_DeleteItemFromObject(b2, "timeOffset");
  /* C saved there a second time, under its other id, and begun as that one: no difference, whichever comes first */
  cJSON_AddStringToObject(aliases, "series_tmdb:103", "tt0000103");
  cJSON_AddItemToObject(
      lib, "tmdb:103",
      cJSON_Parse("{\"_id\":\"tmdb:103\",\"type\":\"series\",\"name\":\"C\",\"removed\":false,\"temp\":false,"
                  "\"state\":{\"timeOffset\":60000,\"duration\":600000,\"video_id\":\"tmdb:103:1:1\"}}"));
  sb_account_moved();
  syncs--;
  lib_invalidate();
  assert(lib_wetrakr_lists_log() == 0);
  lib = wholeLib;
  scopeNow = "stremio|u1";
  cJSON_Delete(stremioLib);
  cJSON_Delete(nuvioLib);
  lib_invalidate();

  /* Dropped at WeTrakr: out of My List once, its history kept, and nothing sent for it; saved again it stays */
  static const char *const da[] = { "tt0000070", "tt0000071", "tt0000072", "tt0000073", "tt0000074" };
  for (int i = 0; i < 5; i++) {
    char b[420];
    snprintf(b, sizeof b,
             "{\"_id\":\"%s\",\"type\":\"%s\",\"name\":\"D\",\"removed\":%s,\"temp\":%s,\"state\":{\"timesWatched\":0,"
             "\"timeOffset\":%d,\"duration\":900,\"video_id\":\"v\",\"lastWatched\":\"2024-01-01T00:00:00.000Z\"%s}}",
             da[i], i == 1 ? "series" : "movie", i == 2 ? "true" : "false", i == 2 ? "true" : "false",
             i == 2 ? 300 : 0, i == 1 ? ",\"watchedEpisodes\":[\"tt0000071:1:1\"]" : "");
    cJSON_AddItemToObject(lib, da[i], cJSON_Parse(b));
  }
  /* the account has it dated ahead of this clock: a removal goes after that, or it would come back */
  cJSON_AddStringToObject(at("tt0000070"), "_mtime", "2999-06-01T00:00:00.000Z");
  cJSON_AddTrueToObject(at("tt0000073"), "_wetrakrPlanningPending"); /* waiting to be sent: the drop goes before it */
  lib_invalidate();
  cJSON_Delete(tracking);
  tracking = NULL;
  assert(!lib_wetrakr_drops_apply(1) && !drops); /* not read yet */
  tracking = cJSON_Parse("[{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000070\",\"tmdb\":70}},"
                         "{\"type\":\"show\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000071\"}},"
                         "{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000072\"}},"
                         "{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000073\"}},"
                         "{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000060\"}},"
                         "{\"type\":\"movie\",\"status\":\"planning\",\"ids\":{\"imdb\":\"tt0000074\"}}]");
  planningOut = showsOut = droppedOut = 0;
  who = lib_identity_version();
  assert(lib_wetrakr_drop_waiting("movie", "tt0000073") && lib_wetrakr_drops_apply(1) == 3);
  assert(lib_identity_version() != who && !planningOut && !showsOut);
  assert(!strcmp(cJSON_GetObjectItem(at("tt0000070"), "_mtime")->valuestring, "2999-06-01T00:00:01.000Z"));
  assert(!lib_has("tt0000070") && !lib_has("tt0000071") && !lib_has("tt0000073") && !pending("tt0000073") &&
         lib_has("tt0000074"));
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(at("tt0000071"), "state"), "watchedEpisodes")) == 1);
  assert(lib_cw_dismissed(at("tt0000072")) && marked("tt0000072", "temp"));
  assert(!lib_wetrakr_drops_apply(1)); /* seen */
  /* saved again: the film goes to Planning, the series begun leaves Dropped by itself; neither goes out again */
  Item d70 = { .id = "tt0000070", .type = "movie", .name = "D" }, d71 = { .id = "tt0000071", .type = "series", .name = "D" };
  lib_toggle(&d70);
  assert(lib_has("tt0000070") && pending("tt0000070") && !droppedOut && !lib_wetrakr_drop_waiting("movie", "tt0000070"));
  lib_toggle(&d71);
  assert(lib_has("tt0000071") && droppedOut == 1);
  assert(!lib_wetrakr_drops_apply(1) && lib_has("tt0000070") && lib_has("tt0000071"));
  /* no longer dropped there, then dropped again: out again, and not sent to Planning though it waits */
  cJSON *row = cJSON_DetachItemFromArray(tracking, 0);
  assert(!lib_wetrakr_drops_apply(1) && lib_has("tt0000070"));
  cJSON_AddItemToArray(tracking, row);
  assert(lib_wetrakr_drop_waiting("movie", "tt0000070") && lib_wetrakr_drops_apply(1) == 1);
  assert(!lib_has("tt0000070") && !pending("tt0000070") && lib_has("tt0000071"));
  /* the account's list not read: what is here goes, what is not is looked at again; one saved in between stays */
  cJSON *late = cJSON_DetachItemFromObject(lib, "tt0000074");
  lib_invalidate();
  cJSON_AddItemToArray(tracking, cJSON_Parse("{\"type\":\"movie\",\"status\":\"dropped\",\"ids\":{\"imdb\":\"tt0000075\"}}"));
  int at74 = -1, ii = 0;
  const cJSON *x74;
  cJSON_ArrayForEach(x74, tracking) {
    if (!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(x74, "ids"), "imdb")->valuestring, "tt0000074")) at74 = ii;
    ii++;
  }
  assert(at74 >= 0);
  cJSON_ReplaceItemInObject(cJSON_GetArrayItem(tracking, at74), "status", cJSON_CreateString("dropped"));
  assert(!lib_wetrakr_drops_apply(0));
  cJSON_AddItemToObject(lib, "tt0000074", late);
  Item d75 = { .id = "tt0000075", .type = "movie", .name = "D" };
  lib_toggle(&d75);
  assert(lib_wetrakr_drops_apply(0) == 1 && !lib_has("tt0000074") && lib_has("tt0000075"));
  assert(!lib_wetrakr_drops_apply(1) && lib_has("tt0000075"));
  cJSON_DeleteItemFromObject(lib, "tt0000075");
  lib_toggle(&d71);
  for (int i = 0; i < 5; i++) cJSON_DeleteItemFromObject(lib, da[i]);
  lib_invalidate();
  /* Nuvio's list is read up to 6,000 titles: an import ends before that, with what fits */
  acctKind = "nuvio";
  cJSON_ReplaceItemInObject(at("tt0000050"), "_wetrakrTakenOut", cJSON_CreateFalse());
  cJSON_AddItemToObject(lib, "tt0000064", cJSON_Duplicate(at("tt0000050"), 1));
  cJSON_ReplaceItemInObject(at("tt0000064"), "_id", cJSON_CreateString("tt0000064"));
  int saved = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, lib) saved += !cJSON_IsTrue(cJSON_GetObjectItem(x, "removed"));
  cJSON *many = cJSON_CreateObject();
  for (; saved < 5799; saved++) {
    char k[20], b[120];
    snprintf(k, sizeof k, "tt8%06d", saved);
    snprintf(b, sizeof b, "{\"_id\":\"%s\",\"type\":\"movie\",\"name\":\"M\",\"removed\":false,\"temp\":false,\"state\":{}}", k);
    cJSON_AddItemToObject(many, k, cJSON_Parse(b));
  }
  cJSON *last = lib->child->prev; /* (joined at once: one by one takes long) */
  many->child->prev->next = NULL;
  cJSON *end = many->child->prev;
  last->next = many->child;
  many->child->prev = last;
  lib->child->prev = end;
  many->child = NULL;
  cJSON_Delete(many);
  lib_invalidate();
  assert(lib_wetrakr_import_count() == 3);
  lib_wetrakr_import_start(WETRAKR_IMPORT_ADDING);
  int full = 0, did = 0;
  for (time_t now = 2100000000; !lib_wetrakr_import_tick(now, 0, &did, &left, &full); now++) assert(now < 2100000900);
  assert(full && did == 1 && lib_has("tt0000050") && !lib_has("tt0000064"));

  /* on a Nuvio account the day WeTrakr has an episode watched is kept with it. Alone it does not make the title a
     changed one, and a mark made here afterwards has a day of its own */
  const char *dated = "[{\"_id\":\"tt0000090\",\"type\":\"series\",\"lastWatched\":\"2026-01-02T00:00:00.000Z\",\"videos\":["
                      "{\"id\":\"tt0000090:1:1\",\"season\":1,\"episode\":1,\"released\":\"2022-12-25T00:00:00.000Z\"}],\"episodes\":[{\"season\":1,\"episode\":1,"
                      "\"watched\":true,\"play_ids\":[\"91\"],\"unmappedPlays\":0%s}]}]";
  char u0[600], u1[600];
  snprintf(u0, sizeof u0, dated, "");
  snprintf(u1, sizeof u1, dated, ",\"lastWatched\":\"2025-03-04T05:06:07.000Z\"");
  /* a Stremio account keeps the dates too, and the Next episodes row is built again once they are in */
  acctKind = NULL;
  cJSON_AddItemToObject(lib, "tt0000090", cJSON_Parse("{\"_id\":\"tt0000090\",\"type\":\"series\",\"name\":\"D\","
      "\"removed\":false,\"temp\":false,\"_ctime\":\"2026-01-01T00:00:00.000Z\",\"state\":{}}"));
  lib_invalidate();
  lib_history_push_flush();
  cwStale = 0;
  assert(apply(u0) == 1 && apply(u1) == 1 && !cwStale);
  assert(cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "at")->valuedouble == 1741064767000.0);
  int all = 0;
  assert(sb_wt_watched_ms(cJSON_GetObjectItem(at("tt0000090"), "state"), &all) == 1741064767000.0 && all);
  lib_history_push_flush();
  lib_history_push_flush();
  assert(cwStale == 1);
  cJSON_DeleteItemFromObject(lib, "tt0000090");
  acctKind = "nuvio";
  cJSON_AddItemToObject(lib, "tt0000090", cJSON_Parse("{\"_id\":\"tt0000090\",\"type\":\"series\",\"name\":\"D\","
      "\"removed\":false,\"temp\":false,\"_ctime\":\"2026-01-01T00:00:00.000Z\",\"state\":{}}"));
  lib_invalidate();
  assert(apply(u0) == 1 && !cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "at"));
  assert(cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "aired")->valuedouble == 1671926400000.0); /* unknown day */
  cJSON_DeleteItemFromObject(at("tt0000090"), "_mtime");
  cJSON_AddStringToObject(at("tt0000090"), "_mtime", "kept");
  assert(apply(u1) == 1 && cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "at")->valuedouble == 1741064767000.0);
  assert(!strcmp(cJSON_GetObjectItem(at("tt0000090"), "_mtime")->valuestring, "kept"));
  assert(apply(u0) == 1 && cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "at")); /* (no date: the known one stays) */
  assert(!strcmp(cJSON_GetObjectItem(at("tt0000090"), "_mtime")->valuestring, "kept"));
  cJSON *dv = cJSON_Parse("[{\"id\":\"tt0000090:1:1\",\"season\":1,\"episode\":1}]");
  const char *d1[] = { "tt0000090:1:1" };
  lib_set_eps_watched(at("tt0000090"), dv, d1, 1, 0);
  lib_set_eps_watched(at("tt0000090"), dv, d1, 1, 1);
  assert(!cJSON_GetObjectItem(own("tt0000090", "episode:1:1"), "at"));
  cJSON_Delete(dv);
  /* a place taken over goes on to Nuvio (nvPlayed), and a sync that is on its way must not write over it (nvAt) */
  double was = cJSON_GetObjectItem(at("tt0000090"), "nvAt")->valuedouble;
  assert(places_apply("[{\"_id\":\"tt0000090\",\"type\":\"series\",\"video_id\":\"tt0000090:1:1\",\"position_ms\":600000,"
                "\"duration_ms\":3000000,\"lastWatched\":\"2099-01-02T00:00:00.000Z\"}]") == 1);
  const cJSON *ps = cJSON_GetObjectItem(at("tt0000090"), "state");
  assert(cJSON_GetObjectItem(ps, "timeOffset")->valuedouble == 600000);
  assert(cJSON_GetObjectItem(ps, "nvPlayed")->valuedouble > was);
  assert(cJSON_GetObjectItem(at("tt0000090"), "nvAt")->valuedouble > was);
  acctKind = NULL;
  cJSON_Delete(tracking);
  tracking = NULL;
  sb_account_moved();
  assert(syncs == 1);
  tell_test();
  puts("wetrakr_lib ok");
  return 0;
}
