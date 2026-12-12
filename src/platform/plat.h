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
/* the window size to ask for; fullscreen on TVs */
void plat_window_size(int *w, int *h, Uint32 *flags);
/* maps an SDL key event to the app's key codes (sb_keys.h); 0 = not a key the app uses */
int plat_map_key(const SDL_KeyboardEvent *e);
/* 1 when the platform types text for us (a keyboard on the Mac); 0 = the app shows its own keyboard */
int plat_text_input(void);
/* the device's name for logs ("LG webOS 4.4.2 OLED55C9") */
const char *plat_device_name(void);
/* the device's RAM in MB (0 when unknown): picks the picture budget and the drawing size */
int plat_mem_total_mb(void);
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
   SHA-256 (lower-case hex) and hands it to the installer, which may ask the user once; 0 = could not start */
int plat_install_start(const char *url, const char *sha256, const char *version);
/* where it is: 0 = on its way (msg: progress, may be ""), 1 = with the installer (msg says so), -1 = failed (msg: why)
 */
int plat_install_poll(char *msg, int cap);
/* n random bytes from the system (tokens, keys); 1 when all came */
int plat_random(void *buf, int n);
/* phones and tablets (core/form.h); no-ops elsewhere:
   the screen's turn (0 = as the device browses: a phone upright, a tablet either way; 1 = sideways, for a film),
   the system bars hidden (a film) or shown, a short buzz under the finger (a long press), the system bars' and a
   cutout's room in surface pixels, and a link opened in the device's browser or the app that owns it */
void plat_orientation(int landscape);
void plat_immersive(int on);
void plat_haptic(void);
void plat_safe_area(int *top, int *bottom, int *left, int *right);
int plat_open_url(const char *url);
/* the window's brightness and the system's media volume, for a phone's swipes on the film (0-100; stubs elsewhere) */
int plat_brightness_get(void); /* this window's brightness 0-100; when it follows the system, the system's level (0-100); -1 unknown/unsupported */
int plat_brightness_set(int pct); /* 0-100 for this window; -1 = follow the system again; returns 1 done, 0 unsupported */
int plat_sysvol_get(void); /* the system's media volume 0-100; -1 unsupported */
int plat_sysvol_set(int pct); /* returns 1 done, 0 unsupported, -2 fixed-volume route (can't change) */
void plat_gesture_insets(int *left, int *top, int *right, int *bottom); /* the system's gesture edges in window px; 0 where none */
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
/* Check EXT4 kernel support and idempotently register bundled USB startup hooks through HBC root exec. */
void plat_usb_hooks_setup(void);
/* the size in pixels of the EGL surface the app draws to, asked of the driver itself (not of the window): 1 when it
   answered (*pw and *ph set), 0 when it did not (they stay as they were) */
int plat_egl_surface_size(int *pw, int *ph);
#endif
#if SB_WINDOWED
void plat_fullscreen_toggle(void); /* a desktop window: fullscreen (borderless, the monitor's own mode) and back */
int plat_fullscreen_on(void); /* ... and whether it is now */
void plat_live_draw(
    void (*fn)(void)); /* a frame drawn by fn while the window's border is dragged (the app's loop waits then) */
const char *
plat_country(void); /* the country the user set in the system (two letters, "IE"), or NULL: the locale's is used */
#endif
#endif
