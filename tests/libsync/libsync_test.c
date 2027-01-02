/* A Stremio account's library coming down and going up (sb_pull_library), against a made-up server that answers when
   the test says so: a large library, a title changed while an answer is on its way, a sign-out in the middle, a device
   clock that is behind, times with a fraction. */
#include "core/net.h"
#include "core/stremio.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL2/SDL_timer.h>

/* ---- the store: one tree ------------------------------------------------------------------------------------ */
static cJSON *root;
static unsigned serial = 1;
static int flushes, saves, lazies; /* writes asked for: at once, a moment later, within a minute */
cJSON *store_node(const char *key) {
  return cJSON_GetObjectItemCaseSensitive(root, key);
}
int store_set_node(const char *key, cJSON *n) {
  cJSON *cur = store_node(key);
  if (cur != n) {
    cJSON_DeleteItemFromObjectCaseSensitive(root, key);
    cJSON_AddItemToObject(root, key, n);
  } else
    saves++;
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
void store_remove(const char *key) {
  cJSON_DeleteItemFromObjectCaseSensitive(root, key);
  serial++;
}
const char *store_get(const char *key, const char *fallback) {
  const cJSON *n = store_node(key);
  return cJSON_IsString(n) ? n->valuestring : fallback;
}
void store_set(const char *key, const char *v) {
  if (!store_get(key, NULL) || strcmp(store_get(key, NULL), v)) /* (the same again: nothing changes, as in the store) */
    store_set_node(key, cJSON_CreateString(v));
}
unsigned store_serial(void) {
  return serial;
}
void store_touch_lazy(void) {
  lazies++;
  serial++;
}
void store_flush(void) {
  flushes++;
}
int store_sign_out(void) {
  return 1;
}
void store_scope_forget(const char *prefix) {
  (void)prefix;
}
/* ---- the rest of the app, as far as the library asks it ------------------------------------------------------ */
int sp_local_only(void) {
  return 0;
}
void sp_forget(void) {}
void sp_keep_scope(cJSON *user) {
  (void)user;
}
int device_kids_active(void) {
  return 0;
}
int iptv_is_id(const char *id) {
  return id && !strncmp(id, "iptv:", 5);
}
int iptv_allowed(const char *channelId) {
  (void)channelId;
  return 1;
}
unsigned iptv_meta_rev(void) {
  return 0;
}
Uint32 SDL_GetTicks(void) {
  static Uint32 t;
  return ++t;
}
const char *T(const char *en) {
  return en;
}
void nv_push_soon(void) {}
void cwother_settle(void) {}
int player_open(void) {
  return 0;
}
int nv_signed_in(void) {
  return 0;
}
int nv_profile_current(void) {
  return 0;
}
const char *nv_user_key(void) {
  return "";
}
const char *nv_email(void) {
  return "";
}
int nv_logout(void) {
  return 0;
}
unsigned nv_lib_sync_age(void) {
  return 0;
}
void nv_sync_addons(void (*cb)(int, void *), void *ud) {
  (void)cb;
  (void)ud;
}
void nv_sync_library(void (*cb)(int, void *), void *ud) {
  (void)cb;
  (void)ud;
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
int cache_known(const char *key, long maxAge) {
  (void)key;
  (void)maxAge;
  return 0;
}
unsigned char *cache_read(const char *key, long maxAge, size_t *n) {
  (void)key;
  (void)maxAge;
  (void)n;
  return NULL;
}
/* ---- the account server: what was asked waits until server_answer ------------------------------------------- */
static cJSON *account; /* id: item */
static struct {
  char path[24];
  cJSON *body;
  NetCb cb;
  void *ud;
} asked[64];
static int nAsked, pages, refuse;
static const char *deadKey; /* the session the server has ended */
static const char *owner = "u1"; /* whose key any other one is */
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud) {
  if (refuse)
    return 0;
  assert(nAsked < 64);
  snprintf(asked[nAsked].path, sizeof asked[0].path, "%s", strrchr(url, '/') + 1);
  asked[nAsked].body = cJSON_Parse(json);
  asked[nAsked].cb = cb;
  asked[nAsked++].ud = ud;
  return 1;
}
static int refused; /* the server does not say whose account it is */
static cJSON *item(const char *id, const char *mtime, double offset) {
  char j[512];
  snprintf(j, sizeof j,
           "{\"_id\":\"%s\",\"name\":\"%s\",\"type\":\"movie\",\"removed\":false,\"temp\":false,"
           "\"_ctime\":\"2020-01-01T00:00:00.000Z\",\"_mtime\":\"%s\",\"state\":{\"timeOffset\":%.3f,"
           "\"duration\":6000000,\"video_id\":\"%s\"}}",
           id, id, mtime, offset, id);
  return cJSON_Parse(j);
}
static const char *addonList; /* the account's addons, as JSON (NULL: an answer without a list) */
static int answer(int status) { /* the oldest question; 0: none */
  if (!nAsked)
    return 0;
  char path[24];
  snprintf(path, sizeof path, "%s", asked[0].path);
  cJSON *body = asked[0].body, *res = cJSON_CreateArray(), *o = cJSON_CreateObject(), *it;
  NetCb cb = asked[0].cb;
  void *ud = asked[0].ud;
  memmove(asked, asked + 1, sizeof asked[0] * (size_t)--nAsked);
  const cJSON *key = cJSON_GetObjectItem(body, "authKey");
  int dead = deadKey && key && !strcmp(key->valuestring, deadKey);
  if (dead)
    ;
  else if (!strcmp(path, "datastoreMeta"))
    cJSON_ArrayForEach(it, account) {
      cJSON *row = cJSON_CreateArray(), *m = cJSON_GetObjectItem(it, "_mtime");
      cJSON_AddItemToArray(row, cJSON_CreateString(it->string));
      cJSON_AddItemToArray(row, cJSON_Duplicate(m, 0));
      cJSON_AddItemToArray(res, row);
    }
  else if (!strcmp(path, "datastoreGet")) {
    pages++;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(body, "ids"))
      cJSON_AddItemToArray(res, cJSON_Duplicate(cJSON_GetObjectItem(account, it->valuestring), 1));
  } else if (!strcmp(path, "datastorePut") && status == 200)
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(body, "changes")) {
      const char *id = cJSON_GetObjectItem(it, "_id")->valuestring;
      cJSON_DeleteItemFromObject(account, id);
      cJSON_AddItemToObject(account, id, cJSON_Duplicate(it, 1));
    }
  if (dead) {
    cJSON_Delete(res);
    res = cJSON_Parse("{\"message\":\"Session does not exist\",\"code\":1}");
  } else if (!strcmp(path, "getUser")) {
    cJSON_Delete(res);
    res = cJSON_CreateObject();
    cJSON_AddStringToObject(res, "_id", owner);
    cJSON_AddStringToObject(res, "email", "a@test");
    if (refused) {
      cJSON_Delete(res);
      res = cJSON_CreateNull();
    }
  }
  cJSON_Delete(body);
  if (!strcmp(path, "addonCollectionGet")) {
    cJSON_Delete(res);
    res = cJSON_CreateObject();
    if (addonList)
      cJSON_AddItemToObject(res, "addons", cJSON_Parse(addonList));
  }
  cJSON_AddItemToObject(o, dead ? "error" : "result", res);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  if (cb)
    cb(status, (const unsigned char *)s, strlen(s), ud);
  free(s);
  return 1;
}
static void answer_all(void) {
  while (answer(200))
    ;
}
static int told, toldChanged, toldAt;
static void on_told(int changed, void *ud) {
  (void)ud;
  told++;
  toldChanged = changed;
  toldAt = cJSON_GetArraySize(store_node("lib"));
}
static void iso(char *out, size_t cap, long ahead) {
  time_t t = time(NULL) + ahead;
  strftime(out, cap, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t));
}
static void sign_in(void) {
  store_set("authKey", "key");
  store_set_node("user", cJSON_Parse("{\"_id\":\"id0\"}"));
  cJSON_Delete(account);
  account = cJSON_CreateObject();
  told = pages = 0;
}
static double st(const cJSON *it, const char *k) {
  return cJSON_GetObjectItem(cJSON_GetObjectItem(it, "state"), k)->valuedouble;
}
static const char *str(const cJSON *it, const char *k) {
  return cJSON_GetObjectItem(it, k)->valuestring;
}

/* 5200 titles, the newest last in the server's list: all of them come, the newest 500 first, and the caller (the
   sign-in's loading) goes on after those */
static void test_large(void) {
  sign_in();
  for (int i = 0; i < 5200; i++) {
    char id[16], mt[32];
    snprintf(id, sizeof id, "tt%07d", i);
    snprintf(mt, sizeof mt, "2020-01-01T%02d:%02d:%02d.000Z", i / 3600, i / 60 % 60, i % 60);
    cJSON_AddItemToObject(account, id, item(id, mt, 0));
  }
  flushes = saves = lazies = 0;
  sb_pull_library(on_told, NULL);
  answer(200);
  answer(200);
  assert(lib_get("tt0005199") && !lib_get("tt0005000"));
  answer_all();
  assert(cJSON_GetArraySize(store_node("lib")) == 5200 && pages == 52);
  assert(told == 1 && toldChanged == 1 && toldAt == 500);
  /* the whole state is not written on this thread, and saved once: at the end */
  assert(!flushes && saves == 1 && lazies == 10);
  /* nothing new: nothing asked for */
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(pages == 52 && told == 2 && !toldChanged && !flushes && saves == 1 && lazies == 10);
  /* a page that fails is left for the next sync, the others still come */
  for (int i = 0; i < 300; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", 9000 + i);
    cJSON_AddItemToObject(account, id, item(id, "2021-01-01T00:00:00.000Z", 0));
  }
  sb_pull_library(on_told, NULL);
  answer(200);
  answer(500);
  answer_all();
  assert(cJSON_GetArraySize(store_node("lib")) == 5400);
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(cJSON_GetArraySize(store_node("lib")) == 5500);
  sb_forget_local();
}
/* a film watched on another device, then on here while the sync's answer is on its way */
static void test_changed_meanwhile(void) {
  sign_in();
  char mt[32];
  iso(mt, sizeof mt, -3600);
  cJSON_AddItemToObject(store_branch("lib", 0), "tt1", item("tt1", "2020-01-01T00:00:00.000Z", 100));
  cJSON_AddItemToObject(account, "tt1", item("tt1", mt, 200));
  sb_pull_library(on_told, NULL);
  answer(200);
  Item it = { .id = "tt1", .type = "movie" };
  lib_set_progress("tt1", &it, "tt1", 300, 6000000, 1);
  answer_all();
  assert(st(lib_get("tt1"), "timeOffset") == 300 && st(cJSON_GetObjectItem(account, "tt1"), "timeOffset") == 300);
  sb_forget_local();
}
/* closed during the sign-in, before the account's details came: asked for again with the addons until they are here. A
   request that fails or is refused takes nothing away */
static void test_details_again(void) {
  sign_in();
  store_remove("user");
  sb_sync_addons(NULL, NULL);
  assert(nAsked == 2 && !strcmp(asked[0].path, "getUser"));
  sb_sync_addons(NULL, NULL); /* (it is still out: not twice) */
  assert(nAsked == 3 && strcmp(asked[2].path, "getUser"));
  answer(503);
  answer_all();
  assert(sb_signed_in() && !*sb_user_id());
  sb_sync_addons(NULL, NULL);
  assert(!strcmp(asked[0].path, "getUser"));
  refused = 1;
  answer_all();
  refused = 0;
  assert(sb_signed_in() && !strcmp(sb_auth_key(), "key") && !*sb_user_id());
  sb_sync_addons(NULL, NULL);
  answer_all();
  assert(!strcmp(sb_user_id(), "u1") && !strcmp(sb_user_email(), "a@test"));
  sb_sync_addons(NULL, NULL);
  assert(nAsked == 1 && strcmp(asked[0].path, "getUser"));
  answer_all();
  /* another account's answer that comes late is not this one's */
  store_remove("user");
  sb_sync_addons(NULL, NULL);
  sb_forget_local();
  sign_in();
  answer_all();
  assert(!strcmp(sb_user_id(), "id0"));
  sb_forget_local();
}
/* signed out, and in with another account, with the first one's library still on its way */
static void test_sign_out(void) {
  sign_in();
  cJSON_AddItemToObject(account, "tt1", item("tt1", "2020-01-01T00:00:00.000Z", 0));
  sb_pull_library(on_told, NULL);
  answer(200); /* (the titles are asked for) */
  sb_forget_local();
  store_set("authKey", "other");
  sb_pull_library(on_told, NULL); /* asked, not turned away as "already syncing" */
  assert(nAsked == 2 && told == 0);
  answer(200); /* the first account's titles */
  assert(!lib_get("tt1") && told == 1 && !toldChanged);
  cJSON_Delete(account);
  account = cJSON_CreateObject();
  cJSON_AddItemToObject(account, "tt2", item("tt2", "2020-01-01T00:00:00.000Z", 0));
  answer_all();
  assert(!lib_get("tt1") && lib_get("tt2") && !cJSON_GetObjectItem(account, "tt1") && told == 2);
  sb_forget_local();
}
/* the last change was dated by a clock ahead of this device's: watching on here still counts as newer */
static void test_clock_behind(void) {
  sign_in();
  char mt[32];
  iso(mt, sizeof mt, 3600);
  cJSON_AddItemToObject(account, "tt1", item("tt1", mt, 200));
  sb_pull_library(on_told, NULL);
  answer_all();
  Item it = { .id = "tt1", .type = "movie" };
  lib_set_progress("tt1", &it, "tt1", 5000, 6000000, 0);
  nAsked = 0; /* (not sent then: no connection) */
  assert(strcmp(str(lib_get("tt1"), "_mtime"), mt) > 0);
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(st(lib_get("tt1"), "timeOffset") == 5000 && st(cJSON_GetObjectItem(account, "tt1"), "timeOffset") == 5000);
  sb_forget_local();
}
/* times are whole milliseconds, also those an older build kept with a fraction */
static void test_whole_times(void) {
  sign_in();
  cJSON_AddItemToObject(account, "tt1", item("tt1", "2020-01-01T00:00:00.000Z", 1234.567));
  sb_pull_library(on_told, NULL);
  answer_all();
  sb_pull_library(on_told, NULL);
  answer_all();
  const cJSON *up = cJSON_GetObjectItem(account, "tt1");
  assert(st(up, "timeOffset") == 1235 && !strcmp(str(up, "_mtime"), "2020-01-01T00:00:01.000Z"));
  Item it = { .id = "tt2", .type = "movie", .name = "Two" };
  lib_set_progress("tt2", &it, "tt2", 61234.567, 5999999.9, 1);
  answer_all();
  up = cJSON_GetObjectItem(account, "tt2");
  assert(st(up, "timeOffset") == 61235 && st(up, "duration") == 6000000);
  sb_forget_local();
}
/* played long ago, saved to My List today: added today */
static void test_added(void) {
  sign_in();
  cJSON *l = item("tt1", "2020-01-01T00:00:00.000Z", 0);
  cJSON_ReplaceItemInObject(l, "removed", cJSON_CreateBool(1));
  cJSON_AddItemToObject(store_branch("lib", 0), "tt1", l);
  Item it = { .id = "tt1", .type = "movie", .name = "One" };
  lib_toggle(&it);
  assert(lib_has("tt1") && strcmp(str(lib_get("tt1"), "_ctime"), "2020-01-01T00:00:00.000Z") > 0);
  answer_all();
  sb_forget_local();
}
/* no request could be made: the caller is told and the next sync works */
static void test_no_request(void) {
  sign_in();
  cJSON_AddItemToObject(account, "tt1", item("tt1", "2020-01-01T00:00:00.000Z", 0));
  refuse = 1;
  sb_pull_library(on_told, NULL);
  assert(told == 1);
  refuse = 0;
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(told == 2 && lib_get("tt1"));
  sb_forget_local();
}

/* Sync now says one of three things: another list, the same one, or that the account could not be asked */
static void test_addons(void) {
  sign_in();
  addonList = "[{\"transportUrl\":\"https://a.example/manifest.json\",\"manifest\":{\"id\":\"a\"}}]";
  sb_sync_addons(on_told, NULL);
  answer(200);
  assert(told == 1 && toldChanged == 1);
  sb_sync_addons(on_told, NULL);
  answer(200);
  assert(told == 2 && toldChanged == 0);
  sb_sync_addons(on_told, NULL);
  answer(0); /* no connection */
  assert(told == 3 && toldChanged == -1);
  addonList = NULL;
  sb_sync_addons(on_told, NULL);
  answer(200); /* (an error of the account's comes as an answer without a list) */
  assert(told == 4 && toldChanged == -1 && cJSON_GetArraySize(store_node("addons")) == 1);
  addonList = "[]";
  sb_sync_addons(on_told, NULL);
  answer(200); /* an empty answer takes nothing away */
  assert(told == 5 && toldChanged == 0 && cJSON_GetArraySize(store_node("addons")) == 1);
  sb_forget_local();
}

static int again = -1;
static void on_signed(int ok, const char *err, void *ud) {
  (void)err;
  (void)ud;
  again = ok;
}
/* the server ends the session: said, nothing here is lost; another account is refused; the same one signed in again
   gets every change made meanwhile, more than one lot of them */
static void test_session_ended(void) {
  sign_in();
  store_set_node("user", cJSON_Parse("{\"_id\":\"u1\"}"));
  assert(!sb_session_lost());
  deadKey = "key";
  for (int i = 0; i < 250; i++) {
    char id[16];
    snprintf(id, sizeof id, "tt%07d", i);
    cJSON_AddItemToObject(store_branch("lib", 0), id, item(id, "2026-01-01T00:00:00.000Z", 7000));
  }
  cJSON_AddItemToObject(account, "tt0000001", item("tt0000001", "2025-01-01T00:00:00.000Z", 1));
  cJSON_AddItemToObject(account, "tt0000002", item("tt0000002", "2026-02-01T00:00:00.000Z", 9000));
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(sb_session_lost() && sb_auth_key() && cJSON_GetArraySize(store_node("lib")) == 250);
  owner = "u2";
  sb_sign_in_again("key2", on_signed, NULL);
  answer_all();
  assert(again == 0 && sb_session_lost() && !strcmp(sb_auth_key(), "key"));
  owner = "u1";
  sb_sign_in_again("key3", on_signed, NULL);
  answer_all();
  assert(again == 1 && !sb_session_lost() && !strcmp(sb_auth_key(), "key3"));
  assert(cJSON_GetArraySize(store_node("lib")) == 250);
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(cJSON_GetArraySize(account) == 250);
  assert(st(cJSON_GetObjectItem(account, "tt0000001"), "timeOffset") == 7000); /* newer here */
  assert(st(lib_get("tt0000002"), "timeOffset") == 9000); /* newer there */
  deadKey = NULL;
  sb_forget_local();
}

/* titles last written by one of Stremio's own apps, with nine decimals; and one the account takes but never keeps */
static void test_sent_once(void) {
  sign_in();
  store_set_node("lib", cJSON_CreateObject());
  sb_account_moved();
  cJSON_AddItemToObject(account, "tt1", item("tt1", "2026-01-01T10:00:00.123456789Z", 0));
  sb_pull_library(on_told, NULL);
  answer_all();
  assert(lib_get("tt1"));
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(account, "tt1"), "_mtime", cJSON_CreateNumber(1767261600123.0));
  sb_pull_library(on_told, NULL);
  assert(answer(200) && !nAsked); /* the same time: nothing to send, nothing to ask for */
  lib_save(lib_get("tt1"));
  time_t n = time(NULL);
  char soon[40];
  iso(soon, sizeof soon, 5);
  assert(n > 0 && strcmp(str(lib_get("tt1"), "_mtime"), soon) <= 0); /* (dated now, not a day and a half ahead) */
  answer_all();
  cJSON_AddItemToObject(store_node("lib"), "tt2", item("tt2", "2026-01-02T10:00:00.000Z", 0));
  sb_pull_library(on_told, NULL);
  assert(answer(200) && nAsked == 1); /* sent */
  answer_all();
  cJSON_DeleteItemFromObject(account, "tt2");
  sb_pull_library(on_told, NULL);
  assert(answer(200) && !nAsked); /* not again */
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(store_node("lib"), "tt2"), "_mtime",
                            cJSON_CreateString("2026-01-03T10:00:00.000Z"));
  sb_pull_library(on_told, NULL);
  assert(answer(200) && nAsked == 1); /* a new change is */
  assert(answer(500));
  sb_pull_library(on_told, NULL);
  assert(answer(200) && nAsked == 1); /* and one that was refused */
  answer_all();
}
int main(void) {
  root = cJSON_CreateObject();
  test_large();
  test_changed_meanwhile();
  test_details_again();
  test_sign_out();
  test_clock_behind();
  test_whole_times();
  test_added();
  test_no_request();
  test_session_ended();
  test_sent_once();
  test_addons();
  cJSON_Delete(account);
  cJSON_Delete(root);
  puts("library sync passed");
  return 0;
}
