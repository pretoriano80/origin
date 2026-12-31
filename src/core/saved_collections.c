#include "core/saved_collections.h"
#include "core/addons.h"
#include "core/json.h"
#include "core/store.h"
#include <stdlib.h>
#include <string.h>

const cJSON *saved_collections(void) {
  const cJSON *list = store_node("savedCollections");
  return cJSON_IsArray(list) ? list : NULL;
}

const char *saved_collection_name(const cJSON *collection) {
  return js_str(collection, "name", "");
}

static int saved_item_index(const cJSON *items, const Item *item) {
  char *longId = addon_id_full(item->id); /* (kept under its real id) */
  const char *id = longId ? longId : item->id;
  const cJSON *entry;
  int i = 0, at = -1;
  cJSON_ArrayForEach(entry, items) {
    if (!strcmp(js_str(entry, "id", ""), id) && !strcmp(js_str(entry, "type", ""), item->type)) {
      at = i;
      break;
    }
    i++;
  }
  free(longId);
  return at;
}

int saved_collection_has(const cJSON *collection, const Item *item) {
  return saved_item_index(js_arr(collection, "items"), item) >= 0;
}

int saved_collection_items(const cJSON *collection, ItemList *out) {
  memset(out, 0, sizeof *out);
  const cJSON *items = js_arr(collection, "items"), *entry;
  int n = cJSON_GetArraySize(items);
  if (!n)
    return 0;
  out->items = calloc((size_t)n, sizeof *out->items);
  if (!out->items)
    return 0;
  cJSON_ArrayForEach(entry, items)
    if (*js_str(entry, "id", ""))
      sb_fill_item(&out->items[out->n++], entry, js_str(entry, "type", "movie"));
  out->total = out->n;
  return out->n;
}

static int add_item(cJSON *items, const Item *item) {
  if (addon_id_lost(item->id))
    return 0;
  cJSON *entry = cJSON_CreateObject();
  if (!entry)
    return 0;
  char *longId = addon_id_full(item->id);
  const cJSON *id = cJSON_AddStringToObject(entry, "id", longId ? longId : item->id);
  free(longId);
  if (id && cJSON_AddStringToObject(entry, "type", item->type) && cJSON_AddStringToObject(entry, "name", item->name) &&
      cJSON_AddStringToObject(entry, "poster", item->poster) &&
      cJSON_AddStringToObject(entry, "background", item->background) &&
      cJSON_AddStringToObject(entry, "logo", item->logo) && cJSON_AddItemToArray(items, entry))
    return 1;
  cJSON_Delete(entry);
  return 0;
}

int saved_collection_toggle(const char *name, const Item *item) {
  if (!*name || !item->id[0])
    return -1;
  const cJSON *saved = saved_collections();
  cJSON *list = saved ? cJSON_Duplicate(saved, 1) : cJSON_CreateArray();
  if (!list)
    return -1;
  cJSON *items = NULL, *collection;
  cJSON_ArrayForEach(collection, list)
    if (!strcmp(saved_collection_name(collection), name)) {
      items = cJSON_GetObjectItemCaseSensitive(collection, "items");
      break;
    }
  if (!collection) {
    collection = cJSON_CreateObject();
    if (!collection || !cJSON_AddItemToArray(list, collection)) {
      cJSON_Delete(collection);
      cJSON_Delete(list);
      return -1;
    }
    if (!cJSON_AddStringToObject(collection, "name", name)) {
      cJSON_Delete(list);
      return -1;
    }
    items = cJSON_AddArrayToObject(collection, "items");
  }
  if (!cJSON_IsArray(items)) {
    cJSON_Delete(list);
    return -1;
  }
  int index = saved_item_index(items, item);
  if (index >= 0)
    cJSON_DeleteItemFromArray(items, index);
  else if (!add_item(items, item)) {
    cJSON_Delete(list);
    return -1;
  }
  return store_set_node("savedCollections", list) ? index < 0 : -1;
}

static int name_index(const cJSON *list, const char *name) {
  const cJSON *collection;
  int i = 0;
  cJSON_ArrayForEach(collection, list) {
    if (!strcmp(saved_collection_name(collection), name))
      return i;
    i++;
  }
  return -1;
}

int saved_collection_rename(const char *name, const char *to) {
  int at = name_index(saved_collections(), name);
  if (at < 0 || !*to || name_index(saved_collections(), to) >= 0)
    return 0;
  cJSON *list = cJSON_Duplicate(saved_collections(), 1), *text = cJSON_CreateString(to);
  if (!list || !text || !cJSON_ReplaceItemInObjectCaseSensitive(cJSON_GetArrayItem(list, at), "name", text)) {
    cJSON_Delete(text);
    cJSON_Delete(list);
    return 0;
  }
  return store_set_node("savedCollections", list) != 0;
}

int saved_collection_delete(const char *name) {
  int at = name_index(saved_collections(), name);
  cJSON *list = at < 0 ? NULL : cJSON_Duplicate(saved_collections(), 1);
  if (!list)
    return 0;
  cJSON_DeleteItemFromArray(list, at);
  return store_set_node("savedCollections", list) != 0;
}
