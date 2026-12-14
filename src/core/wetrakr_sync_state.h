/* Normalized WeTrakr activity markers and strict Journal envelope validation.
 * This module is deliberately independent of networking and Origin's UI so its
 * parsing and checkpoint inputs can be tested without the webOS runtime. */
#ifndef SB_WETRAKR_SYNC_STATE_H
#define SB_WETRAKR_SYNC_STATE_H

#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"

#define WETRAKR_SYNC_STAMP_CAP 48

typedef enum {
  WETRAKR_ACTIVITY_PLANNING_MOVIES = 0,
  WETRAKR_ACTIVITY_PLANNING_SHOWS,
  WETRAKR_ACTIVITY_WATCHED_MOVIES,
  WETRAKR_ACTIVITY_WATCHED_SHOWS,
  WETRAKR_ACTIVITY_WATCHED_EPISODES,
  WETRAKR_ACTIVITY_REMOVED_MOVIES,
  WETRAKR_ACTIVITY_REMOVED_SHOWS,
  WETRAKR_ACTIVITY_REMOVED_EPISODES,
  WETRAKR_ACTIVITY_PLAYBACK_MOVIES,
  WETRAKR_ACTIVITY_PLAYBACK_EPISODES,
  WETRAKR_ACTIVITY_HOLD_SHOWS,
  WETRAKR_ACTIVITY_COUNT
} WetrakrActivityMarker;

typedef struct {
  char marker[WETRAKR_ACTIVITY_COUNT][WETRAKR_SYNC_STAMP_CAP];
  char journal_visible_until[WETRAKR_SYNC_STAMP_CAP];
  int valid;
} WetrakrActivitySnapshot;

typedef struct {
  const cJSON *entries; /* borrowed from the parsed response */
  const char *visible_until; /* borrowed from the parsed response */
  size_t count;
  int retention_days;
} WetrakrJournalPage;

/* Parses only the activity markers Origin mirrors. Unrelated sections and the
 * moving journal_visible_until watermark do not participate in change tests. */
int wetrakr_activity_snapshot_parse(const cJSON *json, WetrakrActivitySnapshot *out);
/* Persist normalized markers (including the visibility watermark) in a history scope. */
cJSON *wetrakr_activity_snapshot_to_json(const WetrakrActivitySnapshot *snapshot);
int wetrakr_activity_snapshot_from_json(const cJSON *json, WetrakrActivitySnapshot *out);
uint32_t wetrakr_activity_snapshot_changes(const WetrakrActivitySnapshot *before,
                                           const WetrakrActivitySnapshot *after);

/* A valid timestamp is an ISO-8601 date-time with an explicit UTC designator
 * or numeric offset. The API's timestamps are UTC; offsets are accepted too. */
int wetrakr_sync_valid_iso8601(const char *value);
int wetrakr_sync_iso8601_to_ms(const char *value, int64_t *out_ms);
/* Changed markers newer than journal_visible_until are not yet represented in
 * the Journal and must not be committed as observed. */
uint32_t wetrakr_activity_unsettled(const WetrakrActivitySnapshot *snapshot, uint32_t changed_mask);
/* Call only after every page in one Journal walk has been processed. With rows,
 * checkpoint at newest_action_at minus overlap; with no rows, use visible_until. */
int wetrakr_journal_next_checkpoint(const char *current_from_date, const char *newest_action_at,
                                    const char *visible_until, unsigned overlap_seconds,
                                    char *out, size_t out_cap);

/* Validates the complete Journal response envelope and every row's required
 * identity/order fields before a caller is allowed to apply any row. Unknown
 * categories and media types are intentionally accepted for forward safety. */
int wetrakr_journal_page_validate(const cJSON *json, WetrakrJournalPage *out);

#endif
