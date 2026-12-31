/* What the iOS package has and how it behaves: a phone or a tablet, the touch screens of core/form.h (SB_FORM, set in
   plat_pre_init), GL ES through SDL. Sideloaded (an unsigned IPA that AltStore, SideStore or Sideloadly sign for the
   user's own Apple ID): no App Store build and no way for an app to install itself, so an update is handed to AltStore or
   SideStore, or opened in the browser. iOS 15 or later. */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_APPLE_MEM_WARNING 1
#define SB_PKG_KIND "_ios.ipa"
#define SB_DL_SUFFIX ".dylib"
#define SB_LIB_DIR "Frameworks/" /* the app's own libraries (core/seekpreview.c) */
#define SB_SEEK_PREVIEW 1 /* a picture of the film over the seek bar (core/seekpreview.h) */
#define SB_LIVE_FROM 1 /* video_live_from (core/video.h) */
#define SB_GAMEPAD 1 /* a game controller (MFi, Xbox, PlayStation) moves the focus: core/gamepad.c through SDL */
#define SB_MPV 1 /* films play with mpv (core/video.h: video_has_end) */
#define SB_AUDIO_DELAY 1 /* the player's Audio list moves the sound earlier or later (mpv) */
#define SB_CUT_OFF 1 /* video_cut_off (core/video.h) */
#define SB_TEXT_LOOK 1 /* video_text_look (core/video.h): the subtitles mpv draws take the viewer's style */
#define SB_HAS_USB 0
#define SB_NOWPLAYING 1 /* Now Playing and the system media commands (platform/apple/nowplaying.h) */
#define SB_BG_AUDIO 1 /* Settings > Playback > Play in the background: a film's sound goes on with the app away */
#define SB_PIP 1 /* Picture in picture: a button over the film, and Settings > Playback (pip_ios.m) */
#define SB_HAS_CAST 0
#define SB_HAS_DTS 0 /* mpv decodes DTS and TrueHD itself */
#define SB_GL_ES 1
#define SB_VIDEO_UNDER 1 /* the video is a texture put under each finished frame (video_apple.c) */
#define SB_TV_PACER 1 /* the frame loop's own pacing */
#define SB_VSYNC_DEFAULT 1 /* the display link: the swap waits for the screen, which a phone never hides from the app \
                            */
#define SB_ADAPTIVE_LAYOUT 1 /* the layout follows the surface: dp on a phone (core/form.h) */
#define SB_FOLLOW_DRAWABLE 1 /* the surface is sized after the resize event: asked every frame */
#define SB_STATIC_CURL 1 /* libcurl linked in (tools/apple/build-deps.sh) */
#define SB_CACHE_MB 200
#define SB_IMG_BUDGET_MB 64
#define SB_UP_BUDGET_KB 4096
#define SB_UP_PER_FRAME 32
#define SB_VTX_CLIENT_ARRAYS                                                                                          \
  1 /* vertices from memory, no buffer object, as on the Mac: a batch written into the frame's buffer while earlier  \
       batches still read it cost Apple's OpenGL a copy (the Mac: 5-9 ms a frame in the draw calls, under 1 ms this   \
       way). As Android, webOS and Tizen. SB_VBO=1 goes back to the buffer */
#define SB_MANUAL_UPDATE 1 /* a sideloaded app cannot replace itself */
#define SB_UPDATE_HANDOFF 1 /* the update is handed to AltStore or SideStore (plat_update_handoff) ... */
#define SB_UPDATE_IN_BROWSER 1 /* ... and when neither is there, the new IPA opens in the browser */
#define SB_CRASH_TO_SYSTEM 1 /* a crash is logged, then handed to the system */
#define SB_CAPS_FROM_ENV 1 /* what the display and decoders can do arrives in SB_TVCAPS (plat_pre_init sets it) */
#define SB_P2P_DISK_ONLY 1 /* the P2P window in the data folder as segment files */
#define SB_REMOTE_GUIDE 0 /* no remote: the first-start tour leaves out its keys */
#define SB_PHONE_TYPE 0 /* no "Type on your phone" code in Search: the phone's own keyboard types */
#define SB_UIKIT_KEYBOARD 1 /* SDL's UITextField is given each field's text and kind (keyboard_uikit.m) */
#define SB_SHORTCUTS 1 /* the long press on the app's icon (core/shortcuts.c, shortcuts_ios.m) */
#define SB_ROUTE_PICKER 1 /* AirPlay: the system's route button in the film's top row (plat_route_picker) */
#define SB_NO_SELF_QUIT 1 /* the app never ends itself: Back at Home (a keyboard, a gamepad) does nothing */
#define SB_FONTS_CORETEXT 1 /* the fallback fonts' files are asked of CoreText (fonts_ios.c), not looked up by name */
#define SB_NO_SYSFONTS 1 /* its fonts are not files an app can read (ui/sysfont.c): bundled subtitle fonts only */
#define SB_SYSTEM_REDUCE_MOTION 1 /* plat_reduce_motion: the system's own "reduce motion" is the default of Appearance > Reduce motion */
#define SB_SYSTEM_TEXT_SCALE 1 /* plat_text_scale: a phone's pages grow with the system's text size (core/form.c) */
#define SB_SCREEN_READER 1 /* plat_screen_reader, plat_announce: the focused item is read out (core/a11y.c) */
#define SB_HAS_VOICES 1 /* Settings > Audio > Clearer voices: this player folds surround down to stereo itself */
#endif
