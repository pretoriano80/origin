/* tvOS: an Apple TV, the TV screens with the Siri Remote (or a keyboard or a game controller). SDL turns the remote's
   presses into keys: the arrows, Select as Return, Menu as Escape and Play/Pause as the media key (a click on the
   surface's edge is an arrow press). A swipe on the surface comes as touches, which main.c turns into steps of the
   focus (core/swipe.c); SDL's own touch to mouse and swipe to key paths are off (the mouse would click where the finger
   lies). The app runs from
   Origin.app: assets in the bundle's folder; data in Library/Caches, the only folder tvOS lets an app keep files in
   (the system may clear it when space is short: signing in again is a code scanned with a phone). What every Apple
   device answers the same way is in src/platform/apple/plat_apple.c. */
#include "platform/plat.h"
#include "platform/mem.h"
#include "core/keys.h"
#include "core/applog.h"
#include "core/videos.h"
#include "platform/tvos/remote.h"
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static char assetDir[1024], dataDir[1024], devName[128];

static void mkdirs(const char *p) {
  char b[1024];
  snprintf(b, sizeof b, "%s", p);
  for (char *s = b + 1; *s; s++)
    if (*s == '/') {
      *s = 0;
      mkdir(b, 0755);
      *s = '/';
    }
  mkdir(b, 0755);
}
static int sysctl_str(const char *name, char *out, size_t cap) {
  size_t n = cap;
  return sysctlbyname(name, out, &n, NULL, 0) == 0 && n > 0;
}

void plat_pre_init(const char *appId) {
  char ver[32] = "", model[64] = "";
  sysctl_str("kern.osproductversion", ver, sizeof ver);
  sysctl_str("hw.machine", model, sizeof model); /* "AppleTV14,1"; the simulator says arm64 */
  if (!strcmp(model, "arm64") && getenv("SIMULATOR_MODEL_IDENTIFIER"))
    snprintf(model, sizeof model, "%s", getenv("SIMULATOR_MODEL_IDENTIFIER"));
  snprintf(devName, sizeof devName, "tvOS %s %s", ver[0] ? ver : "?", model);
  const char *a = getenv("SB_ASSETS");
  if (a)
    snprintf(assetDir, sizeof assetDir, "%s", a);
  else {
    char *base = SDL_GetBasePath(); /* the app's folder: Origin.app/ */
    snprintf(assetDir, sizeof assetDir, "%sassets", base ? base : "./");
    SDL_free(base);
  }
  const char *d = getenv("SB_DATA");
  if (d)
    snprintf(dataDir, sizeof dataDir, "%s", d);
  else {
    const char *h = getenv("HOME");
    snprintf(dataDir, sizeof dataDir, "%s/Library/Caches/%s", h ? h : "/tmp", appId);
  }
  mkdirs(dataDir);
  SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1"); /* the TV may sleep while nothing plays (video_apple.c) */
  SDL_SetHint(SDL_HINT_APPLE_TV_REMOTE_ALLOW_ROTATION, "0"); /* the remote's up is up, held either way */
  SDL_SetHint(SDL_HINT_APPLE_TV_CONTROLLER_UI_EVENTS, "1"); /* the remote's presses arrive as keys */
  SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0"); /* else a touch is a mouse press where it lies: a click on whatever the
                                                    finger's place on the surface maps to on the screen */
  SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
  applog_start(dataDir);
  fprintf(stderr, "[start] %s, data %s, assets %s\n", devName, dataDir, assetDir);
}
/* ---- a second copy of the sign-in and settings (core/store.c): Library/Caches may be emptied by the system, the app's
   preferences are not. One string; the system keeps it in the app's preferences file, which tvOS limits in size, so
   store.c sends only a small part of the state. A run with SB_DATA (a test) keeps nothing and finds nothing. ---- */
#define MIRROR_KEY CFSTR("originStateMirror")
int plat_state_mirror_save(const char *json) {
  if (getenv("SB_DATA"))
    return 1;
  CFStringRef s = json ? CFStringCreateWithCString(NULL, json, kCFStringEncodingUTF8) : NULL;
  if (json && !s)
    return 0; /* (not valid UTF-8, or no memory: what was kept stays, and it is tried again) */
  CFPreferencesSetAppValue(MIRROR_KEY, s, kCFPreferencesCurrentApplication);
  Boolean ok = CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
  if (s)
    CFRelease(s);
  return ok ? 1 : 0;
}
char *plat_state_mirror_load(void) {
  if (getenv("SB_DATA"))
    return NULL;
  CFPropertyListRef v = CFPreferencesCopyAppValue(MIRROR_KEY, kCFPreferencesCurrentApplication);
  char *out = NULL;
  if (v && CFGetTypeID(v) == CFStringGetTypeID()) {
    CFIndex n = CFStringGetMaximumSizeForEncoding(CFStringGetLength(v), kCFStringEncodingUTF8) + 1;
    out = malloc((size_t)n);
    if (out && !CFStringGetCString(v, out, n, kCFStringEncodingUTF8)) {
      free(out);
      out = NULL;
    }
  }
  if (v)
    CFRelease(v);
  return out;
}
extern void tvos_remote_prepare(SDL_Window *w); /* remote_tvos.m */
void plat_post_window(SDL_Window *w) {
  { /* what the screen and decoders can do, for choosing streams (best.c, which reads it only once a stream is chosen):
       mpv decodes in hardware (VideoToolbox) or in software if it must, so only the screen limits the size; HDR is
       tone-mapped to SDR for now. Here, not in plat_pre_init: before SDL_Init the display's mode cannot be read, and a
       4K Apple TV on a 4K TV was taken for a 1080p one */
    SDL_DisplayMode m;
    int lines = !SDL_GetDesktopDisplayMode(0, &m) ? m.h : 0;
    char caps[160];
    snprintf(caps, sizeof caps, "maxRes=%d,hdr=0,dv=0,av1=0,dts=1,truehd=1,ac3=1,eac3=1", lines >= 1440 ? 2160 : 1080);
    setenv("SB_TVCAPS", caps, 0);
    fprintf(stderr, "[start] display %d lines: streams up to %dp\n", lines, lines >= 1440 ? 2160 : 1080);
  }
  SDL_ShowWindow(w);
  tvos_remote_prepare(w);
}
void plat_cursor_visible(int on) {
  (void)on;
}
const char *plat_asset_dir(void) {
  return assetDir;
}
const char *plat_data_dir(void) {
  return dataDir;
}
void plat_window_size(int *w, int *h, Uint32 *flags) {
  SDL_DisplayMode m;
  *w = 1920;
  *h = 1080;
  if (!SDL_GetDesktopDisplayMode(0, &m) && m.w > 0 && m.h > 0) {
    *w = m.w;
    *h = m.h;
  }
  *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI;
}
/* the Siri Remote's presses (as SDL sends them) and a keyboard's keys */
int plat_map_key(const SDL_KeyboardEvent *e) {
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
  case SDLK_ESCAPE:
  case SDLK_AC_BACK:
  case SDLK_MENU:
    return K_BACK;
  case SDLK_AUDIOPLAY:
  case SDLK_PAUSE: /* the Siri Remote's Play/Pause: SDL sends UIPressTypePlayPause as SDL_SCANCODE_PAUSE */
  case SDLK_SPACE:
    return K_PLAYPAUSE;
  case SDLK_AUDIOSTOP:
    return K_STOP;
  case SDLK_AUDIOREWIND:
    return K_REW;
  case SDLK_AUDIOFASTFORWARD:
    return K_FF;
  case SDLK_BACKSPACE:
    return K_ERASE;
  default:
    return K_NONE;
  }
}
const char *plat_device_name(void) {
  return devName;
}
int plat_text_input(void) {
  return 0;
} /* no keyboard on the remote: the app draws its own */
/* the app going to the back (the Home button, another app) and coming back; only a return after a leave counts */
int plat_lifecycle(const SDL_Event *e) {
  static int away;
  if (e->type == SDL_APP_LOWMEMORY) { /* the system's memory warning: pictures go (mem_apple.c) */
    fprintf(stderr, "[life] the system warned of low memory\n");
    plat_mem_warning();
    return 0;
  }
  if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) {
    if (!away)
      fprintf(stderr, "[life] to the back\n");
    away = 1;
    return -1;
  }
  if ((e->type == SDL_APP_DIDENTERFOREGROUND || e->type == SDL_APP_WILLENTERFOREGROUND) && away) {
    away = 0;
    fprintf(stderr, "[life] back in front\n");
    return 1;
  }
  return 0;
}
int plat_panel_lines(void) {
  SDL_DisplayMode m;
  return !SDL_GetDesktopDisplayMode(0, &m) ? m.h : 0;
}
int plat_color_keys(void) {
  return 0;
}

/* phones only (core/form.h): nothing to turn, hide or buzz on a TV */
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
int plat_open_url(const char *url) {
  char id[20];
  return vid_link(url, id, sizeof id) && remote_open_youtube(id); /* (tvOS has no browser) */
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
