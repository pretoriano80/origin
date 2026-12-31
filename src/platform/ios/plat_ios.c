/* iOS: a phone or a tablet, as Android's phone build is (core/form.h): SB_FORM says which, fingers are read as fingers
   and the phone's own keyboard types. The app runs from Origin.app: assets in the bundle's folder, data in the app's
   Library/Application Support. What UIKit alone can do (the buzz, the brightness, the volume, a link in Safari, the
   turn of the screen, the safe area) is in ios_ui.m. What every Apple device answers the same way is in
   src/platform/apple/plat_apple.c. */
#include "platform/plat.h"
#include "platform/mem.h"
#include "core/keys.h"
#include "core/applog.h"
#include "core/form.h"
#include "core/video.h"
#include "core/updlogic.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static char assetDir[1024], dataDir[1024], devName[128];
static SDL_Window *sw;

/* ios_ui.m */
void ios_ui_orientation(int landscape);
void ios_ui_install(void);
void ios_ui_log_geometry(SDL_Window *w, const char *why, int dw, int dh);
void ios_ui_immersive(SDL_Window *w, int on);
void ios_ui_status_bar(SDL_Window *w, int shown);
void ios_ui_haptic(int kind);
void ios_ui_safe_area(SDL_Window *w, float *top, float *bottom, float *left, float *right);
int ios_ui_brightness_get(void);
int ios_ui_brightness_set(int pct);
void ios_ui_brightness_restore(int forget);
void ios_ui_brightness_again(void);
int ios_ui_volume_get(void);
int ios_ui_open_url(const char *url);
int ios_ui_open_page(SDL_Window *w, const char *url);
int ios_ui_text_pct(void);
int ios_ui_open_if_handled(const char *url);
void ios_ui_route_picker(SDL_Window *w, float x, float y, float size, float alpha);
int ios_ui_route_sound_only(void);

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
  sysctl_str("hw.machine", model,
             sizeof model); /* "iPhone16,1"; the simulator says arm64: its own model is in an env */
  if (!strcmp(model, "arm64") && getenv("SIMULATOR_MODEL_IDENTIFIER"))
    snprintf(model, sizeof model, "%s", getenv("SIMULATOR_MODEL_IDENTIFIER"));
  snprintf(devName, sizeof devName, "iOS %s %s", ver[0] ? ver : "?", model);
  setenv("SB_FORM", strncmp(model, "iPad", 4) ? "phone" : "tablet", 0); /* (set from outside, a preview is the other) */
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
    snprintf(dataDir, sizeof dataDir, "%s/Library/Application Support/%s", h ? h : "/tmp", appId);
  }
  mkdirs(dataDir);
  SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1"); /* the screen may sleep while nothing plays (video_apple.c) */
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
  ios_ui_install();
  SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0"); /* fingers are fingers (core/form.h) */
  SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
  applog_start(dataDir);
  { /* what the screen and decoders can do, for choosing streams (best.c): mpv decodes everything in software if it
       must, so only the screen limits the size; AV1 is hardware-decoded only on the newest chips, so it is not asked
       for; HDR is tone-mapped to SDR for now */
    setenv("SB_TVCAPS", "maxRes=1080,hdr=0,dv=0,av1=0,dts=1,truehd=1,ac3=1,eac3=1", 0);
  }
  fprintf(stderr, "[start] %s, build %s %s, data %s, assets %s\n", devName, __DATE__, __TIME__, dataDir, assetDir);
}
void plat_post_window(SDL_Window *w) {
  sw = w;
  int ww = 0, wh = 0, pw = 0, ph = 0;
  SDL_GetWindowSize(w, &ww, &wh);
  SDL_GL_GetDrawableSize(w, &pw, &ph);
  /* the long sides are compared: at the start the window can still be in the other orientation than the surface (an
     iPad reports 834x1194 points while the surface is already 2388x1668) */
  int wl = ww > wh ? ww : wh, pl = pw > ph ? pw : ph;
  if (wl > 0 && pl > 0) /* surface pixels per point: iOS's point is about Android's dp */
    form_set_density((float)pl / (float)wl);
  SDL_ShowWindow(w);
  ios_ui_log_geometry(w, "shown", pw, ph);
}
void plat_log_geometry(int dw, int dh) {
  if (sw)
    ios_ui_log_geometry(sw, "resized", dw, dh);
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
  *w = 1280;
  *h = 720;
  if (!SDL_GetDesktopDisplayMode(0, &m) && m.w > 0 && m.h > 0) {
    *w = m.w;
    *h = m.h;
  }
  *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI;
}
/* a keyboard attached to the phone or tablet (the keys the phone's own keyboard types arrive as text) */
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
    return K_OK;
  case SDLK_BACKSPACE:
    return K_ERASE;
  case SDLK_ESCAPE:
  case SDLK_AC_BACK:
    return K_BACK;
  case SDLK_SPACE:
  case SDLK_AUDIOPLAY:
    return K_PLAYPAUSE;
  case SDLK_AUDIOSTOP:
    return K_STOP;
  default:
    return K_NONE;
  }
}
const char *plat_device_name(void) {
  return devName;
}
int plat_text_input(void) {
  return 1;
} /* the phone's own keyboard types (core/form.h opens it per field) */
/* the app going to the back (Home, another app, the lock) and coming back; only a return after a leave counts */
int plat_lifecycle(const SDL_Event *e) {
  static int away, back;
  if (e->type == SDL_APP_LOWMEMORY) { /* the system's memory warning: pictures go (mem_apple.c) */
    fprintf(stderr, "[life] the system warned of low memory\n");
    plat_mem_warning();
    return 0;
  }
  if (e->type == SDL_APP_WILLENTERBACKGROUND && !away && video_pip_leaving())
    return 0; /* (picture in picture may open: the film goes on until the app really is in the back) */
  if (e->type == SDL_APP_DIDENTERBACKGROUND)
    back = 1;
  if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) {
    if (!away) {
      fprintf(stderr, "[life] to the back\n");
      ios_ui_brightness_restore(0); /* (the system's brightness for Home and the other apps) */
    }
    away = 1;
    return -1;
  }
  if ((e->type == SDL_APP_DIDENTERFOREGROUND || e->type == SDL_APP_WILLENTERFOREGROUND) && away) {
    away = 0;
    fprintf(stderr, "[life] back in front\n");
    if (back) /* (not after Control Center or a call's banner) */
      video_pip_stop();
    back = 0;
    ios_ui_brightness_again(); /* (a film's brightness, if one was set and not given back) */
    return 1;
  }
  return 0;
}
int plat_panel_lines(void) {
  return 0;
}
int plat_color_keys(void) {
  return 0;
}

/* ---- the phone's own controls (core/form.h) ---- */
void plat_orientation(int landscape) {
  ios_ui_orientation(landscape);
}
void plat_immersive(int on) {
  ios_ui_immersive(sw, on);
  ios_ui_status_bar(sw, !on); /* the time and battery over the pages, not over the film */
}
void plat_haptic(int kind) {
  ios_ui_haptic(kind);
}
int plat_route_sound_only(void) {
  return ios_ui_route_sound_only();
}
void plat_route_picker(float x, float y, float size, float canvasW, float alpha) {
  static float lx, ly, ls, la;
  int ww = 0, wh = 0;
  if (sw)
    SDL_GetWindowSize(sw, &ww, &wh);
  float k = canvasW > 0 && ww > 0 ? ww / canvasW : 0; /* (the canvas covers the window: its units to points) */
  x *= k;
  y *= k;
  size *= k;
  if (!k || size < 1)
    alpha = 0;
  if (fabsf(x - lx) < 0.5f && fabsf(y - ly) < 0.5f && fabsf(size - ls) < 0.5f && fabsf(alpha - la) < 0.02f &&
      (alpha > 0) == (la > 0))
    return;
  lx = x;
  ly = y;
  ls = size;
  la = alpha;
  ios_ui_route_picker(sw, x, y, size, alpha);
}
void plat_safe_area(int *top, int *bottom, int *left, int *right) {
  float t = 0, b = 0, l = 0, r = 0, s = 1;
  int ww = 0, pw = 0, ph = 0;
  if (sw) {
    ios_ui_safe_area(sw, &t, &b, &l, &r);
    SDL_GetWindowSize(sw, &ww, &ph);
    SDL_GL_GetDrawableSize(sw, &pw, &ph);
    if (ww > 0 && pw > 0)
      s = (float)pw / (float)ww;
  }
  *top = (int)(t * s);
  *bottom = (int)(b * s);
  *left = (int)(l * s);
  *right = (int)(r * s);
}
/* The app's own pages (a TMDB key, a playlist, the collections) are the only http ones. In Safari they would answer
   nothing: iOS stops the app that serves them seconds after it leaves the screen. So they open over the app; and by the
   device's own address, as the one on the network needs a network and can change meanwhile */
int plat_open_url(const char *url) {
  char own[700];
  const char *port = strncmp(url, "http://", 7) ? NULL : strchr(url + 7, ':');
  if (port && strstr(port, "/t/")) {
    snprintf(own, sizeof own, "http://127.0.0.1%s", port);
    fprintf(stderr, "[open] a page of the app\n");
    return ios_ui_open_page(sw, own);
  }
  if (strncmp(url, "https://", 8))
    return 0;
  fprintf(stderr, "[open] %.200s\n", url);
  return ios_ui_open_url(url);
}
/* the update: iOS cannot install it, so AltStore, then SideStore, are asked to fetch the IPA and install it (the links are
   those their docs give; SideStore's is the same form, not checked against SideStore itself) */
int plat_update_handoff(const char *ipaUrl) {
  static const char *const apps[] = { "altstore", "sidestore" };
  char link[1700];
  for (int i = 0; i < 2; i++) {
    if (!upd_sideload_url(apps[i], ipaUrl, link, sizeof link))
      return 0;
    if (ios_ui_open_if_handled(link)) {
      fprintf(stderr, "[open] %s: the update is handed over\n", apps[i]);
      return 1;
    }
  }
  return 0;
}
float plat_text_scale(void) {
  return ios_ui_text_pct() / 100.0f;
}
/* iOS has one brightness, the screen's: the app moves it and gives the one from before back (-1, or leaving) */
int plat_brightness_get(void) {
  return ios_ui_brightness_get();
}
int plat_brightness_set(int pct) {
  if (pct < 0) {
    ios_ui_brightness_restore(1);
    return 1;
  }
  return ios_ui_brightness_set(pct);
}
int plat_sysvol_get(void) {
  return ios_ui_volume_get();
}
int plat_sysvol_set(int pct) {
  (void)pct;
  return 0; /* (only the volume buttons set it: there is no call for an app to) */
}
/* the home indicator's swipe takes the bottom edge */
void plat_gesture_insets(int *left, int *top, int *right, int *bottom) {
  int t, b, l, r;
  plat_safe_area(&t, &b, &l, &r);
  *left = *top = *right = 0;
  *bottom = b;
}
unsigned plat_touch_cancel_event(void) {
  return 0;
}
