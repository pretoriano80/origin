#include "core/anime_page.h"
#include "core/json.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* one show in two seasons, another alone, and one the map does not know */
static const struct {
  int al, ki;
  const char *tt;
} MAP[] = { { 16498, 7442, "tt2560140" }, { 20958, 8671, "tt2560140" }, { 11061, 6448, "tt2098220" } };
#define NMAP (int)(sizeof MAP / sizeof *MAP)
const char *anime_map_imdb(int a) {
  for (int i = 0; i < NMAP; i++)
    if (MAP[i].al == a)
      return MAP[i].tt;
  return NULL;
}
int anime_map_known(int a) {
  return anime_map_imdb(a) != NULL;
}
int anime_map_season(int a) {
  return a > 0;
}
int anime_map_kitsu(int a) {
  for (int i = 0; i < NMAP; i++)
    if (MAP[i].al == a)
      return MAP[i].ki;
  return 0;
}
int anime_map_aliases(const char *tt, int *al, int *ki, int max) {
  int n = 0;
  for (int i = 0; i < NMAP && n < max; i++)
    if (!strcmp(MAP[i].tt, tt)) {
      al[n] = MAP[i].al;
      ki[n++] = MAP[i].ki;
    }
  return n;
}
static int wanted;
void anime_map_want(const int *a, int n) {
  (void)a;
  wanted += n;
}
static cJSON *lib;
cJSON *lib_get(const char *id) {
  return cJSON_GetObjectItemCaseSensitive(lib, id);
}
int lib_has(const char *id) {
  return lib_get(id) && !js_bool(lib_get(id), "removed", 1);
}
int sb_is_imdb(const char *id) {
  return !strncmp(id, "tt", 2);
}
#include "anime_cards.inc"

static void library(const char *json) {
  cJSON_Delete(lib);
  lib = cJSON_Parse(json);
  assert(lib);
}
static void card(const char *id, const char *want) {
  Item it = { 0 };
  snprintf(it.id, sizeof it.id, "%s", id);
  snprintf(it.poster, sizeof it.poster, "art");
  anime_page_map_item(&it);
  if (strcmp(it.id, want) || strcmp(it.poster, "art")) {
    printf("FAILED: %s opens %s, not %s\n", id, it.id, want);
    assert(0);
  }
}
#define SEEN(id, when) "\"" id "\":{\"removed\":true,\"state\":{\"video_id\":\"x\",\"lastWatched\":\"" when "\"}}"
int main(void) {
  library("{}");
  card("anilist:16498", "tt2560140"); /* (the way few addons know it: opened at once from the row in focus) */
  card("anilist:5", "anilist:5");
  assert(wanted == 1);
  card("tt2098220", "tt2098220");
  /* started from the Kitsu addon's rows: that record, not a second one */
  library("{" SEEN("kitsu:8671", "2026-12-01T20:00:00Z") "}");
  card("anilist:20958", "kitsu:8671");
  card("anilist:16498", "kitsu:7442"); /* (the season beside it, by the ids the viewer uses) */
  card("anilist:11061", "tt2098220");
  /* its own AniList record; the later of the two when it has both */
  library("{" SEEN("anilist:20958", "2026-12-02T20:00:00Z") "}");
  card("anilist:20958", "anilist:20958");
  library("{" SEEN("anilist:16498", "2026-12-01T20:00:00Z") "," SEEN("kitsu:7442", "2026-12-03T20:00:00Z") "}");
  Item one = { .id = "anilist:16498" };
  anime_page_map_item(&one); /* (Continue Watching's card and a record of its own are opened as they are) */
  assert(!strcmp(one.id, "anilist:16498"));
  ItemList l = { calloc(3, sizeof(Item)), 3, 3 };
  strcpy(l.items[0].id, "anilist:20958");
  strcpy(l.items[1].id, "anilist:16498");
  strcpy(l.items[2].id, "anilist:11061");
  assert(anime_page_map_list(&l) && l.n == 2 && !strcmp(l.items[0].id, "kitsu:7442") &&
         !strcmp(l.items[1].id, "tt2098220"));
  assert(!anime_page_map_list(&l) && l.n == 2); /* (nothing more to do on them) */
  /* watched under the IMDb id since: that one */
  library("{" SEEN("kitsu:7442", "2026-12-01T20:00:00Z") "," SEEN("tt2560140", "2026-12-04T20:00:00Z") "}");
  card("anilist:16498", "tt2560140");
  card("anilist:20958", "tt2560140");
  /* on My List alone */
  library("{\"kitsu:6448\":{\"removed\":false,\"state\":{}}}");
  card("anilist:11061", "kitsu:6448");
  free(l.items);
  cJSON_Delete(lib);
  puts("anime cards passed");
  return 0;
}
