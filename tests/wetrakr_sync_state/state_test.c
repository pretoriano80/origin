#include "core/wetrakr_sync_state.h"
#include "core/wetrakr_account_id.h"
#include "core/wetrakr_sync_scope.h"
#include "core/wetrakr_request_id.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static int fails;
static void check(int ok, const char *name) {
  printf("%s %s\n", ok ? "ok" : "FAIL", name);
  if (!ok) fails++;
}
static cJSON *parse(const char *s) { return cJSON_Parse(s); }


static void test_snapshot_kept(void) {
  cJSON *j = parse("{\"journal_visible_until\":\"2026-12-24T12:00:10.000Z\","
                   "\"movies\":{\"last_tracking_watched_at\":\"2026-12-01T00:00:00.000Z\"},"
                   "\"shows\":{},\"episodes\":{\"last_tracking_watched_at\":\"2026-12-24T00:00:00.000Z\"}}");
  WetrakrActivitySnapshot now, kept;
  check(wetrakr_activity_snapshot_parse(j, &now), "films and episodes with a stamp each");
  cJSON *saved = wetrakr_activity_snapshot_to_json(&now);
  check(wetrakr_activity_snapshot_from_json(saved, &kept) && !wetrakr_activity_snapshot_changes(&kept, &now),
        "kept and read back, nothing has changed");
  cJSON *old = cJSON_CreateObject(), *e;
  cJSON_ArrayForEach(e, saved) if (!strchr(e->string, '.')) cJSON_AddItemToObject(old, e->string, cJSON_Duplicate(e, 1));
  check(wetrakr_activity_snapshot_from_json(old, &kept) && wetrakr_activity_snapshot_changes(&kept, &now),
        "one an older version kept is still read, and looks like a change once");
  cJSON_Delete(old); cJSON_Delete(saved); cJSON_Delete(j);
}

static void test_account_and_scope(void) {
  char id[128], a[65], b[65], c[65], d[65], req1[65], req2[65];
  cJSON *j = parse("{\"user\":{\"id\":42},\"id\":99}");
  check(j && wetrakr_account_id_from_settings(j, id, sizeof id) && !strcmp(id, "42"),
        "prefer authenticated user.id from account settings");
  cJSON_Delete(j);
  j = parse("{\"id\":\"acct-legacy\"}");
  check(j && wetrakr_account_id_from_settings(j, id, sizeof id) && !strcmp(id, "acct-legacy"),
        "accept root account id compatibility form");
  cJSON_Delete(j);
  j = parse("{\"user\":{\"id\":1.5}}");
  check(j && !wetrakr_account_id_from_settings(j, id, sizeof id), "reject non-integral account id");
  cJSON_Delete(j);
  check(wetrakr_sync_scope_hash("42", "nuvio", "owner#profile-1", a), "create Nuvio profile scope");
  check(wetrakr_sync_scope_hash("42", "nuvio", "owner#profile-1", b) && !strcmp(a, b),
        "scope hash is stable");
  check(wetrakr_sync_scope_hash("43", "nuvio", "owner#profile-1", c) && strcmp(a, c),
        "different WeTrakr accounts have isolated scopes");
  check(wetrakr_sync_scope_hash("42", "nuvio", "owner#profile-2", d) && strcmp(a, d),
        "different Origin profiles have isolated scopes");
  check(!wetrakr_sync_scope_hash("", "nuvio", "owner#profile-1", d), "reject empty WeTrakr identity");
  check(wetrakr_request_id("1", "42", "{\"watched\":true}", req1) &&
        wetrakr_request_id("1", "42", "{\"watched\":true}", req2) && !strcmp(req1, req2),
        "stable idempotency key for an exact retry");
  check(wetrakr_request_id("1", "42", "{\"watched\":false}", req2) && strcmp(req1, req2),
        "different write body receives a different idempotency key");
  check(wetrakr_request_id("2", "42", "{\"watched\":true}", req2) && strcmp(req1, req2),
        "same body, different queue item receives a different idempotency key");
}

int main(void) {
  test_snapshot_kept();
  const char *a = "{\"journal_visible_until\":\"2026-12-23T10:00:00.000Z\",\"movies\":{\"last_tracking_planning_at\":\"2026-12-22T10:00:00Z\",\"last_tracking_watched_at\":\"2026-12-21T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-20T10:00:00Z\",\"last_playback_at\":\"2026-12-19T10:00:00Z\"},\"shows\":{\"last_tracking_planning_at\":\"2026-12-18T10:00:00Z\",\"last_tracking_watched_at\":\"2026-12-17T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-16T10:00:00Z\",\"last_tracking_hold_at\":\"2026-12-15T10:00:00Z\"},\"episodes\":{\"last_tracking_watched_at\":\"2026-12-13T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-12T10:00:00Z\",\"last_playback_at\":\"2026-12-11T10:00:00Z\"}}";
  const char *watermark = "{\"journal_visible_until\":\"2026-12-23T10:00:05.000Z\",\"movies\":{\"last_tracking_planning_at\":\"2026-12-22T10:00:00Z\",\"last_tracking_watched_at\":\"2026-12-21T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-20T10:00:00Z\",\"last_playback_at\":\"2026-12-19T10:00:00Z\"},\"shows\":{\"last_tracking_planning_at\":\"2026-12-18T10:00:00Z\",\"last_tracking_watched_at\":\"2026-12-17T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-16T10:00:00Z\",\"last_tracking_hold_at\":\"2026-12-15T10:00:00Z\"},\"episodes\":{\"last_tracking_watched_at\":\"2026-12-13T10:00:00Z\",\"last_tracking_removed_at\":\"2026-12-12T10:00:00Z\",\"last_playback_at\":\"2026-12-11T10:00:00Z\"}}";
  WetrakrActivitySnapshot old, next;
  cJSON *j = parse(a);
  check(j && wetrakr_activity_snapshot_parse(j, &old), "parse complete activity snapshot");
  cJSON_Delete(j);
  j = parse(watermark);
  check(j && wetrakr_activity_snapshot_parse(j, &next), "parse snapshot with advanced watermark");
  check(wetrakr_activity_snapshot_changes(&old, &next) == 0, "journal_visible_until alone does not trigger a sync");
  cJSON_Delete(j);

  j = parse(a);
  cJSON *movies = cJSON_GetObjectItemCaseSensitive(j, "movies");
  cJSON_ReplaceItemInObjectCaseSensitive(movies, "last_playback_at", cJSON_CreateString("2026-12-23T10:00:01Z"));
  cJSON_ReplaceItemInObjectCaseSensitive(j, "journal_visible_until", cJSON_CreateString("2026-12-23T10:00:05Z"));
  check(j && wetrakr_activity_snapshot_parse(j, &next), "parse snapshot with changed playback marker");
  uint32_t changes = wetrakr_activity_snapshot_changes(&old, &next);
  check(changes == (UINT32_C(1) << WETRAKR_ACTIVITY_PLAYBACK_MOVIES), "detect only changed playback marker");
  cJSON_Delete(j);
  check(wetrakr_activity_snapshot_changes(NULL, &old) == ((UINT32_C(1) << WETRAKR_ACTIVITY_COUNT) - 1),
        "new scope requests a full relevant bootstrap");
  j = parse("{\"journal_visible_until\":\"2026-12-23T10:00:05Z\",\"shows\":{\"last_tracking_paused_at\":\"2026-12-22T10:00:00Z\"}}");
  check(j && wetrakr_activity_snapshot_parse(j, &next) &&
        !strcmp(next.marker[WETRAKR_ACTIVITY_HOLD_SHOWS], "2026-12-22T10:00:00Z"),
        "accept legacy paused marker as the documented hold alias");
  cJSON_Delete(j);

  j = parse("{\"journal_visible_until\":\"2026-12-23T10:00:05Z\",\"movies\":{\"last_tracking_watched_at\":17}}");
  check(j && !wetrakr_activity_snapshot_parse(j, &next), "reject non-string activity marker");
  cJSON_Delete(j);
  check(!wetrakr_sync_valid_iso8601("2026-12-23T10:00:00"), "reject timestamp without timezone");
  check(!wetrakr_sync_valid_iso8601("2026-02-30T10:00:00Z"), "reject impossible calendar date");
  check(!wetrakr_sync_valid_iso8601("2026-12-23T25:00:00Z"), "reject impossible clock time");
  check(wetrakr_sync_valid_iso8601("2026-12-23T10:00:00.123+02:00"), "accept fractional timestamp with offset");
  int64_t parsed_ms = 0;
  check(wetrakr_sync_iso8601_to_ms("2026-12-23T12:00:00.250+02:00", &parsed_ms) &&
        parsed_ms == 1798020000250LL, "normalize offset timestamp to UTC milliseconds");
  check(wetrakr_sync_iso8601_to_ms("2026-12-23t10:00:00z", &parsed_ms),
        "accept lowercase ISO-8601 separators consistently");
  j = parse("{\"journal_visible_until\":\"2026-12-23T10:00:00Z\",\"movies\":{\"last_tracking_watched_at\":\"2026-12-23T10:00:05Z\"},\"episodes\":{\"last_playback_at\":\"2026-12-23T09:59:59Z\"}}");
  check(j && wetrakr_activity_snapshot_parse(j, &next), "parse marker visibility boundary snapshot");
  uint32_t unsettled = wetrakr_activity_unsettled(&next,
      (UINT32_C(1) << WETRAKR_ACTIVITY_WATCHED_MOVIES) | (UINT32_C(1) << WETRAKR_ACTIVITY_PLAYBACK_EPISODES));
  check(unsettled == (UINT32_C(1) << WETRAKR_ACTIVITY_WATCHED_MOVIES),
        "hold only activity markers newer than Journal visibility");
  cJSON_Delete(j);
  char checkpoint[48];
  check(wetrakr_journal_next_checkpoint(NULL, "2026-12-23T10:00:20Z", "2026-12-23T10:00:25Z", 10,
                                        checkpoint, sizeof checkpoint) &&
        !strcmp(checkpoint, "2026-12-23T10:00:10.000Z"), "checkpoint with bounded Journal overlap");
  check(wetrakr_journal_next_checkpoint("2026-12-23T10:00:12Z", "2026-12-23T10:00:20Z",
                                        "2026-12-23T10:00:25Z", 10, checkpoint, sizeof checkpoint) &&
        !strcmp(checkpoint, "2026-12-23T10:00:12Z"), "never move Journal checkpoint backwards");
  check(wetrakr_journal_next_checkpoint(NULL, NULL, "2026-12-23T10:00:25Z", 10,
                                        checkpoint, sizeof checkpoint) &&
        !strcmp(checkpoint, "2026-12-23T10:00:25.000Z"), "empty Journal advances to visible_until");

  j = parse("{\"retention_days\":30,\"visible_until\":\"2026-12-23T10:00:05Z\",\"journal\":[{\"entry_id\":\"e1\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00Z\",\"type\":\"movie\",\"id\":123,\"play_id\":\"p1\"},{\"entry_id\":\"e2\",\"category\":\"planning\",\"status\":\"removed\",\"action_at\":\"2026-12-23T10:00:01Z\",\"type\":\"movie\",\"id\":123}]}");
  WetrakrJournalPage page;
  check(j && wetrakr_journal_page_validate(j, &page), "validate journal page with watched and planning rows");
  check(j && page.count == 2 && page.retention_days == 30, "expose journal page metadata without copying rows");
  cJSON_Delete(j);
  j = parse("{\"retention_days\":30,\"visible_until\":\"2026-12-23T10:00:05Z\",\"journal\":[]}");
  check(j && wetrakr_journal_page_validate(j, &page) && page.count == 0, "accept empty journal page");
  cJSON_Delete(j);
  j = parse("{\"retention_days\":30,\"visible_until\":\"2026-12-23T10:00:05Z\",\"journal\":[{\"entry_id\":\"e2\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:01Z\",\"type\":\"movie\",\"id\":123},{\"entry_id\":\"e1\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00Z\",\"type\":\"movie\",\"id\":123}]}");
  check(j && !wetrakr_journal_page_validate(j, &page), "reject Journal page not ordered by action_at and entry_id");
  cJSON_Delete(j);
  j = parse("{\"retention_days\":30,\"visible_until\":\"2026-12-23T10:00:05Z\",\"journal\":[{\"entry_id\":\"e2\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00Z\",\"type\":\"movie\",\"id\":123},{\"entry_id\":\"e1\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00Z\",\"type\":\"movie\",\"id\":123}]}");
  check(j && !wetrakr_journal_page_validate(j, &page), "reject same-timestamp Journal rows with reversed entry_id order");
  cJSON_Delete(j);

  j = parse("{\"retention_days\":30,\"visible_until\":\"2026-12-23T10:00:05Z\",\"journal\":[{\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00Z\",\"type\":\"movie\"}]}");
  check(j && !wetrakr_journal_page_validate(j, &page), "reject journal row without stable entry_id");
  cJSON_Delete(j);
  j = parse("{\"retention_days\":30,\"visible_until\":\"bad\",\"journal\":[]}");
  check(j && !wetrakr_journal_page_validate(j, &page), "reject malformed journal visibility watermark");
  cJSON_Delete(j);

  test_account_and_scope();
  printf("%d failure(s)\n", fails);
  return fails ? 1 : 0;
}
