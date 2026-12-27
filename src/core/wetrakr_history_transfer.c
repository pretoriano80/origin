#include "core/wetrakr_history_transfer.h"
#include "core/wetrakr_history_state.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TRANSFER_JSON_MAX (2u * 1024u * 1024u)

typedef enum { OP_NONE, OP_EXPORT, OP_ACK } TransferOp;
typedef struct {
  pthread_mutex_t mutex;
  pthread_t thread;
  int running, done, result;
  TransferOp op;
  char data_dir[1024];
  char scope[WETRAKR_HISTORY_SCOPE_CAP];
  size_t limit, ack_count, queue_count;
  WetrakrHistoryManifestCursor cursor, next;
  int manifest_done, snapshot_applied, full, mark_snapshot_applied;
  char *batch_json;
} TransferWorker;

static TransferWorker transfer = { .mutex = PTHREAD_MUTEX_INITIALIZER };

/* The model a pass is read from, kept between its pages: read again for each, a long history was some hundreds of
 * parses of the whole file. Only the worker touches it (one at a time, joined before the next). */
static struct {
  char path[WETRAKR_HISTORY_TRANSFER_PATH_CAP];
  long long inode, size, mtime;
  int full, snapshot_applied;
  size_t queue_count;
  cJSON *model;
} pass;

static void pass_drop(void) {
  cJSON_Delete(pass.model);
  memset(&pass, 0, sizeof pass);
}

static int state_path(const char *data_dir, const char *scope, char *out, size_t cap) {
  if (!data_dir || !*data_dir || strlen(data_dir) >= 1024 || !scope || strlen(scope) != 64)
    return 0;
  for (size_t i = 0; i < 64; i++) {
    char c = scope[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
  }
  int n = snprintf(out, cap, "%s/wetrakr.history.%s.json", data_dir, scope);
  return n > 0 && (size_t)n < cap;
}

static int by_id(const void *a, const void *b) {
  long long x = *(const long long *)a, y = *(const long long *)b;
  return x < y ? -1 : x > y;
}
typedef struct { long long *id; size_t n; } IdSet;
static int id_in(const IdSet *s, const char *key) { /* "show:season:episode", or an id alone */
  long long id = strtoll(key ? key : "", NULL, 10);
  return s->n && bsearch(&id, s->id, s->n, sizeof *s->id, by_id) != NULL;
}
static void keep_only(cJSON *map, const IdSet *ids) {
  for (cJSON *r = map ? map->child : NULL, *next; r; r = next) {
    next = r->next;
    if (!id_in(ids, r->string)) cJSON_Delete(cJSON_DetachItemViaPointer(map, r));
  }
}
/* the titles the waiting Journal events are about, and no other */
static int keep_queued(cJSON *model, const WetrakrHistoryApplyQueue *queue) {
  cJSON *q = wetrakr_history_apply_queue_to_json(queue);
  const cJSON *events = cJSON_GetObjectItemCaseSensitive(q, "events"), *e;
  size_t cap = (size_t)cJSON_GetArraySize(events) + 1;
  IdSet movies = { malloc(cap * sizeof(long long)), 0 }, shows = { malloc(cap * sizeof(long long)), 0 };
  int ok = q && movies.id && shows.id;
  if (ok) {
    cJSON_ArrayForEach(e, events) {
      const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "type"));
      if (!type) continue;
      int part = !strcmp(type, "episode") || !strcmp(type, "season");
      const cJSON *id = cJSON_GetObjectItemCaseSensitive(e, part ? "media_id" : "id");
      if (!cJSON_IsNumber(id)) continue;
      IdSet *s = !strcmp(type, "movie") ? &movies : &shows;
      s->id[s->n++] = (long long)id->valuedouble;
    }
    qsort(movies.id, movies.n, sizeof *movies.id, by_id);
    qsort(shows.id, shows.n, sizeof *shows.id, by_id);
    keep_only(cJSON_GetObjectItemCaseSensitive(model, "movies"), &movies);
    keep_only(cJSON_GetObjectItemCaseSensitive(model, "episodes"), &shows);
  }
  free(movies.id); free(shows.id); cJSON_Delete(q);
  return ok;
}
typedef struct { long long show; int at; cJSON *item; } EpisodeAt;
static int by_show(const void *a, const void *b) {
  const EpisodeAt *x = a, *y = b;
  return x->show != y->show ? (x->show < y->show ? -1 : 1) : x->at - y->at;
}
/* A page holds one show: its episodes stand together, not in the order they were watched, or two shows watched in
 * turns would be a page for each episode. */
static int group_episodes(cJSON *model) {
  cJSON *map = cJSON_GetObjectItemCaseSensitive(model, "episodes");
  int n = cJSON_GetArraySize(map), i = 0;
  if (n < 2) return 1;
  EpisodeAt *v = malloc((size_t)n * sizeof *v);
  if (!v) return 0;
  for (cJSON *r = map->child; r; r = r->next, i++)
    v[i] = (EpisodeAt){ strtoll(r->string ? r->string : "", NULL, 10), i, r };
  qsort(v, (size_t)n, sizeof *v, by_show);
  for (i = 0; i < n; i++) {
    v[i].item->next = i + 1 < n ? v[i + 1].item : NULL;
    v[i].item->prev = v[i ? i - 1 : n - 1].item; /* (the first one's is the last, as cJSON keeps it) */
  }
  map->child = v[0].item;
  free(v);
  return 1;
}
static int pass_load(const char *path, const char *scope, int full) {
  struct stat st;
  if (stat(path, &st) != 0) { pass_drop(); return 0; }
  if (pass.model && !strcmp(pass.path, path) && pass.inode == (long long)st.st_ino &&
      pass.size == (long long)st.st_size && pass.mtime == (long long)st.st_mtime && pass.full == full) return 1;
  pass_drop();
  WetrakrHistorySyncState *state = NULL;
  if (wetrakr_history_state_load_file(path, scope, &state) != 1 || !state) return 0;
  snprintf(pass.path, sizeof pass.path, "%s", path);
  pass.inode = (long long)st.st_ino;
  pass.size = (long long)st.st_size;
  pass.mtime = (long long)st.st_mtime;
  pass.full = full;
  pass.snapshot_applied = state->library_snapshot_applied;
  pass.queue_count = wetrakr_history_apply_queue_count(state->apply_queue);
  pass.model = wetrakr_history_model_to_json(state->model);
  int ok = pass.model != NULL;
  if (ok && pass.snapshot_applied && !full) ok = keep_queued(pass.model, state->apply_queue);
  if (ok) ok = group_episodes(pass.model);
  wetrakr_history_state_free(state);
  if (!ok) pass_drop();
  return ok;
}

static void *transfer_main(void *unused) {
  (void)unused;
  char path[WETRAKR_HISTORY_TRANSFER_PATH_CAP];
  char data_dir[1024], scope[WETRAKR_HISTORY_SCOPE_CAP];
  WetrakrHistoryManifestCursor cursor;
  size_t limit, ack_count;
  int mark_snapshot_applied, full;
  TransferOp op;
  pthread_mutex_lock(&transfer.mutex);
  snprintf(data_dir, sizeof data_dir, "%s", transfer.data_dir);
  snprintf(scope, sizeof scope, "%s", transfer.scope);
  cursor = transfer.cursor;
  limit = transfer.limit;
  ack_count = transfer.ack_count;
  mark_snapshot_applied = transfer.mark_snapshot_applied;
  full = transfer.full;
  op = transfer.op;
  pthread_mutex_unlock(&transfer.mutex);

  int result = WETRAKR_HISTORY_TRANSFER_FAILED;
  char *batch_json = NULL;
  WetrakrHistoryManifestCursor next = {0};
  int manifest_done = 0;
  size_t queue_count = 0;
  int snapshot_applied = 0;
  WetrakrHistorySyncState *state = NULL;
  if (!state_path(data_dir, scope, path, sizeof path)) goto finished;
  if (op == OP_EXPORT) {
    if (!pass_load(path, scope, full)) goto finished;
    queue_count = pass.queue_count;
    snapshot_applied = pass.snapshot_applied;
    cJSON *batch;
    if (snapshot_applied && queue_count == 0 && !full) {
      batch = cJSON_CreateArray();
      manifest_done = 1;
    } else {
      batch = wetrakr_history_manifest_batch(pass.model, &cursor, limit, &next, &manifest_done);
      /* Whole shows and seasons counted as watched are not plays: they stay in the model, with nothing to apply. */
      if (batch && next.valid && (!strcmp(next.section, "shows") || !strcmp(next.section, "seasons")))
        manifest_done = 1;
    }
    batch_json = batch ? cJSON_PrintUnformatted(batch) : NULL;
    cJSON_Delete(batch);
    if (batch_json && strlen(batch_json) <= TRANSFER_JSON_MAX) result = WETRAKR_HISTORY_TRANSFER_OK;
    if (manifest_done || result != WETRAKR_HISTORY_TRANSFER_OK) pass_drop();
    goto finished;
  }
  pass_drop();
  if (wetrakr_history_state_load_file(path, scope, &state) != 1 || !state)
    goto finished;

  queue_count = wetrakr_history_apply_queue_count(state->apply_queue);
  snapshot_applied = state->library_snapshot_applied;
  if (ack_count > queue_count || !wetrakr_history_apply_queue_ack(state->apply_queue, ack_count))
    goto finished;
  if (mark_snapshot_applied) state->library_snapshot_applied = 1;
  if (!wetrakr_history_state_save_file(state, path)) goto finished;
  result = WETRAKR_HISTORY_TRANSFER_OK;

finished:
  wetrakr_history_state_free(state);
  pthread_mutex_lock(&transfer.mutex);
  transfer.result = result;
  transfer.batch_json = batch_json;
  transfer.next = next;
  transfer.manifest_done = manifest_done;
  transfer.queue_count = queue_count;
  transfer.snapshot_applied = snapshot_applied;
  transfer.done = 1;
  pthread_mutex_unlock(&transfer.mutex);
  return NULL;
}

static int start_common(const char *data_dir, const char *scope, TransferOp op,
                        const WetrakrHistoryManifestCursor *cursor,
                        size_t limit, size_t ack_count, int mark_snapshot_applied, int full) {
  if (!data_dir || !*data_dir || strlen(data_dir) >= sizeof transfer.data_dir ||
      !scope || strlen(scope) != 64) return -1;
  pthread_mutex_lock(&transfer.mutex);
  if (transfer.running) { pthread_mutex_unlock(&transfer.mutex); return 0; }
  free(transfer.batch_json);
  transfer.batch_json = NULL;
  snprintf(transfer.data_dir, sizeof transfer.data_dir, "%s", data_dir);
  snprintf(transfer.scope, sizeof transfer.scope, "%s", scope);
  transfer.op = op;
  transfer.cursor = cursor ? *cursor : (WetrakrHistoryManifestCursor){0};
  transfer.limit = !limit || limit > 128u ? 128u : limit;
  transfer.ack_count = ack_count;
  transfer.mark_snapshot_applied = mark_snapshot_applied != 0;
  transfer.full = full != 0;
  transfer.done = 0;
  transfer.result = WETRAKR_HISTORY_TRANSFER_FAILED;
  transfer.running = 1;
  if (pthread_create(&transfer.thread, NULL, transfer_main, NULL) != 0) {
    transfer.running = 0;
    transfer.op = OP_NONE;
    pthread_mutex_unlock(&transfer.mutex);
    return -1;
  }
  pthread_mutex_unlock(&transfer.mutex);
  return 1;
}

int wetrakr_history_transfer_export_start(const char *data_dir, const char *scope,
                                          const WetrakrHistoryManifestCursor *cursor,
                                          size_t limit, int full) {
  /* Section transitions deliberately use an empty after_key to start the
   * next manifest section. Only the section name is mandatory for a valid
   * cursor; rejecting an empty anchor made multi-section exports stop early. */
  if (!cursor || (cursor->valid && !cursor->section[0])) return -1;
  return start_common(data_dir, scope, OP_EXPORT, cursor, limit, 0, 0, full);
}

int wetrakr_history_transfer_export_poll(cJSON **batch,
                                         WetrakrHistoryManifestCursor *next,
                                         int *done, size_t *queue_count,
                                         int *snapshot_applied) {
  if (!batch || !next || !done || !queue_count || !snapshot_applied) return -1;
  pthread_mutex_lock(&transfer.mutex);
  if (!transfer.running || !transfer.done || transfer.op != OP_EXPORT) {
    pthread_mutex_unlock(&transfer.mutex);
    return 0;
  }
  pthread_t thread = transfer.thread;
  int result = transfer.result;
  char *raw = transfer.batch_json;
  transfer.batch_json = NULL;
  *next = transfer.next;
  *done = transfer.manifest_done;
  *queue_count = transfer.queue_count;
  *snapshot_applied = transfer.snapshot_applied;
  transfer.running = 0;
  transfer.done = 0;
  transfer.op = OP_NONE;
  pthread_mutex_unlock(&transfer.mutex);
  pthread_join(thread, NULL);
  *batch = NULL;
  if (result == WETRAKR_HISTORY_TRANSFER_OK && raw) {
    *batch = cJSON_Parse(raw);
    if (!cJSON_IsArray(*batch)) { cJSON_Delete(*batch); *batch = NULL; result = WETRAKR_HISTORY_TRANSFER_FAILED; }
  } else result = WETRAKR_HISTORY_TRANSFER_FAILED;
  free(raw);
  return result;
}

int wetrakr_history_transfer_ack_start(const char *data_dir, const char *scope,
                                       size_t count, int mark_snapshot_applied) {
  return start_common(data_dir, scope, OP_ACK, NULL, 0, count, mark_snapshot_applied, 0);
}

int wetrakr_history_transfer_ack_poll(void) {
  pthread_mutex_lock(&transfer.mutex);
  if (!transfer.running || !transfer.done || transfer.op != OP_ACK) {
    pthread_mutex_unlock(&transfer.mutex);
    return 0;
  }
  pthread_t thread = transfer.thread;
  int result = transfer.result;
  transfer.running = 0;
  transfer.done = 0;
  transfer.op = OP_NONE;
  pthread_mutex_unlock(&transfer.mutex);
  pthread_join(thread, NULL);
  return result == WETRAKR_HISTORY_TRANSFER_OK ? 1 : -1;
}

int wetrakr_history_transfer_busy(void) {
  pthread_mutex_lock(&transfer.mutex);
  int busy = transfer.running;
  pthread_mutex_unlock(&transfer.mutex);
  return busy;
}
