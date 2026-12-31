/* The long press on the app's icon (SB_SHORTCUTS in target.h; phones and tablets): Search, My List, and what
   Continue Watching has first. The system keeps the list and shows it without the app, so it says no more than anyone
   who holds the phone may see: a title only when the user asked for it (iconTitle, off by default) and the account has
   one viewer and no PIN, nothing in Kids mode or signed out. */
#ifndef SB_SHORTCUTS_H
#define SB_SHORTCUTS_H
/* one was tapped: "search", "library", "continue" or "continue/<id>". Any thread; kept until shortcuts_tick can open
   it: past the start, a profile chosen and its PIN given */
void shortcuts_open(const char *what);
void shortcuts_tick(void); /* every frame: opens the one tapped, and tells the system when the list changed */
void shortcuts_away(void); /* while the app is in the back: the film just left is the first now */
#endif
