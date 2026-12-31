/* The playlists kept for Live TV (core/iptv_lists.c) with the store, the network and the cache stubbed: a playlist kept
   from an earlier run answers with no network, adding by link, login and phone, the rows and their pages, a channel's
   details and stream, ids that stay the same through a fetch, a failed fetch that keeps the copy, removal. */
#include "core/iptv_lists.h"
#include "core/iptv.h"
#include "core/iptv_guide.h"
#include "core/net.h"
#include "core/store.h"
#include "core/httpd.h"
#include "core/i18n.h"
#include "core/app.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
void clock_hm(char *out, size_t cap, int hour, int min) {
  snprintf(out, cap, "%02d:%02d", hour, min);
}

static int fails;
#define CHECK(c)                                           \
  do {                                                     \
    if (!(c)) {                                            \
      fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                             \
    }                                                      \
  } while (0)

/* ---- stubs ---- */
static char dir[200];
static void leave_dir(void) { /* the file of playlists, what is kept beside it, and the folder */
  static const char *const ext[] = { "", ".bak", ".corrupt", ".unreadable" };
  for (int i = 0; i < 4; i++) {
    char p[300];
    snprintf(p, sizeof p, "%s/iptv-lists.json%s", dir, ext[i]);
    remove(p);
  }
  rmdir(dir);
}
static int storeSets, failWrite;
static char lastFetchUrl[4100];
static NetCb fetchCb;
static void *fetchUd;
static int fetches;
const char *store_data_dir(void) {
  return dir;
}
static int liveTab;
const char *store_get(const char *key, const char *def) {
  return liveTab && !strcmp(key, "liveTab") ? "true" : def;
}
void store_set(const char *key, const char *value) {
  (void)key;
  (void)value;
  storeSets++;
}
static int writes;
int store_write_atomic(const char *path, const void *data, size_t len) {
  writes++;
  if (failWrite)
    return 0;
  FILE *f = fopen(path, "wb");
  if (!f)
    return 0;
  int ok = fwrite(data, 1, len, f) == len;
  return fclose(f) == 0 && ok;
}
typedef struct {
  char key[64];
  unsigned char *data;
  size_t len;
} CEnt;
static CEnt cache[8];
static int writesEmpty;
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  (void)maxAge;
  for (int i = 0; i < 8; i++)
    if (!strcmp(cache[i].key, key) && cache[i].len) {
      unsigned char *c = malloc(cache[i].len + 1);
      memcpy(c, cache[i].data, cache[i].len);
      c[cache[i].len] = 0;
      *len = cache[i].len;
      return c;
    }
  return NULL;
}
void cache_write(const char *key, const unsigned char *data, size_t len) {
  int at = -1;
  for (int i = 0; i < 8 && at < 0; i++)
    if (!strcmp(cache[i].key, key))
      at = i;
  for (int i = 0; i < 8 && at < 0; i++)
    if (!cache[i].key[0])
      at = i;
  free(cache[at].data);
  snprintf(cache[at].key, sizeof cache[at].key, "%s", key);
  cache[at].data = malloc(len + 1);
  memcpy(cache[at].data, data, len);
  cache[at].len = len;
  if (!len)
    writesEmpty++;
}
static struct {
  NetCb cb;
  void *ud;
} filePend[16];
unsigned net_file(const char *path, NetCb cb, void *ud) {
  (void)path;
  for (int i = 0; i < 16; i++)
    if (!filePend[i].cb) {
      filePend[i].cb = cb;
      filePend[i].ud = ud;
      return 1;
    }
  return 0;
}
static void pump(void) { /* the next frame */
  for (int i = 0; i < 16; i++)
    if (filePend[i].cb) {
      NetCb cb = filePend[i].cb;
      filePend[i].cb = NULL;
      cb(404, NULL, 0, filePend[i].ud);
    }
}
static size_t lastMaxBody;
unsigned net_get_bg_start(const char *url, int timeoutMs, size_t maxBody, NetCb cb, void *ud) {
  (void)timeoutMs;
  /* (a playlist: one byte over what iptv_parse reads, so that it cuts at a line end; a guide: what it reads) */
  CHECK(maxBody == IPTV_MAX_BYTES + 1 || maxBody == IPTV_MAX_BYTES);
  lastMaxBody = maxBody;
  snprintf(lastFetchUrl, sizeof lastFetchUrl, "%s", url);
  fetchCb = cb;
  fetchUd = ud;
  fetches++;
  return 1;
}
static void answer_fetch(int status, const char *body) {
  NetCb cb = fetchCb;
  fetchCb = NULL;
  CHECK(cb != NULL);
  if (cb)
    cb(status, (const unsigned char *)(body ? body : ""), body ? strlen(body) : 0, fetchUd);
}
static void guide_wait(void) { /* the guide is read on a thread, and taken in by a frame */
  IptvInfo in;
  for (int i = 0; i < 200; i++) {
    struct timespec ms = {0, 1000000};
    nanosleep(&ms, NULL);
    iptv_tick(1);
    if (i > 20 && iptv_info(0, &in) && in.guideState != 1)
      return;
  }
}
static void *httpHandler;
void httpd_set_iptv_handler(int (*fn)(const char *body)) {
  httpHandler = (void *)fn;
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
int plat_random(void *buf, int n) {
  static unsigned char c = 0x10;
  unsigned char *b = buf;
  for (int i = 0; i < n; i++)
    b[i] = (unsigned char)(c++ * 37);
  return 1;
}
static double nowIs = 100;
static float idleIs = 5;
/* the app's clock (run.sh: -Dtime=t_time), moved forward by a test */
static time_t shift;
time_t t_time(time_t *out) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  if (out)
    *out = ts.tv_sec + shift;
  return ts.tv_sec + shift;
}
double app_now(void) {
  return nowIs;
}
float app_idle(void) {
  return idleIs;
}

/* ---- helpers ---- */
static char *playlist(int n, int reversed, int token) {
  size_t cap = (size_t)n * 200 + 64;
  char *t = malloc(cap);
  size_t o = (size_t)snprintf(t, cap, "#EXTM3U\n");
  for (int k = 0; k < n; k++) {
    int i = reversed ? n - 1 - k : k;
    o += (size_t)snprintf(t + o, cap - o,
                          "#EXTINF:-1 tvg-id=\"c%d\" tvg-logo=\"http://l/%d.png\" group-title=\"%s\",Chan %d\n"
                          "http://s.example/live/u/p/%d.ts?t=%d\n",
                          i, i,
                          i % 3 == 0   ? "News"
                          : i % 3 == 1 ? "Sport"
                                       : "Film",
                          i, i, token);
  }
  return t;
}
static ItemList *got;
static int gotMore, gotCalls;
static void on_items(ItemList *l, int more, void *ud) {
  (void)ud;
  got = l;
  gotMore = more;
  gotCalls++;
}
static void clear_got(void) {
  itemlist_free(got);
  got = NULL;
  gotCalls = 0;
}
void itemlist_free(ItemList *l) {
  if (!l)
    return;
  free(l->items);
  free(l);
}
static const char *LID = "aaaaaaaa";

/* One start with the file of playlists as `what` says (the lists are read once a run, so each is a run of its own) */
static void put_file(const char *name, const char *text) {
  char p[300];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "wb");
  CHECK(f && fputs(text, f) >= 0);
  if (f)
    fclose(f);
}
static int file_has(const char *name, const char *text) { /* NULL: whether it is there */
  char p[300], b[4096] = "";
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "rb");
  if (!f)
    return 0;
  size_t n = fread(b, 1, sizeof b - 1, f);
  fclose(f);
  b[n] = 0;
  return !text || strstr(b, text) != NULL;
}
static int one_start(const char *what) {
  const char *good =
      "[{\"id\":\"aaaaaaaa\",\"name\":\"Kept\",\"url\":\"http://kept.example/list.m3u?k=1\",\"at\":0,\"n\":9}]";
  char p[300];
  snprintf(p, sizeof p, "%s/iptv-lists.json", dir);
  if (!strcmp(what, "good")) {
    put_file("iptv-lists.json", good);
    CHECK(iptv_count() == 1 && file_has("iptv-lists.json.bak", "kept.example"));
    iptv_remove(LID); /* its address is in no copy then */
    CHECK(!iptv_count() && !file_has("iptv-lists.json", "kept") && !file_has("iptv-lists.json.bak", NULL));
  } else if (!strcmp(what, "damaged")) {
    put_file("iptv-lists.json", "[{\"id\":\"aaaaaaaa");
    put_file("iptv-lists.json.bak", good);
    CHECK(iptv_count() == 1 && file_has("iptv-lists.json.corrupt", LID));
    CHECK(iptv_add_url("Two", "http://two.example/l.m3u") == 1);
    CHECK(file_has("iptv-lists.json", "kept.example") && file_has("iptv-lists.json", "two.example"));
  } else if (!strcmp(what, "nocopy")) { /* damaged, and no copy: kept beside the new one */
    put_file("iptv-lists.json", "[{\"id\":\"kept.example");
    CHECK(iptv_count() == 0 && iptv_add_url("Two", "http://two.example/l.m3u") == 1);
    CHECK(file_has("iptv-lists.json", "two.example") && file_has("iptv-lists.json.corrupt", "kept.example"));
  } else if (!strcmp(what, "gone")) { /* moved aside, and the app ended before it was saved again */
    put_file("iptv-lists.json.bak", good);
    CHECK(iptv_count() == 1);
  } else if (!strcmp(what, "unreadable") && geteuid()) {
    put_file("iptv-lists.json", good);
    chmod(p, 0);
    chmod(dir, 0500); /* (it cannot be moved either) */
    CHECK(iptv_count() == 0 && iptv_add_url("Two", "http://two.example/l.m3u") != 1);
    chmod(dir, 0700);
    CHECK(iptv_add_url("Two", "http://two.example/l.m3u") == 1 && file_has("iptv-lists.json", "two.example"));
    snprintf(p, sizeof p, "%s/iptv-lists.json.unreadable", dir);
    chmod(p, 0600);
    CHECK(file_has("iptv-lists.json.unreadable", "kept.example"));
  }
  leave_dir();
  printf("iptv lists, start %s: %s\n", what, fails ? "FAILED" : "all checks passed");
  return fails != 0;
}
int main(int argc, char **argv) {
  /* (a new folder each run: one named after the process could hold what an older run with that number left) */
  snprintf(dir, sizeof dir, "/tmp/iptv_lists_test_XXXXXX");
  if (!mkdtemp(dir))
    return 1;
  if (argc > 1)
    return one_start(argv[1]);
  /* a playlist kept from an earlier run: its file and its copy */
  char path[300];
  snprintf(path, sizeof path, "%s/iptv-lists.json", dir);
  FILE *f = fopen(path, "wb");
  fprintf(f, "[{\"id\":\"%s\",\"name\":\"Kept\",\"url\":\"http://kept.example/list.m3u?k=1\",\"at\":%ld,\"n\":9}]", LID,
          (long)time(NULL) - 13 * 3600);
  fclose(f);
  char *kept = playlist(9, 0, 1);
  char ck[40];
  snprintf(ck, sizeof ck, "iptv:%s", LID);
  cache_write(ck, (unsigned char *)kept, strlen(kept));
  free(kept);

  /* offline: nothing is asked of the network, the copy answers */
  CHECK(iptv_count() == 1);
  IptvInfo in;
  CHECK(iptv_info(0, &in) && !strcmp(in.name, "Kept") && !strcmp(in.id, LID) && in.channels == 9 &&
        in.state == IPTV_OK);
  CHECK(!iptv_info(1, &in));
  CatalogDef defs[40];
  int n = iptv_live_defs(defs, 40, "");
  CHECK(n == 3); /* News, Sport, Film */
  CHECK(!strcmp(defs[0].type, "tv") && !strcmp(defs[0].title, "News \xc2\xb7 Kept") && defs[0].skip == 1);
  CHECK(iptv_is_def(defs[0].url) && !strcmp(defs[0].url, defs[0].path) && strlen(defs[0].key) < sizeof defs[0].key);
  CHECK(!strcmp(defs[1].title, "Sport \xc2\xb7 Kept") && !strcmp(defs[2].title, "Film \xc2\xb7 Kept"));
  CHECK(fetches == 0);
  /* a phone: the list is 13 hours old, and still nobody looked at a channel. With the first one asked for it is due */
  liveTab = 1;
  iptv_only_when_asked(1);
  iptv_tick(0);
  CHECK(fetches == 0);
  iptv_catalog(defs[1].url, 0, 20, 1, on_items, NULL);
  pump();
  clear_got();
  gotCalls = 0;
  iptv_tick(0);
  CHECK(fetches == 1 && !strncmp(lastFetchUrl, "http://kept.example/", 20));
  char *same = playlist(9, 0, 1);
  answer_fetch(200, same);
  free(same);
  iptv_only_when_asked(0);
  liveTab = 0;
  fetches = 0;
  CHECK(iptv_live_defs(defs, 40, "someaddon") == 0 && iptv_live_defs(defs, 40, "iptv:nope") == 0);
  CHECK(iptv_live_defs(defs, 40, "iptv:aaaaaaaa") == 3 && iptv_live_defs(defs, 0, "") == 0);
  CHECK(iptv_live_defs(defs, 2, "") == 2); /* never past the room */
  n = iptv_live_defs(defs, 40, "");
  iptv_catalog(defs[1].url, 0, 20, 1, on_items, NULL);
  CHECK(gotCalls == 0); /* (answered on the next frame, as a network answer is) */
  pump();
  CHECK(gotCalls == 1 && got && got->n == 3 && got->total == 3 && gotMore == 0);
  CHECK(!strcmp(got->items[0].type, "tv") && !strcmp(got->items[0].name, "Chan 1") &&
        !strcmp(got->items[0].poster, "http://l/1.png") && !strcmp(got->items[0].metaLine, "Sport"));
  CHECK(!strncmp(got->items[0].id, "iptv:aaaaaaaa:", 14));
  char firstId[64];
  snprintf(firstId, sizeof firstId, "%s", got->items[0].id);
  clear_got();

  /* the channel's details carry its stream: that is how the player gets the address */
  cJSON *m = iptv_meta(firstId);
  CHECK(m != NULL);
  if (m) {
    CHECK(!strcmp(cJSON_GetObjectItem(m, "type")->valuestring, "tv"));
    cJSON *v = cJSON_GetArrayItem(cJSON_GetObjectItem(m, "videos"), 0);
    CHECK(!strcmp(cJSON_GetObjectItem(v, "id")->valuestring, firstId));
    cJSON *s = cJSON_GetArrayItem(cJSON_GetObjectItem(v, "streams"), 0);
    CHECK(!strcmp(cJSON_GetObjectItem(s, "url")->valuestring, "http://s.example/live/u/p/1.ts?t=1"));
    cJSON_Delete(m);
  }
  CHECK(iptv_meta("iptv:aaaaaaaa:000000000000") == NULL && iptv_meta("iptv:bbbbbbbb:000000000000") == NULL);
  CHECK(iptv_meta("tt0111161") == NULL);

  /* a link: fetched at once; its rows wait for it */
  unsigned gen0 = iptv_generation(), rev0 = iptv_meta_rev();
  CHECK(iptv_add_url("", "not a link") == 0 && iptv_add_url("", "ftp://x/y") == 0);
  CHECK(iptv_add_url("", "http://new.example:8080/get.php?username=u&password=p&type=m3u_plus&output=ts") == 1);
  CHECK(fetches == 1 && !strncmp(lastFetchUrl, "http://new.example:8080/get.php?", 32));
  CHECK(iptv_count() == 2 && iptv_generation() != gen0);
  CHECK(iptv_info(1, &in) && !strcmp(in.name, "new.example") && in.state == IPTV_NEW && in.refreshing);
  CHECK(iptv_add_url("", "http://new.example:8080/get.php?username=u&password=p&type=m3u_plus&output=ts") == 1 &&
        iptv_count() == 2); /* the same link: no second playlist */
  char newId[9];
  snprintf(newId, sizeof newId, "%s", in.id);
  char rowUrl[300];
  snprintf(rowUrl, sizeof rowUrl, "iptv:%s/-1", newId);
  iptv_catalog(rowUrl, 0, 20, 1, on_items, NULL);
  pump();
  CHECK(gotCalls == 0); /* still being fetched */
  n = iptv_live_defs(defs, 40, "");
  CHECK(n == 4 && !strcmp(defs[3].title, "new.example")); /* a row of all its channels until its categories are known */
  char *body = playlist(50, 0, 7);
  answer_fetch(200, body);
  free(body);
  CHECK(gotCalls == 1 && got && got->n == 20 && got->total == 20 && gotMore == 0); /* (the first page: "cached" 0) */
  clear_got();
  CHECK(iptv_info(1, &in) && in.channels == 50 && in.state == IPTV_OK && !in.refreshing);
  n = iptv_live_defs(defs, 40, "");
  CHECK(n == 6); /* Kept: 3 rows, new: 3 rows */
  CHECK(!strcmp(defs[3].title, "News \xc2\xb7 new.example"));
  /* pages: all of one category in order, a page at a time */
  int total = 0, pages = 0, skip = 0;
  for (;;) {
    iptv_catalog(defs[3].url, skip, 7, 0, on_items, NULL);
    pump();
    CHECK(gotCalls == 1 && got);
    if (!got)
      break;
    total += got->n;
    skip += got->n;
    pages++;
    int more = gotMore;
    clear_got();
    if (!more)
      break;
    CHECK(pages < 20);
  }
  CHECK(total == 17 && pages == 3); /* 0, 3, 6... 48: 17 channels */
  iptv_catalog(defs[3].url, 17, 7, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 0 && got->total == 0 && gotMore == 0); /* the end */
  clear_got();
  CHECK(iptv_generation() != gen0 && iptv_meta_rev() != rev0);

  /* ids stay through a fetch that changes the order and the addresses; the stream follows the new address */
  iptv_catalog(defs[3].url, 0, 20, 1, on_items, NULL);
  pump();
  char id0[64];
  snprintf(id0, sizeof id0, "%s", got->items[0].id);
  clear_got();
  /* Move Film to the top and Chan 8 to second place. A failed save must not alter the view. */
  CHECK(iptv_order_count(LID, -1) == 3 && iptv_order_count(LID, 2) == 3);
  CHECK(!iptv_order_move(LID, -1, 3, 0) && !iptv_order_move(LID, 0, -1, 1));
  CHECK(iptv_order_move(LID, -1, 2, 0));
  CHECK(!strcmp(iptv_order_label(LID, -1, 0), "Film"));
  CHECK(iptv_order_move(LID, 0, 2, 1));
  failWrite = 1;
  CHECK(!iptv_order_move(LID, 0, 0, 2));
  failWrite = 0;
  CHECK(iptv_live_defs(defs, 40, "") == 6 && !strncmp(defs[0].title, "Film", 4));
  iptv_catalog(defs[0].url, 1, 1, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 1 && gotMore && !strcmp(got->items[0].name, "Chan 8"));
  clear_got();
  CHECK(!strcmp(iptv_order_label(LID, 0, 0), "Chan 2"));
  CHECK(!strcmp(iptv_order_label(LID, 0, 2), "Chan 5"));
  unsigned genBefore = iptv_generation(), revBefore = iptv_meta_rev();
  iptv_refresh_now();
  iptv_tick(0);
  CHECK(fetches == 2 && !strncmp(lastFetchUrl, "http://kept.example/", 20)); /* (one at a time, the kept one first) */
  body = playlist(12, 1, 2);
  int was = writes;
  idleIs = 0.2f; /* the remote is in use: not written yet, and after a minute all the same */
  answer_fetch(200, body);
  free(body);
  iptv_tick(0);
  CHECK(writes == was);
  nowIs += 61;
  iptv_tick(1);
  CHECK(writes == was + 1);
  idleIs = 5;
  iptv_tick(1);
  CHECK(writes == was + 1);
  CHECK(!strcmp(iptv_order_label(LID, -1, 1), "News"));
  CHECK(!strcmp(iptv_order_label(LID, 0, 0), "Chan 2"));
  CHECK(!strcmp(iptv_order_label(LID, 0, 1), "Chan 8"));
  CHECK(!strcmp(iptv_order_label(LID, 0, 3), "Chan 11")); /* new, appended */
  CHECK(iptv_order_move(LID, 0, 0, 3));
  CHECK(!strcmp(iptv_order_label(LID, 0, 3), "Chan 2"));
  CHECK(iptv_order_move(LID, 0, -1, -1));
  CHECK(!strcmp(iptv_order_label(LID, 0, 0), "Chan 11"));
  CHECK(iptv_order_move(LID, -1, -1, -1));
  CHECK(!strcmp(iptv_order_label(LID, -1, 1), "Sport"));
  CHECK(fetches == 3 && !strncmp(lastFetchUrl, "http://new.example", 18));
  body = playlist(50, 1, 9);
  answer_fetch(200, body);
  CHECK(iptv_meta_rev() != revBefore); /* the addresses may have changed: details are made again */
  CHECK(iptv_generation() != genBefore); /* (a new order: the rows are made again) */
  cJSON *m2 = iptv_meta(id0);
  CHECK(m2 != NULL);
  if (m2) {
    cJSON *v = cJSON_GetArrayItem(cJSON_GetObjectItem(m2, "videos"), 0);
    cJSON *s = cJSON_GetArrayItem(cJSON_GetObjectItem(v, "streams"), 0);
    CHECK(strstr(cJSON_GetObjectItem(s, "url")->valuestring, "?t=9") != NULL);
    cJSON_Delete(m2);
  }
  free(body);

  /* a fetch that fails, or brings no playlist, keeps the copy that stands in */
  iptv_refresh_now();
  iptv_tick(0);
  answer_fetch(0, NULL);
  CHECK(iptv_info(0, &in) && in.state == IPTV_NO_ANSWER && in.channels == 12);
  iptv_tick(0);
  answer_fetch(200, "<html>Account expired</html>");
  if (strstr(lastFetchUrl, "/player_api.php")) { /* (an Xtream login: asked the other way too) */
    answer_fetch(200, "<html>Account expired</html>");
    answer_fetch(200, "<html>Account expired</html>");
  }
  CHECK(iptv_info(1, &in) && in.state == IPTV_NOT_A_LIST && in.channels == 50);
  iptv_refresh_now();
  iptv_tick(0);
  answer_fetch(200, "#EXTM3U\n#EXTINF:-1,Nord\nudp://@239.0.0.1:1234\n");
  CHECK(iptv_info(0, &in) && in.state == IPTV_NO_ADDRESS && in.channels == 12 && !in.skipped);
  iptv_tick(0);
  answer_fetch(0, NULL);
  if (strstr(lastFetchUrl, "/player_api.php"))
    answer_fetch(0, NULL);
  iptv_catalog(defs[3].url, 0, 20, 1, on_items, NULL);
  pump();
  CHECK(got && got->n > 0);
  clear_got();
  CHECK(iptv_meta(id0) != NULL);

  /* a playlist without channels here (just added) that nothing answers: asked again after 1 minute, 2, 4 ... and not
     half an hour later; once it came, the next failure starts at 1 minute again */
  {
    CHECK(iptv_add_url("Late", "http://late.example/list.m3u") == 1);
    static const int wait[] = { 60, 120, 240, 480, 960, 1800, 1800 };
    for (int i = 0; i < 7; i++) {
      answer_fetch(i == 2 ? 503 : 0, NULL);
      int was = fetches;
      shift += wait[i] - 2;
      iptv_tick(0);
      CHECK(fetches == was);
      shift += 3;
      iptv_tick(0);
      CHECK(fetches == was + 1 && strstr(lastFetchUrl, "late.example"));
    }
    char *late = playlist(3, 0, 1);
    answer_fetch(200, late);
    free(late);
    CHECK(iptv_info(2, &in) && in.state == IPTV_OK && in.channels == 3);
    int was = fetches;
    shift += 3600;
    iptv_tick(0);
    CHECK(fetches == was);
    iptv_remove(in.id);
    CHECK(iptv_count() == 2);
  }

  /* Favorites and named folders aggregate across playlists, with source filtering. */
  IptvChoice pref = { .favorite = 1, .number = 72, .folder = "Family" };
  CHECK(iptv_customize(LID, 0, 0, &pref));
  CHECK(!iptv_customize(LID, 0, 1, &pref)); /* repeated number */
  CHECK(iptv_customize(newId, 0, 0, &pref));
  CHECK(iptv_live_defs(defs, 40, "") == 8);
  CHECK(!strcmp(defs[0].title, "Favorites") && !strcmp(defs[1].title, "Family"));
  iptv_catalog(defs[0].url, 0, 1, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 1 && gotMore && !strncmp(got->items[0].name, "72 · ", 6));
  char protectedId[64];
  snprintf(protectedId, sizeof protectedId, "%s", got->items[0].id);
  clear_got();
  iptv_catalog(defs[1].url, 1, 1, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 1 && !gotMore && strstr(got->items[0].id, newId));
  clear_got();
  { /* a channel by its id: its category and playlist, a favourite made and undone with its number and folder kept */
    char group[64], list[64];
    IptvChoice was;
    CHECK(iptv_channel_facts(protectedId, group, sizeof group, list, sizeof list) && *list);
    CHECK(!iptv_channel_facts("iptv:aaaaaaaa:000000000000", group, sizeof group, list, sizeof list) && !*list);
    CHECK(iptv_channel_favorite(protectedId, -1) == 1 && iptv_channel_favorite(protectedId, 0) == 0);
    CHECK(iptv_choice(LID, 0, 0, &was) && !was.favorite && was.number == 72 && *was.folder);
    CHECK(iptv_channel_favorite(protectedId, -1) == 0 && iptv_channel_favorite(protectedId, 1) == 1);
    CHECK(iptv_choice(LID, 0, 0, &was) && was.favorite && was.number == 72);
    CHECK(!iptv_channel_favorite("tt0111161", 1));
  }
  CHECK(iptv_live_defs(defs, 40, "iptv:aaaaaaaa") == 5);
  pref.hidden = 1;
  CHECK(iptv_customize(LID, 0, 0, &pref));
  CHECK(iptv_live_defs(defs, 40, "iptv:aaaaaaaa") == 3);
  iptv_catalog(defs[0].url, 0, 10, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 3 && strcmp(got->items[0].id, protectedId));
  clear_got();
  pref.hidden = 0;
  CHECK(iptv_customize(LID, 0, 0, &pref));
  IptvChoice category = { .hidden = 1 };
  CHECK(iptv_customize(LID, -1, 0, &category));
  CHECK(iptv_live_defs(defs, 40, "iptv:aaaaaaaa") == 2);
  category.hidden = 0;
  CHECK(iptv_customize(LID, -1, 0, &category));
  CHECK(iptv_live_defs(defs, 40, "") == 8);
  CHECK(!iptv_pin(LID, IPTV_PIN_SET, "123"));
  CHECK(iptv_pin(LID, IPTV_PIN_SET, "4862"));
  CHECK(iptv_info(0, &in) && in.locked && in.protectedList);
  CHECK(!iptv_allowed(protectedId) && !iptv_meta(protectedId));
  {
    char group[64], list[64];
    CHECK(!iptv_channel_facts(protectedId, group, sizeof group, list, sizeof list) && !*group && !*list);
    CHECK(!iptv_channel_favorite(protectedId, 0));
  }
  CHECK(!iptv_order_count(LID, -1) && !iptv_customize(LID, 0, 0, &pref));
  CHECK(!iptv_live_defs(defs, 40, "iptv:aaaaaaaa"));
  iptv_catalog(defs[1].url, 0, 10, 0, on_items, NULL);
  pump();
  CHECK(got && got->n == 1 && strstr(got->items[0].id, newId));
  clear_got();
  iptv_remove(LID);
  CHECK(iptv_count() == 2);
  CHECK(!iptv_pin(LID, IPTV_PIN_UNLOCK, "4861"));
  CHECK(iptv_pin(LID, IPTV_PIN_UNLOCK, "4862") && iptv_allowed(protectedId));
  CHECK(iptv_pin(LID, IPTV_PIN_LOCK, NULL) && !iptv_allowed(protectedId));
  CHECK(iptv_pin(LID, IPTV_PIN_REMOVE, "4862") && iptv_allowed(protectedId));

  /* Guide with a UTC timestamp and a timezone offset, out of order. */
  const char *xml = "<tv><programme channel='abc' start='20300101110000 +0100' stop='20300101110000 +0000'>"
                    "<title lang='en'>Sport</title></programme>"
                    "<programme start='20300101090000 +0000' channel='abc' stop='20300101100000 +0000'>"
                    "<title>Arts &amp; culture</title></programme></tv>";
  time_t sample = 1893490200; /* 2030-01-01 09:30 UTC */
  IptvGuide *guide = iptv_guide_read((const unsigned char *)xml, strlen(xml), sample);
  char schedule[256];
  CHECK(iptv_schedule(guide, "abc", sample, schedule, sizeof schedule, 3) == 2);
  CHECK(strstr(schedule, "Arts & culture") && strstr(schedule, "Sport") &&
        strstr(schedule, "Arts & culture") < strstr(schedule, "Sport"));
  CHECK(!iptv_schedule(guide, "xyz", sample, schedule, sizeof schedule, 3));
  CHECK(iptv_schedule(guide, "abc", sample + 3600, schedule, sizeof schedule, 3) == 1);
  IptvShow shows[4];
  CHECK(iptv_guide_shows(guide, "abc", sample, shows, 4) == 2);
  CHECK(!strcmp(shows[0].title, "Arts & culture") && shows[0].start == sample - 1800 && shows[0].stop == sample + 1800);
  CHECK(!strcmp(shows[1].title, "Sport") && shows[1].start == shows[0].stop && shows[1].stop == sample + 5400);
  CHECK(iptv_guide_shows(guide, "abc", sample, shows, 1) == 1);
  CHECK(iptv_guide_shows(guide, "abc", sample + 1800, shows, 4) == 1 && !strcmp(shows[0].title, "Sport"));
  CHECK(!iptv_guide_shows(guide, "ab", sample, shows, 4) && !iptv_guide_shows(NULL, "abc", sample, shows, 4));
  iptv_guide_free(guide);
  CHECK(!iptv_guide_read((const unsigned char *)xml, 60, sample));
  /* what guides out there hold: numeric references, CDATA, times without seconds or with a named zone, gzip */
  const char *wild = "<tv><programme start='203001010900' stop='20300101110000 UTC' channel='a&#38;b'>"
                     "<title>Don&#039;t &#x4C;ook &#233;t&#xE9; &#8364; &#0; &#xD800; &#38</title>"
                     "<desc lang='en'> Caf&#233; &amp; more </desc></programme>"
                     "<programme start='20300101110000 -0130' stop='20300101160000 GMT' channel='a&amp;b'>"
                     "<title><![CDATA[Tom & Jerry <live> &amp;]]></title>"
                     "<desc><![CDATA[<b>&amp;]]></desc></programme></tv>";
  for (int gz = 0; gz < 2; gz++) {
    unsigned char packed[2000];
    size_t pn = strlen(wild);
    memcpy(packed, wild, pn);
    if (gz) { /* (cut in two gzip members, one after the other) */
      size_t half = pn / 2, o = 0;
      for (int k = 0; k < 2; k++) {
        z_stream z;
        memset(&z, 0, sizeof z);
        CHECK(deflateInit2(&z, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        z.next_in = (Bytef *)(uintptr_t)(wild + (k ? half : 0));
        z.avail_in = (uInt)(k ? pn - half : half);
        z.next_out = packed + o;
        z.avail_out = (uInt)(sizeof packed - o);
        CHECK(deflate(&z, Z_FINISH) == Z_STREAM_END);
        o = sizeof packed - z.avail_out;
        deflateEnd(&z);
      }
      pn = o;
    }
    guide = iptv_guide_read(packed, pn, sample);
    CHECK(iptv_guide_shows(guide, "a&b", sample, shows, 4) == 2);
    CHECK(!strcmp(shows[0].title, "Don't Look \xc3\xa9t\xc3\xa9 \xe2\x82\xac &#0; &#xD800; &#38"));
    CHECK(shows[0].start == sample - 1800 && shows[0].stop == sample + 5400);
    CHECK(!strcmp(shows[1].title, "Tom & Jerry <live> &amp;") && shows[1].start == sample + 10800);
    char said[64];
    CHECK(iptv_guide_desc(guide, "a&b", shows[0].start, said, sizeof said) && !strcmp(said, "Caf\xc3\xa9 & more "));
    CHECK(iptv_guide_desc(guide, "a&b", shows[1].start, said, sizeof said) && !strcmp(said, "<b>&amp;"));
    CHECK(iptv_guide_desc(guide, "a&b", shows[1].start, said, 4) && !strcmp(said, "<b>"));
    CHECK(!iptv_guide_desc(guide, "a&b", shows[1].start + 1, said, sizeof said) && !*said);
    CHECK(!iptv_guide_desc(guide, "b", shows[1].start, said, sizeof said));
    iptv_guide_free(guide);
  }
  for (int k = 0; k < 3000; k++) { /* every time as timegm reads it, whatever the date and the zone */
    time_t at = (time_t)(((unsigned long long)k * 2654435761u) % 7000000000ull) + 86400, till = at + 60,
           off = (k % 29 - 14) * 3600, local = at + off;
    char st[40], en[40], one[300];
    strftime(st, sizeof st, "%Y%m%d%H%M%S", gmtime(&local));
    strftime(en, sizeof en, "%Y%m%d%H%M%S", gmtime(&till));
    snprintf(one, sizeof one, "<programme start='%s %c%02d00' stop='%s' channel='c'><title>x</title></programme>", st,
             off < 0 ? '-' : '+', abs((int)(off / 3600)), en);
    guide = iptv_guide_read((const unsigned char *)one, strlen(one), at - 5);
    CHECK(iptv_guide_shows(guide, "c", at - 5, shows, 4) == 1 && shows[0].start == at && shows[0].stop == till);
    iptv_guide_free(guide);
  }
  CHECK(!iptv_guide_set(LID, "file:///test.xml"));
  CHECK(iptv_guide_set(LID, "https://tv.example/guide.xml"));
  CHECK(!strcmp(lastFetchUrl, "https://tv.example/guide.xml"));
  time_t now = time(NULL), end = now + 3600, start = now - 60;
  char a[40], b[40], program[512];
  strftime(a, sizeof a, "%Y%m%d%H%M%S", gmtime(&start));
  strftime(b, sizeof b, "%Y%m%d%H%M%S", gmtime(&end));
  snprintf(program, sizeof program, "<tv><programme start='%s' stop='%s' channel='c11'>"
           "<title>Local news</title></programme></tv>", a, b);
  answer_fetch(200, program);
  guide_wait();
  CHECK(iptv_info(0, &in) && in.guideState == 2);
  /* the address changed while the last one is read: that guide is dropped, and the new one is waited for */
  CHECK(iptv_guide_set(LID, "https://tv.example/old.xml"));
  answer_fetch(200, program);
  CHECK(iptv_guide_set(LID, "https://tv.example/guide.xml"));
  guide_wait();
  CHECK(iptv_info(0, &in) && in.guideState == 1);
  answer_fetch(200, "<tv></tv>");
  guide_wait();
  CHECK(iptv_info(0, &in) && in.guideState == -1);
  CHECK(iptv_guide_set(LID, "https://tv.example/guide.xml"));
  answer_fetch(200, program);
  guide_wait();
  CHECK(iptv_info(0, &in) && in.guideState == 2);
  Item channel;
  CHECK(iptv_item(LID, 0, 0, &channel) && strstr(channel.description, "Local news"));
  CHECK(iptv_programme(LID, 0, 0, 0, schedule, sizeof schedule) && strstr(schedule, "Local news"));
  CHECK(!iptv_programme(LID, 0, 0, 1, schedule, sizeof schedule));
  CHECK(iptv_channel_shows(channel.id, now, shows, 4) == 1 && !strcmp(shows[0].title, "Local news") &&
        shows[0].start == start && shows[0].stop == end);
  CHECK(!iptv_channel_shows(channel.id, end, shows, 4) && !iptv_channel_shows("iptv:00000000:x", now, shows, 4));
  CHECK(iptv_guide_set(LID, ""));
  CHECK(iptv_item(LID, 0, 0, &channel) && !strstr(channel.description, "Local news"));
  CHECK(!iptv_channel_shows(channel.id, now, shows, 4));

  /* an Xtream login becomes its M3U address */
  CHECK(iptv_add_xtream("", "", "me", "pw") == 0 && iptv_add_xtream("", "tv.example", "", "pw") == 0);
  CHECK(iptv_add_xtream("Mine", "tv.example:25461", "me", "p w") == 1);
  CHECK(iptv_count() == 3);
  CHECK(!strcmp(lastFetchUrl, "http://tv.example:25461/get.php?username=me&password=p%20w&type=m3u_plus&output=ts"));
  { /* a panel that refuses its playlist: the categories and the channels are asked for instead */
    IptvInfo x;
    int was = fetches;
    answer_fetch(884, "");
    CHECK(fetches == was + 1 && strstr(lastFetchUrl, "/player_api.php?username=me&password=p%20w&action=get_live_cat"));
    CHECK(iptv_info(2, &x) && x.refreshing);
    answer_fetch(200, "[{\"category_id\":\"5\",\"category_name\":\"News\"}]");
    CHECK(fetches == was + 2 && strstr(lastFetchUrl, "&action=get_live_streams"));
    answer_fetch(200, "[{\"name\":\"One\",\"stream_id\":1,\"category_id\":\"5\"},{\"name\":\"Two\",\"stream_id\":2}]");
    CHECK(iptv_info(2, &x) && !x.refreshing && x.state == IPTV_OK && x.channels == 2);
    /* it gives neither: said once, with nothing more asked, and the channels it had stay */
    iptv_refresh_now();
    for (int i = 0; i < 8; i++) {
      iptv_tick(0);
      if (strstr(lastFetchUrl, "tv.example:25461/get.php") && fetchCb)
        break;
      if (fetchCb)
        answer_fetch(0, NULL);
    }
    CHECK(strstr(lastFetchUrl, "tv.example:25461/get.php") != NULL);
    was = fetches;
    answer_fetch(403, "");
    answer_fetch(429, ""); /* (its categories: without them hidden ones would show, so nothing is taken) */
    CHECK(fetches == was + 1 && iptv_info(2, &x) && !x.refreshing && x.state == IPTV_NO_ANSWER && x.channels == 2);
    /* no network, or a panel that hangs up: asked the other way once, and no more */
    iptv_refresh_now();
    for (int i = 0; i < 8; i++) {
      iptv_tick(0);
      was = fetches;
      if (!fetchCb)
        continue;
      answer_fetch(0, NULL);
      CHECK(fetches == was + (fetchCb ? 1 : 0));
      if (fetchCb) {
        CHECK(strstr(lastFetchUrl, "get_live_categories") != NULL);
        answer_fetch(0, NULL);
        CHECK(!fetchCb && fetches == was + 1);
      }
    }
    /* its playlist came with films once: one failed refresh does not put the channels alone in its place */
    for (int turn = 0; turn < 2; turn++) {
      iptv_refresh_now();
      for (int i = 0; i < 8 && !(strstr(lastFetchUrl, "tv.example:25461/get.php") && fetchCb); i++) {
        iptv_tick(0);
        if (fetchCb && !strstr(lastFetchUrl, "tv.example:25461/get.php"))
          answer_fetch(0, NULL);
      }
      was = fetches;
      if (turn)
        answer_fetch(503, "");
      else
        answer_fetch(200, "#EXTM3U\n#EXTINF:-1,One\nhttp://tv.example:25461/me/p/1.ts\n#EXTINF:-1,A film\n"
                          "http://tv.example:25461/movie/me/p/2.mkv\n#EXTINF:-1,B film\n"
                          "http://tv.example:25461/movie/me/p/3.mkv\n");
      CHECK(!strstr(lastFetchUrl, "player_api") && iptv_info(2, &x) && !x.refreshing && x.channels == 3 &&
            x.state == (turn ? IPTV_NO_ANSWER : IPTV_OK));
    }
  }
  CHECK(iptv_add_xtream("Over", "x.example", "u", "p") == -1); /* the most playlists */
  CHECK(iptv_add_url("", "http://over.example/l.m3u") == -1);

  /* the phone page: checked on its thread, added by the main thread */
  CHECK(iptv_from_phone("m3u\nName\nhttp://phone.example/l.m3u") == -2); /* (no room: three are kept) */
  iptv_phone_ready();
  CHECK(httpHandler != NULL);
  char delId[9];
  CHECK(iptv_info(2, &in));
  snprintf(delId, sizeof delId, "%s", in.id);
  unsigned wr0 = (unsigned)writesEmpty;
  iptv_remove(delId);
  CHECK(iptv_count() == 2 && writesEmpty == (int)wr0 + 1); /* its copy is emptied */
  CHECK(iptv_from_phone("") == 0 && iptv_from_phone("m3u\nN\nftp://x/y") == 0 &&
        iptv_from_phone("xtream\nN\nh\n\np") == 0);
  CHECK(iptv_from_phone("other\nN\nhttp://x/y") == 0 && iptv_from_phone(NULL) == 0);
  CHECK(iptv_from_phone("m3u\r\nPhone list\r\nhttp://phone.example/l.m3u\r\n") == 1);
  unsigned pg = iptv_phone_generation();
  iptv_tick(0);
  CHECK(iptv_phone_generation() == pg + 1 && iptv_count() == 3 && iptv_info(2, &in) && !strcmp(in.name, "Phone list"));
  iptv_remove(in.id);
  CHECK(iptv_from_phone("xtream\nFrom phone\nphone.example:99\nu\np") == 1);
  iptv_tick(0);
  CHECK(iptv_count() == 3 && iptv_info(2, &in) && !strcmp(in.name, "From phone"));
  CHECK(strstr(lastFetchUrl, "http://phone.example:99/get.php?username=u&password=p&") != NULL);
  /* an Xtream list over 16 MiB: the network gives its start (one byte over), and the first channels are kept and
     shown as such, rather than the whole list refused as "Could not reach it" */
  CHECK(lastMaxBody == IPTV_MAX_BYTES + 1);
  {
    size_t cap = IPTV_MAX_BYTES + 1, o = 0;
    char *big = malloc(cap + 1), pad[1001];
    memset(pad, 'a', 1000);
    pad[1000] = 0;
    if (big) {
      o = (size_t)snprintf(big, cap + 1, "#EXTM3U\n");
      for (int i = 0; o < cap; i++) {
        char e[1200];
        int k =
            snprintf(e, sizeof e,
                     "#EXTINF:-1 tvg-logo=\"http://l/%s.png\" group-title=\"Big\",Big %d\nhttp://b/%d.ts\n", pad, i, i);
        size_t take = o + (size_t)k > cap ? cap - o : (size_t)k;
        memcpy(big + o, e, take);
        o += take;
      }
      big[o] = 0; /* (cut inside an entry, as a transfer stopped at the limit) */
      answer_fetch(200, big);
      free(big);
      CHECK(iptv_info(2, &in) && in.state == IPTV_OK && in.truncated && in.channels > 10000 &&
            in.channels < IPTV_MAX_CHANNELS);
    }
  }

  /* removal: the channel is gone with its playlist */
  iptv_remove(LID);
  CHECK(iptv_count() == 2 && iptv_meta(firstId) == NULL);
  iptv_remove("zzzzzzzz");
  CHECK(iptv_count() == 2);

  /* what is kept holds the addresses, in a file of its own; the store (state.json) was never given any */
  CHECK(storeSets == 0);
  f = fopen(path, "rb");
  char buf[4000] = "";
  size_t got_n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
  if (f)
    fclose(f);
  buf[got_n] = 0;
  CHECK(strstr(buf, "http://phone.example:99/get.php") != NULL && !strstr(buf, "kept.example"));
  unlink(path);
  leave_dir();
  if (fails) {
    fprintf(stderr, "%d check(s) failed\n", fails);
    return 1;
  }
  printf("iptv lists: all checks passed\n");
  return 0;
}
