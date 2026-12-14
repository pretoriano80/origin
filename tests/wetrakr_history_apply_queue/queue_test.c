#include "core/wetrakr_history_apply_queue.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *event(const char *at, const char *id) {
  cJSON *o = cJSON_CreateObject();
  assert(o);
  assert(cJSON_AddStringToObject(o, "action_at", at));
  assert(cJSON_AddStringToObject(o, "entry_id", id));
  assert(cJSON_AddStringToObject(o, "category", "watched"));
  return o;
}

int main(void) {
  WetrakrHistoryApplyQueue *q = wetrakr_history_apply_queue_new();
  assert(q);
  assert(wetrakr_history_apply_queue_additions_only(q));
  cJSON *add = event("2026-12-24T09:00:00.000Z", "add-movie");
  assert(cJSON_AddStringToObject(add, "status", "added"));
  assert(cJSON_AddStringToObject(add, "type", "movie"));
  assert(cJSON_AddStringToObject(add, "play_id", "play-1"));
  WetrakrHistoryApplyQueue *additions = wetrakr_history_apply_queue_new();
  assert(additions && wetrakr_history_apply_queue_stage(additions, add));
  assert(wetrakr_history_apply_queue_additions_only(additions));
  cJSON *updated = event("2026-12-24T09:00:00.500Z", "update-movie");
  assert(cJSON_AddStringToObject(updated, "status", "updated"));
  assert(cJSON_AddStringToObject(updated, "type", "movie"));
  assert(cJSON_AddStringToObject(updated, "play_id", "play-1"));
  assert(wetrakr_history_apply_queue_stage(additions, updated));
  assert(wetrakr_history_apply_queue_additions_only(additions));
  wetrakr_history_apply_queue_free(additions);
  additions = wetrakr_history_apply_queue_new();
  cJSON *membership = event("2026-12-24T09:00:00.750Z", "show-membership");
  assert(cJSON_AddStringToObject(membership, "status", "added"));
  assert(cJSON_AddStringToObject(membership, "type", "show"));
  assert(wetrakr_history_apply_queue_stage(additions, membership));
  assert(wetrakr_history_apply_queue_additions_only(additions));
  wetrakr_history_apply_queue_free(additions);
  additions = wetrakr_history_apply_queue_new();
  cJSON *season_removed = event("2026-12-24T09:00:00.900Z", "season-membership-removed");
  assert(cJSON_AddStringToObject(season_removed, "status", "removed"));
  assert(cJSON_AddStringToObject(season_removed, "type", "season"));
  assert(wetrakr_history_apply_queue_stage(additions, season_removed));
  assert(wetrakr_history_apply_queue_additions_only(additions));
  wetrakr_history_apply_queue_free(additions);
  cJSON_Delete(season_removed);
  cJSON_Delete(membership);
  additions = wetrakr_history_apply_queue_new();
  assert(additions && wetrakr_history_apply_queue_stage(additions, add));
  cJSON *removed = event("2026-12-24T09:00:01.000Z", "remove-movie");
  assert(cJSON_AddStringToObject(removed, "status", "removed"));
  assert(cJSON_AddStringToObject(removed, "type", "movie"));
  assert(cJSON_AddStringToObject(removed, "play_id", "play-1"));
  assert(wetrakr_history_apply_queue_stage(additions, removed));
  assert(!wetrakr_history_apply_queue_additions_only(additions));
  wetrakr_history_apply_queue_free(additions);
  cJSON_Delete(add); cJSON_Delete(updated); cJSON_Delete(removed);
  cJSON *a = event("2026-12-24T10:00:00.000Z", "evt-1");
  cJSON *b = event("2026-12-24T10:00:01.000Z", "evt-2");
  assert(wetrakr_history_apply_queue_stage(q, a));
  assert(wetrakr_history_apply_queue_stage(q, a)); /* retry is idempotent */
  assert(wetrakr_history_apply_queue_stage(q, b));
  assert(wetrakr_history_apply_queue_stage(q, a)); /* five-second overlap can replay an earlier pending row */
  assert(wetrakr_history_apply_queue_count(q) == 2);
  cJSON *batch = wetrakr_history_apply_queue_batch(q, 1);
  assert(batch && cJSON_GetArraySize(batch) == 1);
  cJSON_Delete(batch);
  cJSON *saved = wetrakr_history_apply_queue_to_json(q);
  assert(saved && wetrakr_history_apply_queue_validate_json(saved));
  WetrakrHistoryApplyQueue *restored = wetrakr_history_apply_queue_from_json(saved);
  assert(restored && wetrakr_history_apply_queue_count(restored) == 2);
  cJSON_Delete(saved);
  saved = NULL;
  assert(wetrakr_history_apply_queue_ack(restored, 1));
  assert(wetrakr_history_apply_queue_count(restored) == 1);
  WetrakrJournalCursor cursor;
  assert(wetrakr_history_apply_queue_cursor(restored, &cursor));
  assert(cursor.valid && !strcmp(cursor.entry_id, "evt-1"));
  assert(wetrakr_history_apply_queue_stage(restored, a)); /* replay below applied cursor is ignored */
  assert(wetrakr_history_apply_queue_count(restored) == 1);
  saved = wetrakr_history_apply_queue_to_json(restored);
  assert(saved && wetrakr_history_apply_queue_validate_json(saved));
  assert(wetrakr_history_apply_queue_ack(restored, 1));
  assert(wetrakr_history_apply_queue_count(restored) == 0);
  assert(wetrakr_history_apply_queue_cursor(restored, &cursor));
  assert(!strcmp(cursor.entry_id, "evt-2"));
  cJSON_Delete(saved);
  cJSON_Delete(a); cJSON_Delete(b);
  wetrakr_history_apply_queue_free(restored);
  wetrakr_history_apply_queue_free(q);
  puts("all watched-history apply queue tests passed");
  return 0;
}
