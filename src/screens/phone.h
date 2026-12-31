/* The phone and tablet UI (core/form.h): its own screens, drawn in dp, on the same data, addons, sync and player as
   the TV's. A finger scrolls, taps and holds (core/touch.h); there is no focus to move. The TV screens stay as they
   are and are registered instead on a TV.
     phone_shell.c  the tab bar, Back, what the phone draws itself
     phone_home.c   Home and Discover: a hero, then every row, each a strip the finger flings
     phone_live.c   Live TV: the channels, what is on, the guide
     phone_videos.c Videos and a channel's page: the data is the TV's (vidfeed.c)
     phone_peek.c   the card a long press opens: bigger, its preview playing inside it
     phone_detail.c a title's page: Play, the story, seasons and episodes
     phone_streams.c the streams sheet */
#ifndef SB_PHONE_H
#define SB_PHONE_H
#include "core/app.h"
#include "core/touch.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/icon.h"
#include <stdint.h>

/* the grid of the phone's pages, in dp */
#define PH_M 16.0f /* the page's side margin */
#define PH_TOPBAR 56.0f /* the top bar */
#define PH_TABBAR 60.0f /* the tab bar at the bottom */
#define PH_CHIPS 48.0f /* the chips under the top bar on Home and the tab pages */
#define PH_TOUCH 44.0f /* the least a finger's target is high (a button looks smaller and still has it) */
#define PH_R 8.0f /* a card's corners */
/* text sizes */
#define PH_TX_H1 26
#define PH_TX_ROW 17
#define PH_TX_BODY 14
#define PH_TX_SMALL 12
/* colours */
#define PH_TXT RGB(0xf2, 0xf1, 0xf6)
#define PH_TXT2 RGBA(0xf2, 0xf1, 0xf6, 168)
#define PH_SURF RGB(0x1d, 0x1b, 0x26)

void phone_register(void); /* main.c: the phone's screens in place of the TV's (a phone or a tablet only) */
int phone_owns(int scr); /* that screen is the phone's own (else a TV page shown as it is, for now) */
void phone_bars_draw(void); /* the tab bar, over the page (app.c) */
int phone_dock_bounds(float *x, float *y, float *w, float *h); /* tablet dock overlay, for touch-region exclusion */
int phone_is_tablet(void); /* a touch form whose shorter side is at least 600 dp */
float phone_top_inset(void); /* status bar/cutout room, in dp; shared by every phone page */
float phone_content_top(void); /* the first clear content line below the tablet dock, or the inset on phones */
float phone_bottom(void); /* where the page ends: the tab bar's top and navigation-bar safe area */
int phone_back(void); /* Back on a phone (app.c): 1 when handled */
void phone_go_tab(int scr); /* a tab: the page stack starts again from it */
int phone_tab_on(int type); /* a tab (a board type, 0 none) is shown: Settings > Tabs (app_disc_tab_on) */

/* Right to left (Arabic): a phone page is laid out left to right, as always, and drawn mirrored about the middle of the
   screen: positions, gradients and clips turn, pictures and letters do not (text still runs the way its language does).
   Its rectangles for the finger are the mirrored ones too (core/hit.c, core/touch.c). A page's draw is
   `int m = ph_mirror_begin(); ... ph_mirror_end(m);`. While it is on, app_rtl() answers 0, so a page that placed things
   for right to left itself (the tablet's hero and dock) is laid out left to right like the rest. A picture of a
   direction (a Back arrow) is drawn with ph_icon_dir. */
static inline int ph_mirror_begin(void) {
  if (!i18n_rtl() || gfx_mirrored())
    return 0;
  app_rtl_hold(1);
  gfx_mirror_push(SB_W / 2);
  return 1;
}
static inline void ph_mirror_end(int m) {
  if (!m)
    return;
  gfx_mirror_pop();
  app_rtl_hold(0);
}
static inline void ph_icon_dir(const char *name, float x, float y, float size, uint32_t color) {
  icon_draw_rot(name, x, y, size, color, gfx_mirrored() ? 180 : 0); /* (a turn of 180 degrees is the same mirrored) */
}

/* pieces every phone page draws */
int phone_art(const char *url, float x, float y, float w, float h,
              float r); /* a picture (cover-cropped), the waiting look until it is in; 1 when in */
int phone_art_missing(const char *url, float w, float h, float r, int fit);
void phone_pending(void); /* a page draws a placeholder for rows that have not come: its pictures are not all in */
int phone_pictures_in(void); /* the last frame drew pictures and none was still to come (for the start screen) */
void phone_poster(const Item *it, float x, float y, float w, float h); /* a title's poster card */
/* the name under an icon (a tab, a tile): it keeps its size when it fits in w, else it shrinks, down to 9 dp, else it
   takes two lines, else it is cut with an ellipsis. y is the top of one line at px */
void phone_icon_name(const char *name, float cx, float y, float w, int px, int weight, uint32_t color);
/* a card's words and pictures in the app's language, as far as TMDB has them and they are in (needs a TMDB key, as on
   the TV's pages); until then, and without, the item's own */
const char *phone_name(const Item *it);
const char *phone_story(const Item *it);
const char *phone_logo(const Item *it, char *buf, size_t cap); /* "": only a logo in another script, draw the name */
const char *phone_poster_url(const Item *it, float w, float h, float r, char *buf, size_t cap);
void phone_wide(const Item *it, float x, float y, float w,
                float h); /* a Continue Watching card: its backdrop, name and progress */
/* a card's line of details as text: an anime's (core/anilist.h) keeps its parts apart with a sign that is not drawn.
   Valid until the next call */
const char *phone_meta(const char *line);
float phone_say(const char *t, float cx, float y, float w, int px, int weight);
float phone_button_w(const char *label); /* the least width that shows its label whole, beside an icon */
float phone_button(const char *label, const char *icon, float x, float y, float w, float h, int primary, HitFn act,
                   int a, int b); /* a pill button; its width (w 0: fits) */
void phone_back_arrow(HitFn act); /* the way out of a page that covers the phone: an arrow at the top, under the bar */
/* a question or a notice over the page: its title, its words and, under each other, a button for each answer (the first
   is the one it proposes). a: how far it has come in; a tap outside runs outside(oa, 0); live 0: on its way out,
   nothing can be tapped. extra: room under the words for what the caller draws, from the height it returns */
typedef struct {
  const char *label;
  HitFn act;
  int a;
} PhoneAnswer;
float phone_ask(float a, int live, const char *title, const char *body, float extra, const PhoneAnswer *ans, int n,
                HitFn outside, int oa);
void phone_press_scale(int pressed, float x, float y, float w,
                       float h); /* push: a pressed card sinks a little (pop with gfx_scale_pop) */
void phone_update_dot(float cx, float cy); /* an update is waiting: a dot where Settings opens (the TV's badge) */
/* pull to refresh: a page pulled down past its top by PH_PULL (after the rubber band) and let go refreshes. The badge
   centred at cy, its dots lit as far as the pull t (0..1) has come, turning while busy */
#define PH_PULL 60.0f
void phone_pull_draw(float cy, float t, int busy);

/* the long-press card */
void phone_peek_open(const Item *it, float x, float y, float w, float h); /* it grows out of that card */
int phone_peek_on(void);
const Item *phone_peek_item(void); /* the title whose preview the card plays (btrailer.c), NULL when shut */
float phone_peek_since(void); /* seconds it has been open */
void phone_peek_shut_now(void); /* gone at once, no motion (the app sent to the back) */

/* the Live TV tab (phone_live.c): SCR_DISC while its type is 5 */
void phone_live_tick(float dt);
void phone_live_draw(void);
void phone_live_top(void); /* its tab again: back to the top */
int phone_live_back(void); /* 1 when Back only shut its guide or its list of categories */
/* the Videos tab (phone_videos.c): its tab again: back to the top */
void phone_videos_top(int scr);

/* the streams sheet */
void phone_streams_show(const char *type, const char *id, const char *vid, const char *title, const char *label,
                        int season, int episode); /* season -1: not an episode */
/* from the player's failure screen (videos: the title's, to name the episode) */
struct cJSON;
void phone_streams_open_for(const char *type, const char *id, const char *vid, const char *title,
                            const struct cJSON *videos);
void phone_streams_close(void);
int phone_streams_on(void);
void phone_downloads_enter(void);
void phone_downloads_tick(float dt);
void phone_downloads_draw(float x, float width, float top, float bottom);

extern Screen phoneHome, phoneDisc, phoneCol, phoneDetail, phoneSearch, phoneLib;
#endif
