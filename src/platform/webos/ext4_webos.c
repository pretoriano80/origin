/* An EXT4 USB drive on a rooted TV (plat.h): packaging/webos/scripts/ext4-drive.sh does the work as root, run through
   the Homebrew Channel each time Origin opens. Nothing is left at the TV's start-up, so an uninstall leaves nothing
   there */
#include "core/app.h"
#include "core/store.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <pthread.h>
#include <unistd.h>

#define KEY "ext4Drive"
typedef enum { DO_ADOPT, DO_MOUNT, DO_REMOVE, DO_REMOVE_ALL } Do;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int busy; /* under mu: 1 a worker runs, 2 it has ended */
static char answer[24]; /* the worker's, read once it has ended */
static Do doing;

static Ext4State st;
static unsigned serial;
static int adopted, due = -1; /* due: what plat_ext4_remove asked for */
static int tries, asked; /* the tries since the drives in the TV last changed; one was made for them */
static unsigned drives;
static double nextAt, lookAt, dueAt;

static void state(Ext4State s) {
  if (s != st) {
    st = s;
    serial++;
  }
}
Ext4State plat_ext4_state(void) {
  return st;
}
unsigned plat_ext4_serial(void) {
  return serial;
}
int plat_ext4_can(void) {
  static int can = -1;
  if (can >= 0)
    return can;
  can = 0;
  FILE *f = fopen("/proc/filesystems", "r");
  char ln[128];
  while (f && fgets(ln, sizeof ln, f))
    if (!strcmp(ln + strcspn(ln, "\t") + 1, "ext4\n"))
      can = 1;
  if (f)
    fclose(f);
  return can;
}
void plat_ext4_remove(int cache) {
  due = cache ? DO_REMOVE_ALL : DO_REMOVE;
  dueAt = 0;
}
/* the word after the last ORIGIN_EXT4= in the script's text: "noroot" when the Homebrew Channel did not run it */
static void answer_of(const char *reply, char *o, size_t n) {
  cJSON *j = reply ? cJSON_Parse(reply) : NULL;
  const cJSON *so = cJSON_GetObjectItemCaseSensitive(j, "stdoutString");
  const char *s = cJSON_IsString(so) ? so->valuestring : "", *w = NULL;
  for (const char *p = s; (p = strstr(p, "ORIGIN_EXT4=")); w = p)
    p += 12;
  snprintf(o, n, "%.*s", w ? (int)strcspn(w, "\r\n") : 6, w ? w : "noroot");
  if (*s)
    fprintf(stderr, "[ext4] %s%s", s, s[strlen(s) - 1] == '\n' ? "" : "\n");
  const cJSON *se = cJSON_GetObjectItemCaseSensitive(j, "stderrString");
  if (cJSON_IsString(se) && *se->valuestring)
    fprintf(stderr, "[ext4] errors: %.400s\n", se->valuestring);
  if (!w)
    fprintf(stderr, "[ext4] the Homebrew Channel: %.200s\n", reply ? reply : "no answer");
  cJSON_Delete(j);
}
static void *worker(void *u) {
  (void)u;
  static const char *const WHAT[] = { "adopt", "mount", "remove", "remove cache" };
  char cmd[400], who[64] = "";
  if (doing == DO_MOUNT)
    snprintf(who, sizeof who, " %u %u %d", (unsigned)getuid(), (unsigned)getgid(), (int)getpid());
  snprintf(cmd, sizeof cmd, "/bin/sh /media/developer/apps/usr/palm/applications/%s/scripts/ext4-drive.sh %s%s",
           SB_APP_ID, WHAT[doing], who);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "command", cmd);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  char *r = body ? plat_luna_call("luna://org.webosbrew.hbchannel.service/exec", body, 10000) : NULL;
  free(body);
  char a[sizeof answer];
  answer_of(r, a, sizeof a);
  free(r);
  pthread_mutex_lock(&mu);
  memcpy(answer, a, sizeof a);
  busy = 2;
  pthread_mutex_unlock(&mu);
  return NULL;
}
static void run(Do what) {
  pthread_t t;
  doing = what;
  busy = 1; /* (no worker runs: nothing else reads it) */
  if (pthread_create(&t, NULL, worker, NULL))
    busy = 0;
  else
    pthread_detach(t);
}
/* which USB partitions the TV has now, as one number: 0 when it cannot be read */
static unsigned drives_now(void) {
  FILE *f = fopen("/proc/partitions", "r");
  if (!f)
    return 0;
  unsigned h = 5381;
  char ln[160];
  while (fgets(ln, sizeof ln, f)) {
    const char *s = strrchr(ln, ' ');
    if (s && !strncmp(s + 1, "sd", 2))
      for (s = ln; *s; s++)
        h = h * 33 + (unsigned char)*s;
  }
  fclose(f);
  return h;
}
static void ended(double now) {
  static const struct {
    const char *word;
    Ext4State st;
  } IS[] = { { "ok", EXT4_OK },           { "none", EXT4_NONE },     { "many", EXT4_MANY },
             { "elsewhere", EXT4_TAKEN }, { "noroot", EXT4_NOROOT }, { "readonly", EXT4_NOWRITE } };
  int on = !strcmp(store_get(KEY, "false"), "true");
  if (doing == DO_ADOPT) { /* (another answer, such as "noroot": asked again the next time Origin opens) */
    if (!store_get(KEY, NULL) && (!strcmp(answer, "allowed") || !strcmp(answer, "off")))
      store_set(KEY, !strcmp(answer, "allowed") ? "true" : "false");
  } else if (doing != DO_MOUNT) {
    if (!strcmp(answer, "busy")) /* (the script of a moment ago is still at it) */
      due = doing, dueAt = now + 1;
  } else {
    static const int WAIT[] = { 3, 5, 10, 20, 30 }; /* a drive that wakes up with the TV can take a while */
    nextAt = now + WAIT[tries < 5 ? tries : 4];
    tries++;
    Ext4State s = tries < 5 && (!strcmp(answer, "busy") || !strcmp(answer, "nojail")) ? EXT4_WAIT : EXT4_FAILED;
    for (size_t i = 0; i < sizeof IS / sizeof *IS; i++)
      if (!strcmp(answer, IS[i].word))
        s = IS[i].st;
    if (on)
      state(s);
  }
}
void plat_ext4_pump(void) {
  pthread_mutex_lock(&mu);
  int b = busy;
  if (b == 2)
    busy = 0;
  pthread_mutex_unlock(&mu);
  if (b == 1 || !plat_ext4_can())
    return;
  double now = app_now();
  if (b == 2)
    ended(now);
  if (due >= 0) {
    if (now < dueAt)
      return;
    Do d = (Do)due;
    due = -1;
    asked = 0; /* switched on again: from the start */
    run(d);
    return;
  }
  const char *v = store_get(KEY, NULL);
  if (!v) {
    if (!adopted) {
      adopted = 1;
      run(DO_ADOPT);
    }
    return;
  }
  if (strcmp(v, "true")) {
    asked = 0;
    state(EXT4_OFF);
    return;
  }
  if (now >= lookAt) {
    lookAt = now + 2;
    unsigned d = drives_now();
    if (d != drives) {
      drives = d;
      asked = 0;
    }
  }
  if (!asked) {
    asked = 1;
    tries = 0;
    nextAt = 0;
    if (st == EXT4_OFF)
      state(EXT4_WAIT);
  }
  if (tries && (st == EXT4_OK || tries > (st == EXT4_NOROOT ? 3 : 8)))
    return; /* until the drives change */
  if (now >= nextAt)
    run(DO_MOUNT);
}
