#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "core/wetrakr.c"
/* (the Playing lists are not read here) */
int wetrakr_places_read(cJSON *list, const cJSON *movies, const cJSON *episodes, double now) {
  (void)list;
  (void)movies;
  (void)episodes;
  (void)now;
  return 0;
}
cJSON *store_branch(const char *key, int array) {
  (void)key;
  (void)array;
  return NULL;
}
int store_set_node(const char *key, cJSON *node) {
  (void)key;
  (void)node;
  return 1;
}

static int post_count;
static char last_url[256];
static char last_body[2048];
static char last_get_url[512];

unsigned net_get_hdr_ex(const char *url, const char *extraHeader, NetCbEx cb, void *ud) {
  (void)extraHeader; (void)cb; (void)ud;
  snprintf(last_get_url, sizeof last_get_url, "%s", url ? url : "");
  return 1;
}
unsigned sb_account_generation(void) { return 7; }
const char *sb_user_email(void) { return "test@example.invalid"; }
const char *sb_user_id(void) { return "origin-test-account"; }
int acct_is_nuvio(void) { return 0; }
int nv_profile_current(void) { return 1; }
int debug_logs_on(void) { return 0; }
cJSON *net_json(const unsigned char *body) { return body ? cJSON_Parse((const char *)body) : NULL; }
void net_json_free(cJSON *json) { cJSON_Delete(json); }

unsigned net_post_hdr_t(const char *url, const char *body, const char *contentType,
                        const char *headersText, int timeoutMs, NetCb cb, void *ud) {
  (void)contentType; (void)headersText; (void)timeoutMs; (void)cb; (void)ud;
  post_count++;
  snprintf(last_url, sizeof last_url, "%s", url ? url : "");
  snprintf(last_body, sizeof last_body, "%s", body ? body : "");
  return 1;
}
const char *update_current(void) { return "test"; }

int main(void) {
  accessToken[0] = 'a'; accessToken[1] = 0;
  refreshToken[0] = 'r'; refreshToken[1] = 0;
  clientId[0] = 'c'; clientId[1] = 0;

  WetrakrMedia media = {0};
  media.type = WETRAKR_MEDIA_MOVIE;
  media.imdb = "tt1234567";
  media.title = "Regression Test";
  media.tmdb = 123;

  /* First play schedules the initial confirmation. */
  wetrakr_scrobble_start(&media, 1.0, 5400.0, 77);
  assert(scrobble.pending && !scrobble.live);
  assert(post_count == 0);

  /* Pause before 60 seconds cancels the timer but retains a resumable session. */
  wetrakr_scrobble_pause(&media, 12.0, 77);
  assert(!scrobble.pending && !scrobble.live);
  assert(post_count == 0);

  /* Resume of the same playback must schedule a fresh 60-second window. */
  wetrakr_scrobble_start(&media, 12.1, 5400.0, 77);
  assert(scrobble.pending && !scrobble.live);
  assert(scrobble.due >= time(NULL) + WETRAKR_SCROBBLE_DELAY - 1);
  assert(post_count == 0);

  /* Repeated pre-confirmation pause/resume must keep working. */
  wetrakr_scrobble_pause(&media, 20.0, 77);
  assert(!scrobble.pending && !scrobble.live);
  wetrakr_scrobble_start(&media, 20.1, 5400.0, 77);
  assert(scrobble.pending);

  /* Once the renewed timer expires, exactly one START is sent and the session is live. */
  scrobble.due = 0;
  scrobble_tick();
  assert(!scrobble.pending && scrobble.live);
  assert(post_count == 1);
  assert(strstr(last_url, "/scrobble/start?min_progress=90") != NULL);

  /* Live sessions retain the existing immediate pause/resume behaviour. */
  wetrakr_scrobble_pause(&media, 25.0, 77);
  assert(post_count == 2 && strstr(last_url, "/scrobble/pause?min_progress=90") != NULL);
  wetrakr_scrobble_start(&media, 25.1, 5400.0, 77);
  assert(post_count == 3 && strstr(last_url, "/scrobble/start?min_progress=90") != NULL);
  assert(scrobble.live && !scrobble.pending);

  /* A playback-marker or local pause refresh must fetch only Playing lists,
   * while a normal/full sync still begins with Planning movies. */
  initialized = 1;
  planningSyncNextAt = time(NULL) + 1200;
  planning_sync_start_mode(1);
  assert(planningSync.active && planningSync.progressOnly && planningSync.target == 2);
  assert(strstr(last_get_url, "/sync/tracking/playing/movies?") != NULL);
  assert(strstr(last_get_url, "/sync/tracking/planning/") == NULL);
  planningSync.target = 3;
  planning_sync_request();
  assert(strstr(last_get_url, "/sync/tracking/playing/episodes?") != NULL);
  assert(strstr(last_get_url, "extended=show_level_1") != NULL);
  planning_sync_finish(1);

  planning_sync_start_mode(0);
  assert(planningSync.active && !planningSync.progressOnly && planningSync.target == 0);
  assert(strstr(last_get_url, "/sync/tracking/planning/movies?") != NULL);
  planningSync.target = 4;
  planning_sync_request();
  assert(strstr(last_get_url, "/sync/tracking/dropped/movies?") != NULL);
  planningSync.target = 5;
  planning_sync_request();
  assert(strstr(last_get_url, "/sync/tracking/dropped/shows?") != NULL);

  /* A complete status snapshot is type-aware and distinguishes confirmed
   * absence from an unknown cache. */
  planningSync.movies = cJSON_Parse("[{\"ids\":{\"imdb\":\"tt1234567\",\"tmdb\":123}}]");
  planningSync.shows = cJSON_Parse("[{\"ids\":{\"tvdb\":456}}]");
  planningSync.droppedMovies = cJSON_Parse("[{\"ids\":{\"imdb\":\"tt7654321\"}}]");
  planningSync.droppedShows = cJSON_CreateArray();
  cJSON *queryIds = cJSON_Parse("{\"tmdb\":123}");
  assert(tracking_status_cache_replace());
  assert(!strcmp(wetrakr_tracking_status("movie", queryIds), "planning"));
  cJSON_Delete(queryIds);
  queryIds = cJSON_Parse("{\"imdb\":\"tt7654321\"}");
  assert(!strcmp(wetrakr_tracking_status("movie", queryIds), "dropped"));
  cJSON_Delete(queryIds);
  queryIds = cJSON_Parse("{\"imdb\":\"tt0000001\"}");
  assert(!strcmp(wetrakr_tracking_status("movie", queryIds), "none"));
  cJSON_Delete(queryIds);
  queryIds = cJSON_Parse("{\"tvdb\":456}");
  assert(!strcmp(wetrakr_tracking_status("series", queryIds), "planning"));
  cJSON_Delete(queryIds);
  tracking_status_cache_invalidate();
  queryIds = cJSON_Parse("{\"imdb\":\"tt1234567\"}");
  assert(wetrakr_tracking_status("movie", queryIds) == NULL);
  cJSON_Delete(queryIds);
  cJSON_Delete(planningSync.movies); planningSync.movies = NULL;
  cJSON_Delete(planningSync.shows); planningSync.shows = NULL;
  cJSON_Delete(planningSync.droppedMovies); planningSync.droppedMovies = NULL;
  cJSON_Delete(planningSync.droppedShows); planningSync.droppedShows = NULL;
  planning_sync_finish(1);

  puts("WeTrakr scrobble, tracking-status cache and Playing-only scheduling regression tests passed");
  return 0;
}
