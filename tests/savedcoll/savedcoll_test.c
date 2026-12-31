/* One's own collections (core/saved_collections.c): a title in and out, another name, one deleted. The store is a
   single value here, and can be made to fail. */
#include "core/saved_collections.h"
#include "core/store.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *kept;
static int full; /* 1: nothing can be saved */
cJSON *store_node(const char *key) {
  assert(!strcmp(key, "savedCollections"));
  return kept;
}
int store_set_node(const char *key, cJSON *v) {
  (void)key;
  if (full) {
    cJSON_Delete(v);
    return 0;
  }
  cJSON_Delete(kept);
  kept = v;
  return 1;
}
void sb_fill_item(Item *it, const cJSON *o, const char *type) {
  (void)it, (void)o, (void)type;
}
static const cJSON *named(const char *name) {
  const cJSON *c;
  cJSON_ArrayForEach(c, saved_collections())
    if (!strcmp(saved_collection_name(c), name))
      return c;
  return NULL;
}
int main(void) {
  static Item a = { .id = "tt1", .type = "movie", .name = "One" }, b = { .id = "tt2", .type = "series", .name = "Two" };
  assert(!saved_collection_rename("Navdad", "Navidad") && !saved_collection_delete("Navdad")); /* none yet */
  assert(saved_collection_toggle("Navdad", &a) == 1 && saved_collection_toggle("Navdad", &b) == 1);
  assert(saved_collection_toggle("Other", &a) == 1);
  assert(saved_collection_rename("Navdad", "Navidad"));
  assert(!named("Navdad") && saved_collection_has(named("Navidad"), &a) && saved_collection_has(named("Navidad"), &b));
  assert(cJSON_GetArrayItem(saved_collections(), 0) == named("Navidad")); /* its place stays */
  assert(!saved_collection_rename("Navidad", "Other") && !saved_collection_rename("Navidad", ""));
  assert(!saved_collection_rename("Nobody", "New"));
  full = 1;
  assert(!saved_collection_rename("Navidad", "New") && !saved_collection_delete("Navidad") && named("Navidad"));
  full = 0;
  assert(saved_collection_delete("Navidad") && !named("Navidad") && saved_collection_has(named("Other"), &a));
  assert(saved_collection_delete("Other") && !cJSON_GetArraySize(saved_collections()));
  cJSON_Delete(kept);
  puts("saved collections passed");
  return 0;
}
