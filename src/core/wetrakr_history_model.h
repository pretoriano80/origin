/* Compact watched-history model built from WeTrakr compact history pages and
 * Journal changes. It stores per-title play summaries, not every full JSON row.
 * A temporary exact play-id set is used only while catching up the Journal. */
#ifndef SB_WETRAKR_HISTORY_MODEL_H
#define SB_WETRAKR_HISTORY_MODEL_H

#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "core/wetrakr_journal.h"

typedef struct WetrakrHistorySeen WetrakrHistorySeen;
typedef struct WetrakrHistoryModel WetrakrHistoryModel;

typedef enum {
  WETRAKR_HISTORY_APPLIED = 1,
  WETRAKR_HISTORY_DUPLICATE = 0,
  WETRAKR_HISTORY_INVALID = -1,
  WETRAKR_HISTORY_UNSUPPORTED = 2
} WetrakrHistoryResult;

/* Temporary exact set of play IDs; it is not serialized. */
WetrakrHistorySeen *wetrakr_history_seen_new(size_t expected);
void wetrakr_history_seen_free(WetrakrHistorySeen *seen);
int wetrakr_history_seen_add(WetrakrHistorySeen *seen, const char *play_id);
int wetrakr_history_seen_remove(WetrakrHistorySeen *seen, const char *play_id);
size_t wetrakr_history_seen_count(const WetrakrHistorySeen *seen);
cJSON *wetrakr_history_seen_to_json(const WetrakrHistorySeen *seen);
WetrakrHistorySeen *wetrakr_history_seen_from_json(const cJSON *json);

/* Model owns its JSON tree. from_json takes ownership on success; on failure
 * the caller retains ownership. to_json returns a caller-owned deep copy. */
WetrakrHistoryModel *wetrakr_history_model_new(void);
WetrakrHistoryModel *wetrakr_history_model_from_json(cJSON *json);
cJSON *wetrakr_history_model_to_json(const WetrakrHistoryModel *model);
void wetrakr_history_model_free(WetrakrHistoryModel *model);
int wetrakr_history_model_validate_json(const cJSON *json);

/* Bootstrap rows are compact=true rows from watched/history/movies or /episodes.
 * `seen` suppresses duplicate rows if a page is replayed during bootstrap. */
WetrakrHistoryResult wetrakr_history_model_bootstrap_play(
    WetrakrHistoryModel *model, WetrakrHistorySeen *seen, const cJSON *row);
/* Compact watched/shows rows establish list membership, not individual plays. */
WetrakrHistoryResult wetrakr_history_model_bootstrap_show(
    WetrakrHistoryModel *model, const cJSON *row);

/* Apply a parsed Journal watched event. During bootstrap catch-up, `seen`
 * distinguishes plays already included in the compact snapshot from changes
 * that happened while that snapshot was being fetched. Pass NULL afterwards. */
WetrakrHistoryResult wetrakr_history_model_apply_journal(
    WetrakrHistoryModel *model, WetrakrHistorySeen *seen,
    const WetrakrWatchedJournalEntry *event);

/* A Journal row names an episode's show by WeTrakr's own number alone, and the Library
 * finds a show by its IMDb or TMDB one. fill_show_ids gives such episodes the ids known
 * from the show or from another episode of it (*filled, may be NULL: how many watched
 * episodes got them) and returns how many watched ones still have none. show_ids_row
 * takes them from a compact watched/history/episodes row; 1 when its episode got them. */
size_t wetrakr_history_model_fill_show_ids(WetrakrHistoryModel *model, size_t *filled);
int wetrakr_history_model_show_ids_row(WetrakrHistoryModel *model, const cJSON *row);

const cJSON *wetrakr_history_model_movie(const WetrakrHistoryModel *model, int64_t movie_id);
const cJSON *wetrakr_history_model_episode(const WetrakrHistoryModel *model, int64_t show_id,
                                           int season, int episode);
const cJSON *wetrakr_history_model_show(const WetrakrHistoryModel *model, int64_t show_id);
const cJSON *wetrakr_history_model_season(const WetrakrHistoryModel *model, int64_t show_id,
                                          int season);

#endif
