#ifndef SB_DETAIL_H
#define SB_DETAIL_H
#include "core/app.h"
extern Screen detailScreen;
void detail_open_streams(const char *vid);
void detail_refresh_watched(void); /* after a watched change elsewhere */
void detail_paint_lib(void);
const char *detail_id(void);
/* actions shared by the title page and the filtered single-row board details */
enum { DETAIL_BOARD_PLAY, DETAIL_BOARD_TRAILER, DETAIL_BOARD_LIBRARY, DETAIL_BOARD_WATCHED };
void detail_board_action(const Item *it, int action);
/* a title's trailer in the player (the title page's button, the card menu) */
void detail_trailer(const char *type, const char *id, const char *name);
int detail_page_btn_key(int k); /* the reviews risen into the page: Left / Right / OK on the buttons held at the top */
#endif
