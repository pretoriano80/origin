/* Bounded, provider-neutral export of the compact watched-history model.
 * The caller persists the cursor and must not acknowledge Journal events until
 * the resulting Origin batch has been durably applied. */
#ifndef SB_WETRAKR_HISTORY_MANIFEST_H
#define SB_WETRAKR_HISTORY_MANIFEST_H

#include <stddef.h>
#include "cJSON.h"

typedef struct {
  char section[16]; /* movies or episodes */
  char after_key[96];
  int valid;
} WetrakrHistoryManifestCursor;

/* Returns an owned array of at most limit rows (capped at 128). Each row is a
 * compact remote target summary, not an Origin Library mutation. next_cursor
 * is the position after the last returned row. done is true only when both
 * model sections have been exhausted. */

cJSON *wetrakr_history_manifest_batch(const cJSON *model_json,
                                      const WetrakrHistoryManifestCursor *cursor,
                                      size_t limit,
                                      WetrakrHistoryManifestCursor *next_cursor,
                                      int *done);
/* The newest date among the watched rows of a batch; "" for none. Points into the batch */
const char *wetrakr_history_manifest_latest(const cJSON *batch);

#endif
