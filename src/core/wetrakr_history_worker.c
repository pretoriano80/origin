#include "core/wetrakr_history_worker.h"
#include "core/net.h"
#include "core/debuglog.h"
#include "core/wetrakr_account_id.h"
#include "core/wetrakr_history_state.h"
#include "core/wetrakr_journal.h"
#include "core/wetrakr_sync_scope.h"
#include "core/wetrakr_sync_state.h"
#include "cJSON.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define HISTORY_API "https://api.wetrakr.com"
#define HISTORY_PAGE_LIMIT 5000
#define HISTORY_SHOWS_PAGE_LIMIT 5000
#define JOURNAL_PAGE_LIMIT 1000
#define HISTORY_MAX_PAGES 1000
#define HISTORY_MAX_PLAYS 200000u
#define HISTORY_BODY_MAX (8u * 1024u * 1024u)
#define HISTORY_STALL_SECONDS 45
#define HISTORY_JOURNAL_OVERLAP_SECONDS 5

typedef struct {
  char client_id[160];
  char access_token[2048];
  char origin_kind[16];
  char origin_id[256];
  char data_dir[1024];
  unsigned account_generation;
  unsigned auth_generation;
} HistoryTask;

typedef struct {
  unsigned char *body;
  size_t len, cap;
  char next[WETRAKR_HISTORY_CURSOR_CAP];
  int next_seen;
  int page_count;
  int page_count_seen;
  int header_error;
} HistoryHttp;

typedef struct {
  pthread_mutex_t mutex;
  pthread_t thread;
  int running;
  int done;
  WetrakrHistoryWorkerResult result;
  char message[WETRAKR_HISTORY_WORKER_MESSAGE_CAP];
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
  size_t movies, episodes, journal;
  int playback_changed;
} HistoryWorker;

static HistoryWorker worker = { .mutex = PTHREAD_MUTEX_INITIALIZER };
static unsigned current_account_generation;
static unsigned current_auth_generation;

static int task_current(const HistoryTask *task) {
  return __atomic_load_n(&current_account_generation, __ATOMIC_ACQUIRE) == task->account_generation &&
         __atomic_load_n(&current_auth_generation, __ATOMIC_ACQUIRE) == task->auth_generation;
}

static void secure_clear(void *p, size_t n) {
  volatile unsigned char *v = p;
  while (n--) *v++ = 0;
}

static int response_body_sink(const unsigned char *p, size_t n, void *ud) {
  HistoryHttp *r = ud;
  if (!p && !n) return 1; /* curl progress callback */
  if (n > HISTORY_BODY_MAX - r->len) return 0;
  if (r->len + n + 1 > r->cap) {
    size_t cap = r->cap ? r->cap : 4096;
    while (cap < r->len + n + 1) {
      if (cap > HISTORY_BODY_MAX / 2) { cap = HISTORY_BODY_MAX + 1; break; }
      cap *= 2;
    }
    if (cap > HISTORY_BODY_MAX + 1) return 0;
    unsigned char *next = realloc(r->body, cap);
    if (!next) return 0;
    r->body = next;
    r->cap = cap;
  }
  memcpy(r->body + r->len, p, n);
  r->len += n;
  r->body[r->len] = 0;
  return 1;
}

static void response_header_sink(const char *line, void *ud) {
  HistoryHttp *r = ud;
  if (!line) return;
  if (!strncasecmp(line, "HTTP/", 5)) {
    /* A redirect starts a new header block; only the final response counts. */
    r->next[0] = 0;
    r->next_seen = 0;
    r->page_count = 0;
    r->page_count_seen = 0;
    r->header_error = 0;
    return;
  }
  const char *colon = strchr(line, ':');
  if (!colon) return;
  size_t name_len = (size_t)(colon - line);
  const char *value = colon + 1;
  while (*value == ' ' || *value == '\t') value++;
  size_t value_len = strcspn(value, "\r\n");
  if (name_len == 17 && !strncasecmp(line, "X-Pagination-Next", 17)) {
    if (value_len >= sizeof r->next) { r->header_error = 1; return; }
    memcpy(r->next, value, value_len);
    r->next[value_len] = 0;
    r->next_seen = 1;
  }
  if (name_len == 23 && !strncasecmp(line, "X-Pagination-Page-Count", 23)) {
    if (!value_len || value_len > 6) { r->header_error = 1; return; }
    int n = 0;
    for (size_t i = 0; i < value_len; i++) {
      if (value[i] < '0' || value[i] > '9' || n > HISTORY_MAX_PAGES) {
        r->header_error = 1; return;
      }
      n = n * 10 + value[i] - '0';
    }
    if (n > HISTORY_MAX_PAGES) { r->header_error = 1; return; }
    r->page_count = n;
    r->page_count_seen = 1;
  }
}

static int http_get(const HistoryTask *task, const char *url, HistoryHttp *out) {
  char headers[2400];
  memset(out, 0, sizeof *out);
  int n = snprintf(headers, sizeof headers,
                   "Accept: application/json\nwetrakr-api-key: %s\nwetrakr-api-version: 1\nAuthorization: Bearer %s",
                   task->client_id, task->access_token);
  if (n <= 0 || (size_t)n >= sizeof headers) return 0;
  int status = net_pipe_sync(url, headers, 0, response_header_sink, response_body_sink,
                             out, HISTORY_STALL_SECONDS);
  if (status <= 0 || out->header_error || !out->body || !out->len) {
    free(out->body); out->body = NULL; out->len = out->cap = 0;
    return 0;
  }
  out->body[out->len] = 0;
  return status;
}

static cJSON *parse_response(const HistoryHttp *r) {
  if (!r || !r->body || !r->len) return NULL;
  const char *end = NULL;
  cJSON *json = cJSON_ParseWithLengthOpts((const char *)r->body, r->len, &end, 0);
  if (!json || !end) { cJSON_Delete(json); return NULL; }
  const char *limit = (const char *)r->body + r->len;
  for (const char *p = end; p < limit; p++)
    if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
      cJSON_Delete(json); return NULL;
    }
  return json;
}

static void http_clear(HistoryHttp *r) {
  if (!r) return;
  if (r->body) { secure_clear(r->body, r->len); free(r->body); }
  memset(r, 0, sizeof *r);
}

static int url_encode(const char *src, char *out, size_t cap) {
  static const char hex[] = "0123456789ABCDEF";
  size_t at = 0;
  if (!src || !out || !cap) return 0;
  for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
    unsigned char c = *p;
    int safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    size_t need = safe ? 1 : 3;
    if (at + need >= cap) return 0;
    if (safe) out[at++] = (char)c;
    else { out[at++] = '%'; out[at++] = hex[c >> 4]; out[at++] = hex[c & 15]; }
  }
  out[at] = 0;
  return 1;
}

static int make_state_path(const HistoryTask *task, const char scope[65], char *out, size_t cap) {
  int n = snprintf(out, cap, "%s/wetrakr.history.%s.json", task->data_dir, scope);
  return n > 0 && (size_t)n < cap;
}

static int request_json(const HistoryTask *task, const char *url, cJSON **json,
                        HistoryHttp *response) {
  *json = NULL;
  int status = http_get(task, url, response);
  if (status <= 0) {
    SB_DEBUG_LOG("[wetrakr-history] GET failed before an HTTP response: %s\n", url);
    return status;
  }
  /* Error bodies matter too: JOURNAL_EXPIRED is a documented recovery signal. */
  *json = parse_response(response);
  if (!*json) {
    SB_DEBUG_LOG("[wetrakr-history] invalid JSON response: HTTP %d %s\n", status, url);
    return -1;
  }
  if (status != 200) SB_DEBUG_LOG("[wetrakr-history] GET HTTP %d: %s\n", status, url);
  return status;
}

static int fetch_account_id(const HistoryTask *task, char account_id[128]) {
  if (!account_id) return 0;
  account_id[0] = 0;
  /* Try both documented account-settings paths; either may be the live one. */
  const char *paths[2] = {HISTORY_API "/account/settings", HISTORY_API "/settings"};
  for (int p = 0; p < 2; p++) {
    HistoryHttp response;
    cJSON *json = NULL;
    int status = request_json(task, paths[p], &json, &response);
    if (status == 200) {
      int ok = wetrakr_account_id_from_settings(json, account_id, 128);
      cJSON_Delete(json);
      http_clear(&response);
      if (ok && account_id[0]) return 1;
    } else {
      cJSON_Delete(json);
      http_clear(&response);
    }
  }
  /* No answer: the caller tries again later. A made-up id would be another account
   * to the saved history and to the writes still queued for this one. */
  account_id[0] = 0;
  return 0;
}

static int save_state(WetrakrHistorySyncState *state, const char *path) {
  return wetrakr_history_state_save_file(state, path);
}

static int fetch_boundary(const HistoryTask *task, WetrakrHistorySyncState *state,
                          const char *path) {
  HistoryHttp response;
  cJSON *json = NULL;
  int status = request_json(task, HISTORY_API "/sync/last_activities", &json, &response);
  if (!task_current(task)) { http_clear(&response); cJSON_Delete(json); return 0; }
  if (status != 200) { http_clear(&response); cJSON_Delete(json); return 0; }
  WetrakrActivitySnapshot snapshot;
  int ok = wetrakr_activity_snapshot_parse(json, &snapshot) &&
           snapshot.journal_visible_until[0] &&
           wetrakr_history_state_set_boundary(state, snapshot.journal_visible_until) &&
           wetrakr_history_state_set_activity_snapshot(state, &snapshot) &&
           save_state(state, path);
  if (ok) SB_DEBUG_LOG("[wetrakr-history] captured bootstrap boundary=%s\n", snapshot.journal_visible_until);
  cJSON_Delete(json);
  http_clear(&response);
  return ok;
}

static int compact_history_url(const char *target, const char *after, char *url, size_t cap) {
  char encoded[WETRAKR_HISTORY_CURSOR_CAP * 3];
  if (after && *after && !url_encode(after, encoded, sizeof encoded)) return 0;
  int n = after && *after
      ? snprintf(url, cap, HISTORY_API "/sync/tracking/watched/history/%s?compact=true&limit=%d&after=%s",
                 target, HISTORY_PAGE_LIMIT, encoded)
      : snprintf(url, cap, HISTORY_API "/sync/tracking/watched/history/%s?compact=true&limit=%d",
                 target, HISTORY_PAGE_LIMIT);
  return n > 0 && (size_t)n < cap;
}

static int fetch_compact_target(const HistoryTask *task, WetrakrHistorySyncState *state,
                                const char *path, int movies) {
  const char *target = movies ? "movies" : "episodes";
  unsigned page = 0;
  for (;;) {
    if (!task_current(task)) return -2;
    const char *after = movies ? state->movies_after : state->episodes_after;
    char url[WETRAKR_HISTORY_CURSOR_CAP * 3 + 256];
    if (!compact_history_url(target, after, url, sizeof url)) return 0;
    HistoryHttp response;
    cJSON *json = NULL;
    int status = request_json(task, url, &json, &response);
    if (!task_current(task)) { cJSON_Delete(json); http_clear(&response); return -2; }
    if (status != 200 || !cJSON_IsArray(json) || response.header_error) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    char next_cursor[WETRAKR_HISTORY_CURSOR_CAP] = "";
    if (response.next_seen) snprintf(next_cursor, sizeof next_cursor, "%s", response.next);
    int count = cJSON_GetArraySize(json);
    if (count < 0 || count > HISTORY_PAGE_LIMIT ||
        wetrakr_history_seen_count(state->seen_play_ids) > HISTORY_MAX_PLAYS - (size_t)count) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    const cJSON *row;
    cJSON_ArrayForEach(row, json) {
      WetrakrHistoryResult applied = wetrakr_history_model_bootstrap_play(state->model,
                                                                           state->seen_play_ids, row);
      if (applied != WETRAKR_HISTORY_APPLIED && applied != WETRAKR_HISTORY_DUPLICATE) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
    }
    const char *next = next_cursor;
    if (next[0] && count == 0) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    int transition_ok = movies ? wetrakr_history_state_movies_page(state, next)
                               : wetrakr_history_state_episodes_page(state, next);
    if (!transition_ok || !save_state(state, path)) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    SB_DEBUG_LOG("[wetrakr-history] compact %s page=%u plays=%d next=%s\n",
                 target, page + 1, count, next_cursor[0] ? "yes" : "no");
    cJSON_Delete(json);
    http_clear(&response);
    page++;
    if (page > HISTORY_MAX_PAGES) return 0;
    if (!next_cursor[0]) return 1;
  }
}

static int fetch_compact_shows(const HistoryTask *task, WetrakrHistorySyncState *state,
                               const char *path) {
  unsigned page = 0;
  while (!state->shows_done) {
    if (!task_current(task)) return -2;
    char encoded[WETRAKR_HISTORY_CURSOR_CAP * 3];
    const char *after = state->shows_after;
    if (after[0] && !url_encode(after, encoded, sizeof encoded)) return 0;
    char url[WETRAKR_HISTORY_CURSOR_CAP * 3 + 256];
    int n = after[0]
        ? snprintf(url, sizeof url,
                   HISTORY_API "/sync/tracking/watched/shows?compact=true&limit=%d&after=%s",
                   HISTORY_SHOWS_PAGE_LIMIT, encoded)
        : snprintf(url, sizeof url,
                   HISTORY_API "/sync/tracking/watched/shows?compact=true&limit=%d",
                   HISTORY_SHOWS_PAGE_LIMIT);
    if (n <= 0 || (size_t)n >= sizeof url) return 0;
    HistoryHttp response;
    cJSON *json = NULL;
    int status = request_json(task, url, &json, &response);
    if (!task_current(task)) { cJSON_Delete(json); http_clear(&response); return -2; }
    if (status != 200 || !cJSON_IsArray(json) || response.header_error) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    char next[WETRAKR_HISTORY_CURSOR_CAP] = "";
    if (response.next_seen) snprintf(next, sizeof next, "%s", response.next);
    int count = cJSON_GetArraySize(json);
    if (count < 0 || count > HISTORY_SHOWS_PAGE_LIMIT || (next[0] && count == 0)) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    const cJSON *row;
    cJSON_ArrayForEach(row, json) {
      WetrakrHistoryResult applied = wetrakr_history_model_bootstrap_show(state->model, row);
      if (applied != WETRAKR_HISTORY_APPLIED && applied != WETRAKR_HISTORY_DUPLICATE) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
    }
    if (!wetrakr_history_state_shows_page(state, next) || !save_state(state, path)) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    SB_DEBUG_LOG("[wetrakr-history] compact watched-shows page=%u titles=%d next=%s\n",
                 page + 1, count, next[0] ? "yes" : "no");
    cJSON_Delete(json);
    http_clear(&response);
    page++;
    if (page > HISTORY_MAX_PAGES) return 0;
  }
  return 1;
}

static int journal_url(const char *from_date, unsigned page,
                       char *url, size_t cap) {
  char encoded[WETRAKR_SYNC_STAMP_CAP * 3];
  if (!wetrakr_sync_valid_iso8601(from_date) ||
      !url_encode(from_date, encoded, sizeof encoded)) return 0;
  int n = snprintf(url, cap, HISTORY_API "/sync/journal?category=watched&limit=%d&page=%u&from_date=%s",
                   JOURNAL_PAGE_LIMIT, page, encoded);
  return n > 0 && (size_t)n < cap;
}

static int response_error_is_journal_expired(const cJSON *json) {
  const cJSON *error = cJSON_GetObjectItemCaseSensitive(json, "error");
  return cJSON_IsString(error) && !strcmp(error->valuestring, "JOURNAL_EXPIRED");
}

/* The shows of the episodes the Journal told of: their ids are in the watched history (`from`: what changed since,
 * NULL: all of it). Not getting them is no failure: they are asked for again at the next start of the worker. Returns
 * how many watched episodes got them. */
static size_t fetch_show_ids(const HistoryTask *task, WetrakrHistorySyncState *state, const char *from) {
  static char given_up[WETRAKR_HISTORY_WORKER_SCOPE_CAP]; /* (one worker at a time) */
  static size_t given_up_n;
  size_t filled = 0, got = 0, missing = wetrakr_history_model_fill_show_ids(state->model, &filled);
  if (!missing || (missing == given_up_n && !strcmp(given_up, state->scope))) return filled;
  char after[WETRAKR_HISTORY_CURSOR_CAP] = "", since[WETRAKR_SYNC_STAMP_CAP * 3] = "";
  if (from && !url_encode(from, since, sizeof since)) return filled;
  size_t asked = missing;
  int whole = 0;
  for (int page = 0; missing && !whole && page < HISTORY_MAX_PAGES; page++) {
    char url[WETRAKR_HISTORY_CURSOR_CAP * 3 + WETRAKR_SYNC_STAMP_CAP * 3 + 256];
    if (!task_current(task) || !compact_history_url("episodes", after, url, sizeof url)) return filled;
    size_t n = strlen(url);
    if (*since) snprintf(url + n, sizeof url - n, "&from_date=%s", since);
    HistoryHttp response;
    cJSON *json = NULL;
    int status = request_json(task, url, &json, &response), rows = cJSON_GetArraySize(json);
    if (status != 200 || !cJSON_IsArray(json) || response.header_error) {
      cJSON_Delete(json); http_clear(&response); break;
    }
    const cJSON *row;
    cJSON_ArrayForEach(row, json) got += (size_t)wetrakr_history_model_show_ids_row(state->model, row);
    snprintf(after, sizeof after, "%s", response.next_seen ? response.next : "");
    whole = !after[0] || !rows;
    cJSON_Delete(json); http_clear(&response);
    size_t others = 0;
    missing = wetrakr_history_model_fill_show_ids(state->model, &others);
    got += others;
  }
  if (!from && whole && missing) {
    snprintf(given_up, sizeof given_up, "%s", state->scope);
    given_up_n = missing;
  }
  SB_DEBUG_LOG("[wetrakr-history] shows of %zu episode(s) asked for%s: %zu still without an id\n", asked,
               from ? "" : " in the whole history", missing);
  return filled + got;
}

static int journal_catchup(const HistoryTask *task, WetrakrHistorySyncState *state,
                           const char *path, size_t *applied_total, int finish_bootstrap) {
  unsigned page = 1;
  int expected_pages = -1;
  char target_visible[WETRAKR_SYNC_STAMP_CAP] = "";
  char from_date[WETRAKR_SYNC_STAMP_CAP];
  if (!wetrakr_journal_cursor_request_from(&state->journal_cursor,
                                           HISTORY_JOURNAL_OVERLAP_SECONDS,
                                           from_date, sizeof from_date)) return 0;
  for (;;) {
    if (!task_current(task)) return -2;
    char url[WETRAKR_SYNC_STAMP_CAP * 3 + 256];
    if (!journal_url(from_date, page, url, sizeof url)) return 0;
    HistoryHttp response;
    cJSON *json = NULL;
    int status = request_json(task, url, &json, &response);
    if (!task_current(task)) { cJSON_Delete(json); http_clear(&response); return -2; }
    if (status == 400 && response_error_is_journal_expired(json)) {
      SB_DEBUG_LOG("[wetrakr-history] Journal retention expired; restarting from a fresh snapshot\n");
      cJSON_Delete(json); http_clear(&response); return -3;
    }
    if (status != 200) { cJSON_Delete(json); http_clear(&response); return 0; }
    WetrakrJournalPage parsed;
    if (!wetrakr_journal_page_validate(json, &parsed)) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    if (!response.page_count_seen) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    if (!target_visible[0]) {
      if (strlen(parsed.visible_until) >= sizeof target_visible) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
      snprintf(target_visible, sizeof target_visible, "%s", parsed.visible_until);
      expected_pages = response.page_count;
      if (expected_pages == 0) expected_pages = 1;
    } else {
      int64_t first_ms, current_ms;
      if (!wetrakr_sync_iso8601_to_ms(target_visible, &first_ms) ||
          !wetrakr_sync_iso8601_to_ms(parsed.visible_until, &current_ms) || current_ms < first_ms) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
      if (response.page_count < expected_pages) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
    }
    if (expected_pages < 0 || expected_pages > HISTORY_MAX_PAGES) {
      cJSON_Delete(json); http_clear(&response); return 0;
    }
    size_t applied_before = *applied_total;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, parsed.entries) {
      int64_t event_ms, visible_ms;
      const cJSON *action = cJSON_GetObjectItemCaseSensitive(entry, "action_at");
      if (!cJSON_IsString(action) || !wetrakr_sync_iso8601_to_ms(action->valuestring, &event_ms) ||
          !wetrakr_sync_iso8601_to_ms(target_visible, &visible_ms)) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
      if (event_ms > visible_ms) continue; /* new writes belong to the next cycle */
      if (!wetrakr_journal_cursor_should_apply(&state->journal_cursor, entry)) continue;
      WetrakrWatchedJournalEntry watched;
      WetrakrJournalParseResult parsed_row = wetrakr_journal_watched_parse(entry, &watched);
      if (parsed_row == WETRAKR_JOURNAL_INVALID || parsed_row == WETRAKR_JOURNAL_UNSUPPORTED) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
      if (parsed_row == WETRAKR_JOURNAL_READY) {
        /* Persist the raw validated event for the provider apply path before
         * advancing the fetched cursor. The history model remains a remote
         * snapshot; it is not proof that Origin's Library has been updated. */
        if (!wetrakr_history_apply_queue_stage(state->apply_queue, entry)) {
          cJSON_Delete(json); http_clear(&response); return 0;
        }
        WetrakrHistoryResult result = wetrakr_history_model_apply_journal(
            state->model, state->seen_play_ids, &watched);
        if (result == WETRAKR_HISTORY_INVALID || result == WETRAKR_HISTORY_UNSUPPORTED ||
            wetrakr_history_seen_count(state->seen_play_ids) > HISTORY_MAX_PLAYS) {
          cJSON_Delete(json); http_clear(&response); return 0;
        }
        if (result == WETRAKR_HISTORY_APPLIED) (*applied_total)++;
      }
      if (!wetrakr_journal_cursor_advance(&state->journal_cursor, entry)) {
        cJSON_Delete(json); http_clear(&response); return 0;
      }
    }
    if (!save_state(state, path)) { cJSON_Delete(json); http_clear(&response); return 0; }
    SB_DEBUG_LOG("[wetrakr-history] Journal page=%u/%d rows=%zu model-updated=%zu pending-library=%zu visible_until=%s\n",
                 page, expected_pages, parsed.count, *applied_total - applied_before,
                 wetrakr_history_apply_queue_count(state->apply_queue), target_visible);
    cJSON_Delete(json);
    http_clear(&response);
    if (page >= (unsigned)expected_pages) break;
    page++;
  }
  if (!wetrakr_journal_cursor_set_visible(&state->journal_cursor, target_visible)) return 0;
  (void)fetch_show_ids(task, state, from_date);
  if (!task_current(task)) return -2;
  if (finish_bootstrap && !wetrakr_history_state_finish(state)) return 0;
  return save_state(state, path) ? 1 : 0;
}

static int continue_bootstrap(const HistoryTask *task, WetrakrHistorySyncState *state,
                              const char *path, size_t *journal_count) {
  if (state->phase == WETRAKR_HISTORY_SYNC_BOUNDARY) {
    if (!task_current(task)) return -2;
    if (!fetch_boundary(task, state, path)) return task_current(task) ? 0 : -2;
  }
  if (state->phase == WETRAKR_HISTORY_SYNC_MOVIES) {
    int fetched = fetch_compact_target(task, state, path, 1);
    if (fetched != 1) return fetched;
  }
  if (state->phase == WETRAKR_HISTORY_SYNC_EPISODES) {
    int fetched = fetch_compact_target(task, state, path, 0);
    if (fetched != 1) return fetched;
  }
  if (state->phase == WETRAKR_HISTORY_SYNC_JOURNAL && !state->shows_done) {
    int fetched = fetch_compact_shows(task, state, path);
    if (fetched != 1) return fetched;
  }
  if (state->phase == WETRAKR_HISTORY_SYNC_JOURNAL) {
    int caught = journal_catchup(task, state, path, journal_count, 1);
    if (caught != 1) return caught;
  }
  return state->phase == WETRAKR_HISTORY_SYNC_READY ? 1 : 0;
}

static int model_counts(const WetrakrHistorySyncState *state,
                        size_t *movie_count, size_t *episode_count) {
  cJSON *model = wetrakr_history_model_to_json(state->model);
  if (!model) return 0;
  *movie_count = (size_t)cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(model, "movies"));
  *episode_count = (size_t)cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(model, "episodes"));
  cJSON_Delete(model);
  return 1;
}

static int fetch_activity_snapshot(const HistoryTask *task, WetrakrActivitySnapshot *snapshot) {
  if (!snapshot) return 0;
  HistoryHttp response;
  cJSON *json = NULL;
  int status = request_json(task, HISTORY_API "/sync/last_activities", &json, &response);
  if (!task_current(task)) { http_clear(&response); cJSON_Delete(json); return -1; }
  int ok = status == 200 && wetrakr_activity_snapshot_parse(json, snapshot);
  cJSON_Delete(json);
  http_clear(&response);
  return ok ? 1 : 0;
}

static uint32_t watched_activity_mask(void) {
  return (UINT32_C(1) << WETRAKR_ACTIVITY_WATCHED_MOVIES) |
         (UINT32_C(1) << WETRAKR_ACTIVITY_WATCHED_SHOWS) |
         (UINT32_C(1) << WETRAKR_ACTIVITY_WATCHED_EPISODES) |
         (UINT32_C(1) << WETRAKR_ACTIVITY_REMOVED_MOVIES) |
         (UINT32_C(1) << WETRAKR_ACTIVITY_REMOVED_SHOWS) |
         (UINT32_C(1) << WETRAKR_ACTIVITY_REMOVED_EPISODES);
}

/* READY scopes perform marker-driven Journal catch-up. The moving visibility
 * watermark is deliberately excluded from the change mask. A changed marker
 * newer than visible_until is left uncommitted and retried on the next cycle. */
static int run_incremental(const HistoryTask *task, WetrakrHistorySyncState *state,
                           const char *path, size_t *journal_count, int *playback_changed,
                           char *message, size_t message_cap) {
  WetrakrActivitySnapshot latest;
  int fetched = fetch_activity_snapshot(task, &latest);
  if (fetched <= 0) {
    snprintf(message, message_cap, fetched < 0 ? "account changed during activity check" :
                                                   "could not fetch current activity markers");
    return fetched < 0 ? -2 : 0;
  }
  uint32_t all_changed = wetrakr_activity_snapshot_changes(&state->activity_snapshot, &latest);
  uint32_t changed = all_changed & watched_activity_mask();
  uint32_t playback_mask = (UINT32_C(1) << WETRAKR_ACTIVITY_PLAYBACK_MOVIES) |
                           (UINT32_C(1) << WETRAKR_ACTIVITY_PLAYBACK_EPISODES);
  int playback_dirty = (all_changed & playback_mask) != 0;
  if (playback_dirty && playback_changed) *playback_changed = 1;
  if (!changed) {
    /* Playback has no Journal rows. Persist its activity markers and let the
     * main thread refresh Playing lists; the visibility watermark alone still
     * never causes a refresh. The quiet Journal cursor advances at most daily. */
    int64_t cursor_ms = 0, visible_ms = 0;
    if (!state->journal_cursor.valid ||
        !wetrakr_sync_iso8601_to_ms(state->journal_cursor.action_at, &cursor_ms) ||
        !wetrakr_sync_iso8601_to_ms(latest.journal_visible_until, &visible_ms)) {
      snprintf(message, message_cap, "invalid quiet-period Journal checkpoint");
      return 0;
    }
    int advance_cursor = visible_ms > cursor_ms && visible_ms - cursor_ms >= INT64_C(86400000);
    if (advance_cursor || playback_dirty) {
      WetrakrJournalCursor previous = state->journal_cursor;
      if (advance_cursor && !wetrakr_journal_cursor_set_visible(&state->journal_cursor, latest.journal_visible_until)) {
        snprintf(message, message_cap, "could not prepare quiet-period Journal checkpoint");
        return 0;
      }
      if (!wetrakr_history_state_set_activity_snapshot(state, &latest) || !save_state(state, path)) {
        state->journal_cursor = previous;
        snprintf(message, message_cap, "could not persist activity snapshot or quiet-period checkpoint");
        return 0;
      }
      if (advance_cursor)
        SB_DEBUG_LOG("[wetrakr-history] quiet Journal checkpoint advanced to %s\n", latest.journal_visible_until);
    }
    snprintf(message, message_cap, playback_dirty ? "playback activity changed" : "no watched activity changes");
    return 2;
  }
  if (wetrakr_activity_unsettled(&latest, changed)) {
    snprintf(message, message_cap, "watched activity is newer than Journal visibility; deferred");
    return 2;
  }
  int caught = journal_catchup(task, state, path, journal_count, 0);
  if (caught != 1) {
    snprintf(message, message_cap, caught == -2 ? "account changed during incremental Journal sync" :
                                                   "incremental Journal sync failed; checkpoint retained");
    return caught;
  }
  if (!task_current(task) || !wetrakr_history_state_set_activity_snapshot(state, &latest) ||
      !save_state(state, path)) {
    snprintf(message, message_cap, "could not commit incremental activity snapshot");
    return task_current(task) ? 0 : -2;
  }
  snprintf(message, message_cap, "incremental watched Journal synchronized");
  return 2;
}

/* The Journal no longer goes back to the saved checkpoint: as the API asks, the whole
 * watched history is read again. It holds what the events still waiting for the Library
 * said, so they go with the old state. */
static int restart_expired(const char *path, size_t *journal_count, char *message, size_t message_cap) {
  *journal_count = 0;
  if (unlink(path) != 0 && errno != ENOENT) {
    snprintf(message, message_cap, "Journal expired and the saved state could not be replaced");
    return 0;
  }
  SB_DEBUG_LOG("[wetrakr-history] Journal expired; reading the whole watched history again\n");
  return 1;
}

static int run_bootstrap(const HistoryTask *task, const char *scope,
                         char *message, size_t message_cap,
                         size_t *movie_count, size_t *episode_count, size_t *journal_count,
                         int *playback_changed) {
  char path[1200];
  if (!make_state_path(task, scope, path, sizeof path)) {
    snprintf(message, message_cap, "history state path is too long"); return 0;
  }
  for (int attempt = 0; attempt < 2; attempt++) {
    WetrakrHistorySyncState *state = NULL;
    int loaded = wetrakr_history_state_load_file(path, scope, &state);
    if (loaded < 0) {
      snprintf(message, message_cap, "existing history state is corrupt or belongs to another scope");
      return 0;
    }
    if (!loaded) state = wetrakr_history_state_new(scope);
    if (!state) { snprintf(message, message_cap, "could not allocate history state"); return 0; }
    if (state->phase == WETRAKR_HISTORY_SYNC_READY && state->shows_done) {
      /* Episodes left out of the Library for want of these: all is gone through once more, now that they have them */
      if (fetch_show_ids(task, state, NULL)) {
        state->library_snapshot_applied = 0;
        if (!task_current(task) || !save_state(state, path)) {
          int current = task_current(task);
          wetrakr_history_state_free(state);
          snprintf(message, message_cap, "could not keep the shows of the watched episodes");
          return current ? 0 : -1;
        }
      }
      int counted = model_counts(state, movie_count, episode_count);
      if (!counted) {
        wetrakr_history_state_free(state);
        snprintf(message, message_cap, "could not read saved history model");
        return 0;
      }
      int incremental = run_incremental(task, state, path, journal_count, playback_changed, message, message_cap);
      wetrakr_history_state_free(state);
      if (incremental == -3 && attempt == 0 && restart_expired(path, journal_count, message, message_cap)) continue;
      return incremental;
    }
    int status = continue_bootstrap(task, state, path, journal_count);
    if (status == -3 && attempt == 0) {
      wetrakr_history_state_free(state);
      if (!restart_expired(path, journal_count, message, message_cap)) return 0;
      continue;
    }
    if (status != 1) {
      wetrakr_history_state_free(state);
      snprintf(message, message_cap, status == -2 ? "account changed during watched-history bootstrap" :
                                                   "watched-history bootstrap failed; checkpoint retained");
      return status == -2 ? -1 : 0;
    }
    if (!task_current(task) || !model_counts(state, movie_count, episode_count)) {
      wetrakr_history_state_free(state);
      snprintf(message, message_cap, "account changed or history summary failed before completion");
      return -1;
    }
    wetrakr_history_state_free(state);
    if (playback_changed) *playback_changed = 1;
    snprintf(message, message_cap, "watched history snapshot and Journal catch-up persisted");
    return 1;
  }
  snprintf(message, message_cap, "Journal expired again during fresh watched-history bootstrap");
  return 0;
}

static void worker_finish(WetrakrHistoryWorkerResult result, const char *message,
                          const char *scope, size_t movies, size_t episodes, size_t journal,
                          int playback_changed) {
  pthread_mutex_lock(&worker.mutex);
  worker.result = result;
  snprintf(worker.message, sizeof worker.message, "%s", message ? message : "");
  snprintf(worker.scope, sizeof worker.scope, "%s", scope ? scope : "");
  worker.movies = movies; worker.episodes = episodes; worker.journal = journal;
  worker.playback_changed = playback_changed;
  worker.done = 1;
  pthread_mutex_unlock(&worker.mutex);
}

static void *history_worker_main(void *arg) {
  HistoryTask *task = arg;
  char account_id[128] = "", scope[65] = "", message[WETRAKR_HISTORY_WORKER_MESSAGE_CAP] = "";
  size_t movies = 0, episodes = 0, journal = 0;
  int playback_changed = 0;
  WetrakrHistoryWorkerResult result = WETRAKR_HISTORY_WORKER_FAILED;
  if (!task_current(task)) {
    result = WETRAKR_HISTORY_WORKER_CANCELLED;
    snprintf(message, sizeof message, "stale account or authorization generation");
    goto done;
  }
  if (!fetch_account_id(task, account_id)) {
    snprintf(message, sizeof message, "could not identify the authenticated WeTrakr account");
    goto done;
  }
  if (!wetrakr_sync_scope_hash(account_id, task->origin_kind, task->origin_id, scope)) {
    snprintf(message, sizeof message, "could not create the account/profile synchronization scope");
    goto done;
  }
  if (!task_current(task)) {
    result = WETRAKR_HISTORY_WORKER_CANCELLED;
    snprintf(message, sizeof message, "account changed after identity lookup");
    goto done;
  }
  int status = run_bootstrap(task, scope, message, sizeof message, &movies, &episodes, &journal,
                             &playback_changed);
  if (status == 1) result = WETRAKR_HISTORY_WORKER_BOOTSTRAPPED;
  else if (status == 2) result = WETRAKR_HISTORY_WORKER_ALREADY_READY;
  else if (status == -3) result = WETRAKR_HISTORY_WORKER_JOURNAL_EXPIRED;
  else if (status < 0) result = WETRAKR_HISTORY_WORKER_CANCELLED;
  else result = WETRAKR_HISTORY_WORKER_FAILED;
done:
  secure_clear(task->access_token, sizeof task->access_token);
  secure_clear(task, sizeof *task);
  free(task);
  worker_finish(result, message, scope, movies, episodes, journal, playback_changed);
  return NULL;
}

void wetrakr_history_worker_set_generation(unsigned account_generation,
                                           unsigned auth_generation) {
  __atomic_store_n(&current_account_generation, account_generation, __ATOMIC_RELEASE);
  __atomic_store_n(&current_auth_generation, auth_generation, __ATOMIC_RELEASE);
}

int wetrakr_history_worker_start(const char *client_id, const char *access_token,
                                 unsigned account_generation, unsigned auth_generation,
                                 const char *origin_kind, const char *origin_id,
                                 const char *data_dir) {
  if (!client_id || !*client_id || strlen(client_id) >= 160 ||
      !access_token || !*access_token || strlen(access_token) >= 2048 ||
      !origin_kind || (strcmp(origin_kind, "nuvio") && strcmp(origin_kind, "stremio")) ||
      !origin_id || !*origin_id || strlen(origin_id) >= 256 ||
      !data_dir || !*data_dir || strlen(data_dir) >= 1024) return -1;
  pthread_mutex_lock(&worker.mutex);
  if (worker.running) { pthread_mutex_unlock(&worker.mutex); return 0; }
  HistoryTask *task = calloc(1, sizeof *task);
  if (!task) { pthread_mutex_unlock(&worker.mutex); return -1; }
  snprintf(task->client_id, sizeof task->client_id, "%s", client_id);
  snprintf(task->access_token, sizeof task->access_token, "%s", access_token);
  snprintf(task->origin_kind, sizeof task->origin_kind, "%s", origin_kind);
  snprintf(task->origin_id, sizeof task->origin_id, "%s", origin_id);
  snprintf(task->data_dir, sizeof task->data_dir, "%s", data_dir);
  task->account_generation = account_generation;
  task->auth_generation = auth_generation;
  __atomic_store_n(&current_account_generation, account_generation, __ATOMIC_RELEASE);
  __atomic_store_n(&current_auth_generation, auth_generation, __ATOMIC_RELEASE);
  worker.done = 0;
  worker.running = 1;
  worker.message[0] = worker.scope[0] = 0;
  if (pthread_create(&worker.thread, NULL, history_worker_main, task) != 0) {
    worker.running = 0;
    secure_clear(task->access_token, sizeof task->access_token);
    free(task);
    pthread_mutex_unlock(&worker.mutex);
    return -1;
  }
  pthread_mutex_unlock(&worker.mutex);
  return 1;
}

int wetrakr_history_worker_poll(WetrakrHistoryWorkerResult *result,
                                char *message, size_t message_cap,
                                char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP],
                                size_t *movie_count, size_t *episode_count,
                                size_t *journal_count, int *playback_changed) {
  pthread_mutex_lock(&worker.mutex);
  if (!worker.running || !worker.done) { pthread_mutex_unlock(&worker.mutex); return 0; }
  pthread_t thread = worker.thread;
  WetrakrHistoryWorkerResult r = worker.result;
  char msg[sizeof worker.message], sc[sizeof worker.scope];
  snprintf(msg, sizeof msg, "%s", worker.message);
  snprintf(sc, sizeof sc, "%s", worker.scope);
  size_t movies = worker.movies, episodes = worker.episodes, journal = worker.journal;
  int playback = worker.playback_changed;
  worker.running = 0;
  worker.done = 0;
  pthread_mutex_unlock(&worker.mutex);
  pthread_join(thread, NULL);
  if (result) *result = r;
  if (message && message_cap) snprintf(message, message_cap, "%s", msg);
  if (scope) snprintf(scope, WETRAKR_HISTORY_WORKER_SCOPE_CAP, "%s", sc);
  if (movie_count) *movie_count = movies;
  if (episode_count) *episode_count = episodes;
  if (journal_count) *journal_count = journal;
  if (playback_changed) *playback_changed = playback;
  return 1;
}
