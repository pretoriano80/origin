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
    "tt1\torigin://detail/movie/tt1\tL'Astronauta \"uno\"\thttps://image.tmdb.org/a.jpg\t\t1\t0\t1\t0\t0\t10\t100\n"
    "tt2\torigin://detail/series/tt2\tSerie\t\t\t0\t1\t0\t1\t2\t0\t0\n"
    "broken line\n"
    "k:3\torigin://detail/series/k:3\tAnime\thttps://x/p.jpg\t\t0\t0\t0\t0\t17\t0\t0\n";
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
  char *j = homecards_json(LIST, "io.test.app", "Continue Watching", "Next episodes", &n);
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
  cJSON_Delete(o);
  assert(!homecards_json("", "a", "w", "n", &n) && !n);

  /* the order: six of each, then the rest; every title once */
  unsigned char up[20];
  int ord[20], seen[20] = { 0 };
  for (int i = 0; i < 20; i++)
    up[i] = i >= 9; /* nine begun, eleven next */
  homecards_order(up, 20, ord);
  for (int i = 0; i < 20; i++)
    seen[ord[i]]++;
  for (int i = 0; i < 20; i++)
    assert(seen[i] == 1);
  assert(ord[0] == 0 && ord[5] == 5 && ord[6] == 9 && ord[11] == 14 && ord[12] == 6 && ord[15] == 15);
  memset(up, 1, sizeof up);
  homecards_order(up, 20, ord);
  assert(ord[0] == 0 && ord[19] == 19);

  /* links */
  char t[400];
  assert(homecards_target("{\"contentTarget\":\"origin://detail/movie/tt1\"}", t, sizeof t) && !strcmp(t, "origin://detail/movie/tt1"));
  assert(homecards_target("{\"message\":\"relaunch\",\"parameters\":{\"contentTarget\":\"stremio:///detail/movie/tt2\"}}", t, sizeof t));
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
  give("tt9\torigin://detail/movie/tt9\tX\t\t\t1\t0\t0\t0\t0\t0\t0\n");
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
