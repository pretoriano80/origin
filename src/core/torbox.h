/* TorBox (torbox.app), the viewer's own account: what was streamed from it is deleted there once it is watched, or
   removed from Continue Watching, when Settings > Keys > "Delete from TorBox after watching" says so. Main thread,
   never blocks. */
#ifndef SB_TORBOX_H
#define SB_TORBOX_H
#include "core/stremio.h"

void torbox_init(void); /* after store_init() and net_init() */
void torbox_tick(void); /* after net_pump() */
void torbox_flush(void); /* at exit: waits for what is still being written */
int torbox_connected(void);
void torbox_connect(void); /* a code to approve on the phone; connected already: another account */
void torbox_disconnect(void); /* the sign-in goes from this device, and what was to be deleted is forgotten */
/* "Delete all TorBox downloads": how many there are is asked first, to say it in the question */
void torbox_count(void);
int torbox_counted(int *n); /* 1, once: the answer came */
void torbox_count_drop(void); /* the page was left: no question any more */
void torbox_delete_all(void);
void torbox_option_changed(void); /* the option was set: "Never" forgets, after a minute, what was to be deleted */
/* a film (se and ep 0) or an episode begins from this link; then its file's size, once the player knows it */
void torbox_played(const Stream *s, const char *id, const char *vid, const char *name, int series, int se, int ep);
void torbox_size(const char *id, const char *vid, double bytes);
void torbox_put_back(const char *id); /* and put it back there after all */
void torbox_removed(const char *id); /* the viewer took the title out of Continue Watching: as watched, for this */
#endif
