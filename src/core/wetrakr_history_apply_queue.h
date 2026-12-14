/* Durable hand-off queue between the WeTrakr worker and Origin Library adapters.
 * Queue contents are plain JSON Journal records; provider code may acknowledge
 * records only after its Library persistence operation has succeeded. */
#ifndef SB_WETRAKR_HISTORY_APPLY_QUEUE_H
#define SB_WETRAKR_HISTORY_APPLY_QUEUE_H

#include <stddef.h>
#include "cJSON.h"
#include "core/wetrakr_journal.h"

typedef struct WetrakrHistoryApplyQueue WetrakrHistoryApplyQueue;

#define WETRAKR_HISTORY_APPLY_QUEUE_MAX 50000u
#define WETRAKR_HISTORY_APPLY_BATCH_MAX 128u

WetrakrHistoryApplyQueue *wetrakr_history_apply_queue_new(void);
WetrakrHistoryApplyQueue *wetrakr_history_apply_queue_from_json(const cJSON *json);
void wetrakr_history_apply_queue_free(WetrakrHistoryApplyQueue *queue);

/* Stages one validated watched Journal event and its ordered cursor. Replaying
 * the same (action_at, entry_id) is idempotent. Cursor order regressions fail. */
int wetrakr_history_apply_queue_stage(WetrakrHistoryApplyQueue *queue,
                                      const cJSON *event);

/* Returns an owned array containing at most max_events oldest pending events.
 * The caller must not acknowledge until the corresponding provider write is
 * durably complete. */
cJSON *wetrakr_history_apply_queue_batch(const WetrakrHistoryApplyQueue *queue,
                                        size_t max_events);

/* Acknowledges exactly count oldest events. count must not exceed queue size.
 * This changes only the in-memory queue; caller persists the enclosing state
 * atomically before considering the acknowledgement durable. */
int wetrakr_history_apply_queue_ack(WetrakrHistoryApplyQueue *queue, size_t count);

size_t wetrakr_history_apply_queue_count(const WetrakrHistoryApplyQueue *queue);
/* True only when every pending event is an additive movie/episode play that
 * the current aggregate manifest adapter can represent. Removals and show or
 * season membership events must remain pending until their adapter exists. */
int wetrakr_history_apply_queue_additions_only(const WetrakrHistoryApplyQueue *queue);
int wetrakr_history_apply_queue_cursor(const WetrakrHistoryApplyQueue *queue,
                                       WetrakrJournalCursor *out);
cJSON *wetrakr_history_apply_queue_to_json(const WetrakrHistoryApplyQueue *queue);
int wetrakr_history_apply_queue_validate_json(const cJSON *json);

#endif
