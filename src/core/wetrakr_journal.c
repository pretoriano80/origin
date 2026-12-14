#include "core/wetrakr_journal.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <limits.h>

static const cJSON *field(const cJSON *o, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(o, key);
}

static int copy_required_string(const cJSON *o, const char *key,
                                size_t cap, const char **out) {
  const cJSON *v = field(o, key);
  if (!cJSON_IsString(v) || !v->valuestring || !v->valuestring[0] ||
      strlen(v->valuestring) >= cap) return 0;
  if (out) *out = v->valuestring;
  return 1;
}

static int positive_integer(const cJSON *o, const char *key, int64_t *out) {
  const cJSON *v = field(o, key);
  if (!cJSON_IsNumber(v) || v->valuedouble < 1.0 ||
      v->valuedouble > 9007199254740991.0 ||
      v->valuedouble != (double)(int64_t)v->valuedouble) return 0;
  if (out) *out = (int64_t)v->valuedouble;
  return 1;
}

static int nonnegative_integer(const cJSON *o, const char *key, int *out) {
  const cJSON *v = field(o, key);
  if (!cJSON_IsNumber(v) || v->valuedouble < 0.0 ||
      v->valuedouble > 2147483647.0 ||
      v->valuedouble != (double)(int)v->valuedouble) return 0;
  if (out) *out = (int)v->valuedouble;
  return 1;
}

WetrakrJournalParseResult wetrakr_journal_watched_parse(
    const cJSON *entry, WetrakrWatchedJournalEntry *out) {
  if (!cJSON_IsObject(entry)) return WETRAKR_JOURNAL_INVALID;
  const cJSON *category = field(entry, "category");
  if (!cJSON_IsString(category) || !category->valuestring)
    return WETRAKR_JOURNAL_INVALID;
  if (strcmp(category->valuestring, "watched")) return WETRAKR_JOURNAL_IGNORED;

  WetrakrWatchedJournalEntry next;
  memset(&next, 0, sizeof next);
  next.season_number = -1;
  next.episode_number = -1;
  if (!copy_required_string(entry, "entry_id", WETRAKR_JOURNAL_ENTRY_ID_CAP, &next.entry_id) ||
      !copy_required_string(entry, "action_at", WETRAKR_SYNC_STAMP_CAP, &next.action_at) ||
      !wetrakr_sync_valid_iso8601(next.action_at) ||
      !copy_required_string(entry, "status", 24, &next.status) ||
      !positive_integer(entry, "id", &next.id)) return WETRAKR_JOURNAL_INVALID;

  if (strcmp(next.status, "added") && strcmp(next.status, "updated") &&
      strcmp(next.status, "removed")) return WETRAKR_JOURNAL_INVALID;

  const cJSON *type = field(entry, "type");
  if (!cJSON_IsString(type) || !type->valuestring) return WETRAKR_JOURNAL_INVALID;
  if (!strcmp(type->valuestring, "movie")) {
    next.kind = WETRAKR_WATCHED_MOVIE_PLAY;
  } else if (!strcmp(type->valuestring, "episode")) {
    next.kind = WETRAKR_WATCHED_EPISODE_PLAY;
    if (!positive_integer(entry, "media_id", &next.show_id) ||
        !nonnegative_integer(entry, "season_number", &next.season_number) ||
        !nonnegative_integer(entry, "number", &next.episode_number) ||
        next.episode_number < 1) return WETRAKR_JOURNAL_INVALID;
  } else if (!strcmp(type->valuestring, "show")) {
    next.kind = WETRAKR_WATCHED_SHOW_MEMBERSHIP;
    if (strcmp(next.status, "added") && strcmp(next.status, "removed"))
      return WETRAKR_JOURNAL_INVALID;
  } else if (!strcmp(type->valuestring, "season")) {
    next.kind = WETRAKR_WATCHED_SEASON_MEMBERSHIP;
    if (!positive_integer(entry, "media_id", &next.show_id) ||
        !nonnegative_integer(entry, "number", &next.season_number) ||
        (strcmp(next.status, "added") && strcmp(next.status, "removed")))
      return WETRAKR_JOURNAL_INVALID;
  } else {
    return WETRAKR_JOURNAL_UNSUPPORTED;
  }

  if (next.kind == WETRAKR_WATCHED_MOVIE_PLAY ||
      next.kind == WETRAKR_WATCHED_EPISODE_PLAY) {
    if (!copy_required_string(entry, "play_id", WETRAKR_JOURNAL_ENTRY_ID_CAP, &next.play_id))
      return WETRAKR_JOURNAL_INVALID;
    const cJSON *unknown = field(entry, "watched_at_unknown");
    if (unknown && !cJSON_IsBool(unknown)) return WETRAKR_JOURNAL_INVALID;
    next.watched_at_unknown = cJSON_IsTrue(unknown);
    const cJSON *watched = field(entry, "watched_at");
    if (watched) {
      if (!cJSON_IsString(watched) || !watched->valuestring ||
          !wetrakr_sync_valid_iso8601(watched->valuestring)) return WETRAKR_JOURNAL_INVALID;
      next.watched_at = watched->valuestring;
    } else if (strcmp(next.status, "removed") && !next.watched_at_unknown) {
      return WETRAKR_JOURNAL_INVALID;
    }
  }

  const cJSON *ids = field(entry, "ids");
  if (ids && !cJSON_IsObject(ids)) return WETRAKR_JOURNAL_INVALID;
  next.ids = ids;
  const cJSON *title = field(entry, "title");
  if (title && !cJSON_IsString(title)) return WETRAKR_JOURNAL_INVALID;
  next.title = cJSON_IsString(title) ? title->valuestring : NULL;
  if (out) *out = next;
  return WETRAKR_JOURNAL_READY;
}

static int read_entry_tuple(const cJSON *entry, const char **action_at,
                            const char **entry_id, int64_t *action_ms) {
  const cJSON *at = field(entry, "action_at");
  const cJSON *id = field(entry, "entry_id");
  if (!cJSON_IsString(at) || !cJSON_IsString(id) || !id->valuestring ||
      !wetrakr_sync_iso8601_to_ms(at->valuestring, action_ms)) return 0;
  *action_at = at->valuestring;
  *entry_id = id->valuestring;
  return 1;
}

int wetrakr_journal_entry_compare(const cJSON *a, const cJSON *b) {
  const char *aa, *ai, *ba, *bi;
  int64_t am, bm;
  if (!read_entry_tuple(a, &aa, &ai, &am) || !read_entry_tuple(b, &ba, &bi, &bm))
    return INT_MIN;
  (void)aa; (void)ba;
  if (am < bm) return -1;
  if (am > bm) return 1;
  int c = strcmp(ai, bi);
  return c < 0 ? -1 : c > 0 ? 1 : 0;
}

int wetrakr_journal_cursor_load(const cJSON *json, WetrakrJournalCursor *out) {
  if (!out || !cJSON_IsObject(json)) return 0;
  WetrakrJournalCursor next;
  memset(&next, 0, sizeof next);
  const cJSON *valid = field(json, "valid");
  if (!cJSON_IsBool(valid)) return 0;
  if (!cJSON_IsTrue(valid)) { *out = next; return 1; }
  const cJSON *at = field(json, "action_at");
  const cJSON *id = field(json, "entry_id");
  if (!cJSON_IsString(at) || !wetrakr_sync_valid_iso8601(at->valuestring) ||
      strlen(at->valuestring) >= sizeof next.action_at ||
      !cJSON_IsString(id) || !id->valuestring || strlen(id->valuestring) >= sizeof next.entry_id)
    return 0;
  snprintf(next.action_at, sizeof next.action_at, "%s", at->valuestring);
  snprintf(next.entry_id, sizeof next.entry_id, "%s", id->valuestring);
  next.valid = 1;
  *out = next;
  return 1;
}

int wetrakr_journal_cursor_save_json(const WetrakrJournalCursor *cursor, cJSON *json) {
  if (!cursor || !json || !cJSON_IsObject(json)) return 0;
  if (cursor->valid && (!wetrakr_sync_valid_iso8601(cursor->action_at) ||
      strlen(cursor->entry_id) >= sizeof cursor->entry_id)) return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(json, "valid");
  cJSON_DeleteItemFromObjectCaseSensitive(json, "action_at");
  cJSON_DeleteItemFromObjectCaseSensitive(json, "entry_id");
  if (!cJSON_AddBoolToObject(json, "valid", cursor->valid ? 1 : 0)) return 0;
  if (!cursor->valid) return 1;
  return cJSON_AddStringToObject(json, "action_at", cursor->action_at) != NULL &&
         cJSON_AddStringToObject(json, "entry_id", cursor->entry_id) != NULL;
}

int wetrakr_journal_cursor_should_apply(const WetrakrJournalCursor *cursor,
                                        const cJSON *entry) {
  if (!cursor || !cursor->valid) return 1;
  const char *at, *id;
  int64_t event_ms, cursor_ms;
  if (!read_entry_tuple(entry, &at, &id, &event_ms) ||
      !wetrakr_sync_iso8601_to_ms(cursor->action_at, &cursor_ms)) return 0;
  if (event_ms < cursor_ms) return 0;
  if (event_ms > cursor_ms) return 1;
  /* An empty entry_id marks a visibility watermark, not an event tuple. The
   * API's from_date is exclusive, so equal-time rows must remain excluded. */
  if (!cursor->entry_id[0]) return 0;
  return strcmp(id, cursor->entry_id) > 0;
}

int wetrakr_journal_cursor_advance(WetrakrJournalCursor *cursor,
                                   const cJSON *entry) {
  if (!cursor || !cJSON_IsObject(entry)) return 0;
  const char *at, *id;
  int64_t ms;
  if (!read_entry_tuple(entry, &at, &id, &ms) || strlen(at) >= sizeof cursor->action_at ||
      strlen(id) >= sizeof cursor->entry_id) return 0;
  if (cursor->valid && !wetrakr_journal_cursor_should_apply(cursor, entry)) return 1;
  (void)ms;
  snprintf(cursor->action_at, sizeof cursor->action_at, "%s", at);
  snprintf(cursor->entry_id, sizeof cursor->entry_id, "%s", id);
  cursor->valid = 1;
  return 1;
}

int wetrakr_journal_cursor_request_from(const WetrakrJournalCursor *cursor,
                                        unsigned overlap_seconds,
                                        char *out, size_t cap) {
  if (!cursor || !cursor->valid || !out || !cap ||
      !wetrakr_sync_valid_iso8601(cursor->action_at)) return 0;
  if (!cursor->entry_id[0] || !overlap_seconds) {
    if (strlen(cursor->action_at) >= cap) return 0;
    memcpy(out, cursor->action_at, strlen(cursor->action_at) + 1);
    return 1;
  }
  int64_t ms;
  if (!wetrakr_sync_iso8601_to_ms(cursor->action_at, &ms)) return 0;
  int64_t delta = (int64_t)overlap_seconds * 1000;
  ms = ms > INT64_MIN + delta ? ms - delta : INT64_MIN;
  time_t seconds = (time_t)(ms / 1000);
  int millis = (int)(ms % 1000);
  if (millis < 0) { millis += 1000; seconds--; }
  struct tm tmv;
  if (!gmtime_r(&seconds, &tmv)) return 0;
  int n = snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                   tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                   tmv.tm_hour, tmv.tm_min, tmv.tm_sec, millis);
  return n > 0 && (size_t)n < cap;
}

int wetrakr_journal_cursor_set_visible(WetrakrJournalCursor *cursor,
                                       const char *visible_until) {
  if (!cursor || !wetrakr_sync_valid_iso8601(visible_until) ||
      strlen(visible_until) >= sizeof cursor->action_at) return 0;
  memset(cursor, 0, sizeof *cursor);
  snprintf(cursor->action_at, sizeof cursor->action_at, "%s", visible_until);
  cursor->valid = 1;
  return 1;
}
