/* Movie collections for Search (core/tmcol.c) with TMDB stood in for: the cards a query gets, and a collection's films
   in release order with their IMDb ids, whatever order TMDB's answers come back in. */
#include "core/net.h"
#include "core/tmcol.h"
#include "core/tmdb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c)                                            \
  do {                                                      \
    if (!(c)) {                                             \
      fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                              \
    }                                                       \
  } while (0)

/* ---- the stand-ins: requests are kept, then answered last first ---- */
static int noKey;
static struct {
  char path[160];
  NetCb cb;
  void *ud;
} q[TMCOL_MAX_FILMS + 8];
static int nq;
static char lastPath[160];
unsigned tmdb_request(const char *path, NetCb cb, void *ud) {
  if (noKey)
    return 0;
  snprintf(lastPath, sizeof lastPath, "%s", path);
  snprintf(q[nq].path, sizeof q[nq].path, "%s", path);
  q[nq].cb = cb;
  q[nq].ud = ud;
  return (unsigned)++nq;
}
cJSON *net_json(const unsigned char *body) {
  return body ? cJSON_Parse((const char *)body) : NULL;
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
#define BIG (TMCOL_MAX_FILMS + 8)
static const char *body_for(const char *path) {
  if (strstr(path, "/search/collection"))
    return "{\"results\":[{\"id\":1241,\"name\":\"Harry Potter Collection\",\"poster_path\":\"/p1.jpg\","
           "\"overview\":\"Wizards.\"},"
           "{\"id\":0,\"name\":\"Bad id\"},{\"id\":77,\"name\":\"\"},{\"id\":9,\"name\":\"Harry Brown\"},"
           "{\"id\":10,\"name\":\"A third\"}]}";
  if (strstr(path, "/collection/1241"))
    return "{\"parts\":[{\"id\":675,\"title\":\"Order of the Phoenix\",\"release_date\":\"2007-07-08\","
           "\"poster_path\":\"/c.jpg\"},"
           "{\"id\":671,\"title\":\"Philosopher's Stone\",\"release_date\":\"2001-11-16\",\"poster_path\":\"/a.jpg\"},"
           "{\"id\":9999,\"title\":\"Unannounced\",\"release_date\":\"\"},"
           "{\"id\":672,\"title\":\"Chamber of Secrets\",\"release_date\":\"2002-11-13\"},"
           "{\"id\":5555,\"title\":\"No IMDb id\",\"release_date\":\"2003-01-01\"}]}";
  if (strstr(path, "/collection/500")) { /* more films than a page lists, TMDB's latest first */
    static char b[8192];
    size_t o = (size_t)snprintf(b, sizeof b, "{\"parts\":[");
    for (int i = 0; i < BIG; i++)
      o += (size_t)snprintf(b + o, sizeof b - o, "%s{\"id\":%d,\"title\":\"Film %d\",\"release_date\":\"%d-01-01\"}",
                            i ? "," : "", 100 + i, i, 2050 - i);
    snprintf(b + o, sizeof b - o, "]}");
    return b;
  }
  int big;
  if (sscanf(path, "/movie/%d/", &big) == 1 && big >= 100 && big < 100 + BIG) {
    static char b[64];
    snprintf(b, sizeof b, "{\"imdb_id\":\"tt%07d\"}", big);
    return b;
  }
  if (strstr(path, "/movie/675/")) return "{\"imdb_id\":\"tt0373889\"}";
  if (strstr(path, "/movie/671/")) return "{\"imdb_id\":\"tt0241527\"}";
  if (strstr(path, "/movie/672/")) return "{\"imdb_id\":\"tt0295297\"}";
  if (strstr(path, "/movie/9999/")) return "{\"imdb_id\":\"tt9999999\"}";
  if (strstr(path, "/movie/5555/")) return "{\"imdb_id\":null}";
  return "{}";
}
static void answer_n(int st, int max) { /* the last asked first: the answers do not come in the order they were sent */
  while (nq > 0 && max-- > 0) {
    int i = --nq;
    const char *b = st == 200 ? body_for(q[i].path) : "";
    q[i].cb(st, (const unsigned char *)b, strlen(b), q[i].ud);
  }
}

static void answer_all(int st) {
  answer_n(st, 1000);
}
static ItemList *got;
static int calls;
static void on_list(ItemList *l, void *ud) {
  (void)ud;
  calls++;
  got = l;
}

static void test_search(void) {
  calls = 0;
  got = NULL;
  unsigned id = tmcol_search("harry potter & co", "es", on_list, NULL);
  CHECK(id != 0);
  CHECK(strstr(lastPath, "query=harry%20potter%20%26%20co"));
  CHECK(strstr(lastPath, "language=es"));
  answer_all(200);
  CHECK(calls == 1 && got);
  CHECK(got && got->n == 2); /* the unusable ones skipped, then at most TMCOL_MAX_CARDS */
  if (got && got->n == 2) {
    CHECK(tmcol_is(&got->items[0]));
    CHECK(tmcol_tmdb_id(&got->items[0]) == 1241);
    CHECK(!strcmp(got->items[0].name, "Harry Potter Collection"));
    CHECK(!strcmp(got->items[0].poster, "https://image.tmdb.org/t/p/w342/p1.jpg"));
    CHECK(got->items[1].poster[0] == 0);
    CHECK(tmcol_tmdb_id(&got->items[1]) == 9);
  }
  itemlist_free(got);
  /* a failed answer: NULL, still one call */
  calls = 0;
  got = NULL;
  tmcol_search("x", "en", on_list, NULL);
  answer_all(500);
  CHECK(calls == 1 && got == NULL);
  /* a cancelled one calls nothing */
  calls = 0;
  tmcol_search("x", "en", on_list, NULL);
  answer_all(-1);
  CHECK(calls == 0);
  /* a language that is not a code is not sent as one */
  tmcol_search("x", "e&n=1", on_list, NULL);
  CHECK(strstr(lastPath, "language=en&"));
  answer_all(-1);
  /* no key: nothing asked */
  noKey = 1;
  CHECK(tmcol_search("x", "en", on_list, NULL) == 0);
  noKey = 0;
}
static void test_open(void) {
  calls = 0;
  got = NULL;
  tmcol_open(1241, "pt-BR", on_list, NULL);
  CHECK(strstr(lastPath, "/collection/1241?language=pt-BR"));
  CHECK(nq == 1);
  answer_n(200, 1); /* the collection; its films' id lookups are asked now */
  CHECK(nq == 5);
  CHECK(calls == 0);
  answer_all(200);
  CHECK(calls == 1 && got);
  CHECK(got && got->n == 4); /* the film with no IMDb id is left out */
  if (got && got->n == 4) {
    CHECK(!strcmp(got->items[0].id, "tt0241527") && !strcmp(got->items[0].type, "movie"));
    CHECK(!strcmp(got->items[0].name, "Philosopher's Stone"));
    CHECK(!strcmp(got->items[0].metaLine, "2001"));
    CHECK(!strcmp(got->items[0].poster, "https://image.tmdb.org/t/p/w342/a.jpg"));
    CHECK(!strcmp(got->items[1].id, "tt0295297") && got->items[1].poster[0] == 0);
    CHECK(!strcmp(got->items[2].id, "tt0373889"));
    CHECK(!strcmp(got->items[3].id, "tt9999999") && got->items[3].metaLine[0] == 0); /* undated: last */
    CHECK(!tmcol_is(&got->items[0]));
  }
  itemlist_free(got);
  /* more films than a page lists: the earliest ones, earliest first, whatever order TMDB sent them in */
  calls = 0;
  got = NULL;
  tmcol_open(500, "en", on_list, NULL);
  answer_n(200, 1);
  CHECK(nq == TMCOL_MAX_FILMS);
  answer_all(200);
  CHECK(calls == 1 && got && got->n == TMCOL_MAX_FILMS);
  if (got && got->n == TMCOL_MAX_FILMS) {
    char want[16];
    snprintf(want, sizeof want, "tt%07d", 100 + BIG - 1);
    CHECK(!strcmp(got->items[0].id, want)); /* the earliest */
    snprintf(want, sizeof want, "tt%07d", 100 + BIG - TMCOL_MAX_FILMS);
    CHECK(!strcmp(got->items[TMCOL_MAX_FILMS - 1].id, want)); /* the latest kept: the 8 latest left out */
    int sorted = 1;
    for (int i = 1; i < got->n; i++)
      sorted = sorted && strcmp(got->items[i - 1].metaLine, got->items[i].metaLine) < 0;
    CHECK(sorted);
  }
  itemlist_free(got);
  /* TMDB does not answer: NULL once */
  calls = 0;
  got = NULL;
  tmcol_open(1241, "en", on_list, NULL);
  answer_all(0);
  CHECK(calls == 1 && got == NULL);
  /* no key: NULL at once */
  calls = 0;
  noKey = 1;
  tmcol_open(1241, "en", on_list, NULL);
  noKey = 0;
  CHECK(calls == 1 && got == NULL);
}
static void test_ids(void) {
  Item it;
  memset(&it, 0, sizeof it);
  snprintf(it.id, sizeof it.id, "tmcol:42");
  CHECK(tmcol_tmdb_id(&it) == 0); /* not a collection card until its type says so */
  snprintf(it.type, sizeof it.type, "collection");
  CHECK(tmcol_tmdb_id(&it) == 42);
  CHECK(tmcol_is(&it));
  snprintf(it.id, sizeof it.id, "tt7654321"); /* an addon's title that says "collection": a title, not a card */
  CHECK(!tmcol_is(&it));
  snprintf(it.id, sizeof it.id, "tmcol:4x");
  CHECK(tmcol_tmdb_id(&it) == 0);
  snprintf(it.id, sizeof it.id, "tt1234567");
  CHECK(tmcol_tmdb_id(&it) == 0);
  CHECK(!tmcol_is(NULL));
}
/* itemlist_free is stremio.c's; the same two lines */
void itemlist_free(ItemList *l) {
  if (l) {
    free(l->items);
    free(l);
  }
}
int main(void) {
  test_ids();
  test_search();
  test_open();
  if (fails) {
    fprintf(stderr, "%d failed\n", fails);
    return 1;
  }
  puts("tmcol: ok");
  return 0;
}
