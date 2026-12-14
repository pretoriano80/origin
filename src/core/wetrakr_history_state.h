/* Durable, account-scoped progress for watched-history bootstrap and Journal catch-up.
 * This module performs no networking and no Origin-library work. File I/O is intended
 * for a synchronization worker, never the rendering thread. */
#ifndef SB_WETRAKR_HISTORY_STATE_H
#define SB_WETRAKR_HISTORY_STATE_H

#include <stddef.h>
#include "cJSON.h"
#include "core/wetrakr_history_model.h"
#include "core/wetrakr_history_apply_queue.h"
#include "core/wetrakr_sync_state.h"

#define WETRAKR_HISTORY_SCOPE_CAP 65
#define WETRAKR_HISTORY_CURSOR_CAP 2048
#define WETRAKR_HISTORY_STATE_MAX_BYTES (64u * 1024u * 1024u)

typedef enum {
  WETRAKR_HISTORY_SYNC_BOUNDARY = 0,
  WETRAKR_HISTORY_SYNC_MOVIES,
  WETRAKR_HISTORY_SYNC_EPISODES,
  WETRAKR_HISTORY_SYNC_JOURNAL,
  WETRAKR_HISTORY_SYNC_READY
} WetrakrHistorySyncPhase;

typedef struct WetrakrHistorySyncState {
  char scope[WETRAKR_HISTORY_SCOPE_CAP];
  WetrakrHistorySyncPhase phase;
  char bootstrap_boundary[WETRAKR_SYNC_STAMP_CAP];
  char movies_after[WETRAKR_HISTORY_CURSOR_CAP];
  char episodes_after[WETRAKR_HISTORY_CURSOR_CAP];
  char shows_after[WETRAKR_HISTORY_CURSOR_CAP];
  int movies_started, movies_done;
  int episodes_started, episodes_done;
  int shows_started, shows_done;
  int library_snapshot_applied;
  WetrakrJournalCursor journal_cursor;
  WetrakrActivitySnapshot activity_snapshot;
  WetrakrHistoryModel *model;
  WetrakrHistorySeen *seen_play_ids;
  WetrakrHistoryApplyQueue *apply_queue;
} WetrakrHistorySyncState;

WetrakrHistorySyncState *wetrakr_history_state_new(const char *scope);
WetrakrHistorySyncState *wetrakr_history_state_from_json(cJSON *json, const char *expected_scope);
cJSON *wetrakr_history_state_to_json(const WetrakrHistorySyncState *state);
void wetrakr_history_state_free(WetrakrHistorySyncState *state);
/* Bootstrap transitions are committed only after a complete response page has
 * been parsed and applied to the model. A NULL/empty next cursor ends a target. */
int wetrakr_history_state_set_boundary(WetrakrHistorySyncState *state, const char *visible_until);
int wetrakr_history_state_set_activity_snapshot(WetrakrHistorySyncState *state,
                                                const WetrakrActivitySnapshot *snapshot);
int wetrakr_history_state_movies_page(WetrakrHistorySyncState *state, const char *next_cursor);
int wetrakr_history_state_episodes_page(WetrakrHistorySyncState *state, const char *next_cursor);
int wetrakr_history_state_shows_page(WetrakrHistorySyncState *state, const char *next_cursor);
/* Call only after Journal catch-up reaches its captured visibility boundary. */
int wetrakr_history_state_finish(WetrakrHistorySyncState *state);
int wetrakr_history_state_validate(const cJSON *json, const char *expected_scope);

/* Atomic replace: write+fsync a sibling temporary file, rename, then fsync its directory.
 * Must be called from a worker thread. The state is not modified or consumed. */
int wetrakr_history_state_save_file(const WetrakrHistorySyncState *state, const char *path);
/* Bounded read. A missing file returns 0; a malformed, oversized or wrong-scope file returns -1. */
int wetrakr_history_state_load_file(const char *path, const char *expected_scope,
                                    WetrakrHistorySyncState **out);

#endif
