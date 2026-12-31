/* Movie collections (franchises) from TMDB, with the user's own key: Search offers a card for a collection whose name
   matches the query ("Harry Potter"), and the card opens a page of its films in release order. Each film opens its
   usual title page, so the installed addons play it (the id is its IMDb one). A card is an Item of type "collection"
   whose id is "tmcol:<TMDB id>"; it is never a title: it has no page, no menu, no place in the library.
   Answers come back on the main thread. No key, no answer, no match: the callback gets NULL (or an empty list) and
   nothing else changes. */
#ifndef SB_TMCOL_H
#define SB_TMCOL_H
#include "core/stremio.h"

#define TMCOL_MAX_CARDS 2 /* collection cards one search keeps (the best matches) */
#define TMCOL_MAX_FILMS 80 /* films one collection page lists: the earliest ones when it holds more */

typedef void (*TmcolCb)(ItemList *list, void *ud); /* list: malloc'd (itemlist_free), or NULL; always called once */

int tmcol_is(const Item *it); /* a collection card */
int tmcol_tmdb_id(const Item *it); /* its TMDB id, 0 when it is not one */
/* /search/collection: the cards for a query. 0 when there is no key (cb is not called); else the request's id, for
   net_cancel_queued (a cancelled request calls nothing) */
unsigned tmcol_search(const char *query, const char *lang, TmcolCb cb, void *ud);
/* /collection/<id>, then each film's IMDb id: its films, earliest release first, those with no IMDb id left out. cb is
   called once, with NULL when TMDB did not answer */
void tmcol_open(int tmdbId, const char *lang, TmcolCb cb, void *ud);
#endif
