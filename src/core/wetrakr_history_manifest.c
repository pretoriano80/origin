#include "core/wetrakr_history_manifest.h"
#include "core/wetrakr_sync_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const cJSON *field(const cJSON *o, const char *key) {
  return cJSON_GetObjectItemCaseSensitive((cJSON *)o, key);
}

static int copy_string(char *dst, size_t cap, const char *src) {
  if (!dst || !cap || !src || strlen(src) >= cap) return 0;
  memcpy(dst, src, strlen(src) + 1);
  return 1;
}

static cJSON *play_ids_for_target(const cJSON *model, const char *kind,
                                  const char *target, int play_count,
                                  int *unmapped) {
  const cJSON *ledger = field(model, "play_ledger");
  cJSON *ids = cJSON_CreateArray();
  int count = 0;
  if (!ids || !kind || !target || !unmapped || play_count < 0 ||
      (ledger && !cJSON_IsObject(ledger))) { cJSON_Delete(ids); return NULL; }
  const cJSON *entry;
  cJSON_ArrayForEach(entry, ledger) {
    const char *entry_kind = cJSON_GetStringValue(field(entry, "kind"));
    const char *entry_target = cJSON_GetStringValue(field(entry, "target"));
    if (!entry_kind || !entry_target || strcmp(entry_kind, kind) || strcmp(entry_target, target)) continue;
    if (!entry->string || !entry->string[0] || count >= play_count ||
        !cJSON_AddItemToArray(ids, cJSON_CreateString(entry->string))) {
      cJSON_Delete(ids); return NULL;
    }
    count++;
  }
  *unmapped = play_count - count;
  return ids;
}

static int add_movie(cJSON *batch, const cJSON *record, const cJSON *model) {
  const char *key = record->string;
  const cJSON *ids = field(record, "ids");
  const cJSON *count = field(record, "play_count");
  const cJSON *latest = field(record, "latest_at");
  if (!key || !*key || (ids && !cJSON_IsObject(ids)) || !cJSON_IsNumber(count) ||
      count->valuedouble < 0 || count->valuedouble > 1000000 ||
      count->valuedouble != (double)(int)count->valuedouble ||
      !cJSON_IsString(latest) || !latest->valuestring) return 0;
  int unmapped = 0;
  cJSON *play_ids = play_ids_for_target(model, "movie", key, (int)count->valuedouble, &unmapped);
  cJSON *row = cJSON_CreateObject();
  cJSON *ids_copy = cJSON_IsObject(ids) ? cJSON_Duplicate(ids, 1) : NULL;
  if (!play_ids || !row || !cJSON_AddStringToObject(row, "kind", "movie") ||
      !cJSON_AddStringToObject(row, "remote_id", key) ||
      !cJSON_AddNumberToObject(row, "timesWatched", count->valuedouble) ||
      !cJSON_AddStringToObject(row, "lastWatched", latest->valuestring) ||
      !cJSON_AddNumberToObject(row, "unmappedPlays", unmapped) ||
      !cJSON_AddItemToObject(row, "play_ids", play_ids)) goto fail;
  play_ids = NULL;
  if (ids_copy) {
    if (!cJSON_AddItemToObject(row, "ids", ids_copy)) goto fail;
    ids_copy = NULL;
    if (!cJSON_AddBoolToObject(row, "unresolved", 0)) goto fail;
  } else if (!cJSON_AddBoolToObject(row, "unresolved", 1)) goto fail;
  if (!cJSON_AddItemToArray(batch, row)) goto fail;
  return 1;
fail:
  cJSON_Delete(play_ids);
  cJSON_Delete(ids_copy);
  cJSON_Delete(row);
  return 0;
}

static int parse_episode_key(const char *key, char *show, size_t show_cap,
                             int *season, int *episode) {
  long long show_id = 0;
  int s = -1, e = 0;
  char tail = 0;
  if (!key || sscanf(key, "%lld:%d:%d%c", &show_id, &s, &e, &tail) != 3 ||
      show_id < 1 || s < 0 || e < 1) return 0;
  int n = snprintf(show, show_cap, "%lld", show_id);
  if (n <= 0 || (size_t)n >= show_cap) return 0;
  *season = s;
  *episode = e;
  return 1;
}

static int parse_season_key(const char *key, char *show, size_t show_cap, int *season) {
  long long show_id = 0;
  int s = -1;
  char tail = 0;
  if (!key || sscanf(key, "%lld:%d%c", &show_id, &s, &tail) != 2 || show_id < 1 || s < 0)
    return 0;
  int n = snprintf(show, show_cap, "%lld", show_id);
  if (n <= 0 || (size_t)n >= show_cap) return 0;
  *season = s;
  return 1;
}

static int add_episode(cJSON *batch, const cJSON *record, const cJSON *shows, const cJSON *model) {
  char show_id[32];
  int season, episode;
  const cJSON *ids = field(record, "show_ids");
  const cJSON *count = field(record, "play_count");
  const cJSON *latest = field(record, "latest_at");
  if (!parse_episode_key(record->string, show_id, sizeof show_id, &season, &episode) ||
      !cJSON_IsNumber(count) || count->valuedouble < 0 ||
      count->valuedouble > 1000000 || count->valuedouble != (double)(int)count->valuedouble ||
      !cJSON_IsString(latest) || !latest->valuestring) return 0;
  if (!cJSON_IsObject(ids) && cJSON_IsObject(shows)) {
    const cJSON *show = field(shows, show_id);
    if (show) ids = field(show, "ids");
  }
  int unmapped = 0;
  cJSON *play_ids = play_ids_for_target(model, "episode", record->string, (int)count->valuedouble, &unmapped);
  cJSON *row = cJSON_CreateObject();
  cJSON *ids_copy = cJSON_IsObject(ids) ? cJSON_Duplicate(ids, 1) : NULL;
  if (!play_ids || !row || !cJSON_AddStringToObject(row, "kind", "episode") ||
      !cJSON_AddStringToObject(row, "remote_id", show_id) ||
      !cJSON_AddNumberToObject(row, "season", season) ||
      !cJSON_AddNumberToObject(row, "episode", episode) ||
      !cJSON_AddBoolToObject(row, "watched", count->valuedouble > 0) ||
      !cJSON_AddStringToObject(row, "lastWatched", latest->valuestring) ||
      !cJSON_AddNumberToObject(row, "unmappedPlays", unmapped) ||
      !cJSON_AddItemToObject(row, "play_ids", play_ids)) goto fail;
  play_ids = NULL;
  if (ids_copy) {
    if (!cJSON_AddItemToObject(row, "ids", ids_copy)) goto fail;
    ids_copy = NULL;
    if (!cJSON_AddBoolToObject(row, "unresolved", 0)) goto fail;
  } else if (!cJSON_AddBoolToObject(row, "unresolved", 1)) goto fail;
  if (!cJSON_AddItemToArray(batch, row)) goto fail;
  return 1;
fail:
  cJSON_Delete(play_ids);
  cJSON_Delete(ids_copy);
  cJSON_Delete(row);
  return 0;
}

static int add_membership(cJSON *batch, const cJSON *record, int season) {
  char show_id[32];
  int season_number = -1;
  const cJSON *ids;
  if (season) {
    if (!parse_season_key(record->string, show_id, sizeof show_id, &season_number)) return 0;
    ids = field(record, "show_ids");
  } else {
    if (!record->string || !*record->string || strlen(record->string) >= sizeof show_id) return 0;
    snprintf(show_id, sizeof show_id, "%s", record->string);
    ids = field(record, "ids");
  }
  const cJSON *watched = field(record, "watched");
  if (!cJSON_IsBool(watched) || (ids && !cJSON_IsObject(ids))) return 0;
  cJSON *row = cJSON_CreateObject();
  cJSON *ids_copy = cJSON_IsObject(ids) ? cJSON_Duplicate(ids, 1) : NULL;
  if (!row || !cJSON_AddStringToObject(row, "kind", "membership") ||
      !cJSON_AddStringToObject(row, "membership_type", season ? "season" : "show") ||
      !cJSON_AddStringToObject(row, "remote_id", show_id) ||
      !cJSON_AddBoolToObject(row, "watched", cJSON_IsTrue(watched))) goto fail;
  if (season && !cJSON_AddNumberToObject(row, "season", season_number)) goto fail;
  if (ids_copy) {
    if (!cJSON_AddItemToObject(row, "ids", ids_copy)) goto fail;
    ids_copy = NULL;
    if (!cJSON_AddBoolToObject(row, "unresolved", 0)) goto fail;
  } else if (!cJSON_AddBoolToObject(row, "unresolved", 1)) goto fail;
  if (!cJSON_AddItemToArray(batch, row)) goto fail;
  return 1;
fail:
  cJSON_Delete(ids_copy);
  cJSON_Delete(row);
  return 0;
}

/* The rows are in the order of the episodes, not of their dates */
const char *wetrakr_history_manifest_latest(const cJSON *batch) {
  const cJSON *row;
  const char *latest = "";
  int64_t top = 0;
  cJSON_ArrayForEach(row, batch) {
    const char *at = cJSON_GetStringValue(field(row, "lastWatched"));
    int64_t ms = 0;
    if (at && cJSON_IsTrue(field(row, "watched")) && wetrakr_sync_iso8601_to_ms(at, &ms) && ms > top) {
      top = ms;
      latest = at;
    }
  }
  return latest;
}

static const cJSON *section_map(const cJSON *model, const char *section) {
  if (!strcmp(section, "movies")) return field(model, "movies");
  if (!strcmp(section, "episodes")) return field(model, "episodes");
  if (!strcmp(section, "shows")) return field(model, "shows");
  if (!strcmp(section, "seasons")) return field(model, "seasons");
  return NULL;
}

static const char *next_section(const char *section) {
  if (!strcmp(section, "movies")) return "episodes";
  if (!strcmp(section, "episodes")) return "shows";
  if (!strcmp(section, "shows")) return "seasons";
  return NULL;
}

cJSON *wetrakr_history_manifest_batch(const cJSON *model_json,
                                      const WetrakrHistoryManifestCursor *cursor,
                                      size_t limit,
                                      WetrakrHistoryManifestCursor *next_cursor,
                                      int *done) {
  if (!cJSON_IsObject(model_json) || !cJSON_IsObject(field(model_json, "movies")) ||
      !cJSON_IsObject(field(model_json, "episodes")) || !next_cursor || !done) return NULL;
  if (!limit || limit > 128u) limit = 128u;
  WetrakrHistoryManifestCursor next = {0};
  if (cursor && cursor->valid) {
    if (!copy_string(next.section, sizeof next.section, cursor->section) ||
        !copy_string(next.after_key, sizeof next.after_key, cursor->after_key)) return NULL;
    next.valid = 1;
  } else {
    copy_string(next.section, sizeof next.section, "movies");
    next.valid = 1;
  }
  if (!section_map(model_json, next.section)) return NULL;
  cJSON *batch = cJSON_CreateArray();
  if (!batch) return NULL;
  size_t added = 0;
  for (;;) {
    const cJSON *source = section_map(model_json, next.section);
    if (!source) { cJSON_Delete(batch); return NULL; }
    const cJSON *record;
    int started = !next.after_key[0];
    if (!started) {
      int anchor = 0;
      cJSON_ArrayForEach(record, source)
        if (record->string && !strcmp(record->string, next.after_key)) { anchor = 1; break; }
      if (!anchor) { cJSON_Delete(batch); return NULL; }
    }
    char group_show[32] = "";
    cJSON_ArrayForEach(record, source) {
      char show_id[32] = "";
      if (!started) {
        if (record->string && !strcmp(record->string, next.after_key)) started = 1;
        continue;
      }
      if (!strcmp(next.section, "movies")) {
        if (!add_movie(batch, record, model_json)) goto fail;
      } else if (!strcmp(next.section, "episodes")) {
        int season, episode;
        if (!parse_episode_key(record->string, show_id, sizeof show_id, &season, &episode)) goto fail;
        if (group_show[0] && strcmp(group_show, show_id)) {
          *next_cursor = next; *done = 0; return batch;
        }
        if (!group_show[0]) snprintf(group_show, sizeof group_show, "%s", show_id);
        if (!add_episode(batch, record, field(model_json, "shows"), model_json)) goto fail;
      } else if (!strcmp(next.section, "shows")) {
        if (!record->string || !*record->string || strlen(record->string) >= sizeof show_id) goto fail;
        snprintf(show_id, sizeof show_id, "%s", record->string);
        if (group_show[0] && strcmp(group_show, show_id)) {
          *next_cursor = next; *done = 0; return batch;
        }
        if (!group_show[0]) snprintf(group_show, sizeof group_show, "%s", show_id);
        if (!add_membership(batch, record, 0)) goto fail;
      } else {
        int season_number;
        if (!parse_season_key(record->string, show_id, sizeof show_id, &season_number)) goto fail;
        if (group_show[0] && strcmp(group_show, show_id)) {
          *next_cursor = next; *done = 0; return batch;
        }
        if (!group_show[0]) snprintf(group_show, sizeof group_show, "%s", show_id);
        if (!add_membership(batch, record, 1)) goto fail;
      }
      if (!copy_string(next.after_key, sizeof next.after_key, record->string)) goto fail;
      if (++added >= limit) { *next_cursor = next; *done = 0; return batch; }
    }
    const char *following = next_section(next.section);
    if (!following) {
      next.valid = 0;
      next.section[0] = next.after_key[0] = 0;
      *next_cursor = next; *done = 1; return batch;
    }
    if (added) {
      snprintf(next.section, sizeof next.section, "%s", following);
      next.after_key[0] = 0;
      *next_cursor = next; *done = 0; return batch;
    }
    snprintf(next.section, sizeof next.section, "%s", following);
    next.after_key[0] = 0;
  }
fail:
  cJSON_Delete(batch);
  return NULL;
}
