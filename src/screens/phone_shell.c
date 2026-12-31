/* The phone's frame around its pages: the tab bar or tablet dock, the pieces the pages share. See phone.h. */
#include "screens/phone.h"
#include "screens/board.h"
#include "screens/search.h"
#include "screens/player.h"
#include "screens/vidfeed.h"
#include "core/form.h"
#include "platform/plat.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/stremio.h"
#include "core/tmdb.h"
#include "core/update.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* The Android window is edge-to-edge while browsing. Keep the system's room in one place so every phone page,
   including overlays and Settings, starts below the same status-bar/cutout edge. form_safe() already throttles the
   platform query; this extra frame cache avoids asking it repeatedly when a page draws several shared pieces. */
static unsigned inset_frame = (unsigned)-1;
static float inset_top, inset_bottom;
static void phone_insets(void) {
  unsigned fr = gfx_frame();
  if (inset_frame == fr)
    return;
  inset_frame = fr;
  float left, right;
  form_safe(&inset_top, &inset_bottom, &left, &right);
  const char *dev = getenv("SB_TOP_INSET");
  if (dev && *dev) {
    float v = (float)atof(dev);
    if (v >= 0)
      inset_top = v;
  }
}

void phone_register(void) {
  app_register(SCR_HOME, &phoneHome);
  app_register(SCR_DISC, &phoneDisc);
  app_register(SCR_DETAIL, &phoneDetail);
  app_register(SCR_SEARCH, &phoneSearch);
  app_register(SCR_LIB, &phoneLib);
  app_register(SCR_COL, &phoneCol);
  app_register(SCR_VIDS, &phoneVideos);
  app_register(SCR_CHAN, &phoneChannel);
}
int phone_owns(int scr) {
  return scr == SCR_HOME || scr == SCR_DISC || scr == SCR_DETAIL || scr == SCR_SEARCH || scr == SCR_LIB ||
         scr == SCR_SET || scr == SCR_LOGIN || scr == SCR_COL || scr == SCR_VIDS || scr == SCR_CHAN;
}

int phone_is_tablet(void) {
  float shortSide = SB_W < SB_H ? SB_W : SB_H;
  return form_touch() && shortSide >= 600;
}

/* ---- the tab bar ---- */
#define TAB_LIVE                                                                                       \
  -1 /* Live TV: SCR_DISC with its type (board_is_live), shown with an addon or a playlist that has it \
      */
static const struct {
  int scr;
  const char *icon, *label;
} TABS[] = { { SCR_HOME, "ph_home", "Home" },
             { SCR_SEARCH, "ph_search", "Search" },
             { SCR_VIDS, "ph_videos", "Videos" }, /* (only with an addon that has them) */
             { TAB_LIVE, "ph_live", "Live TV" },
             { SCR_LIB, "ph_lib", "My List" } };
#define NTABS (int)(sizeof TABS / sizeof *TABS)
static int tab_there(int scr) {
  return scr == SCR_VIDS ? phone_tab_on(6) : scr == TAB_LIVE ? phone_tab_on(5) : 1;
}
static int tab_lit(int scr) {
  int live = SCR == SCR_DISC && board_is_live();
  return scr == TAB_LIVE ? live : scr == (int)SCR || (scr == SCR_HOME && SCR == SCR_DISC && !live);
}
static int tab_shown(void) {
  /* Settings is a page pushed over the tabs, with its own back arrow: on a phone no tab is lit there, so no bar (the
     tablet's dock lights its profile) */
  return !player_open() && (SCR == SCR_HOME || SCR == SCR_DISC || SCR == SCR_SEARCH || SCR == SCR_LIB ||
                            SCR == SCR_VIDS || (SCR == SCR_SET && phone_is_tablet()));
}
float phone_content_top(void) {
  return phone_top_inset() + (phone_is_tablet() ? 80 : 0); /* 12 + 56 dock + 12 breathing room */
}
float phone_bottom(void) {
  phone_insets();
  return SB_H - inset_bottom - (tab_shown() && !phone_is_tablet() ? PH_TABBAR : 0);
}
float phone_top_inset(void) {
  phone_insets();
  return inset_top;
}
void phone_home_top(int scr);
static void live_go(void) {
  board_disc_type_set(5);
  if (SCR == SCR_DISC)
    app_go(SCR_DISC, NULL, 1); /* (from another tab page) */
  else
    phone_go_tab(SCR_DISC);
}
static void tab_act(int scr, int b) {
  (void)b;
  if (scr == TAB_LIVE) {
    if (tab_lit(TAB_LIVE)) {
      phone_home_top(SCR_DISC);
      return;
    }
    plat_haptic(HAPTIC_TICK);
    live_go();
    return;
  }
  if (scr == (int)SCR) {
    phone_videos_top(scr);
    phone_home_top(scr);
    return;
  } /* the page's own tab again: back to its top */
  plat_haptic(HAPTIC_TICK);
  if (scr == SCR_HOME && SCR == SCR_DISC) {
    phone_go_tab(SCR_HOME);
    return;
  } /* Home is lit on its tab pages: tapped, it goes Home */
  phone_go_tab(scr);
}
void phone_go_tab(int scr) {
  if (scr == SCR_SEARCH &&
      SCR != SCR_SEARCH) /* from Live TV or Videos, Search looks among those; from anywhere else not */
    search_set_live_only(SCR == SCR_DISC && board_is_live()   ? SEARCH_LIVE
                         : SCR == SCR_VIDS || SCR == SCR_CHAN ? SEARCH_VIDEOS
                                                              : SEARCH_ALL);
  app_go_tab((Scr)scr);
}

enum {
  DOCK_SEARCH,
  DOCK_HOME,
  DOCK_SHOWS,
  DOCK_MOVIES,
  DOCK_ANIME,
  DOCK_CATALOGUE,
  DOCK_LIVE,
  DOCK_VIDEOS,
  DOCK_LIB,
  DOCK_PROFILE
};
typedef struct {
  int id, type;
  const char *label, *icon;
} DockItem;

static int dock_shown(void) {
  return tab_shown() && !app_overlay && !phone_peek_on();
}
static int dock_current(int id) {
  if (id == DOCK_SEARCH)
    return SCR == SCR_SEARCH;
  if (id == DOCK_HOME)
    return SCR == SCR_HOME;
  if (id == DOCK_LIB)
    return SCR == SCR_LIB;
  if (id == DOCK_VIDEOS)
    return SCR == SCR_VIDS;
  if (id == DOCK_PROFILE)
    return SCR == SCR_SET;
  if (SCR != SCR_DISC)
    return 0;
  return (id == DOCK_SHOWS && board_disc_type() == 1) || (id == DOCK_MOVIES && board_disc_type() == 2) ||
         (id == DOCK_ANIME && board_disc_type() == 4) || (id == DOCK_CATALOGUE && board_disc_type() == 3) ||
         (id == DOCK_LIVE && board_is_live());
}
static void dock_act(int id, int b) {
  (void)b;
  if (id == DOCK_PROFILE) {
    app_open_settings();
    return;
  }
  if (id == DOCK_SEARCH) {
    phone_go_tab(SCR_SEARCH);
    return;
  }
  if (id == DOCK_HOME) {
    phone_go_tab(SCR_HOME);
    return;
  }
  if (id == DOCK_LIB) {
    phone_go_tab(SCR_LIB);
    return;
  }
  if (id == DOCK_VIDEOS) {
    phone_go_tab(SCR_VIDS);
    return;
  }
  int type = id == DOCK_MOVIES ? 2 : id == DOCK_ANIME ? 4 : id == DOCK_CATALOGUE ? 3 : id == DOCK_LIVE ? 5 : 1;
  if (SCR == SCR_DISC && board_disc_type() == type)
    return;
  board_disc_type_set(type);
  if (SCR == SCR_DISC)
    app_go(SCR_DISC, NULL, 1);
  else
    phone_go_tab(SCR_DISC);
}
static float dock_item_width(const DockItem *it) {
  if (it->id == DOCK_PROFILE)
    return 44;
  if (it->icon)
    return 56;
  return text_width(T(it->label), 15, 600, 0) + 32;
}
int phone_tab_on(int type) { /* Search, Home, My List (no type) always are */
  return !type || app_disc_tab_on(type);
}
int phone_dock_bounds(float *x, float *y, float *w, float *h) {
  static const DockItem all[] = { { DOCK_SEARCH, 0, "Search", "ph_search" }, { DOCK_HOME, 0, "Home", NULL },
                                  { DOCK_SHOWS, 1, "Shows", NULL },          { DOCK_MOVIES, 2, "Movies", NULL },
                                  { DOCK_ANIME, 4, "Anime", NULL },          { DOCK_CATALOGUE, 3, "Catalogue", NULL },
                                  { DOCK_LIVE, 5, "Live TV", NULL },         { DOCK_VIDEOS, 6, "Videos", NULL },
                                  { DOCK_LIB, 0, "My List", NULL },          { DOCK_PROFILE, 0, NULL, NULL } };
  if (!phone_is_tablet() || !dock_shown())
    return 0;
  float total = 8;
  for (size_t i = 0; i < sizeof all / sizeof *all; i++)
    if (phone_tab_on(all[i].type))
      total += dock_item_width(&all[i]);
  *x = SB_W / 2 - total / 2;
  *y = phone_top_inset() + 12;
  *w = total;
  *h = 56;
  return 1;
}
static void dock_draw(void) {
  static const DockItem all[] = { { DOCK_SEARCH, 0, "Search", "ph_search" }, { DOCK_HOME, 0, "Home", NULL },
                                  { DOCK_SHOWS, 1, "Shows", NULL },          { DOCK_MOVIES, 2, "Movies", NULL },
                                  { DOCK_ANIME, 4, "Anime", NULL },          { DOCK_CATALOGUE, 3, "Catalogue", NULL },
                                  { DOCK_LIVE, 5, "Live TV", NULL },         { DOCK_VIDEOS, 6, "Videos", NULL },
                                  { DOCK_LIB, 0, "My List", NULL },          { DOCK_PROFILE, 0, NULL, NULL } };
  DockItem items[sizeof all / sizeof *all];
  int n = 0, rtl = app_rtl();
  for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
    if (!phone_tab_on(all[i].type))
      continue;
    items[n++] = all[i];
  }
  float total = 8, y = phone_top_inset() + 12, h = 56;
  for (int i = 0; i < n; i++)
    total += dock_item_width(&items[i]);
  float x = SB_W / 2 - total / 2;
  gfx_rrect(x, y, total, h, 28, RGBA(40, 40, 44, 215));
  gfx_ring(x, y, total, h, 28, 1, WHITE_A(22));
  hit_shield(x, y, total, h);
  for (int i = 0; i < n; i++) {
    const DockItem *it = &items[rtl ? n - i - 1 : i];
    float w = dock_item_width(it), ix = x + 4;
    int pr = touch_pressed(NULL, dock_act, it->id, 0);
    gfx_rrect(ix, y + 6, w, 44, 22, pr ? WHITE_A(30) : dock_current(it->id) ? WHITE_A(46) : RGBA(0, 0, 0, 0));
    if (it->id == DOCK_PROFILE) {
      app_profile_pic(ix + 4, y + 10, 36, 18);
      phone_update_dot(ix + 36, y + 13);
    } else if (it->icon) {
      icon_draw(it->icon, ix + w / 2 - 12, y + 16, 24, pr ? WHITE_A(30) : dock_current(it->id) ? WHITE_A(255) : WHITE_A(204));
    } else {
      uint32_t c = pr ? WHITE_A(30) : dock_current(it->id) ? WHITE_A(255) : WHITE_A(204);
      text_draw(T(it->label), ix + w / 2, y + 28 - text_line_height(15) / 2.0f, 15, 600, c, 0, w - 8, ALIGN_CENTER);
    }
    hit_act(ix, y + 6, w, 44, dock_act, it->id, 0);
    x += w;
  }
}
static void bars_draw_page(void) {
  if (!tab_shown())
    return;
  if (phone_is_tablet()) {
    if (dock_shown())
      dock_draw();
    return;
  }
  float y = phone_bottom(),
        w = SB_W / (NTABS - !tab_there(SCR_VIDS) - !tab_there(TAB_LIVE)); /* (phone_bottom is already the bar's top) */
  gfx_rect(0, y, SB_W, SB_H - y, RGBA(18, 18, 20, 246)); /* down behind the system's navigation bar */
  gfx_rect(0, y, SB_W, 1, WHITE_A(18));
  hit_shield(0, y, SB_W, SB_H - y);
  for (int i = 0, k = 0; i < NTABS; i++) {
    if (!tab_there(TABS[i].scr))
      continue;
    float x = k++ * w;
    int on = tab_lit(TABS[i].scr);
    uint32_t c = on ? PH_TXT : RGBA(0xf2, 0xf1, 0xf6, 130);
    int pr = touch_pressed(NULL, tab_act, TABS[i].scr, 0);
    if (pr)
      c = WHITE_A(200);
    icon_draw(TABS[i].icon, x + w / 2 - 12, y + 9, 24, c);
    text_draw(T(TABS[i].label), x + w / 2, y + 37, 11, on ? 700 : 500, c, 0, w - 4, ALIGN_CENTER);
    hit_act(x, y, w, PH_TABBAR, tab_act, TABS[i].scr, 0);
  }
}

void phone_bars_draw(void) {
  int m = ph_mirror_begin();
  bars_draw_page();
  ph_mirror_end(m);
}

/* ---- shared pieces ---- */
/* what the last frame drew of pictures: how many were in, how many still to come. The start screen asks whether the page
   under it is complete (phone_pictures_in) and a picture is only asked for as the page draws it, so the page's own
   drawing is where this is counted: exactly the pictures a finger would see, at the sizes it would see them */
static unsigned picFrame;
static int picShown, picWaiting;
static void pic_note(int shown, int waiting) {
  unsigned f = gfx_frame();
  if (f != picFrame) {
    picFrame = f;
    picShown = picWaiting = 0;
  }
  picShown += shown;
  picWaiting += waiting;
}
void phone_pull_draw(float cy, float t, int busy) {
  float cx = SB_W / 2, a = t < 0 ? 0 : t > 1 ? 1 : t;
  if (a <= 0)
    return;
  gfx_shadow(cx - 18, cy - 18, 36, 36, 18, 10, BLACK_A((int)(110 * a)));
  gfx_circle(cx, cy, 18, col_alpha(PH_SURF, a));
  int head = busy ? (int)(app_now() * 12) % 8 : -1;
  for (int i = 0; i < 8; i++) {
    float ang = (i - 2) * 0.7853982f; /* (from the top, clockwise) */
    float lit = busy ? 1 - ((head - i + 8) % 8) / 8.0f : i < (int)(a * 8 + 0.5f) ? 1 : 0.2f;
    gfx_circle(cx + 9 * cosf(ang), cy + 9 * sinf(ang), 2.2f, col_alpha(PH_TXT, a * (0.15f + 0.85f * lit)));
  }
  if (busy)
    touch_note_moving(); /* (frames for the dots to turn) */
}
void phone_pending(void) {
  pic_note(0, 1);
}
int phone_pictures_in(void) {
  return picFrame == gfx_frame() && picShown > 0 && !picWaiting;
}
static int phone_art_fit(const char *url, float x, float y, float w, float h, float r, int fit) {
  int pw = (int)(w + 0.5f), ph = (int)(h + 0.5f);
  GLuint t = url && *url ? img_get_shaped(url, pw, ph, r, fit) : 0;
  if (url && *url)
    pic_note(t != 0,
             t == 0 && !img_shaped_failed(url, pw, ph, r, fit)); /* (a picture that cannot come is not waited for) */
  if (fit == FIT_CONTAIN && t)
    gfx_rrect(x, y, w, h, r, PH_SURF); /* a contained logo leaves the card's edges clear */
  return ph_picture(t, x, y, w, h, r, WHITE_A(255));
}
int phone_art(const char *url, float x, float y, float w, float h, float r) {
  return phone_art_fit(url, x, y, w, h, r, 1);
}
void phone_press_scale(int pressed, float x, float y, float w, float h) {
  float s = pressed ? 0.96f : 1.0f;
  gfx_scale_push(s, s, x + w / 2, y + h / 2);
}
/* Continue Watching: the episode that will play, a badge in the card's top corner, and the time watched as a line at
   its foot (the title is on the poster; a wide card has its name over the fade) */
static void cw_marks(const Item *it, float x, float y, float w, float h, int poster) {
  if (!it->cw)
    return;
  char tag[CARD_TAG];
  if (card_ep_tag(it, tag, sizeof tag)) {
    int sz = card_badge_size(tag, PH_TX_SMALL + 1, 9, w - 12 - 8);
    float lh = text_line_height(sz), tw = text_width(tag, sz, 700, 0) + 14, bh = text_line_height(PH_TX_SMALL + 1) + 6;
    if (tw > w - 12)
      tw = w - 12;
    gfx_rrect(x + 6, y + 6, tw, bh, bh / 2, ACC | 0xff000000u);
    text_draw(tag, x + 6 + tw / 2, y + 6 + (bh - lh) / 2, sz, 700, ACC_FG, 0, tw - 8, ALIGN_CENTER);
  }
  if (poster && it->progress > 0.001f) {
    gfx_rrect_v(x, y + h - 26, w, 26, 0, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, 170));
    gfx_rrect(x + 6, y + h - 9, w - 12, 3, 1.5f, WHITE_A(70));
    gfx_rrect(x + 6, y + h - 9, (w - 12) * (it->progress > 1 ? 1 : it->progress), 3, 1.5f, WHITE_A(235));
  }
}
const char *phone_name(const Item *it) {
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  return L && L->name && L->name[0] ? L->name : it->name;
}
const char *phone_story(const Item *it) {
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  return L && L->overview && L->overview[0] ? L->overview : it->description;
}
const char *phone_logo(const Item *it, char *buf, size_t cap) {
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->logo && L->logo[0])
    snprintf(buf, cap, "%s", L->logo);
  else if (L && L->noLogo)
    buf[0] = 0;
  else
    sb_logo_of(it, buf, cap);
  return buf;
}
/* the poster for a card of w x h: the translated one, but the item's own stays while it is on screen and the other is
   still loading */
const char *phone_poster_url(const Item *it, float w, float h, float r, char *buf, size_t cap) {
  const char *own = sb_poster_of(it, buf, cap);
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (!L || !L->poster || !L->poster[0] || card_is_channel(it))
    return own;
  Item t;
  memset(&t, 0, sizeof t);
  snprintf(t.poster, sizeof t.poster, "%s", L->poster);
  char lb[512];
  sb_poster_of(&t, lb, sizeof lb); /* (the size this device takes) */
  int pw = (int)(w + 0.5f), ph = (int)(h + 0.5f);
  if (own && *own &&
      ((img_shaped_loaded(own, pw, ph, r, 1) && !img_get_shaped(lb, pw, ph, r, 1)) ||
       img_shaped_failed(lb, pw, ph, r, 1)))
    return own;
  snprintf(buf, cap, "%s", lb);
  return buf;
}
void phone_poster(const Item *it, float x, float y, float w, float h) {
  char pb[512];
  const char *u = phone_poster_url(it, w, h, PH_R, pb, sizeof pb);
  if (!phone_art_fit(u, x, y, w, h, PH_R, card_is_channel(it) && !it->video ? FIT_CONTAIN : 1) &&
      !(u && *u)) { /* no poster at all: its name on the card */
    gfx_rrect(x, y, w, h, PH_R, PH_SURF);
    text_draw_wrapped(phone_name(it), x + w / 2, y + h / 2 - 18, w - 16, 3, PH_TX_SMALL, 600, PH_TXT2, 0, ALIGN_CENTER,
                      0);
  }
  if (lib_item_watched(it)) {
    gfx_circle(x + w - 13, y + 13, 9, RGBA(0, 0, 0, 160));
    icon_draw("check", x + w - 20, y + 6, 14, WHITE_A(240));
  }
  cw_marks(it, x, y, w, h, 1);
}
void phone_wide(const Item *it, float x, float y, float w, float h) {
  char bb[512];
  if (card_is_channel(it) &&
      !it->video) { /* a channel: its logo on the plate (phone_art_fit draws it) above the name (no wide picture) */
    phone_art_fit(sb_poster_of(it, bb, sizeof bb), x, y, w, h, PH_R, FIT_CONTAIN);
    text_draw(it->name, x + 10, y + h - 30, PH_TX_SMALL + 1, 700, PH_TXT, 0, w - 20, ALIGN_LEFT);
    return;
  }
  const char *u = sb_bg_card(it, bb, sizeof bb);
  if (!u || !*u)
    u = sb_bg_mid(it, bb, sizeof bb);
  phone_art(u, x, y, w, h, PH_R);
  gfx_rrect_v(x, y + h * 0.45f, w, h * 0.55f, PH_R, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, 200));
  char nm[300];
  if (it->ep && it->epName[0])
    snprintf(nm, sizeof nm, "%s", it->epName);
  else
    snprintf(nm, sizeof nm, "%s", phone_name(it));
  text_draw(nm, x + 10, y + h - 30, PH_TX_SMALL + 1, 700, PH_TXT, 0, w - 20, ALIGN_LEFT);
  float p = it->progress;
  if (p > 0.001f) {
    gfx_rrect(x + 10, y + h - 9, w - 20, 3, 1.5f, WHITE_A(70));
    gfx_rrect(x + 10, y + h - 9, (w - 20) * (p > 1 ? 1 : p), 3, 1.5f, WHITE_A(235));
  }
  cw_marks(it, x, y, w, h, 0);
}
void phone_update_dot(float cx, float cy) {
  if (!update_avail())
    return;
  gfx_circle(cx, cy, 6, RGB(18, 18, 20));
  gfx_circle(cx, cy, 4.5f, ACC | 0xff000000u);
}
const char *phone_meta(const char *line) {
  static char out[320];
  size_t n = 0;
  out[0] = 0;
  while (*line && n + 1 < sizeof out) {
    size_t len = strcspn(line, "\x1f"); /* a part ends here or at three spaces (as between the year and the length) */
    const char *gap = strstr(line, "   ");
    if (gap && (size_t)(gap - line) < len)
      len = (size_t)(gap - line);
    char part[320], took[32];
    snprintf(part, sizeof part, "%.*s", (int)len, line);
    size_t dig = strspn(part, "0123456789");
    if (dig && (!strcmp(part + dig, " min") || !strcmp(part + dig, "min")) && sb_runtime_min(part) > 0) {
      sb_fmt_runtime(sb_runtime_min(part), took, sizeof took); /* "143 min" as everywhere else: "2h 23min" */
      snprintf(part, sizeof part, "%s", took);
    }
    if (len) {
      int k = snprintf(out + n, sizeof out - n, "%s%s", n ? "   " : "", part);
      n = k < 0 ? n : n + (size_t)k < sizeof out ? n + (size_t)k : sizeof out - 1;
    }
    line += len;
    while (*line == ' ' || *line == '\x1f')
      line++;
  }
  return out;
}
float phone_button_w(const char *label) {
  return text_width(label, PH_TX_BODY, 700, 0) + 20 + 6 + 2 * 12 + 1;
}
float phone_button(const char *label, const char *icon, float x, float y, float w, float h, int primary, HitFn act,
                   int a, int b) {
  float tw = label && *label ? text_width(label, PH_TX_BODY, 700, 0) : 0, iw = icon ? 20 : 0,
        gap = icon && tw > 0 ? 6 : 0;
  if (w <= 0)
    w = tw + iw + gap + 32;
  /* the label is held inside the button (a longer translation is cut with an ellipsis, never drawn past its edge) */
  float room = w - 2 * 8 - iw - gap, maxw = 0;
  if (tw > 0 && tw > room) {
    if (room < 16) {
      tw = 0;
      gap = 0; /* no room for any of it: the icon alone */
    } else {
      tw = room;
      maxw = room;
    }
  }
  int pr = touch_pressed(NULL, act, a, b);
  uint32_t bg = primary ? (pr ? WHITE_A(200) : WHITE_A(255)) : (pr ? WHITE_A(60) : WHITE_A(38)),
           fg = primary ? RGB(18, 18, 20) : PH_TXT;
  gfx_rrect(x, y, w, h, h > 40 ? 8 : h / 2, bg);
  float cx = x + w / 2 - (tw + iw + gap) / 2;
  if (icon)
    icon_draw(icon, cx, y + h / 2 - 10, 20, fg);
  if (tw > 0)
    text_draw(label, cx + iw + gap, y + h / 2 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 700, fg, 0, maxw,
              ALIGN_LEFT);
  if (h < PH_TOUCH) /* (the finger's target is at least 44 high, the button looks as it did) */
    hit_act(x, y - (PH_TOUCH - h) / 2, w, PH_TOUCH, act, a, b);
  else
    hit_act(x, y, w, h, act, a, b);
  return w;
}
void phone_back_arrow(HitFn act) {
  int m = ph_mirror_begin();
  float cy = phone_top_inset() + PH_TOPBAR / 2;
  gfx_circle(PH_M + 18, cy, 18, touch_pressed(NULL, act, 0, 0) ? WHITE_A(70) : WHITE_A(28));
  ph_icon_dir("ph_back", PH_M + 6, cy - 12, 24, PH_TXT);
  hit_act(0, cy - PH_TOPBAR / 2, 64, PH_TOPBAR, act, 0, 0);
  ph_mirror_end(m);
}
float phone_ask(float a, int live, const char *title, const char *body, float extra, const PhoneAnswer *ans, int n,
                HitFn outside, int oa) {
  enum { PAD = 20, LH = 20, BTN = 48, GAP = 10 };
  int m = ph_mirror_begin(), from = hit_count();
  float st, sb, sl, sr, W = fminf(SB_W - 32, 440), w = W - 2 * PAD, x = (SB_W - W) / 2;
  form_safe(&st, &sb, &sl, &sr);
  st = phone_top_inset();
  int tl = text_wrap_count(title, w, 2, 19, 800, -0.2f);
  float fixed = 2 * PAD + tl * 25 + extra + PAD + n * (BTN + GAP) - GAP, room = SB_H - st - sb - 24 - fixed - 8;
  int most = room < LH        ? 1
             : room > 12 * LH ? 12
                              : (int)(room / LH), /* (the answers always show) */
      bl = body && *body ? text_wrap_count(body, w, most, PH_TX_BODY, 400, 0) : 0;
  float H = fixed + (bl ? 8 + bl * LH : 0), y = st + (SB_H - st - sb - H) / 2;
  gfx_opacity_push(a);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A(150));
  hit_act(0, 0, SB_W, SB_H, outside, oa, 0);
  gfx_rrect(x, y, W, H, 18, PH_SURF);
  hit_shield(x, y, W, H);
  y += PAD;
  text_draw_wrapped(title, x + PAD, y, w, 2, 19, 800, PH_TXT, -0.2f, ALIGN_LEFT, 25);
  y += tl * 25;
  if (bl) {
    y += 8;
    text_draw_wrapped(body, x + PAD, y, w, most, PH_TX_BODY, 400, PH_TXT2, 0, ALIGN_LEFT, LH);
    y += bl * LH;
  }
  float at = y;
  y += extra + PAD;
  for (int i = 0; i < n; i++, y += BTN + GAP)
    phone_button(ans[i].label, NULL, x + PAD, y, w, BTN, i == 0, ans[i].act, ans[i].a, 0);
  gfx_opacity_pop();
  if (!live)
    hit_trim(from);
  ph_mirror_end(m);
  return at;
}
