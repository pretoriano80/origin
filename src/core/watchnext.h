/* The launcher's own row of films to go on with (SB_WATCH_NEXT in target.h; Android TV's "Play Next" / "Continue
   watching"): the first titles of Continue Watching. It is on the screen without the app, so it holds only what the
   app's Home would show whoever opens it now: nothing while "Who's watching?" or a PIN comes first, in Kids mode,
   signed out, or with the setting off. */
#ifndef SB_WATCHNEXT_H
#define SB_WATCHNEXT_H
#include "core/stremio.h"
void watchnext_tick(int away); /* every frame, and once more as the app leaves (away: at once) */
#if SB_WEBOS
/* Settings > TV's home screen: the rows that give cards. Home's catalogues that can be among them, in Home's order
   (never channels or videos), and the ones chosen ("watchNextCats"), WATCHNEXT_CATS at most */
#define WATCHNEXT_CATS 6
int watchnext_catalogues(HomeRow *out, int max);
int watchnext_catalogue_on(const char *id);
void watchnext_catalogue_set(const char *id, int on);
/* a card of Continue Watching or Next episodes was picked (its link says so): with "Play right away" chosen its page
   opens and the title plays over it. 0: nothing was done */
int watchnext_play(const char *type, const char *id);
#endif
#endif
