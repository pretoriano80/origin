#include "core/wetrakr_history_transfer.h"
#include "core/wetrakr_history_state.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
  int manifest_done, queue_additions_only, snapshot_applied, membership_pending, mark_snapshot_applied;
  char *batch_json;
} TransferWorker;

static TransferWorker transfer = { .mutex = PTHREAD_MUTEX_INITIALIZER };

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

static void *transfer_main(void *unused) {
  (void)unused;
  char path[WETRAKR_HISTORY_TRANSFER_PATH_CAP];
  char data_dir[1024], scope[WETRAKR_HISTORY_SCOPE_CAP];
  WetrakrHistoryManifestCursor cursor;
  size_t limit, ack_count;
  int mark_snapshot_applied;
  TransferOp op;
  pthread_mutex_lock(&transfer.mutex);
  snprintf(data_dir, sizeof data_dir, "%s", transfer.data_dir);
  snprintf(scope, sizeof scope, "%s", transfer.scope);
  cursor = transfer.cursor;
  limit = transfer.limit;
  ack_count = transfer.ack_count;
  mark_snapshot_applied = transfer.mark_snapshot_applied;
  op = transfer.op;
  pthread_mutex_unlock(&transfer.mutex);

  int result = WETRAKR_HISTORY_TRANSFER_FAILED;
  char *batch_json = NULL;
  WetrakrHistoryManifestCursor next = {0};
  int manifest_done = 0;
  size_t queue_count = 0;
  int queue_additions_only = 0;
  int snapshot_applied = 0;
  int membership_pending = 0;
  WetrakrHistorySyncState *state = NULL;
  if (!state_path(data_dir, scope, path, sizeof path) ||
      wetrakr_history_state_load_file(path, scope, &state) != 1 || !state)
    goto finished;

  queue_count = wetrakr_history_apply_queue_count(state->apply_queue);
  queue_additions_only = wetrakr_history_apply_queue_additions_only(state->apply_queue);
  snapshot_applied = state->library_snapshot_applied;
  if (op == OP_EXPORT) {
    if (snapshot_applied && queue_count == 0) {
      cJSON *empty = cJSON_CreateArray();
      batch_json = empty ? cJSON_PrintUnformatted(empty) : NULL;
      cJSON_Delete(empty);
      if (!batch_json) goto finished;
      manifest_done = 1;
      result = WETRAKR_HISTORY_TRANSFER_OK;
      goto finished;
    }
    cJSON *model = wetrakr_history_model_to_json(state->model);
    if (!model) goto finished;
    membership_pending = wetrakr_history_manifest_has_unrepresented_membership(model);
    cJSON *batch = wetrakr_history_manifest_batch(model, &cursor, limit, &next, &manifest_done);
    cJSON_Delete(model);
    if (!batch) goto finished;
    batch_json = cJSON_PrintUnformatted(batch);
    cJSON_Delete(batch);
    if (!batch_json || strlen(batch_json) > TRANSFER_JSON_MAX) goto finished;
    result = WETRAKR_HISTORY_TRANSFER_OK;
  } else if (op == OP_ACK) {
    if (ack_count > queue_count || !wetrakr_history_apply_queue_ack(state->apply_queue, ack_count))
      goto finished;
    if (mark_snapshot_applied) state->library_snapshot_applied = 1;
    if (!wetrakr_history_state_save_file(state, path)) goto finished;
    result = WETRAKR_HISTORY_TRANSFER_OK;
  }

finished:
  wetrakr_history_state_free(state);
  pthread_mutex_lock(&transfer.mutex);
  transfer.result = result;
  transfer.batch_json = batch_json;
  transfer.next = next;
  transfer.manifest_done = manifest_done;
  transfer.queue_count = queue_count;
  transfer.queue_additions_only = queue_additions_only;
  transfer.snapshot_applied = snapshot_applied;
  transfer.membership_pending = membership_pending;
  transfer.done = 1;
  pthread_mutex_unlock(&transfer.mutex);
  return NULL;
}

static int start_common(const char *data_dir, const char *scope, TransferOp op,
                        const WetrakrHistoryManifestCursor *cursor,
                        size_t limit, size_t ack_count, int mark_snapshot_applied) {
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
                                          size_t limit) {
  /* Section transitions deliberately use an empty after_key to start the
   * next manifest section. Only the section name is mandatory for a valid
   * cursor; rejecting an empty anchor made multi-section exports stop early. */
  if (!cursor || (cursor->valid && !cursor->section[0])) return -1;
  return start_common(data_dir, scope, OP_EXPORT, cursor, limit, 0, 0);
}

int wetrakr_history_transfer_export_poll(cJSON **batch,
                                         WetrakrHistoryManifestCursor *next,
                                         int *done, size_t *queue_count,
                                         int *queue_additions_only,
                                         int *snapshot_applied, int *membership_pending) {
  if (!batch || !next || !done || !queue_count || !queue_additions_only ||
      !snapshot_applied || !membership_pending) return -1;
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
  *queue_additions_only = transfer.queue_additions_only;
  *snapshot_applied = transfer.snapshot_applied;
  *membership_pending = transfer.membership_pending;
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
  return start_common(data_dir, scope, OP_ACK, NULL, 0, count, mark_snapshot_applied);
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
