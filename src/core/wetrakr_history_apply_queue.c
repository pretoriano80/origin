#include "core/wetrakr_history_apply_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct WetrakrHistoryApplyQueue {
  cJSON *events;
  WetrakrJournalCursor staged_cursor;
  WetrakrJournalCursor applied_cursor;
};

static const cJSON *field(const cJSON *o, const char *name) {
  return cJSON_GetObjectItemCaseSensitive((cJSON *)o, name);
}

static int event_cursor(const cJSON *event, WetrakrJournalCursor *cursor) {
  const cJSON *at = field(event, "action_at");
  const cJSON *id = field(event, "entry_id");
  if (!cJSON_IsString(at) || !at->valuestring ||
      !wetrakr_sync_valid_iso8601(at->valuestring) ||
      !cJSON_IsString(id) || !id->valuestring || !id->valuestring[0] ||
      strlen(id->valuestring) >= sizeof cursor->entry_id) return 0;
  memset(cursor, 0, sizeof *cursor);
  snprintf(cursor->action_at, sizeof cursor->action_at, "%s", at->valuestring);
  snprintf(cursor->entry_id, sizeof cursor->entry_id, "%s", id->valuestring);
  cursor->valid = 1;
  return 1;
}

static int cursor_cmp(const WetrakrJournalCursor *a, const WetrakrJournalCursor *b) {
  if (!a->valid) return b->valid ? -1 : 0;
  if (!b->valid) return 1;
  int64_t am = 0, bm = 0;
  if (!wetrakr_sync_iso8601_to_ms(a->action_at, &am) ||
      !wetrakr_sync_iso8601_to_ms(b->action_at, &bm)) return 0;
  if (am != bm) return am < bm ? -1 : 1;
  int c = strcmp(a->entry_id, b->entry_id);
  return c < 0 ? -1 : c > 0 ? 1 : 0;
}

WetrakrHistoryApplyQueue *wetrakr_history_apply_queue_new(void) {
  WetrakrHistoryApplyQueue *q = calloc(1, sizeof *q);
  if (!q) return NULL;
  q->events = cJSON_CreateArray();
  if (!q->events) { free(q); return NULL; }
  return q;
}

void wetrakr_history_apply_queue_free(WetrakrHistoryApplyQueue *q) {
  if (!q) return;
  cJSON_Delete(q->events);
  free(q);
}

int wetrakr_history_apply_queue_stage(WetrakrHistoryApplyQueue *q, const cJSON *event) {
  if (!q || !cJSON_IsObject(event) ||
      (size_t)cJSON_GetArraySize(q->events) >= WETRAKR_HISTORY_APPLY_QUEUE_MAX) return 0;
  WetrakrJournalCursor next;
  if (!event_cursor(event, &next)) return 0;
  int n = cJSON_GetArraySize(q->events);
  /* The Journal deliberately overlaps reads. A replay may therefore match
   * any still-pending event, not only the queue tail. Already acknowledged
   * events are also harmless replays and must not be re-enqueued. */
  if (q->applied_cursor.valid) {
    int cmp = cursor_cmp(&next, &q->applied_cursor);
    if (cmp <= 0) return cmp == 0 || cmp < 0;
  }
  for (int i = 0; i < n; i++) {
    WetrakrJournalCursor pending;
    if (!event_cursor(cJSON_GetArrayItem(q->events, i), &pending)) return 0;
    int cmp = cursor_cmp(&next, &pending);
    if (cmp == 0) return 1;
  }
  if (q->staged_cursor.valid && cursor_cmp(&next, &q->staged_cursor) < 0) return 0;
  if (n > 0) {
    const cJSON *last = cJSON_GetArrayItem(q->events, n - 1);
    WetrakrJournalCursor prior;
    if (!event_cursor(last, &prior) || cursor_cmp(&next, &prior) <= 0) return 0;
  }
  cJSON *copy = cJSON_Duplicate(event, 1);
  if (!copy || !cJSON_AddItemToArray(q->events, copy)) {
    cJSON_Delete(copy);
    return 0;
  }
  q->staged_cursor = next;
  return 1;
}

cJSON *wetrakr_history_apply_queue_batch(const WetrakrHistoryApplyQueue *q,
                                         size_t max_events) {
  if (!q || !cJSON_IsArray(q->events) || !max_events) return NULL;
  if (max_events > WETRAKR_HISTORY_APPLY_BATCH_MAX)
    max_events = WETRAKR_HISTORY_APPLY_BATCH_MAX;
  cJSON *batch = cJSON_CreateArray();
  if (!batch) return NULL;
  int count = cJSON_GetArraySize(q->events);
  if ((size_t)count > max_events) count = (int)max_events;
  for (int i = 0; i < count; i++) {
    cJSON *copy = cJSON_Duplicate(cJSON_GetArrayItem(q->events, i), 1);
    if (!copy || !cJSON_AddItemToArray(batch, copy)) {
      cJSON_Delete(copy); cJSON_Delete(batch); return NULL;
    }
  }
  return batch;
}

int wetrakr_history_apply_queue_ack(WetrakrHistoryApplyQueue *q, size_t count) {
  if (!q || !cJSON_IsArray(q->events) || count > (size_t)cJSON_GetArraySize(q->events)) return 0;
  /* Validate the complete prefix before changing anything: acknowledgement is
   * an atomic state transition from the caller's point of view. */
  WetrakrJournalCursor acknowledged = q->applied_cursor;
  for (size_t i = 0; i < count; i++) {
    WetrakrJournalCursor current;
    if (!event_cursor(cJSON_GetArrayItem(q->events, (int)i), &current) ||
        (acknowledged.valid && cursor_cmp(&current, &acknowledged) <= 0)) return 0;
    acknowledged = current;
  }
  for (size_t i = 0; i < count; i++) {
    cJSON *first = cJSON_DetachItemFromArray(q->events, 0);
    if (!first) return 0; /* unreachable after prefix validation */
    cJSON_Delete(first);
  }
  q->applied_cursor = acknowledged;
  return 1;
}

size_t wetrakr_history_apply_queue_count(const WetrakrHistoryApplyQueue *q) {
  return q && cJSON_IsArray(q->events) ? (size_t)cJSON_GetArraySize(q->events) : 0;
}
int wetrakr_history_apply_queue_additions_only(const WetrakrHistoryApplyQueue *q) {
  if (!q || !cJSON_IsArray(q->events)) return 0;
  const cJSON *event;
  cJSON_ArrayForEach(event, q->events) {
    const cJSON *category = cJSON_GetObjectItemCaseSensitive(event, "category");
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(event, "status");
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(event, "type");
    const cJSON *play_id = cJSON_GetObjectItemCaseSensitive(event, "play_id");
    if (!cJSON_IsString(category) || strcmp(category->valuestring, "watched") ||
        !cJSON_IsString(status) || !cJSON_IsString(type)) return 0;
    if (!strcmp(type->valuestring, "movie") || !strcmp(type->valuestring, "episode")) {
      /* Aggregate movie/episode imports can represent additions and date
       * corrections. Exact play removals still require the per-play baseline
       * reconciliation and must not be acknowledged by this additive adapter. */
      if ((strcmp(status->valuestring, "added") && strcmp(status->valuestring, "updated")) ||
          !cJSON_IsString(play_id) || !play_id->valuestring || !play_id->valuestring[0]) return 0;
    } else if (!strcmp(type->valuestring, "show") || !strcmp(type->valuestring, "season")) {
      /* Show/season membership is represented by Origin's aired-episode
       * watched flags, not by synthesizing individual play records. Removing
       * membership does not unwatch the underlying individual plays. */
      if (strcmp(status->valuestring, "added") && strcmp(status->valuestring, "removed")) return 0;
      if (cJSON_IsString(play_id) && play_id->valuestring[0]) return 0;
    } else return 0;
  }
  return 1;
}

int wetrakr_history_apply_queue_cursor(const WetrakrHistoryApplyQueue *q,
                                       WetrakrJournalCursor *out) {
  if (!q || !out || !q->applied_cursor.valid) return 0;
  *out = q->applied_cursor;
  return 1;
}

cJSON *wetrakr_history_apply_queue_to_json(const WetrakrHistoryApplyQueue *q) {
  if (!q || !cJSON_IsArray(q->events)) return NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON *events = cJSON_Duplicate(q->events, 1);
  cJSON *cursor = cJSON_CreateObject();
  if (!o || !events || !cursor) goto fail;
  if (!cJSON_AddNumberToObject(o, "schema", 1) ||
      !cJSON_AddItemToObject(o, "events", events)) goto fail;
  events = NULL; /* ownership transferred to o */
  if (!cJSON_AddBoolToObject(cursor, "staged_valid", q->staged_cursor.valid) ||
      !cJSON_AddStringToObject(cursor, "staged_action_at", q->staged_cursor.action_at) ||
      !cJSON_AddStringToObject(cursor, "staged_entry_id", q->staged_cursor.entry_id) ||
      !cJSON_AddBoolToObject(cursor, "applied_valid", q->applied_cursor.valid) ||
      !cJSON_AddStringToObject(cursor, "applied_action_at", q->applied_cursor.action_at) ||
      !cJSON_AddStringToObject(cursor, "applied_entry_id", q->applied_cursor.entry_id) ||
      !cJSON_AddItemToObject(o, "cursor", cursor)) goto fail;
  cursor = NULL; /* ownership transferred to o */
  return o;
fail:
  cJSON_Delete(o);
  cJSON_Delete(events);
  cJSON_Delete(cursor);
  return NULL;
}

static int read_cursor(const cJSON *o, const char *valid_key,
                       const char *at_key, const char *id_key,
                       WetrakrJournalCursor *out) {
  const cJSON *valid = field(o, valid_key), *at = field(o, at_key), *id = field(o, id_key);
  if (!cJSON_IsBool(valid) || !cJSON_IsString(at) || !cJSON_IsString(id)) return 0;
  memset(out, 0, sizeof *out);
  if (!cJSON_IsTrue(valid)) return at->valuestring[0] == 0 && id->valuestring[0] == 0;
  if (!wetrakr_sync_valid_iso8601(at->valuestring) || !id->valuestring[0] ||
      strlen(id->valuestring) >= sizeof out->entry_id) return 0;
  snprintf(out->action_at, sizeof out->action_at, "%s", at->valuestring);
  snprintf(out->entry_id, sizeof out->entry_id, "%s", id->valuestring);
  out->valid = 1;
  return 1;
}

int wetrakr_history_apply_queue_validate_json(const cJSON *json) {
  const cJSON *schema = field(json, "schema"), *events = field(json, "events"),
              *cursor_json = field(json, "cursor");
  WetrakrJournalCursor staged = {0}, applied = {0}, previous = {0};
  if (!cJSON_IsObject(json) || !cJSON_IsNumber(schema) || schema->valuedouble != 1 ||
      !cJSON_IsArray(events) || cJSON_GetArraySize(events) < 0 ||
      (size_t)cJSON_GetArraySize(events) > WETRAKR_HISTORY_APPLY_QUEUE_MAX ||
      !cJSON_IsObject(cursor_json) ||
      !read_cursor(cursor_json, "staged_valid", "staged_action_at", "staged_entry_id", &staged) ||
      !read_cursor(cursor_json, "applied_valid", "applied_action_at", "applied_entry_id", &applied)) return 0;
  const cJSON *event;
  cJSON_ArrayForEach(event, events) {
    WetrakrJournalCursor current;
    if (!cJSON_IsObject(event) || !event_cursor(event, &current) ||
        (previous.valid && cursor_cmp(&current, &previous) <= 0)) return 0;
    previous = current;
  }
  if (previous.valid && (!staged.valid || cursor_cmp(&previous, &staged) != 0)) return 0;
  if (!previous.valid && staged.valid && (!applied.valid || cursor_cmp(&staged, &applied) != 0)) return 0;
  if (applied.valid && staged.valid && cursor_cmp(&applied, &staged) > 0) return 0;
  if (applied.valid && previous.valid && cursor_cmp(&applied, &previous) >= 0) return 0;
  return 1;
}

WetrakrHistoryApplyQueue *wetrakr_history_apply_queue_from_json(const cJSON *json) {
  if (!wetrakr_history_apply_queue_validate_json(json)) return NULL;
  WetrakrHistoryApplyQueue *q = wetrakr_history_apply_queue_new();
  if (!q) return NULL;
  cJSON_Delete(q->events);
  q->events = cJSON_Duplicate(field(json, "events"), 1);
  if (!q->events) { wetrakr_history_apply_queue_free(q); return NULL; }
  const cJSON *cursor = field(json, "cursor");
  if (!read_cursor(cursor, "staged_valid", "staged_action_at", "staged_entry_id", &q->staged_cursor) ||
      !read_cursor(cursor, "applied_valid", "applied_action_at", "applied_entry_id", &q->applied_cursor)) {
    wetrakr_history_apply_queue_free(q); return NULL;
  }
  return q;
}
