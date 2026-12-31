#ifndef SB_DETAIL_H
#define SB_DETAIL_H
#include "core/app.h"
extern Screen detailScreen;
#if SB_PRECISE_POINTER_NAV
/* a mouse's sideways wheel: the row under a point (seasons, episodes; -1: neither), and a step along it */
int detail_wheel_row(float x, float y);
void detail_wheel_step(int row, int dir);
#endif
void detail_open_streams(const char *vid);
void detail_refresh_watched(void); /* after a watched change elsewhere */
void detail_paint_lib(void);
const char *detail_id(void);
void detail_back_from(
    const char *person); /* Back from this person's page: the next title page puts the focus on them */
int detail_is_channel(void); /* the page is a Live TV channel's (screens/livepage.c) */
/* a title's trailer in the player (the title page's button, the card menu) */
void detail_trailer(const char *type, const char *id, const char *name);
/* the buttons under a card's details on the browse pages (screens/board.c): the title page's, without opening it */
enum { DETAIL_BOARD_PLAY, DETAIL_BOARD_TRAILER, DETAIL_BOARD_LIBRARY, DETAIL_BOARD_WATCHED };
void detail_board_action(const Item *it, int action);
int detail_item_watched(
    const Item *it); /* a film watched, or all of a series that has aired (0 until its page is known) */
int detail_trailer_of(const char *id); /* the trailer asked for last is that title's */
int detail_trailer_more(const char *id); /* and another one of it may be tried without asking: three in a row at most */
void detail_trailer_again(int byItself); /* it is looked for once more */
int detail_page_btn_key(int k); /* the reviews risen into the page: Left / Right / OK on the buttons held at the top */
struct cJSON;
/* "On now: ..." / "Up next: ..." into out[0] / out[1] (empty when unknown); 1 when either is known */
int detail_programme_facts(const struct cJSON *videos, char out[2][160]);
#endif
