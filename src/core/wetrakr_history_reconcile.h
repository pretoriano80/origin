/* Conservative merge rules for importing WeTrakr watched history into Origin.
 * This module is pure: callers provide persisted baseline values and receive a
 * decision. It never mutates the Library or performs I/O. */
#ifndef SB_WETRAKR_HISTORY_RECONCILE_H
#define SB_WETRAKR_HISTORY_RECONCILE_H

#include <stdint.h>
#include "core/wetrakr_sync_state.h"

typedef struct {
  int local_count;
  int remote_count;
  int baseline_count;
  int baseline_valid;
  int merged_count;
  int next_baseline_count;
  int baseline_advanced;
  int remote_decreased;
} WetrakrHistoryCountMerge;

/* Merge uses max(local, remote) to avoid double-counting history that may
 * already exist on both sides. A remote decrease is reported but never
 * subtracts potentially local-only plays; its baseline is retained until
 * exact play ownership can be resolved. */
int wetrakr_history_merge_count(int local_count, int remote_count,
                               int baseline_count, int baseline_valid,
                               WetrakrHistoryCountMerge *out);

/* Returns 1 and copies the later valid ISO-8601 timestamp, 0 if both are empty,
 * or -1 if either non-empty input is malformed. The output may alias neither input. */
int wetrakr_history_merge_latest(const char *local_at, const char *remote_at,
                                 char *out, unsigned out_cap);
/* Origin initializes state.lastWatched to the Library item's _ctime. That is
 * a placeholder, not a playback timestamp. Ignore it unless local watch/resume
 * state proves it represents real activity. */
int wetrakr_history_local_timestamp_is_real(const char *last_at, const char *created_at,
                                            int has_local_activity);

/* Episode state is additive at this stage. Show-level Watched membership is
 * deliberately not interpreted as every episode being watched. */
int wetrakr_history_merge_episode_watched(int local_watched, int remote_play_count);

#endif
