/* What the Windows package has and how it behaves. The shared code reads these instead of asking which OS it is on;
   tools/build.sh includes this file in every source file (after compat/compat.h, which fills in the POSIX calls). */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_NATIVE_TEXT_FIRST 1
#define SB_TEXT_SELECTION_ACK 1
#define SB_MPV 1 /* films play with mpv (core/video.h: video_has_end) */
#define SB_AUDIO_DELAY 1 /* the player's Audio list moves the sound earlier or later (mpv) */
#define SB_CUT_OFF 1 /* video_cut_off (core/video.h) */
#define SB_TEXT_LOOK 1 /* video_text_look (core/video.h): the subtitles mpv draws take the viewer's style */
#define SB_GAMEPAD 1
#define SB_NOWPLAYING \
  1 /* the system media controls, as Apple's Now Playing (platform/apple/nowplaying.h, smtc_win.c) */
#define SB_DISCORD 1 /* what plays, as a Discord status when switched on (core/discord.h) */
#define SB_PKG_KIND "_windows_setup.exe"
#define SB_DL_SUFFIX ".dll"
#define SB_SEEK_PREVIEW 1 /* a picture of the film over the seek bar (core/seekpreview.h) */
#define SB_LIVE_FROM 1 /* video_live_from (core/video.h) */
#define SB_HAS_USB 0
#define SB_HAS_CAST 0 /* the receiver would listen on every network at start: a firewall prompt on first launch */
#define SB_HAS_DTS 0 /* mpv decodes DTS and TrueHD itself */
#define SB_GL_ES 1 /* GLES2 through ANGLE, on Direct3D 11 */
#define SB_PLAT_GL 1 /* the platform makes the GL surface (plat_gl_*): a composition layer above the video window */
#define SB_TV_PACER 1 /* the frame loop's own pacing, with the driver waiting for the screen (SB_VSYNC_DEFAULT) */
#define SB_VSYNC_DEFAULT 1 /* a desktop has no reason to keep the swap from waiting for the screen */
#define SB_POINTER 1 /* a mouse: rows hold still under it (board.c) */
#define SB_WINDOWED 1 /* a desktop window: resized, fullscreen, minimised; a mouse and a keyboard */
#define SB_PRECISE_POINTER_NAV 1 /* keep pointer hover and wheel input out of tab focus */
#define SB_ADAPTIVE_LAYOUT 1 /* use the entire window without stretching the 16:9 design */
#define SB_SYSTEM_REDUCE_MOTION 1 /* plat_reduce_motion: "Animation effects" off is Reduce motion's default */
#define SB_STATIC_CURL 1
#define SB_CACHE_MB 400
#define SB_IMG_BUDGET_MB 96
#define SB_IMG_WIDE_SHARP                                                                                             \
  1 /* wide cards at rest (Continue Watching) take the open card's sharp picture (sb_bg_card), not the small one: a \
       PC's 500x281 card showed TMDB's 300 px picture stretched (widgets.c card_prep) */
#define SB_UP_BUDGET_KB \
  4096 /* a desktop GPU takes RGBA uploads at GB/s: the TV's 320 KB a frame (sized for its CPU-side texel swizzle and
          4-8x smaller ETC pictures) let only about one RGBA poster go up per frame, so rows filled slowly */
#define SB_UP_PER_FRAME 32 /* (the 3 ms a frame cap in pump_loads still holds) */
#define SB_PLAT_INSTALLER 1 /* plat_install_start / plat_install_poll: the installer downloaded and run silently */
#define SB_UPDATE_PAGE 1 /* use the release page for portable copies and uncertain installation paths */
#define SB_SETUP_PREFS 1 /* plat_setup_prefs_*: the setup's update box and Settings show the same choice */
#define SB_CRASH_TO_SYSTEM 1 /* a crash is logged, then handed to the system (Windows Error Reporting) */
#define SB_CAPS_FROM_ENV 1 /* what the display and decoders can do arrives in SB_TVCAPS (plat_pre_init sets it) */
#define SB_P2P_DISK_ONLY \
  1 /* the P2P window in the data folder as 16 MB segment files (no hole punching here, no RAM-backed /tmp) */
#define SB_REMOTE_GUIDE 0 /* the first-start tour leaves out the remote's keys (user, 2026-11-10) */
#define SB_BEST_ON_BY_DEFAULT 1 /* autoplay: no first-start guide here to switch it on, so on until switched off */
#define SB_PHONE_TYPE 0 /* no "Type on your phone" code in Search: a keyboard types (user, 2026-11-11) */
#define SB_TEXT_EDIT 1 /* a keyboard edits a typed line: caret, selection, clipboard (plat_edit_key) */
#define SB_KEYS_NEED_GAMEPAD 1 /* the drawn keys (Search, a profile or collection name, the language filter) only while a
                                  gamepad is connected: a keyboard types, as on a Mac */
const char *win_font_dir(void); /* (plat_win.c: where Windows keeps its fonts) */
#define SB_FONT_DIR win_font_dir()
#define SB_FONTS_EXACT 1
#define SB_FONT_TABLE "fonts_win.h" /* the exact list of system fonts to use, by file name */
#define SB_HAS_VOICES 1 /* Settings > Audio > Clearer voices: this player folds surround down to stereo itself */
#endif
