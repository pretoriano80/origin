/* Background bootstrap of WeTrakr watched history. The worker performs all HTTP,
 * JSON parsing, reconciliation and persistence off the rendering thread. */
#ifndef SB_WETRAKR_HISTORY_WORKER_H
#define SB_WETRAKR_HISTORY_WORKER_H

#include <stddef.h>

#define WETRAKR_HISTORY_WORKER_MESSAGE_CAP 256
#define WETRAKR_HISTORY_WORKER_SCOPE_CAP 65

typedef enum {
  WETRAKR_HISTORY_WORKER_FAILED = -1,
  WETRAKR_HISTORY_WORKER_CANCELLED = 0,
  WETRAKR_HISTORY_WORKER_BOOTSTRAPPED = 1,
  WETRAKR_HISTORY_WORKER_ALREADY_READY = 2,
  WETRAKR_HISTORY_WORKER_JOURNAL_EXPIRED = 3
} WetrakrHistoryWorkerResult;

/* Called from the main thread each frame. A running worker notices account or
 * authorization changes between requests and discards stale work. */
void wetrakr_history_worker_set_generation(unsigned account_generation,
                                           unsigned auth_generation);

/* Starts one detached-from-UI (joinable) worker. Strings are copied before return.
 * origin_kind must be "nuvio" or "stremio"; origin_id must identify the active
 * account/profile. data_dir is store_data_dir(). Returns 1 when started, 0 busy,
 * -1 for invalid arguments or thread creation failure. */
int wetrakr_history_worker_start(const char *client_id, const char *access_token,
                                 unsigned account_generation, unsigned auth_generation,
                                 const char *origin_kind, const char *origin_id,
                                 const char *data_dir);

/* Non-blocking poll. Returns 1 once a result is available, otherwise 0. A result
 * is consumed and the worker thread joined before this returns. */
int wetrakr_history_worker_poll(WetrakrHistoryWorkerResult *result,
                                char *message, size_t message_cap,
                                char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP],
                                size_t *movie_count, size_t *episode_count,
                                size_t *journal_count, int *playback_changed);

#endif
