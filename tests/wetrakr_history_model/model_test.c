#include "core/wetrakr_history_model.h"
#include "core/wetrakr_journal.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static void check(int ok, const char *name) {
  if (!ok) { fprintf(stderr, "FAIL: %s\n", name); failures++; }
}
static cJSON *parse(const char *s) { return cJSON_Parse(s); }
static cJSON *parse_event(const char *json, WetrakrWatchedJournalEntry *out,
                          WetrakrJournalParseResult *result) {
  cJSON *j = parse(json);
  *result = wetrakr_journal_watched_parse(j, out);
  return j; /* event strings borrow from this tree */
}
int main(void) {
  WetrakrHistoryModel *model = wetrakr_history_model_new();
  WetrakrHistorySeen *seen = wetrakr_history_seen_new(16);
  check(model && seen, "create empty indexed history model");

  cJSON *m1 = parse("{\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m1\",\"watched_at\":\"2026-12-01T10:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\",\"tmdb\":550}} ");
  cJSON *m2 = parse("{\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m2\",\"watched_at\":\"2026-12-02T10:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\"}} ");
  check(wetrakr_history_model_bootstrap_play(model, seen, m1) == WETRAKR_HISTORY_APPLIED,
        "bootstrap first movie play");
  check(wetrakr_history_model_bootstrap_play(model, seen, m2) == WETRAKR_HISTORY_APPLIED,
        "bootstrap movie rewatch");
  check(wetrakr_history_model_bootstrap_play(model, seen, m2) == WETRAKR_HISTORY_DUPLICATE,
        "bootstrap repeated page row is deduplicated by play_id");
  const cJSON *summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 2,
        "movie summary counts individual plays");
  check(summary && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "latest_at")),
                           "2026-12-02T10:00:00Z"), "movie summary keeps latest known watch date");

  cJSON *ep = parse("{\"type\":\"episode\",\"id\":9001,\"show_id\":42,\"season_number\":2,\"number\":3,\"play_id\":\"play-e1\",\"watched_at\":\"2026-12-03T10:00:00Z\",\"ids\":{\"imdb\":\"tt1234567\"},\"show_ids\":{\"imdb\":\"tt0903747\",\"tmdb\":1396}} ");
  check(wetrakr_history_model_bootstrap_play(model, seen, ep) == WETRAKR_HISTORY_APPLIED,
        "bootstrap episode play with parent show identity");
  summary = wetrakr_history_model_episode(model, 42, 2, 3);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 1,
        "episode summary keyed by show and episode coordinates");
  check(summary && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(summary, "show_ids")),
        "episode summary retains parent show external IDs");

  WetrakrWatchedJournalEntry event;
  WetrakrJournalParseResult eventResult;
  cJSON *episodeEventJson = parse_event("{\"entry_id\":\"episode-rewatch-added\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-04T10:00:00Z\",\"type\":\"episode\",\"id\":9001,\"media_id\":42,\"season_number\":2,\"number\":3,\"play_id\":\"play-e2\",\"watched_at\":\"2026-12-04T09:00:00Z\"}", &event, &eventResult);
  check(episodeEventJson && eventResult == WETRAKR_JOURNAL_READY &&
        wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply a second play for the same episode");
  summary = wetrakr_history_model_episode(model, 42, 2, 3);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 2,
        "episode ledger counts rewatches independently");
  cJSON_Delete(episodeEventJson);
  episodeEventJson = parse_event("{\"entry_id\":\"episode-rewatch-removed\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-05T10:00:00Z\",\"type\":\"episode\",\"id\":9001,\"media_id\":42,\"season_number\":2,\"number\":3,\"play_id\":\"play-e2\",\"watched_at\":\"2026-12-04T09:00:00Z\"}", &event, &eventResult);
  check(episodeEventJson && eventResult == WETRAKR_JOURNAL_READY &&
        wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "remove one exact episode rewatch");
  summary = wetrakr_history_model_episode(model, 42, 2, 3);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 1 &&
        !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "latest_at")),
                "2026-12-03T10:00:00Z"),
        "episode removal preserves its remaining play and latest date");
  cJSON_Delete(episodeEventJson);

  cJSON *eventJson = parse_event("{\"entry_id\":\"j1\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-04T10:00:00Z\",\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m3\",\"watched_at\":\"2026-12-04T09:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\"}}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse Journal movie addition");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply post-snapshot movie play");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_DUPLICATE,
        "deduplicate Journal addition already applied during catch-up");
  summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 3,
        "Journal addition increments play count once");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j2\",\"category\":\"watched\",\"status\":\"updated\",\"action_at\":\"2026-12-05T10:00:00Z\",\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m2\",\"watched_at\":\"2026-11-30T10:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\"}}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse Journal movie date update");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply Journal date update for bootstrapped play");
  summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 3,
        "date update does not increment play count");
  check(summary && cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(summary, "needs_refresh")),
        "complete play ledger resolves a moved watch date without a full refresh");
  check(summary && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "latest_at")),
                           "2026-12-04T09:00:00Z"),
        "moving an older play backwards preserves the true latest watch date");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j2b\",\"category\":\"watched\",\"status\":\"updated\",\"action_at\":\"2026-12-05T11:00:00Z\",\"type\":\"movie\",\"id\":999,\"play_id\":\"play-m2\",\"watched_at\":\"2026-11-30T10:00:00Z\"}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse Journal update with conflicting target");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_INVALID,
        "reject update that attempts to move an existing play to another media identity");
  summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 3,
        "conflicting update leaves original title play count unchanged");
  check(wetrakr_history_model_movie(model, 999) == NULL,
        "conflicting update does not create a second title aggregate");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j2c\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-05T12:00:00Z\",\"type\":\"movie\",\"id\":999,\"play_id\":\"play-m2\",\"watched_at\":\"2026-11-30T10:00:00Z\"}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse Journal removal with conflicting target");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_INVALID,
        "reject removal that pairs an existing play id with another media identity");
  summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 3,
        "conflicting removal leaves original title play count unchanged");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j3\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-06T10:00:00Z\",\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m3\",\"watched_at\":\"2026-12-04T09:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\"}}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse Journal play removal");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply Journal play removal");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_DUPLICATE,
        "deduplicate repeated Journal play removal");
  summary = wetrakr_history_model_movie(model, 550);
  check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 2,
        "removing one play preserves remaining rewatches");
  check(summary && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "latest_at")),
                           "2026-12-01T10:00:00Z"),
        "removing the latest play recomputes the latest remaining watch date");
  check(summary && cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(summary, "needs_refresh")),
        "complete play ledger clears stale-date refresh requirement after removal");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j4\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-07T10:00:00Z\",\"type\":\"show\",\"id\":42,\"ids\":{\"imdb\":\"tt0903747\"},\"title\":\"Breaking Bad\"}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse watched show membership");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply watched show membership");
  cJSON *show_row = parse("{\"type\":\"show\",\"id\":42,\"ids\":{\"imdb\":\"tt0903747\"},\"title\":\"Breaking Bad\"}");
  check(wetrakr_history_model_bootstrap_show(model, show_row) == WETRAKR_HISTORY_APPLIED,
        "bootstrap watched-show membership independently of episode plays");
  cJSON_Delete(show_row);
  const cJSON *membership = wetrakr_history_model_show(model, 42);
  check(membership && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(membership, "watched")),
        "show membership marked watched independently of plays");
  cJSON_Delete(eventJson);

  eventJson = parse_event("{\"entry_id\":\"j5\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-08T10:00:00Z\",\"type\":\"season\",\"id\":777,\"media_id\":42,\"number\":2}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse watched season membership removal");
  check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED,
        "apply watched season membership removal");
  membership = wetrakr_history_model_season(model, 42, 2);
  check(membership && cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(membership, "watched")),
        "season membership removal does not erase individual episode plays");
  check(membership && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(membership, "show_ids")),
        "season membership inherits parent show external IDs from the show map");
  cJSON_Delete(eventJson);

  /* a show the Journal names by WeTrakr's number alone */
  static const char *const told[] = { "1", "2" };
  for (int i = 0; i < 2; i++) {
    char text[400];
    snprintf(text, sizeof text, "{\"entry_id\":\"n%s\",\"category\":\"watched\",\"status\":\"added\","
             "\"action_at\":\"2026-12-08T11:00:00Z\",\"type\":\"episode\",\"id\":80%s,\"media_id\":80,\"season_number\":1,"
             "\"number\":%s,\"play_id\":\"n-%s\",\"watched_at\":\"2026-12-08T10:00:00Z\"}", told[i], told[i], told[i], told[i]);
    eventJson = parse_event(text, &event, &eventResult);
    check(wetrakr_history_model_apply_journal(model, seen, &event) == WETRAKR_HISTORY_APPLIED, "an episode of a new show");
    cJSON_Delete(eventJson);
  }
  size_t filled = 9;
  check(wetrakr_history_model_fill_show_ids(model, &filled) == 2 && filled == 0, "both wait for the show's ids");
  cJSON *none = parse("{\"type\":\"episode\",\"show_id\":80,\"show_ids\":{},\"season_number\":1,\"number\":2}"),
        *other = parse("{\"type\":\"episode\",\"show_id\":8,\"show_ids\":{\"imdb\":\"tt8\"},\"season_number\":1,\"number\":1}"),
        *ids_row = parse("{\"type\":\"episode\",\"show_id\":80,\"show_ids\":{\"imdb\":\"tt80\"},\"season_number\":1,\"number\":2}");
  check(!wetrakr_history_model_show_ids_row(model, none) && !wetrakr_history_model_show_ids_row(model, other),
        "a row with no id, and one of another show, give nothing");
  check(wetrakr_history_model_show_ids_row(model, ids_row) == 1 &&
        wetrakr_history_model_fill_show_ids(model, &filled) == 0 && filled == 1, "one row is enough for all its episodes");
  cJSON_Delete(none); cJSON_Delete(other); cJSON_Delete(ids_row);

  cJSON *serialized = wetrakr_history_model_to_json(model);
  WetrakrHistoryModel *roundtrip = serialized ? wetrakr_history_model_from_json(serialized) : NULL;
  check(roundtrip != NULL, "model survives JSON persistence round trip and rebuilds indexes");
  if (!roundtrip) cJSON_Delete(serialized);
  else {
    summary = wetrakr_history_model_movie(roundtrip, 550);
    check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 2,
          "rebuilt index retrieves persisted movie summary");
    cJSON *ledger_json = wetrakr_history_model_to_json(roundtrip);
    const cJSON *ledger = ledger_json ? cJSON_GetObjectItemCaseSensitive(ledger_json, "play_ledger") : NULL;
    check(cJSON_IsObject(ledger) && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(ledger, "play-m2")),
          "per-play identity survives model persistence");
    cJSON_Delete(ledger_json);
    eventJson = parse_event("{\"entry_id\":\"j6\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-09T10:00:00Z\",\"type\":\"movie\",\"id\":550,\"play_id\":\"play-m2\",\"watched_at\":\"2026-11-30T10:00:00Z\",\"ids\":{\"imdb\":\"tt0137523\"}}", &event, &eventResult);
    check(eventJson && eventResult == WETRAKR_JOURNAL_READY, "parse removal after model reload");
    check(wetrakr_history_model_apply_journal(roundtrip, NULL, &event) == WETRAKR_HISTORY_APPLIED,
          "post-restart Journal removal resolves exact persisted play identity");
    summary = wetrakr_history_model_movie(roundtrip, 550);
    check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 1,
          "post-restart removal decrements only its matching play");
    check(summary && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(summary, "latest_at")),
                             "2026-12-01T10:00:00Z"),
          "post-restart removal preserves the latest remaining play date");
    cJSON_Delete(eventJson);
    wetrakr_history_model_free(roundtrip);
  }
  cJSON_Delete(m1); cJSON_Delete(m2); cJSON_Delete(ep);
  wetrakr_history_model_free(model); wetrakr_history_seen_free(seen);

  /* A Journal-first episode can inherit parent-show external IDs from the
     separately stored watched-show membership map. */
  model = wetrakr_history_model_new();
  cJSON *known_show = parse("{\"type\":\"show\",\"id\":777,\"ids\":{\"tmdb\":12345,\"imdb\":\"tt7654321\"},\"title\":\"Mapped Show\"}");
  check(model && known_show && wetrakr_history_model_bootstrap_show(model, known_show) == WETRAKR_HISTORY_APPLIED,
        "bootstrap show identity map before a new episode Journal event");
  cJSON_Delete(known_show);
  eventJson = parse_event("{\"entry_id\":\"episode-new-show-map\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-12T10:00:00Z\",\"type\":\"episode\",\"id\":888,\"media_id\":777,\"season_number\":1,\"number\":2,\"play_id\":\"new-show-map-play\",\"watched_at\":\"2026-12-12T09:00:00Z\"}", &event, &eventResult);
  check(eventJson && eventResult == WETRAKR_JOURNAL_READY &&
        wetrakr_history_model_apply_journal(model, NULL, &event) == WETRAKR_HISTORY_APPLIED,
        "apply Journal-first episode for a previously mapped show");
  summary = wetrakr_history_model_episode(model, 777, 1, 2);
  check(summary && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(summary, "show_ids")),
        "Journal-first episode inherits known parent-show external IDs");
  cJSON_Delete(eventJson);
  wetrakr_history_model_free(model);

  /* Grow beyond the initial hash capacity to exercise reindexing without a
     linear cJSON object scan for each play. */
  model = wetrakr_history_model_new();
  seen = wetrakr_history_seen_new(1200);
  for (int i = 1; model && seen && i <= 1000; i++) {
    cJSON *row = cJSON_CreateObject();
    char play[32]; snprintf(play, sizeof play, "bulk-play-%d", i);
    cJSON_AddStringToObject(row, "type", "movie");
    cJSON_AddNumberToObject(row, "id", 100000 + i);
    cJSON_AddStringToObject(row, "play_id", play);
    cJSON_AddStringToObject(row, "watched_at", "2026-12-10T10:00:00Z");
    WetrakrHistoryResult result = wetrakr_history_model_bootstrap_play(model, seen, row);
    if (result != WETRAKR_HISTORY_APPLIED) failures++;
    cJSON_Delete(row);
  }
  check(model && seen && wetrakr_history_model_movie(model, 101000) != NULL,
        "hash index grows and retrieves a title after many bootstrap rows");
  wetrakr_history_model_free(model); wetrakr_history_seen_free(seen);

  /* Stress the durable play ledger independently of the temporary seen set.
     All plays target one title so ledger lookup, not title-map growth, is the
     dominant operation. This guards against the former O(n^2) cJSON scan. */
  model = wetrakr_history_model_new();
  seen = wetrakr_history_seen_new(40000);
  for (int i = 1; model && seen && i <= 40000; i++) {
    cJSON *row = cJSON_CreateObject();
    char play[40]; snprintf(play, sizeof play, "ledger-stress-play-%d", i);
    if (!row || !cJSON_AddStringToObject(row, "type", "movie") ||
        !cJSON_AddNumberToObject(row, "id", 200001) ||
        !cJSON_AddStringToObject(row, "play_id", play) ||
        !cJSON_AddStringToObject(row, "watched_at", "2026-12-10T10:00:00Z") ||
        wetrakr_history_model_bootstrap_play(model, seen, row) != WETRAKR_HISTORY_APPLIED)
      failures++;
    cJSON_Delete(row);
  }
  summary = model ? wetrakr_history_model_movie(model, 200001) : NULL;
  check(model && seen && summary &&
        cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 40000,
        "hash-indexed durable ledger handles 40000 plays for one title");
  if (model && seen) {
    eventJson = parse_event("{\"entry_id\":\"stress-remove\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-11T10:00:00Z\",\"type\":\"movie\",\"id\":200001,\"play_id\":\"ledger-stress-play-20000\"}", &event, &eventResult);
    check(eventJson && eventResult == WETRAKR_JOURNAL_READY &&
          wetrakr_history_model_apply_journal(model, NULL, &event) == WETRAKR_HISTORY_APPLIED,
          "hash-indexed ledger removes an exact play after 40000-play bootstrap");
    cJSON_Delete(eventJson);
    summary = wetrakr_history_model_movie(model, 200001);
    check(summary && cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(summary, "play_count")) == 39999,
          "large-ledger removal preserves remaining play count");
  }
  wetrakr_history_model_free(model); wetrakr_history_seen_free(seen);
  if (failures) { fprintf(stderr, "%d history model checks failed\n", failures); return 1; }
  puts("all WeTrakr history model checks passed");
  return 0;
}
