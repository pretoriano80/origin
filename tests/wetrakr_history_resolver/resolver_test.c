#include "core/wetrakr_history_resolver.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *parse(const char *s) { cJSON *v = cJSON_Parse(s); assert(v); return v; }

int main(void) {
  cJSON *library = parse(
    "{"
    "\"tt0111161\":{\"type\":\"movie\"},"
    "\"tmdb:550\":{\"type\":\"movie\"},"
    "\"tvdb:1234\":{\"type\":\"series\"},"
    "\"tt9999999\":{\"type\":\"movie\",\"removed\":true}"
    "}");
  WetrakrHistoryResolver *r = wetrakr_history_resolver_new(library, 100);
  assert(r && wetrakr_history_resolver_items(r) == 4);
  char out[128];

  cJSON *ids = parse("{\"imdb\":\"tt0111161\",\"tmdb\":278}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tt0111161"));
  cJSON_Delete(ids);

  ids = parse("{\"tmdb\":550}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tmdb:550"));
  cJSON_Delete(ids);

  ids = parse("{\"tvdb\":1234}");
  assert(wetrakr_history_resolver_resolve(r, "show", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tvdb:1234"));
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_MISSING);
  cJSON_Delete(ids);

  /* one that is not in My List has its marks all the same */
  ids = parse("{\"imdb\":\"tt9999999\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  cJSON_Delete(ids);

  ids = parse("{\"imdb\":\"tt0111161\",\"tmdb\":550}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_AMBIGUOUS);
  cJSON_Delete(ids);

  ids = parse("{\"imdb\":\"not-an-imdb-id\",\"tmdb\":0}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_MISSING);
  cJSON_Delete(ids);

  cJSON *alias = cJSON_CreateString("tt0903747");
  assert(wetrakr_history_resolver_add_alias(r, "show", "imdb", alias, "tvdb:1234", 0));
  cJSON_Delete(alias);
  ids = parse("{\"imdb\":\"tt0903747\"}");
  assert(wetrakr_history_resolver_resolve(r, "show", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tvdb:1234"));
  cJSON_Delete(ids);

  assert(wetrakr_history_resolver_resolve(r, "movie", NULL, out, sizeof out) == WETRAKR_RESOLVE_INVALID);
  ids = parse("{\"imdb\":\"tt0111161\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, 1) == WETRAKR_RESOLVE_INVALID);
  cJSON_Delete(ids);

  assert(wetrakr_history_resolver_new(library, 2) == NULL);
  wetrakr_history_resolver_free(r);

  /* TMDB identifiers overlap between movie and TV namespaces. The resolver
     must type its hash keys so the same number can resolve independently. */
  cJSON *typed_library = parse(
    "{\"tmdb:12345\":{\"type\":\"movie\"},"
    "\"series-origin-id\":{\"type\":\"series\",\"ids\":{\"tmdb\":12345}}}");
  r = wetrakr_history_resolver_new(typed_library, 10);
  assert(r);
  ids = parse("{\"tmdb\":12345}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tmdb:12345"));
  assert(wetrakr_history_resolver_resolve(r, "show", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "series-origin-id"));
  cJSON_Delete(ids);
  wetrakr_history_resolver_free(r);
  cJSON_Delete(typed_library);

  /* a title with an id no history can name is left out; it does not stop the others */
  cJSON *odd = parse("{\"https://a.test/x y\":{\"type\":\"movie\"},\"tt12:1:2\":{\"type\":\"series\"},"
                     "\"tt0111161\":{\"type\":\"movie\"}}");
  r = wetrakr_history_resolver_new(odd, 10);
  assert(r);
  cJSON *odd_alias = cJSON_CreateString("tt12:1:2");
  assert(wetrakr_history_resolver_add_alias(r, "series", "imdb", odd_alias, "tt12:1:2", 0));
  cJSON_Delete(odd_alias);
  ids = parse("{\"imdb\":\"tt0111161\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  cJSON_Delete(ids);
  wetrakr_history_resolver_free(r);
  cJSON_Delete(odd);

  /* a saved title and hidden ones under the same ids: the saved one, whichever came first */
  cJSON *twins = parse(
    "{\"tmdb:7\":{\"type\":\"movie\",\"removed\":true,\"ids\":{\"imdb\":\"tt7\"}},"
    "\"tt7\":{\"type\":\"movie\"},"
    "\"tvdb:7\":{\"type\":\"movie\",\"removed\":true,\"ids\":{\"imdb\":\"tt7\"}},"
    "\"tmdb:8\":{\"type\":\"movie\",\"removed\":true,\"ids\":{\"imdb\":\"tt8\"}},"
    "\"tvdb:8\":{\"type\":\"movie\",\"removed\":true,\"ids\":{\"imdb\":\"tt8\"}}}");
  r = wetrakr_history_resolver_new(twins, 10);
  assert(r);
  ids = parse("{\"tvdb\":7,\"tmdb\":7,\"imdb\":\"tt7\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tt7"));
  cJSON_Delete(ids);
  ids = parse("{\"imdb\":\"tt8\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "tmdb:8"));
  cJSON_Delete(ids);
  wetrakr_history_resolver_free(r);
  cJSON_Delete(twins);

  cJSON *ambiguous_library = parse(
    "{\"tt0111161\":{\"type\":\"movie\"},"
    "\"tmdb:999\":{\"type\":\"movie\",\"ids\":{\"imdb\":\"tt0111161\"}}}");
  r = wetrakr_history_resolver_new(ambiguous_library, 10);
  assert(r);
  ids = parse("{\"imdb\":\"tt0111161\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_AMBIGUOUS);
  cJSON_Delete(ids);
  wetrakr_history_resolver_free(r);
  cJSON_Delete(ambiguous_library);

  /* Incremental builder grows its hash table as entries are added and does not
     reserve memory for the 10k upper bound up front. */
  r = wetrakr_history_resolver_new_empty(1000);
  assert(r);
  for (int i = 0; i < 1000; i++) {
    char id[64], imdb[32];
    snprintf(id, sizeof id, "origin-%d", i);
    snprintf(imdb, sizeof imdb, "tt%07d", i + 1000000);
    cJSON *item_ids = cJSON_CreateObject();
    assert(item_ids && cJSON_AddStringToObject(item_ids, "imdb", imdb));
    assert(wetrakr_history_resolver_add_library_item(r, id, "movie", item_ids, 0));
    cJSON_Delete(item_ids);
  }
  assert(wetrakr_history_resolver_items(r) == 1000);
  ids = parse("{\"imdb\":\"tt1000999\"}");
  assert(wetrakr_history_resolver_resolve(r, "movie", ids, out, sizeof out) == WETRAKR_RESOLVE_FOUND);
  assert(!strcmp(out, "origin-999"));
  cJSON_Delete(ids);
  assert(!wetrakr_history_resolver_add_library_item(r, "too-many", "movie", NULL, 0));
  wetrakr_history_resolver_free(r);
  cJSON_Delete(library);
  puts("WeTrakr history resolver tests passed");
  return 0;
}
