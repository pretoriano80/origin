#include "core/wetrakr_journal.h"
#include <stdio.h>
#include <string.h>

static int fails;
static void check(int ok, const char *name) {
  printf("%s %s\n", ok ? "ok" : "FAIL", name);
  if (!ok) fails++;
}
static cJSON *parse(const char *s) { return cJSON_Parse(s); }

static void test_watched_events(void) {
  WetrakrWatchedJournalEntry e;
  cJSON *j = parse("{\"entry_id\":\"e1\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:00.000Z\",\"type\":\"movie\",\"id\":126,\"play_id\":\"p1\",\"watched_at\":\"2026-12-22T21:00:00Z\",\"ids\":{\"imdb\":\"tt0468569\"},\"title\":\"The Dark Knight\"}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_READY,
        "parse a watched movie play");
  check(j && e.kind == WETRAKR_WATCHED_MOVIE_PLAY && !strcmp(e.play_id, "p1") &&
        !strcmp(e.watched_at, "2026-12-22T21:00:00Z") && e.id == 126,
        "preserve movie play identity and watch date");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e2\",\"category\":\"watched\",\"status\":\"updated\",\"action_at\":\"2026-12-23T10:00:01Z\",\"type\":\"episode\",\"id\":62085,\"media_id\":1396,\"season_id\":3572,\"season_number\":1,\"number\":2,\"play_id\":\"p2\",\"watched_at\":\"2026-12-22T22:00:00Z\"}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_READY,
        "parse a watched episode play");
  check(j && e.kind == WETRAKR_WATCHED_EPISODE_PLAY && e.show_id == 1396 &&
        e.season_number == 1 && e.episode_number == 2,
        "preserve episode and parent-show coordinates");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e3\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-23T10:00:02Z\",\"type\":\"episode\",\"id\":62085,\"media_id\":1396,\"season_number\":1,\"number\":2,\"play_id\":\"p2\"}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_READY &&
        !strcmp(e.status, "removed") && !e.watched_at,
        "accept play removal without a watched_at value");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e4\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:03Z\",\"type\":\"show\",\"id\":1396}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_READY &&
        e.kind == WETRAKR_WATCHED_SHOW_MEMBERSHIP && !e.play_id,
        "parse show watched-list membership without a play id");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e5\",\"category\":\"watched\",\"status\":\"removed\",\"action_at\":\"2026-12-23T10:00:04Z\",\"type\":\"season\",\"id\":3572,\"media_id\":1396,\"number\":1}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_READY &&
        e.kind == WETRAKR_WATCHED_SEASON_MEMBERSHIP && e.show_id == 1396,
        "parse season membership removal separately from play removal");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e6\",\"category\":\"planning\",\"status\":\"removed\",\"action_at\":\"2026-12-23T10:00:05Z\",\"type\":\"movie\",\"id\":126}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_IGNORED,
        "ignore Planning removals in the watched-history processor");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e7\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:06Z\",\"type\":\"movie\",\"id\":126,\"watched_at\":\"2026-12-22T21:00:00Z\"}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_INVALID,
        "reject movie play without stable play_id");
  cJSON_Delete(j);

  j = parse("{\"entry_id\":\"e8\",\"category\":\"watched\",\"status\":\"added\",\"action_at\":\"2026-12-23T10:00:07Z\",\"type\":\"new_target\",\"id\":126}");
  check(j && wetrakr_journal_watched_parse(j, &e) == WETRAKR_JOURNAL_UNSUPPORTED,
        "surface unknown watched target without misclassifying it as Planning");
  cJSON_Delete(j);
}

static void test_cursor(void) {
  WetrakrJournalCursor c;
  memset(&c, 0, sizeof c);
  const char *a = "{\"entry_id\":\"e1\",\"action_at\":\"2026-12-23T10:00:00.000Z\"}";
  const char *b = "{\"entry_id\":\"e2\",\"action_at\":\"2026-12-23T10:00:00.000Z\"}";
  const char *older = "{\"entry_id\":\"e9\",\"action_at\":\"2026-12-23T09:59:59.999Z\"}";
  cJSON *ja = parse(a), *jb = parse(b), *jo = parse(older);
  check(ja && jb && jo && wetrakr_journal_entry_compare(ja, jb) < 0,
        "order equal-timestamp events by entry_id");
  check(ja && jo && wetrakr_journal_entry_compare(jo, ja) < 0,
        "order events by action_at before entry_id");
  check(ja && wetrakr_journal_cursor_advance(&c, ja), "advance Journal cursor to first event");
  check(ja && !wetrakr_journal_cursor_should_apply(&c, ja), "deduplicate the exact cursor event");
  check(jo && !wetrakr_journal_cursor_should_apply(&c, jo), "skip an older overlap event");
  check(jb && wetrakr_journal_cursor_should_apply(&c, jb),
        "accept a later entry sharing the same action_at");
  check(jb && wetrakr_journal_cursor_advance(&c, jb) && !strcmp(c.entry_id, "e2"),
        "advance within a same-timestamp batch");

  char from[48];
  check(wetrakr_journal_cursor_request_from(&c, 5, from, sizeof from) &&
        !strcmp(from, "2026-12-23T09:59:55.000Z"),
        "request with overlap while preserving tuple-based deduplication");
  check(wetrakr_journal_cursor_set_visible(&c, "2026-12-23T10:01:00Z") &&
        c.valid && !c.entry_id[0], "empty page advances to visible_until without event id");
  check(wetrakr_journal_cursor_request_from(&c, 5, from, sizeof from) &&
        !strcmp(from, "2026-12-23T10:01:00Z"),
        "visibility cursor is queried strictly after without overlap");
  cJSON *at_visible = parse("{\"entry_id\":\"e9\",\"action_at\":\"2026-12-23T10:01:00Z\"}");
  check(at_visible && !wetrakr_journal_cursor_should_apply(&c, at_visible),
        "visibility watermark excludes entries at the same timestamp");
  cJSON_Delete(at_visible);

  cJSON *saved = cJSON_CreateObject();
  check(saved && wetrakr_journal_cursor_save_json(&c, saved), "serialize Journal cursor");
  WetrakrJournalCursor loaded;
  check(saved && wetrakr_journal_cursor_load(saved, &loaded) && loaded.valid &&
        !strcmp(loaded.action_at, c.action_at) && !loaded.entry_id[0],
        "restore visibility cursor without inventing an entry id");
  cJSON_Delete(saved);
  cJSON_Delete(ja); cJSON_Delete(jb); cJSON_Delete(jo);
}

int main(void) {
  test_watched_events();
  test_cursor();
  printf("%d failure(s)\n", fails);
  return fails ? 1 : 0;
}
