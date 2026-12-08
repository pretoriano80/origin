#ifndef SB_DETAIL_H
#define SB_DETAIL_H
#include "core/app.h"
extern Screen detailScreen;
void detail_open_streams(const char *vid);
void detail_refresh_watched(void); /* after a watched change elsewhere */
void detail_paint_lib(void);
const char *detail_id(void);
int detail_is_channel(void); /* the page is a Live TV channel's (screens/livepage.c) */
/* a title's trailer in the player (the title page's button, the card menu) */
void detail_trailer(const char *type, const char *id, const char *name);
/* the buttons under a card's details on the browse pages (screens/board.c): the title page's, without opening it */
enum { DETAIL_BOARD_PLAY, DETAIL_BOARD_TRAILER, DETAIL_BOARD_LIBRARY, DETAIL_BOARD_WATCHED };
void detail_board_action(const Item *it, int action);
int detail_item_watched(
    const Item *it); /* a film watched, or all of a series that has aired (0 until its page is known) */
int detail_page_btn_key(int k); /* the reviews risen into the page: Left / Right / OK on the buttons held at the top */
struct cJSON;
/* "On now: ..." / "Up next: ..." into out[0] / out[1] (empty when unknown); 1 when either is known */
int detail_programme_facts(const struct cJSON *videos, char out[2][160]);
#endif
