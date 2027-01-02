/* The half-watched titles WeTrakr has, its Playing list, as last read: what left it since, and why. A title taken out
   of Continue Watching here leaves that list too, and must not be sent back by another account, or another device, that
   still has the place. Pure, for tests/wetrakr_places.

   An entry: { "id", "ids", "se", "ep", "at": WeTrakr's date of the place (ms), "here": in the list when it was last
   read, "gone": since when it is not (ms), "cut": taken out by the viewer of this device, "back": put back here (ms) }.
   se and ep only for an episode, whose ids are its series' */
#ifndef SB_WETRAKR_PLACES_H
#define SB_WETRAKR_PLACES_H
#include "cJSON.h"

enum { WT_PLACE_SEND, WT_PLACE_KEEP, WT_PLACE_CUT };

/* the whole list was read: movies and episodes are its rows. 1: something changed */
int wetrakr_places_read(cJSON *list, const cJSON *movies, const cJSON *episodes, double now);
/* the entry of a row */
cJSON *wetrakr_places_of_row(const cJSON *list, const cJSON *row, int episode);
/* a row of the list, and the title here: does it have to leave the list? dismissed: when it was taken out of Continue
   Watching in this account (ms, 0: it was not); last: when it was played last here (ms). *again: it was put back since
   in another account of this device */
int wetrakr_places_leaves(const cJSON *entry, double dismissed, double last, int *again);
void wetrakr_places_cut(cJSON *entry, const char *id, double now); /* it does: taken out */
int wetrakr_places_back(cJSON *list, const char *id, double now); /* the viewer put the title back. 1: it was known */
/* a place here that is not in the list. ids: the title's own; season and episode: 0 and 0 for a film; last: when it was
   played last (ms); history: when the watched marks taken over last were read at WeTrakr (ms, 0: none yet).
   WT_PLACE_SEND: WeTrakr gets it; KEEP: it had it and no longer does, maybe as it was finished: not sent; CUT: it was
   taken out: it leaves Continue Watching here too */
int wetrakr_places_here(const cJSON *list, const char *id, const cJSON *ids, int season, int episode, double last,
                        double history);
/* one more row for the request that takes them out: { movies, shows } for POST /sync/tracking/remove. 0: no memory */
int wetrakr_places_ask(cJSON *body, const cJSON *row, int episode);
#endif
