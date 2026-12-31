/* The remembered stream of a film or episode (sb_remember_stream / sb_resume_stream): a source picked by hand stays
   marked as such, and is given back whatever autoplay leaves out. */
#include "core/anime_addon.h"
#include "core/best.h"
#include "core/nuvio.h"
#include "core/streamid.h"
#include "core/stremio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void best_set_order(const BestOrder *o); /* best.c's pure build */

/* ---- the store: one tree ---- */
static cJSON *root;
static unsigned serial = 1;
cJSON *store_node(const char *key) {
  return cJSON_GetObjectItemCaseSensitive(root, key);
}
int store_set_node(const char *key, cJSON *n) {
  if (store_node(key) != n) {
    cJSON_DeleteItemFromObjectCaseSensitive(root, key);
    cJSON_AddItemToObject(root, key, n);
  }
  serial++;
  return 1;
}
cJSON *store_branch(const char *key, int array) {
  cJSON *n = store_node(key);
  if (!n) {
    n = array ? cJSON_CreateArray() : cJSON_CreateObject();
    store_set_node(key, n);
  }
  return n;
}
const char *store_get(const char *key, const char *fallback) {
  const cJSON *n = store_node(key);
  return cJSON_IsString(n) ? n->valuestring : fallback;
}
unsigned store_serial(void) {
  return serial;
}
/* ---- the rest of the app, as far as the remembered streams ask it ---- */
int iptv_is_id(const char *id) {
  return !strncmp(id, "iptv:", 5);
}
const char *T(const char *en) {
  return en;
}
const char *Tn(const char *en, long n) {
  (void)n;
  return en;
}
const char *T1(const char *en, const char *k, const char *v) {
  (void)k;
  (void)v;
  return en;
}
const TvCaps *best_caps(void) {
  static const TvCaps tv = { .maxRes = 2160 };
  return &tv;
}
double best_net_mbps(void) {
  return 0;
}
int best_stream_hidden(const Stream *s) {
  (void)s;
  return 0;
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
const char *nv_user_key(void) {
  return "";
}
int sb_stream_is_debrid_link(const Stream *s) {
  (void)s;
  return 0;
}

static void play(const char *id, const char *vid, const char *url, int picked) {
  static Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.url, sizeof s.url, "%s", url);
  snprintf(s.addon, sizeof s.addon, "%s", "Addon");
  s.picked = picked;
  sb_remember_stream(id, vid, &s);
}
static int is(const char *id, const char *vid, const char *url, int picked) {
  static Stream s;
  return sb_resume_stream(id, vid, &s) && !strcmp(s.url, url) && s.picked == picked;
}

int main(void) {
  root = cJSON_Parse("{\"user\":{\"_id\":\"me\"},\"addons\":[{\"manifest\":{\"name\":\"Addon\"},"
                     "\"transportUrl\":\"https://addon.invalid/manifest.json\"}]}");
  static Stream s;

  play("tt1", "tt1", "http://film/picked", 1);
  assert(is("tt1", "tt1", "http://film/picked", 1));
  play("tt1", "tt1", "http://film/auto", 0);
  assert(is("tt1", "tt1", "http://film/auto", 0));

  play("tt2", "tt2:1:1", "http://show/picked", 1);
  play("tt2", "tt2:1:2", "http://show/auto", 0);
  assert(is("tt2", "tt2:1:1", "http://show/picked", 1));
  assert(is("tt2", "tt2:1:2", "http://show/auto", 0));

  /* a P2P source picked by hand is still resumed when Stream type says never P2P: that setting is about autoplay */
  BestOrder never;
  best_order_for("picture", "", &never);
  never.stype = best_stype_parse("nop2pdirect");
  best_set_order(&never);
  play("tt3", "tt3:1:1", "p2p://0123456789012345678901234567890123456789/0", 1);
  assert(is("tt3", "tt3:1:1", "p2p://0123456789012345678901234567890123456789/0", 1));
  best_set_order(NULL);

  /* so is one with few seeds, which autoplay leaves out */
  memset(&s, 0, sizeof s);
  snprintf(s.url, sizeof s.url, "%s", "p2p://0123456789012345678901234567890123456789/1");
  snprintf(s.addon, sizeof s.addon, "%s", "Addon");
  snprintf(s.title, sizeof s.title, "%s", "Film 1080p \xf0\x9f\x91\xa4 3");
  s.p2p = s.picked = 1;
  sb_remember_stream("tt4", "tt4", &s);
  assert(is("tt4", "tt4", "p2p://0123456789012345678901234567890123456789/1", 1));
  s.picked = 0;
  sb_remember_stream("tt4", "tt4", &s);
  assert(!sb_resume_stream("tt4", "tt4", &s));

  cJSON_DeleteItemFromArray(store_node("addons"), 0); /* the addon is removed: nothing of it is offered again */
  assert(!sb_resume_stream("tt2", "tt2:1:1", &s));
  cJSON_Delete(root);
  puts("remembered streams: ok");
  return 0;
}
