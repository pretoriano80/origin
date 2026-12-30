#include <assert.h>
#include <dlfcn.h>
#include <string.h>
/* the library's message function, which homecards_listen looks up */
static const char *lib_message(void *m) {
  return m;
}
const char *(*HELPER_HLunaServiceMessage)(void *);
static void *t_dlopen(const char *n, int f) {
  (void)f;
  assert(!strcmp(n, "libhelpers.so.2"));
  return (void *)1;
}
static void *t_dlsym(void *h, const char *n) {
  if (!strcmp(n, "HELPER_HLunaServiceMessage"))
    return (void *)&HELPER_HLunaServiceMessage;
  assert(h == (void *)1 && !strcmp(n, "HLunaServiceMessage"));
  return *(void **)&(const char *(*[1])(void *)){ lib_message };
}
#include "homecards.h"
#define dlopen t_dlopen
#define dlsym t_dlsym
#include "platform/webos/homecards_webos.c"

static char linked[400];
void app_link(const char *u) {
  snprintf(linked, sizeof linked, "%s", u);
}
int debug_logs_on(void) {
  return 1;
}
const char *T(const char *s) {
  return s;
}
/* the TV: which ways it takes, and what it was given */
static int takes, calls;
static char last[20000];
char *plat_luna_call(const char *uri, const char *payload, int ms) {
  (void)ms;
  calls++;
  int root = strstr(uri, "hbchannel") != NULL, second;
  if (!root) {
    second = strstr(uri, "com.webos.service.") != NULL;
    snprintf(last, sizeof last, "%s", payload);
  } else {
    cJSON *j = cJSON_Parse(payload);
    const char *cmd = cJSON_GetObjectItem(j, "command")->valuestring;
    second = strstr(cmd, "luna://com.webos.service.") != NULL;
    char sh[21000]; /* what a shell makes of the payload's word */
    snprintf(sh, sizeof sh, "said() { printf '%%s' \"$4\"; }; said%s", cmd + strlen("luna-send"));
    FILE *f = popen(sh, "r");
    last[fread(last, 1, sizeof last - 1, f)] = 0;
    pclose(f);
    cJSON_Delete(j);
  }
  if (!(takes >> (root * 2 + second) & 1))
    return strdup(root ? "{\"returnValue\":true,\"stdoutString\":\"\"}"
                       : "{\"returnValue\":false,\"errorText\":\"Not permitted to send to it\"}");
  return strdup(root ? "{\"returnValue\":true,\"stdoutString\":\"{\\\"returnValue\\\":true}\\n\"}" : "{\"returnValue\":true}");
}
static const char LIST[] =
    "tt1\torigin://detail/movie/tt1\tL'Astronauta \"uno\"\thttps://image.tmdb.org/a.jpg\t\t1\t0\t1\t0\t0\t10\t100\tContinue Watching\n"
    "tt2\torigin://detail/series/tt2\tSerie\t\t\t0\t1\t0\t1\t2\t0\t0\tNext episodes\n"
    "broken line\n"
    "k:3\torigin://detail/series/k:3\tAnime\thttps://x/p.jpg\t\t0\t0\t0\t0\t17\t0\t0\tPopular \xc2\xb7 Series\n";
static void give(const char *l) {
  plat_watch_next(l);
  plat_watch_next_finish(5000);
}
static void fresh(int t) {
  takes = t;
  way = -1;
  gaveUp = calls = 0;
  free(given);
  given = NULL;
  last[0] = 0;
}
int main(void) {
  int n;
  char *j = homecards_json(LIST, "io.test.app", &n);
  assert(n == 3);
  cJSON *o = cJSON_Parse(j), *a = cJSON_GetObjectItem(o, "contents"), *c = cJSON_GetArrayItem(a, 1);
  assert(!strcmp(cJSON_GetObjectItem(o, "launchPointId")->valuestring, "io.test.app_default"));
  assert(cJSON_GetArraySize(a) == 4 && !strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(a, 0), "type")->valuestring, "title"));
  assert(!strcmp(cJSON_GetObjectItem(c, "titleText")->valuestring, "L'Astronauta \"uno\""));
  assert(!strcmp(cJSON_GetObjectItem(c, "category")->valuestring, "Continue Watching"));
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(c, "onClick"), "contentId")->valuestring, "origin://detail/movie/tt1"));
  assert(cJSON_GetObjectItem(cJSON_GetObjectItem(c, "image"), "width")->valueint == 480);
  c = cJSON_GetArrayItem(a, 2);
  assert(!strcmp(cJSON_GetObjectItem(c, "titleText")->valuestring, "Serie · S1 E2"));
  assert(!strcmp(cJSON_GetObjectItem(c, "category")->valuestring, "Next episodes") && !cJSON_GetObjectItem(c, "image"));
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(a, 3), "titleText")->valuestring, "Anime · E17"));
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(a, 3), "category")->valuestring, "Popular · Series"));
  cJSON_Delete(o);
  assert(!homecards_json("", "a", &n) && !n);

  /* the room shared among the rows: evenly, and what a short row leaves goes to the others */
#define SHARE(room, ...)                                                                                               \
  (memcpy(have, (int[]){ __VA_ARGS__ }, sizeof((int[]){ __VA_ARGS__ })),                                               \
   homecards_share(have, sizeof((int[]){ __VA_ARGS__ }) / sizeof(int), room, take))
#define IS(...) (!memcmp(take, (int[]){ __VA_ARGS__ }, sizeof((int[]){ __VA_ARGS__ })))
  int have[10], take[10];
  SHARE(12, 16, 16);
  assert(IS(6, 6));
  SHARE(16, 16, 16);
  assert(IS(8, 8));
  SHARE(12, 16, 16, 16);
  assert(IS(4, 4, 4));
  SHARE(12, 16, 16, 16, 16);
  assert(IS(3, 3, 3, 3));
  SHARE(12, 2, 16, 0, 16);
  assert(IS(2, 5, 0, 5));
  SHARE(12, 3, 1);
  assert(IS(3, 1));
  SHARE(12, 0, 0);
  assert(IS(0, 0));
  SHARE(12, 16);
  assert(IS(12));

  /* the catalogues chosen */
  char v[40];
  assert(homecards_with("", "0a1b2c3d", 1, v, sizeof v) && !strcmp(v, "0a1b2c3d"));
  assert(homecards_with("0a1b2c3d", "11111111", 1, v, sizeof v) && !strcmp(v, "0a1b2c3d,11111111"));
  assert(homecards_has(v, "11111111") && homecards_has(v, "0a1b2c3d") && !homecards_has(v, "1111") && !homecards_has(v, ""));
  assert(homecards_with("a,b,c", "b", 0, v, sizeof v) && !strcmp(v, "a,c"));
  assert(homecards_with("a,b,c", "b", 1, v, sizeof v) && !strcmp(v, "a,c,b")); /* (once) */
  assert(homecards_with("b", "b", 0, v, sizeof v) && !*v);
  char tight[8];
  assert(!homecards_with("aaa,bbb", "ccc", 1, tight, sizeof tight));

  /* links */
  char t[400];
  assert(homecards_target("{\"contentTarget\":\"origin://detail/movie/tt1\"}", t, sizeof t) && !strcmp(t, "origin://detail/movie/tt1"));
  assert(homecards_target("{\"message\":\"relaunch\",\"parameters\":{\"contentTarget\":\"stremio:///detail/movie/tt2\"}}", t, sizeof t));
  assert(homecards_target("{\"contentTarget\":\"origin://detail/movie/tt1?play\"}", t, sizeof t) && !strcmp(t, "origin://detail/movie/tt1?play"));
  assert(!homecards_target("{\"contentTarget\":\"https://example.com/\"}", t, sizeof t));
  assert(!homecards_target("{\"contentTarget\":5}", t, sizeof t));
  assert(!homecards_target("{\"contentTarget\":", t, sizeof t) && !homecards_target(NULL, t, sizeof t));

  /* each way in turn: the TV gets the same text, quotes and all, and the next call goes straight there */
  for (int w = 0; w < 4; w++) {
    fresh(1 << w);
    give(LIST);
    assert(plat_watch_next_told() && way == w);
    give(""); /* removed */
    assert(plat_watch_next_told() && !strcmp(last, "{\"launchPoints\":[\"io.test.app_default\"]}"));
    calls = 0;
    give(LIST);
    assert(calls == 2); /* (given, and looked at for the log) */
    calls = 0;
    give(LIST);
    assert(!calls && plat_watch_next_told()); /* the same cards again: nothing to say */
  }
  fresh(4);
  n = 0;
  takes = 0;
  give(LIST); /* refused everywhere: said to be untold, and not tried at each change */
  assert(!strcmp(last, j) && calls == 4 && !plat_watch_next_told());
  give("tt9\torigin://detail/movie/tt9\tX\t\t\t1\t0\t0\t0\t0\t0\t0\tMy List\n");
  assert(calls == 4);
  give("");
  assert(!plat_watch_next_told());
  takes = 1;
  give(LIST); /* the setting changed since: tried again */
  assert(plat_watch_next_told());
  free(j);

  /* a card picked while the app runs */
  HELPER_HLunaServiceMessage = lib_message;
  homecards_listen();
  char *m = "{\"message\":\"relaunch\",\"parameters\":{\"contentTarget\":\"origin://detail/movie/tt7\"}}";
  assert(HELPER_HLunaServiceMessage != lib_message && HELPER_HLunaServiceMessage(m) == m && !strcmp(linked, "origin://detail/movie/tt7"));
  linked[0] = 0;
  assert(HELPER_HLunaServiceMessage("{\"message\":\"registered\",\"contentTarget\":\"origin://detail/movie/tt7\"}") && !*linked);
  assert(!HELPER_HLunaServiceMessage(NULL));
  const char *(*ours)(void *) = HELPER_HLunaServiceMessage;
  homecards_listen(); /* not the library's own any more: left alone */
  assert(HELPER_HLunaServiceMessage == ours);
  puts("homecards: all ok");
  return 0;
}
