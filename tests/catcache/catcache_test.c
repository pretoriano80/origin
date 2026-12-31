/* A catalogue row with a copy on disk: the copy shows at once, and the addon is asked only when an answer could
   replace it (the copy is older than the addon's own cacheMaxAge, 12 h where it names none, 15 min at least). An error
   card is shown and never kept, and a page that is no answer is not the end of a list. */
#include "core/addons.h"
#include "core/net.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/stremio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long copyAge = -1, hintAge; /* -1: no copy on disk; the addon's cacheMaxAge, 0: none */
static int asked, shown, written;
static char lastName[80], hintWritten[24];
static const char *kept = "Kept", *says; /* the title on disk; the answer, NULL: one new title */
static int status = 200;
static long headerAge = -1; /* the answer's Cache-Control, -1: none */
static char slim[2000], firstId[64];
static NetCb pendCb;
static void *pendUd;
cJSON *store_branch(const char *key, int create) {
  (void)key;
  (void)create;
  return NULL;
}
cJSON *store_node(const char *key) {
  (void)key;
  return NULL;
}
const char *store_get(const char *key, const char *fallback) {
  (void)key;
  return fallback;
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
/* Live TV playlists (core/iptv_lists.c, not linked): no playlist rows here */
int iptv_is_def(const char *url) {
  (void)url;
  return 0;
}
void iptv_catalog(const char *url, int skip, int n, int first, void (*cb)(ItemList *list, int more, void *ud),
                  void *ud) {
  (void)url, (void)skip, (void)n, (void)first, (void)cb, (void)ud;
}
const char *T(const char *en) {
  return en;
}
unsigned SDL_GetTicks(void) {
  return 0;
}
int anime_map_alid(const char *imdb) {
  (void)imdb;
  return 0;
}
int app_anime_on(void) {
  return 0;
}
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  (void)maxAge;
  char b[256];
  if (!strncmp(key, "cah:", 4))
    snprintf(b, sizeof b, "%ld", hintAge);
  else if (copyAge >= 0)
    snprintf(b, sizeof b, "[{\"id\":\"%s\",\"type\":\"movie\",\"name\":\"%s\"}]",
             strcmp(kept, "Kept") ? "error:limit" : "tt0000001", kept);
  else
    return NULL;
  *len = strlen(b);
  return (unsigned char *)strdup(b);
}
int cache_file(const char *key, long maxAge, char *path, size_t cap) {
  (void)key;
  (void)path;
  (void)cap;
  return copyAge >= 0 && !(maxAge > 0 && copyAge > maxAge);
}
void cache_write(const char *key, const unsigned char *data, size_t n) {
  if (!strncmp(key, "cat:", 4) || !strncmp(key, "catv:", 5)) {
    written++;
    snprintf(slim, sizeof slim, "%.*s", (int)n, (const char *)data);
  }
  if (!strncmp(key, "cah:", 4))
    snprintf(hintWritten, sizeof hintWritten, "%.*s", (int)n, (const char *)data);
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
static char askedUrl[600];
long net_answer_age(void) {
  return headerAge;
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  snprintf(askedUrl, sizeof askedUrl, "%s", url);
  asked++;
  pendCb = cb;
  pendUd = ud;
  return 1;
}
static void on_row(ItemList *l, int cached, void *ud) {
  (void)cached;
  (void)ud;
  if (l) {
    shown++;
    snprintf(lastName, sizeof lastName, "%s", l->n ? l->items[0].name : "");
    snprintf(firstId, sizeof firstId, "%s", l->n ? l->items[0].id : "");
  }
  itemlist_free(l);
}
static int partN, partTotal;
static void on_part(ItemList *l, int more, void *ud) {
  partN = l ? l->n : -1;
  partTotal = l ? l->total : -1;
  (void)more;
  on_row(l, 0, ud);
}
/* a category sent in one piece, longer than what is taken at once: the next part of the same address; a page of one
   that pages has its own */
static void parts(void) {
  enum { ALL = 2500 };
  char *b = malloc(ALL * 40 + 40), *p = b;
  p += sprintf(p, "{\"metas\":[");
  for (int i = 0; i < ALL; i++)
    p += sprintf(p, "%s{\"id\":\"ch:%d\",\"type\":\"tv\"}", i ? "," : "", i);
  strcpy(p, "]}");
  CatalogDef d = { .url = "https://addon.test/catalog/tv/all.json",
                   .path = "https://addon.test/catalog/tv/all",
                   .type = "tv" };
  static const int from[] = { 0, 1000, 2000, 3000 }, n[] = { 1000, 1000, 500, 0 };
  for (int i = 0; i < 4; i++) {
    char want[20];
    sb_catalog_part(&d, 0, from[i], on_part, NULL);
    assert(!strcmp(askedUrl, d.url));
    pendCb(200, (const unsigned char *)b, strlen(b), pendUd);
    snprintf(want, sizeof want, "ch:%d", from[i]);
    if (!n[i])
      want[0] = 0;
    assert(partN == n[i] && partTotal == ALL && !strcmp(firstId, want));
  }
  d.skip = 1;
  sb_catalog_part(&d, 500, 1000, on_part, NULL);
  assert(!strcmp(askedUrl, "https://addon.test/catalog/tv/all/skip=500.json"));
  pendCb(200, (const unsigned char *)b, strlen(b), pendUd);
  assert(partN == 1000 && !strcmp(firstId, "ch:1000"));
  free(b);
}
static void row(void) {
  asked = shown = written = 0;
  hintWritten[0] = 0;
  pendCb = NULL;
  sb_catalog_url("https://addon.test/catalog/movie/top.json", "movie", 16, on_row, NULL);
  if (pendCb) {
    const char *b = says ? says : "{\"metas\":[{\"id\":\"tt0000002\",\"type\":\"movie\",\"name\":\"New\"}]}";
    pendCb(status, (const unsigned char *)b, strlen(b), pendUd);
  }
}
/* a further page: how many titles it gave, -1 for no answer */
static int pageGot;
static void on_page(ItemList *l, int more, void *ud) {
  (void)more;
  (void)ud;
  pageGot = l ? l->n : -1;
  itemlist_free(l);
}
static int page(int st, const char *b) {
  CatalogDef d = { .type = "movie", .path = "https://addon.test/catalog/movie/top", .skip = 1 };
  sb_catalog_page(&d, 20, on_page, NULL);
  pendCb(st, (const unsigned char *)b, strlen(b), pendUd);
  return pageGot;
}
static int notice(const char *id, const char *name, int alone) {
  Item it = { 0 };
  snprintf(it.id, sizeof it.id, "%s", id);
  snprintf(it.name, sizeof it.name, "%s", name);
  return sb_item_notice(&it, alone);
}

int main(void) {
  copyAge = -1; /* no copy: asked, shown and kept */
  row();
  assert(asked == 1 && shown == 1 && written == 1);
  copyAge = 3600; /* an hour old: the copy is the answer, nothing asked */
  row();
  assert(asked == 0 && shown == 1 && written == 0);
  copyAge = 86400; /* a day old, the addon holds its lists 2 days: the copy is the answer */
  hintAge = 2 * 86400;
  row();
  assert(asked == 0 && shown == 1);
  hintAge = 0; /* a day old: the copy shows, the answer replaces it */
  row();
  assert(asked == 1 && shown == 2 && written == 1);

  /* the addon holds its lists for less than 12 h: asked again after that time, but not on every visit */
  hintAge = 3600;
  copyAge = 3000;
  row();
  assert(asked == 0 && shown == 1);
  copyAge = 4000;
  row();
  assert(asked == 1 && shown == 2 && written == 1);
  hintAge = 5; /* (as an older version wrote it down) */
  copyAge = 600;
  row();
  assert(asked == 0);
  copyAge = 1000;
  row();
  assert(asked == 1 && written == 1);
  hintAge = 0; /* what it says is kept: nothing, or a time */
  copyAge = -1;
  row();
  assert(!strcmp(hintWritten, "0"));
  says = "{\"metas\":[{\"id\":\"tt2\",\"name\":\"New\"}],\"cacheMaxAge\":0}";
  row();
  assert(!strcmp(hintWritten, "900"));
  says = "{\"metas\":[{\"id\":\"tt2\",\"name\":\"New\"}],\"cacheMaxAge\":7200}";
  row();
  assert(!strcmp(hintWritten, "7200"));
  headerAge = 3600; /* the answer's own word comes before the header's, which counts where there is none */
  row();
  assert(!strcmp(hintWritten, "7200"));
  says = NULL;
  row();
  assert(!strcmp(hintWritten, "3600"));
  headerAge = 0;
  row();
  assert(!strcmp(hintWritten, "900"));
  headerAge = 30 * 86400; /* a header never makes a row older than the 12 hours */
  row();
  assert(!strcmp(hintWritten, "0"));
  headerAge = -1;

  /* an error card in place of the titles: shown, not kept; the kept titles stay, and a kept card is no copy */
  says = "{\"metas\":[{\"id\":\"error:limit\",\"name\":\"Rate limit reached, try again in 1 minute\"}]}";
  row();
  assert(asked == 1 && shown == 1 && !written && !strncmp(lastName, "Rate", 4));
  copyAge = 86400;
  row();
  assert(asked == 1 && shown == 1 && !written && !strcmp(lastName, "Kept"));
  says = NULL;
  kept = "Rate limit reached";
  copyAge = 60;
  row();
  assert(asked == 1 && shown == 1 && written == 1 && !strcmp(lastName, "New"));
  assert(notice("x:1", "Service unavailable", 1) && !notice("x:1", "Service unavailable", 0));
  assert(!notice("tt0111", "The Error", 1) && !notice("x:1", "Terror", 1) && !notice("terror:1", "A film", 0));

  /* a login page or a page cut short is no answer; no titles, or a 404, is the end */
  assert(page(200, "{\"metas\":[{\"id\":\"tt2\",\"name\":\"New\"}]}") == 1);
  assert(page(200, "<html>Please log in</html>") == -1 && page(200, "{\"metas\":[{\"id\":\"tt2\",\"na") == -1);
  assert(page(200, "{\"metas\":[]}") == 0 && page(404, "nothing") == 0 && page(503, "busy") == -1);
  { /* a channel with a whole address for its id: a stand-in on the card, the id itself in the copy on disk, and that
       copy gives the same card */
    static const char id[] = "cnc:VGFtaWxVbHRyYVByb3ZpZGVyOjpodHRwczovL3R2LmV4YW1wbGUubmV0L2NoYW5uZWxzL29uZQ==";
    char b[400], was[64];
    copyAge = -1;
    sb_catalog_url("https://addon.test/catalog/tv/all.json", "tv", 16, on_row, NULL);
    snprintf(b, sizeof b, "{\"metas\":[{\"id\":\"%s\",\"type\":\"tv\",\"name\":\"One\"}]}", id);
    pendCb(200, (const unsigned char *)b, strlen(b), pendUd);
    assert(firstId[0] && strcmp(firstId, id) && !strncmp(firstId, "cnc:", 4));
    assert(strstr(slim, id) && !strstr(slim, firstId));
    char *full = addon_id_full(firstId);
    assert(full && !strcmp(full, id));
    free(full);
    snprintf(was, sizeof was, "%s", firstId);
    Item it;
    cJSON *l = cJSON_Parse(slim);
    sb_fill_item(&it, cJSON_GetArrayItem(l, 0), "tv");
    cJSON_Delete(l);
    assert(!strcmp(it.id, was));
  }
  { /* the table is full and the row's first channel is the oldest in it: the one after it pushes its id out. The row
       shows; its copy on disk would have the stand-in, and is not written */
    char one[100], two[100], b[500], s[64];
    snprintf(one, sizeof one, "cnc:one%080d", 1);
    snprintf(two, sizeof two, "cnc:two%080d", 2);
    for (int i = 0; i < 17000; i++) {
      snprintf(b, sizeof b, "cnc:%080d", i);
      addon_id_short(i == 616 ? one : b, s, sizeof s); /* (17000 - 16384: the oldest left) */
    }
    written = shown = 0;
    sb_catalog_url("https://addon.test/catalog/tv/full.json", "tv", 16, on_row, NULL);
    snprintf(b, sizeof b, "{\"metas\":[{\"id\":\"%s\",\"type\":\"tv\"},{\"id\":\"%s\",\"type\":\"tv\"}]}", one, two);
    pendCb(200, (const unsigned char *)b, strlen(b), pendUd);
    assert(shown == 1 && addon_id_lost(firstId) && !written);
    /* asked again, both are known: kept */
    sb_catalog_url("https://addon.test/catalog/tv/full.json", "tv", 16, on_row, NULL);
    pendCb(200, (const unsigned char *)b, strlen(b), pendUd);
    assert(written == 1 && strstr(slim, one) && strstr(slim, two));
  }
  parts();
  puts("catalogue copy passed");
  return 0;
}
