#include "core/wetrakr_history_manifest.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *parse(const char *s) { cJSON *v = cJSON_Parse(s); assert(v); return v; }

int main(void) {
  cJSON *model = parse(
    "{\"schema\":1,"
    "\"movies\":{"
      "\"550\":{\"ids\":{\"imdb\":\"tt0137523\"},\"play_count\":2,\"latest_at\":\"2026-12-01T10:00:00Z\"},"
      "\"680\":{\"ids\":{\"imdb\":\"tt0111161\"},\"play_count\":1,\"latest_at\":\"2026-12-02T10:00:00Z\"}},"
    "\"episodes\":{"
      "\"42:2:3\":{\"show_ids\":{\"imdb\":\"tt0903747\"},\"play_count\":2,\"latest_at\":\"2026-12-03T10:00:00Z\"},"
      "\"42:2:4\":{\"show_ids\":{\"imdb\":\"tt0903747\"},\"play_count\":0,\"latest_at\":\"\"}},"
    "\"shows\":{},\"seasons\":{},"
    "\"play_ledger\":{"
      "\"p1\":{\"kind\":\"movie\",\"target\":\"550\"},"
      "\"p2\":{\"kind\":\"movie\",\"target\":\"550\"},"
      "\"p3\":{\"kind\":\"movie\",\"target\":\"680\"},"
      "\"p4\":{\"kind\":\"episode\",\"target\":\"42:2:3\"}}}"

  );
  WetrakrHistoryManifestCursor cursor = {0}, next = {0};
  int done = 0;
  cJSON *batch = wetrakr_history_manifest_batch(model, NULL, 1, &next, &done);
  assert(batch && cJSON_GetArraySize(batch) == 1 && !done);
  const cJSON *row = cJSON_GetArrayItem(batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "kind")), "movie"));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "remote_id")), "550"));
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(row, "timesWatched")) == 2);
  assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(row, "play_ids")) == 2);
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(row, "unmappedPlays")) == 0);
  cursor = next;
  cJSON_Delete(batch);

  batch = wetrakr_history_manifest_batch(model, &cursor, 8, &next, &done);
  assert(batch && cJSON_GetArraySize(batch) == 1 && !done);
  row = cJSON_GetArrayItem(batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "remote_id")), "680"));
  cursor = next;
  cJSON_Delete(batch);
  batch = wetrakr_history_manifest_batch(model, &cursor, 8, &next, &done);
  assert(batch && cJSON_GetArraySize(batch) == 2 && !done);
  row = cJSON_GetArrayItem(batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "kind")), "episode"));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "remote_id")), "42"));
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(row, "watched")));
  assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(row, "play_ids")) == 1);
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(row, "unmappedPlays")) == 1);
  row = cJSON_GetArrayItem(batch, 1);
  assert(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(row, "watched")));
  cursor = next;
  cJSON_Delete(batch);
  batch = wetrakr_history_manifest_batch(model, &cursor, 8, &next, &done);
  assert(batch && cJSON_GetArraySize(batch) == 0 && done);
  cJSON_Delete(batch);

  WetrakrHistoryManifestCursor invalid = {0};
  snprintf(invalid.section, sizeof invalid.section, "movies");
  snprintf(invalid.after_key, sizeof invalid.after_key, "missing-anchor");
  invalid.valid = 1;
  batch = wetrakr_history_manifest_batch(model, &invalid, 8, &next, &done);
  assert(batch == NULL); /* a stale cursor must not silently skip a section */

  /* A Journal-first episode may not yet have parent-show IDs. Export it as
     explicitly unresolved rather than failing the whole manifest batch. */
  cJSON *unresolved_model = parse(
    "{\"movies\":{},\"episodes\":{"
    "\"900:1:2\":{\"play_count\":1,\"latest_at\":\"2026-12-04T10:00:00Z\"}},\"shows\":{},\"seasons\":{}}");
  WetrakrHistoryManifestCursor unresolved_next = {0};
  int unresolved_done = 0;
  cJSON *unresolved_batch = wetrakr_history_manifest_batch(unresolved_model, NULL, 8,
                                                            &unresolved_next, &unresolved_done);
  assert(unresolved_batch && cJSON_GetArraySize(unresolved_batch) == 1 && !unresolved_done);
  const cJSON *unresolved_row = cJSON_GetArrayItem(unresolved_batch, 0);
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(unresolved_row, "unresolved")));
  cJSON_Delete(unresolved_batch);
  unresolved_batch = wetrakr_history_manifest_batch(unresolved_model, &unresolved_next,
    8, &unresolved_next, &unresolved_done);
  assert(unresolved_batch && cJSON_GetArraySize(unresolved_batch) == 0 && unresolved_done);
  cJSON_Delete(unresolved_batch);
  cJSON_Delete(unresolved_model);

  cJSON *unresolved_movie_model = parse(
    "{\"movies\":{\"901\":{\"play_count\":1,\"latest_at\":\"2026-12-04T10:00:00Z\"}},\"episodes\":{},\"shows\":{},\"seasons\":{}}"
  );
  WetrakrHistoryManifestCursor unresolved_movie_next = {0};
  int unresolved_movie_done = 0;
  cJSON *unresolved_movie_batch = wetrakr_history_manifest_batch(
    unresolved_movie_model, NULL, 8, &unresolved_movie_next, &unresolved_movie_done);
  assert(unresolved_movie_batch && cJSON_GetArraySize(unresolved_movie_batch) == 1 && !unresolved_movie_done);
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
    cJSON_GetArrayItem(unresolved_movie_batch, 0), "unresolved")));
  cJSON_Delete(unresolved_movie_batch);
  unresolved_movie_batch = wetrakr_history_manifest_batch(unresolved_movie_model,
    &unresolved_movie_next, 8, &unresolved_movie_next, &unresolved_movie_done);
  assert(unresolved_movie_batch && cJSON_GetArraySize(unresolved_movie_batch) == 0 && unresolved_movie_done);
  cJSON_Delete(unresolved_movie_batch);
  cJSON_Delete(unresolved_movie_model);

  /* Episode pages are homogeneous by parent show so the Origin provider adapter
     can build one series' ordered watched bitfield per transaction. */
  cJSON *grouped = parse(
    "{\"movies\":{},\"shows\":{"
      "\"42\":{\"ids\":{\"imdb\":\"tt0903747\"},\"watched\":false},"
      "\"43\":{\"ids\":{\"imdb\":\"tt1234567\"},\"watched\":false}},"
    "\"episodes\":{"
      "\"42:1:1\":{\"play_count\":1,\"latest_at\":\"2026-12-05T10:00:00Z\"},"
      "\"42:1:2\":{\"play_count\":1,\"latest_at\":\"2026-12-05T10:00:00Z\"},"
      "\"43:1:1\":{\"play_count\":1,\"latest_at\":\"2026-12-05T10:00:00Z\"}},\"seasons\":{}}"
  );
  WetrakrHistoryManifestCursor group_cursor = {0}, group_next = {0};
  int group_done = 0;
  cJSON *group_batch = wetrakr_history_manifest_batch(grouped, NULL, 128, &group_next, &group_done);
  assert(group_batch && cJSON_GetArraySize(group_batch) == 2 && !group_done);
  const cJSON *group_row = cJSON_GetArrayItem(group_batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(group_row, "remote_id")), "42"));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
    cJSON_GetObjectItemCaseSensitive(group_row, "ids"), "imdb")), "tt0903747"));
  group_cursor = group_next;
  cJSON_Delete(group_batch);
  group_batch = wetrakr_history_manifest_batch(grouped, &group_cursor, 128, &group_next, &group_done);
  assert(group_batch && cJSON_GetArraySize(group_batch) == 1 && !group_done);
  group_row = cJSON_GetArrayItem(group_batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(group_row, "remote_id")), "43"));
  group_cursor = group_next;
  cJSON_Delete(group_batch);
  while (!group_done) {
    group_batch = wetrakr_history_manifest_batch(grouped, &group_cursor, 128, &group_next, &group_done);
    assert(group_batch);
    group_cursor = group_next;
    cJSON_Delete(group_batch);
  }
  cJSON_Delete(grouped);

  cJSON *membership_model = parse(
    "{\"movies\":{},\"episodes\":{},"
    "\"shows\":{\"42\":{\"ids\":{\"imdb\":\"tt0903747\"},\"watched\":true}},"
    "\"seasons\":{\"42:2\":{\"show_ids\":{\"imdb\":\"tt0903747\"},\"watched\":true}}}"
  );
  WetrakrHistoryManifestCursor membership_cursor = {0}, membership_next = {0};
  int membership_done = 0;
  cJSON *membership_batch = wetrakr_history_manifest_batch(membership_model, NULL, 128,
                                                            &membership_next, &membership_done);
  assert(membership_batch && cJSON_GetArraySize(membership_batch) == 1 && !membership_done);
  const cJSON *membership_row = cJSON_GetArrayItem(membership_batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(membership_row, "kind")), "membership"));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(membership_row, "membership_type")), "show"));
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(membership_row, "watched")));
  membership_cursor = membership_next;
  cJSON_Delete(membership_batch);
  membership_batch = wetrakr_history_manifest_batch(membership_model, &membership_cursor, 128,
                                                     &membership_next, &membership_done);
  assert(membership_batch && cJSON_GetArraySize(membership_batch) == 1 && membership_done);
  membership_row = cJSON_GetArrayItem(membership_batch, 0);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(membership_row, "membership_type")), "season"));
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(membership_row, "season")) == 2);
  cJSON_Delete(membership_batch);
  cJSON_Delete(membership_model);

  cJSON_Delete(model);
  /* a series is as recent as its newest episode, wherever that one stands; one that is not watched does not count */
  cJSON *rows = cJSON_Parse("[{\"watched\":true,\"lastWatched\":\"2026-07-13T10:00:00.000Z\"},"
      "{\"watched\":true,\"lastWatched\":\"2026-12-31T08:30:00Z\"},{\"watched\":true,\"lastWatched\":\"\"},"
      "{\"watched\":false,\"lastWatched\":\"2027-01-01T00:00:00.000Z\"},"
      "{\"watched\":true,\"lastWatched\":\"2026-08-01T00:00:00.000Z\"}]");
  assert(!strcmp(wetrakr_history_manifest_latest(rows), "2026-12-31T08:30:00Z"));
  cJSON_Delete(rows);
  rows = cJSON_CreateArray();
  assert(!*wetrakr_history_manifest_latest(rows));
  cJSON_Delete(rows);
  puts("WeTrakr history manifest tests passed");
  return 0;
}
