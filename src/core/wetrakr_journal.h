/* Watched-history Journal parsing and cursor rules.
 * This module has no networking or Origin UI dependencies. It deliberately
 * exposes borrowed cJSON strings/objects so a caller can process one page
 * without cloning a potentially large Journal response. */
#ifndef SB_WETRAKR_JOURNAL_H
#define SB_WETRAKR_JOURNAL_H

#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "core/wetrakr_sync_state.h"

#define WETRAKR_JOURNAL_ENTRY_ID_CAP 128

typedef enum {
  WETRAKR_JOURNAL_IGNORED = 0,       /* not a watched entry */
  WETRAKR_JOURNAL_READY = 1,         /* supported watched event */
  WETRAKR_JOURNAL_INVALID = -1,      /* malformed watched event: do not advance */
  WETRAKR_JOURNAL_UNSUPPORTED = 2   /* watched event for a future/unknown target */
} WetrakrJournalParseResult;

typedef enum {
  WETRAKR_WATCHED_MOVIE_PLAY = 1,
  WETRAKR_WATCHED_EPISODE_PLAY,
  WETRAKR_WATCHED_SHOW_MEMBERSHIP,
  WETRAKR_WATCHED_SEASON_MEMBERSHIP
} WetrakrWatchedJournalKind;

typedef struct {
  WetrakrWatchedJournalKind kind;
  const char *entry_id;
  const char *action_at;
  const char *status;       /* added, updated, removed */
  const char *play_id;      /* movie/episode plays only */
  const char *watched_at;   /* added/updated plays; NULL for unknown/removed */
  int watched_at_unknown;
  int64_t id;               /* WeTrakr media id; season id for season rows */
  int64_t show_id;          /* episode/season parent show id */
  int season_number;        /* episode/season coordinate; -1 if unavailable */
  int episode_number;       /* episode coordinate; -1 otherwise */
  const cJSON *ids;         /* borrowed external ids object, may be absent */
  const char *title;        /* borrowed title, may be absent */
} WetrakrWatchedJournalEntry;

typedef struct {
  char action_at[WETRAKR_SYNC_STAMP_CAP];
  char entry_id[WETRAKR_JOURNAL_ENTRY_ID_CAP];
  int valid;
} WetrakrJournalCursor;

/* Returns READY for a supported watched event, IGNORED for another category,
 * UNSUPPORTED for an unknown watched target, and INVALID for malformed data.
 * The result fields borrow storage from entry and remain valid only while its
 * parsed Journal page remains alive. */
WetrakrJournalParseResult wetrakr_journal_watched_parse(
    const cJSON *entry, WetrakrWatchedJournalEntry *out);

/* Journal ordering is action_at, then entry_id. These helpers implement that
 * exact ordering so an interrupted/retried page can be replayed safely. */
int wetrakr_journal_entry_compare(const cJSON *a, const cJSON *b);
int wetrakr_journal_cursor_load(const cJSON *json, WetrakrJournalCursor *out);
int wetrakr_journal_cursor_save_json(const WetrakrJournalCursor *cursor, cJSON *json);
int wetrakr_journal_cursor_should_apply(const WetrakrJournalCursor *cursor,
                                        const cJSON *entry);
int wetrakr_journal_cursor_advance(WetrakrJournalCursor *cursor,
                                   const cJSON *entry);
/* For an event cursor, re-read with overlap and deduplicate by the saved tuple.
 * For an empty-page visibility cursor, query strictly after visible_until. */
int wetrakr_journal_cursor_request_from(const WetrakrJournalCursor *cursor,
                                        unsigned overlap_seconds,
                                        char *out, size_t out_cap);
int wetrakr_journal_cursor_set_visible(WetrakrJournalCursor *cursor,
                                       const char *visible_until);

#endif
