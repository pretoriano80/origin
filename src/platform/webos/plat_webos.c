/* LG webOS: the compositor needs the app's identity in the environment before SDL starts, the
   Wayland driver, and the hint that hands the Back key to the app (otherwise the system takes
   it). Remote keys arrive as scancodes defined by the TV's SDL. */
#include "platform/plat.h"
#include "core/keys.h"
#include "core/applog.h"
#include "cJSON.h"
#include <SDL2/SDL_webOS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>

static char assetDir[1024], dataDir[1024], devName[160];
/* Which app is in front: SAM (getForegroundAppInfo, subscribed) decides when it answers. Measured on the C1
   (3.0.10): the Home launcher sends Origin no focus event at all, and another app sends only MINIMIZED while SDL
   still flags the window as focused, so SDL's focus cannot bring Origin back; SAM can. */
static int foregroundSub;
static int fgUs = -1; /* SAM's last answer: 1 Origin in front, 0 another app (the Home launcher too), -1 none yet */
static int fg_state(const cJSON *j) { /* 1 us, 0 another app, -1 no app named (a transition) */
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "appId");
  if (!cJSON_IsString(id) || !id->valuestring || !*id->valuestring)
    id = cJSON_GetObjectItemCaseSensitive(j, "id");
  if (!cJSON_IsString(id) || !id->valuestring || !*id->valuestring)
    return -1;
  return !strcmp(id->valuestring, getenv("APPID") ? getenv("APPID") : "");
}
static void on_foreground(const char *payload, void *ud) {
  (void)ud;
  cJSON *j = payload ? cJSON_Parse(payload) : NULL;
  int st = j ? fg_state(j) : -1;
  cJSON_Delete(j);
  if (st < 0 || st == fgUs)
    return;
  fgUs = st;
  SDL_Event e;
  SDL_zero(e);
  e.type = st ? SDL_APP_DIDENTERFOREGROUND : SDL_APP_DIDENTERBACKGROUND;
  SDL_PushEvent(&e); /* (plat_lifecycle reads it on the main thread) */
}
/* the folder takes a new file (a mount can be read-only, a folder another user's) */
static int writable_dir(const char *d) {
  char p[1100];
  snprintf(p, sizeof p, "%s", d);
  for (char *s = p + 1; *s; s++)
    if (*s == '/') {
      *s = 0;
      mkdir(p, 0755);
      *s = '/';
    }
  mkdir(p, 0755);
  struct stat st;
  if (stat(d, &st) || !S_ISDIR(st.st_mode))
    return 0;
  snprintf(p, sizeof p, "%s/.w%d", d, (int)getpid());
  int fd = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0600);
  if (fd < 0)
    return 0;
  close(fd);
  unlink(p);
  return 1;
}
void plat_pre_init(const char *appId) {
  {
    char lp[256];
    snprintf(lp, sizeof lp, "/tmp/%s.log", appId);
    FILE *f = freopen(lp, "w", stderr); /* the app's log, readable over ssh */
    if (!f) {
      snprintf(lp, sizeof lp, "/tmp/%s.%d.log", appId, (int)getuid());
      f = freopen(lp, "w", stderr);
    }
    if (f)
      fchmod(fileno(f), 0600);
    /* /tmp is shared by every app: the log is ours alone */ /* /tmp is shared and sticky: a log left by another
                                                                user (a root run) cannot be taken over */
    if (f)
      setvbuf(stderr, NULL, _IOLBF, 0);
  }
  setenv("APPID", appId, 0);
  setenv("LS2_APPID", appId, 0);
  setenv("SDL_VIDEODRIVER", "wayland", 0);
  if (!getenv("XDG_RUNTIME_DIR"))
    setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 1);
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_EXIT, "true");
  char *base = SDL_GetBasePath(); /* from /proc/self/exe: inside the jail, the jail's own path to the app */
  snprintf(assetDir, sizeof assetDir, "%sassets", base ? base : "./");
  /* the app's writable folder, kept across updates where the install allows it. The first that takes a file:
     - the one a rooted TV has always used (the app runs as root there): its data stays;
     - developer mode (ares-install, jailed as a plain user): LG's jail mounts /media/developer read-write and
       makes it the home, but the folders under apps/ belong to root;
     - the Homebrew Channel's jail mounts /media/internal read-write instead;
     - beside the binary (writable from webOS 4 on, emptied by every update);
     - /tmp, RAM: the settings and the sign-in last until the TV restarts */
  char cands[5][1024];
  int nc = 0;
  snprintf(cands[nc++], 1024, "/media/developer/apps/usr/palm/data/%s", appId);
  snprintf(cands[nc++], 1024, "/media/developer/.%s", appId);
  snprintf(cands[nc++], 1024, "/media/internal/.%s", appId);
  if (base)
    snprintf(cands[nc++], 1024, "%sdata", base);
  snprintf(cands[nc++], 1024, "/tmp/%s", appId);
  if (base)
    SDL_free(base);
  dataDir[0] = 0;
  char skipped[600] = "";
  size_t sk = 0;
  for (int i = 0; i < nc && !dataDir[0]; i++) {
    if (writable_dir(cands[i]))
      snprintf(dataDir, sizeof dataDir, "%s", cands[i]);
    else if (sk < sizeof skipped)
      sk += snprintf(skipped + sk, sizeof skipped - sk, " %s (%s)", cands[i], strerror(errno));
  }
  if (!dataDir[0])
    snprintf(dataDir, sizeof dataDir, "/tmp/%s", appId);
  fprintf(stderr, "[store] data in %s (uid %d)%s%s\n", dataDir, (int)getuid(), skipped[0] ? "; not usable:" : "",
          skipped);
  if (!strncmp(dataDir, "/tmp/", 5))
    fprintf(stderr, "[store] warning: /tmp is RAM, the settings and the sign-in are lost when the TV restarts\n");
  if (geteuid() == 0)
    umask(0); /* started as root (a development run by hand): what it writes stays writable for the app as the TV runs
                 it */
  applog_start(
      dataDir); /* /tmp/<appid>.log keeps every line as before; the kept log (for Share logs) gets them scrubbed */
  /* the device, for logs */
  FILE *f = fopen("/var/run/nyx/os_info.json", "r");
  char buf[8192] = "";
  if (f) {
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
  }
  const char *r = strstr(buf, "\"webos_release\"");
  char rel[32] = "?";
  if (r) {
    r = strchr(r + 15, '"');
    if (r) {
      r++;
      size_t k = 0;
      while (*r && *r != '"' && k + 1 < sizeof rel)
        rel[k++] = *r++;
      rel[k] = 0;
    }
  }
  snprintf(devName, sizeof devName, "LG webOS %s", rel);
}
/* Settings > Language "Auto": the TV's UI language, from its settings service, as the system apps read it. The call
   runs on a worker of its own, started with the window (plat_post_window), so it overlaps the rest of the start-up;
   plat_ui_locale waits for it at most LOC_WAIT_MS. A silent service costs that much, no more: the language then comes
   from what the TV's SDL reports. The main loop applies a late answer once. */
#define LOC_WAIT_MS 400
static pthread_mutex_t locMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t locCv = PTHREAD_COND_INITIALIZER;
static int locState; /* 0 not asked, 1 asked, 2 answered or given up (locMu) */
static char locAns[24]; /* the service's answer; written once, when locState becomes 2 (locMu) */
static char locSdl[24]; /* the SDL fallback; written once (locMu) */
static int locSdlDone, locPending;
static void *locale_worker(void *arg) {
  (void)arg;
  char tmp[24] = "";
  char *r = plat_luna_call("luna://com.webos.settingsservice/getSystemSettings", "{\"keys\":[\"localeInfo\"]}", 1500);
  cJSON *j = r ? cJSON_Parse(r) : NULL;
  free(r);
  cJSON *u = cJSON_GetObjectItemCaseSensitive(
      cJSON_GetObjectItemCaseSensitive(
          cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "settings"), "localeInfo"), "locales"),
      "UI");
  if (cJSON_IsString(u) && u->valuestring)
    snprintf(tmp, sizeof tmp, "%s", u->valuestring);
  cJSON_Delete(j);
  pthread_mutex_lock(&locMu);
  snprintf(locAns, sizeof locAns, "%s", tmp);
  locState = 2;
  locPending = tmp[0] != 0;
  pthread_cond_broadcast(&locCv);
  pthread_mutex_unlock(&locMu);
  fprintf(stderr, "[i18n] TV language from the settings service: %s\n", tmp[0] ? tmp : "(no answer)");
  return NULL;
}
static void locale_start(void) { /* locMu held */
  if (locState)
    return;
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  locState = pthread_create(&t, &at, locale_worker, NULL) ? 2 : 1; /* no worker: the fallback only */
  pthread_attr_destroy(&at);
}
const char *plat_ui_locale(void) {
  pthread_mutex_lock(&locMu);
  locale_start();
  if (locState == 1) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += (long)LOC_WAIT_MS * 1000000L;
    ts.tv_sec += ts.tv_nsec / 1000000000L;
    ts.tv_nsec %= 1000000000L;
    while (locState == 1)
      if (pthread_cond_timedwait(&locCv, &locMu, &ts) == ETIMEDOUT)
        break;
  }
  if (locState == 2 && locAns[0]) {
    /* (locPending stays: other callers read this too, recs_region before the main loop, and only the main loop's
       i18n_refresh_tv_lang can tell whether the UI was built with this answer; it does nothing if so) */
    pthread_mutex_unlock(&locMu);
    return locAns;
  }
  if (!locSdlDone) { /* silent (or late) service: what the TV's SDL reports, when it has the call (SDL 2.0.14 on) */
    locSdlDone = 1;
    SDL_Locale *(*pref)(void) = NULL;
    *(void **)(&pref) = dlsym(RTLD_DEFAULT, "SDL_GetPreferredLocales");
    SDL_Locale *l = pref ? pref() : NULL;
    if (l && l[0].language && strcmp(l[0].language, "C") && strcmp(l[0].language, "POSIX"))
      snprintf(locSdl, sizeof locSdl, "%s%s%s", l[0].language, l[0].country ? "-" : "",
               l[0].country ? l[0].country : "");
    if (l)
      SDL_free(l);
    fprintf(stderr, "[i18n] TV language: %s\n", locSdl[0] ? locSdl : "(no answer)");
  }
  pthread_mutex_unlock(&locMu);
  return locSdl[0] ? locSdl : NULL;
}
int plat_clock_24h(void) {
  return -1;
} /* no clock setting the app can read: the TV's locale decides (en-US 12 hours) */
int plat_take_locale_change(void) {
  pthread_mutex_lock(&locMu);
  int pending = locPending;
  locPending = 0;
  pthread_mutex_unlock(&locMu);
  return pending;
}

/* Install/update the USB startup symlinks only when the running kernel exposes EXT4.
   The privileged helper repeats this gate before touching /var/lib/webosbrew. */
void plat_usb_hooks_setup(void) {
  static int attempted;
  if (attempted++)
    return;

  FILE *f = fopen("/proc/filesystems", "r");
  if (!f) {
    fprintf(stderr, "[usb-hooks] cannot read /proc/filesystems; EXT4 support is unconfirmed, skipping registration\n");
    return;
  }
  char line[128];
  int ext4 = 0;
  while (fgets(line, sizeof line, f)) {
    char *token = strtok(line, " \t\r\n"), *last = NULL;
    while (token) {
      last = token;
      token = strtok(NULL, " \t\r\n");
    }
    if (last && !strcmp(last, "ext4")) {
      ext4 = 1;
      break;
    }
  }
  fclose(f);
  if (!ext4) {
    fprintf(stderr, "[usb-hooks] EXT4 kernel support is absent; skipping root-service check and hook registration\n");
    return;
  }

  const char *id = getenv("APPID");
  if (!id || strcmp(id, "io.github.betterstremio.origin")) {
    fprintf(stderr, "[usb-hooks] unexpected application ID; refusing hook registration\n");
    return;
  }
  char command[512];
  snprintf(command, sizeof command,
           "/bin/sh '/media/developer/apps/usr/palm/applications/%s/scripts/install-usb-hooks.sh' '%s'",
           id, id);
  cJSON *request = cJSON_CreateObject();
  if (!request)
    return;
  cJSON_AddStringToObject(request, "command", command);
  char *payload = cJSON_PrintUnformatted(request);
  cJSON_Delete(request);
  if (!payload)
    return;
  char *reply = plat_luna_call("luna://org.webosbrew.hbchannel.service/exec", payload, 3000);
  free(payload);
  if (!reply) {
    fprintf(stderr, "[usb-hooks] Homebrew root execution service did not answer; hooks were not registered\n");
    return;
  }
  cJSON *response = cJSON_Parse(reply);
  const cJSON *rv = response ? cJSON_GetObjectItemCaseSensitive(response, "returnValue") : NULL;
  const cJSON *out = response ? cJSON_GetObjectItemCaseSensitive(response, "stdoutString") : NULL;
  const cJSON *err = response ? cJSON_GetObjectItemCaseSensitive(response, "stderrString") : NULL;
  if (cJSON_IsString(out) && out->valuestring && *out->valuestring)
    fprintf(stderr, "[usb-hooks] %s\n", out->valuestring);
  if (cJSON_IsString(err) && err->valuestring && *err->valuestring)
    fprintf(stderr, "[usb-hooks] helper stderr: %s\n", err->valuestring);
  if (cJSON_IsTrue(rv) && cJSON_IsString(out) && out->valuestring &&
      strstr(out->valuestring, "ORIGIN_USB_HOOKS_REGISTERED"))
    fprintf(stderr, "[usb-hooks] registration helper completed successfully\n");
  else
    fprintf(stderr, "[usb-hooks] registration failed or was refused: %s\n", reply);
  cJSON_Delete(response);
  free(reply);
}

void homecards_listen(void); /* homecards_webos.c */
void plat_post_window(SDL_Window *w) {
  (void)w;
  foregroundSub = plat_luna_subscribe("luna://com.webos.applicationManager/getForegroundAppInfo",
                                      "{\"subscribe\":true}", on_foreground, NULL) != 0;
  fprintf(stderr, "[life] SAM foreground subscription: %s\n", foregroundSub ? "on" : "unavailable");
  homecards_listen();
  pthread_mutex_lock(&locMu);
  locale_start(); /* the TV's language is asked now, and answered by the time the language is chosen */
  pthread_mutex_unlock(&locMu);
}
/* The surface's own size, through libEGL opened by name (the link has only SDL2 and GLESv2; SDL has libEGL loaded
   already). The constants are EGL's: EGL_DRAW, EGL_HEIGHT, EGL_WIDTH. */
int plat_egl_surface_size(int *pw, int *ph) {
  static void *(*curDisplay)(void);
  static void *(*curSurface)(int);
  static unsigned (*query)(void *, void *, int, int *);
  static int asked;
  if (!asked) {
    asked = 1;
    static const char *names[] = { "libEGL.so.1", "libEGL.so", NULL };
    void *h = NULL;
    for (int i = 0; names[i] && !h; i++)
      h = dlopen(names[i], RTLD_LAZY);
    if (h) {
      *(void **)(&curDisplay) = dlsym(h, "eglGetCurrentDisplay");
      *(void **)(&curSurface) = dlsym(h, "eglGetCurrentSurface");
      *(void **)(&query) = dlsym(h, "eglQuerySurface");
    }
    fprintf(stderr, "[win] EGL surface query: %s\n", curDisplay && curSurface && query ? "available" : "unavailable");
  }
  if (!curDisplay || !curSurface || !query)
    return 0;
  void *dpy = curDisplay(), *surf = curSurface(0x3059);
  int w = 0, h = 0;
  if (!dpy || !surf || !query(dpy, surf, 0x3057, &w) || !query(dpy, surf, 0x3056, &h) || w <= 0 || h <= 0)
    return 0;
  *pw = w;
  *ph = h;
  return 1;
}
void plat_cursor_visible(int on) {
  static SDL_bool (*fn)(SDL_bool);
  static int asked;
  if (!asked) {
    asked = 1;
    *(void **)(&fn) = dlsym(RTLD_DEFAULT, "SDL_webOSCursorVisibility");
  }
  if (fn)
    fn(on ? SDL_TRUE : SDL_FALSE);
} /* (not on every firmware) */
const char *plat_asset_dir(void) {
  return assetDir;
}
const char *plat_data_dir(void) {
  return dataDir;
}
void plat_window_size(int *w, int *h, Uint32 *flags) {
  *w = 1920;
  *h = 1080;
  *flags = SDL_WINDOW_OPENGL; /* measured on a 43LK5900 (webOS 4.4): with SDL_WINDOW_FULLSCREEN the compositor hands
                                 back a 1280x720 surface; without it, 1920x1080 */
  const char *v = getenv("SB_WIN");
  if (v) {
    int a, b, f;
    if (sscanf(v, "%dx%d:%d", &a, &b, &f) == 3) {
      *w = a;
      *h = b;
      *flags = SDL_WINDOW_OPENGL | (f & 1 ? SDL_WINDOW_FULLSCREEN : 0) | (f & 2 ? SDL_WINDOW_ALLOW_HIGHDPI : 0) |
               (f & 4 ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    }
  } /* SB_WIN=3840x2160:2 to try other surface requests */
}
int plat_map_key(const SDL_KeyboardEvent *e) {
  switch (e->keysym.scancode) {
  case SDL_WEBOS_SCANCODE_BACK:
    return K_BACK;
  case SDL_WEBOS_SCANCODE_RED:
    return K_RED;
  case SDL_WEBOS_SCANCODE_GREEN:
    return K_GREEN;
  case SDL_WEBOS_SCANCODE_YELLOW:
    return K_YELLOW;
  case SDL_WEBOS_SCANCODE_BLUE:
    return K_BLUE;
  case SDL_WEBOS_SCANCODE_CH_UP:
    return K_CH_UP;
  case SDL_WEBOS_SCANCODE_CH_DOWN:
    return K_CH_DOWN;
  case SDL_WEBOS_SCANCODE_CURSOR_SHOW:
    return K_CURSOR_SHOW;
  case SDL_WEBOS_SCANCODE_CURSOR_HIDE:
    return K_CURSOR_HIDE;
  case SDL_WEBOS_SCANCODE_EXIT:
    return K_EXIT;
  /* media keys come through SDL's Linux table: Play (web 415, KEY_PLAY) and the single play/pause key (10252,
     KEY_PLAYPAUSE) both arrive as AUDIOPLAY and cannot be told apart, so it toggles (Play on a paused film plays,
     as 415 does); Pause (19, KEY_PAUSE) is PAUSE */
  case SDL_SCANCODE_AUDIOPLAY:
    return K_PLAYPAUSE;
  case SDL_SCANCODE_PAUSE:
    return K_PAUSE;
  case SDL_SCANCODE_AUDIOSTOP:
  case SDL_SCANCODE_STOP:
    return K_STOP;
  case SDL_SCANCODE_AUDIOREWIND:
    return K_REW;
  case SDL_SCANCODE_AUDIOFASTFORWARD:
    return K_FF;
  default:
    break;
  }
  switch (e->keysym.sym) {
  case SDLK_LEFT:
    return K_LEFT;
  case SDLK_RIGHT:
    return K_RIGHT;
  case SDLK_UP:
    return K_UP;
  case SDLK_DOWN:
    return K_DOWN;
  case SDLK_RETURN:
  case SDLK_KP_ENTER:
  case SDLK_SELECT:
    return K_OK;
  case SDLK_AC_BACK:
  case SDLK_ESCAPE:
    return K_BACK;
  case SDLK_AUDIOPLAY:
    return K_PLAYPAUSE;
  case SDLK_AUDIOSTOP:
    return K_STOP;
  case SDLK_AUDIOREWIND:
    return K_REW;
  case SDLK_AUDIOFASTFORWARD:
    return K_FF;
  case SDLK_PAUSE:
    return K_PAUSE;
  default:
    break;
  }
  return K_NONE;
}
const char *plat_device_name(void) {
  return devName;
}

int plat_text_input(void) {
  return 0;
} /* the remote has no keyboard: the app draws one */

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
void plat_thread_background(int nice) {
  setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice);
} /* per thread on Linux */
int plat_mem_total_mb(void) {
  static int cached; /* the RAM total does not change: read once it reads (a failed read is tried again next time) */
  int mb = __atomic_load_n(&cached, __ATOMIC_RELAXED);
  if (mb > 0)
    return mb;
  FILE *f = fopen("/proc/meminfo", "r");
  if (!f)
    return 0;
  char line[128];
  long kb = 0;
  while (fgets(line, sizeof line, f))
    if (sscanf(line, "MemTotal: %ld kB", &kb) == 1)
      break;
  fclose(f);
  mb = (int)(kb / 1024);
  if (mb > 0)
    __atomic_store_n(&cached, mb, __ATOMIC_RELAXED);
  return mb;
}
/* the TV sends the app to the back for another app, the home launcher or the screen saver, and a relaunch
   (its icon picked while it runs) brings the same process back: the window loses and regains its focus,
   with the app-level events where SDL gives them. Only a return after a leave counts, so the first focus at
   start is not a resume */
int plat_lifecycle(const SDL_Event *e) {
  static int away;
  static Uint32 awayAt, pollAt;
  int in = 0, out = 0;
  if (!e) { /* the away loop's backstop, twice a second: SAM says Origin is in front and the window is not hidden */
    Uint32 now = SDL_GetTicks();
    if (!away || now - pollAt < 500 || now - awayAt < 1500)
      return 0;
    pollAt = now;
    SDL_Window *w = SDL_GetKeyboardFocus();
    Uint32 fl = w ? SDL_GetWindowFlags(w) : 0;
    int shown = w && !(fl & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
    if (foregroundSub ? fgUs == 1 && shown : shown && (fl & SDL_WINDOW_INPUT_FOCUS))
      in = 1;
  } else if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND)
    out = 1;
  else if (e->type == SDL_APP_WILLENTERFOREGROUND || e->type == SDL_APP_DIDENTERFOREGROUND)
    in = !foregroundSub || fgUs != 0;
  else if (e->type == SDL_WINDOWEVENT)
    switch (e->window.event) {
    case SDL_WINDOWEVENT_FOCUS_LOST: /* anything taking the focus pauses Origin (user's call), SAM or not */
    case SDL_WINDOWEVENT_HIDDEN:
    case SDL_WINDOWEVENT_MINIMIZED:
      out = 1;
      break;
    case SDL_WINDOWEVENT_FOCUS_GAINED:
    case SDL_WINDOWEVENT_SHOWN:
    case SDL_WINDOWEVENT_RESTORED:
      in = !foregroundSub || fgUs != 0; /* not while SAM says another app is in front */
      break;
    default:
      break;
    }
  if (out) {
    if (!away)
      fprintf(stderr, "[life] to the back (%d/%d)\n", e ? e->type : 0,
              e && e->type == SDL_WINDOWEVENT ? e->window.event : 0);
    if (!away)
      awayAt = SDL_GetTicks();
    away = 1;
    return -1;
  }
  if (in && away) {
    away = 0;
    fprintf(stderr, "[life] back in front (%d/%d)\n", e ? e->type : 0,
            e && e->type == SDL_WINDOWEVENT ? e->window.event : 0);
    return 1;
  }
  return 0;
}
/* the TV's SDL knows the panel without a system service (a refused systemproperty call leaves 4K sets at 1080p) */
int plat_panel_lines(void) {
  SDL_bool (*res)(int *, int *) = NULL;
  *(void **)(&res) = dlsym(RTLD_DEFAULT, "SDL_webOSGetPanelResolution");
  int w = 0, h = 0;
  if (!res || !res(&w, &h))
    return 0;
  return h;
}
int plat_color_keys(void) {
  return 1;
} /* every LG remote has them */
int plat_random(void *buf, int n) {
  FILE *f = fopen("/dev/urandom", "rb");
  if (!f)
    return 0;
  size_t g = fread(buf, 1, (size_t)n, f);
  fclose(f);
  return g == (size_t)n;
}

/* phones only (core/form.h): nothing to turn, hide or buzz here */
void plat_orientation(int landscape) {
  (void)landscape;
}
void plat_immersive(int on) {
  (void)on;
}
void plat_haptic(int kind) {
  (void)kind;
}
void plat_safe_area(int *top, int *bottom, int *left, int *right) {
  *top = *bottom = *left = *right = 0;
}
int plat_brightness_get(void) {
  return -1;
}
int plat_brightness_set(int pct) {
  (void)pct;
  return 0;
}
int plat_sysvol_get(void) {
  return -1;
}
int plat_sysvol_set(int pct) {
  (void)pct;
  return 0;
}
void plat_gesture_insets(int *left, int *top, int *right, int *bottom) {
  *left = *top = *right = *bottom = 0;
}
unsigned plat_touch_cancel_event(void) {
  return 0;
}
int plat_open_url(const char *url) {
  (void)url;
  return 0;
}
