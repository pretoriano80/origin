#ifndef SB_SAVED_COLLECTIONS_H
#define SB_SAVED_COLLECTIONS_H

#include "core/stremio.h"

const cJSON *saved_collections(void);
const char *saved_collection_name(const cJSON *collection);
int saved_collection_has(const cJSON *collection, const Item *item);
int saved_collection_items(const cJSON *collection, ItemList *out);
/* Returns 1 when added, 0 when removed and -1 when the collection could not be saved. */
int saved_collection_toggle(const char *name, const Item *item);
/* 1 when done; 0 when there is none of that name, the new one is taken, or it could not be saved */
int saved_collection_rename(const char *name, const char *to);
int saved_collection_delete(const char *name);

#endif
