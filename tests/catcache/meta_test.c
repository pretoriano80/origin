/* Who gives a title's details (sb_meta): the addons in their order, Cinemeta last when the viewer wants it so, and what
   the old addons gave asked again once they change. */
#include "core/net.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/stremio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static cJSON *addons, *kv;
void store_touch_lazy(void) {}
void nv_push_soon(void) {}
unsigned store_serial(void) {
  return 1;
}
cJSON *store_branch(const char *key, int create) {
  (void)key;
  (void)create;
  return NULL;
}
cJSON *store_node(const char *key) {
  return !strcmp(key, "addons") ? addons : NULL;
}
const char *store_get(const char *key, const char *fallback) {
  const cJSON *v = cJSON_GetObjectItem(kv, key);
  return v ? v->valuestring : fallback;
}
void store_set(const char *key, const char *val) {
  cJSON_DeleteItemFromObject(kv, key);
  cJSON_AddStringToObject(kv, key, val);
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
int iptv_is_id(const char *id) {
  return !strncmp(id, "iptv:", 5);
}
int iptv_allowed(const char *id) {
  (void)id;
  return 1;
}
unsigned iptv_meta_rev(void) {
  return 1;
}
cJSON *iptv_meta(const char *id) {
  (void)id;
  return NULL;
}
void audiolang_alias(const char *id, const char *imdb) {
  (void)id;
  (void)imdb;
}
unsigned SDL_GetTicks(void) {
  return 1000;
}
double app_now(void) {
  return 1;
}
/* the copy on disk: one title's, so many seconds old */
static long copyAge = -1;
static char copy[400];
int cache_file(const char *key, long maxAge, char *path, size_t cap) {
  (void)key;
  snprintf(path, cap, "copy");
  return copyAge >= 0 && !(maxAge > 0 && copyAge > maxAge);
}
int cache_known(const char *key, long maxAge) {
  char p[8];
  return cache_file(key, maxAge, p, sizeof p);
}
void cache_write(const char *key, const unsigned char *data, size_t n) {
  (void)key;
  snprintf(copy, sizeof copy, "%.*s", (int)n, (const char *)data);
  copyAge = 0;
}
unsigned net_file(const char *path, NetCb cb, void *ud) {
  (void)path;
  cb(200, (const unsigned char *)copy, strlen(copy), ud);
  return 1;
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
static int asked, late; /* late: the answers wait for the test */
static const char *without = ""; /* the host with no details for the title */
static char pendUrl[200];
static NetCb pendCb;
static void *pendUd;
static void answer(const char *url, NetCb cb, void *ud) {
  char host[40], b[200];
  snprintf(host, sizeof host, "%.*s", (int)strcspn(url + 8, "/"), url + 8);
  snprintf(b, sizeof b, "{\"meta\":{\"id\":\"tt1\",\"name\":\"%s\"},\"cacheMaxAge\":14400}", host);
  if (!strcmp(host, without))
    cb(404, (const unsigned char *)"", 0, ud);
  else
    cb(200, (const unsigned char *)b, strlen(b), ud);
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  asked++;
  if (late) {
    snprintf(pendUrl, sizeof pendUrl, "%s", url);
    pendCb = cb;
    pendUd = ud;
  } else
    answer(url, cb, ud);
  return 1;
}
unsigned net_get_bg_max(const char *url, int ms, size_t max, NetCb cb, void *ud) {
  (void)ms;
  (void)max;
  return net_get(url, cb, ud);
}
static char from[40];
static int answers;
static void on_meta(cJSON *m, void *ud) {
  (void)ud;
  answers++;
  snprintf(from, sizeof from, "%s", m ? cJSON_GetObjectItem(m, "name")->valuestring : "-");
}
static const char *title(void) {
  asked = answers = 0;
  from[0] = 0;
  sb_meta("movie", "tt1", on_meta, NULL);
  return from;
}
#define AD(host)                                                                      \
  "{\"transportUrl\":\"https://" host "/manifest.json\",\"manifest\":{\"id\":\"" host \
  "\",\"resources\":[\"meta\"],\"types\":[\"movie\"]}}"
#define CINE "v3-cinemeta.strem.io"
static void install(const char *json) {
  cJSON_Delete(addons);
  addons = cJSON_Parse(json);
  sb_meta_addons_changed();
}

int main(void) {
  kv = cJSON_CreateObject();
  addons = cJSON_Parse("[" AD(CINE) "]");
  copyAge = 3600; /* kept by a version before this one */
  snprintf(copy, sizeof copy, "{\"meta\":{\"id\":\"tt1\",\"name\":\"kept\"},\"cacheMaxAge\":14400}");
  assert(!strcmp(title(), "kept") && !asked);
  sb_meta_addons_changed(); /* nothing did: nothing is dropped */
  assert(!strcmp(title(), "kept") && !asked);

  install("[" AD(CINE) "," AD("mine.test") "]"); /* an addon added: what is on disk is older than that */
  assert(sb_meta_choice() && !strcmp(title(), CINE) && asked == 1 && answers == 1);
  store_set("addonMeta", "true"); /* the viewer's own first */
  sb_meta_addons_changed();
  copyAge = 1;
  assert(!strcmp(title(), "mine.test") && asked == 1);
  assert(!strcmp(title(), "mine.test") && !asked); /* in memory */

  without = "mine.test"; /* it does not have the title: Cinemeta fills in */
  install("[" AD(CINE) "," AD("mine.test") "," AD("other.test") "]");
  copyAge = -1;
  assert(!strcmp(title(), "other.test") && asked == 2);
  install("[" AD(CINE) "," AD("mine.test") "]");
  copyAge = -1;
  assert(!strcmp(title(), CINE) && asked == 2);
  without = "";

  late = 1; /* switched while the answer is on its way: the old addon's is not kept */
  install("[" AD(CINE) "]");
  copyAge = -1;
  title();
  assert(!sb_meta_choice() && asked == 1 && !answers);
  install("[" AD("mine.test") "]");
  late = 0;
  answer(pendUrl, pendCb, pendUd);
  assert(answers == 1 && !strcmp(from, "mine.test"));
  assert(!strcmp(title(), "mine.test") && !asked);
  puts("details passed");
  install("[]");
  cJSON_Delete(addons);
  cJSON_Delete(kv);
  return 0;
}
