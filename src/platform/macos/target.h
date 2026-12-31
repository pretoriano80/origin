/* What the macOS package has and how it behaves. The shared code reads these instead of asking which OS it is on;
   tools/build.sh includes this file in every source file. Apple Silicon or Intel, macOS 11 or later. */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_GAMEPAD 1
#if defined(__x86_64__)
#define SB_PKG_KIND "_macos-intel.dmg" /* Intel Macs (packaging/macos/pack.sh with MAC_ARCH=x86_64) */
#else
#define SB_PKG_KIND "_macos-arm64.dmg"
#endif
#define SB_DL_SUFFIX ".dylib"
#define SB_MPV 1 /* films play with mpv (core/video.h: video_has_end) */
#define SB_LIB_DIR "../Frameworks/" /* the app's own libraries (core/seekpreview.c) */
#define SB_SEEK_PREVIEW 1 /* a picture of the film over the seek bar (core/seekpreview.h) */
#define SB_AUDIO_DELAY 1 /* the player's Audio list moves the sound earlier or later (mpv) */
#define SB_CUT_OFF 1 /* video_cut_off (core/video.h) */
#define SB_TEXT_LOOK 1 /* video_text_look (core/video.h): the subtitles mpv draws take the viewer's style */
#define SB_HAS_USB 0
#define SB_NOWPLAYING 1 /* Now Playing and the system media commands (platform/apple/nowplaying.h) */
#define SB_DISCORD 1 /* what plays, as a Discord status when switched on (core/discord.h) */
#define SB_HAS_CAST 0 /* the receiver would listen on every network at start: macOS asks for network access first */
#define SB_HAS_DTS 0 /* mpv decodes DTS and TrueHD itself */
#define SB_LIVE_FROM 1 /* video_live_from (core/video.h) */
#define SB_VIDEO_UNDER                                                                       \
  1 /* the video is a texture put under each finished frame, showing where it is see-through \
       (video_macos.c) */
#define SB_TV_PACER 1 /* the frame loop's own pacing */
#define SB_VSYNC_DEFAULT                                                                        \
  0 /* never the driver's: a swap that waits for the screen blocks for ever while the window is \
       hidden from it (another Space, covered, a hidden test window) */
#define SB_POINTER 1 /* a mouse or trackpad: rows hold still under it (board.c) */
#define SB_MAC_MENU 1 /* the menu bar and the right button are a Mac's own (platform/macos/mac_ui.m) */
#define SB_WINDOWED 1 /* a desktop window: resized, fullscreen, minimised; a mouse and a keyboard */
#define SB_WHEEL_SYSTEM_DIRECTION                                                                                      \
  1 /* the trackpad and the wheel go the way System Settings > Trackpad > Natural scrolling says (SDL's flag for it is \
       not undone) */
#define SB_PRECISE_POINTER_NAV 1 /* the pointer and the wheel work where they are, not on the app's own focus */
#define SB_ADAPTIVE_LAYOUT 1 /* use the entire window without stretching the 16:9 design */
#define SB_STATIC_CURL 1 /* the system's libcurl, linked */
#define SB_CACHE_MB 400
#define SB_IMG_BUDGET_MB 192
#define SB_IMG_HIQ 1 /* sharper picture sources: a Mac's screen is bigger and finer than a TV's share of it */
#define SB_UP_BUDGET_KB                                                                                               \
  4096 /* a desktop GPU takes RGBA uploads at GB/s: the TV's 320 KB a frame (sized for its CPU-side texel swizzle and \
          4-8x smaller ETC pictures) let only about one RGBA poster go up per frame, so rows filled slowly */
#define SB_VTX_CLIENT_ARRAYS                                                                                          \
  1 /* vertices from memory, no buffer object: each batch written into the frame's buffer while the frame's earlier   \
       batches still read it cost the Mac's OpenGL a copy (an M-series Mac, Home: 5-9 ms of the frame in the draw     \
       calls, under 1 ms this way). As Android, webOS and Tizen. SB_VBO=1 goes back to the buffer */
#define SB_UP_PER_FRAME 32 /* (the 3 ms a frame cap in pump_loads still holds) */
#define SB_PLAT_INSTALLER 1 /* plat_install_start / plat_install_poll (platform/macos/update_macos.c): the app downloads the DMG,
                               checks its SHA-256 and swaps the new Origin.app in for itself, then opens it */
#define SB_UPDATE_IN_BROWSER 1 /* where it cannot (not in a writable folder, run from a disk image): the DMG opens in the browser */
#define SB_CRASH_TO_SYSTEM 1 /* a crash is logged, then handed to the system (its crash reporter) */
#define SB_CAPS_FROM_ENV 1 /* what the display and decoders can do arrives in SB_TVCAPS (plat_pre_init sets it) */
#define SB_P2P_DISK_ONLY 1 /* the P2P window in the data folder as segment files (no RAM-backed /tmp) */
#define SB_MAC_UI 1 /* the player's controls in the Mac's own way (a glass panel, tooltips), not the TV's */
#define SB_TEXT_EDIT 1 /* a keyboard edits a typed line: caret, selection, clipboard (plat_edit_key) */
#define SB_KEYS_NEED_GAMEPAD 1 /* Search: the on-screen keys only while a gamepad is connected (a keyboard and pointer type here) */
#define SB_REMOTE_GUIDE 0 /* the first-start tour leaves out the remote's keys, as on Windows */
#define SB_BEST_ON_BY_DEFAULT 1 /* autoplay: no first-start guide here to switch it on, so on until switched off */
#define SB_PHONE_TYPE 0 /* no "Type on your phone" code in Search: a keyboard types */
#define SB_FONT_DIR "/System/Library/Fonts"
#define SB_FONTS_EXACT 1
#define SB_SYSTEM_REDUCE_MOTION 1 /* plat_reduce_motion: the system's own "reduce motion" is the default of Appearance > Reduce motion */
#define SB_SCREEN_READER 1 /* plat_screen_reader, plat_announce: the focused item is read out (core/a11y.c) */
#define SB_HAS_VOICES 1 /* Settings > Audio > Clearer voices: this player folds surround down to stereo itself */
#endif
