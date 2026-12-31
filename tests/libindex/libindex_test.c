/* lib_get finds a title from an index: the same answer as walking the library, after titles are added, swapped,
   removed and the whole library is replaced. Run under SB_ASAN=1 a stale index shows as a use after free. */
#include "core/iptv.h"
#include "core/net.h"
#include "core/saved_collections.h"
#include "core/stremio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static cJSON *lib, *mine; /* mine: the viewer's own collections */
static unsigned serial = 1;
cJSON *store_branch(const char *key, int create) {
  (void)create;
  return !strcmp(key, "lib") ? lib : NULL;
}
cJSON *store_node(const char *key) {
  return !strcmp(key, "lib") ? lib : !strcmp(key, "savedCollections") ? mine : NULL;
}
int store_set_node(const char *key, cJSON *n) {
  if (!strcmp(key, "savedCollections")) {
    cJSON_Delete(mine);
    mine = n;
  }
  serial++;
  return 1;
}
const char *store_get(const char *key, const char *fallback) {
  (void)key;
  return fallback;
}
unsigned store_serial(void) {
  return serial;
}
const char *T(const char *en) {
  return en;
}
int app_anime_on(void) {
  return 0;
}
int anime_map_alid(const char *id) {
  (void)id;
  return 0;
}
/* what saving a title reaches: nothing is sent from here, and no channel is asked about */
int iptv_is_id(const char *id) {
  (void)id;
  return 0;
}
int iptv_allowed(const char *channelId) {
  (void)channelId;
  return 1;
}
unsigned iptv_meta_rev(void) {
  return 0;
}
int sp_local_only(void) {
  return 1;
}
void nv_push_soon(void) {}
void store_touch_lazy(void) {}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
unsigned net_post_json(const char *url, const char *body, NetCb cb, void *ud) {
  (void)url;
  (void)body;
  (void)cb;
  (void)ud;
  return 0;
}
static void check(const char *id) {
  assert(lib_get(id) == cJSON_GetObjectItemCaseSensitive(lib, id));
}
static void check_all(int upTo) {
  char id[16];
  for (int i = 0; i < upTo; i++) {
    snprintf(id, sizeof id, "tt%07d", i);
    check(id);
  }
  check("");
  check("tt");
  check("kitsu:1");
}
static cJSON *make_lib(int n, int from) {
  cJSON *l = cJSON_CreateObject();
  char id[16], j[96];
  for (int i = from; i < from + n; i++) {
    snprintf(id, sizeof id, "tt%07d", i);
    snprintf(j, sizeof j, "{\"_id\":\"%s\",\"type\":\"movie\",\"name\":\"T%d\"}", id, i);
    cJSON_AddItemToObject(l, id, cJSON_Parse(j));
  }
  return l;
}
static double ms(struct timespec a, struct timespec b) {
  return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
}

int main(void) {
  lib = make_lib(3000, 0);
  check_all(3100);
  /* a title added here (lib_new_item): found at once */
  Item it = { .id = "tt0009999", .type = "movie", .name = "New" };
  cJSON *o = lib_new_item(&it);
  assert(o && lib_get("tt0009999") == o);
  check_all(3100);
  /* one taken out and put back, as a sync's page does, then the store told */
  cJSON_DeleteItemFromObjectCaseSensitive(lib, "tt0000010");
  cJSON_AddItemToObject(lib, "tt0000010", cJSON_Parse("{\"_id\":\"tt0000010\"}"));
  store_set_node("lib", lib);
  check_all(3100);
  /* one swapped in place (a Nuvio sync) and one removed, then the store told */
  cJSON *sw = cJSON_Parse("{\"_id\":\"tt0000020\",\"name\":\"Swapped\"}");
  sw->string = strdup("tt0000020"); /* (taken from the sync's own copy, keyed by id) */
  cJSON_ReplaceItemViaPointer(lib, cJSON_GetObjectItemCaseSensitive(lib, "tt0000020"), sw);
  cJSON_DeleteItemFromObjectCaseSensitive(lib, "tt0000030");
  store_set_node("lib", lib);
  assert(!lib_get("tt0000030") &&
         !strcmp(cJSON_GetObjectItemCaseSensitive(lib_get("tt0000020"), "name")->valuestring, "Swapped"));
  check_all(3100);
  /* a Nuvio sync's apply slice (nuvio.c J_APPLY): titles looked up, swapped or added one after the other, and the
     store told only after the whole slice. The index was built before it and still points at the swapped (freed)
     titles, so the slice looks each one up in the library itself, as nuvio.c does; lib_get there would read a freed
     title (SB_ASAN=1 shows it) */
  cJSON *full = lib;
  lib = make_lib(60, 0); /* (a small one, every title swapped: the probes cross the swapped titles' slots) */
  serial++;
  check_all(60);
  for (int i = 0; i < 80; i++) {
    char id[16], j[96];
    snprintf(id, sizeof id, "tt%07d", i < 60 ? i : 7000 + i); /* (the last 20 are new) */
    snprintf(j, sizeof j, "{\"_id\":\"%s\",\"name\":\"Synced\"}", id);
    cJSON *in = cJSON_Parse(j), *live = cJSON_GetObjectItemCaseSensitive(lib, id);
    if (live) {
      in->string = strdup(id);
      cJSON_ReplaceItemViaPointer(lib, live, in);
    } else
      cJSON_AddItemToObject(lib, id, in);
  }
  store_set_node("lib", lib);
  for (int i = 0; i < 80; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i < 60 ? i : 7000 + i);
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(lib_get(id), "name")->valuestring, "Synced"));
  }
  check_all(7100);
  cJSON_Delete(lib);
  lib = full;
  serial++;
  check_all(3100);
  /* the whole library replaced (another profile, a sign-out): the old one freed */
  cJSON_Delete(lib);
  lib = make_lib(500, 2000);
  serial++;
  check_all(3100);
  /* lib_invalidate alone also starts it again */
  cJSON_DeleteItemFromObjectCaseSensitive(lib, "tt0002100");
  lib_invalidate();
  check_all(3100);
  /* a name twice: the first, as the walk finds it */
  cJSON_AddItemToObject(lib, "tt0002200", cJSON_Parse("{\"_id\":\"dup\"}"));
  lib_invalidate();
  check("tt0002200");
  /* a title taken out and added again by a card that knows only its name keeps the texts it had */
  static const char *const K[] = { "poster", "background", "logo", "year" };
  static const char LONG[] = "https://images.example/a/long/address/that/is/not/kept/inside/its/own/node.jpg";
  cJSON *old = cJSON_AddObjectToObject(lib, "tt9000001");
  cJSON_AddStringToObject(old, "_id", "tt9000001");
  cJSON_AddBoolToObject(old, "removed", 1);
  for (int i = 0; i < 4; i++)
    cJSON_AddStringToObject(old, K[i], LONG);
  lib_invalidate();
  Item back = { .id = "tt9000001", .type = "movie", .name = "Back" };
  lib_toggle(&back);
  assert(lib_has("tt9000001") && !strcmp(cJSON_GetObjectItem(old, "name")->valuestring, "Back"));
  for (int i = 0; i < 4; i++)
    assert(!strcmp(cJSON_GetObjectItem(old, K[i])->valuestring, LONG));
  /* a channel whose id is longer than a card keeps: a favourite under its real id, found from the card */
  static const char CH[] = "cnc:VGFtaWxVbHRyYVByb3ZpZGVyOjpodHRwczovL3R2LmV4YW1wbGUubmV0L2NoYW5uZWxzL29uZQ==";
  Item ch = { .type = "tv", .name = "One" };
  sb_item_id(&ch, "tv", CH);
  assert(strcmp(ch.id, CH) && !lib_has(ch.id));
  lib_toggle(&ch);
  assert(lib_has(ch.id) && lib_get(CH) == lib_get(ch.id));
  assert(!strcmp(cJSON_GetObjectItem(lib_get(ch.id), "_id")->valuestring, CH) && !strcmp(lib_get(ch.id)->string, CH));
  lib_toggle(&ch);
  assert(!lib_has(ch.id));
  /* the same in one of the viewer's own collections */
  assert(saved_collection_toggle("Mine", &ch) == 1);
  const cJSON *col = cJSON_GetArrayItem(saved_collections(), 0);
  ItemList cl;
  assert(saved_collection_has(col, &ch) && saved_collection_items(col, &cl) == 1 && !strcmp(cl.items[0].id, ch.id));
  itemlist_clear(&cl);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(col, "items"), 0), "id")->valuestring, CH));
  assert(saved_collection_toggle("Mine", &ch) == 0 && !saved_collection_has(cJSON_GetArrayItem(mine, 0), &ch));
  cJSON_Delete(mine);
  mine = NULL;
  /* a card whose id was pushed out by many others: a stand-in nobody knows any more is kept nowhere */
  Item lost = { .id = "cnc:VGFtaWxVbHRyYVByb3ZpZGVyOjpodHRwczovL3R2~~0123456789abcdef", .type = "tv", .name = "Lost" };
  int before = cJSON_GetArraySize(lib);
  lib_toggle(&lost);
  assert(cJSON_GetArraySize(lib) == before && !lib_has(lost.id));
  assert(saved_collection_toggle("Mine", &lost) == -1 && !mine);
  /* no library at all */
  cJSON *keep = lib;
  lib = NULL;
  assert(!lib_get("tt0002000"));
  lib = keep;
  check_all(3100);
  /* 40 asks a frame (half not in it), 3000 titles */
  cJSON_Delete(lib);
  lib = make_lib(3000, 0);
  serial++;
  char ids[40][16];
  for (int i = 0; i < 40; i++)
    snprintf(ids[i], sizeof ids[i], "tt%07d", i % 2 ? 5000 + i : i * 73);
  struct timespec t0, t1, t2;
  volatile const cJSON *sink;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  for (int f = 0; f < 1000; f++)
    for (int i = 0; i < 40; i++)
      sink = cJSON_GetObjectItemCaseSensitive(lib, ids[i]);
  clock_gettime(CLOCK_MONOTONIC, &t1);
  for (int f = 0; f < 1000; f++)
    for (int i = 0; i < 40; i++)
      sink = lib_get(ids[i]);
  clock_gettime(CLOCK_MONOTONIC, &t2);
  (void)sink;
  printf("40 asks a frame, 3000 titles: %.4f ms walking, %.4f ms from the index\n", ms(t0, t1) / 1000,
         ms(t1, t2) / 1000);
  cJSON_Delete(lib);
  puts("library index passed");
  return 0;
}
