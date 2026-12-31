#ifndef SB_SEARCH_H
#define SB_SEARCH_H
#include "core/app.h"
extern Screen searchScreen;
/* The Search keyboard: QWERTY, staggered as on a real keyboard (digits, Q row, A row half a key in, Z row a key in),
   then a row of Space, Backspace and Clear. Key i of SEARCH_KEYS, or SEARCH_NK + 0/1/2 for that last row. The tour's
   picture of Search draws the same keys. */
#ifndef SB_PHONE_TYPE
#define SB_PHONE_TYPE 1 /* Search offers typing on a phone (its QR); target.h: 0 where a keyboard types */
#endif
#define SEARCH_KEYS "1234567890qwertyuiopasdfghjklzxcvbnm"
#define SEARCH_NK 36
#define SEARCH_KROWS 4 /* rows of characters; row SEARCH_KROWS is Space, Backspace, Clear */
#define SEARCH_KPITCH 55.6f /* 10 keys of 50 fill the 552 wide panel */
#define SEARCH_KW 50.0f
#define SEARCH_KROWH 74.0f /* a row's step; a key is 66 high */
int search_key_row_len(int r); /* keys in row r (3 in the last) */
int search_key_index(int r, int c); /* the key at row r, place c */
void search_key_rc(int ki, int *r, int *c);
void search_key_pos(int ki, float *x, float *y, float *w); /* from the keyboard's top left, left to right */
/* phones (screens/phone_search.c) */
const char *search_query(void);
void search_set_query(const char *q);
void search_forget(void); /* another profile: the words, the results and the searches kept in memory */
const ItemList *search_results(void);
int search_busy(void);
int search_failed(void); /* nothing to show, and a source gave no answer: search_now() asks again */
const char *search_failed_words(void); /* which one it was */
void search_hold(int on); /* the viewer is among the results: the ones on show stay in place, new ones come after */
int search_live_only(void); /* the Live TV scope: only channels (kept for the session); SEARCH_VIDEOS: only videos */
void search_set_live_only(int on); /* it re-asks the query on screen in the new scope (0, SEARCH_LIVE, SEARCH_VIDEOS) */
int search_chip_scope(void); /* the scope the chip turns on or off, and its words */
const char *search_chip_label(void);
const char *search_scope_hint(void);
const char *search_scope_none(void); /* no addon can search in the scope: said so; NULL when one can */
int search_sug_list(const char **out, int max);
int search_recent(void); /* 1: that list is the last searches (the box is empty), and its last entry is Clear */
int search_recent_clear(int i); /* 1 when entry i is that Clear: the last searches are gone */
int search_erasing(void);
void search_opened(const Item *it); /* a result is opened: its search is one of the last ones */
void search_now(void); /* Enter: ask at once, without waiting for the typing to pause */
#endif
