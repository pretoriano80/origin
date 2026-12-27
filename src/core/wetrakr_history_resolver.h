/* Exact, bounded identity resolver for importing WeTrakr watched history.
 * The caller supplies a read-only snapshot of Origin's Library. The resolver
 * owns only its compact hash index, never the supplied cJSON tree. */
#ifndef SB_WETRAKR_HISTORY_RESOLVER_H
#define SB_WETRAKR_HISTORY_RESOLVER_H

#include <stddef.h>
#include "cJSON.h"

typedef struct WetrakrHistoryResolver WetrakrHistoryResolver;

enum {
  WETRAKR_RESOLVE_INVALID = -2,
  WETRAKR_RESOLVE_AMBIGUOUS = -1,
  WETRAKR_RESOLVE_MISSING = 0,
  WETRAKR_RESOLVE_FOUND = 1,
  WETRAKR_RESOLVE_PENDING = 2
};

/* Library must be an object keyed by Origin _id. Movies and series are
 * indexed; `hidden` ones (removed: not in My List, but kept for their history)
 * give way to a live title that goes by the same id. max_items bounds memory and rejects oversized snapshots. */
WetrakrHistoryResolver *wetrakr_history_resolver_new(const cJSON *library,
                                                       size_t max_items);
/* Incremental builder used by the TV main loop. Start empty, then add a small
 * number of entries per frame. The resolver is not used until construction is
 * complete. */
WetrakrHistoryResolver *wetrakr_history_resolver_new_empty(size_t max_items);
int wetrakr_history_resolver_add_library_item(WetrakrHistoryResolver *resolver,
                                               const char *origin_id,
                                               const char *origin_type,
                                               const cJSON *ids, int hidden);
void wetrakr_history_resolver_free(WetrakrHistoryResolver *resolver);
size_t wetrakr_history_resolver_items(const WetrakrHistoryResolver *resolver);
/* Add a trusted cached alias (for example an IMDb ID from Origin metadata). */
int wetrakr_history_resolver_add_alias(WetrakrHistoryResolver *resolver,
                                        const char *remote_type, const char *kind,
                                        const cJSON *value, const char *origin_id,
                                        int hidden);

/* remote_type is "movie" or "show"/"series". remote_ids follows WeTrakr's
 * ids object (imdb, tmdb, tvdb, trakt, simkl, etc.). A result is FOUND only
 * when all usable identifiers agree on one Origin item (a live one first). */
int wetrakr_history_resolver_resolve(const WetrakrHistoryResolver *resolver,
                                     const char *remote_type,
                                     const cJSON *remote_ids,
                                     char *origin_id,
                                     size_t origin_id_cap);

#endif
