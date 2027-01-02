/* WeTrakr account authentication. All callbacks are delivered on the main thread by net_pump(). */
#ifndef SB_WETRAKR_H
#define SB_WETRAKR_H

#include <stdint.h>
#include <time.h>
#include "cJSON.h"
#include "core/stremio.h"

/* Main-thread slice budget: each tick stops starting new work after this many
 * milliseconds, retained as a secondary hard bound on operation caps. */
#define WETRAKR_TICK_BUDGET_MS 16

void wetrakr_init(void); /* after store_init() and net_init() */
void wetrakr_lib_init(void); /* core/wetrakr_lib.c: the library tells WeTrakr what changes in it (by wetrakr_init) */
/* explicit additions WeTrakr confirmed ([{id,type}]): no longer waiting to be sent. How many; 0: none, nothing changed */
int lib_wetrakr_planning_pending_clear(const cJSON *entries);
int lib_wetrakr_planning_wanted(const cJSON *item); /* saved here, to go to Planning: never a series already begun */
/* watched films and episodes applied to titles the library has a record of, in My List or not, all of them or none: how many; LIB_HISTORY_REFUSED when
   one is unknown or not valid (nothing changed, and the same rows are refused again); -1 when they could not be kept.
   Of an episode only the mark is changed, never the place in it; one its addon does not list is passed over */
#define LIB_HISTORY_REFUSED (-2)
int lib_history_apply_batch(const cJSON *updates);
/* places from WeTrakr's Playing list ({_id,type,video_id,position_ms,duration_ms,lastWatched}), only those newer than
   the library's: how many, -1 when one is not valid or it could not be saved */
int lib_history_apply_progress_batch(const cJSON *updates);
/* a title's status in WeTrakr: "planning", "watching", "watched", "dropped", "paused", or NULL */
int lib_history_set_tracking_status(const char *origin_id, const char *status);
const char *lib_history_get_tracking_status(const char *origin_id);
/* the library's title for WeTrakr's ids: a WETRAKR_RESOLVE_ value. Its index is made a little per tick */
int lib_history_resolve_id(const char *remote_type, const cJSON *remote_ids, char *origin_id, size_t origin_id_cap);
void lib_history_resolver_tick(void);
/* a title WeTrakr knows and the library does not: kept for its history and its place, not added to My List. id: the one
   it goes by when `details` (may be NULL: they are asked for later) has no IMDb id; ids: all WeTrakr has. Its id here in
   origin_id. 1: made, 2: it was there, 0: not possible. Only while sb_library_known() */
int lib_history_title_new(const char *type, const char *id, const cJSON *ids, const Item *details, char *origin_id,
                          size_t cap);
int lib_history_title_details(const char *id, const cJSON *meta); /* the name and pictures of one without; 1: it has them now */
void lib_history_names_tick(time_t now, int busy); /* asks for those still missing, one at a time, unless busy */
/* "Import from WeTrakr": what was watched or begun there and is only kept for its history becomes part of My List. A few
   titles at a time, going on after a restart; each with its name first, dated when it was watched. Not those dropped at
   WeTrakr, removed by the viewer, or in My List under another id. Taken back, they are kept for their history again */
enum { WETRAKR_IMPORT_NONE, WETRAKR_IMPORT_ADDING, WETRAKR_IMPORT_UNDOING };
int lib_wetrakr_import_count(void); /* how many it would add; -1: what was dropped there is not known yet */
int lib_wetrakr_imported(void); /* how many an import added, not taken back */
int lib_wetrakr_import_state(int *done);
void lib_wetrakr_import_start(int mode); /* WETRAKR_IMPORT_NONE stops it where it is */
/* one step; 1: it has just ended, with how many were added (or taken back), left without a name, and whether Nuvio's
   list is full */
int lib_wetrakr_import_tick(time_t now, int busy, int *done, int *unnamed, int *full);
/* the same begun by a sync ("wetrakrAutoImport"): lib_wetrakr_import_state() does not tell of it, and with nothing to
   add it leaves no trace. Not while the viewer's own is going on */
void lib_wetrakr_import_auto(void);
int lib_wetrakr_import_automatic(void); /* one is going on */
void wetrakr_import_auto_changed(void); /* the option was changed: turned on, it begins without waiting for a sync */
/* what was watched on another device and came with the account goes to WeTrakr, when it still does not have it: looked at
   once its history was read again, by a sync that started then (ms) */
void wetrakr_marks_arrived(void); /* some came: that sync is made soon */
void lib_wetrakr_tell_ready(double started);
void lib_wetrakr_tell_tick(time_t now, int busy);
int lib_wetrakr_taken_out(const cJSON *l); /* taken out of My List on another device, and Planning not told yet */
void wetrakr_history_again(void); /* the whole history is laid over the library again, soon */
int lib_wetrakr_untold_log(void); /* debug log: watched here, and not at WeTrakr; how many titles. -1: not yet */
int lib_wetrakr_lists_log(void); /* debug log: titles this account has and the one used before does not; how many */
/* titles newly dropped at WeTrakr go out of My List, their history kept: how many. Those dropped before and saved here
   again since stay. Once wetrakr_tracking_list() was read. whole: the account's own list was too; without, a drop whose
   title is not here stays to be looked at again */
int lib_wetrakr_drops_apply(int whole);
int lib_wetrakr_removed_apply(void); /* taken out of the other account's My List: out of this one's too; how many */
int lib_wetrakr_drop_waiting(const char *type, const char *id); /* newly dropped, and not taken out yet */
const cJSON *wetrakr_tracking_list(void); /* [{type,ids,status}] of Planning and Dropped; NULL: not read yet */
int wetrakr_origin_scope(char *out, size_t cap); /* the account and profile here, as text; 0: signed out */
void lib_history_push_flush(void); /* what the history changed goes to the account now, not in half a minute */
void wetrakr_tick(void); /* main thread, after net_pump(): refreshes expiring credentials */
/* how the sync stands, for Settings: under way, the last one failed (it is tried again), changes made here and not sent
   yet, and when the last one ended for the account in use (0: none since Origin started) */
typedef struct {
  int syncing, failed, waiting;
  time_t last;
} WetrakrStatus;
void wetrakr_status(WetrakrStatus *st);
int wetrakr_configured(void);
int wetrakr_connected(void);
void wetrakr_connect(void); /* starts the OAuth device-code flow and opens a QR card */
void wetrakr_disconnect(void); /* clears local credentials and asks WeTrakr to revoke the refresh token */
void wetrakr_sync_start(void); /* begins a complete, read-only Planning fetch; library application follows */
void wetrakr_library_changed(void); /* schedules a debounced Planning sync after a local library addition */
void wetrakr_place_back(const char *id); /* the viewer put a title back in Continue Watching */
void wetrakr_progress_changed(void); /* schedules a debounced Playing-list reconciliation after a pause/close */
/* Queue an explicit local watched/unwatch action for the active Origin identity.
 * ids is a WeTrakr external-id object. Calls are main-thread only and persist
 * the outbox before returning success. */
int wetrakr_local_watch_movie(const cJSON *ids, int watched, const char *tracked_at);
int wetrakr_local_watch_episode(const cJSON *show_ids, int season, int episode, int watched, const char *tracked_at);
int wetrakr_local_watch_episodes(const cJSON *show_ids, const cJSON *episodes, int watched, const char *tracked_at);
/* Queue an explicit local drop (mark watched as dropped) for the active Origin identity. */
int wetrakr_local_drop_movie(const cJSON *ids);
int wetrakr_local_drop_show(const cJSON *ids);
int wetrakr_local_drop_episode(const cJSON *show_ids, int season, int episode);
/* Remove from WeTrakr Planning (status: planning, endpoint /sync/tracking/remove). */
int wetrakr_local_remove_planning_movie(const cJSON *ids);
int wetrakr_local_remove_planning_show(const cJSON *ids);
int wetrakr_local_remove_planning_episode(const cJSON *show_ids, int season, int episode);
/* Remove from WeTrakr Dropped (status: dropped, endpoint /sync/tracking/remove). */
int wetrakr_local_remove_dropped_movie(const cJSON *ids);
int wetrakr_local_remove_dropped_show(const cJSON *ids);
int wetrakr_local_remove_dropped_episode(const cJSON *show_ids, int season, int episode);
/* Restore from Dropped back to Planning (status: planning, endpoint /sync/tracking). */
int wetrakr_local_restore_to_planning_movie(const cJSON *ids);
int wetrakr_local_restore_to_planning_show(const cJSON *ids);
int wetrakr_local_restore_to_planning_episode(const cJSON *show_ids, int season, int episode);
/* Queue a delete of one specific play. ids carries {play_id:"..."} from the
 * watch history/journal. Calls are main-thread only and persist the outbox. */
int wetrakr_local_delete_play_movie(const cJSON *ids);
int wetrakr_local_delete_play_episode(const cJSON *ids);
void wetrakr_sync_request(void); /* schedules Planning and watched-history work after the active Origin identity changes */
/* Returns planning, dropped, none (confirmed absent), or NULL (status unknown). */
const char *wetrakr_tracking_status(const char *type, const cJSON *ids);

typedef enum {
  WETRAKR_MEDIA_MOVIE = 1,
  WETRAKR_MEDIA_EPISODE = 2,
  WETRAKR_MEDIA_SHOW = 3
} WetrakrMediaType;

typedef struct {
  WetrakrMediaType type;
  const char *imdb;
  long long tmdb, tvdb, trakt, simkl, myanimelist, anilist, kitsu, anidb;
  const char *title;
  int year;
  int season, episode;
  int anime_only; /* omit season when the episode is identified without IMDb/TMDB/TVDB */
} WetrakrMedia;

/* Phase 2A playback API. playback_id must be unique for each actual playback, and stable across
 * pause/resume and stream reloads. START is delayed by 60 seconds for sessions begun before 80%. */
void wetrakr_scrobble_start(const WetrakrMedia *media, double progress_percent, double duration_seconds, uint64_t playback_id);
void wetrakr_scrobble_update_position(const WetrakrMedia *media, double progress_percent, double duration_seconds, uint64_t playback_id);
void wetrakr_scrobble_pause(const WetrakrMedia *media, double progress_percent, uint64_t playback_id);
void wetrakr_scrobble_seek(const WetrakrMedia *media, double progress_percent, uint64_t playback_id);
void wetrakr_scrobble_stop(const WetrakrMedia *media, double progress_percent, uint64_t playback_id);

#endif
