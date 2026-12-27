/* Asynchronous, worker-owned access to the durable watched-history state.
 * The rendering thread receives only bounded manifest JSON and never opens or
 * writes the history state file. */
#ifndef SB_WETRAKR_HISTORY_TRANSFER_H
#define SB_WETRAKR_HISTORY_TRANSFER_H

#include <stddef.h>
#include "cJSON.h"
#include "core/wetrakr_history_manifest.h"

#define WETRAKR_HISTORY_TRANSFER_PATH_CAP 1200

typedef enum {
  WETRAKR_HISTORY_TRANSFER_OK = 1,
  WETRAKR_HISTORY_TRANSFER_EMPTY = 2,
  WETRAKR_HISTORY_TRANSFER_FAILED = -1
} WetrakrHistoryTransferResult;

/* Starts an asynchronous read/export of one bounded manifest page. Only one
 * transfer operation may be active. data_dir/scope are copied before return.
 * full: every title. Otherwise, once a whole pass was acknowledged, only those the waiting Journal events are about. */
int wetrakr_history_transfer_export_start(const char *data_dir, const char *scope,
                                          const WetrakrHistoryManifestCursor *cursor,
                                          size_t limit, int full);
/* Non-blocking poll. On success, *batch is caller-owned (possibly empty), and
 * next/done/queue_count describe the exact state snapshot used for this page. */
int wetrakr_history_transfer_export_poll(cJSON **batch,
                                         WetrakrHistoryManifestCursor *next,
                                         int *done, size_t *queue_count, int *snapshot_applied);

/* Acknowledge queue entries only after the corresponding provider batch has
 * been durably saved. The file is reloaded and modified on a worker thread. */
int wetrakr_history_transfer_ack_start(const char *data_dir, const char *scope,
                                       size_t count, int mark_snapshot_applied);
int wetrakr_history_transfer_ack_poll(void);
int wetrakr_history_transfer_busy(void);

#endif
