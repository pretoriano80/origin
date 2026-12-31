/* Live TV on a TV or a computer: the focused channel at the top (its logo, what is on now and next), the categories as
   chips, and under them the channels as square cards: a row for each category, or one category as a grid. The programme
   guide (a category's channels against the next hours) is the last chip. The rows are the Live TV board's
   (screens/board.c); phones keep theirs (screens/phone_live.c), on the same programmes. */
#ifndef SB_LIVELIST_H
#define SB_LIVELIST_H
#include "core/livetv.h"
#include "core/stremio.h"
#include "ui/gl.h"
#include "ui/palette.h"
/* what a channel shows at a moment (the player's title and bar): 0 when its guide does not say */
int livelist_now(const char *type, const char *id, time_t at, char *title, size_t cap, time_t *start, time_t *stop);
void livelist_draw(void);
int livelist_key(int k);
void livelist_tick(float dt);
/* OK on a channel: it plays at once, or its page opens (Settings > Tabs, "liveOpen"; what is on now in the guide always
   plays). One that is a list of videos: its page */
void livelist_open(const Item *it);
int livelist_on_category(void); /* the focus is on the chips, not on a channel */
#if SB_PRECISE_POINTER_NAV
/* a mouse's sideways wheel: the line of channels under y, or the chips (-1: neither), and a step along it */
int livelist_wheel_row(float y);
void livelist_wheel_step(int row, int dir);
#endif
int livelist_origin(float *x, float *y); /* the focused card's middle */

/* what the channel's page (screens/livepage.c) shares with it */
int live_opens_now(void); /* the setting: OK on a channel plays it at once */
int live_plays_itself(const Item *it); /* a channel, not a list of videos */
int live_fill_shows(const Item *it, time_t now, LiveShow *out, int max); /* its shows from now on, in order */
int livelist_shows(const Item *it, time_t now, const LiveShow **out); /* the same, kept for the channels in view */
int live_favourite(const char *id); /* in the Library, or starred in the channel editor */
void live_favourite_set(const Item *it, int on); /* made one of the Library's, or none of either */
void live_card_size(float *w, float *h, int *cols);
void live_card(const Item *it, float x, float y, float w, float h, int on, time_t now);
void live_hhmm(time_t t, char *out, size_t cap);
void live_bar(float x, float y, float w, float h, float k, uint32_t track, uint32_t fill); /* k: 0..1 */
typedef struct {
  GLuint tex; /* 0: on its way, or none */
  float asp, k; /* its own aspect; how far it has faded in */
  int none; /* there is no picture to wait for: the channel's name stands in for it */
  LogoLook look;
} LiveLogo;
void live_logo_get(const Item *it, float w, float h, LiveLogo *out);
/* whole in the box, on a plate when it would be lost on the page (fill: the plate is all the box; else around the logo,
   at the box's start). The width it takes */
float live_logo_put(const LiveLogo *l, const Item *it, float x, float y, float w, float h, int fill);
uint32_t live_logo_tint(const LiveLogo *l); /* the colour behind it: its own, or a neutral one */
/* the logo very large and faint at the page's far side, over a glow of its colour */
void live_logo_far(const Item *it, const LiveLogo *small, uint32_t tint, float x, float y, float w, float h, float a,
                   int sharp);
#endif
