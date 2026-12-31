#include "core/miniwin.h"
#if SB_WINDOWED
#include "core/app.h"
#include "core/store.h"
#include "platform/plat.h"
#include "ui/layout.h"
#include "ui/gfx.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#define MINI_W pts(480) /* its first width; then as it was left (store key miniGeom: "x y w") */
#define MINI_MIN_W pts(256)
#define MINI_MIN_H pts(108)
#define MARGIN 24
#define EDGE 8 /* the border that resizes it (Windows; a Mac's window does it by itself) */

static struct {
  int want, on;
  double readyAt; /* out of fullscreen, let the system finish that first */
  int x, y, w, h, max, full; /* the window as it was */
  int lastW, lastH;
  double sizedAt, leftAt;
  int down, moved, grabX, grabY, winX, winY;
} M;

static SDL_Window *win(void) {
  return SDL_GL_GetCurrentWindow() ? SDL_GL_GetCurrentWindow() : SDL_GetWindowFromID(1);
}
/* a length in the window's units: a Mac's are points, Windows' are the screen's own pixels, more of them where the
   screen is scaled */
static int pts(int n) {
#if defined(_WIN32)
  SDL_Window *w = win();
  int d = w ? SDL_GetWindowDisplayIndex(w) : 0;
  float dpi = 0;
  if (!SDL_GetDisplayDPI(d < 0 ? 0 : d, NULL, &dpi, NULL) && dpi > 96)
    return (int)(n * dpi / 96 + 0.5f);
#endif
  return n;
}
int window_on_a_screen(int x, int y, int w, int h) {
  for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
    SDL_Rect b;
    if (SDL_GetDisplayUsableBounds(i, &b))
      continue;
    int ix = (x > b.x ? x : b.x), iy = (y > b.y ? y : b.y), ax = (x + w < b.x + b.w ? x + w : b.x + b.w),
        ay = (y + h < b.y + b.h ? y + h : b.y + b.h);
    if (ax - ix >= w / 2 && ay - iy >= h / 2)
      return 1;
  }
  return 0;
}
int mini_on(void) {
  return M.want || M.on;
}
static SDL_HitTestResult edges(SDL_Window *w, const SDL_Point *p, void *ud) {
  (void)ud;
#if defined(_WIN32)
  int ww, wh;
  SDL_GetWindowSize(w, &ww, &wh);
  int l = p->x < EDGE, r = p->x >= ww - EDGE, t = p->y < EDGE, b = p->y >= wh - EDGE;
  if (l || r || t || b)
    return t   ? (l   ? SDL_HITTEST_RESIZE_TOPLEFT
                  : r ? SDL_HITTEST_RESIZE_TOPRIGHT
                      : SDL_HITTEST_RESIZE_TOP)
           : b ? (l   ? SDL_HITTEST_RESIZE_BOTTOMLEFT
                  : r ? SDL_HITTEST_RESIZE_BOTTOMRIGHT
                      : SDL_HITTEST_RESIZE_BOTTOM)
               : (l ? SDL_HITTEST_RESIZE_LEFT : SDL_HITTEST_RESIZE_RIGHT);
#else
  (void)w;
  (void)p;
#endif
  return SDL_HITTEST_NORMAL;
}
static int height_for(int w, float aspect) {
  int h = (int)(w / aspect + 0.5f);
  return h < MINI_MIN_H ? MINI_MIN_H : h;
}
static void enter(SDL_Window *w, float aspect) {
  Uint32 f = SDL_GetWindowFlags(w);
  M.on = 1; /* (first: a size set below draws a frame from inside SDL, which comes back to mini_tick) */
  M.max = (f & SDL_WINDOW_MAXIMIZED) != 0;
  if (M.max)
    SDL_RestoreWindow(w);
  SDL_GetWindowPosition(w, &M.x, &M.y);
  SDL_GetWindowSize(w, &M.w, &M.h);
  int x = 0, y = 0, mw = MINI_W, saved = 0, d = SDL_GetWindowDisplayIndex(w);
  if (sscanf(store_get("miniGeom", ""), "%d %d %d", &x, &y, &mw) == 3 && mw >= MINI_MIN_W && mw <= 4000)
    saved = 1;
  else
    mw = MINI_W;
  int mh = height_for(mw, aspect);
  SDL_Rect b = { 0, 0, 1280, 720 };
  SDL_GetDisplayUsableBounds(d < 0 ? 0 : d, &b);
  if (mw > b.w || mh > b.h) {
    mw = MINI_W;
    mh = height_for(mw, aspect);
  }
  if (!saved || x < b.x || y < b.y || x + mw > b.x + b.w || y + mh > b.y + b.h) { /* (or left on another screen) */
    x = b.x + b.w - mw - MARGIN;
    y = b.y + b.h - mh - MARGIN;
  }
  SDL_SetWindowMinimumSize(w, MINI_MIN_W, MINI_MIN_H);
  SDL_SetWindowBordered(w, SDL_FALSE);
  SDL_SetWindowSize(w, mw, mh);
  SDL_SetWindowPosition(w, x, y);
  SDL_SetWindowAlwaysOnTop(w, SDL_TRUE);
  SDL_SetWindowHitTest(w, edges, NULL);
  plat_mini_window(w, 1);
  SDL_GetWindowSize(w, &M.lastW, &M.lastH);
  M.sizedAt = app_now();
  fprintf(stderr, "[window] mini player, %dx%d\n", M.lastW, M.lastH);
}
static void leave(SDL_Window *w) {
  int x, y, mw, mh;
  char b[48];
  M.on = M.down = 0;
  SDL_GetWindowPosition(w, &x, &y);
  SDL_GetWindowSize(w, &mw, &mh);
  if (!window_on_a_screen(M.x, M.y, M.w, M.h)) { /* (its screen was unplugged meanwhile: the middle of this one) */
    SDL_Rect s = { 0, 0, 1280, 720 };
    int d = SDL_GetWindowDisplayIndex(w);
    SDL_GetDisplayUsableBounds(d < 0 ? 0 : d, &s);
    M.w = M.w > s.w ? s.w : M.w;
    M.h = M.h > s.h ? s.h : M.h;
    M.x = s.x + (s.w - M.w) / 2;
    M.y = s.y + (s.h - M.h) / 2;
  }
  snprintf(b, sizeof b, "%d %d %d", x, y, mw);
  store_set("miniGeom", b);
  plat_mini_window(w, 0);
  SDL_SetWindowHitTest(w, NULL, NULL);
  SDL_SetWindowAlwaysOnTop(w, SDL_FALSE);
  SDL_SetWindowBordered(w, SDL_TRUE);
  SDL_SetWindowSize(w, M.w, M.h);
  SDL_SetWindowPosition(w, M.x, M.y);
  SDL_SetWindowMinimumSize(w, 640, 360);
  if (M.max)
    SDL_MaximizeWindow(w);
  if (M.full)
    SDL_SetWindowFullscreen(w, SDL_WINDOW_FULLSCREEN_DESKTOP);
  fprintf(stderr, "[window] as before the mini player\n");
}
int mini_just_left(void) {
  return M.leftAt > 0 && app_now() - M.leftAt < 1.5;
}
void mini_set(int on) {
  SDL_Window *w = win();
  if (!w || on == mini_on())
    return;
  M.want = on;
  if (!on) {
    M.leftAt = app_now();
    if (M.on)
      leave(w);
    else if (M.full) /* (called off on its way) */
      SDL_SetWindowFullscreen(w, SDL_WINDOW_FULLSCREEN_DESKTOP);
    return;
  }
  M.readyAt = 0;
  M.full = plat_fullscreen_on();
  if (M.full) {
    SDL_SetWindowFullscreen(w, 0);
    M.readyAt = app_now() + 0.8; /* (a Mac slides out of its Space first; a size set meanwhile would be lost) */
  }
}
void mini_tick(float aspect) {
  SDL_Window *w = win();
  if (!w || !M.want)
    return;
  if (!(aspect > 0))
    aspect = 16 / 9.0f;
  aspect = aspect < 1 ? 1 : aspect > 2.6f ? 2.6f : aspect;
  if (!M.on) {
    if (!plat_fullscreen_on() && app_now() >= M.readyAt)
      enter(w, aspect);
    return;
  }
  /* resized by its border, or a film of another shape: the height follows the width once the border is let go */
  int ww, wh;
  SDL_GetWindowSize(w, &ww, &wh);
  if (ww != M.lastW || wh != M.lastH) {
    M.lastW = ww;
    M.lastH = wh;
    M.sizedAt = app_now();
    return;
  }
  int h = height_for(ww, aspect), dh = h - wh;
  if ((dh > 1 || dh < -1) && app_now() - M.sizedAt > 0.25 && !SDL_GetGlobalMouseState(NULL, NULL)) {
    int x, y;
    SDL_GetWindowPosition(w, &x, &y);
    SDL_SetWindowSize(w, ww, h);
    SDL_SetWindowPosition(w, x, y - dh > 0 ? y - dh : y); /* (it stands on its lower edge) */
    SDL_GetWindowSize(w, &M.lastW, &M.lastH);
    M.sizedAt = app_now() + 1; /* a system that does not give that size is not asked at every frame */
  }
}
void mini_drag(int phase) {
  SDL_Window *w = win();
  int gx, gy;
  if (!w || !M.on)
    return;
  SDL_GetGlobalMouseState(&gx, &gy);
  if (phase == 0) {
    M.down = 1;
    M.moved = 0;
    M.grabX = gx;
    M.grabY = gy;
    SDL_GetWindowPosition(w, &M.winX, &M.winY);
  } else if (phase == 1 && M.down) {
    int dx = gx - M.grabX, dy = gy - M.grabY;
    if (!M.moved && abs(dx) < 4 && abs(dy) < 4)
      return;
    M.moved = 1;
    SDL_SetWindowPosition(w, M.winX + dx, M.winY + dy);
  } else if (phase == 2)
    M.down = 0;
}
int mini_dragged(void) {
  return M.moved;
}
float mini_unit(void) {
  SDL_Window *w = win();
  int ww = 0;
  if (w)
    SDL_GetWindowSize(w, &ww, NULL);
  return ww > 0 ? SB_W / ww : 1;
}
#else
typedef int miniwin_none; /* (a TV or a phone has no window) */
#endif
