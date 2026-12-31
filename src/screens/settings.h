#ifndef SB_SETTINGS_H
#define SB_SETTINGS_H
#include "core/app.h"
extern Screen setScreen;
#if SB_PRECISE_POINTER_NAV
void settings_pointer_wheel(float x, float y, float dy);
#endif
int settings_typing(void); /* a line of text is being typed */
void settings_open_about(void);
void settings_addons_changed(void); /* an open Settings page shows the addons as they are now */
void settings_open_keys(void); /* Settings > Keys (the TMDB key, the Trakt id) */
void settings_reload_language(const char *lang);
void settings_log(void); /* the debug log: the version and the choices a log is read against */
int settings_apply_pref(
    const char *key,
    const char *value); /* a setting from outside (a phone): kept and applied as a change here is; 1 = it changed */
#if SB_WEBOS
void settings_cache_limit(void (*apply)(int mode, int value)); /* Performance > Persistent Cache, as store.h's limit */
#endif
void settings_open_usb(void);
void settings_ui_size_apply(int pct); /* Interface size / Text size, in percent (100: as designed) */
#if SB_WINDOWED
void settings_ui_size_step(int dir); /* Command or Control with + (1), - (-1) or 0 (0) */
#endif
/* the USB notices: Playback, the USB drive's row */ /* the update notice: About, its first row */
#endif
