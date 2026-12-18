/* Opening the Library reads every title's progress and watched badge from the entry it is already walking: the same
   answers as looking each one up by id, without walking the library again per title. */
#include "core/stremio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static cJSON *lib;
static int libReads;
cJSON *store_branch(const char *key, int create) {
  (void)create;
  if (!strcmp(key, "lib")) {
    libReads++;
    return lib;
  }
  return NULL;
}
unsigned SDL_GetTicks(void) {
  return 0;
}
double app_now(void) {
  return 0;
}
cJSON *store_node(const char *key) {
  return !strcmp(key, "lib") ? lib : NULL;
}
const char *store_get(const char *key, const char *fallback) {
  (void)key;
  return fallback;
}
unsigned store_serial(void) {
  return 1;
}
const char *T(const char *en) {
  return en;
}
static double ms(struct timespec a, struct timespec b) {
  return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
}

int main(void) {
  enum { N = 2000 };
  lib = cJSON_CreateObject();
  for (int i = 0; i < N; i++) {
    char id[16], j[256];
    snprintf(id, sizeof id, "tt%07d", i);
    /* films: a third watched, a third half way, a third untouched */
    snprintf(j, sizeof j,
             "{\"_id\":\"%s\",\"type\":\"movie\",\"name\":\"T%d\",\"state\":{\"timesWatched\":%d,"
             "\"timeOffset\":%d,\"duration\":%d}}",
             id, i, i % 3 == 0, i % 3 == 1 ? 3000000 : 0, 6000000);
    cJSON_AddItemToObject(lib, id, cJSON_Parse(j));
  }
  /* the old walk: each title looked up by id */
  int on[N], cw[N];
  float pct[N];
  struct timespec t0, t1, t2;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  int i = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, lib) {
    Item it = { .type = "movie" };
    snprintf(it.id, sizeof it.id, "%s", x->string);
    CwInfo ci = { 0 };
    cw[i] = lib_cw_info(&it, &ci);
    pct[i] = ci.pct;
    on[i] = lib_item_watched(&it);
    i++;
  }
  clock_gettime(CLOCK_MONOTONIC, &t1);
  /* the Library's walk: the entry at hand */
  lib_invalidate(); /* (the badges' memo starts again) */
  int reads = libReads;
  i = 0;
  cJSON_ArrayForEach(x, lib) {
    Item it = { .type = "movie" };
    snprintf(it.id, sizeof it.id, "%s", x->string);
    CwInfo ci = { 0 };
    int caught = -1;
    assert(lib_cw_info_node(x, &it, &ci) == cw[i] && ci.pct == pct[i]);
    assert(lib_node_watched(x, &it, &caught) == on[i] && caught == 0);
    assert(on[i] == (i % 3 == 0) && cw[i] == (i % 3 == 1));
    i++;
  }
  clock_gettime(CLOCK_MONOTONIC, &t2);
  assert(i == N && libReads == reads); /* nothing looked up by id */
  { /* a title not in the library: no entry, no progress and no badge, as looked up by id */
    Item it = { .type = "movie", .id = "tt9999999" };
    CwInfo ci = { 0 };
    int caught = 0;
    assert(!lib_cw_info_node(NULL, &it, &ci) && !lib_node_watched(NULL, &it, &caught) && !caught);
    assert(!lib_cw_info(&it, &ci) && !lib_item_watched(&it));
  }
  printf("Library of %d titles read in %.2f ms looked up by id, %.2f ms from the entries\n", N, ms(t0, t1), ms(t1, t2));
  cJSON_Delete(lib);
  puts("library open passed");
  return 0;
}
