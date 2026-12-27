#ifndef SB_WETRAKR_OUTBOX_H
#define SB_WETRAKR_OUTBOX_H
#include <stddef.h>
#include "cJSON.h"
typedef struct WetrakrOutbox WetrakrOutbox;
#define WETRAKR_OUTBOX_MAX 4096u
#define WETRAKR_OUTBOX_KEY_CAP 32
WetrakrOutbox *wetrakr_outbox_new(void);
WetrakrOutbox *wetrakr_outbox_from_json(const cJSON *json);
void wetrakr_outbox_free(WetrakrOutbox *outbox);
int wetrakr_outbox_validate_json(const cJSON *json);
cJSON *wetrakr_outbox_to_json(const WetrakrOutbox *outbox);
/* ids is an owned-independent object copied into the queue. type is movie or
 * episode; episode coordinates are required only for episodes. */
int wetrakr_outbox_enqueue(WetrakrOutbox *outbox, const char *origin_scope,
                           const char *remote_scope, const char *type, const char *action, const cJSON *ids,
                           int season, int episode, const char *tracked_at,
                           char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue a whole explicit series/season gesture as one API write. episodes is
 * [{season:number,episode:number}, ...], bounded to 2048 unique coordinates. */
int wetrakr_outbox_enqueue_episodes(WetrakrOutbox *outbox, const char *origin_scope,
                                    const char *remote_scope, const char *action, const cJSON *show_ids,
                                    const cJSON *episodes, const char *tracked_at,
                                    char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue a local drop (mark watched as dropped) for a movie or single episode. */
int wetrakr_outbox_enqueue_drop(WetrakrOutbox *outbox, const char *origin_scope,
                                const char *remote_scope, const char *type, const cJSON *ids,
                                int season, int episode,
                                char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue removal from WeTrakr Planning (status: planning) for a movie or single episode. */
int wetrakr_outbox_enqueue_remove_planning(WetrakrOutbox *outbox, const char *origin_scope,
                                           const char *remote_scope, const char *type, const cJSON *ids,
                                           int season, int episode,
                                           char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue removal from WeTrakr Dropped (status: dropped) for a movie or single episode. */
int wetrakr_outbox_enqueue_remove_dropped(WetrakrOutbox *outbox, const char *origin_scope,
                                          const char *remote_scope, const char *type, const cJSON *ids,
                                          int season, int episode,
                                          char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue restore from Dropped back to Planning (status: planning) for a movie or single episode. */
int wetrakr_outbox_enqueue_restore_to_planning(WetrakrOutbox *outbox, const char *origin_scope,
                                               const char *remote_scope, const char *type, const cJSON *ids,
                                               int season, int episode,
                                               char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Queue a delete of one specific play (ids carries {play_id:"..."}). */
int wetrakr_outbox_enqueue_delete_play(WetrakrOutbox *outbox, const char *origin_scope,
                                       const char *remote_scope, const char *type, const cJSON *ids,
                                       char key[WETRAKR_OUTBOX_KEY_CAP]);
/* Returns an owned copy of the oldest operation for origin_scope. */
cJSON *wetrakr_outbox_peek(const WetrakrOutbox *outbox, const char *origin_scope, const char *remote_scope);
size_t wetrakr_outbox_bind_scope(WetrakrOutbox *outbox, const char *origin_scope, const char *remote_scope);
int wetrakr_outbox_ack(WetrakrOutbox *outbox, const char *key);
size_t wetrakr_outbox_count(const WetrakrOutbox *outbox);
/* Build the documented POST /sync/tracking payload for one queued operation.
 * *is_remove selects /sync/tracking/remove instead of /sync/tracking.
 * *is_delete_play is set when the item is a delete_play (no tracking payload;
 * the caller sends DELETE /sync/tracklogs/{id} directly).
 * The tracking status ("watched","dropped","planning") is derived from the
 * item's action field. The unwatch action uses the watched payload shape with
 * POST /sync/tracking/remove/last. */
cJSON *wetrakr_outbox_build_payload(const cJSON *item, int *is_remove, int *is_delete_play);
/* A 2xx is confirmed only when the expected result bucket contains an item and
 * notFound/errored are empty. action is one of: add, drop, remove_planning,
 * remove_dropped, restore_to_planning, delete_play, unwatch. */
int wetrakr_outbox_response_confirmed(const cJSON *reply, const char *action);
/* A 2xx that names the item in notFound or errored: final, the same request gets it again. */
int wetrakr_outbox_response_refused(const cJSON *reply);
#endif
