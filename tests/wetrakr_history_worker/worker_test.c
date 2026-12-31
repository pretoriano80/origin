#include "core/wetrakr_history_worker.h"
#include "core/wetrakr_history_transfer.h"
#include "core/wetrakr_history_state.h"
#include "core/wetrakr_history_model.h"
#include "core/wetrakr_sync_scope.h"
#include "core/net.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int failures;
static int calls;
static int scenario;
static int activities_calls;
static int movie_page_calls;
static int episode_calls;
static int show_calls;
static int journal_calls;
static char first_movie_url[4096];
static char last_movie_url[4096];
static char first_show_url[4096];
static char last_show_url[4096];
static char first_journal_url[4096];
static char last_journal_url[4096];

static void check(int ok, const char *name) {
  printf("%s %s\n", ok ? "ok" : "FAIL", name);
  if (!ok) failures++;
}

static const char *activities_json =
  "{\"journal_visible_until\":\"2026-12-23T12:00:00.000Z\","
  "\"movies\":{},\"shows\":{},\"episodes\":{}}";
static const char *movie_page_one =
  "[{\"type\":\"movie\",\"id\":126,\"ids\":{\"tmdb\":155,\"imdb\":\"tt0468569\"},"
  "\"play_id\":\"movie-play-1\",\"watched_at\":\"2026-12-20T20:00:00.000Z\"}]";
static const char *movie_page_two =
  "[{\"type\":\"movie\",\"id\":126,\"ids\":{\"tmdb\":155,\"imdb\":\"tt0468569\"},"
  "\"play_id\":\"movie-play-2\",\"watched_at\":\"2026-12-22T20:00:00.000Z\"}]";
static const char *show_page_one =
  "[{\"type\":\"show\",\"id\":1333953,\"ids\":{\"tmdb\":245318,\"imdb\":\"tt31137273\"},\"title\":\"Test Show\"}]";
static const char *show_page_two =
  "[{\"type\":\"show\",\"id\":1333999,\"ids\":{\"tmdb\":245319},\"title\":\"Another Show\"}]";
static const char *episode_page =
  "[{\"type\":\"episode\",\"id\":5092071,\"ids\":{\"tmdb\":5119022,\"imdb\":\"tt31140164\"},"
  "\"show_id\":1333953,\"show_ids\":{\"tmdb\":245318,\"imdb\":\"tt31137273\"},"
  "\"season_number\":1,\"number\":1,\"play_id\":\"episode-play-1\","
  "\"watched_at\":\"2026-12-21T20:00:00.000Z\"}]";
static const char *journal_page_one =
  "{\"retention_days\":30,\"visible_until\":\"2026-12-23T12:00:10.000Z\",\"journal\":["
  "{\"entry_id\":\"e001\",\"category\":\"watched\",\"status\":\"added\","
  "\"action_at\":\"2026-12-23T12:00:01.000Z\",\"type\":\"movie\",\"id\":126,"
  "\"ids\":{\"tmdb\":155},\"play_id\":\"movie-play-3\","
  "\"watched_at\":\"2026-12-23T11:00:00.000Z\"},"
  "{\"entry_id\":\"e002\",\"category\":\"watched\",\"status\":\"removed\","
  "\"action_at\":\"2026-12-23T12:00:02.000Z\",\"type\":\"episode\",\"id\":5092071,"
  "\"media_id\":1333953,\"season_number\":1,\"number\":1,"
  "\"play_id\":\"episode-play-1\"}]}";
static const char *journal_page_two =
  "{\"retention_days\":30,\"visible_until\":\"2026-12-23T12:00:10.000Z\",\"journal\":["
  "{\"entry_id\":\"e003\",\"category\":\"watched\",\"status\":\"added\","
  "\"action_at\":\"2026-12-23T12:00:03.000Z\",\"type\":\"show\",\"id\":1333953},"
  "{\"entry_id\":\"e004\",\"category\":\"watched\",\"status\":\"added\","
  "\"action_at\":\"2026-12-23T12:00:04.000Z\",\"type\":\"movie\",\"id\":127,"
  "\"ids\":{\"tmdb\":550},\"play_id\":\"movie-play-4\","
  "\"watched_at\":\"2026-12-23T11:30:00.000Z\"}]}";

/* A show begun after the first sync: the Journal has its number at WeTrakr and no id */
static const char *journal_new_show =
  "{\"retention_days\":30,\"visible_until\":\"2026-12-25T12:00:10.000Z\",\"journal\":["
  "{\"entry_id\":\"f001\",\"category\":\"watched\",\"status\":\"added\","
  "\"action_at\":\"2026-12-25T12:00:01.000Z\",\"type\":\"episode\",\"id\":61,"
  "\"media_id\":600,\"season_number\":1,\"number\":1,\"play_id\":\"new-play-1\","
  "\"watched_at\":\"2026-12-25T11:00:00.000Z\"},"
  "{\"entry_id\":\"f002\",\"category\":\"watched\",\"status\":\"added\","
  "\"action_at\":\"2026-12-25T12:00:02.000Z\",\"type\":\"episode\",\"id\":62,"
  "\"media_id\":600,\"season_number\":1,\"number\":2,\"play_id\":\"new-play-2\","
  "\"watched_at\":\"2026-12-25T11:30:00.000Z\"}]}";
static const char *episodes_since;
static char last_episode_url[4096];

static int send_response(NetHdrSink hs, NetSink sink, void *ud, int status,
                         const char *headers, const char *body) {
  char line[256];
  snprintf(line, sizeof line, "HTTP/1.1 %d %s\r\n", status, status == 200 ? "OK" : "Bad Request");
  hs(line, ud);
  if (headers && *headers) {
    const char *p = headers;
    while (*p) {
      const char *e = strchr(p, '\n');
      size_t n = e ? (size_t)(e - p) : strlen(p);
      if (n >= sizeof line - 3) return 0;
      memcpy(line, p, n); line[n] = '\r'; line[n + 1] = '\n'; line[n + 2] = 0;
      hs(line, ud);
      if (!e) break;
      p = e + 1;
    }
  }
  hs("\r\n", ud);
  return sink((const unsigned char *)body, strlen(body), ud) ? status : -1;
}

int net_pipe_sync(const char *url, const char *headers, int head,
                  NetHdrSink hs, NetSink sink, void *ud, int stallSec) {
  (void)headers; (void)head; (void)stallSec;
  calls++;
  if (strstr(url, "/account/settings")) {
    if (scenario == 8) return 0;
    if (scenario == 5) wetrakr_history_worker_set_generation(99, 3);
    return send_response(hs, sink, ud, 200, "Content-Type: application/json", "{\"user\":{\"id\":42}}" );
  }
  if (strstr(url, "/sync/last_activities")) {
    activities_calls++;
    return send_response(hs, sink, ud, 200, "Content-Type: application/json", activities_json);
  }
  if (strstr(url, "/watched/history/movies")) {
    movie_page_calls++;
    if (!first_movie_url[0]) snprintf(first_movie_url, sizeof first_movie_url, "%s", url);
    snprintf(last_movie_url, sizeof last_movie_url, "%s", url);
    if (scenario == 2 && movie_page_calls == 2) return 0; /* interrupted after page one */
    if (strstr(url, "after="))
      return send_response(hs, sink, ud, 200, "Content-Type: application/json", movie_page_two);
    return send_response(hs, sink, ud, 200,
      "Content-Type: application/json\nX-Pagination-Next: cursor/next", movie_page_one);
  }
  if (strstr(url, "/watched/history/episodes")) {
    episode_calls++;
    snprintf(last_episode_url, sizeof last_episode_url, "%s", url);
    if (scenario == 9)
      return episodes_since ? send_response(hs, sink, ud, 200, "Content-Type: application/json", episodes_since) : 0;
    return send_response(hs, sink, ud, 200, "Content-Type: application/json", episode_page);
  }
  if (strstr(url, "/sync/tracking/watched/shows")) {
    show_calls++;
    if (scenario == 6 && show_calls == 2) return 0;
    if (!first_show_url[0]) snprintf(first_show_url, sizeof first_show_url, "%s", url);
    snprintf(last_show_url, sizeof last_show_url, "%s", url);
    if (strstr(url, "after="))
      return send_response(hs, sink, ud, 200, "Content-Type: application/json", show_page_two);
    return send_response(hs, sink, ud, 200,
      "Content-Type: application/json\nX-Pagination-Next: show-cursor/next", show_page_one);
  }
  if (strstr(url, "/sync/journal")) {
    journal_calls++;
    if (scenario == 9)
      return send_response(hs, sink, ud, 200, "Content-Type: application/json\nX-Pagination-Page-Count: 1",
                           journal_new_show);
    if (scenario == 7)
      return send_response(hs, sink, ud, 400, "Content-Type: application/json",
          "{\"error\":\"JOURNAL_EXPIRED\",\"message\":\"expired\"}");
    if (!first_journal_url[0]) snprintf(first_journal_url, sizeof first_journal_url, "%s", url);
    snprintf(last_journal_url, sizeof last_journal_url, "%s", url);
    if (scenario == 4 && journal_calls == 1)
      return send_response(hs, sink, ud, 400, "Content-Type: application/json",
          "{\"error\":\"JOURNAL_EXPIRED\",\"message\":\"expired\"}");
    return send_response(hs, sink, ud, 200,
      "Content-Type: application/json\nX-Pagination-Page-Count: 2",
      strstr(url, "page=2") ? journal_page_two : journal_page_one);
  }
  return send_response(hs, sink, ud, 404, "Content-Type: application/json", "{\"error\":\"NOT_FOUND\"}");
}


static int wait_export(cJSON **batch, WetrakrHistoryManifestCursor *next,
                       int *done, size_t *queue_count, int *snapshot_applied) {
  for (int i = 0; i < 5000; i++) {
    int r = wetrakr_history_transfer_export_poll(batch, next, done, queue_count, snapshot_applied);
    if (r != 0) return r;
    usleep(1000);
  }
  return -1;
}
static int wait_ack(void) {
  for (int i = 0; i < 5000; i++) {
    int r = wetrakr_history_transfer_ack_poll();
    if (r != 0) return r;
    usleep(1000);
  }
  return -1;
}

static int last_playback_changed;
static int wait_worker(WetrakrHistoryWorkerResult *result, char *message, size_t cap,
                       char scope[65], size_t *movies, size_t *episodes, size_t *journal) {
  last_playback_changed = 0;
  for (int i = 0; i < 5000; i++) {
    if (wetrakr_history_worker_poll(result, message, cap, scope, movies, episodes, journal,
                                    &last_playback_changed)) return 1;
    usleep(1000);
  }
  return 0;
}

/* how many episodes of show 600 have its ids in the saved state; `strip`: take them out, as an older version left it */
static int new_show_ids(const char *path, const char *scope, int strip, int *applied) {
  WetrakrHistorySyncState *state = NULL;
  int n = 0;
  if (wetrakr_history_state_load_file(path, scope, &state) != 1) return -1;
  *applied = state->library_snapshot_applied;
  cJSON *model = wetrakr_history_model_to_json(state->model), *r;
  cJSON_ArrayForEach(r, cJSON_GetObjectItemCaseSensitive(model, "episodes")) {
    if (strncmp(r->string, "600:", 4)) continue;
    n += cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(r, "show_ids"));
    if (strip) cJSON_DeleteItemFromObjectCaseSensitive(r, "show_ids");
  }
  if (strip) {
    wetrakr_history_model_free(state->model);
    state->model = wetrakr_history_model_from_json(model);
    state->library_snapshot_applied = 1;
    check(state->model && wetrakr_history_state_save_file(state, path), "a state as an older version left it");
  } else cJSON_Delete(model);
  wetrakr_history_state_free(state);
  return n;
}
static void new_show_test(void) {
  char dir[] = "/tmp/wetrakr-history-newshow-XXXXXX", scope[65], path[1200], message[256], got[65];
  WetrakrHistoryWorkerResult result;
  size_t m, e, j;
  int applied = 0;
  check(mkdtemp(dir) && wetrakr_sync_scope_hash("42", "nuvio", "new-show", scope), "a place for the new show");
  snprintf(path, sizeof path, "%s/wetrakr.history.%s.json", dir, scope);
#define RUN() (wetrakr_history_worker_start("client-test", "token-test", 11, 3, "nuvio", "new-show", dir) == 1 && \
               wait_worker(&result, message, sizeof message, got, &m, &e, &j) && result > 0)
  static const char *both =
    "[{\"type\":\"episode\",\"id\":61,\"show_id\":600,\"show_ids\":{\"imdb\":\"tt600\"},\"season_number\":1,"
    "\"number\":1,\"play_id\":\"new-play-1\",\"watched_at\":\"2026-12-25T11:00:00.000Z\"}]";
  scenario = 3;
  activities_json = "{\"journal_visible_until\":\"2026-12-23T12:00:00.000Z\",\"movies\":{},\"shows\":{},\"episodes\":{}}";
  check(RUN(), "the first sync, before the show");

  scenario = 9;
  episode_calls = 0;
  episodes_since = both;
  activities_json = "{\"journal_visible_until\":\"2026-12-25T12:00:10.000Z\","
                    "\"movies\":{\"last_tracking_watched_at\":\"2026-12-25T12:00:02.000Z\"},"
                    "\"shows\":{\"last_tracking_watched_at\":\"2026-12-25T12:00:02.000Z\"},"
                    "\"episodes\":{\"last_tracking_watched_at\":\"2026-12-25T12:00:02.000Z\"}}";
  check(RUN(), "two episodes of a new show");
  check(episode_calls == 1 && strstr(last_episode_url, "from_date="), "its ids: only what changed since is asked for");
  check(new_show_ids(path, scope, 1, &applied) == 2, "both episodes have the show's ids, from one row of it");

  episode_calls = 0;
  episodes_since = NULL;
  check(RUN(), "no answer to it is no failure of the sync");
  check(new_show_ids(path, scope, 0, &applied) == 0 && applied && episode_calls == 1, "nothing changed then");
  episodes_since = both;
  check(RUN(), "episodes an older version left without ids");
  check(episode_calls == 2 && !strstr(last_episode_url, "from_date="), "looked for in the whole history");
  check(new_show_ids(path, scope, 0, &applied) == 2 && !applied, "they have them, and all goes to the Library once more");
  check(RUN() && episode_calls == 2, "asked for once");

  new_show_ids(path, scope, 1, &applied);
  episodes_since = "[]";
  check(RUN() && RUN() && episode_calls == 3, "a show WeTrakr has no id for is not asked for again and again");
  check(new_show_ids(path, scope, 0, &applied) == 0 && applied, "and nothing is sent again for it");
#undef RUN
  unlink(path);
  rmdir(dir);
}

int main(void) {
  char dir[] = "/tmp/wetrakr-history-worker-XXXXXX";
  check(mkdtemp(dir) != NULL, "create isolated worker state directory");
  char origin[256], scope[65], state_path[1200];
  snprintf(origin, sizeof origin, "stremio-user-1");
  check(wetrakr_sync_scope_hash("42", "stremio", origin, scope), "derive stable account/profile scope");
  snprintf(state_path, sizeof state_path, "%s/wetrakr.history.%s.json", dir, scope);
  int started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                             "stremio", origin, dir);
  check(started == 1, "start background watched-history bootstrap");
  WetrakrHistoryWorkerResult result = WETRAKR_HISTORY_WORKER_FAILED;
  char message[256], returned_scope[65];
  size_t movies = 0, episodes = 0, journal = 0;
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "worker completes without blocking the caller");
  check(result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED, "bootstrap completes successfully");
  check(last_playback_changed, "initial bootstrap requests a Playing-list refresh");
  check(!strcmp(returned_scope, scope), "worker reports the isolated scope");
  check(movies == 2 && episodes == 1, "model aggregates movie and episode titles across snapshot and Journal");
  check(journal == 4, "Journal catch-up applies movie play, episode removal, show membership and another movie");
  check(movie_page_calls == 2 && episode_calls == 1 && show_calls == 2 && journal_calls == 2,
        "cursor pagination fetches movie plays, episode plays, watched shows and Journal");
  check(strstr(last_show_url, "after=") != NULL && strstr(last_show_url, "show-cursor%2Fnext") != NULL,
        "watched-show snapshot follows its opaque compact cursor");
  check(strstr(last_movie_url, "after=") != NULL && strstr(last_movie_url, "cursor%2Fnext") != NULL,
        "opaque compact cursor is URL-encoded and reused");
  check(strstr(last_journal_url, "from_date=2026-12-23T12%3A00%3A00.000Z") != NULL &&
        strstr(first_journal_url, "from_date=2026-12-23T12%3A00%3A00.000Z") != NULL,
        "Journal from_date remains fixed across all pages");
  check(journal_calls == 2, "Journal pagination fetches both pages");

  WetrakrHistorySyncState *state = NULL;
  check(wetrakr_history_state_load_file(state_path, scope, &state) == 1,
        "load atomically persisted completed history state");
  if (state) {
    check(state->activity_snapshot.valid &&
          !strcmp(state->activity_snapshot.journal_visible_until, "2026-12-23T12:00:00.000Z"),
          "persist the initial normalized last-activities snapshot for incremental sync");
    check(wetrakr_history_apply_queue_count(state->apply_queue) >= 2,
          "persist validated Journal events in the pending Origin apply queue");
    WetrakrJournalCursor applied_cursor;
    check(!wetrakr_history_apply_queue_cursor(state->apply_queue, &applied_cursor),
          "do not mark Journal events applied before Origin Library acknowledgement");
    cJSON *model = wetrakr_history_model_to_json(state->model);
    const cJSON *movie = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(model, "movies"), "126");
    const cJSON *episode = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(model, "episodes"), "1333953:1:1");
    check(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(movie, "play_count")) == 3,
          "movie aggregate includes both snapshot plays and Journal addition");
    const cJSON *movie_two = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(model, "movies"), "127");
    check(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(movie_two, "play_count")) == 1,
          "second Journal page is applied exactly once");
    check(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(episode, "play_count")) == 0,
          "Journal play removal decrements episode history");
    const cJSON *show = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(model, "shows"), "1333953");
    check(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(show, "watched")),
          "show-level watched membership is retained separately from plays");
    const cJSON *show_two = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(model, "shows"), "1333999");
    check(show_two && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(show_two, "watched")),
          "initial watched/shows snapshot is retained separately from individual plays");
    cJSON_Delete(model);
    wetrakr_history_state_free(state);
  }

  /* The application reads only bounded manifest pages through a worker thread;
     it never opens the durable state file itself. Membership is now exported
     as explicit show/season rows rather than blocking snapshot completion. */
  WetrakrHistoryManifestCursor transfer_cursor = {0}, transfer_next = {0};
  cJSON *manifest = NULL;
  int manifest_done = 0;
  size_t pending_queue = 0;
  int snapshot_applied = 0;
  int transfer_started = wetrakr_history_transfer_export_start(dir, scope, &transfer_cursor, 1, 0);
  check(transfer_started == 1, "start asynchronous manifest export");
  int transfer_result = wait_export(&manifest, &transfer_next, &manifest_done, &pending_queue, &snapshot_applied);
  check(transfer_result == WETRAKR_HISTORY_TRANSFER_OK && cJSON_IsArray(manifest) &&
        cJSON_GetArraySize(manifest) == 1, "export first bounded movie manifest page");
  check(pending_queue > 0, "export reports pending Journal queue size from same state snapshot");
  if (manifest && cJSON_GetArraySize(manifest) == 1)
    check(cJSON_IsString(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(manifest, 0), "kind")) &&
        !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(manifest, 0), "kind")), "movie"),
          "manifest page contains provider-neutral movie summary");
  cJSON_Delete(manifest); manifest = NULL;
  transfer_cursor = transfer_next;
  int saw_episode_manifest = 0, manifest_pages = 1;
  while (!manifest_done && manifest_pages < 16) {
    transfer_started = wetrakr_history_transfer_export_start(dir, scope, &transfer_cursor, 128, 0);
    check(transfer_started == 1, "start next manifest page without main-thread file access");
    transfer_result = wait_export(&manifest, &transfer_next, &manifest_done, &pending_queue,
                                  &snapshot_applied);
    check(transfer_result == WETRAKR_HISTORY_TRANSFER_OK && cJSON_IsArray(manifest),
          "manifest cursor resumes with the next bounded section");
    if (!cJSON_IsArray(manifest)) break;
    const cJSON *row;
    cJSON_ArrayForEach(row, manifest) {
      const char *kind = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "kind"));
      if (kind && !strcmp(kind, "episode")) {
        saw_episode_manifest = 1;
        check(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(row, "ids")),
              "episode manifest includes parent-show external identifiers");
      }
    }
    cJSON_Delete(manifest); manifest = NULL;
    transfer_cursor = transfer_next;
    manifest_pages++;
  }
  check(manifest_done, "manifest export reports completion after movies and episodes");
  check(saw_episode_manifest, "manifest includes episode record after movie section");

  /* Exercise acknowledgement against a copy so later worker regression cases
     can continue to inspect the original pending queue. */
  char ack_dir[] = "/tmp/wetrakr-history-ack-XXXXXX";
  check(mkdtemp(ack_dir) != NULL, "create isolated acknowledgement state directory");
  char ack_path[1200];
  snprintf(ack_path, sizeof ack_path, "%s/wetrakr.history.%s.json", ack_dir, scope);
  state = NULL;
  check(wetrakr_history_state_load_file(state_path, scope, &state) == 1 && state &&
        wetrakr_history_state_save_file(state, ack_path),
        "copy complete state for independent acknowledgement test");
  wetrakr_history_state_free(state);
  check(wetrakr_history_transfer_ack_start(ack_dir, scope, pending_queue, 1) == 1,
        "start worker-owned durable Journal acknowledgement");
  check(wait_ack() == 1, "persist queue acknowledgement on worker thread");
  state = NULL;
  check(wetrakr_history_state_load_file(ack_path, scope, &state) == 1 && state &&
        wetrakr_history_apply_queue_count(state->apply_queue) == 0 && state->library_snapshot_applied,
        "acknowledged queue and applied marker persist after state reload");
  wetrakr_history_state_free(state);
  transfer_cursor = (WetrakrHistoryManifestCursor){0};
  check(wetrakr_history_transfer_export_start(ack_dir, scope, &transfer_cursor, 128, 0) == 1,
        "start export status check for an already-applied snapshot");
  manifest = NULL; transfer_next = (WetrakrHistoryManifestCursor){0};
  transfer_result = wait_export(&manifest, &transfer_next, &manifest_done,
                                &pending_queue, &snapshot_applied);
  check(transfer_result == WETRAKR_HISTORY_TRANSFER_OK && snapshot_applied &&
        manifest_done && cJSON_IsArray(manifest) && cJSON_GetArraySize(manifest) == 0 &&
        pending_queue == 0,
        "already-applied clean snapshot short-circuits without re-exporting Library records");
  cJSON_Delete(manifest);

  /* Once a whole pass was acknowledged, only the titles the waiting events are about are sent; a whole pass sends all,
     and a show's episodes together, in whatever order they were watched */
  {
    FILE *f = fopen(state_path, "rb");
    char *text = calloc(1, 1 << 20);
    check(f && text && fread(text, 1, (1 << 20) - 1, f) > 0, "read the state with its waiting events");
    if (f) fclose(f);
    cJSON *raw = cJSON_Parse(text);
    free(text);
    cJSON *model = cJSON_GetObjectItem(raw, "model"), *mv = cJSON_GetObjectItem(model, "movies"),
          *ep = cJSON_GetObjectItem(model, "episodes");
    check(mv && mv->child && ep && ep->child, "the model has a film and an episode");
    cJSON_AddItemToObject(mv, "777", cJSON_Duplicate(mv->child, 1));
    static const char *const turns[] = { "9001:1:1", "9002:1:1", "9001:1:2", "9002:1:2" };
    for (int i = 0; i < 4; i++) cJSON_AddItemToObject(ep, turns[i], cJSON_Duplicate(ep->child, 1));
    cJSON_ReplaceItemInObject(raw, "library_snapshot_applied", cJSON_CreateTrue());
    cJSON_ReplaceItemInObject(raw, "library_snapshot_all_titles", cJSON_CreateTrue());
    char *out = cJSON_PrintUnformatted(raw);
    f = fopen(ack_path, "wb");
    check(f && out && fputs(out, f) >= 0 && fclose(f) == 0, "a state with titles no event is about");
    free(out);
    cJSON_Delete(raw);
    for (int full = 0; full < 2; full++) {
      int others = 0, wanted = 0, done = 0, pages = 0, mixed = 0;
      WetrakrHistoryManifestCursor at = {0}, after = {0};
      while (!done && pages++ < 16) {
        manifest = NULL;
        check(wetrakr_history_transfer_export_start(ack_dir, scope, &at, 128, full) == 1 &&
              wait_export(&manifest, &after, &done, &pending_queue, &snapshot_applied) == WETRAKR_HISTORY_TRANSFER_OK,
              "a page of the pass");
        const cJSON *row;
        const char *show = NULL;
        cJSON_ArrayForEach(row, manifest) {
          const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(row, "remote_id"));
          if (!strcmp(id, "777") || !strcmp(id, "9001") || !strcmp(id, "9002")) others++;
          else wanted++;
          if (show && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(row, "kind")), "episode") && strcmp(show, id)) mixed = 1;
          show = !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(row, "kind")), "episode") ? id : NULL;
        }
        cJSON_Delete(manifest);
        at = after;
      }
      check(done && wanted > 0 && !mixed, "the titles the events are about are there, one show a page");
      check(others == (full ? 5 : 0), full ? "a whole pass has every title" : "nothing else is gone through again");
      check(pages <= (full ? 4 : 2), "a show is one page, not one for each episode");
    }
    check(pending_queue > 0, "the events wait until acknowledged");
    check(wetrakr_history_transfer_ack_start(ack_dir, scope, pending_queue, 1) == 1 && wait_ack() == 1,
          "a play taken back is acknowledged with the others");
  }

  int before = calls;
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1, "start idempotent check for an already bootstrapped scope");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "already-ready worker completes");
  check(result == WETRAKR_HISTORY_WORKER_ALREADY_READY,
        "completed bootstrap is not downloaded again");
  check(calls == before + 2 && activities_calls == 2,
        "ready-state check reads account identity and current activity markers");
  check(movie_page_calls == 2 && episode_calls == 1 && show_calls == 2,
        "incremental idle check does not refetch compact history snapshots");

  /* A quiet account still needs a periodic visibility checkpoint so daily
     clients do not let the 30-day Journal retention expire. */
  activities_json = "{\"journal_visible_until\":\"2026-12-24T12:00:10.000Z\",\"movies\":{},\"shows\":{},\"episodes\":{}}";
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1 && wait_worker(&result, message, sizeof message, returned_scope,
                                   &movies, &episodes, &journal),
        "start and complete quiet-period cursor checkpoint");
  state = NULL;
  check(wetrakr_history_state_load_file(state_path, scope, &state) == 1 && state &&
        !strcmp(state->journal_cursor.action_at, "2026-12-24T12:00:10.000Z") &&
        !state->journal_cursor.entry_id[0],
        "quiet-period checkpoint advances to visible_until without changing watched markers");
  wetrakr_history_state_free(state);

  int journal_before_incremental = journal_calls;
  activities_json = "{\"journal_visible_until\":\"2026-12-24T12:00:10.000Z\","
                    "\"movies\":{\"last_playback_at\":\"2026-12-24T12:05:00.000Z\"},"
                    "\"shows\":{},\"episodes\":{}}";
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1 && wait_worker(&result, message, sizeof message, returned_scope,
                                   &movies, &episodes, &journal),
        "start playback-marker-only incremental check");
  check(result == WETRAKR_HISTORY_WORKER_ALREADY_READY && last_playback_changed,
        "playback marker change requests Playing-list refresh without Journal work");
  check(journal_calls == journal_before_incremental,
        "playback-only activity does not fetch Journal pages");

  activities_json = "{\"journal_visible_until\":\"2026-12-23T12:00:10.000Z\","
                    "\"movies\":{\"last_tracking_watched_at\":\"2026-12-23T12:00:10.000Z\"},"
                    "\"shows\":{},\"episodes\":{}}";
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1, "start incremental watched-activity check");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "incremental Journal worker completes");
  check(result == WETRAKR_HISTORY_WORKER_ALREADY_READY,
        "incremental Journal cycle preserves READY state");
  check(journal_calls == journal_before_incremental + 2,
        "changed visible watched marker triggers paginated Journal catch-up");
  check(movie_page_calls == 2 && episode_calls == 1 && show_calls == 2,
        "incremental Journal cycle does not redownload compact history");

  scenario = 7; /* the Journal never goes back far enough: asked once more after a fresh read, then left for later */
  movie_page_calls = 0;
  activities_json = "{\"journal_visible_until\":\"2026-12-25T12:00:10.000Z\","
                    "\"movies\":{\"last_tracking_watched_at\":\"2026-12-25T12:00:10.000Z\"},"
                    "\"shows\":{},\"episodes\":{}}";
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1 && wait_worker(&result, message, sizeof message, returned_scope,
                                   &movies, &episodes, &journal),
        "start incremental worker with expired Journal");
  check(result == WETRAKR_HISTORY_WORKER_FAILED && movie_page_calls == 2,
        "an incremental check with an expired Journal reads the whole history again, once");
  scenario = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1 && wait_worker(&result, message, sizeof message, returned_scope,
                                   &movies, &episodes, &journal) &&
        result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED,
        "the next run finishes the fresh history");
  scenario = 8;
  started = wetrakr_history_worker_start("client-test", "token-test", 7, 3,
                                         "stremio", origin, dir);
  check(started == 1 && wait_worker(&result, message, sizeof message, returned_scope,
                                   &movies, &episodes, &journal) &&
        result == WETRAKR_HISTORY_WORKER_FAILED && !returned_scope[0],
        "no account answer: no made-up account, tried again later");
  scenario = 0;

  char dir2[] = "/tmp/wetrakr-history-resume-XXXXXX";
  check(mkdtemp(dir2) != NULL, "create interrupted-bootstrap state directory");
  char state_path2[1200], scope2[65];
  check(wetrakr_sync_scope_hash("42", "stremio", "stremio-resume-user", scope2),
        "derive interrupted-bootstrap scope");
  snprintf(state_path2, sizeof state_path2, "%s/wetrakr.history.%s.json", dir2, scope2);
  scenario = 2; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  first_movie_url[0] = last_movie_url[0] = first_show_url[0] = last_show_url[0] = first_journal_url[0] = last_journal_url[0] = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 8, 3,
      "stremio", "stremio-resume-user", dir2);
  check(started == 1, "start bootstrap that will be interrupted during compact paging");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "interrupted bootstrap returns without hanging");
  check(result == WETRAKR_HISTORY_WORKER_FAILED, "network interruption is reported as failure");
  state = NULL;
  check(wetrakr_history_state_load_file(state_path2, scope2, &state) == 1 &&
        state && state->phase == WETRAKR_HISTORY_SYNC_MOVIES &&
        !strcmp(state->movies_after, "cursor/next"),
        "completed first page and opaque cursor survive interruption");
  wetrakr_history_state_free(state);
  scenario = 3; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  first_movie_url[0] = last_movie_url[0] = first_show_url[0] = last_show_url[0] = first_journal_url[0] = last_journal_url[0] = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 8, 3,
      "stremio", "stremio-resume-user", dir2);
  check(started == 1, "restart interrupted bootstrap");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "resumed bootstrap completes");
  check(result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED,
        "resumed bootstrap reaches ready state");
  check(activities_calls == 0 && movie_page_calls == 1 &&
        strstr(first_movie_url, "after=cursor%2Fnext") != NULL,
        "resume continues from saved cursor without recapturing boundary or redownloading page one");

  char dir3[] = "/tmp/wetrakr-history-expired-XXXXXX";
  check(mkdtemp(dir3) != NULL, "create expired-Journal recovery directory");
  scenario = 4; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  first_movie_url[0] = last_movie_url[0] = first_show_url[0] = last_show_url[0] = first_journal_url[0] = last_journal_url[0] = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 9, 3,
      "stremio", "stremio-expired-user", dir3);
  check(started == 1, "start bootstrap with simulated expired Journal");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "expired-Journal recovery completes");
  check(result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED,
        "expired Journal triggers a safe fresh snapshot rather than a partial checkpoint");
  check(activities_calls == 2 && movie_page_calls == 4 && episode_calls == 2 && journal_calls == 3,
        "expired Journal recovery rebuilds both compact snapshots before catch-up");

  char dir4[] = "/tmp/wetrakr-history-cancel-XXXXXX";
  check(mkdtemp(dir4) != NULL, "create account-switch cancellation directory");
  scenario = 5; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 10, 3,
      "stremio", "stremio-cancel-user", dir4);
  check(started == 1, "start worker for account-switch cancellation test");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "account-switch cancellation returns promptly");
  check(result == WETRAKR_HISTORY_WORKER_CANCELLED && activities_calls == 0,
        "stale account generation stops before creating or fetching scoped history");

  unlink(state_path);
  unlink(state_path2);
  rmdir(dir);
  rmdir(dir2);
  rmdir(dir3);
  rmdir(dir4);
  char dir5[] = "/tmp/wetrakr-history-shows-resume-XXXXXX";
  check(mkdtemp(dir5) != NULL, "create interrupted watched-shows state directory");
  char state_path3[1200], scope3[65];
  check(wetrakr_sync_scope_hash("42", "stremio", "stremio-shows-resume", scope3),
        "derive watched-shows resume scope");
  snprintf(state_path3, sizeof state_path3, "%s/wetrakr.history.%s.json", dir5, scope3);
  scenario = 6; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  first_movie_url[0] = last_movie_url[0] = first_show_url[0] = last_show_url[0] = first_journal_url[0] = last_journal_url[0] = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 10, 3,
      "stremio", "stremio-shows-resume", dir5);
  check(started == 1, "start bootstrap interrupted during watched-shows cursor paging");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "watched-shows interruption returns without hanging");
  check(result == WETRAKR_HISTORY_WORKER_FAILED, "watched-shows network interruption is reported");
  state = NULL;
  check(wetrakr_history_state_load_file(state_path3, scope3, &state) == 1 && state &&
        state->phase == WETRAKR_HISTORY_SYNC_JOURNAL && !state->shows_done &&
        !strcmp(state->shows_after, "show-cursor/next"),
        "watched-shows cursor is persisted before requesting the next page");
  wetrakr_history_state_free(state);
  scenario = 3; calls = activities_calls = movie_page_calls = episode_calls = show_calls = journal_calls = 0;
  first_movie_url[0] = last_movie_url[0] = first_show_url[0] = last_show_url[0] = first_journal_url[0] = last_journal_url[0] = 0;
  started = wetrakr_history_worker_start("client-test", "token-test", 10, 3,
      "stremio", "stremio-shows-resume", dir5);
  check(started == 1, "resume interrupted watched-shows snapshot");
  check(wait_worker(&result, message, sizeof message, returned_scope, &movies, &episodes, &journal),
        "resumed watched-shows snapshot completes");
  check(result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED && show_calls == 1 &&
        first_show_url[0] && strstr(first_show_url, "show-cursor%2Fnext"),
        "resume continues at the saved watched-shows cursor without refetching page one");

  rmdir(dir5);
  new_show_test();
  printf("%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
