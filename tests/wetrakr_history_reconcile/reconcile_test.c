#include "core/wetrakr_history_reconcile.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static void test_initial_merge(void) {
  WetrakrHistoryCountMerge m;
  assert(wetrakr_history_merge_count(4, 3, 0, 0, &m));
  assert(m.merged_count == 4 && m.next_baseline_count == 3 && m.baseline_advanced);
  assert(wetrakr_history_merge_count(1, 3, 0, 0, &m));
  assert(m.merged_count == 3 && m.next_baseline_count == 3);
}
static void test_positive_delta(void) {
  WetrakrHistoryCountMerge m;
  assert(wetrakr_history_merge_count(4, 5, 3, 1, &m));
  assert(m.merged_count == 5 && m.next_baseline_count == 5 && m.baseline_advanced);
  /* The same newly watched title may have incremented both local and remote
   * counters; max avoids counting that one play twice. */
  assert(wetrakr_history_merge_count(5, 5, 5, 1, &m));
  assert(m.merged_count == 5 && !m.baseline_advanced);
}
static void test_remote_decrease_is_non_destructive(void) {
  WetrakrHistoryCountMerge m;
  assert(wetrakr_history_merge_count(6, 2, 5, 1, &m));
  assert(m.merged_count == 6 && m.remote_decreased);
  assert(m.next_baseline_count == 5 && !m.baseline_advanced);
}
static void test_overflow_and_invalid(void) {
  WetrakrHistoryCountMerge m;
  assert(wetrakr_history_merge_count(INT_MAX, 2, 1, 1, &m));
  assert(m.merged_count == INT_MAX);
  assert(!wetrakr_history_merge_count(-1, 1, 0, 0, &m));
  assert(!wetrakr_history_merge_count(1, 1, 0, 2, &m));
}
static void test_latest(void) {
  char out[48];
  assert(wetrakr_history_merge_latest("2026-01-01T00:00:00Z", "2026-02-01T00:00:00Z", out, sizeof out) == 1);
  assert(!strcmp(out, "2026-02-01T00:00:00Z"));
  assert(wetrakr_history_merge_latest("", "2026-02-01T00:00:00Z", out, sizeof out) == 1);
  assert(!strcmp(out, "2026-02-01T00:00:00Z"));
  assert(wetrakr_history_merge_latest("", "", out, sizeof out) == 0);
  assert(wetrakr_history_merge_latest("bad", "", out, sizeof out) == -1);
}
static void test_library_creation_timestamp_is_not_playback(void) {
  const char *created = "2026-12-25T10:00:00Z";
  assert(!wetrakr_history_local_timestamp_is_real(created, created, 0));
  assert(wetrakr_history_local_timestamp_is_real(created, created, 1));
  assert(wetrakr_history_local_timestamp_is_real("2026-12-24T10:00:00Z", created, 0));
  assert(wetrakr_history_local_timestamp_is_real(created, "", 0));
  assert(!wetrakr_history_local_timestamp_is_real("", created, 1));
}
static void test_episode_and_show_semantics(void) {
  assert(wetrakr_history_merge_episode_watched(0, 1) == 1);
  assert(wetrakr_history_merge_episode_watched(1, 0) == 1);
  assert(wetrakr_history_merge_episode_watched(0, 0) == 0);
  /* Undoing the newest play must not erase watched membership when an older
   * play remains on WeTrakr. Reconciliation restores watched state. */
  assert(wetrakr_history_merge_episode_watched(0, 1) == 1);
  assert(wetrakr_history_merge_episode_watched(0, 2) == 1);
  /* Only an acknowledged removal of the final play may clear remote membership. */
  assert(wetrakr_history_merge_episode_watched(0, 0) == 0);
  assert(wetrakr_history_merge_episode_watched(0, -1) == -1);
  /* There is intentionally no show-membership-to-episode conversion API. */
}
int main(void) {
  test_initial_merge();
  test_positive_delta();
  test_remote_decrease_is_non_destructive();
  test_overflow_and_invalid();
  test_latest();
  test_library_creation_timestamp_is_not_playback();
  test_episode_and_show_semantics();
  puts("all watched-history reconciliation policy tests passed");
  return 0;
}
