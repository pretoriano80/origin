#include "core/wetrakr_history_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int failures;
static void check(int ok, const char *name) {
  printf("%s %s\n", ok ? "ok" : "FAIL", name);
  if (!ok) failures++;
}
static cJSON *parse(const char *s) { return cJSON_Parse(s); }
int main(void) {
  const char *scope = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  const char *other = "1123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  WetrakrHistorySyncState *s = wetrakr_history_state_new(scope);
  check(s != NULL, "create account-scoped history state");
  if (!s) return 1;
  check(wetrakr_history_state_set_boundary(s, "2026-12-23T18:00:00.000Z"),
        "capture bootstrap boundary and initialize Journal cursor");
  cJSON *activity_json = parse("{\"journal_visible_until\":\"2026-12-23T18:00:00.000Z\",\"movies\":{\"last_tracking_watched_at\":\"2026-12-23T17:59:00Z\",\"last_playback_at\":null},\"shows\":{\"last_tracking_watched_at\":null},\"episodes\":{\"last_tracking_watched_at\":\"2026-12-23T17:58:00Z\"}}");
  WetrakrActivitySnapshot activity;
  check(activity_json && wetrakr_activity_snapshot_parse(activity_json, &activity) &&
        wetrakr_history_state_set_activity_snapshot(s, &activity),
        "capture normalized activity markers alongside bootstrap boundary");
  cJSON_Delete(activity_json);
  check(wetrakr_history_state_movies_page(s, "opaque-cursor-1+/="),
        "persist opaque movies cursor after a complete page");
  check(!wetrakr_history_state_episodes_page(s, NULL),
        "reject episodes before movie bootstrap completes");

  cJSON *movie = parse("{\"type\":\"movie\",\"id\":550,\"ids\":{\"tmdb\":550},\"play_id\":\"play-a\",\"watched_at\":\"2026-12-20T10:00:00Z\"}");
  WetrakrHistoryResult applied = wetrakr_history_model_bootstrap_play(s->model, s->seen_play_ids, movie);
  check(applied == WETRAKR_HISTORY_APPLIED, "apply compact bootstrap play");
  cJSON_Delete(movie);
  check(wetrakr_history_seen_count(s->seen_play_ids) == 1, "retain exact play id during catch-up");

  cJSON *pending_event = parse("{\"action_at\":\"2026-12-23T18:01:00Z\",\"entry_id\":\"journal-1\",\"type\":\"movie\",\"action\":\"watched\"}");
  check(pending_event && wetrakr_history_apply_queue_stage(s->apply_queue, pending_event),
        "stage a validated Journal event for later Origin Library application");
  cJSON_Delete(pending_event);
  check(wetrakr_history_apply_queue_count(s->apply_queue) == 1,
        "retain pending Library event separately from fetched Journal cursor");

  cJSON *json = wetrakr_history_state_to_json(s);
  check(json && wetrakr_history_state_validate(json, scope), "serialize and validate complete state");
  check(json && !wetrakr_history_state_validate(json, other), "reject a state from another scope");
  WetrakrHistorySyncState *copy = json ? wetrakr_history_state_from_json(cJSON_Duplicate(json, 1), scope) : NULL;
  check(copy && copy->phase == WETRAKR_HISTORY_SYNC_MOVIES &&
        !strcmp(copy->movies_after, "opaque-cursor-1+/=") &&
        wetrakr_history_seen_count(copy->seen_play_ids) == 1,
        "restore phase, opaque cursor and deduplication set");
  check(copy && wetrakr_history_apply_queue_count(copy->apply_queue) == 1,
        "restore pending Journal-to-Library apply queue after restart");
  check(copy && copy->activity_snapshot.valid &&
        !strcmp(copy->activity_snapshot.marker[WETRAKR_ACTIVITY_WATCHED_MOVIES], "2026-12-23T17:59:00Z"),
        "restore normalized activity markers after restart");
  WetrakrActivitySnapshot changed_activity = copy ? copy->activity_snapshot : activity;
  snprintf(changed_activity.journal_visible_until, sizeof changed_activity.journal_visible_until,
           "%s", "2026-12-23T18:01:00Z");
  check(copy && wetrakr_activity_snapshot_changes(&copy->activity_snapshot, &changed_activity) == 0,
        "moving visibility watermark alone does not trigger an incremental sync");
  const cJSON *restored = copy ? wetrakr_history_model_movie(copy->model, 550) : NULL;
  check(restored && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(restored, "play_count")) == 1,
        "restore compact history aggregate");

  char dir[] = "/tmp/wetrakr-history-state-XXXXXX";
  check(mkdtemp(dir) != NULL, "create temporary persistence directory");
  char path[512];
  snprintf(path, sizeof path, "%s/state.json", dir);
  check(copy && wetrakr_history_state_save_file(copy, path), "atomically persist history state");
  WetrakrHistorySyncState *loaded = NULL;
  check(wetrakr_history_state_load_file(path, scope, &loaded) == 1 && loaded != NULL,
        "load persisted history state");
  check(loaded && wetrakr_history_seen_count(loaded->seen_play_ids) == 1,
        "persisted deduplication set survives restart");
  check(loaded && wetrakr_history_state_movies_page(loaded, NULL) &&
        loaded->phase == WETRAKR_HISTORY_SYNC_EPISODES,
        "finish movie bootstrap only after terminal page");
  check(loaded && wetrakr_history_state_episodes_page(loaded, "opaque-episode-cursor") &&
        !loaded->episodes_done, "persist episode cursor after a complete page");
  check(loaded && wetrakr_history_state_episodes_page(loaded, NULL) &&
        loaded->phase == WETRAKR_HISTORY_SYNC_JOURNAL,
        "enter Journal catch-up only after episode bootstrap completes");
  check(loaded && wetrakr_history_state_shows_page(loaded, "opaque-show-cursor") &&
        !loaded->shows_done, "persist watched-shows cursor after a complete page");
  check(loaded && wetrakr_history_state_shows_page(loaded, NULL) && loaded->shows_done,
        "complete watched-shows snapshot before Journal completion");
  check(loaded && wetrakr_history_state_finish(loaded) &&
        loaded->phase == WETRAKR_HISTORY_SYNC_READY &&
        wetrakr_history_seen_count(loaded->seen_play_ids) == 0,
        "release temporary play-id set after catch-up completes");
  cJSON *legacy = loaded ? wetrakr_history_state_to_json(loaded) : NULL;
  if (legacy) {
    cJSON_DeleteItemFromObjectCaseSensitive(legacy, "shows_after");
    cJSON_DeleteItemFromObjectCaseSensitive(legacy, "shows_started");
    cJSON_DeleteItemFromObjectCaseSensitive(legacy, "shows_done");
    cJSON_ReplaceItemInObjectCaseSensitive(legacy, "schema", cJSON_CreateNumber(1));
    WetrakrHistorySyncState *migrated = wetrakr_history_state_from_json(legacy, scope);
    if (migrated) legacy = NULL; /* from_json consumes the JSON tree on success */
    check(migrated && migrated->phase == WETRAKR_HISTORY_SYNC_JOURNAL && !migrated->shows_done &&
          migrated->model != NULL,
          "migrate a schema-1 READY snapshot to fetch watched-show membership without losing plays");
    wetrakr_history_state_free(migrated);
  } else {
    check(0, "create legacy state for schema migration");
  }
  cJSON_Delete(legacy);
  cJSON *schema4 = loaded ? wetrakr_history_state_to_json(loaded) : NULL;
  if (schema4) {
    cJSON_DeleteItemFromObjectCaseSensitive(schema4, "library_snapshot_applied");
    cJSON_ReplaceItemInObjectCaseSensitive(schema4, "schema", cJSON_CreateNumber(4));
    WetrakrHistorySyncState *migrated4 = wetrakr_history_state_from_json(schema4, scope);
    if (migrated4) schema4 = NULL;
    check(migrated4 && !migrated4->library_snapshot_applied,
          "migrate schema-4 state with Library application safely pending");
    wetrakr_history_state_free(migrated4);
  } else check(0, "create schema-4 migration state");
  cJSON_Delete(schema4);
  for (int all = 0; loaded && all < 2; all++) { /* what an older build applied went to My List's titles alone */
    int was = loaded->library_snapshot_applied;
    loaded->library_snapshot_applied = 1;
    cJSON *mine = wetrakr_history_state_to_json(loaded);
    loaded->library_snapshot_applied = was;
    if (!all) cJSON_DeleteItemFromObjectCaseSensitive(mine, "library_snapshot_all_titles");
    WetrakrHistorySyncState *again = wetrakr_history_state_from_json(mine, scope);
    if (again) mine = NULL;
    check(again && again->library_snapshot_applied == all, "a history applied by an older build is applied again, once");
    wetrakr_history_state_free(again);
    cJSON_Delete(mine);
  }

  WetrakrHistorySyncState *wrong = NULL;
  check(wetrakr_history_state_load_file(path, other, &wrong) == -1 && wrong == NULL,
        "wrong account scope cannot load persisted state");

  FILE *f = fopen(path, "wb");
  if (f) { fputs("{bad json", f); fclose(f); }
  WetrakrHistorySyncState *corrupt = NULL;
  check(wetrakr_history_state_load_file(path, scope, &corrupt) == -1 && corrupt == NULL,
        "reject corrupt persisted state without treating it as empty");
  f = fopen(path, "wb");
  if (f) { fputs("{} garbage", f); fclose(f); }
  check(wetrakr_history_state_load_file(path, scope, &corrupt) == -1 && corrupt == NULL,
        "reject valid JSON followed by trailing garbage");

  wetrakr_history_state_free(corrupt);
  wetrakr_history_state_free(wrong);
  wetrakr_history_state_free(loaded);
  wetrakr_history_state_free(copy);
  cJSON_Delete(json);
  wetrakr_history_state_free(s);
  unlink(path);
  rmdir(dir);
  printf("%d failure(s)\n", failures);
  return failures ? 1 : 0;
}
