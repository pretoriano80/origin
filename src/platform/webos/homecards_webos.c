/* The home screen's cards (homecards.h): given to the TV by a worker, and a card picked while the app runs */
#include "homecards.h"
#include "core/app.h"
#include "core/debuglog.h"
#include "core/i18n.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char *want; /* what is still to be given: the newest only */
static int wantN, busy, done;
static char *given; /* the worker's alone: what the TV has from this run */
static int way = -1, gaveUp;

static const char *const NAME[] = { "luna://com.webos.applicationManager",
                                    "luna://com.webos.service.applicationManager" };
static int took(const char *reply) {
  cJSON *j = reply ? cJSON_Parse(reply) : NULL;
  int ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "returnValue"));
  cJSON_Delete(j);
  return ok;
}
/* The TV's answer (to free) by one way: 0 and 1 the app's own connection, 2 and 3 as root, through the Homebrew
   Channel: some TVs refuse an app these calls */
static char *ask(int w, const char *method, const char *payload) {
  char uri[120];
  snprintf(uri, sizeof uri, "%s/%s", NAME[w & 1], method);
  if (w < 2)
    return plat_luna_call(uri, payload, 4000);
  char *q = homecards_quote(payload), *out = NULL;
  size_t cap = q ? strlen(q) + sizeof uri + 40 : 0;
  char *cmd = q ? malloc(cap) : NULL;
  if (cmd) {
    snprintf(cmd, cap, "luna-send -n 1 %s %s", uri, q);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "command", cmd);
    char *body = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    char *r = body ? plat_luna_call("luna://org.webosbrew.hbchannel.service/exec", body, 6000) : NULL;
    free(body);
    cJSON *j = r ? cJSON_Parse(r) : NULL;
    const cJSON *so = cJSON_GetObjectItemCaseSensitive(j, "stdoutString");
    out = cJSON_IsString(so) && *so->valuestring ? strdup(so->valuestring) : r ? strdup(r) : NULL;
    if (cJSON_IsString(so) && !*so->valuestring && out)
      *out = 0; /* (the command ran and said nothing: that the Channel took it is no answer) */
    cJSON_Delete(j);
    free(r);
  }
  free(cmd);
  free(q);
  return out;
}
static int tell(const char *method, const char *payload) {
  static const char *const WAY[] = { "the app's connection", "the app's connection, the service's other name",
                                     "the Homebrew Channel", "the Homebrew Channel, the service's other name" };
  for (int i = way < 0 ? 0 : way; i < 4; i++) {
    char *r = ask(i, method, payload);
    int ok = took(r);
    if (ok && way != i)
      fprintf(stderr, "[homecards] %s: taken through %s\n", method, WAY[i]);
    if (!ok)
      fprintf(stderr, "[homecards] %s through %s: %.200s\n", method, WAY[i], r && *r ? r : "no answer");
    free(r);
    if (ok) {
      way = i;
      return 1;
    }
    if (way >= 0)
      return 0; /* (the way is known: this call is what the TV did not take) */
  }
  return 0;
}
static int put_away(void) {
  char p[260];
  snprintf(p, sizeof p, "{\"launchPoints\":[\"%s_default\"]}", SB_APP_ID);
  if (tell("removeAllContents", p))
    return 1;
  snprintf(p, sizeof p, "{\"launchPointId\":\"%s_default\",\"contents\":[]}", SB_APP_ID);
  return tell("setContents", p);
}
static void check(void) { /* what the TV says it has now, for the debug log */
  char p[260];
  snprintf(p, sizeof p, "{\"launchPointId\":\"%s_default\"}", SB_APP_ID);
  char *r = ask(way, "getContents", p);
  int n = 0;
  for (const char *s = r; s && (s = strstr(s, "\"targetAppId\"")); s++)
    n++;
  if (took(r))
    fprintf(stderr, "[homecards] the TV has %d card(s) of ours\n", n);
  else
    fprintf(stderr, "[homecards] getContents: %.200s\n", r && *r ? r : "no answer");
  free(r);
}
static void *worker(void *u) {
  (void)u;
  for (;;) {
    pthread_mutex_lock(&mu);
    char *w = want;
    int n = wantN, ok = 1;
    want = NULL;
    if (!w) {
      busy = 0;
      pthread_mutex_unlock(&mu);
      return NULL;
    }
    pthread_mutex_unlock(&mu);
    if (!*w) {
      gaveUp = 0; /* (switched off: another try when it comes back) */
      ok = put_away();
      fprintf(stderr, "[homecards] cards %s\n", ok ? "removed" : "not removed: again at the next start");
    } else if (gaveUp)
      ok = 0;
    else if (!given || strcmp(given, w)) {
      ok = tell("setContents", w);
      if (ok) {
        fprintf(stderr, "[homecards] %d card(s) given to the TV's home screen\n", n);
        if (debug_logs_on())
          check();
      } else if (way < 0) {
        gaveUp = 1;
        fprintf(stderr, "[homecards] this TV takes no cards: no more tries until the setting is changed\n");
      }
    }
    free(given);
    given = NULL;
    pthread_mutex_lock(&mu);
    done = ok;
    pthread_mutex_unlock(&mu);
    if (ok && *w)
      given = w;
    else
      free(w);
  }
}
int plat_watch_next_ok(void) {
  return 1;
}
void plat_watch_next(const char *list) {
  int n = 0;
  char *j = *list ? homecards_json(list, SB_APP_ID, T("Continue Watching"), T("Next episodes"), &n) : NULL;
  if (!j)
    j = strdup("");
  if (!j)
    return;
  pthread_mutex_lock(&mu);
  free(want);
  want = j;
  wantN = n;
  done = 0;
  int start = !busy;
  busy = 1;
  pthread_mutex_unlock(&mu);
  pthread_t t;
  if (start && pthread_create(&t, NULL, worker, NULL)) {
    pthread_mutex_lock(&mu);
    busy = 0;
    pthread_mutex_unlock(&mu);
  } else if (start)
    pthread_detach(t);
}
int plat_watch_next_told(void) {
  pthread_mutex_lock(&mu);
  int r = done && !busy;
  pthread_mutex_unlock(&mu);
  return r;
}
void plat_watch_next_finish(int ms) {
  for (int t = 0; t < ms; t += 20) {
    pthread_mutex_lock(&mu);
    int b = busy;
    pthread_mutex_unlock(&mu);
    if (!b)
      return;
    usleep(20000);
  }
}

/* ---- a card picked ----
   A start passes its parameters to main(). For an app that runs already, the TV sends them ("relaunch") to the
   registration SDL made; SDL brings the window back and drops them. LG's SDL reads each message through a pointer it
   exports (HELPER_HLunaServiceMessage, from the system's helper library), so ours stands in its place, looks at what
   passes, and gives it on unchanged. Only where that pointer is there and still holds the library's own function;
   elsewhere a card opens its title only when it starts the app. */
void plat_launch_target(const char *json) {
  char t[400];
  if (!homecards_target(json, t, sizeof t))
    return;
  fprintf(stderr, "[link] the home screen names a title\n");
  app_link(t);
}
typedef const char *(*MsgFn)(void *);
static MsgFn realMsg;
static const char *msg_look(void *m) {
  const char *p = realMsg(m);
  if (p && strstr(p, "\"relaunch\""))
    plat_launch_target(p);
  return p;
}
void homecards_listen(void) {
  MsgFn *slot = (MsgFn *)dlsym(RTLD_DEFAULT, "HELPER_HLunaServiceMessage");
  void *h = slot ? dlopen("libhelpers.so.2", RTLD_NOW | RTLD_NOLOAD) : NULL;
  MsgFn own = NULL;
  if (h)
    *(void **)(&own) = dlsym(h, "HLunaServiceMessage");
  int ok = own && (uintptr_t)slot % sizeof *slot == 0 && __atomic_load_n(slot, __ATOMIC_ACQUIRE) == own;
  if (ok) {
    realMsg = own;
    __atomic_store_n(slot, msg_look, __ATOMIC_RELEASE);
  }
  SB_DEBUG_LOG("[homecards] a card picked while the app runs: %s\n",
               ok      ? "heard"
               : !slot ? "not heard (this SDL has no message pointer)"
                       : "not heard (the message pointer is not the library's)");
}
