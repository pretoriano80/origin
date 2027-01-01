/* The app: which screen is up, how screens change, the keys, the shared top bar, the backdrop,
   the accent colour, toasts. Screens are modules that register an enter/leave/key/tick/draw set. */
#ifndef SB_APP_H
#define SB_APP_H
#include <stdint.h>
#include "core/anim.h"
#include "core/stremio.h"

typedef enum {
  SCR_LOGIN = 0,
  SCR_HOME,
  SCR_DISC,
  SCR_LIB,
  SCR_DETAIL,
  SCR_SIM,
  SCR_SEARCH,
  SCR_SET,
  SCR_CAT,
  SCR_COL,
  SCR_VIDS, /* the Videos tab, and a channel's page (screens/vidfeed.h) */
  SCR_CHAN,
  SCR_FILES, /* My files (screens/files.c) */
  SCR_N
} Scr;
typedef struct {
  void (*enter)(const void *params);
  void (*leave)(void);
  int (*key)(int k); /* 1 = handled (for Back: the screen stepped back inside itself) */
  void (*tick)(float dt);
  void (*draw)(void);
  const Item *(*focused)(void); /* the card under the highlight (hold OK opens its menu), or NULL */
  void (*open)(const Item *it); /* a short OK on that card (NULL = the default: resume or the title page) */
  void (*text)(const char *utf8); /* typed text (the sign-in fields) */
  int (*origin)(
      float *x,
      float *y); /* the centre of the focused element: the next screen grows out of it, Back shrinks toward it */
  void (*out)(
      float k); /* Back: the page drawn once more over the one it returns to, its entrance played backwards (k 0..1) */
  int (*menu)(
      void); /* a desktop's right button / menu key on the focused element: what holding OK does there (1), else 0 */
  int (*edit)(int cmd); /* a text line's editing command (ui/tedit.h): 1 = taken (the line is edited here) */
  int light; /* a sheet or a menu about a title: a link from outside closes it (a question, a PIN or a profile is not)
              */
} Screen;

/* parameters for the title page */
typedef struct {
  Item it;
  int openStreams;
  int reopenStreams;
  int fromStart; /* with openStreams: what is picked begins at 0, not at the saved place */
  int similar; /* a phone: the page opens at its Similar row (app_go) */
} DetailParams;

extern Scr SCR;
extern Screen *screens[SCR_N];
extern Screen *app_overlay;
void app_overlay_keep(Screen *s);
/* an overlay that draws something of its own while closed (an action's chip): drawn and ticked from now on */ /* a
                                                                                                                  sheet
                                                                                                                  or
                                                                                                                  menu
                                                                                                                  over
                                                                                                                  the
                                                                                                                  screen
                                                                                                                  (streams,
                                                                                                                  the
                                                                                                                  card
                                                                                                                  menu):
                                                                                                                  keys
                                                                                                                  go
                                                                                                                  there
                                                                                                                  first
                                                                                                                */
void app_init(void);
int app_away(void); /* the process is behind another app, hidden, minimised or screen-off */
void app_away_set(int away); /* platform lifecycle input; the transition is handled on the app thread */
int app_away_take_input_leave(void); /* 1 once, before queued input is filtered, for touch cleanup */
/* 1 for an input event (its SDL timestamp) made before the app last went to the back: it was queued while the app was
   leaving and may still be there when the app is back, and a half gesture must not start from it */
int app_away_input_stale(unsigned stamp);
int app_away_take_leave(void); /* 1 once for each transition to away */
void app_sleeps(void); /* desktop: the computer is about to sleep (from the system, on the main thread) */
void app_away_tick(void); /* stop private playback once, before the away loop waits */
int app_away_ticks(void); /* 1 while away with a film or a Watch Together room in a desktop window: ticked, not drawn */
int app_away_sound(void); /* 1 while away with the film going on as sound (Play in the background) */
void app_register(Scr s, Screen *sc);
void app_go(Scr s, const void *params, int noStack);
void app_go_tab(Scr s); /* a tab: the stack of pages starts again from it */
void app_back(void);
int app_swipe_back_ok(void); /* a phone: Back has somewhere to go (the edge swipe is armed) */
void app_key(int k, int down, int repeat);
void app_text(const char *utf8);
#if SB_WINDOWED
extern int app_text_held; /* the last key press was the system's repeat of a held key (its text event follows it) */
#endif
void app_tick(float dt);
void app_draw(void);
void app_draw_under(void); /* the page under the sheets (for their glass): backdrop, screen, top bar */
float app_screen_alpha(void); /* the entrance fade of the current screen (0..1) */
int app_is_board(Scr s);
void app_open_item(const Item *it); /* resume where it was left, or the title page */
extern int (*app_resume_hook)(const Item *it); /* the player: 1 when it took the item */
extern void (*app_card_menu_hook)(const Item *it); /* the card menu */
extern void (*app_play_hook)(const Stream *s, const char *type, const char *id, const char *vid,
                             int fromStart); /* the player */
void app_play(const Stream *s, const char *type, const char *id, const char *vid, int fromStart);
/* the same for a stream nobody picked from a list (Resume's remembered one): a failure moves on to the next by itself */
void app_play_auto(const Stream *s, const char *type, const char *id, const char *vid, int fromStart);
/* and for a list's own best row: the app's pick too, but made now, not remembered */
void app_play_best(const Stream *s, const char *type, const char *id, const char *vid, int fromStart);
extern int app_play_auto_pick; /* set while these two hand the stream to the player: 1 remembered, 2 a best row */
void app_play_from_start(const Item *it);
int app_opens_here(const char *url); /* a stremio:/// link to a title, a search or an installed addon's catalogue: a
                                        page of this app */
void app_open_external(
    const char *url,
    const char *name); /* an addon's outside link: a stremio:///detail page here, else a code for the phone */
/* a link from outside the app that opens a title, origin://detail/<type>/<id>[/<video id>] (the system: a tap in a
   browser or another app). Any thread; kept until app_link_tick can open it: signed in, past the start, no film */
void app_link(const char *url);
void app_link_tick(void);
void app_refresh_boards(void); /* the library changed: the boards rebuild */
void app_cw_stale(void); /* Up next changed: Continue Watching is built again where it shows */
unsigned app_cw_version(void); /* bumps with it, for a list of Continue Watching that is on no page */
extern int app_splash_done;
void app_reveal_start(void); /* first launch: the page rises in once the splash goes */
float app_reveal_x(float delay, float dur); /* 0..1 of that entrance for a block with this delay (1 when none runs) */
int app_revealing(void);

/* frame */
float app_dt(void);
double app_now(void); /* seconds, monotonic */
unsigned app_frame(void);
void app_touch(void); /* a key arrived: idle timers restart */
void app_glow_kick(void);
/* the phone sent words: Search's glows surge and spring back */ /* bumps each time a new backdrop takes over */
float app_idle(void);
/* Appearance > Reduce motion: the viewer's choice, else the system's own setting where the platform has one */
int app_motion_reduced(void);
int app_system_motion_reduced(void);
float app_trailer_idle(void);
/* seconds since a key other than OK (the background trailer's own idleness) */ /* seconds since the last key */
int app_rtl(void);
void app_occluder(float x, float y, float w,
                  float h); /* an opaque panel holding still: the backdrop is not drawn under it (next frame) */
void app_occluder_drop(
    void); /* it moves now: the backdrop under it from this frame on (no hole for the frame it takes) */
void app_rtl_hold(int on); /* app_rtl() answers 0 while on: a page drawn left to right for a mirrored picture */
int app_mirror_key(int k); /* Left<->Right in RTL */

/* the edge: a push that way and back, over the element's own place */
typedef struct {
  Timer1 t;
  float dx, dy;
} Nudge;
void nudge_start(Nudge *n, int k);
void nudge_tick(Nudge *n, float dt);
float nudge_x(const Nudge *n);
float nudge_y(const Nudge *n);

/* hold OK: 0..1 of the way to the card menu (the line that runs around the card) */
float app_hold_progress(void);
int app_key_held(void); /* the key being handled repeats a held one (screens glide instead of popping) */
int app_ok_down(void); /* OK is held down now (a sheet's own hold reads it) */
void app_clock_draw(float right, float y, float alpha); /* the pages' clock, its right edge at x (the player's too) */
float app_fs_button(
    float right, float cy); /* Windows: the fullscreen button, right edge at right; the room it takes (0 elsewhere) */
float app_mini_button(float right, float cy); /* the same for the mini player (core/miniwin.h) */
float app_hold_k(double since); /* 0..1 of a hold begun then, on the same clock as the card menu's line */

/* ---- the top bar ---- */
#define NAV_SEARCH 0 /* the bar reads Search, then the four tabs (as the page); the profile picture before them */
#define NAV_HOME 1
#define NAV_SHOWS 2 /* Shows and Movies: Discover's board, its titles of that kind (board_disc_type) */
#define NAV_MOVIES 3
#define NAV_ANIME 4 /* anime only (board_disc_type 4); a setting hides it (off by default) */
#define NAV_CATALOGUE 5 /* the collections and every addon catalogue (board_disc_type 3); a setting hides it */
#define NAV_LIVE 6 /* only with a live TV catalogue */
#define NAV_VIDEOS 7 /* only with an addon of videos (core/videos.h); a setting hides it */
#define NAV_FILES 8 /* the files on this device and a drive (core/localfiles.h); a setting shows it */
#define NAV_LIB 9 /* My List */
#define NAV_SET                                                                                        \
  10 /* not an item: Settings (opened from the profile panel or the red key); its box is the picture's \
      */
#define NAV_N 11
typedef struct {
  int idx, active;
  int want;
  double swAt;
  Nudge nudge;
  Tween px, pw, pill;
  float pillShown;
  float chipX[NAV_N], chipW[NAV_N];
  int laidOut;
  float noticeW; /* the update notice's width beside the picture when laid out (0: none) */
} TopNav;
extern TopNav topNav;
int app_catalogue_on(void); /* the Catalogue tab is shown (Settings > Tabs) */
int app_anime_on(void); /* the Anime tab is shown (Settings > Tabs, off by default) */
/* a Discover tab, by board_disc_type (1 Shows, 2 Movies, 3 Catalogue, 4 Anime, 5 Live TV, 6 Videos), or My files (7),
   is shown: its switch in Settings > Tabs is on and, for Live TV and Videos, an addon offers such a catalogue */
int app_disc_tab_on(int dtype);
int app_files_can(void);
void topnav_relayout(void); /* the bar's words changed (a Tabs switch): laid out again */
void topnav_focus(void);
void topnav_leave(void); /* the content takes the focus (the pointer): the bar unlit */
void topnav_draw(void);
void topnav_tick(float dt);
void topnav_switch(int idx);
void app_color_key(int k); /* the remote's red (Settings, or the notice out) and green (Search) keys */
void app_open_settings(void); /* Settings (the profile panel's row) */
#if SB_MAC_MENU
int app_settings_ok(void); /* the Mac menu's Settings can open now */
void app_menu_settings(void); /* ... and opens it */
int app_search_ok(void); /* the Mac menu's Search can open now */
void app_menu_search(void); /* ... and opens it */
/* the Mac menu's Go: the tabs that are on the bar now, in its order. The n-th's number for app_menu_go and its word;
   -1 past the last */
int app_menu_tab(int n, const char **word);
void app_menu_go(int tab);
/* the Dock menu's titles: the n-th of Continue Watching; 0 past the last, in Kids mode and before a profile is chosen
 */
int app_menu_continue(int n, char *name, int cap);
void app_menu_resume(int n); /* its page */
#endif
void app_profile_pic(float x, float y, float D, float r); /* the profile in use: its picture, or colour + initial */
void app_caret_draw(float x, float cy, uint32_t c); /* the small down caret beside it */
int profpanel_open(void); /* the profile menu out of the picture (screens/profpanel.c); 0 when it cannot open */
float profpanel_k(void); /* 0 closed .. 1 open: the bar leaves its picture to the menu meanwhile */
int profpanel_is_open(void);

/* ---- the backdrop ---- */
void bg_set(const char *url, int delayMs,
            const char *alt); /* crossfades to the picture; alt = the poster when there is no backdrop */
void bg_clear(void);
void bg_draw(void);
void bg_tick(float dt);
void bg_set_mode(int detail); /* the shading: a title page shows more of the cover */
const char *bg_current(void);
void app_ambient_guide(int mode); /* the guide takes Settings' two glows for its page: 1 up, 2 fading out, 0 gone */
unsigned int
app_ambient_glass_tex(void); /* those glows, small, for glass over them (upside down, as targets are), 0 none */
void app_ambient_draw(void); /* ...and draws them over its base, once a frame */
unsigned
bg_glass_tex(float *alpha); /* the shown backdrop as drawn (upside down), 0 when none: the glass of the sheets */

/* ---- accent ---- */
extern uint32_t ACC, ACC2, ACC3, ACC_D, ACC_FG;
extern const char *ACCENT_KEYS[18];
void accent_apply(void); /* from the "accent" setting */
void accent_scope(const char *titleId, const char *poster,
                  const char *logo); /* dynamic modes: this title's colour (NULL = the default) */
void accent_tint_fetch(const char *id, const char *poster, const char *logo); /* ahead of time, for the focused card */
int accent_dynamic(void);
/* Sample colours and their foreground from the preview's poster and solid-colour logo. */
uint32_t accent_preview(const char *mode, const char *poster, uint32_t logo, uint32_t out[2]);
int accent_tint_of(const char *id, const char *poster, const char *logo,
                   uint32_t out[4]); /* a title's own accent: 1 ready, 0 being worked out */
uint32_t acc_a(float a); /* the accent with an alpha */

/* ---- the Magic Remote pointer ---- */
void app_pointer_move(float x, float y); /* layout units */
void app_pointer_button(int down, float x, float y);
void app_pointer_wheel(float dx, float dy);
#if SB_PRECISE_POINTER_NAV
void app_pointer_wheel_at(float dx, float dy, float x, float y, int shift);
void app_pointer_leave(void);
#endif
void app_pointer_rest(void);
void app_pointer_system(int show); /* the TV showed / hid its cursor */
/* what the pointer is over, for a desktop window's cursor: 0 nothing to click, 1 something to click, 2 a text field */
int app_pointer_shape(void);
/* a mouse or a keyboard joined to a phone or a tablet: its pages have no focus to move, so the wheel and the arrows
   scroll them, and a right button is a long press. 1: taken (0: a film, a panel, typing: as everywhere else) */
int app_touch_wheel(float dx, float dy, float x, float y, int shift);
int app_touch_key(int sym, int mod, int down);
void app_touch_menu(float x, float y);
int app_pointer_menu(float x, float y); /* a desktop's right button: the card menu there (1), or nothing to show (0) */
void app_menu_key(void); /* the keyboard's menu key: the focused card's menu */
int app_ptr_pressing(void); /* the OK being handled is the pointer's button, not a key */
int app_ptr_hold(void); /* the focus came from hovering (a desktop or a TV's pointer): rows keep their place */
#if SB_WINDOWED
int app_pointer_stale(int clicks); /* the second press of a double click, on a page the first one opened */
#endif
int app_scroll_hold(void); /* a desktop: the focus came from hovering, the page keeps its scroll */
int app_ptr_over(float x, float y, float w, float h); /* the pointer is shown and inside that rectangle */
int app_ptr_hovers(void (*focus)(int, int),
                   int a); /* the pointer is over the element with that focus callback and first value */

/* ---- toast / notices ---- */
void notice_card(float x, float y, float w, float h);
void toast(const char *msg, int ms, const char *key);
void toast_drop(const char *msg); /* this notice goes now, when it is the one on the screen */
int app_toast_on(void); /* a notice is up, or still coming or going */
void exit_ask(void);
#if SB_REMOTE_PAD && SB_NO_SELF_QUIT
int app_back_leaves(void); /* tvOS: Back now would leave the app (remote_tvos.m gives the press to the system) */
#endif
/* an editing command (ui/tedit.h) from the platform: the keyboard's caret keys and the menu bar's Edit items. 1 = a
   text line took it. Paste with no line to take it goes on to a card that wants a pasted code (K_PASTE) */
int app_edit(int cmd);
void app_quit(void);
int app_quitting(void);

/* the page colour */
#define PAGE RGB(18, 18, 20)
#define UPD_DOT RGB(0xf2, 0xf2, 0xf2) /* an update waiting: a plain white dot, never a title's colour */
#endif
