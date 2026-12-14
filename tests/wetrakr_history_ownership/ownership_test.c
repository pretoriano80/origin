#include "core/wetrakr_history_ownership.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *parse(const char *s) { cJSON *v = cJSON_Parse(s); assert(v); return v; }
static int number(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive((cJSON *)o, k);
  assert(cJSON_IsNumber(v)); return (int)v->valuedouble;
}
static void test_movie_first_import_and_exact_removal(void) {
  cJSON *ids = parse("[\"p1\",\"p2\"]");
  int merged = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_movie_prepare(NULL, 0, ids, 0, &merged, &known);
  assert(entry && merged == 2 && known);
  cJSON *next_ids = parse("[\"p2\"]");
  cJSON *next = wetrakr_history_ownership_movie_prepare(entry, merged, next_ids, 0, &merged, &known);
  assert(next && merged == 1 && known);
  cJSON_Delete(next); cJSON_Delete(next_ids); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_movie_ambiguous_overlap_is_non_destructive(void) {
  cJSON *ids = parse("[\"remote1\",\"remote2\"]");
  int merged = 0, known = 1;
  cJSON *entry = wetrakr_history_ownership_movie_prepare(NULL, 1, ids, 0, &merged, &known);
  assert(entry && merged == 2 && !known);
  cJSON *none = parse("[]");
  cJSON *next = wetrakr_history_ownership_movie_prepare(entry, merged, none, 0, &merged, &known);
  assert(next && merged == 2 && !known); /* do not erase a possibly local play */
  cJSON_Delete(next); cJSON_Delete(none); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_movie_explicit_local_action_resolves_ownership(void) {
  cJSON *ids = parse("[\"p1\",\"p2\"]");
  int merged = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_movie_prepare(NULL, 0, ids, 0, &merged, &known);
  assert(entry && known && merged == 2);
  cJSON *local = wetrakr_history_ownership_movie_local(entry, 3);
  assert(local && number(local, "local_base") == 1 && cJSON_IsFalse(
    cJSON_GetObjectItemCaseSensitive(local, "known")));
  cJSON *none = parse("[]");
  cJSON *next = wetrakr_history_ownership_movie_prepare(local, 3, none, 0, &merged, &known);
  assert(next && merged == 3 && !known);
  cJSON_Delete(next); cJSON_Delete(none); cJSON_Delete(local); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_episode_local_watch_survives_remote_removal(void) {
  cJSON *ids = parse("[\"ep1\"]");
  int watched = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_episode_prepare(NULL, 0, ids, 0, &watched, &known);
  assert(entry && watched && known);
  cJSON *local = wetrakr_history_ownership_episode_local(entry, 1);
  assert(local);
  cJSON *none = parse("[]");
  cJSON *next = wetrakr_history_ownership_episode_prepare(local, 1, none, 0, &watched, &known);
  assert(next && watched && known);
  cJSON_Delete(next); cJSON_Delete(none); cJSON_Delete(local); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_episode_ambiguous_watch_is_preserved(void) {
  cJSON *ids = parse("[\"ep1\"]");
  int watched = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_episode_prepare(NULL, 1, ids, 0, &watched, &known);
  assert(entry && watched && !known);
  cJSON *none = parse("[]");
  cJSON *next = wetrakr_history_ownership_episode_prepare(entry, 1, none, 0, &watched, &known);
  assert(next && watched && !known);
  cJSON_Delete(next); cJSON_Delete(none); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_explicit_local_unwatch_suppresses_stale_remote_state(void) {
  cJSON *ids = parse("[\"p1\"]");
  int merged = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_movie_prepare(NULL, 0, ids, 0, &merged, &known);
  assert(entry && merged == 1 && known);
  cJSON *local = wetrakr_history_ownership_movie_local(entry, 0);
  assert(local && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(local, "suppress_remote")));
  cJSON *still_remote = wetrakr_history_ownership_movie_prepare(local, 1, ids, 0, &merged, &known);
  assert(still_remote && merged == 0);
  cJSON *none = parse("[]");
  cJSON *caught_up = wetrakr_history_ownership_movie_prepare(still_remote, 0, none, 0, &merged, &known);
  assert(caught_up && merged == 0 && !cJSON_IsTrue(
    cJSON_GetObjectItemCaseSensitive(caught_up, "suppress_remote")));
  cJSON_Delete(caught_up); cJSON_Delete(none); cJSON_Delete(still_remote);
  cJSON_Delete(local); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_explicit_episode_unwatch_suppresses_stale_remote_state(void) {
  cJSON *ids = parse("[\"ep1\"]");
  int watched = 0, known = 0;
  cJSON *entry = wetrakr_history_ownership_episode_prepare(NULL, 0, ids, 0, &watched, &known);
  assert(entry && watched && known);
  cJSON *local = wetrakr_history_ownership_episode_local(entry, 0);
  assert(local && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(local, "suppress_remote")));
  cJSON *still_remote = wetrakr_history_ownership_episode_prepare(local, 0, ids, 0, &watched, &known);
  assert(still_remote && !watched);
  cJSON *none = parse("[]");
  cJSON *caught_up = wetrakr_history_ownership_episode_prepare(still_remote, 0, none, 0, &watched, &known);
  assert(caught_up && !watched && !cJSON_IsTrue(
    cJSON_GetObjectItemCaseSensitive(caught_up, "suppress_remote")));
  cJSON_Delete(caught_up); cJSON_Delete(none); cJSON_Delete(still_remote);
  cJSON_Delete(local); cJSON_Delete(entry); cJSON_Delete(ids);
}
static void test_invalid_ids_rejected(void) {
  cJSON *bad = parse("[\"p1\",\"p1\"]");
  int merged, known;
  assert(!wetrakr_history_ownership_movie_prepare(NULL, 0, bad, 0, &merged, &known));
  cJSON_Delete(bad);
}
int main(void) {
  test_movie_first_import_and_exact_removal();
  test_movie_ambiguous_overlap_is_non_destructive();
  test_movie_explicit_local_action_resolves_ownership();
  test_episode_local_watch_survives_remote_removal();
  test_episode_ambiguous_watch_is_preserved();
  test_explicit_local_unwatch_suppresses_stale_remote_state();
  test_explicit_episode_unwatch_suppresses_stale_remote_state();
  test_invalid_ids_rejected();
  puts("WeTrakr history ownership tests passed");
  return 0;
}
