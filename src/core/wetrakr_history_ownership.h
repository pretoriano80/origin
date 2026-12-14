/* Durable ownership metadata for watched plays imported from WeTrakr.
 * It separates remote play identities from Origin-local watched state so a
 * later remote play removal cannot erase an independent local watch. */
#ifndef SB_WETRAKR_HISTORY_OWNERSHIP_H
#define SB_WETRAKR_HISTORY_OWNERSHIP_H

#include "cJSON.h"

/* Prepare a replacement ownership sidecar entry. The caller owns the returned
 * object and should install it only when the complete Library batch commits.
 * For movies, local_count is Origin's current aggregate and remote_unmapped is
 * the number of legacy remote plays without a stable play_id. */
cJSON *wetrakr_history_ownership_movie_prepare(const cJSON *old_entry,
                                                int local_count,
                                                const cJSON *remote_play_ids,
                                                int remote_unmapped,
                                                int *merged_count,
                                                int *ownership_known);

/* Episode ownership is a boolean aggregate. A remote removal may clear the
 * watched flag only when the prior local/remote ownership was unambiguous. */
cJSON *wetrakr_history_ownership_episode_prepare(const cJSON *old_entry,
                                                  int local_watched,
                                                  const cJSON *remote_play_ids,
                                                  int remote_unmapped,
                                                  int *merged_watched,
                                                  int *ownership_known);

/* Explicit local user action resolves ownership for the next reconciliation.
 * Movie local_count is the user's independent local play count. */
cJSON *wetrakr_history_ownership_movie_local(const cJSON *old_entry,
                                              int local_count);
cJSON *wetrakr_history_ownership_episode_local(const cJSON *old_entry,
                                                int local_watched);

int wetrakr_history_ownership_validate_ids(const cJSON *ids);

#endif
