/* The streaming services' rows (core/services.c) with TMDB, the store and the disk cache stood in for */
#include "core/i18n.h"
#include "core/net.h"
#include "core/recs.h"
#include "core/services.c"
#include "core/store.h"
#include "core/tmdb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c)                                           \
  do {                                                     \
    if (!(c)) {                                            \
      fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                             \
    }                                                      \
  } while (0)

/* ---- the stand-ins ---- */
static const char *region = "ES";
const char *recs_region(void) {
  return region;
}
const char *i18n_lang(void) {
  return "es";
}
unsigned i18n_gen(void) {
  return 1;
}
const char *T(const char *en) {
  return en;
}
static cJSON *node;
const cJSON *peek(void) {
  return node;
}
cJSON *store_node(const char *key) {
  return !strcmp(key, SERVICES_KEY) ? node : NULL;
}
int store_set_node(const char *key, cJSON *n) {
  cJSON_Delete(node);
  node = n;
  return 1;
}
static struct {
  char key[96];
  char *val;
  int old;
} kept[64];
static int nkept;
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  for (int i = 0; i < nkept; i++)
    if (!strcmp(kept[i].key, key) && !(maxAge && kept[i].old)) {
      *len = strlen(kept[i].val);
      return (unsigned char *)strdup(kept[i].val);
    }
  return NULL;
}
void cache_write(const char *key, const unsigned char *d, size_t len) {
  int i = 0;
  while (i < nkept && strcmp(kept[i].key, key))
    i++;
  if (i == nkept)
    snprintf(kept[nkept++].key, sizeof kept->key, "%s", key);
  free(kept[i].val);
  kept[i].val = strndup((const char *)d, len);
  kept[i].old = 0;
}
static int noIds; /* TMDB answers for the lists only */
static int hasKey = 1, down, busy, nreq, nasked; /* busy: "too many requests" for the ids */
static char lastRow[400];
static struct {
  char path[400];
  NetCb cb;
  void *ud;
} q[64];
static int nq;
int tmdb_has_key(void) {
  return hasKey;
}
unsigned tmdb_request(const char *path, NetCb cb, void *ud) {
  if (!hasKey)
    return 0;
  nreq++;
  if (!strncmp(path, "/discover", 9))
    snprintf(lastRow, sizeof lastRow, "%s", path);
  nasked += strstr(path, "external_ids") != NULL;
  snprintf(q[nq].path, sizeof q[nq].path, "%s", path);
  q[nq].cb = cb;
  q[nq].ud = ud;
  return (unsigned)++nq;
}
cJSON *net_json(const unsigned char *b) {
  return b ? cJSON_Parse((const char *)b) : NULL;
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
static const char *body(const char *p) {
  if (!strncmp(p, "/watch/providers/movie", 22))
    return "{\"results\":["
           "{\"provider_id\":337,\"provider_name\":\"Disney Plus\",\"display_priorities\":{\"ES\":2,\"US\":9}},"
           "{\"provider_id\":2,\"provider_name\":\"Apple TV\",\"display_priorities\":{\"ES\":1}},"
           "{\"provider_id\":201,\"provider_name\":\"MUBI Amazon Channel\",\"display_priorities\":{\"ES\":3}},"
           "{\"provider_id\":1796,\"provider_name\":\"Netflix Standard with Ads\",\"display_priorities\":{\"ES\":3}},"
           "{\"provider_id\":9,\"provider_name\":\"Amazon Prime Video\",\"display_priority\":0,\"display_priorities\":{\"US\":0}},"
           "{\"provider_id\":119,\"provider_name\":\"Amazon Prime Video\",\"display_priorities\":{\"ES\":1}},"
           "{\"provider_id\":8,\"provider_name\":\"Netflix\",\"display_priorities\":{\"ES\":0}}]}";
  if (!strncmp(p, "/watch/providers/tv", 19))
    return "{\"results\":[{\"provider_id\":8,\"provider_name\":\"Netflix\",\"display_priorities\":{\"ES\":0}},"
           "{\"provider_id\":283,\"provider_name\":\"Crunchyroll\",\"display_priorities\":{\"ES\":20}}]}";
  if (strstr(p, "with_watch_providers=77&")) {
    static char b[600];
    snprintf(b, sizeof b, "{\"page\":1,\"total_pages\":9,\"results\":[");
    for (int i = 0; i < 9; i++)
      snprintf(b + strlen(b), sizeof b - strlen(b), "%s{\"id\":%d,\"title\":\"x\"}", i ? "," : "", 700 + i);
    return strcat(b, "]}");
  }
  if (!strncmp(p, "/movie/70", 9)) {
    static char b[40];
    snprintf(b, sizeof b, "{\"imdb_id\":\"tt000070%.1s\"}", p + 9);
    return b;
  }
  if (!strncmp(p, "/discover/movie", 15))
    return "{\"page\":1,\"total_pages\":3,\"results\":["
           "{\"id\":10,\"title\":\"Uno\",\"poster_path\":\"/a.jpg\",\"backdrop_path\":\"/b.jpg\","
           "\"overview\":\"Una.\",\"release_date\":\"2025-04-01\"},"
           "{\"id\":11,\"title\":\"No IMDb\"},{\"id\":12,\"title\":\"Dos\",\"release_date\":\"\"}]}";
  if (!strncmp(p, "/discover/tv", 12))
    return "{\"page\":1,\"total_pages\":1,\"results\":[{\"id\":10,\"name\":\"Serie\",\"first_air_date\":\"2020-01-01\"}]}";
  if (!strcmp(p, "/movie/10/external_ids"))
    return "{\"imdb_id\":\"tt0000010\"}";
  if (!strcmp(p, "/movie/12/external_ids"))
    return "{\"imdb_id\":\"tt12345678\"}";
  if (!strcmp(p, "/tv/10/external_ids"))
    return "{\"imdb_id\":\"tt0000099\"}";
  return "{\"imdb_id\":null}";
}
static int mostOut; /* ids out at once */
static void answers(void) { /* the last asked first */
  while (nq > 0) {
    int out = 0;
    for (int i = 0; i < nq; i++)
      out += strstr(q[i].path, "external_ids") != NULL;
    mostOut = out > mostOut ? out : mostOut;
    int i = --nq;
    int st = down                                            ? 0
             : noIds && strstr(q[i].path, "external_ids")    ? 0
             : busy && strstr(q[i].path, "/12/external_ids") ? 429
                                                             : 200;
    const char *b = st == 200 ? body(q[i].path) : "";
    q[i].cb(st, (const unsigned char *)b, strlen(b), q[i].ud);
  }
}
static void forget(int tmdb) { /* its IMDb id is not known any more */
  for (int i = 0; i < nids; i++)
    if (ids[i].tmdb == tmdb)
      ids[i].tmdb = 1 << 30;
}
static int calls, counted, more;
static char got[400];
static void on_metas(const cJSON *m, int n, int mo, void *ud) {
  const cJSON *i;
  calls++;
  counted = n;
  more = mo;
  snprintf(got, sizeof got, "%s", m ? "" : "none");
  cJSON_ArrayForEach(i, m)
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s/%s/%s ", cJSON_GetObjectItem(i, "type")->valuestring,
             cJSON_GetObjectItem(i, "id")->valuestring, cJSON_GetObjectItem(i, "releaseInfo")->valuestring);
}
static void ask(const char *url) {
  calls = 0;
  services_catalog(url, on_metas, NULL);
  answers();
  CHECK(calls == 1);
}

int main(void) {
  static Service s[SERVICES_LIST];
  /* a few until TMDB's list is in; then the region's, the shops and the shelves of others left out */
  unsigned g = services_gen();
  CHECK(services_list(s, SERVICES_LIST) == 3 && s[0].id == 8 && !s[0].on);
  answers();
  CHECK(services_gen() != g);
  int n = services_list(s, SERVICES_LIST);
  CHECK(n == 4 && s[0].id == 8 && s[1].id == 119 && s[2].id == 337 && s[3].id == 283);
  CHECK(!strcmp(s[1].name, "Prime Video") && s[1].id == 119); /* (the number it has in this region) */
  CHECK(!strcmp(s[2].name, "Disney+"));
  /* the addon: none while nothing is ticked, else after the account's own, which are not copied */
  cJSON *acct = cJSON_Parse("[{\"transportUrl\":\"https://a/manifest.json\",\"manifest\":{\"id\":\"a\"}}]");
  CHECK(services_merge(acct) == acct && services_merge(NULL) == NULL);
  CHECK(services_set(&s[1], 1) && services_set(&s[0], 1));
  cJSON *l = services_merge(acct);
  CHECK(cJSON_GetArraySize(l) == 2 && l->child->child == acct->child->child && services_merge(acct) == l);
  const cJSON *cats = cJSON_GetObjectItem(cJSON_GetObjectItem(l->child->next, "manifest"), "catalogs");
  CHECK(cJSON_GetArraySize(cats) == 4 && !strcmp(cJSON_GetObjectItem(cats->child, "name")->valuestring, "Prime Video"));
  CHECK(!strcmp(cJSON_GetObjectItem(cats->child->next, "type")->valuestring, "series"));
  CHECK(cJSON_GetArraySize(services_merge(NULL)) == 1);
  CHECK(cJSON_GetArraySize(acct) == 1);
  cJSON_Delete(acct);
  acct = cJSON_Parse("[{\"transportUrl\":\"https://b/manifest.json\"},{\"transportUrl\":\"https://c/manifest.json\"}]");
  l = services_merge(acct);
  CHECK(cJSON_GetArraySize(l) == 3 && l->child->child == acct->child->child);
  hasKey = 0;
  CHECK(services_merge(acct) == acct);
  hasKey = 1;
  /* one the region does not list stays, first, so it can be taken off */
  region = "IN";
  Service gone = { .id = 307, .name = "Globoplay" };
  CHECK(services_set(&gone, 1));
  region = "ES";
  n = services_list(s, SERVICES_LIST);
  answers();
  n = services_list(s, SERVICES_LIST);
  CHECK(n == 5 && s[0].id == 307 && s[0].on && s[1].on && s[2].on && !s[3].on);
  CHECK(services_set(&s[0], 0) && services_list(s, SERVICES_LIST) == 4);
  /* a service with another number in another region: the ticked one takes it, and keeps its place */
  region = "US";
  services_list(s, SERVICES_LIST);
  answers();
  n = services_list(s, SERVICES_LIST);
  CHECK(n == 4 && s[0].id == 9 && s[0].on);
  CHECK((int)cJSON_GetObjectItem(peek()->child, "id")->valuedouble == 9 && cJSON_GetArraySize(peek()) == 2);
  region = "ES";
  services_list(s, SERVICES_LIST);
  answers();
  CHECK((int)cJSON_GetObjectItem(peek()->child, "id")->valuedouble == 119);
  /* a row: IMDb's ids, those without one left out but counted */
  CHECK(services_is("services://tmdb/catalog/movie/8.json") && !services_is("https://a/catalog/movie/8.json"));
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(!strcmp(got, "movie/tt0000010/2025 movie/tt12345678/ ") && counted == 3 && more);
  CHECK(strstr(lastRow, "watch_region=ES") && strstr(lastRow, "with_watch_providers=8&") &&
        strstr(lastRow, "monetization_types=flatrate") && strstr(lastRow, "page=1"));
  int r = nreq;
  ask("services://tmdb/catalog/movie/8.json"); /* the same day: not asked again */
  CHECK(nreq == r && counted == 3 && more && strstr(got, "tt0000010"));
  /* an id that nobody answered for: the row comes without that title, and is not kept so */
  busy = 1;
  nasked = 0;
  region = "PT";
  forget(12);
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(!strcmp(got, "movie/tt0000010/2025 ") && counted == 3 && nasked == 2);
  busy = 0;
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(!strcmp(got, "movie/tt0000010/2025 movie/tt12345678/ "));
  busy = 1; /* with a whole one of another day, that one */
  forget(12);
  for (int i = 0; i < nkept; i++)
    kept[i].old = 1;
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(!strcmp(got, "movie/tt0000010/2025 movie/tt12345678/ "));
  busy = 0;
  region = "ES";
  ask("services://tmdb/catalog/movie/8.json");
  /* a later day asks for the list, and for no id it knows; a series' number is not a film's */
  for (int i = 0; i < nkept; i++)
    kept[i].old = 1;
  nasked = 0;
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(nreq > r && nasked == 1);
  ask("services://tmdb/catalog/series/8.json");
  CHECK(!strcmp(got, "series/tt0000099/2020 ") && !more);
  ask("services://tmdb/catalog/movie/8/skip=20.json");
  CHECK(strstr(lastRow, "page=2"));
  /* no answer: yesterday's, or nothing */
  for (int i = 0; i < nkept; i++)
    kept[i].old = 1;
  down = 1;
  ask("services://tmdb/catalog/movie/8.json");
  CHECK(strstr(got, "tt0000010"));
  ask("services://tmdb/catalog/movie/119.json");
  CHECK(!strcmp(got, "none"));
  ask("services://tmdb/catalog/nonsense");
  CHECK(!strcmp(got, "none"));
  /* the list that did not come is asked again a minute later, not before */
  region = "FR";
  r = nreq;
  CHECK(services_list(s, SERVICES_LIST) >= 3 && nreq == r + 2);
  answers();
  down = 0;
  services_list(s, SERVICES_LIST);
  CHECK(nreq == r + 2);
  againAt = 0;
  services_list(s, SERVICES_LIST);
  CHECK(nreq == r + 4);
  answers();
  CHECK(services_list(s, SERVICES_LIST) >= 4 && nreq == r + 4);
  /* another profile's tick with another region's number: right at the next look, and in the rows */
  region = "ES";
  services_list(s, SERVICES_LIST);
  answers();
  for (int i = 0; i < 2; i++) {
    store_set_node(SERVICES_KEY, cJSON_Parse("[{\"id\":9,\"name\":\"Prime Video\"}]"));
    if (i)
      services_merge(acct);
    else
      CHECK(services_list(s, SERVICES_LIST) == 4);
    CHECK((int)cJSON_GetObjectItem(peek()->child, "id")->valuedouble == 119);
  }
  /* the ids are asked a few at a time, and once for a title two rows have */
  mostOut = nasked = calls = 0;
  services_catalog("services://tmdb/catalog/movie/77.json", on_metas, NULL);
  services_catalog("services://tmdb/catalog/movie/77/skip=20.json", on_metas, NULL);
  answers();
  CHECK(calls == 2 && nasked == 9 && mostOut == IDS_FLY && strstr(got, "tt0000708") && counted == 9);
  /* a page nobody answered the ids of is none, not an empty one */
  for (int i = 0; i < 9; i++)
    forget(700 + i);
  noIds = 1;
  ask("services://tmdb/catalog/movie/77/skip=40.json");
  CHECK(!strcmp(got, "none"));
  noIds = 0;
  ask("services://tmdb/catalog/movie/77/skip=40.json");
  CHECK(counted == 9 && strstr(got, "tt0000700"));
  /* no more than fit */
  for (int i = 0; i < 30; i++) {
    Service x = { .id = 1000 + i, .name = "x" };
    services_set(&x, 1);
  }
  CHECK(cJSON_GetArraySize(peek()) == SERVICES_MAX);
  cJSON_Delete(acct);
  if (fails)
    printf("%d failed\n", fails);
  return fails != 0;
}
