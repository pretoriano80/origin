/* Two accounts made up here, the one in use and the other: what the other one is told, and when */
#include <time.h>
static long clockNow = 1798900000;
static time_t test_time(time_t *t) {
  if (t)
    *t = clockNow;
  return clockNow;
}
#define time(x) test_time(x)
#include "core/cwother.c"
#include <unistd.h>

static int fails, checks;
#define CHECK(c)                                  \
  do {                                            \
    checks++;                                     \
    if (!(c)) {                                   \
      fails++;                                    \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
    }                                             \
  } while (0)

/* ---- the app ---- */
static int nuvioInUse, connected = 1, kept = 1, profile = 2, kids, http = 200, asked;
static cJSON *list, *here, *stremio, *nuvio, *keptFile;
static char removed[200];
int acct_is_nuvio(void) {
  return nuvioInUse;
}
int acct_other_kept(void) {
  return kept;
}
int wetrakr_connected(void) {
  return connected;
}
int device_kids_active(void) {
  return kids;
}
int nv_profile_current(void) {
  return profile;
}
void nv_scope(int i, char *o, size_t n) {
  snprintf(o, n, "nv-x-p%d", i);
}
const char *lib_id_alias(const char *t, const char *id) {
  (void)t;
  return !strcmp(id, "tmdb:7") ? "tt7" : NULL;
}
void app_cw_stale(void) {}
const char *store_data_dir(void) {
  return "/none";
}
const char *store_get(const char *k, const char *d) {
  (void)k;
  return d;
}
cJSON *store_node(const char *k) {
  (void)k;
  return list;
}
cJSON *store_branch(const char *k, int a) {
  (void)k;
  (void)a;
  return list ? list : (list = cJSON_CreateArray());
}
int store_set_node(const char *k, cJSON *n) {
  (void)k;
  list = n;
  return 1;
}
cJSON *store_load_json(const char *p, int *present) {
  (void)p;
  *present = 1;
  return cJSON_Duplicate(keptFile, 1);
}
cJSON *lib_get(const char *id) {
  return cJSON_GetObjectItemCaseSensitive(here, id);
}
int lib_cw_dismissed(const cJSON *l) {
  return cJSON_HasObjectItem(js_obj(l, "state"), "cwOff");
}
int lib_cw_remove(const char *id) {
  snprintf(removed + strlen(removed), sizeof removed - strlen(removed), "%s ", id);
  return 1;
}
cJSON *net_json(const unsigned char *b) {
  return cJSON_Parse((const char *)b);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}

/* ---- the services: an answer comes at pump() ---- */
static struct {
  char *out;
  NetCb cb;
  void *ud;
} q[8];
static int nq;
static void answer(cJSON *o, NetCb cb, void *ud) {
  q[nq].out = o ? cJSON_PrintUnformatted(o) : strdup("[]");
  q[nq].cb = cb;
  q[nq++].ud = ud;
  cJSON_Delete(o);
  asked++;
}
static void one(void) {
  if (!nq)
    return;
  char *t = q[0].out;
  NetCb cb = q[0].cb;
  void *ud = q[0].ud;
  memmove(q, q + 1, sizeof *q * (size_t)--nq);
  cb(http, (const unsigned char *)t, strlen(t), ud);
  free(t);
}
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud) {
  cJSON *b = cJSON_Parse(json), *r = cJSON_CreateObject();
  const cJSON *e;
  CHECK(!strcmp(js_str(b, "authKey", ""), "key") && strstr(url, STREMIO_API));
  if (strstr(url, "datastoreGet")) {
    cJSON *a = cJSON_AddArrayToObject(r, "result");
    cJSON_ArrayForEach(e, js_arr(b, "ids")) {
      const cJSON *it = cJSON_GetObjectItem(stremio, e->valuestring);
      if (it)
        cJSON_AddItemToArray(a, cJSON_Duplicate(it, 1));
    }
  } else if (http == 200) {
    cJSON_ArrayForEach(e, js_arr(b, "changes"))
      cJSON_ReplaceItemInObject(stremio, js_str(e, "_id", ""), cJSON_Duplicate(e, 1));
    cJSON_AddObjectToObject(r, "result");
  }
  cJSON_Delete(b);
  answer(r, cb, ud);
  return 1;
}
static cJSON *row(const char *key) {
  cJSON *r;
  cJSON_ArrayForEach(r, nuvio)
    if (!strcmp(js_str(r, "progress_key", ""), key))
      return r;
  return NULL;
}
void nv_rpc_raw(const char *fn, const char *json, NvRpcCb cb, void *ud) {
  cJSON *b = cJSON_Parse(json);
  const cJSON *e;
  CHECK(js_num(b, "p_profile_id", 0) == 2);
  if (!strcmp(fn, "sync_pull_watch_progress")) {
    answer(cJSON_Duplicate(nuvio, 1), cb, ud);
    cJSON_Delete(b);
    return;
  }
  if (http == 200) {
    cJSON_ArrayForEach(e, js_arr(b, "p_keys"))
      if (row(e->valuestring))
        cJSON_Delete(cJSON_DetachItemViaPointer(nuvio, row(e->valuestring)));
    cJSON_ArrayForEach(e, js_arr(b, "p_entries"))
      cJSON_AddItemToArray(nuvio, cJSON_Duplicate(e, 1));
  }
  cJSON_Delete(b);
  answer(NULL, cb, ud);
}
static void run(int s) { /* time goes by */
  while (s-- > 0) {
    clockNow++;
    for (int i = 0; i < 4; i++) {
      cwother_tick();
      if (busy == B_FILE)
        for (int k = 0; k < 2000 && !__atomic_load_n(&file.done, __ATOMIC_ACQUIRE); k++)
          usleep(500);
      one();
    }
  }
}
static void fresh(int inUse) {
  run(200);
  cJSON_Delete(list);
  cJSON_Delete(here);
  cJSON_Delete(stremio);
  cJSON_Delete(nuvio);
  cJSON_Delete(keptFile);
  nuvioInUse = inUse;
  list = NULL;
  removed[0] = 0;
  asked = 0;
  here = cJSON_CreateObject();
  keptFile = cJSON_Parse("{\"authKey\":\"key\",\"spProfile\":\"1\",\"spProfiles\":[{}]}");
  stremio = cJSON_Parse(
      "{\"tt1\":{\"_id\":\"tt1\",\"type\":\"movie\",\"name\":\"One\",\"_mtime\":\"2026-12-01T00:00:00.000Z\","
      "\"state\":{\"lastWatched\":\"2026-12-01T00:00:00.000Z\",\"timeOffset\":5000,\"duration\":90000,"
      "\"video_id\":\"tt1\",\"watched\":\"abc\"}},"
      "\"tt2\":{\"_id\":\"tt2\",\"type\":\"movie\",\"_mtime\":\"2099-12-01T00:00:00.000Z\","
      "\"state\":{\"lastWatched\":\"2099-12-01T00:00:00.000Z\",\"timeOffset\":5000,\"video_id\":\"tt2\"}}}");
  nuvio = cJSON_Parse(
      "[{\"content_id\":\"tt7\",\"content_type\":\"series\",\"video_id\":\"tt7:1:1\",\"season\":1,\"episode\":1,"
      "\"position\":11,\"duration\":90000,\"last_watched\":1790000000000,\"progress_key\":\"tt7_s1e1\",\"x\":1},"
      "{\"content_id\":\"tt7\",\"content_type\":\"series\",\"video_id\":\"tt7:1:2\",\"season\":1,\"episode\":2,"
      "\"position\":22,\"duration\":90000,\"last_watched\":1791000000000,\"progress_key\":\"tt7_s1e2\",\"x\":1},"
      "{\"content_id\":\"tt8\",\"content_type\":\"movie\",\"video_id\":\"tt8\",\"season\":null,\"episode\":null,"
      "\"position\":33,\"duration\":90000,\"last_watched\":4000000000000,\"progress_key\":\"tt8\"}]");
}
static double st_num(const char *id, const char *k) {
  return js_num(js_obj(cJSON_GetObjectItem(stremio, id), "state"), k, -1);
}

int main(void) {
  /* Nuvio in use, Stremio told */
  fresh(1);
  cwother_removed("movie", "tt1");
  cwother_removed("movie", "tt2");
  CHECK(!asked);
  run(8);
  CHECK(st_num("tt1", "timeOffset") == 0 && st_num("tt1", "cwOff") > 0);
  CHECK(
      !strcmp(js_str(js_obj(cJSON_GetObjectItem(stremio, "tt1"), "state"), "watched", ""), "abc")); /* the rest stays */
  CHECK(strncmp(js_str(cJSON_GetObjectItem(stremio, "tt1"), "_mtime", ""), "2027", 4) == 0);
  CHECK(st_num("tt2", "timeOffset") == 5000); /* played since */
  int n = asked;
  run(600);
  CHECK(asked == n); /* once */
  cwother_put_back("tt1");
  run(8);
  CHECK(st_num("tt1", "timeOffset") == 5000 && st_num("tt1", "cwOff") == -1);

  /* put back before it was sent: nobody hears of it */
  fresh(1);
  cwother_removed("movie", "tt1");
  cwother_put_back("tt1");
  run(20);
  CHECK(!asked && st_num("tt1", "timeOffset") == 5000);

  /* put back while it is being sent */
  fresh(1);
  cwother_removed("movie", "tt1");
  while (busy != B_SENT)
    clockNow++, cwother_tick();
  cwother_put_back("tt1");
  run(20);
  CHECK(st_num("tt1", "timeOffset") == 5000 && st_num("tt1", "cwOff") == -1 && !cJSON_GetArraySize(list));

  /* a profile of this device's own: nothing is sent to the account */
  fresh(1);
  cJSON_ReplaceItemInObject(keptFile, "spProfile", cJSON_CreateString("3"));
  cwother_removed("movie", "tt1");
  run(20);
  CHECK(!asked && cJSON_GetArraySize(list) == 1);

  /* Stremio in use, Nuvio told: every episode's row, by the title's other id; and back again, the last one */
  fresh(0);
  cwother_removed("series", "tmdb:7");
  cwother_removed("movie", "tt8");
  run(8);
  CHECK(!row("tt7_s1e1") && !row("tt7_s1e2") && row("tt8"));
  cwother_put_back("tmdb:7");
  run(8);
  CHECK(!row("tt7_s1e1") && js_num(row("tt7_s1e2"), "position", 0) == 22 && !cJSON_HasObjectItem(row("tt7_s1e2"), "x"));
  CHECK(js_num(row("tt7_s1e2"), "last_watched", 0) > 1798900000000.0);

  /* no answer: tried again a few times, and done when that account is used */
  fresh(0);
  http = 500;
  cwother_removed("series", "tt7");
  run(3000);
  CHECK(asked == TRIES && row("tt7_s1e1") && cJSON_GetArraySize(list) == 1);
  cJSON_Delete(here);
  here = cJSON_Parse(
      "{\"tt7\":{\"_id\":\"tt7\",\"state\":{\"lastWatched\":\"2026-12-01T00:00:00.000Z\",\"timeOffset\":5}}}");
  cwother_settle();
  CHECK(!removed[0]); /* (not this account's) */
  nuvioInUse = 1;
  cwother_settle();
  CHECK(!strcmp(removed, "tt7 ") && !cJSON_GetArraySize(list));
  http = 200;

  /* there already: nothing to do here; played since: it stays */
  fresh(0);
  cwother_removed("series", "tt7");
  cwother_removed("movie", "tt8");
  run(8);
  cJSON_Delete(here);
  here = cJSON_Parse("{\"tt7\":{\"state\":{\"lastWatched\":\"2026-12-01T00:00:00.000Z\",\"cwOff\":1}},"
                     "\"tt8\":{\"state\":{\"lastWatched\":\"2099-12-01T00:00:00.000Z\",\"timeOffset\":5}}}");
  nuvioInUse = 1;
  cwother_settle();
  CHECK(!removed[0] && !cJSON_GetArraySize(list));

  /* one account only, no WeTrakr, Kids: each keeps to itself */
  fresh(0);
  kept = 0;
  cwother_removed("series", "tt7");
  kept = 1;
  connected = 0;
  cwother_removed("series", "tt7");
  connected = 1;
  kids = 1;
  cwother_removed("series", "tt7");
  kids = 0;
  run(20);
  CHECK(!asked && !cJSON_GetArraySize(list));

  /* another profile chosen while the rows are read: still the first one's (nv_rpc_raw checks) */
  fresh(0);
  cwother_removed("series", "tt7");
  while (!busy)
    clockNow++, cwother_tick();
  profile = 5;
  one();
  one();
  CHECK(!row("tt7_s1e1"));
  profile = 2;
  fresh(0);
  cJSON_Delete(list);
  cJSON_Delete(here);
  cJSON_Delete(stremio);
  cJSON_Delete(nuvio);
  cJSON_Delete(keptFile);
  printf("cwother: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
  return fails != 0;
}
