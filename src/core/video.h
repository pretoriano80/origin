/* Video playback behind one small interface: the TV's own media pipeline on webOS (the picture
   is drawn on the video plane under the app's transparent window), a stub on the Mac preview,
   and later the Android TV and Tizen players. The core never sees a platform call. */
#ifndef SB_VIDEO_H
#define SB_VIDEO_H
typedef enum { VID_IDLE = 0, VID_LOADING, VID_PLAYING, VID_PAUSED, VID_BUFFERING, VID_ENDED, VID_ERROR } VidState;
typedef struct {
  char lang[16], name[64], codec[16];
  int idx, forced, channels;
} VidTrack; /* codec: as the platform names it ("dts", "ac3", "eac3"...), "" unknown */
int video_init(const char *appId);
void video_load(const char *url); /* starts loading and playing */
/* how far the next loads read ahead, in seconds (0: the player's standard); only a desktop's player takes it (#44) */
void video_buffer_ahead(int secs);
#if SB_MPV
void video_has_end(int yes); /* what the next loads play is a film or an episode, not a stream that goes on */
#endif
#if SB_APPLE_MEM_WARNING
/* the system is about to end the app: this film keeps less of itself in memory. now: what is read of it goes at once
   too, at the price of a short wait (of a paused one it always goes) */
void video_memory_short(int now);
/* the app in the back with the film paused (1): its decoder, its pictures and its buffer go, since the system ends the
   largest apps first; 0: back, the picture again at its place */
void video_rest(int on);
#endif
int video_load_at(const char *url,
                  double sec); /* the same, asking to begin at sec; 0: this platform cannot ask (it begins at 0) */
double video_reported_time(void); /* the position the player last reported for this load, -1 before its first report */
int video_start_dropped(
    void); /* 1 when the platform gave up the place this load was asked to begin at and began at 0 */
/* a stream that can't seek by itself (one continuous local conversion): each seek loads "<base>?t=<seconds>" again,
   times count from that moment, the length is durSec */
void video_load_timed(const char *base, double durSec);
void video_unload(void); /* releases the decoder now */
void video_play(void);
void video_pause(void);
void video_seek(double sec);
/* No platform batching delay; exact requests frame-accurate positioning where supported. */
void video_seek_now(double sec, int exact);
double video_time(void);
double video_duration(void); /* 0 while unknown */
double video_buffered_end(void); /* seconds buffered ahead (absolute position) */
/* a live stream: the earliest place that can still be sought (video_duration is the latest). mpv keeps what it has read
   and seeks in that; elsewhere a live window's places count from its own start */
#if SB_LIVE_FROM
double video_live_from(void);
#else
static inline double video_live_from(void) {
  return 0;
}
#endif
VidState video_state(void);
/* VID_ENDED, but not at the film's end: the stream's server went away and the player had nothing more. *at: the place
   to go on from, the one a jump asked for when that is what could not be fetched. (Other platforms report an error) */
#if SB_CUT_OFF
int video_cut_off(double *at);
#else
static inline int video_cut_off(double *at) {
  (void)at;
  return 0;
}
#endif
const char *video_error(void);
int video_live(void); /* 1 once a first frame has been shown */
int video_has_media(void); /* the TV has taken the stream (its media handle exists) */
void video_set_volume(int pct, int easeMs); /* the stream's volume, 0-100, reached over easeMs */
void video_silent_start(void); /* the next load plays once the TV says volume 0 (webOS; no-op elsewhere) */
int video_silent_ready(void); /* 1 when no volume-0 request waits for the TV's answer (always 1 off webOS) */
unsigned video_load_generation(void); /* changes whenever the stream is loaded afresh, a reload after a pipeline death
                                         included (webOS; always 0 elsewhere) */
#ifndef SB_HAS_VOICES
#define SB_HAS_VOICES 0
#endif
#if SB_AUDIO_DELAY
/* the languages to hear, best first ("spa,eng", "" for the file's own choice), for the next load only: a track changed
   once the film runs is a moment of the wrong language and then of silence, as long as the server takes to answer */
void video_audio_langs(const char *csv);
/* the sound this much after the picture (before it: negative), for speakers that play late: kept for every load */
void video_set_audio_delay(int ms);
#endif
int video_set_rate(float rate); /* playback speed, 1 = normal; returns 1 when applied or queued, 0 when unavailable */
int video_rate_supported(void); /* 1 when video_set_rate works here */
int video_settling(void); /* 1 while a seek is on its way (asked, not yet done): the picture is not where it will be */
int video_width(void);
int video_height(void);
float video_frame_rate(void); /* the frame rate the platform last reported for the video loaded now (25.0, 29.97...), 0
                                 when none is loaded or it is unknown (always 0 off webOS) */
double video_fps(void); /* the picture's frame rate (23.976...), 0 while unknown */
int video_hdr(char *out, int cap); /* the HDR type the TV reports for the stream playing ("DolbyVision", "HDR10",
                                      "none"...); 0 while unknown */
int video_audio_tracks(VidTrack *out, int max);
int video_audio_current(void);
void video_select_audio(int idx);
enum { VID_TEXT_TRACKS_UNSUPPORTED = -1 };
/* Native subtitle track count, or VID_TEXT_TRACKS_UNSUPPORTED if the backend cannot publish a list. */
int video_text_tracks(VidTrack *out, int max);
#if SB_TEXT_SELECTION_ACK
int video_text_selected(int idx); /* confirmed by the backend's track list */
#endif
void video_select_text(int idx); /* -1 = off */
#if SB_TEXT_LOOK
/* the viewer's choices for a text track the player draws itself (mpv; an MP4's or an HLS stream's own): given every
   frame while one is on, sent on when they change. delay in seconds, later when positive; size and lift in percent
   (lift: of the picture's height); colours AARRGGBB, box: the one behind the letters */
typedef struct {
  double delay;
  int size, lift;
  unsigned color, box;
} VidTextLook;
void video_text_look(const VidTextLook *look);
#endif
/* where the picture goes, in layout units; it is kept inside the screen (a TV's video plane goes black
   for a rectangle that leaves it) */
void video_set_window(float x, float y, float w, float h);
/* zoom: a part of the decoded frame (pixels of video_width x video_height) shown in a rectangle of the
   screen (layout units). This is how Fill and Zoom work on a TV, never a window larger than the screen.
   0 when the platform cannot crop (then the picture stays whole) */
/* 1 when the plane can be put in part of the screen (a smaller window, or a crop to a smaller box); 0 when only the
   whole screen is safe: webOS 3/4 read a partial rectangle in the TV's own display space (1280x720 on a 2018 set,
   whatever the app's surface), one outside it shows sound over a black screen */
int video_partial_plane(void);
/* webOS 3/4: the TV answers a crop later, from another thread, and may refuse it. Where the picture goes then (the one
   whole-picture rectangle the caller would use if video_set_crop returned 0), told just before video_set_crop; without
   it the picture goes to the crop's box */
#if SB_WEBOS
void video_crop_fallback(float x, float y, float w, float h);
#else
static inline void video_crop_fallback(float x, float y, float w, float h) {
  (void)x;
  (void)y;
  (void)w;
  (void)h;
}
#endif
/* #81 (webOS): the error code (errorCode) of the failure that ended the load now, taken once (0 none, -1 a failure
   without a code, as long as it lasts; *gen its
   video_load_generation, txt its words, both read with the code); video_load_timed from start instead of 0, paused if
   asked (before the TV is told to play); video_pause_intent: the viewer's pause holds (kept across loads) */
#if SB_WEBOS
int video_take_load_error(unsigned *gen, char *txt, int cap);
void video_load_timed_at(const char *base, double durSec, double start, int paused);
int video_pause_intent(void);
int video_clock_seen(void); /* the load now has reported its position at least once */
#else
static inline int video_take_load_error(unsigned *gen, char *txt, int cap) {
  *gen = 0;
  if (cap > 0)
    txt[0] = 0;
  return 0;
}
static inline int video_pause_intent(void) {
  return 0;
}
static inline int video_clock_seen(void) {
  return 0;
}
static inline void video_load_timed_at(const char *base, double durSec, double start, int paused) {
  (void)start;
  (void)paused;
  video_load_timed(base, durSec);
}
#endif
int video_set_crop(int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh);
void video_set_surface(int w, int h); /* the drawable's size: the plane's rectangle is read in its pixels */
int video_audio_unsupported(void); /* 1 when the TV plays the picture but not this audio track */
void video_pump(void); /* delivers the platform's events; call per frame */
#if SB_BG_AUDIO
void video_sound_only(int on); /* 1: the film goes on as sound alone (the app in the back), 0: its picture again */
#endif
#if SB_PIP
/* Picture in picture: the film goes on in the system's small window over the other apps (iPhone and iPad) */
int video_pip_supported(void);
int video_pip(void); /* 1 while the film is in the window */
void video_pip_toggle(void); /* the button: into the window, or back */
void video_pip_stop(void); /* back from it */
/* each turn of the loop, the app away or not. film: one is up that may go there; byItself: it does when the app is
   left; live: it has no end and cannot be sought */
void video_pip_tick(int film, int byItself, int live);
void video_pip_sub(const char *text); /* the subtitle the app would draw now, "" none */
int video_pip_leaving(void); /* 1: the app is being left and the window may open: the film is not paused yet */
int video_pip_closed(void); /* 1 once after the user closed the window (the film is paused) */
int video_pip_failed(void); /* 1 once after the window did not open */
#endif
#if SB_VIDEO_UNDER
/* where the video is a texture rather than a plane under the window (macOS): its newest frame drawn and shown under
   what the frame holds, where that is see-through (gfx_end calls it) */
void video_frame_under(void);
#endif
#endif
