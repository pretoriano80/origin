#include "core/wetrakr_sync_state.h"
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <stdio.h>
#include <stdint.h>

static const struct {
  const char *section;
  const char *field;
} activity_fields[WETRAKR_ACTIVITY_COUNT] = {
    {"movies", "last_tracking_planning_at"},
    {"shows", "last_tracking_planning_at"},
    {"movies", "last_tracking_watched_at"},
    {"shows", "last_tracking_watched_at"},
    {"episodes", "last_tracking_watched_at"},
    {"movies", "last_tracking_removed_at"},
    {"shows", "last_tracking_removed_at"},
    {"episodes", "last_tracking_removed_at"},
    {"movies", "last_playback_at"},
    {"episodes", "last_playback_at"},
    {"shows", "last_tracking_hold_at"},
};

static int digits(const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) if (!isdigit((unsigned char)s[i])) return 0;
  return 1;
}

int wetrakr_sync_valid_iso8601(const char *s) {
  if (!s || strlen(s) < 20) return 0;
  if (!digits(s, 4) || s[4] != '-' || !digits(s + 5, 2) || s[7] != '-' ||
      !digits(s + 8, 2) || (s[10] != 'T' && s[10] != 't') ||
      !digits(s + 11, 2) || s[13] != ':' || !digits(s + 14, 2) ||
      s[16] != ':' || !digits(s + 17, 2)) return 0;
  int year = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
  int month = (s[5] - '0') * 10 + (s[6] - '0');
  int day = (s[8] - '0') * 10 + (s[9] - '0');
  int hour = (s[11] - '0') * 10 + (s[12] - '0');
  int minute = (s[14] - '0') * 10 + (s[15] - '0');
  int second = (s[17] - '0') * 10 + (s[18] - '0');
  static const unsigned char month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  int max_day = month >= 1 && month <= 12 ? month_days[month - 1] : 0;
  if (month == 2 && leap) max_day++;
  if (day < 1 || day > max_day || hour > 23 || minute > 59 || second > 60) return 0;
  const char *p = s + 19;
  if (*p == '.') {
    p++;
    if (!isdigit((unsigned char)*p)) return 0;
    while (isdigit((unsigned char)*p)) p++;
  }
  if (*p == 'Z' || *p == 'z') return p[1] == 0;
  if (*p == '+' || *p == '-') {
    p++;
    if (strlen(p) != 5 || !digits(p, 2) || p[2] != ':' || !digits(p + 3, 2)) return 0;
    int offset_hour = (p[0] - '0') * 10 + (p[1] - '0');
    int offset_minute = (p[3] - '0') * 10 + (p[4] - '0');
    return offset_hour <= 14 && offset_minute <= 59 &&
           (offset_hour != 14 || offset_minute == 0);
  }
  return 0;
}

int wetrakr_sync_iso8601_to_ms(const char *s, int64_t *out_ms) {
  if (!out_ms || !wetrakr_sync_valid_iso8601(s)) return 0;
  struct tm tmv;
  memset(&tmv, 0, sizeof tmv);
  char base[20];
  memcpy(base, s, 19);
  base[10] = 'T';
  base[19] = 0;
  if (!strptime(base, "%Y-%m-%dT%H:%M:%S", &tmv)) return 0;
  const char *p = s + 19;
  int millis = 0;
  if (*p == '.') {
    p++;
    int digits_seen = 0;
    while (isdigit((unsigned char)*p)) {
      if (digits_seen < 3) millis = millis * 10 + (*p - '0');
      digits_seen++;
      p++;
    }
    if (digits_seen == 1) millis *= 100;
    else if (digits_seen == 2) millis *= 10;
  }
  int offset_seconds = 0;
  if (*p == '+' || *p == '-') {
    int sign = *p++ == '+' ? 1 : -1;
    int hours = (p[0] - '0') * 10 + (p[1] - '0');
    int minutes = (p[3] - '0') * 10 + (p[4] - '0');
    offset_seconds = sign * (hours * 3600 + minutes * 60);
  }
  time_t seconds = timegm(&tmv) - offset_seconds;
  *out_ms = (int64_t)seconds * 1000 + millis;
  return 1;
}

uint32_t wetrakr_activity_unsettled(const WetrakrActivitySnapshot *snapshot, uint32_t changed_mask) {
  if (!snapshot || !snapshot->valid || !snapshot->journal_visible_until[0]) return changed_mask;
  int64_t visible_ms;
  if (!wetrakr_sync_iso8601_to_ms(snapshot->journal_visible_until, &visible_ms)) return changed_mask;
  uint32_t unsettled = 0;
  for (int i = 0; i < WETRAKR_ACTIVITY_COUNT; i++) {
    uint32_t bit = UINT32_C(1) << i;
    if (!(changed_mask & bit) || !snapshot->marker[i][0]) continue;
    int64_t marker_ms;
    if (!wetrakr_sync_iso8601_to_ms(snapshot->marker[i], &marker_ms) || marker_ms > visible_ms)
      unsettled |= bit;
  }
  return unsettled;
}

int wetrakr_journal_next_checkpoint(const char *current, const char *newest,
                                    const char *visible, unsigned overlap,
                                    char *out, size_t cap) {
  if (!out || !cap || !wetrakr_sync_valid_iso8601(visible)) return 0;
  int64_t visible_ms, candidate_ms;
  if (!wetrakr_sync_iso8601_to_ms(visible, &visible_ms)) return 0;
  if (newest && *newest) {
    if (!wetrakr_sync_iso8601_to_ms(newest, &candidate_ms) || candidate_ms > visible_ms) return 0;
    int64_t delta = (int64_t)overlap * 1000;
    candidate_ms = candidate_ms > INT64_MIN + delta ? candidate_ms - delta : INT64_MIN;
    if (candidate_ms > visible_ms) candidate_ms = visible_ms;
  } else {
    candidate_ms = visible_ms;
  }
  if (current && *current) {
    int64_t current_ms;
    if (!wetrakr_sync_iso8601_to_ms(current, &current_ms)) return 0;
    if (current_ms >= candidate_ms) {
      if (strlen(current) >= cap) return 0;
      memcpy(out, current, strlen(current) + 1);
      return 1;
    }
  }
  time_t seconds = (time_t)(candidate_ms / 1000);
  int millis = (int)(candidate_ms % 1000);
  if (millis < 0) { millis += 1000; seconds--; }
  struct tm tmv;
  if (!gmtime_r(&seconds, &tmv)) return 0;
  int n = snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                   tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                   tmv.tm_hour, tmv.tm_min, tmv.tm_sec, millis);
  return n > 0 && (size_t)n < cap;
}

static int copy_stamp(const cJSON *section, const char *field, char *out, size_t cap) {
  const cJSON *v = section ? cJSON_GetObjectItemCaseSensitive(section, field) : NULL;
  out[0] = 0;
  if (!v || cJSON_IsNull(v)) return 1;
  if (!cJSON_IsString(v) || !v->valuestring ||
      !wetrakr_sync_valid_iso8601(v->valuestring) || strlen(v->valuestring) >= cap) return 0;
  memcpy(out, v->valuestring, strlen(v->valuestring) + 1);
  return 1;
}

int wetrakr_activity_snapshot_parse(const cJSON *json, WetrakrActivitySnapshot *out) {
  if (!cJSON_IsObject(json) || !out) return 0;
  WetrakrActivitySnapshot next;
  memset(&next, 0, sizeof next);
  if (!copy_stamp(json, "journal_visible_until", next.journal_visible_until,
                  sizeof next.journal_visible_until)) return 0;
  for (int i = 0; i < WETRAKR_ACTIVITY_COUNT; i++) {
    const cJSON *section = cJSON_GetObjectItemCaseSensitive(json, activity_fields[i].section);
    if (section && !cJSON_IsObject(section)) return 0;
    if (!copy_stamp(section, activity_fields[i].field, next.marker[i], sizeof next.marker[i])) return 0;
    if (i == WETRAKR_ACTIVITY_HOLD_SHOWS && !next.marker[i][0] && section &&
        !copy_stamp(section, "last_tracking_paused_at", next.marker[i], sizeof next.marker[i])) return 0;
  }
  next.valid = 1;
  *out = next;
  return 1;
}

cJSON *wetrakr_activity_snapshot_to_json(const WetrakrActivitySnapshot *snapshot) {
  if (!snapshot) return NULL;
  cJSON *json = cJSON_CreateObject();
  if (!json) return NULL;
  if (!cJSON_AddBoolToObject(json, "valid", snapshot->valid != 0) ||
      !cJSON_AddStringToObject(json, "journal_visible_until", snapshot->journal_visible_until)) goto fail;
  if (snapshot->valid) {
    if (!snapshot->journal_visible_until[0] || !wetrakr_sync_valid_iso8601(snapshot->journal_visible_until)) goto fail;
    for (int i = 0; i < WETRAKR_ACTIVITY_COUNT; i++) {
      if (snapshot->marker[i][0] && !wetrakr_sync_valid_iso8601(snapshot->marker[i])) goto fail;
      /* The field's name alone is what older versions read, and is the same for films, shows and episodes: they came
       * back with the films' stamp, and each check looked like a change */
      char key[64];
      snprintf(key, sizeof key, "%s.%s", activity_fields[i].section, activity_fields[i].field);
      if (!cJSON_AddStringToObject(json, key, snapshot->marker[i]) ||
          !cJSON_AddStringToObject(json, activity_fields[i].field, snapshot->marker[i])) goto fail;
    }
  }
  return json;
fail:
  cJSON_Delete(json);
  return NULL;
}

int wetrakr_activity_snapshot_from_json(const cJSON *json, WetrakrActivitySnapshot *out) {
  if (!cJSON_IsObject(json) || !out) return 0;
  const cJSON *valid = cJSON_GetObjectItemCaseSensitive(json, "valid");
  const cJSON *visible = cJSON_GetObjectItemCaseSensitive(json, "journal_visible_until");
  if (!cJSON_IsBool(valid) || !cJSON_IsString(visible) || !visible->valuestring) return 0;
  WetrakrActivitySnapshot next;
  memset(&next, 0, sizeof next);
  if (cJSON_IsTrue(valid)) {
    if (!wetrakr_sync_valid_iso8601(visible->valuestring) || strlen(visible->valuestring) >= sizeof next.journal_visible_until) return 0;
    memcpy(next.journal_visible_until, visible->valuestring, strlen(visible->valuestring) + 1);
    for (int i = 0; i < WETRAKR_ACTIVITY_COUNT; i++) {
      char key[64];
      snprintf(key, sizeof key, "%s.%s", activity_fields[i].section, activity_fields[i].field);
      const cJSON *value = cJSON_GetObjectItemCaseSensitive(json, key);
      if (!value) value = cJSON_GetObjectItemCaseSensitive(json, activity_fields[i].field);
      if (!cJSON_IsString(value) || !value->valuestring ||
          (value->valuestring[0] && !wetrakr_sync_valid_iso8601(value->valuestring)) ||
          strlen(value->valuestring) >= sizeof next.marker[i]) return 0;
      memcpy(next.marker[i], value->valuestring, strlen(value->valuestring) + 1);
    }
    next.valid = 1;
  } else if (visible->valuestring[0]) return 0;
  *out = next;
  return 1;
}

uint32_t wetrakr_activity_snapshot_changes(const WetrakrActivitySnapshot *before,
                                           const WetrakrActivitySnapshot *after) {
  if (!after || !after->valid) return UINT32_MAX;
  if (!before || !before->valid) return (UINT32_C(1) << WETRAKR_ACTIVITY_COUNT) - 1;
  uint32_t changed = 0;
  for (int i = 0; i < WETRAKR_ACTIVITY_COUNT; i++)
    if (strcmp(before->marker[i], after->marker[i])) changed |= UINT32_C(1) << i;
  return changed;
}

static int required_string(const cJSON *obj, const char *key, size_t max) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
  return cJSON_IsString(v) && v->valuestring && v->valuestring[0] && strlen(v->valuestring) < max;
}

static int journal_row_order(const cJSON *a, const cJSON *b) {
  const cJSON *aa = cJSON_GetObjectItemCaseSensitive(a, "action_at");
  const cJSON *ba = cJSON_GetObjectItemCaseSensitive(b, "action_at");
  const cJSON *ai = cJSON_GetObjectItemCaseSensitive(a, "entry_id");
  const cJSON *bi = cJSON_GetObjectItemCaseSensitive(b, "entry_id");
  int64_t am, bm;
  if (!cJSON_IsString(aa) || !cJSON_IsString(ba) ||
      !cJSON_IsString(ai) || !cJSON_IsString(bi) ||
      !wetrakr_sync_iso8601_to_ms(aa->valuestring, &am) ||
      !wetrakr_sync_iso8601_to_ms(ba->valuestring, &bm)) return 0;
  if (am < bm) return -1;
  if (am > bm) return 1;
  int cmp = strcmp(ai->valuestring, bi->valuestring);
  return cmp < 0 ? -1 : cmp > 0 ? 1 : 0;
}

int wetrakr_journal_page_validate(const cJSON *json, WetrakrJournalPage *out) {
  if (!cJSON_IsObject(json)) return 0;
  const cJSON *visible = cJSON_GetObjectItemCaseSensitive(json, "visible_until");
  const cJSON *retention = cJSON_GetObjectItemCaseSensitive(json, "retention_days");
  const cJSON *entries = cJSON_GetObjectItemCaseSensitive(json, "journal");
  if (!cJSON_IsString(visible) || !wetrakr_sync_valid_iso8601(visible->valuestring) ||
      !cJSON_IsNumber(retention) || retention->valuedouble < 1 || retention->valuedouble > 365 ||
      retention->valuedouble != (double)(int)retention->valuedouble || !cJSON_IsArray(entries)) return 0;
  const cJSON *entry, *previous = NULL;
  cJSON_ArrayForEach(entry, entries) {
    if (!cJSON_IsObject(entry) || !required_string(entry, "entry_id", 128) ||
        !required_string(entry, "category", 48) || !required_string(entry, "status", 24) ||
        !required_string(entry, "type", 24)) return 0;
    const cJSON *action_at = cJSON_GetObjectItemCaseSensitive(entry, "action_at");
    if (!cJSON_IsString(action_at) || !wetrakr_sync_valid_iso8601(action_at->valuestring)) return 0;
    if (previous && journal_row_order(previous, entry) > 0) return 0;
    previous = entry;
  }
  if (out) {
    out->entries = entries;
    out->visible_until = visible->valuestring;
    out->count = (size_t)cJSON_GetArraySize(entries);
    out->retention_days = (int)retention->valuedouble;
  }
  return 1;
}
