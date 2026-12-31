/* What the Apple TV package has and how it behaves: the TV screens with the Siri Remote, as on the other TVs, GL ES
   through SDL. Sideloaded (an unsigned IPA that Xcode or a sideloading tool signs for the user's own Apple ID): no
   App Store build, so an update is only announced. tvOS 15 or later. */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_APPLE_MEM_WARNING 1
#define SB_STATE_MIRROR 1 /* the sign-in and settings are also kept in the app's preferences: Caches can be emptied */
#define SB_MATCH_RATE 1 /* the TV can follow the film's frame rate (displayrate.m) */
#define SB_SEARCH_IME 1
#define SB_NATIVE_KEYBOARD 1 /* the system keyboard types every field, not the drawn one */
#define SB_UIKIT_KEYBOARD 1 /* ... through SDL's UITextField, given each field's text and kind (keyboard_uikit.m) */
#define SB_NO_SELF_QUIT 1 /* no Exit row; Menu at the top: the Home screen, the app kept (remote_tvos.m) */
#define SB_NO_SIGALTSTACK 1 /* tvOS has no sigaltstack: no spare stack for a crash report (main.c) */
#define SB_PKG_KIND "_tvos.ipa"
#define SB_DL_SUFFIX ".dylib"
#define SB_MPV 1 /* films play with mpv (core/video.h: video_has_end) */
#define SB_LIB_DIR "Frameworks/" /* the app's own libraries (core/seekpreview.c) */
#define SB_SEEK_PREVIEW 1 /* a picture of the film over the seek bar (core/seekpreview.h) */
#define SB_AUDIO_DELAY 1 /* the player's Audio list moves the sound earlier or later (mpv) */
#define SB_CUT_OFF 1 /* video_cut_off (core/video.h) */
#define SB_TEXT_LOOK 1 /* video_text_look (core/video.h): the subtitles mpv draws take the viewer's style */
#define SB_HAS_USB 0
#define SB_HAS_CAST 0
#define SB_HAS_DTS 0 /* mpv decodes DTS and TrueHD itself */
#define SB_LIVE_FROM 1 /* video_live_from (core/video.h) */
#define SB_GL_ES 1
#define SB_VIDEO_UNDER 1 /* the video is a texture put under each finished frame (video_apple.c) */
#define SB_TV_PACER 1 /* the frame loop's own pacing */
#define SB_VSYNC_DEFAULT 1 /* the display link */
#define SB_TV_IDLE 1 /* a Home left alone draws every 33 ms (main.c) */
#define SB_REMOTE_PAD 1 /* the Siri Remote's touch surface: swipes become steps of the focus (core/swipe.c) */
#define SB_ADAPTIVE_LAYOUT 0 /* the TV's 16:9 design, as on every TV */
#define SB_STATIC_CURL 1 /* libcurl linked in (tools/apple/build-deps.sh) */
#define SB_CACHE_MB 400
#define SB_IMG_BUDGET_MB 96
#define SB_UP_BUDGET_KB 4096
#define SB_UP_PER_FRAME 32
#define SB_VTX_CLIENT_ARRAYS                                                                                          \
  1 /* vertices from memory, no buffer object, as on the Mac: a batch written into the frame's buffer while earlier  \
       batches still read it cost Apple's OpenGL a copy (the Mac: 5-9 ms a frame in the draw calls, under 1 ms this   \
       way). As Android, webOS and Tizen. SB_VBO=1 goes back to the buffer */
#define SB_MANUAL_UPDATE 1 /* a sideloaded app cannot replace itself: the settings say a new version is out */
#define SB_UPDATE_BY_SIDELOAD 1 /* ... and to install it the way this one was (no app can install a package on tvOS, and
                                   AltStore and SideStore have no Apple TV app or install link) */
#define SB_CRASH_TO_SYSTEM 1 /* a crash is logged, then handed to the system */
#define SB_CAPS_FROM_ENV 1 /* what the display and decoders can do arrives in SB_TVCAPS (plat_pre_init sets it) */
#define SB_P2P_DISK_ONLY 1 /* the P2P window in the data folder as segment files */
#define SB_FONT_DIR "/System/Library/Fonts"
#define SB_FONTS_EXACT 1
#define SB_NO_SYSFONTS 1 /* its fonts are not files an app can read (ui/sysfont.c): bundled subtitle fonts only */
#define SB_NOWPLAYING 1 /* Now Playing and the system media commands (platform/apple/nowplaying.h) */
#define SB_GAMEPAD 1 /* a game controller's shoulder buttons seek (core/gamepad.c through SDL) ... */
#define SB_GAMEPAD_SYSTEM_KEYS 1 /* ... its D-pad, A, B and Start already arrive as the remote's keys */
#define SB_SYSTEM_REDUCE_MOTION 1 /* plat_reduce_motion: the system's own "reduce motion" is the default of Appearance > Reduce motion */
#define SB_SCREEN_READER 1 /* plat_screen_reader, plat_announce: the focused item is read out (core/a11y.c) */
#define SB_HAS_VOICES 1 /* Settings > Audio > Clearer voices: this player folds surround down to stereo itself */
#endif
