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
void board_invalidate_all(void); /* another account: Discover too */
void board_invalidate(void); /* the library changed: Home and Library rebuild when shown */
void board_cw_stale(void); /* Up next changed: Continue Watching is built again where it shows */
void board_kinds_stale(void); /* Home's catalogues changed: Shows and Movies rebuild */
void board_rebuild(void); /* the board on screen reloads its rows in place, focus kept */
void board_catalogue_filters_changed(void); /* browsing filter preferences changed */
int board_disc_type(void); /* 0 Discover (phones), 1 Shows, 2 Movies, 3 Catalogue, 4 Anime */
void board_anime_off(void); /* the Anime tab went off: its rows and what its page keeps are let go */
void board_anime_changed(void); /* typed tabs and Catalogue need the new anime preference */
void board_disc_type_set(int t); /* (a change: it builds afresh the next time it is entered) */
int board_spot_up(void);
float board_open_wait(void); /* how much longer than its quickest the focused cinematic card waits to open */
int board_on_billboard(void); /* the focus is on Home's cinematic billboard */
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
void board_ph_tick(int kind, int firstRow, int lastRow, float dt); /* the rows on screen: their cards loaded */
unsigned board_ph_gen(int kind); /* changes when the rows are made again */
int board_ph_nrows(int kind);
int board_ph_row(int kind, int i, BoardRow *out);
int board_ph_feat(int kind, const Item **out,
                  int max); /* the hero's picks (Home: the billboard's; Discover: the spotlight's) */
int board_ph_empty(int kind); /* the Catalogue has no rows to show (after a short wait) */
void board_ph_seen(int kind, int row, int col); /* the furthest card of a row drawn so far */
void board_ph_near_end(int kind, int row, int col);
void board_ph_open(int kind, int row, int col);
#endif
