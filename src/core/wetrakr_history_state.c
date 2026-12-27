#include "core/wetrakr_history_state.h"
#include "core/wetrakr_sync_state.h"
#include "core/wetrakr_journal.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HISTORY_STATE_SCHEMA 5

static const cJSON *get(const cJSON *o, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(o, key);
}
static int scope_valid(const char *s) {
  if (!s || strlen(s) != 64) return 0;
  for (size_t i = 0; i < 64; i++)
    if (!isxdigit((unsigned char)s[i])) return 0;
  return 1;
}
static int cursor_text_valid(const char *s) {
  if (!s || strlen(s) >= WETRAKR_HISTORY_CURSOR_CAP) return 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if (*p < 0x21 || *p > 0x7e || *p == '&' || *p == '#') return 0;
  return 1;
}
static int add_string(cJSON *o, const char *key, const char *value) {
  return cJSON_AddStringToObject(o, key, value ? value : "") != NULL;
}
static int add_bool(cJSON *o, const char *key, int value) {
  return cJSON_AddBoolToObject(o, key, value != 0) != NULL;
}

WetrakrHistorySyncState *wetrakr_history_state_new(const char *scope) {
  if (!scope_valid(scope)) return NULL;
  WetrakrHistorySyncState *s = calloc(1, sizeof *s);
  if (!s) return NULL;
  memcpy(s->scope, scope, 65);
  s->phase = WETRAKR_HISTORY_SYNC_BOUNDARY;
  s->model = wetrakr_history_model_new();
  s->seen_play_ids = wetrakr_history_seen_new(64);
  s->apply_queue = wetrakr_history_apply_queue_new();
  if (!s->model || !s->seen_play_ids || !s->apply_queue) {
    wetrakr_history_state_free(s);
    return NULL;
  }
  return s;
}

cJSON *wetrakr_history_state_to_json(const WetrakrHistorySyncState *s) {
  if (!s || !scope_valid(s->scope) || s->phase < WETRAKR_HISTORY_SYNC_BOUNDARY ||
      s->phase > WETRAKR_HISTORY_SYNC_READY ||
      (s->bootstrap_boundary[0] && !wetrakr_sync_valid_iso8601(s->bootstrap_boundary)) ||
      !cursor_text_valid(s->movies_after) || !cursor_text_valid(s->episodes_after) ||
      !cursor_text_valid(s->shows_after) || !s->model || !s->seen_play_ids || !s->apply_queue) return NULL;
  if ((s->phase >= WETRAKR_HISTORY_SYNC_MOVIES && !s->bootstrap_boundary[0]) ||
      (s->phase >= WETRAKR_HISTORY_SYNC_EPISODES && !s->movies_done) ||
      (s->phase >= WETRAKR_HISTORY_SYNC_JOURNAL && !s->episodes_done) ||
      (s->phase >= WETRAKR_HISTORY_SYNC_JOURNAL && !s->journal_cursor.valid)) return NULL;
  if (s->journal_cursor.valid &&
      (!wetrakr_sync_valid_iso8601(s->journal_cursor.action_at) ||
       strlen(s->journal_cursor.entry_id) >= sizeof s->journal_cursor.entry_id)) return NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON *model = wetrakr_history_model_to_json(s->model);
  cJSON *seen = wetrakr_history_seen_to_json(s->seen_play_ids);
  cJSON *journal = cJSON_CreateObject();
  cJSON *queue = wetrakr_history_apply_queue_to_json(s->apply_queue);
  cJSON *activity = wetrakr_activity_snapshot_to_json(&s->activity_snapshot);
  if (!o || !model || !seen || !journal || !queue || !activity) goto fail;
  if (!cJSON_AddNumberToObject(o, "schema", HISTORY_STATE_SCHEMA) ||
      !add_string(o, "scope", s->scope) ||
      !cJSON_AddNumberToObject(o, "phase", (double)s->phase) ||
      !add_string(o, "bootstrap_boundary", s->bootstrap_boundary) ||
      !add_string(o, "movies_after", s->movies_after) ||
      !add_string(o, "episodes_after", s->episodes_after) ||
      !add_string(o, "shows_after", s->shows_after) ||
      !add_bool(o, "movies_started", s->movies_started) ||
      !add_bool(o, "movies_done", s->movies_done) ||
      !add_bool(o, "episodes_started", s->episodes_started) ||
      !add_bool(o, "episodes_done", s->episodes_done) ||
      !add_bool(o, "shows_started", s->shows_started) ||
      !add_bool(o, "shows_done", s->shows_done) ||
      !add_bool(o, "library_snapshot_applied", s->library_snapshot_applied) ||
      !add_bool(o, "library_snapshot_all_titles", s->library_snapshot_applied) ||
      !wetrakr_journal_cursor_save_json(&s->journal_cursor, journal)) goto fail;
  if (!cJSON_AddItemToObject(o, "journal_cursor", journal)) goto fail;
  journal = NULL;
  if (!cJSON_AddItemToObject(o, "model", model)) goto fail;
  model = NULL;
  if (!cJSON_AddItemToObject(o, "seen_play_ids", seen)) goto fail;
  seen = NULL;
  if (!cJSON_AddItemToObject(o, "apply_queue", queue)) goto fail;
  queue = NULL;
  if (!cJSON_AddItemToObject(o, "activity_snapshot", activity)) goto fail;
  activity = NULL;
  return o;
fail:
  cJSON_Delete(o);
  cJSON_Delete(model);
  cJSON_Delete(seen);
  cJSON_Delete(journal);
  cJSON_Delete(queue);
  cJSON_Delete(activity);
  return NULL;
}

int wetrakr_history_state_validate(const cJSON *json, const char *expected_scope) {
  const cJSON *schema = get(json, "schema"), *scope = get(json, "scope"),
              *phase = get(json, "phase"), *boundary = get(json, "bootstrap_boundary"),
              *ma = get(json, "movies_after"), *ea = get(json, "episodes_after"),
              *sa = get(json, "shows_after"),
              *ms = get(json, "movies_started"), *md = get(json, "movies_done"),
              *es = get(json, "episodes_started"), *ed = get(json, "episodes_done"),
              *ss = get(json, "shows_started"), *sd = get(json, "shows_done"),
              *journal = get(json, "journal_cursor"), *model = get(json, "model"),
              *seen = get(json, "seen_play_ids"),
              *queue = get(json, "apply_queue"),
              *activity = get(json, "activity_snapshot"),
              *library_applied = get(json, "library_snapshot_applied");
  if (!cJSON_IsObject(json) || !cJSON_IsNumber(schema) ||
      (schema->valuedouble != 1 && schema->valuedouble != 2 && schema->valuedouble != 3 &&
       schema->valuedouble != 4 && schema->valuedouble != HISTORY_STATE_SCHEMA) ||
      !cJSON_IsString(scope) || !scope_valid(scope->valuestring) ||
      (expected_scope && strcmp(scope->valuestring, expected_scope)) ||
      !cJSON_IsNumber(phase) || phase->valuedouble < WETRAKR_HISTORY_SYNC_BOUNDARY ||
      phase->valuedouble > WETRAKR_HISTORY_SYNC_READY || phase->valuedouble != (double)(int)phase->valuedouble ||
      !cJSON_IsString(boundary) || !boundary->valuestring ||
      (boundary->valuestring[0] && !wetrakr_sync_valid_iso8601(boundary->valuestring)) ||
      !cJSON_IsString(ma) || !cursor_text_valid(ma->valuestring) ||
      !cJSON_IsString(ea) || !cursor_text_valid(ea->valuestring) ||
      (sa && (!cJSON_IsString(sa) || !cursor_text_valid(sa->valuestring))) ||
      !cJSON_IsBool(ms) || !cJSON_IsBool(md) || !cJSON_IsBool(es) || !cJSON_IsBool(ed) ||
      (ss && !cJSON_IsBool(ss)) || (sd && !cJSON_IsBool(sd)) ||
      (schema->valuedouble >= 2 && (!sa || !ss || !sd)) ||
      (schema->valuedouble >= 3 && (!queue || !wetrakr_history_apply_queue_validate_json(queue))) ||
      (schema->valuedouble >= 4 && (!activity || !cJSON_IsObject(activity))) ||
      (schema->valuedouble >= 5 && !cJSON_IsBool(library_applied)) ||
      !cJSON_IsObject(journal) || !cJSON_IsArray(seen) ||
      !wetrakr_history_model_validate_json(model)) return 0;
  WetrakrJournalCursor c;
  if (!wetrakr_journal_cursor_load(journal, &c)) return 0;
  if (schema->valuedouble >= 4) {
    WetrakrActivitySnapshot snapshot;
    if (!wetrakr_activity_snapshot_from_json(activity, &snapshot)) return 0;
  }
  if (cJSON_IsTrue(md) && !cJSON_IsTrue(ms)) return 0;
  if (cJSON_IsTrue(ed) && !cJSON_IsTrue(es)) return 0;
  if (cJSON_IsTrue(sd) && !cJSON_IsTrue(ss)) return 0;
  if ((int)phase->valuedouble >= WETRAKR_HISTORY_SYNC_EPISODES && !cJSON_IsTrue(md)) return 0;
  if ((int)phase->valuedouble >= WETRAKR_HISTORY_SYNC_JOURNAL && !cJSON_IsTrue(ed)) return 0;
  if ((int)phase->valuedouble >= WETRAKR_HISTORY_SYNC_MOVIES && !boundary->valuestring[0]) return 0;
  if ((int)phase->valuedouble >= WETRAKR_HISTORY_SYNC_JOURNAL) {
    WetrakrJournalCursor cursor;
    if (!wetrakr_journal_cursor_load(journal, &cursor) || !cursor.valid) return 0;
  }
  const cJSON *v;
  cJSON_ArrayForEach(v, seen)
    if (!cJSON_IsString(v) || !v->valuestring || !v->valuestring[0] || strlen(v->valuestring) >= 128)
      return 0;
  return 1;
}

WetrakrHistorySyncState *wetrakr_history_state_from_json(cJSON *json, const char *expected_scope) {
  if (!wetrakr_history_state_validate(json, expected_scope)) return NULL;
  WetrakrHistorySyncState *s = calloc(1, sizeof *s);
  if (!s) return NULL;
  const char *scope = cJSON_GetStringValue(get(json, "scope"));
  const char *boundary = cJSON_GetStringValue(get(json, "bootstrap_boundary"));
  const char *ma = cJSON_GetStringValue(get(json, "movies_after"));
  const char *ea = cJSON_GetStringValue(get(json, "episodes_after"));
  memcpy(s->scope, scope, 65);
  s->phase = (WetrakrHistorySyncPhase)(int)cJSON_GetNumberValue(get(json, "phase"));
  snprintf(s->bootstrap_boundary, sizeof s->bootstrap_boundary, "%s", boundary);
  snprintf(s->movies_after, sizeof s->movies_after, "%s", ma);
  snprintf(s->episodes_after, sizeof s->episodes_after, "%s", ea);
  const char *sa = cJSON_GetStringValue(get(json, "shows_after"));
  const cJSON *queue = get(json, "apply_queue");
  const cJSON *activity = get(json, "activity_snapshot");
  snprintf(s->shows_after, sizeof s->shows_after, "%s", sa ? sa : "");
  s->movies_started = cJSON_IsTrue(get(json, "movies_started"));
  s->movies_done = cJSON_IsTrue(get(json, "movies_done"));
  s->episodes_started = cJSON_IsTrue(get(json, "episodes_started"));
  s->episodes_done = cJSON_IsTrue(get(json, "episodes_done"));
  s->shows_started = cJSON_IsTrue(get(json, "shows_started"));
  s->shows_done = cJSON_IsTrue(get(json, "shows_done"));
  /* An older build applied it to the titles in My List alone, and has no all_titles: applied again, to every title */
  s->library_snapshot_applied = cJSON_IsTrue(get(json, "library_snapshot_applied")) &&
                                cJSON_IsTrue(get(json, "library_snapshot_all_titles"));
  /* Schema-1 READY files predate the watched/shows snapshot. Reopen them at
   * Journal catch-up so membership is fetched without discarding play history. */
  if (cJSON_GetNumberValue(get(json, "schema")) == 1 &&
      s->phase == WETRAKR_HISTORY_SYNC_READY && !s->shows_done)
    s->phase = WETRAKR_HISTORY_SYNC_JOURNAL;
  if (!wetrakr_journal_cursor_load(get(json, "journal_cursor"), &s->journal_cursor)) goto fail;
  cJSON *model = cJSON_Duplicate(get(json, "model"), 1);
  s->model = model ? wetrakr_history_model_from_json(model) : NULL;
  if (!s->model) { cJSON_Delete(model); goto fail; }
  s->seen_play_ids = wetrakr_history_seen_from_json(get(json, "seen_play_ids"));
  if (!s->seen_play_ids) goto fail;
  s->apply_queue = queue ? wetrakr_history_apply_queue_from_json(queue) : wetrakr_history_apply_queue_new();
  if (!s->apply_queue) goto fail;
  if (activity && !wetrakr_activity_snapshot_from_json(activity, &s->activity_snapshot)) goto fail;
  cJSON_Delete(json);
  return s;
fail:
  wetrakr_history_state_free(s);
  return NULL;
}

void wetrakr_history_state_free(WetrakrHistorySyncState *s) {
  if (!s) return;
  wetrakr_history_model_free(s->model);
  wetrakr_history_seen_free(s->seen_play_ids);
  wetrakr_history_apply_queue_free(s->apply_queue);
  free(s);
}
int wetrakr_history_state_set_boundary(WetrakrHistorySyncState *s, const char *visible) {
  if (!s || s->phase != WETRAKR_HISTORY_SYNC_BOUNDARY ||
      !wetrakr_sync_valid_iso8601(visible) || strlen(visible) >= sizeof s->bootstrap_boundary)
    return 0;
  if (!wetrakr_journal_cursor_set_visible(&s->journal_cursor, visible)) return 0;
  snprintf(s->bootstrap_boundary, sizeof s->bootstrap_boundary, "%s", visible);
  s->phase = WETRAKR_HISTORY_SYNC_MOVIES;
  return 1;
}
int wetrakr_history_state_set_activity_snapshot(WetrakrHistorySyncState *s,
                                                const WetrakrActivitySnapshot *snapshot) {
  if (!s || !snapshot || !snapshot->valid || !snapshot->journal_visible_until[0] ||
      !wetrakr_sync_valid_iso8601(snapshot->journal_visible_until)) return 0;
  s->activity_snapshot = *snapshot;
  return 1;
}
int wetrakr_history_state_movies_page(WetrakrHistorySyncState *s, const char *next) {
  if (!s || s->phase != WETRAKR_HISTORY_SYNC_MOVIES || s->movies_done ||
      !s->bootstrap_boundary[0] || !cursor_text_valid(next ? next : "")) return 0;
  s->movies_started = 1;
  if (next && *next) {
    snprintf(s->movies_after, sizeof s->movies_after, "%s", next);
  } else {
    s->movies_after[0] = 0;
    s->movies_done = 1;
    s->phase = WETRAKR_HISTORY_SYNC_EPISODES;
  }
  return 1;
}
int wetrakr_history_state_episodes_page(WetrakrHistorySyncState *s, const char *next) {
  if (!s || s->phase != WETRAKR_HISTORY_SYNC_EPISODES || !s->movies_done || s->episodes_done ||
      !cursor_text_valid(next ? next : "")) return 0;
  s->episodes_started = 1;
  if (next && *next) {
    snprintf(s->episodes_after, sizeof s->episodes_after, "%s", next);
  } else {
    s->episodes_after[0] = 0;
    s->episodes_done = 1;
    s->phase = WETRAKR_HISTORY_SYNC_JOURNAL;
  }
  return 1;
}
int wetrakr_history_state_shows_page(WetrakrHistorySyncState *s, const char *next) {
  if (!s || s->phase != WETRAKR_HISTORY_SYNC_JOURNAL || !s->episodes_done || s->shows_done ||
      !cursor_text_valid(next ? next : "")) return 0;
  s->shows_started = 1;
  if (next && *next) {
    snprintf(s->shows_after, sizeof s->shows_after, "%s", next);
  } else {
    s->shows_after[0] = 0;
    s->shows_done = 1;
  }
  return 1;
}

int wetrakr_history_state_finish(WetrakrHistorySyncState *s) {
  if (!s || s->phase != WETRAKR_HISTORY_SYNC_JOURNAL || !s->episodes_done || !s->shows_done ||
      !s->journal_cursor.valid) return 0;
  WetrakrHistorySeen *empty = wetrakr_history_seen_new(64);
  if (!empty) return 0;
  wetrakr_history_seen_free(s->seen_play_ids);
  s->seen_play_ids = empty;
  s->phase = WETRAKR_HISTORY_SYNC_READY;
  return 1;
}

static int write_all(int fd, const char *data, size_t len) {
  size_t at = 0;
  while (at < len) {
    ssize_t n = write(fd, data + at, len - at);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return 0;
    at += (size_t)n;
  }
  return 1;
}
static void parent_dir(const char *path, char *out, size_t cap) {
  snprintf(out, cap, "%s", path);
  char *slash = strrchr(out, '/');
  if (!slash) snprintf(out, cap, ".");
  else if (slash == out) slash[1] = 0;
  else *slash = 0;
}
int wetrakr_history_state_save_file(const WetrakrHistorySyncState *s, const char *path) {
  if (!path || !*path || strlen(path) > 1000) return 0;
  cJSON *json = wetrakr_history_state_to_json(s);
  if (!json) return 0;
  char *raw = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!raw) return 0;
  size_t len = strlen(raw);
  if (len > WETRAKR_HISTORY_STATE_MAX_BYTES) { free(raw); return 0; }
  char tmp[1100];
  int n = snprintf(tmp, sizeof tmp, "%s.tmp", path);
  if (n <= 0 || (size_t)n >= sizeof tmp) { free(raw); return 0; }
  char dir[1100];
  parent_dir(path, dir, sizeof dir);
  if (mkdir(dir, 0700) != 0 && errno != EEXIST) { free(raw); return 0; }
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  int ok = 0;
  if (fd >= 0) {
    (void)fchmod(fd, 0600);
    ok = write_all(fd, raw, len) && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (ok) {
      char dir[1100];
      parent_dir(path, dir, sizeof dir);
      int dfd = open(dir, O_RDONLY);
      if (dfd >= 0) { if (fsync(dfd) != 0) ok = 0; close(dfd); }
    }
  }
  if (!ok) unlink(tmp);
  memset(raw, 0, len);
  free(raw);
  return ok;
}
int wetrakr_history_state_load_file(const char *path, const char *scope,
                                    WetrakrHistorySyncState **out) {
  if (out) *out = NULL;
  if (!path || !*path || !scope_valid(scope) || !out) return -1;
  int fd = open(path, O_RDONLY);
  if (fd < 0) return errno == ENOENT ? 0 : -1;
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size < 2 ||
      (uint64_t)st.st_size > WETRAKR_HISTORY_STATE_MAX_BYTES) { close(fd); return -1; }
  size_t len = (size_t)st.st_size;
  char *raw = malloc(len + 1);
  if (!raw) { close(fd); return -1; }
  size_t at = 0;
  while (at < len) {
    ssize_t n = read(fd, raw + at, len - at);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    at += (size_t)n;
  }
  close(fd);
  if (at != len) { free(raw); return -1; }
  raw[len] = 0;
  const char *parse_end = NULL;
  cJSON *json = cJSON_ParseWithLengthOpts(raw, len, &parse_end, 0);
  int trailing_ok = parse_end != NULL;
  if (trailing_ok) {
    const char *end = raw + len;
    for (const char *p = parse_end; p < end; p++)
      if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') { trailing_ok = 0; break; }
  }
  memset(raw, 0, len);
  free(raw);
  if (!json || !trailing_ok) { cJSON_Delete(json); return -1; }
  WetrakrHistorySyncState *state = wetrakr_history_state_from_json(json, scope);
  if (!state) { cJSON_Delete(json); return -1; }
  *out = state;
  return 1;
}
