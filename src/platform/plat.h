/* What differs per device, behind one small interface. The core never includes a platform
   header: webOS, the Mac preview, and later Android TV and Tizen each implement this file. */
#ifndef SB_PLAT_H
#define SB_PLAT_H
#include <SDL2/SDL.h>

/* before SDL_Init: environment, hints */
void plat_pre_init(const char *appId);
/* after the window exists */
void plat_post_window(SDL_Window *w);
/* where the bundled assets are (fonts, i18n) and where to keep data (settings, caches) */
void plat_cursor_visible(
    int on); /* the TV's own pointer, which it draws itself: shown or hidden now (no-op where there is none) */
const char *plat_asset_dir(void);
const char *plat_data_dir(void);
#ifdef __ANDROID__
int plat_download_network(int wifiOnly);
int plat_download_status(int progress, int visible);
int plat_mobile_data(void); /* the internet comes over the phone's own data now */
#else
static inline int plat_mobile_data(void) {
  return 0;
}
#endif
/* the window size to ask for; fullscreen on TVs */
void plat_window_size(int *w, int *h, Uint32 *flags);
/* maps an SDL key event to the app's key codes (sb_keys.h); 0 = not a key the app uses */
int plat_map_key(const SDL_KeyboardEvent *e);
/* 1 when the platform types text for us (a keyboard on the Mac); 0 = the app shows its own keyboard */
int plat_text_input(void);
/* 1 while the system's keyboard is up (a field has the typing), 0 when it is not, -1 when the platform cannot say.
   Only where SB_NATIVE_KEYBOARD is set (tvOS, where the system closes its keyboard by itself and SDL goes on saying
   that text input is active; Android TV, where an input method can go without a Back the app hears); elsewhere -1 */
#if SB_NATIVE_KEYBOARD
int plat_keyboard_shown(void);
#else
static inline int plat_keyboard_shown(void) {
  return -1;
}
#endif
/* the kind of field the system keyboard types: its keys (an @ for an e-mail) and its Return key's name */
enum { KB_TEXT, KB_SEARCH, KB_EMAIL, KB_NAME, KB_SECRET, KB_EMPTIED = 100 };
/* Before the system keyboard opens (SDL_StartTextInput), or as it moves to another field: the text the field holds now,
   so that the keyboard shows it and edits it, not what an earlier field left there, and its kind. KB_SECRET gives the
   keyboard nothing to show or learn. Only where SB_UIKIT_KEYBOARD is set (iOS, tvOS: SDL's one hidden UITextField
   types every field) or SB_KEYBOARD_KINDS (Android: the kind only, SDL's hidden field keeps its own text); elsewhere
   nothing */
#if SB_UIKIT_KEYBOARD || SB_KEYBOARD_KINDS
void plat_keyboard_field(const char *text, int kind);
#else
static inline void plat_keyboard_field(const char *text, int kind) {
  (void)text;
  (void)kind;
}
#endif
/* the field being typed in was emptied by the app (a Clear button): without this the keyboard's word goes on, and what
   is typed next is corrected and completed as the rest of a word that is gone */
static inline void plat_keyboard_emptied(int kind) {
#if SB_KEYBOARD_KINDS
  kind = KB_EMPTIED; /* (the same field: it is only told to start again) */
#endif
  plat_keyboard_field("", kind);
}
#if SB_UIKIT_KEYBOARD
/* a password typed in the system's own secure field, in a dialog of its own (the dialog's title, the password so far,
   its two buttons' words): 1 when it is up. plat_secret_poll then says 2 while it is, 1 with the text in out when Done
   closed it, -1 when Cancel or Menu did, 0 when nothing was asked */
int plat_secret_ask(const char *title, const char *current, const char *done, const char *cancel);
int plat_secret_poll(char *out, size_t cap);
#else
static inline int plat_secret_ask(const char *title, const char *current, const char *done, const char *cancel) {
  (void)title;
  (void)current;
  (void)done;
  (void)cancel;
  return 0;
}
static inline int plat_secret_poll(char *out, size_t cap) {
  (void)out;
  (void)cap;
  return 0;
}
#endif
/* the device's name for logs ("LG webOS 4.4.2 OLED55C9") */
const char *plat_device_name(void);
/* the device's RAM in MB (0 when unknown): picks the picture budget and the drawing size */
int plat_mem_total_mb(void);
#if SB_SYSTEM_REDUCE_MOTION
int plat_reduce_motion(void); /* the system's own "reduce motion" (Apple; Android, Windows: animations off) is on */
#endif
#if SB_SYSTEM_TEXT_SCALE
float plat_text_scale(void); /* the system's text size as a factor, 1 as usual (Android's font size, iOS's Text Size) */
#endif
#if SB_SYSTEM_DENSITY
float plat_density(void); /* pixels per dp now (Android's display size), 0 when not known */
#endif
#if SB_SCREEN_READER
int plat_screen_reader(void); /* the system's screen reader (TalkBack, VoiceOver) is running */
void plat_announce(const char *utf8); /* it reads these words out (core/a11y.c) */
#endif
void plat_thread_background(
    int nice); /* the calling thread yields to the drawing thread (and threads it starts inherit it) */
/* the calling thread gets no wake-up preemption of the drawing thread (SCHED_BATCH, Android only; elsewhere nothing).
   Only for workers that can fall behind: it is inherited by the threads they start */
#ifdef __ANDROID__
void plat_thread_batch(void);
#else
static inline void plat_thread_batch(void) {}
#endif
/* an SDL event as the app's life sees it: 1 = back in front (a relaunch, a return from another app),
   -1 = sent to the back, 0 = neither. webOS also accepts NULL from its away loop for a throttled focus poll. */
int plat_lifecycle(const SDL_Event *e);
/* the TV's own UI language ("fr-FR"), asked once; NULL when the platform does not say */
const char *plat_ui_locale(void);
/* the system's clock setting: 1 for 24 hours, 0 for 12, -1 when the platform does not say (the locale decides) */
int plat_clock_24h(void);
#if SB_WEBOS
int plat_take_locale_change(void); /* a late answer, consumed on the main thread */
#endif
/* a one-reply call to a system service, waited for at most timeoutMs; the reply's payload (malloc'd) or NULL.
   webOS: luna ("luna://com.webos.settingsservice/getSystemSettings"); elsewhere always NULL */
char *plat_luna_call(const char *uri, const char *payload, int timeoutMs);
/* a call that answers more than once ({"subscribe":true}): each reply's payload reaches cb on the main thread,
   from plat_luna_pump() (call it every frame while one runs). A handle, or 0 when the call could not be made
   (always 0 off webOS) */
typedef void (*PlatLunaCb)(const char *payload, void *ud);
unsigned long plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb, void *ud);
void plat_luna_cancel(unsigned long handle);
void plat_luna_pump(void);
/* a call whose answer nobody waits for (a refusal is logged); 0 when it could not be sent (always 0 off webOS) */
int plat_luna_send(const char *uri, const char *payload);
/* the panel's lines (2160 on a 4K TV) from the platform itself, without a system service; 0 when unknown */
int plat_panel_lines(void);
/* 1 when the remote has the red and green keys (every LG remote; some Android TV remotes, no Google TV or Fire TV one):
   the guide and the notices name them only then */
int plat_color_keys(void);
/* where the platform has its own package installer (SB_PLAT_INSTALLER in target.h): downloads the package, checks its
   SHA-256 (lower-case hex) and hands it to the installer, which may ask the user once; 0 = could not start (a following
   plat_install_poll then says why, as for -2) */
enum {
  PLAT_INSTALL_STARTED = 1,
  PLAT_INSTALL_PORTABLE = 2,
  PLAT_INSTALL_RELEASE_PAGE = 3 /* could not determine how this copy was installed */
};
int plat_install_start(const char *url, const char *sha256, const char *version);
/* where it is: 0 = on its way (msg: progress, may be ""), 1 = with the installer (msg says so), -1 = failed (msg: why),
   -2 = it cannot be installed from here but the package can still be had by hand (macOS: the app may not replace itself
   where it is; msg: why). A progress line may end in a number after an ellipsis ("Downloading… 12 MB"): what comes before
   the ellipsis and every why is an English key of the translations, which update.c shows in the app's language */
int plat_install_poll(char *msg, int cap);
/* 1 while a film is open: a package that is ready waits before the step that closes the app or puts a page of the
   system in front of it */
void plat_install_hold(int on);
/* where the data folder is one the system may empty (SB_STATE_MIRROR in target.h; tvOS keeps it in Caches): the sign-in
   and the small settings, as one JSON object, are kept a second place the system does not clear. save replaces what was
   kept (NULL: forgets it); load returns it, to free(), or NULL when nothing is kept. store.c reads it only when
   state.json is gone */
#if SB_STATE_MIRROR
int plat_state_mirror_save(const char *json); /* 1: the copy is kept; 0: it was not (the caller sends it again) */
char *plat_state_mirror_load(void);
#endif
/* where a setup shows choices (SB_SETUP_PREFS in target.h; for now the update check, updAuto): load takes a choice
   the setup changed into the settings, right after store_init; save writes a change made in Settings back, so the
   next setup shows it (0: it could not) */
void plat_setup_prefs_load(void);
int plat_setup_prefs_save(void);
#if defined(__ANDROID__)
/* My files (core/localfiles.c). plat_files_places: the device's own storage and the drives in it the app may read,
   "<path>\t<name>\n" each (malloc'd, or NULL), and in access what the system allows (LF_ACCESS_*); any thread.
   plat_files_ask: the system's question, or its page, for the next access up; 0 when it has neither (main thread) */
char *plat_files_places(int *access);
int plat_files_ask(void);
#endif
/* n random bytes from the system (tokens, keys); 1 when all came */
int plat_random(void *buf, int n);
/* phones and tablets (core/form.h); no-ops elsewhere:
   the screen's turn (0 = as the device browses: a phone upright, a tablet either way; 1 = sideways, for a film),
   the system bars hidden (a film) or shown, a short buzz under the finger (HAPTIC_*), the system bars' and a
   cutout's room in surface pixels, and a link opened in the device's browser or the app that owns it */
enum {
  HAPTIC_PRESS, /* a long press took */
  HAPTIC_TICK, /* a choice among chips, tabs or seasons moved */
  HAPTIC_CONFIRM /* something asked for was done */
};
void plat_orientation(int landscape);
void plat_immersive(int on);
void plat_haptic(int kind);
void plat_safe_area(int *top, int *bottom, int *left, int *right);
#if SB_SHORTCUTS
/* the entries of the long press on the app's icon (core/shortcuts.c): a line each, what it opens, a tab, its name */
void plat_shortcuts(const char *list);
#endif
int plat_open_url(const char *url);
#ifdef __ANDROID__
/* Settings > Playback > Player "Another app": url to a video player the user picks, with its title and the second to
   begin at. 1 when the choice opens, 0 when no other app here plays videos. plat_external_done: 1 once, when that app
   is done, with where it stopped and the length in seconds (-1 each when it did not say), ended 1 when it played out */
int plat_play_external(const char *url, const char *title, double startSec);
int plat_external_done(double *posSec, double *durSec, int *ended);
#endif
#if SB_PIP_APP
/* Picture in Picture (SB_PIP_APP in target.h; Android phones and tablets): the film goes on in a small window over the
   other apps. The system runs the window and its buttons (they come back as the media session's do, nowplaying.h); the
   app keeps ticking and drawing in it as ever, and is away only when it is closed or the screen locks */
enum {
  PLAT_PIP_AUTO = 1, /* leaving the app now puts the film in the window */
  PLAT_PIP_PLAYS = 2, /* it plays: the window's button pauses */
  PLAT_PIP_SEEKS = 4, /* the window has 10 s back and forward too */
  PLAT_PIP_FILM = 8 /* a film's picture is up */
};
int plat_pip_ok(void); /* this device has it, and its owner has not switched it off for the app */
int plat_pip_on(void); /* the app is in the small window now */
void plat_pip_state(int flags); /* PLAT_PIP_*, every frame: only a change reaches the system */
int plat_pip_enter(void); /* into the window now; 0 when it can't be asked */
void plat_pip_close(void); /* the film is over: the window goes, the app stays in the back */
#endif
/* where the app cannot install its own update but a sideloading app can (SB_UPDATE_HANDOFF in target.h; iOS): asks
   AltStore, then SideStore, to fetch and install the IPA at ipaUrl (https, ending .ipa). 1 when one of them was opened,
   0 when none is installed or the address is not an IPA's (the caller then opens the browser) */
int plat_update_handoff(const char *ipaUrl);
/* the window's brightness and the system's media volume, for a phone's swipes on the film (0-100; stubs elsewhere) */
int plat_brightness_get(void); /* this window's brightness 0-100; when it follows the system, the system's level (0-100); -1 unknown/unsupported */
int plat_brightness_set(int pct); /* 0-100 for this window; -1 = follow the system again; returns 1 done, 0 unsupported */
int plat_sysvol_get(void); /* the system's media volume 0-100; -1 unsupported */
int plat_sysvol_set(int pct); /* returns 1 done, 0 unsupported, -2 fixed-volume route (can't change) */
#if SB_WATCH_NEXT
/* the launcher's row (core/watchnext.c). list: a title a line, its fields apart by tabs: id, link, title, picture, when
   it was last watched, then numbers: 1 a film, 1 its next episode, 1 a wide picture, season, episode, place and length
   in ms; on webOS also the name of the row it is of, last */
int plat_watch_next_ok(void); /* this device's launcher has such a row */
void plat_watch_next(const char *list);
#if SB_WEBOS
int plat_watch_next_told(void); /* the last list is with the TV: it is given by a worker, and may be refused */
void plat_watch_next_finish(int ms); /* at the exit: waits for that worker, this long at most */
void plat_launch_target(const char *json); /* the parameters of a launch: a title's link in them is opened */
#endif
#endif
void plat_gesture_insets(int *left, int *top, int *right, int *bottom); /* the system's gesture edges in window px; 0 where none */
#if SB_ROUTE_PICKER
/* the system's AirPlay button over the film's top row (target.h; iOS): its square at x, y, size in the canvas' units
   (canvasW wide), alpha 0 hides it. Called every frame; only a change reaches the system */
void plat_route_picker(float x, float y, float size, float canvasW, float alpha);
/* 1, once: the sound has just gone to an AirPlay device and the picture is still on this screen alone */
int plat_route_sound_only(void);
#endif
/* the system took the finger away (Android's ACTION_CANCEL, which SDL reports as lifts): the platform pushes an SDL
   user event of this type, ahead of those lifts. 0 where there is none (it then never matches an event) */
unsigned plat_touch_cancel_event(void);
#if SB_PLAT_GL
/* where the platform makes the GL surface itself (target.h): the context on window w (NULL on failure), the swap, the
   swap interval, and the surface's size in pixels */
void *plat_gl_create(SDL_Window *w);
void plat_gl_swap(SDL_Window *w);
void plat_gl_interval(int n);
void plat_gl_size(SDL_Window *w, int *pw, int *ph);
void plat_gl_destroy(void *ctx);
#endif
#if SB_WEBOS
/* An EXT4 USB drive, which the TV can read but does not mount for apps (ext4_webos.c): mounted through the Homebrew
   Channel while Settings' "ext4Drive" is on. Main thread only; the calls to the TV are made by a worker */
typedef enum {
  EXT4_OFF,
  EXT4_WAIT, /* asked, no answer yet */
  EXT4_OK,
  EXT4_NONE, /* no such drive in the TV */
  EXT4_MANY, /* more than one EXT4 partition: which one is not for the app to guess */
  EXT4_TAKEN, /* mounted somewhere else already */
  EXT4_NOROOT, /* not a rooted TV, or the Homebrew Channel has no root */
  EXT4_NOWRITE,
  EXT4_FAILED
} Ext4State;
int plat_ext4_can(void); /* the TV's kernel knows EXT4 */
void plat_ext4_pump(void); /* once a frame */
Ext4State plat_ext4_state(void);
unsigned plat_ext4_serial(void); /* moves when the state does */
void plat_ext4_remove(int cache); /* it was switched off. cache: delete what is kept on the drive too */
/* the size in pixels of the EGL surface the app draws to, asked of the driver itself (not of the window): 1 when it
   answered (*pw and *ph set), 0 when it did not (they stay as they were) */
int plat_egl_surface_size(int *pw, int *ph);
#endif
#if SB_TEXT_EDIT
/* a key that edits a line of text rather than steering (the arrows with Shift, Option or Command on a Mac, Control on
   Windows, Home, End, Delete, Command or Control +A/C/X/V): the command for app_edit (ui/tedit.h), or 0 when it is not
   one. Asked on a key press first; when no text line takes the command the key goes on as the remote's key */
int plat_edit_key(const SDL_KeyboardEvent *e);
#endif
#if SB_MAC_MENU
/* the Mac's menu bar (mac_ui.m): built once the language is known, kept in that language, and its choices that the app
   itself carries out come back one at a time through plat_menu_poll (0 when there is none) */
enum {
  PM_SETTINGS = 1,
  PM_FULLSCREEN,
  PM_PASTE,
  PM_CUT,
  PM_COPY,
  PM_SELALL,
  PM_SEARCH,
  PM_CLOSE,
  PM_PLAY,
  PM_BACKW,
  PM_FORW,
  PM_NEXT_EP,
  PM_PREV_EP,
  PM_FASTER,
  PM_SLOWER,
  PM_MUTE,
  PM_MINI,
  PM_TAB = 100, /* ... and up: the bar's tab (app_menu_tab) */
  PM_CONTINUE = 200 /* ... and up: the title at that place in Continue Watching (app_menu_continue) */
};
void plat_menu_init(void);
int plat_menu_poll(void);
/* the last scroll came from a trackpad or a Magic Mouse (fine steps), not a wheel's notches. While a film is open the
   glide that runs on after the fingers lift is dropped (mac_ui.m), so it does not keep changing the volume */
int plat_wheel_fine(void);
/* nothing of the window can be seen: covered by other windows, on another Space, the display asleep */
int plat_window_occluded(SDL_Window *w);
#endif
#if SB_WINDOWED
void plat_fullscreen_toggle(void); /* a desktop window: fullscreen (borderless, the monitor's own mode) and back */
/* 0 on mains, 1 on battery, 2 when the system saves power (Low Power Mode, Battery saver); read every 5 s */
int plat_power_saving(void);
int plat_fullscreen_on(void); /* ... and whether it is now */
void plat_mini_window(SDL_Window *w, int on); /* the mini player (core/miniwin.h): what only the system can do for it */
void plat_live_draw(
    void (*fn)(void)); /* a frame drawn by fn while the window's border is dragged (the app's loop waits then) */
const char *
plat_country(void); /* the country the user set in the system (two letters, "IE"), or NULL: the locale's is used */
#endif
#endif
