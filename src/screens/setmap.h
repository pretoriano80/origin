/* Where each setting is shown: the sections, their pages, and on a page its headings and rows, by the settings' keys.
   The rows themselves are made in settings.c, in lists of their own; this only says where each goes and, for some, a
   shorter name that its heading makes clear. Pure (tests/setmap). */
#ifndef SB_SETMAP_H
#define SB_SETMAP_H
enum { SEC_WATCH, SEC_SCREENS, SEC_SYNC, SEC_ACCOUNT, SEC_N, SEC_FIND = SEC_N };
enum {
  PG_PLAY,
  PG_SOURCE,
  PG_AUDIO,
  PG_SUBS,
  PG_PICTURE,
  PG_DEBRID,
  PG_HOME,
  PG_CARDS,
  PG_TABS,
  PG_LOOK,
  PG_WETRAKR,
  PG_HISTORY,
  PG_PROFILE,
  PG_ADDONS,
  PG_KEYS,
  PG_ABOUT,
  PG_HOMEROWS,
  PG_CATROWS,
  PG_FIND,
  PG_N
};
typedef struct {
  const char *k; /* a key, or several with | between; * at an end stands for the rest. NULL: a heading, its words in lb;
                    or, with no lb, what follows is under Advanced */
  const char *lb; /* its name here; NULL: its own */
  int say; /* its explanation is shown on a TV too (a phone always does) */
  int sub; /* 1 set in under the row above, -1 not (though its list has it so), 0 as its list has it */
} MapRow;
typedef struct {
  int sec, up; /* up: the page a row opens this one from; -1: it is in its section's list */
  const char *lb, *ic, *ds;
  const char *prev; /* what is drawn above its rows */
  const MapRow *row;
  int n;
} MapPage;
extern const char *const SETMAP_SEC[SEC_N];
const MapPage *setmap_page(int id);
int setmap_match(const char *pat, const char *key);
#endif
