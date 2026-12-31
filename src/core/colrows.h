/* The collections as rows of Home and of the Catalogue tab: the viewer's own lists and the imported ones, hidden and
   ordered like the catalogues' rows (core/homerows.h keeps both together, a collection by a hash of what it is) */
#ifndef SB_COLROWS_H
#define SB_COLROWS_H
#include "core/collections.h"
#include "core/homerows.h"
#include "core/stremio.h"
#define COLROWS_ADDON \
  "__collections" /* the addonId of a collection's HomeRow: they are ticked on a page of their own */
#define COLROWS_MAX 64
typedef struct {
  char id[HOMEROW_ID], title[96];
  const cJSON *saved; /* one of the viewer's lists, or */
  const Collection *col; /* an imported one */
  int hidden, place; /* place: in the viewer's order, or -1: ahead of every row that has one */
} ColRow;
/* those of a page (ROWS_HOME, ROWS_CATALOGUE), hidden ones too, in the order they show in; none on Home while its
   switch is off */
int colrows(int at, ColRow *out, int max);
/* "only the collections" was chosen for that page and none is left: every addon again, never an empty Home */
void colrows_check(int at);
/* c comes before a catalogue at `place` (-1: one with no place in the order, after all that have one) */
int colrow_before(const ColRow *c, int place);
void colrow_home(const ColRow *c, HomeRow *out); /* as Settings lists it */
int colrows_order(int at, HomeRow *out, int max); /* sb_home_order with the page's collections among them */
#endif
