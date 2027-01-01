/* My files (core/localfiles.h): the places (a USB drive, the device's own storage), then a place's folders and videos,
   a row each. A press opens a folder or plays a video from where it was left; Back goes up a folder. Shown when it is
   switched on in Settings > Tabs; never on a phone, nor in Kids mode. */
#include "core/localfiles.h"
#if SB_HAS_FILES
#include "core/app.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/stremio.h"
#include "core/usb.h"
#include "platform/plat.h"
#include "screens/player.h"
#include "ui/gfx.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MX 120.0f
#define TOP 124.0f
#define LIST_Y (TOP + 124)
#define ROW 92.0f
#define ROW_GAP 8.0f
#define STEP (ROW + ROW_GAP)
#define SLOW_S 0.4 /* a folder that takes longer says so */

static struct {
  LfList *l; /* what is shown; NULL before the first answer */
  int idx;
  char root[LF_PATH], rootName[120]; /* the place the folder is in */
  char back[LF_PATH]; /* the entry to stand on in the list that is coming, its whole path */
  char opening[LF_PATH]; /* the file being opened */
  int quiet, wasPlaying;
  double askedAt, pollAt;
  unsigned usb;
  Tween y;
  Nudge nudge;
} F;

static double now_(void) {
  return app_now();
}
static int asks(void) { /* a first row that asks the system for access (Android) */
  return F.l && !F.l->dir[0] && F.l->access != LF_ACCESS_ALL;
}
static int rows(void) {
  return F.l ? F.l->n + asks() : 0;
}
static const LfEntry *entry(int row) { /* NULL: the row that asks */
  row -= asks();
  return F.l && row >= 0 && row < F.l->n ? &F.l->e[row] : NULL;
}
static const char *label(const LfEntry *e) {
  return e->name[0] ? e->name : T("Internal storage");
}
static void ask(const char *dir, const char *stand, int quiet) {
  snprintf(F.back, sizeof F.back, "%s", stand);
  F.quiet = quiet;
  F.askedAt = now_();
  F.opening[0] = 0;
  lf_ask(dir);
}
/* the list again, standing where it stands */
static void again(void) {
  char at[LF_PATH] = "";
  if (entry(F.idx) && !lf_join(at, sizeof at, F.l, F.idx - asks()))
    at[0] = 0;
  ask(F.l ? F.l->dir : "", at, F.l != NULL);
}
static void taken(LfList *l) {
  int same = F.l && !strcmp(F.l->dir, l->dir), was = F.idx;
  lf_free(F.l);
  F.l = l;
  F.idx = same ? was : 0;
  if (F.idx >= rows())
    F.idx = rows() ? rows() - 1 : 0;
  for (int i = 0; F.back[0] && i < l->n; i++) {
    char p[LF_PATH];
    if (lf_join(p, sizeof p, l, i) && !strcmp(p, F.back)) {
      F.idx = i + asks();
      break;
    }
  }
  if (!same) { /* (a folder opens at its place: no glide from the last one's) */
    float y = F.idx * STEP - 2 * STEP;
    tween_set(&F.y, y > 0 ? y : 0);
  }
  if (l->err)
    fprintf(stderr, "[files] a folder could not be read: %s\n", strerror(l->err));
  else if (!same)
    fprintf(stderr, "[files] %s: %d entries%s\n", l->dir[0] ? "a folder" : "the places", l->n,
            l->cut ? ", and more" : "");
}

/* ---- keys ---- */
static int up_folder(void) {
  if (!F.l || !F.l->dir[0])
    return 0;
  char stand[LF_PATH], dir[LF_PATH];
  snprintf(stand, sizeof stand, "%s", F.l->dir);
  snprintf(dir, sizeof dir, "%s", F.l->dir);
  char *s = strrchr(dir, '/');
  if (!strcmp(dir, F.root) || !s)
    dir[0] = 0; /* (a place: the places) */
  else
    *s = 0;
  ask(dir, stand, 0);
  return 1;
}
static void press(void) {
  const LfEntry *e = entry(F.idx);
  if (!e) {
#if defined(__ANDROID__)
    if (asks() && !plat_files_ask())
      toast(T("The system doesn’t offer this permission here"), 4200, NULL);
#endif
    return;
  }
  char p[LF_PATH];
  if (!lf_join(p, sizeof p, F.l, F.idx - asks()))
    return;
  if (e->dir) {
    if (!F.l->dir[0]) {
      snprintf(F.root, sizeof F.root, "%s", p);
      snprintf(F.rootName, sizeof F.rootName, "%s", label(e));
    }
    ask(p, "", 0);
    return;
  }
  if (F.opening[0])
    return;
  lf_cancel();
  F.askedAt = now_();
  snprintf(F.opening, sizeof F.opening, "%s", p);
  lf_open(p);
}
static int f_key(int k) {
  if (k == K_BACK) {
    if (F.opening[0]) {
      F.opening[0] = 0;
      return 1;
    }
    if (lf_asking() && !F.quiet) { /* (a folder that does not come: this one stays) */
      lf_cancel();
      if (F.l)
        return 1;
    }
    return up_folder();
  }
  if (k == K_UP && !F.idx) {
    topnav_focus();
    return 1;
  }
  int was = F.idx;
  if (k == K_OK)
    press();
  else if (k == K_DOWN && F.idx + 1 < rows())
    F.idx++;
  else if (k == K_UP && F.idx > 0)
    F.idx--;
  if (k != K_OK && was == F.idx)
    nudge_start(&F.nudge, k);
  return 1;
}

/* ---- time ---- */
static void f_enter(const void *q) {
  (void)q;
  F.usb = usb_serial();
  F.pollAt = now_() + 3;
  again();
}
static void f_leave(void) {
  F.opening[0] = 0;
  lf_cancel();
}
static void f_tick(float dt) {
  LfList *l = lf_take();
  if (l)
    taken(l);
  LfOpen *o = lf_opened();
  if (o && F.opening[0] && !strcmp(o->path, F.opening)) {
    F.opening[0] = 0;
    if (!o->ok) {
      fprintf(stderr, "[files] a file could not be opened: %s\n", strerror(o->err));
      toast(T("The file could not be opened"), 3800, NULL);
    } else {
      player_play_file(o); /* (o is the player's now) */
      o = NULL;
    }
  }
  free(o);
  int playing = player_open();
  if (F.wasPlaying && !playing && F.l)
    lf_read_places(F.l);
  F.wasPlaying = playing;
  if (!playing && !lf_asking() && !F.opening[0]) {
    if (F.usb != usb_serial()) { /* a drive came or went */
      F.usb = usb_serial();
      again();
    }
#if defined(__ANDROID__)
    /* (the system tells this app of neither a drive nor an answer to its question: the places are looked at again) */
    else if (F.l && !F.l->dir[0] && now_() >= F.pollAt) {
      F.pollAt = now_() + 3;
      again();
    }
#endif
  }
  tween_tick(&F.y, dt);
  nudge_tick(&F.nudge, dt);
  float end = rows() * STEP + 40 - (SB_H - LIST_Y), y = F.y.to, top = F.idx * STEP;
  if (top - y < STEP)
    y = top - STEP;
  if (top - y > SB_H - LIST_Y - 2.4f * STEP)
    y = top - (SB_H - LIST_Y - 2.4f * STEP);
  if (y > end)
    y = end;
  if (y < 0)
    y = 0;
  if (!app_scroll_hold() && y != F.y.to)
    tween_to(&F.y, y, 0.25f, EASE_OUT);
}

/* ---- drawing ---- */
static void row_focus(int i, int b) {
  (void)b;
  topnav_leave();
  if (i < rows())
    F.idx = i;
}
static void row_draw(int i, int f) {
  const LfEntry *e = entry(i);
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, far = rtl ? ALIGN_LEFT : ALIGN_RIGHT;
  float x = MX - 24, w = SB_W - 2 * x, y = i * STEP, in = 28, ic = 40;
  uint32_t fg = f ? RGB(20, 20, 20) : WHITE_A(e && e->seen ? 170 : 235), dim = f ? RGBA(20, 20, 20, 170) : WHITE_A(140);
  gfx_rrect(x, y, w, ROW, CARD_R, f ? WHITE_A(235) : WHITE_A(14));
  hit_add(x, y, w, ROW, row_focus, NULL, i, 0);
#define X(v, sz) (rtl ? x + w - (v) - (sz) : x + (v)) /* from the side the text begins at */
  const char *icon = !e ? "f_lock" : !e->dir ? "f_film" : F.l->dir[0] ? "f_folder" : e->name[0] ? "g_usb" : "f_drive";
  icon_draw(icon, X(in, ic), y + (ROW - ic) / 2, ic, fg);
  float tx = X(in + ic + 26, 0), room = w - in - ic - 26 - in, right = 0;
  if (e && !e->dir) {
    char left[64] = "";
    if (e->at > 0 && e->dur > e->at) {
      int mn = (int)((e->dur - e->at) / 60 + 0.5);
      char r[32];
      sb_fmt_runtime(mn < 1 ? 1 : mn, r, sizeof r);
      snprintf(left, sizeof left, "%s", T1("{t} left", "t", r));
      float bw = 220, bx = X(w - in - bw, bw), k = (float)(e->at / e->dur);
      gfx_rrect(bx, y + 60, bw, 6, 3, f ? RGBA(20, 20, 20, 60) : WHITE_A(50));
      gfx_rrect(rtl ? bx + bw * (1 - k) : bx, y + 60, bw * k, 6, 3, f ? RGB(20, 20, 20) : WHITE_A(235));
      text_draw(left, X(w - in, 0), y + 20, 23, 500, dim, 0, 300, far);
      right = 320;
    } else if (e->seen) {
      icon_draw("check", X(w - in - 32, 32), y + (ROW - 32) / 2, 32, fg);
      right = 60;
    }
    char sz[32];
    double mb = e->size / 1048576.0;
    if (mb >= 1024)
      snprintf(sz, sizeof sz, "%.1f GB", mb / 1024);
    else
      snprintf(sz, sizeof sz, "%.0f MB", mb < 1 ? 1 : mb);
    text_draw(e->name, tx, y + 14, 28, 600, fg, 0, room - right, al);
    text_draw(sz, tx, y + 52, 22, 500, dim, 0, room - right, al);
  } else if (e)
    text_draw(label(e), tx, y + ROW / 2 - text_line_height(28) / 2.0f, 28, 600, fg, 0, room, al);
  else {
    text_draw(T("Allow access to your files"), tx, y + 14, 28, 600, fg, 0, room, al);
    text_draw(T(F.l->access == LF_ACCESS_VIDEOS
                    ? "Videos can be read, but not the subtitle files beside them"
                    : "Needed to see your videos. The system asks you on a page of its own"),
              tx, y + 52, 22, 500, dim, 0, room, al);
  }
#undef X
}
static void head(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float x = rtl ? SB_W - MX : MX, w = SB_W - 2 * MX;
  const char *dir = F.l ? F.l->dir : "", *last = strrchr(dir, '/');
  int inPlace = dir[0] && strcmp(dir, F.root);
  text_draw(!dir[0]           ? T("My files")
            : inPlace && last ? last + 1
                              : F.rootName,
            x, TOP, 44, 800, WHITE_A(255), -0.5f, w, al);
  char t[LF_PATH + 200] = "";
  double since = now_() - F.askedAt;
  if (F.opening[0] && since > SLOW_S)
    snprintf(t, sizeof t, "%s", T("Opening the file…"));
  else if (lf_asking() && !F.quiet && since > SLOW_S)
    snprintf(t, sizeof t, "%s", T("Reading the folder…"));
  else if (F.l && F.l->cut) {
    char n[16];
    snprintf(n, sizeof n, "%d", LF_MAX);
    snprintf(t, sizeof t, "%s", T1("A very large folder: {n} entries are shown", "n", n));
  } else if (inPlace) { /* the way here */
    size_t k = (size_t)snprintf(t, sizeof t, "%s", F.rootName);
    for (const char *p = dir + strlen(F.root); *p && k + 8 < sizeof t; p++)
      if (*p == '/')
        k += (size_t)snprintf(t + k, sizeof t - k, "  \xe2\x80\xba  ");
      else
        t[k++] = *p, t[k] = 0;
  } else if (!dir[0])
    snprintf(t, sizeof t, "%s", T("Videos on a USB drive or on this device"));
  text_draw(t, x, TOP + 62, 24, 500, WHITE_A(150), 0, w, al);
}
static void f_draw(void) {
  head();
  int n = rows(), f = topNav.active ? -1 : F.idx;
  if (F.l && !F.l->n && !(lf_asking() && !F.quiet)) {
    const char *t = F.l->err == EACCES || F.l->err == EPERM ? T("Origin is not allowed to read this folder")
                    : F.l->err    ? T("This folder can’t be read. Is the drive still plugged in?")
                    : F.l->dir[0] ? T("No videos in this folder")
                    : asks()      ? ""
                                  : T("No drive found. Plug in a USB drive with your videos");
    int rtl = app_rtl();
    text_draw(t, rtl ? SB_W - MX : MX, LIST_Y + n * STEP + 20, 28, 500, WHITE_A(191), 0, SB_W - 2 * MX,
              rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  }
  gfx_clip_push(0, LIST_Y - 8, SB_W, SB_H - LIST_Y + 8);
  gfx_offset_push(nudge_x(&F.nudge), LIST_Y - F.y.v + nudge_y(&F.nudge));
  int a = (int)(F.y.v / STEP), z = a + (int)((SB_H - LIST_Y) / STEP) + 2;
  for (int i = a < 0 ? 0 : a; i < n && i <= z; i++)
    row_draw(i, i == f);
  gfx_offset_pop();
  gfx_clip_pop();
}
static const Item *f_focused(void) {
  return NULL;
}
static int f_origin(float *x, float *y) {
  if (topNav.active || F.idx >= rows())
    return 0;
  *x = SB_W / 2.0f;
  *y = LIST_Y - F.y.v + F.idx * STEP + ROW / 2;
  return 1;
}
Screen filesScreen = { f_enter, f_leave, f_key, f_tick, f_draw, f_focused, NULL, NULL, f_origin };
#endif
