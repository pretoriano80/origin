/* Home / Discover / Library: one engine (a hero above rows of cards) with three data sources. */
#ifndef SB_BOARD_H
#define SB_BOARD_H
#include "core/app.h"
#include "core/collections.h"
extern Screen homeScreen, discScreen, libScreen, colScreen;
int board_home_ready(void);
int board_home_rows_ready(void); /* its first two rows have their cards (no billboard needed) */
const void *board_focus_row(char *title,
                            size_t cap); /* the fast-scroll test: the focused row (NULL: none) and its title */
int board_focus_pos(int *row, int *col, int *nrows); /* the fast-scroll test: Home's focus */
void tabs_warm_tick(void);
/* after start: the other tabs' first screens made ready in the background */ /* the first rows' posters are in, the
                                                                                 hero is set, the backdrop is up */
void board_invalidate_all(void); /* another account or profile: every page, with nothing of the last one's kept */
void board_addons_changed(void); /* an addon came, went or was switched: every page made of their catalogues */
void board_saved_items(ItemList *out, int max); /* My List: what was saved and not begun, newest first */
void board_invalidate(void); /* the library changed: Home and Library rebuild when shown */
void board_hero_changed(void); /* Settings > Hero source, or the addons, changed: Home's hero is asked for again */
void board_cw_stale(void); /* Up next changed: Continue Watching is built again where it shows */
void board_collections_changed(void); /* one's own collections: Home and Catalogue have them as rows */
void board_catalogue_stale(void); /* Settings > Catalogue rows changed: that tab is built again when shown */
const char *board_catalogue_hidden(void); /* the words for that tab with every catalogue hidden there, or NULL */
void board_kinds_stale(void); /* Home's catalogues changed: Shows and Movies rebuild */
void board_filters_changed(void); /* the browse layout or filters setting changed */
void board_rebuild(void); /* the board on screen reloads its rows in place, focus kept */
int board_is_live(void); /* the page is the Live TV tab's (board type 5) */
void board_live_changed(void); /* the Live TV tab's rows are made again (Settings' choice of its addon) */
int board_disc_type(void); /* 0 Discover (phones), 1 Shows, 2 Movies, 3 Catalogue, 4 Anime */
void board_anime_off(void); /* the Anime tab went off: its rows and what its page keeps are let go */
void board_anime_changed(void); /* typed tabs and Catalogue need the new anime preference */
void board_disc_type_set(int t); /* (a change: it builds afresh the next time it is entered) */
int board_spot_up(void);
int board_card_opens(void); /* 0: the focused card is a poster that keeps its size, with no room for a trailer */
float board_open_wait(void); /* how much longer than its quickest the focused cinematic card waits to open */
int board_on_billboard(void); /* the focus is on Home's cinematic billboard */
int board_channel_step(const char *id, int step, Item *out); /* Channel + / -: the next channel in its row */
/* the Live TV tab's rows as categories: screens/livelist.c on a TV or a computer, screens/phone_live.c on a phone */
typedef struct {
  const char *title;
  const Item *items;
  int n, loading; /* loading: its channels (or more of them) are on the way */
  int fav; /* the favourites: the Library's channels, or those starred in the channel editor */
} LiveRow;
int board_live_rows(void); /* the rows there are (some may have nothing to show) */
int board_live_row(int i, LiveRow *out); /* 1 when row i is a category to show: it has channels or is still asked */
void board_live_focus(int *row, int *col); /* the category and the channel in it with the focus */
void board_live_go(int row, int col); /* the focus moves there (col -1: its own); the row asked, its next page near its
                                         end */
/* the channels first..last of a row are on screen: its catalogue asked if it was not, its next page when they are near
   its end; an addon's channels are asked for their programmes, a few at a time, while the remote rests (a phone: only
   that, once its list rests) */
void board_live_seen(int row, int first, int last);
int board_live_find(const char *id, int *row, int *col); /* where a channel is, its focused row first; 0: nowhere */
int board_live_moved(const char *from, Item *to); /* once: Channel + / - went from this channel to another */
void board_live_settled(void); /* forgets it */
unsigned board_live_gen(void); /* changes when the rows are made again */
const char *board_col_note(void); /* a tile's page with nothing to show: why, else NULL */
int board_live_nothing(void); /* no category is coming (the tab's "No live channels") */
int board_slides_on(void); /* the page's spotlight is set to turn by itself (a slide is coming) */
#if SB_PRECISE_POINTER_NAV
int board_wheel_row(float x, float y);
void board_home_wheel(int row, float dx, float dy);
void board_home_keyboard(void);
void board_wheel_step(int ri, int dir);
#endif
int board_rows_docked(void); /* the rows have scrolled up under the top bar (its soft top fade shows) */
int board_near_items(const Item **out, int max); /* the cards around the focus: same row, the rows above and below */
const Item *board_next_item(void); /* the card right of the focus on Home / Discover, NULL when none */
void board_col_tick(void); /* an export the phone sent: taken in, Home rebuilt */
unsigned board_col_gen(void); /* how many times the collections have changed */
int  board_sample(Item *out, int max, char *rowTitle, int cap); /* titles from Home's first poster rows (Discover's when Home has none) and the first one's title, for the guide's pictures */       /* Discover's spotlight has the focus (it moves on by itself: no background trailer) */
/* phones (screens/phone_home.c): kind 0 Home, 1 Discover, 2 a collection tile's page */
typedef struct {
  const char *title;
  const Item *items;
  int n, wide, rank, hidden, label, seeAll, loading;
  float closing;
  const ColFolder *tiles;
  int ntiles;
} BoardRow;
void board_ph_enter(int kind);
void board_ph_refresh(int kind); /* pulled down: the rows are asked again */
int board_ph_loading(int kind); /* a row asked for is still on its way */
void board_ph_tick(int kind, int firstRow, int lastRow, float dt); /* the rows on screen: their cards loaded */
unsigned board_ph_gen(int kind); /* changes when the rows are made again */
int board_ph_nrows(int kind);
int board_ph_row(int kind, int i, BoardRow *out);
int board_ph_feat(int kind, const Item **out,
                  int max); /* the hero's picks (Home: the billboard's; Discover: the spotlight's) */
int board_ph_empty(int kind); /* the Catalogue or Live TV has no rows to show (after a short wait) */
int board_ph_waiting(int kind); /* Live TV has no row to show yet, but its catalogues are still answering */
/* Home, Shows or Movies with the network missing: why (NET_WHY_*), else 0; *retrying: Try again was just pressed */
int board_ph_offline(int kind, int *retrying);
void board_ph_retry(int kind);
const char *board_offline_reason(int why); /* the "No connection" card's line, in the device's words */
void board_ph_seen(int kind, int row, int col); /* the furthest card of a row drawn so far */
void board_ph_near_end(int kind, int row, int col);
void board_ph_open(int kind, int row, int col);
#endif
