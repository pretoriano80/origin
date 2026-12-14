#include "core/wetrakr_history_reconcile.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

int wetrakr_history_merge_count(int local_count, int remote_count,
                                int baseline_count, int baseline_valid,
                                WetrakrHistoryCountMerge *out) {
  if (!out || local_count < 0 || remote_count < 0 || baseline_count < 0 ||
      (baseline_valid != 0 && baseline_valid != 1)) return 0;
  memset(out, 0, sizeof *out);
  out->local_count = local_count;
  out->remote_count = remote_count;
  out->baseline_count = baseline_count;
  out->baseline_valid = baseline_valid;
  out->merged_count = local_count;
  out->next_baseline_count = baseline_count;

  /* Counts on the two services may describe the same plays (Origin scrobbles
   * can become WeTrakr history). Without a play-id-to-local-play mapping, never
   * sum them: max is the only non-double-counting merge. */
  out->merged_count = local_count > remote_count ? local_count : remote_count;
  if (!baseline_valid) {
    out->next_baseline_count = remote_count;
    out->baseline_advanced = 1;
    return 1;
  }
  if (remote_count < baseline_count) {
    out->remote_decreased = 1;
    return 1; /* Do not erase a play whose origin is not known. */
  }
  if (remote_count != baseline_count) {
    out->next_baseline_count = remote_count;
    out->baseline_advanced = 1;
  }
  return 1;
}

int wetrakr_history_merge_latest(const char *local_at, const char *remote_at,
                                 char *out, unsigned out_cap) {
  if (!local_at || !remote_at || !out || !out_cap) return -1;
  out[0] = 0;
  int64_t local_ms = 0, remote_ms = 0;
  int has_local = local_at[0] != 0, has_remote = remote_at[0] != 0;
  if (has_local && !wetrakr_sync_iso8601_to_ms(local_at, &local_ms)) return -1;
  if (has_remote && !wetrakr_sync_iso8601_to_ms(remote_at, &remote_ms)) return -1;
  if (!has_local && !has_remote) return 0;
  const char *chosen = !has_local ? remote_at : !has_remote ? local_at :
                       remote_ms > local_ms ? remote_at : local_at;
  size_t n = strlen(chosen);
  if (n >= out_cap) return -1;
  memcpy(out, chosen, n + 1);
  return 1;
}

int wetrakr_history_local_timestamp_is_real(const char *last_at, const char *created_at,
                                            int has_local_activity) {
  if (!last_at || !*last_at) return 0;
  if (has_local_activity) return 1;
  if (!created_at || !*created_at) return 1;
  return strcmp(last_at, created_at) != 0;
}

int wetrakr_history_merge_episode_watched(int local_watched, int remote_play_count) {
  if (remote_play_count < 0) return -1;
  return (local_watched != 0 || remote_play_count > 0) ? 1 : 0;
}
