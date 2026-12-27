/* The library's side of WeTrakr: what the viewer changes is noted and queued, an import is not, and what WeTrakr knows
   is applied to all of a batch or to none of it. */
#define main libwatch_main
#include "../libwatch/libwatch_test.c"
#undef main
#include "core/wetrakr.h"
#include "core/wetrakr_history_resolver.h"

static int connected, configured, added, places, syncs, planningOut, showsOut;
static char watched[256]; /* the last change queued, as text */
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
int wetrakr_local_watch_movie(const cJSON *ids, int on, const char *at) {
  snprintf(watched, sizeof watched, "%s %d %d", cJSON_GetObjectItem(ids, "imdb")->valuestring, on, at && *at);
  return 1;
}
int wetrakr_local_watch_episodes(const cJSON *ids, const cJSON *eps, int on, const char *at) {
  char *t = cJSON_PrintUnformatted(eps);
  snprintf(watched, sizeof watched, "%s %d %d %s", cJSON_GetObjectItem(ids, "imdb")->valuestring, on, at && *at, t);
  free(t);
  return 1;
}
int debug_logs_on(void) {
  return 0;
}
static int flushes;
int store_flush(void) {
  flushes++;
  return 1;
}
static cJSON *at(const char *id) {
  return cJSON_GetObjectItem(lib, id);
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
  assert(pending("tt0000001") && added == 1);
  lib_add(&show);
  assert(at("tt0000002") && !pending("tt0000002") && added == 1);

  /* confirmed by WeTrakr: a batch with one unknown title changes nothing */
  cJSON *e = cJSON_Parse("[{\"id\":\"tt0000001\",\"type\":\"movie\"},{\"id\":\"tt0000009\",\"type\":\"movie\"}]");
  assert(!lib_wetrakr_planning_pending_clear(e) && pending("tt0000001"));
  cJSON_DeleteItemFromArray(e, 1);
  assert(lib_wetrakr_planning_pending_clear(e) == 1 && !pending("tt0000001") && flushes);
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

  /* episodes: only those that changed are queued, and all seen takes the show out of Planning */
  connected = 1;
  cJSON *videos = cJSON_Parse("[{\"id\":\"tt0000002:1:1\",\"season\":1,\"episode\":1},"
                              "{\"id\":\"tt0000002:1:2\",\"season\":1,\"episode\":2}]");
  const char *both[] = { "tt0000002:1:1", "tt0000002:1:2" };
  lib_set_eps_watched(at("tt0000002"), videos, both, 1, 1);
  assert(!strcmp(watched, "tt0000002 1 1 [{\"season\":1,\"episode\":1}]") && pending("tt0000002"));
  lib_set_eps_watched(at("tt0000002"), videos, both, 2, 1);
  assert(!strcmp(watched, "tt0000002 1 1 [{\"season\":1,\"episode\":2}]") && !pending("tt0000002"));
  lib_set_eps_watched(at("tt0000002"), videos, both + 1, 1, 0);
  assert(!strcmp(watched, "tt0000002 0 0 [{\"season\":1,\"episode\":2}]") && pending("tt0000002"));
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
  sb_account_moved();
  assert(syncs == 1);
  puts("wetrakr_lib ok");
  return 0;
}
