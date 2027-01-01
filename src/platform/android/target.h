/* What the Android package has and how it behaves. The shared code reads these instead of asking which OS it is on;
   tools/build.sh includes this file in every source file. */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_NOWPLAYING 1
#define SB_PIP_APP 1 /* a phone's Picture in Picture: a film goes on in a small window (plat_pip_*) */
#define SB_SEEK_PREVIEW 1
#define SB_SEARCH_IME 1
#define SB_SHORTCUTS 1 /* a phone's long press on the app's icon (core/shortcuts.c, plat_shortcuts) */
#define SB_KEYBOARD_KINDS 1 /* the input method is told each field's kind (plat_keyboard_field, bridge_android.c) */
#define SB_NATIVE_KEYBOARD 1 /* a TV's input method types the fields, not the drawn keyboard (a phone: form.h) */
#if defined(__aarch64__)
#define SB_PKG_KIND "_android-arm64.apk"
#elif defined(__arm__)
#define SB_PKG_KIND "_android-armv7.apk"
#elif defined(__x86_64__)
#define SB_PKG_KIND "_android-x86_64.apk"
#else
#define SB_PKG_KIND "_android-x86.apk"
#endif
#define SB_DL_SUFFIX ".so"
#define SB_HAS_USB 0
#define SB_HAS_FILES 1 /* My files (core/localfiles.c; plat_files_*) */
#define SB_HAS_CAST 1
#define SB_HAS_DTS 0
#define SB_GL_ES 1
#define SB_TV_PACER 1
#define SB_TV_IDLE 1 /* a TV's Home left alone draws every 33 ms (main.c; a phone rests its own way) */
#define SB_CACHE_MB 400
#define SB_IMG_BUDGET_MB 96
#define SB_TEX_COMPRESS 1 /* pictures kept as ETC1/ETC2 textures where the GPU takes them (ui/etc.c) */
#define SB_VTX_CLIENT_ARRAYS                                                                                           \
  1 /* vertices from memory, no buffer object: Mali's driver copied the whole buffer for every batch written into one  \
       still in use (a TCL with a Mali-G57: 16 fps scrolling, 50-60 ms a frame waiting in the draw calls, a driver    \
       thread at 60-75% of a core in memcpy; with this, 56-61 fps and about 1 ms). As webOS and Tizen. SB_VBO=1 goes   \
       back to the buffer */
#define SB_PLAT_INSTALLER 1 /* plat_install_start / plat_install_poll: the system's package installer */
#define SB_CRASH_TO_SYSTEM 1 /* a crash is logged, then handed to the system, which writes its own report */
#define SB_BEST_ON_BY_DEFAULT 1 /* the best stream is chosen automatically until switched off */
#define SB_CAPS_FROM_ENV 1 /* what the display and decoders can do arrives in SB_TVCAPS at start */
#define SB_P2P_LIB_ENV 1 /* the P2P engine is in the folder SB_LIBDIR names */
#define SB_REMOTE_GUIDE 0 /* the first-start tour leaves out the remote's keys (user, 2026-11-10) */
#define SB_ADAPTIVE_LAYOUT \
  1 /* the layout space follows the surface: 1920x1080 on a TV's 16:9 box, dp on a phone (core/form.h) */
#define SB_SCREEN_FIT 1 /* a TV box: Settings > Appearance > Screen fit, for a TV that cuts the edges off */
#define SB_WATCH_NEXT 1 /* a TV launcher's own row of films to go on with (core/watchnext.c; plat_watch_next) */
#define SB_FONT_DIR "/system/fonts"
#define SB_FONTS_EXACT 0
#define SB_FONT_SKIP_STYLES 1 /* about 250 files: weights and styles are left out, one face per script stays */
#define SB_SYSTEM_REDUCE_MOTION \
  1 /* plat_reduce_motion: the system's own "reduce motion" is the default of Appearance > Reduce motion */
#define SB_SYSTEM_TEXT_SCALE 1 /* plat_text_scale: a phone's pages grow with the system's text size (core/form.c) */
#define SB_SYSTEM_DENSITY 1 /* plat_density: the system's display size can change while the app runs (core/form.c) */
#define SB_SCREEN_READER 1 /* plat_screen_reader, plat_announce: the focused item is read out (core/a11y.c) */
#define SB_HAS_VOICES 1 /* Settings > Audio > Clearer voices: this player folds surround down to stereo itself */
#endif
