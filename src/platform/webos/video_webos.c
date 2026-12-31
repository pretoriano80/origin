/* webOS: the TV's own media pipeline (com.webos.media over luna-service2), the picture on the
   video plane under the app's transparent window. The libraries are opened at run time, so the
   binary has no hard dependency on them and the same build runs on every webOS version:
   webOS 3/4 bind the plane through libAcbAPI, webOS 5+ through SDL's exported window.

   What the pipeline needs, measured on the TVs (not in any public document):
   - load with windowId "window_id_dummy" on the ACB path (an empty id allocates a pipeline that never
     fetches), then notifyForeground, subscribe, and a plain play once the load answers;
   - the ACB told about each new media in steps from its own thread with pauses (every AcbAPI call is
     answered over the bus; sent back to back the video data arrives before the registration and the
     plane stays black with sound), with connectDass and setMediaVideoData (its JSON must carry the
     mediaId as "context" and the stream's real size/rate from videoInfo);
   - AcbAPI_initialize needs a real callback: the first ACB event jumps to it;
   - the plane's rectangle must stay inside the screen (a larger one blanks it): zoom is a source crop;
   - the rectangle is read in the drawable's pixels, not in 1920x1080 units; on the ACB path in the TV's display mode
     instead, 1280x720 on some webOS 4.4 sets with a 1920x1080 drawable (a crop to 0,0 1920x809 played sound over
     black there) and 1920x1080 on others (planespace.h); the background trailer takes the whole screen on that path;
   - "com.webos.pipeline.<id> is not running" (seen about a minute after some seeks) means the
     pipeline died: the same source is loaded again at the same moment with the same tracks;
   - errorCode 200 is "Audio Codec Not Supported": the picture goes on;
   - the TV's screen saver does not count the GL-composed video as video: its request is answered
     "no" while a film plays. */
#include "videodata.h"
#include "core/hproxy.h"
#include "core/debuglog.h"
#include "core/video.h"
#include "core/logurl.h"
#include "platform/plat.h"
#include "loadjson.h"
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "planespace.h"

#ifndef SB_APP_ID
#define SB_APP_ID "io.github.betterstremio.origin"
#endif

typedef struct LSHandle LSHandle;
typedef struct LSMessage LSMessage;
typedef struct {
  void *pad0;
  int error_code;
  char *message;
  const char *file;
  int line;
  const char *func;
  char pad[64];
} LSErrorX;
typedef bool (*LSFilterFunc)(LSHandle *sh, LSMessage *reply, void *ctx);
static bool (*lsRegister)(const char *, LSHandle **, void *);
static bool (*lsAttach)(LSHandle *, void *, void *);
static bool (*lsCall)(LSHandle *, const char *, const char *, LSFilterFunc, void *, unsigned long *, void *);
static bool (*lsErrInit)(void *);
static void (*lsErrFree)(void *);
static const char *(*lsPayload)(LSMessage *);
static void *(*gLoopNew)(void *, int);
static void (*gLoopRun)(void *);
static long (*acbCreate)(void);
static bool (*acbInit)(long, int, const char *, void *);
static bool (*acbSink)(long, int);
static bool (*acbMedia)(long, const char *);
static int (*acbState)(long, int, int, long *);
static int (*acbWindow)(long, long, long, long, long, int, long *);
static int (*acbCustomWindow)(long, long, long, long, long, long, long, long, long, int, long *);
static int (*acbConnect)(long, int, long *);
static int (*acbVideoData)(long, const char *, long *);
static int (*acbAudioData)(long, const char *, long *);
static const char *(*sdlExpCreate)(int);
static SDL_bool (*sdlExpSet)(const char *, SDL_Rect *, SDL_Rect *);
static SDL_bool (*sdlExpCrop)(const char *, SDL_Rect *, SDL_Rect *, SDL_Rect *);

static LSHandle *bus;
static void *loop;
static long acb;
static char expWin[64];
static int ready;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic unsigned session; /* (read without the lock by the main thread and the callbacks) */
/* shared with the glib thread (under mu) */
static struct {
  char mediaId[64];
  VidState st;
  int live, loaded, ended, error, playing, pausedByUs, audioUnsup;
  int loadErr; /* #81: the first failure's errorCode in this session, until video_take_load_error */
  int clockSeen; /* #81: a position report came for this session (kept when buffering clears lastCT) */
  char err[160];
  double pos, dur, bufEnd, fps;
  int w, h, rate;
  long bits;
  char hdr[24], scan[24];
  FilmColour colour; /* an HDR10 film's own values, for the ACB path (videodata.h) */
  VidTrack aud[64];
  int naud;
  VidTrack txt[24];
  int ntxt;
  int curAud, curTxt;
  int bindWanted, died;
  int muteGate, muteOk, silentInFlight, silentFailed, muteTries;
  Uint32 silentSince;
  /* for the log: the TV's player running out of film (its bufferingStart / bufferingEnd), this load */
  int nStall, nInitial; /* after the picture ran / before it */
  Uint32 loadT0, bufT0, bufEndAt; /* the load; this buffering's start; the last one's end (SDL ticks) */
  int bufInitial, bufSeek; /* this buffering is the load's first wait / follows a seek (not a stall) */
  double stallS, initialS, playS; /* seconds buffering after the picture ran / before it; playing between them */
} S;
static int silentNext; /* the next load plays only once its volume 0 is confirmed (under mu) */
static char url[8192];
static int pauseWanted;
static struct {
  int on;
  char base[4096];
  double off, dur;
} timed; /* video_load_timed: seeks are loads, times offset */
/* the requested plane, in layout units; the crop pair (-1 = none) */
static int winX, winY, winW = 1920, winH = 1080;
static int cropSX = -1, cropSY, cropSW, cropSH, cropDX, cropDY, cropDW, cropDH;
static int fbX, fbY, fbW, fbH, fbOn; /* video_crop_fallback: for the next video_set_crop only */
static volatile int noCrop;
static int surfW = 1920, surfH = 1080;
/* the main thread's own (seek debounce, recovery) */
static int seekWait;
static Uint32 seekWaitAt; /* a seek sent, its seekDone not yet seen */
static double seekTarget = -1;
static Uint32 seekAt, seekSentAt;
static int seekSent;
static int seekRefusedTries;
static Uint32 seekRetryAt;
static struct {
  int on;
  double at;
  int aud, txt;
} resume;
static double loadStart; /* video_load_at: where the next load is asked to begin */

static void log_payload(const char *what, const char *p) {
  p = log_player_message(p);
  if (!p)
    return;
  size_t n = strlen(p);
  while (n && (p[n - 1] == '\n' || p[n - 1] == ' '))
    n--;
  SB_DEBUG_LOG("[video] %s %.*s\n", what, (int)(n > 600 ? 600 : n), p);
}
static bool log_reply(LSHandle *h, LSMessage *m, void *u) {
  (void)h;
  (void)u;
  log_payload("reply", lsPayload(m));
  return true;
}
static int call_uri(const char *uri, const char *payload, LSFilterFunc cb, void *ctx) {
  if (!bus)
    return 0;
  char err[256];
  memset(err, 0, sizeof err);
  if (lsErrInit)
    lsErrInit(err);
  unsigned long tok = 0;
  int ok = lsCall(bus, uri, payload, cb ? cb : log_reply, ctx, &tok, err);
  if (!ok)
    fprintf(stderr, "[video] %s failed: %s\n", uri, ((LSErrorX *)err)->message ? log_player_message(((LSErrorX *)err)->message) : "?");
  if (lsErrFree)
    lsErrFree(err);
  return ok;
}
static int call(const char *method, const char *payload, LSFilterFunc cb, void *ctx) {
  char uri[128];
  snprintf(uri, sizeof uri, "luna://com.webos.media/%s", method);
  return call_uri(uri, payload, cb, ctx);
}
static double num_in(const char *p, const char *end, const char *key) { /* the same, only inside [p, end] */
  size_t n = strlen(key);
  const char *q = p;
  while ((q = strstr(q, key)) && q <= end) {
    const char *v = q + n;
    while (*v == ' ')
      v++;
    if ((*v >= '0' && *v <= '9') || *v == '-' || *v == '.')
      return atof(v);
    q += n;
  }
  return -1;
}
static void str_in(const char *p, const char *end, const char *key, char *out, size_t cap) {
  out[0] = 0;
  const char *q = strstr(p, key);
  if (!q || (end && q > end))
    return;
  q += strlen(key);
  size_t i = 0;
  while (*q && *q != '"' && i + 1 < cap)
    out[i++] = *q++;
  out[i] = 0;
}
static const char *obj_end(const char *o) {
  int d = 0, inStr = 0;
  for (; *o; o++) {
    if (inStr) {
      if (*o == '\\' && o[1])
        o++;
      else if (*o == '"')
        inStr = 0;
      continue;
    }
    if (*o == '"')
      inStr = 1;
    else if (*o == '{')
      d++;
    else if (*o == '}') {
      if (--d == 0)
        return o;
    }
  }
  return NULL;
}
static SDL_Rect to_surface(int x, int y, int w, int h) {
  SDL_Rect r = { x * surfW / 1920, y * surfH / 1080, w * surfW / 1920, h * surfH / 1080 };
  return r;
}
/* the ACB path (webOS 3/4) reads a partial rectangle in the TV's own video space, not in the drawable's pixels
   (planespace.h): asked of the TV when the first one is needed. A full-screen one is flagged as such and is not
   affected. SB_PLANE=WxH overrides (development) */
static SDL_Rect to_plane(int x, int y, int w, int h) {
  static PlaneSpace p;
  if (!p.w) {
    SDL_DisplayMode m = { 0 };
    if (SDL_GetDesktopDisplayMode(0, &m))
      m.w = m.h = 0;
    p = webos_plane_space(getenv("SB_PLANE"), m.w, m.h);
    SB_DEBUG_LOG("[video] partial rectangles in a %dx%d video space (display mode %dx%d)\n", p.w, p.h, m.w, m.h);
  }
  SDL_Rect r = { x * p.w / 1920, y * p.h / 1080, w * p.w / 1920, h * p.h / 1080 };
  return r;
}
static int screensaverHeld(void) {
  return S.mediaId[0] && S.playing && !S.pausedByUs && !S.ended && !S.error;
}

/* ---- the video plane on webOS 3/4 ---- */
static void acb_callback(long h, long task, long event, long appState, long playState, int reply) {
  (void)h;
  (void)task;
  SB_DEBUG_LOG("[video] acb event=%ld app=%ld play=%ld reply=%d\n", event, appState, playState, reply);
}
static void video_data_json(char *vd, size_t n, const char *mid) {
  int w, h, rate;
  long bits;
  char hdr[24], scan[24];
  FilmColour colour;
  pthread_mutex_lock(&mu);
  w = S.w ? S.w : 1920;
  h = S.h ? S.h : 1080;
  rate = S.rate ? S.rate : 24;
  bits = S.bits;
  snprintf(hdr, sizeof hdr, "%s", S.hdr[0] ? S.hdr : "none");
  snprintf(scan, sizeof scan, "%s", S.scan);
  colour = S.colour;
  pthread_mutex_unlock(&mu);
  int own = video_data_write(vd, n, mid, w, h, rate, bits, hdr, strstr(scan, "inter") != NULL, &colour);
  if (strcasecmp(hdr, "none"))
    fprintf(stderr, "[video] bind as %s, %s\n", hdr, own ? "with the film's own HDR10 values" : "no HDR10 values");
}
static void sleep_ms(int ms) {
  struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
  nanosleep(&t, NULL);
}
/* One worker thread does everything the TV's ACB (webOS 3/4) is asked, in the order it was asked: the play state
   (AcbAPI_setState: 2 playing, 3 paused), the bind of the plane, the window or crop, the unload of the film and
   the load of the next. The calls are answered over the bus and can take a while, so the UI thread only queues
   a job (never waits for the TV), and a state, window, bind or unload can never overlap another.
   The play state matters to the TV's screen saver (com.webos.app.screensaver, checkPIGState): over an app whose
   video "plays" in a window it only masks what lies round the window and leaves it open, so a paused frame stood
   still on an OLED. Told "paused", it covers the whole screen. What is sent is the state as it is when the job
   runs (S.pausedByUs), so a burst of presses is told once. The state is only sent for a bound film: the bind
   ends with this same call and reads the flag then, so a pause or play asked while it runs is not lost.
   Every job carries the session it was asked in and is dropped if that session has ended, and the unload of a
   film is queued behind whatever was asked for it, so the TV is never told about a film already unloaded */
typedef struct {
  int wx, wy, ww, wh, crop, sx, sy, sw, sh, dx, dy, dw, dh;
} PlaneRect;
typedef enum { ACB_BIND, ACB_WINDOW, ACB_STATE, ACB_UNLOAD, ACB_LOAD } AcbKind;
typedef struct AcbJob {
  struct AcbJob *next;
  AcbKind kind;
  unsigned sess;
  PlaneRect plane;
  char mid[64];
  char *payload;
} AcbJob;
static bool on_load(LSHandle *h, LSMessage *m, void *ctx);
static PlaneRect plane_rect(void) { /* the UI thread's rectangle, copied when the job is queued */
  PlaneRect p = { winX,   winY,   winW,   winH,   cropSX >= 0 && acbCustomWindow && !noCrop,
                  cropSX, cropSY, cropSW, cropSH, cropDX,
                  cropDY, cropDW, cropDH };
  return p;
}
static unsigned acbBound; /* the session whose film is bound; the worker's own: a bind starting makes it stale */
/* Returns what acbState returned, or -1 when nothing was sent */
static int acb_tell_state(unsigned sess, int binding) {
  long task = 0;
  int paused, ok, r = -1;
  pthread_mutex_lock(&mu);
  ok = acb && acbState && session == sess && S.mediaId[0] && (binding || acbBound == sess);
  paused = S.pausedByUs;
  pthread_mutex_unlock(&mu);
  if (ok) {
    r = acbState(acb, 1, paused ? 3 : 2, &task);
    if (binding)
      acbBound = sess;
    else
      SB_DEBUG_LOG("[video] the TV told: the film %s (%d)\n", paused ? "is paused" : "plays", r);
  }
  return r;
}
static void acb_wait(unsigned sess, int ms) { /* the bind's pauses, cut short when its session ends */
  while (ms > 0 && session == sess) {
    int s = ms < 25 ? ms : 25;
    sleep_ms(s);
    ms -= s;
  }
}
static void crop_refused(unsigned sess) {
  pthread_mutex_lock(&mu);
  if (session == sess)
    noCrop = 1;
  pthread_mutex_unlock(&mu);
}
static void bind_plane(unsigned mine, const PlaneRect *p) {
  char mid[64];
  pthread_mutex_lock(&mu);
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  pthread_mutex_unlock(&mu);
  long task = 0;
#define ALIVE() (session == mine && acb)
  SB_DEBUG_LOG("[video] bind %s\n", mid);
  if (!ALIVE())
    return;
  SB_DEBUG_LOG("[video] bind mediaId=%d\n", acbMedia(acb, mid));
  acb_wait(mine, 200);
  if (!ALIVE())
    return;
  SB_DEBUG_LOG("[video] bind loaded=%d\n", acbState(acb, 1, 1, &task));
  acb_wait(mine, 200);
  if (!ALIVE())
    return;
  SB_DEBUG_LOG("[video] bind connect=%d\n", acbConnect(acb, 0, &task));
  acb_wait(mine, 200);
  if (!ALIVE())
    return;
  {
    char vd[2048];
    video_data_json(vd, sizeof vd, mid);
    SB_DEBUG_LOG("[video] bind videoData=%d\n", acbVideoData(acb, vd, &task));
    if (acbAudioData) {
      char ad[160];
      snprintf(ad, sizeof ad, "{\"context\":\"%s\",\"audio\":{\"immersive\":\"none\"}}", mid);
      SB_DEBUG_LOG("[video] bind audioData=%d\n", acbAudioData(acb, ad, &task));
    }
  }
  acb_wait(mine, 300);
  if (!ALIVE())
    return;
  int cropped = 0;
  if (p->crop) {
    SDL_Rect d = to_plane(p->dx, p->dy, p->dw, p->dh);
    int r = acbCustomWindow(acb, p->sx, p->sy, p->sw, p->sh, d.x, d.y, d.w, d.h,
                            p->dx == 0 && p->dy == 0 && p->dw == 1920 && p->dh == 1080, &task);
    SB_DEBUG_LOG("[video] bind crop=%d\n", r);
    cropped = r;
    if (!r)
      crop_refused(mine);
  }
  if (!cropped) {
    SDL_Rect d = to_plane(p->wx, p->wy, p->ww, p->wh);
    SB_DEBUG_LOG("[video] bind window=%d\n",
            acbWindow(acb, d.x, d.y, d.w, d.h, p->wx == 0 && p->wy == 0 && p->ww == 1920 && p->wh == 1080, &task));
  }
  if (!ALIVE())
    return;
  SB_DEBUG_LOG("[video] bind playing=%d\n", acb_tell_state(mine, 1));
#undef ALIVE
}
static void acb_apply_window(unsigned sess, const PlaneRect *p) {
  long task = 0;
  if (p->crop && !noCrop) {
    SDL_Rect d = to_plane(p->dx, p->dy, p->dw, p->dh);
    int r = acbCustomWindow(acb, p->sx, p->sy, p->sw, p->sh, d.x, d.y, d.w, d.h,
                            p->dx == 0 && p->dy == 0 && p->dw == 1920 && p->dh == 1080, &task);
    SB_DEBUG_LOG("[video] plane crop %d,%d %dx%d -> %d,%d %dx%d: %d\n", p->sx, p->sy, p->sw, p->sh, d.x, d.y, d.w,
            d.h, r);
    if (r)
      return;
    crop_refused(sess);
  }
  SDL_Rect d = to_plane(p->wx, p->wy, p->ww, p->wh);
  int r = acbWindow(acb, d.x, d.y, d.w, d.h, p->wx == 0 && p->wy == 0 && p->ww == 1920 && p->wh == 1080, &task);
  SB_DEBUG_LOG("[video] plane window %d,%d %dx%d: %d\n", d.x, d.y, d.w, d.h, r);
}
static void unload_media(const char *mid) {
  if (!mid[0])
    return;
  char b[128];
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\"}", mid);
  call("unload", b, NULL, NULL);
}
static void load_failed(unsigned sess, const char *why) {
  pthread_mutex_lock(&mu);
  if (session == sess) {
    S.st = VID_ERROR;
    S.error = 1;
    snprintf(S.err, sizeof S.err, "%s", why);
  }
  pthread_mutex_unlock(&mu);
}
static void acb_run(const AcbJob *j) {
  switch (j->kind) {
  case ACB_BIND:
    acbBound = 0;
    if (session == j->sess)
      bind_plane(j->sess, &j->plane);
    break;
  case ACB_WINDOW:
    if (session == j->sess && acb)
      acb_apply_window(j->sess, &j->plane);
    break;
  case ACB_STATE:
    acb_tell_state(j->sess, 0);
    break;
  case ACB_UNLOAD:
    unload_media(j->mid);
    break;
  case ACB_LOAD:
    if (session == j->sess && !call("load", j->payload, on_load, (void *)(uintptr_t)j->sess))
      load_failed(j->sess, "no media service");
    break;
  }
}
static pthread_mutex_t acbQMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t acbQCv = PTHREAD_COND_INITIALIZER;
static AcbJob *acbHead, *acbTail;
static int acbStarted;
static void acb_job_free(AcbJob *j) {
  if (j) {
    free(j->payload);
    free(j);
  }
}
static void *acb_worker(void *u) {
  (void)u;
  for (;;) {
    pthread_mutex_lock(&acbQMu);
    while (!acbHead)
      pthread_cond_wait(&acbQCv, &acbQMu);
    AcbJob *j = acbHead;
    acbHead = j->next;
    if (!acbHead)
      acbTail = NULL;
    pthread_mutex_unlock(&acbQMu);
    acb_run(j);
    acb_job_free(j);
  }
  return NULL;
}
/* 1: queued (the job is the queue's now), 0: not, and the caller still owns it. A state not yet sent covers a new one
   (it reads the flag when it runs); a window not yet sent takes the new rectangle, and so does a bind not yet started,
   which also covers a new bind of its session */
static int acb_enqueue(AcbJob *j) {
  pthread_mutex_lock(&acbQMu);
  if (!acbStarted) {
    pthread_t th;
    if (pthread_create(&th, NULL, acb_worker, NULL)) {
      pthread_mutex_unlock(&acbQMu);
      return 0;
    }
    pthread_detach(th);
    acbStarted = 1;
  }
  int merged = 0;
  for (AcbJob *q = acbHead; q && (j->kind == ACB_STATE || j->kind == ACB_WINDOW || j->kind == ACB_BIND); q = q->next) {
    if (q->sess != j->sess)
      continue;
    if (j->kind == ACB_STATE && q->kind == ACB_STATE)
      merged = 1;
    if (j->kind == ACB_BIND && q->kind == ACB_BIND) {
      q->plane = j->plane;
      merged = 1;
    }
    if (j->kind == ACB_WINDOW && (q->kind == ACB_WINDOW || q->kind == ACB_BIND)) {
      q->plane = j->plane;
      merged |= q->kind == ACB_WINDOW;
    }
  }
  if (merged)
    acb_job_free(j);
  else {
    j->next = NULL;
    if (acbTail)
      acbTail->next = j;
    else
      acbHead = j;
    acbTail = j;
    pthread_cond_signal(&acbQCv);
  }
  pthread_mutex_unlock(&acbQMu);
  return 1;
}
static void acb_queue(AcbKind kind, unsigned sess) {
  AcbJob *j = calloc(1, sizeof *j);
  if (!j)
    return;
  j->kind = kind;
  j->sess = sess;
  j->plane = plane_rect();
  if (!acb_enqueue(j))
    acb_job_free(j);
}
static void acb_queue_state(unsigned sess) {
  if (acb && acbState)
    acb_queue(ACB_STATE, sess);
}
/* the film goes out behind the calls already asked for it, and the next load behind it (the TV's decoder is free
   by then); with no ACB there is nothing to wait for */
static void media_unload(const char *mid) {
  AcbJob *j = acb ? calloc(1, sizeof *j) : NULL;
  if (j) {
    j->kind = ACB_UNLOAD;
    snprintf(j->mid, sizeof j->mid, "%s", mid);
    if (acb_enqueue(j))
      return;
    acb_job_free(j);
  }
  unload_media(mid);
}
static void media_load(const char *payload, unsigned sess) {
  AcbJob *j = acb ? calloc(1, sizeof *j) : NULL;
  if (j) {
    j->kind = ACB_LOAD;
    j->sess = sess;
    j->payload = strdup(payload);
    if (j->payload && acb_enqueue(j))
      return;
    acb_job_free(j);
  }
  if (!call("load", payload, on_load, (void *)(uintptr_t)sess))
    load_failed(sess, "no media service");
}
static void apply_plane(void) { /* the window or the crop, now (after the bind, or on the "playing" event) */
  if (expWin[0]) {
    SDL_Rect org = { 0, 0, S.w > 0 ? S.w : 1920, S.h > 0 ? S.h : 1080 };
    if (cropSX >= 0 && sdlExpCrop) {
      SDL_Rect src = { cropSX, cropSY, cropSW, cropSH }, dst = to_surface(cropDX, cropDY, cropDW, cropDH);
      if (sdlExpCrop(expWin, &org, &src, &dst))
        return;
      noCrop = 1;
      cropSX = -1;
    }
    SDL_Rect dst = to_surface(winX, winY, winW, winH);
    if (sdlExpSet)
      sdlExpSet(expWin, &org,
                &dst); /* the whole frame as the source, never NULL (some TVs drop the Wayland connection) */
    return;
  }
  if (!acb)
    return;
  pthread_mutex_lock(&mu);
  int have = S.mediaId[0] != 0;
  unsigned sess = session;
  pthread_mutex_unlock(&mu);
  if (have)
    acb_queue(ACB_WINDOW, sess);
}

/* ---- the pipeline's events ---- */
static void parse_tracks(const char *p) {
  S.naud = 0;
  S.ntxt = 0;
  const char *a = strstr(p, "\"audioTrackInfo\"");
  if (a) {
    const char *o = strchr(a, '[');
    while (o && *o && S.naud < (int)(sizeof S.aud / sizeof S.aud[0])) {
      o++;
      while (*o == ' ' || *o == ',' || *o == '\n')
        o++;
      if (*o != '{')
        break;
      const char *e = obj_end(o);
      if (!e)
        break;
      VidTrack *t = &S.aud[S.naud];
      memset(t, 0, sizeof *t);
      str_in(o, e, "\"language\":\"", t->lang, sizeof t->lang);
      if (!strcmp(t->lang, "(null)"))
        t->lang[0] = 0;
      char codec[16];
      str_in(o, e, "\"codec\":\"", codec, sizeof codec);
      char imm[16];
      str_in(o, e, "\"immersive\":\"", imm, sizeof imm);
      double ch = num_in(o, e, "\"channels\":");
      snprintf(t->name, sizeof t->name, "%s%s%s", codec,
               ch == 6   ? " 5.1"
               : ch == 8 ? " 7.1"
               : ch == 2 ? " 2.0"
                         : "",
               strcasecmp(imm, "ATMOS") ? "" : " Atmos");
      snprintf(t->codec, sizeof t->codec, "%s", codec);
      t->channels = ch > 0 ? (int)ch : 0;
      t->idx = S.naud;
      S.naud++;
      o = e;
    }
  }
  const char *s = strstr(p, "\"subtitleTrackInfo\"");
  if (s) {
    const char *o = strchr(s, '[');
    while (o && *o && S.ntxt < 24) {
      o++;
      while (*o == ' ' || *o == ',' || *o == '\n')
        o++;
      if (*o != '{')
        break;
      const char *e = obj_end(o);
      if (!e)
        break;
      VidTrack *t = &S.txt[S.ntxt];
      memset(t, 0, sizeof *t);
      str_in(o, e, "\"language\":\"", t->lang, sizeof t->lang);
      if (!strcmp(t->lang, "(null)"))
        t->lang[0] = 0; /* this pipeline never names them: the file's own tracks do (mkvsubs) */
      double tn = num_in(o, e, "\"trackNum\":");
      t->idx = tn >= 0 ? (int)tn : S.ntxt;
      S.ntxt++;
      o = e;
    }
  }
  SB_DEBUG_LOG("[video] tracks: audio %d, subtitles %d\n", S.naud, S.ntxt);
}
static double posAt; /* (s, SDL clock) when S.pos was last set; under mu */
/* the position stands still from a seek or a buffering start until the picture runs again: the TV's own time has moved
   on since (reported twice, differently), with nothing pending and no buffering; under mu */
static int hold;
static double lastCT = -1, holdAt;
static void hold_on(void) {
  hold = 1;
  lastCT = -1;
  holdAt = SDL_GetTicks() / 1000.0;
}
static double pos_now(void);
static volatile int urlConv; /* the load's address is the local converter's (set by start_load) */
/* The TV's player ran out of film (a stall, or the first wait of a load): when, how far it had buffered, how long it
   lasted, and, for a film from the local converter, what the converter was doing. The events carry no reason of their
   own (their whole text is logged above). Under mu. Each is logged for the first 12 and then one in ten (a long one
   always), and the load's totals at its end say the rest (stop_session) */
static int stall_logged(int n) {
  return n <= 12 || n % 10 == 0;
}
static void buffering_log_start(void) {
  int seek = S.live && seekWait && SDL_GetTicks() - seekWaitAt < 8000, initial = !S.live || seek;
  S.bufInitial = initial;
  S.bufSeek = seek;
  int n = initial ? ++S.nInitial : ++S.nStall;
  Uint32 now = SDL_GetTicks();
  S.bufT0 = now;
  if (!initial && S.bufEndAt == 0)
    S.bufEndAt = S.loadT0;
  if (!stall_logged(n))
    return;
  char ahead[64] = "", conv[520] = "";
  if (S.bufEnd > 0)
    snprintf(ahead, sizeof ahead, ", the TV holds film to %.1f s (%.1f s ahead)", S.bufEnd, S.bufEnd - pos_now());
  else
    snprintf(ahead, sizeof ahead, ", the TV has not said how far it has buffered");
  int viaConv = urlConv;
  if (viaConv && !hls_conv_state(conv, sizeof conv))
    snprintf(conv, sizeof conv, "converter not running");
  fprintf(stderr, "[video] %s #%d at %.1f s%s; %.1f s of play since the last%s%s\n",
          seek      ? "wait after a seek"
          : initial ? "first wait"
                    : "STALL",
          n, pos_now(), ahead, S.bufEndAt ? (now - S.bufEndAt) / 1000.0 : (now - S.loadT0) / 1000.0,
          viaConv ? "; " : "; the TV reads the link itself", conv);
}
static void buffering_log_end(void) {
  Uint32 now = SDL_GetTicks();
  double d = S.bufT0 ? (now - S.bufT0) / 1000.0 : 0;
  int initial = S.bufInitial;
  if (initial)
    S.initialS += d;
  else
    S.stallS += d;
  if (S.bufEndAt && S.bufEndAt < S.bufT0)
    S.playS += (S.bufT0 - S.bufEndAt) / 1000.0;
  S.bufEndAt = now;
  int n = initial ? S.nInitial : S.nStall;
  if (stall_logged(n) || d >= 5)
    fprintf(stderr, "[video] %s #%d over after %.1f s (%d stall(s), %.0f s stalled, %.0f s played between)\n",
            S.bufSeek ? "wait after a seek"
            : initial ? "first wait"
                      : "stall",
            n, d, S.nStall, S.stallS, S.playS);
}
static bool on_event(LSHandle *h, LSMessage *m, void *ctx) {
  (void)h;
  const char *p = lsPayload(m);
  if (!p)
    return true;
  if ((unsigned)(uintptr_t)ctx != session)
    return true;
  {
    static Uint32 lastClock;
    int clock = strstr(p, "\"currentTime\"") || strstr(p, "\"bufferRange\"") || strstr(p, "streamingInfo") ||
                strstr(p, "subtitlePosition");
    if (!clock || SDL_GetTicks() - lastClock > 30000 || strstr(p, "rror\"")) {
      if (clock)
        lastClock = SDL_GetTicks();
      log_payload("ev", p);
    }
  } /* the clock events come every ~200 ms: one of them every 30 s in the log */
  pthread_mutex_lock(&mu);
  if ((unsigned)(uintptr_t)ctx != session) { /* (a new load began since the check above: S is that one's now) */
    pthread_mutex_unlock(&mu);
    return true;
  }
  if (strstr(p, "sourceInfo"))
    parse_tracks(p);
  if (strstr(p, "videoInfo")) {
    double v;
    if ((v = num_of(p, "\"width\":")) > 0)
      S.w = (int)v;
    if ((v = num_of(p, "\"height\":")) > 0)
      S.h = (int)v;
    if ((v = num_of(p, "\"frameRate\":")) > 0) {
      S.rate = (int)v;
      S.fps = v;
    }
    if ((v = num_of(p, "\"bitRate\":")) > 0)
      S.bits = (long)v;
    str_in(p, NULL, "\"hdrType\":\"", S.hdr, sizeof S.hdr);
    film_colour_read(&S.colour, p);
    str_in(p, NULL, "\"scanType\":\"", S.scan, sizeof S.scan);
  }
  if (strstr(p, "loadCompleted")) {
    S.loaded = 1;
    if (acb)
      S.bindWanted = 1;
  }
  if (strstr(p, "bufferRange")) {
    double e = num_of(p, "\"endTime\":");
    if (e >= 0)
      S.bufEnd = e + (timed.on ? timed.off : 0);
  }
  if (strstr(p, "bufferingStart")) {
    if (S.st == VID_PLAYING || S.st == VID_LOADING)
      buffering_log_start();
    if (S.st == VID_PLAYING || S.st == VID_LOADING)
      S.st = VID_BUFFERING;
    if (!hold) {
      S.pos = pos_now();
      posAt = SDL_GetTicks() / 1000.0;
      hold_on();
    }
  }
  if (strstr(p, "bufferingEnd")) {
    if (S.st == VID_BUFFERING) {
      buffering_log_end();
      S.st = S.pausedByUs ? VID_PAUSED : VID_PLAYING;
    }
  }
  if (strstr(p, "\"playing\"")) {
    S.pos = pos_now();
    posAt = SDL_GetTicks() / 1000.0;
    S.playing = 1;
    S.live = 1;
    S.st = VID_PLAYING;
    if (acb || expWin[0])
      S.bindWanted |= 2;
  } /* the plane's rectangle again with the stream running */
  if (strstr(p, "\"paused\"")) {
    S.pos = pos_now();
    posAt = SDL_GetTicks() / 1000.0;
    S.playing = 0;
    if (S.pausedByUs)
      S.st = VID_PAUSED;
  }
  if (strstr(p, "endOfStream")) {
    S.playing = 0;
    S.ended = 1;
    S.st = VID_ENDED;
  }
  if (strstr(p, "seekDone")) {
    seekRefusedTries = 0;
    seekWait = 0;
  }
  if (strstr(p, "errorText") && !strstr(p, "\"No Error\"")) {
    double code = num_of(p, "\"errorCode\":");
    char txt[96];
    str_in(p, NULL, "\"errorText\":\"", txt, sizeof txt);
    if (code == 200)
      S.audioUnsup = 1; /* the picture goes on without this audio */
    else if (strstr(p, "is not running"))
      S.died = 1; /* the pipeline died: loaded again by video_pump */
    else if (strstr(p, "seek Failure") || code == 108 || code == 107) {
      if (seekRefusedTries < 3) {
        seekRefusedTries++;
        seekRetryAt = SDL_GetTicks() + 800u * seekRefusedTries;
      }
    } else if (code != 0) {
      size_t l = S.error ? strlen(S.err) : 0;
      if (l < sizeof S.err - 8)
        snprintf(S.err + l, sizeof S.err - l, "%s%.0f %s", l ? "; " : "", code, txt);
      if (!S.error)
        S.loadErr = (int)code;
      S.error = 1;
      S.playing = 0;
      S.st = VID_ERROR;
    } /* every code of the failure ("202 Media Not Found; 100 Playing error; 203 ..."): the player reads the reason from
         them */
  }
  {
    double v = num_of(p, "\"currentTime\":");
    int wait = (seekWait &&
                SDL_GetTicks() - seekWaitAt < 8000) || /* (a seek on its way: the old place may still be reported) */
               (resume.on && !timed.on && resume.at > 1); /* (loaded again: its first reports are of its beginning) */
    if (v >= 0 && seekTarget < 0 && !wait) {
      v = v / 1000.0 + (timed.on ? timed.off : 0);
      if (hold && S.st != VID_BUFFERING && lastCT >= 0 && v - lastCT > 0.05 && v - lastCT < 2)
        hold = 0; /* the picture runs again (moving on as playback does, not a jump) */
      lastCT = v;
      S.clockSeen = 1;
      S.pos = v;
      posAt = SDL_GetTicks() / 1000.0;
    }
  }
  {
    double v = num_of(p, "\"duration\":");
    if (timed.on)
      S.dur = timed.dur;
    else if (v > 0)
      S.dur = v / 1000.0;
  }
  pthread_mutex_unlock(&mu);
  return true;
}
static void start_load(int requireMute);
static void media_command_locked(const char *method);
static void silent_ask(unsigned ses, const char *mid);
static void silent_begin_locked(void) {
  if (S.silentInFlight++ == 0)
    S.silentSince = SDL_GetTicks();
}
static int txtPending = -2; /* a subtitle choice made before the pipeline had loaded: sent once it has (-2 none) */
static bool on_load(LSHandle *h, LSMessage *m, void *ctx) {
  (void)h;
  const char *p = lsPayload(m);
  log_payload("load", p);
  char mid[64] = "";
  if (p)
    str_in(p, NULL, "\"mediaId\":\"", mid, sizeof mid);
  unsigned ses = (unsigned)(uintptr_t)ctx;
  if (ses != session) {
    unload_media(mid);
    return true;
  } /* a cancelled load still made a pipeline: free the decoder */
  if (!mid[0]) {
    pthread_mutex_lock(&mu);
    if (ses == session) {
      S.error = 1;
      S.st = VID_ERROR;
      snprintf(S.err, sizeof S.err, "load failed");
    }
    pthread_mutex_unlock(&mu);
    return true;
  }
  pthread_mutex_lock(&mu);
  if (ses != session) {
    pthread_mutex_unlock(&mu);
    unload_media(mid);
    return true;
  }
  snprintf(S.mediaId, sizeof S.mediaId, "%s", mid);
  pthread_mutex_unlock(&mu);
  char b[128];
  snprintf(b, sizeof b, "{\"connectionId\":\"%s\"}", mid);
  call("notifyForeground", b, NULL, NULL);
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\"}", mid);
  call("subscribe", b, on_event, ctx);
  pthread_mutex_lock(&mu);
  if (ses != session) {
    pthread_mutex_unlock(&mu);
    return true;
  }
  if (S.muteGate) {
    silent_begin_locked();
    pthread_mutex_unlock(&mu);
    silent_ask(ses, mid); /* play waits for the TV to answer that the volume is 0 (silent_settled) */
    return true;
  }
  media_command_locked(S.pausedByUs ? "pause" : "play");
  pthread_mutex_unlock(&mu); /* serialize the first play/pause with a pause arriving during load */
  return true;
}
/* the value after "key" in a flat JSON message, past the spaces the TV puts around the colon (tvpower sends
   { "returnValue": true, "timestamp": "3164314197", "state": "Active", ... }), or NULL */
static const char *json_val(const char *p, const char *key) {
  size_t n = strlen(key);
  for (const char *k = p ? strstr(p, key) : NULL; k; k = strstr(k + 1, key)) {
    if (k == p || k[-1] != '"' || k[n] != '"')
      continue;
    const char *v = k + n + 1;
    while (*v == ' ' || *v == '\t')
      v++;
    if (*v != ':')
      continue;
    v++;
    while (*v == ' ' || *v == '\t')
      v++;
    return v;
  }
  return NULL;
}
/* the TV asks before its screen saver starts; the answer goes back with the request's own timestamp.
   Until 3.0.1 this matched "state":"Active" with no space and so never answered: the TV went ahead after 3 s */
static int ss_answer(const char *p, char *out, size_t cap) {
  const char *t = json_val(p, "timestamp");
  if (!t)
    return 0; /* the subscription's own replies ("processing": "Request Screen Saver") carry none */
  const char *s = json_val(p, "state"); /* a request with no state is still answered */
  if (s && strncmp(s, "\"Active\"", 8)) {
    log_payload("screen saver request not answered:", p);
    return 0;
  }
  char ts[64];
  int k = 0;
  while (*t && *t != ',' && *t != '}' && k < 63)
    ts[k++] = *t++;
  ts[k] = 0; /* sent back exactly as it came */
  pthread_mutex_lock(&mu);
  int hold = screensaverHeld();
  pthread_mutex_unlock(&mu);
  int n =
      snprintf(out, cap, "{\"clientName\":\"%s\",\"ack\":%s,\"timestamp\":%s}", SB_APP_ID, hold ? "false" : "true", ts);
  if (n < 0 || (size_t)n >= cap)
    return 0; /* a cut answer would be bad JSON */
  SB_DEBUG_LOG("[video] screen saver asked: %s\n", hold ? "held (a film plays)" : "let through");
  return 1;
}
static int failed(const char *p) {
  const char *v = p ? strstr(p, "\"returnValue\"") : NULL;
  if (!v)
    return 0;
  v += 13;
  while (*v == ' ' || *v == ':')
    v++;
  return !strncmp(v, "false", 5);
}
static void silent_settled(unsigned ses, int ok) {
  pthread_mutex_lock(&mu);
  if (ses == session) {
    if (S.silentInFlight > 0)
      S.silentInFlight--;
    if (!ok) {
      S.silentFailed = 1;
      S.error = 1;
      S.st = VID_ERROR;
      snprintf(S.err, sizeof S.err, "volume 0 refused");
    }
    if (ok && !S.error && S.muteGate && !S.muteOk && S.silentInFlight == 0) {
      S.muteOk = 1;
      media_command_locked(S.pausedByUs ? "pause" : "play");
    }
  }
  pthread_mutex_unlock(&mu);
}
static bool on_silent(LSHandle *h, LSMessage *m, void *ctx) {
  (void)h;
  unsigned ses = (unsigned)(uintptr_t)ctx;
  if (ses != session)
    return true;
  const char *p = lsPayload(m);
  log_payload("volume 0", p);
  char mid[64] = "";
  int again = 0;
  pthread_mutex_lock(&mu);
  if (ses != session) {
    pthread_mutex_unlock(&mu);
    return true;
  }
  if (failed(p)) {
    again = ++S.muteTries < 4;
    snprintf(mid, sizeof mid, "%s", S.mediaId);
  } else
    S.muteTries = 0;
  pthread_mutex_unlock(&mu);
  if (again && mid[0]) {
    silent_ask(ses, mid);
    return true;
  }
  silent_settled(ses, !failed(p));
  return true;
}
static void silent_ask(unsigned ses, const char *mid) {
  char b[160];
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"volume\":0}", mid);
  if (!call("setVolume", b, on_silent, (void *)(uintptr_t)ses))
    silent_settled(ses, 0);
}
#define SS_RESPONSE "luna://com.webos.service.tvpower/power/responseScreenSaverRequest"
#define SS_REGISTER "luna://com.webos.service.tvpower/power/registerScreenSaverRequest"
/* 1: the media handle may not reach the power service (a developer-mode role lets com.webos.media.client.*
   names talk to com.webos.media only): video_pump asks again through the app's own luna handle */
static volatile int ssRefused;
static bool on_screensaver(LSHandle *h, LSMessage *m, void *u) {
  (void)h;
  (void)u;
  const char *p = lsPayload(m);
  if (failed(p)) {
    if (!ssRefused) {
      log_payload("screen saver request refused on the media handle:", p);
      ssRefused = 1;
    }
    return true;
  }
  char b[256];
  if (ss_answer(p, b, sizeof b))
    call_uri(SS_RESPONSE, b, NULL, NULL);
  return true;
}
static void on_screensaver_app(const char *p, void *ud) { /* main thread, from plat_luna_pump */
  (void)ud;
  if (failed(p)) {
    log_payload("screen saver request refused:", p);
    return;
  }
  char b[256];
  if (ss_answer(p, b, sizeof b))
    plat_luna_send(SS_RESPONSE, b);
}

static void *loop_thread(void *u) {
  (void)u;
  gLoopRun(loop);
  return NULL;
}
#define SYM(lib, var, name)                     \
  do {                                          \
    *(void **)(&var) = dlsym(lib, name);        \
    if (!var) {                                 \
      fprintf(stderr, "[video] no %s\n", name); \
      return 0;                                 \
    }                                           \
  } while (0)
int video_init(const char *ignored) {
  (void)ignored;
  if (ready)
    return 1;
  void *L = dlopen("libluna-service2.so.3", RTLD_NOW);
  if (!L)
    L = dlopen("libluna-service2.so", RTLD_NOW);
  void *G = dlopen("libglib-2.0.so.0", RTLD_NOW);
  if (!L || !G) {
    fprintf(stderr, "[video] luna/glib not found\n");
    return 0;
  }
  SYM(L, lsRegister, "LSRegister");
  SYM(L, lsAttach, "LSGmainAttach");
  SYM(L, lsCall, "LSCall");
  SYM(L, lsPayload, "LSMessageGetPayload");
  *(void **)(&lsErrInit) = dlsym(L, "LSErrorInit");
  *(void **)(&lsErrFree) = dlsym(L, "LSErrorFree");
  SYM(G, gLoopNew, "g_main_loop_new");
  SYM(G, gLoopRun, "g_main_loop_run");
  void *A = dlopen("libAcbAPI.so.1", RTLD_NOW);
  if (A) {
    SYM(A, acbCreate, "AcbAPI_create");
    SYM(A, acbInit, "AcbAPI_initialize");
    SYM(A, acbSink, "AcbAPI_setSinkType");
    SYM(A, acbMedia, "AcbAPI_setMediaId");
    SYM(A, acbState, "AcbAPI_setState");
    SYM(A, acbWindow, "AcbAPI_setDisplayWindow");
    SYM(A, acbConnect, "AcbAPI_connectDass");
    SYM(A, acbVideoData, "AcbAPI_setMediaVideoData");
    *(void **)(&acbCustomWindow) =
        dlsym(A, "AcbAPI_setCustomDisplayWindow"); /* not on every firmware: then no zoom, never no picture */
    *(void **)(&acbAudioData) = dlsym(A, "AcbAPI_setMediaAudioData"); /* missing on webOS 3.4 */
    acb = acbCreate();
    if (!acb || !acbInit(acb, 0, SB_APP_ID, (void *)acb_callback)) {
      fprintf(stderr, "[video] ACB initialise failed\n");
      acb = 0;
    } /* player type 0 and sink 0: 10/1 sent the picture to the PIP plane */
    else
      acbSink(acb, 0);
  } else { /* webOS 5+: the exported window (dlopen(NULL): the SDL already loaded, not a second copy of it) */
    void *me = dlopen(NULL, RTLD_NOW);
    *(void **)(&sdlExpCreate) = dlsym(me, "SDL_webOSCreateExportedWindow");
    *(void **)(&sdlExpSet) = dlsym(me, "SDL_webOSSetExportedWindow");
    *(void **)(&sdlExpCrop) = dlsym(me, "SDL_webOSExportedSetCropRegion");
    if (sdlExpCreate) {
      const char *id = sdlExpCreate(0);
      if (id && *id)
        snprintf(expWin, sizeof expWin, "%s", id);
    }
    fprintf(stderr, "[video] no libAcbAPI: exported window %s\n", expWin[0] ? expWin : "(none)");
    if (!expWin[0])
      return 0;
  }
  /* the name must match the app's LS2 role (com.webos.media.client.*); after a crash the hub can hold the
     plain name a while: the pid variant */
  char name[192];
  snprintf(name, sizeof name, "com.webos.media.client.%s", SB_APP_ID);
  char err[256];
  memset(err, 0, sizeof err);
  if (lsErrInit)
    lsErrInit(err);
  if (!lsRegister(name, &bus, err)) {
    if (lsErrFree)
      lsErrFree(err);
    memset(err, 0, sizeof err);
    if (lsErrInit)
      lsErrInit(err);
    snprintf(name, sizeof name, "com.webos.media.client.%s.%d", SB_APP_ID, (int)getpid());
    if (!lsRegister(name, &bus, err)) {
      fprintf(stderr, "[video] LSRegister refused: %s\n",
              ((LSErrorX *)err)->message ? log_player_message(((LSErrorX *)err)->message) : "?");
      if (lsErrFree)
        lsErrFree(err);
      bus = NULL;
      return 0;
    }
  }
  if (lsErrFree)
    lsErrFree(err);
  loop = gLoopNew(NULL, 0);
  memset(err, 0, sizeof err);
  if (lsErrInit)
    lsErrInit(err);
  if (!lsAttach(bus, loop, err)) {
    fprintf(stderr, "[video] attach failed\n");
    if (lsErrFree)
      lsErrFree(err);
    return 0;
  }
  if (lsErrFree)
    lsErrFree(err);
  pthread_t th;
  if (pthread_create(&th, NULL, loop_thread, NULL))
    return 0;
  pthread_detach(th);
  ready = 1;
  {
    char b[160];
    snprintf(b, sizeof b, "{\"subscribe\":true,\"clientName\":\"%s\"}", SB_APP_ID);
    if (!call_uri(SS_REGISTER, b, on_screensaver, NULL))
      ssRefused = 1;
  }
  fprintf(stderr, "[video] ready as %s (%s)\n", name, acb ? "ACB plane" : "exported window");
  return 1;
}
static void stop_session(void) {
  pthread_mutex_lock(&mu);
  char mid[64];
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  if (S.nStall || S.nInitial)
    fprintf(
        stderr,
        "[video] load ended after %.0f s: %d stall(s) after the picture ran (%.0f s), %d first wait(s) or wait(s) after a seek (%.0f s), "
        "%.0f s played between stalls; %s\n",
        (SDL_GetTicks() - S.loadT0) / 1000.0, S.nStall, S.stallS, S.nInitial, S.initialS, S.playS,
        urlConv ? "from the local converter" : "the TV read the link itself");
  session++;
  memset(&S, 0, sizeof S);
  S.st = VID_IDLE;
  S.curTxt = -1;
  lastCT = -1;
  pthread_mutex_unlock(&mu);
  seekTarget = -1;
  seekRefusedTries = 0;
  seekRetryAt = 0;
  seekWait = 0;
  hold = 0;
  seekSent = 0;
  if (mid[0])
    media_unload(mid);
}
void video_unload(void) {
  pauseWanted = 0;
  resume.on = 0;
  timed.on = 0;
  url[0] = 0;
  stop_session();
}
static int take_silent_next(void) {
  pthread_mutex_lock(&mu);
  int r = silentNext;
  silentNext = 0;
  pthread_mutex_unlock(&mu);
  return r;
}
static void start_load(int requireMute) {
  if (!ready && !video_init(NULL)) {
    pthread_mutex_lock(&mu);
    S.st = VID_ERROR;
    S.error = 1;
    snprintf(S.err, sizeof S.err, "no media service");
    pthread_mutex_unlock(&mu);
    return;
  }
  stop_session();
  txtPending = -2;
  pthread_mutex_lock(&mu);
  S.muteGate = requireMute;
  S.pausedByUs = pauseWanted;
  S.loadT0 = SDL_GetTicks();
  urlConv = strstr(url, "127.0.0.1:") && strstr(url, "/h/");
  S.st = pauseWanted ? VID_PAUSED : VID_LOADING;
  S.curTxt = -1;
  if (timed.on) {
    S.pos = timed.off;
    S.dur = timed.dur;
  }
  pthread_mutex_unlock(&mu);
  unsigned mine = session;
  cropSX = -1;
  noCrop = 0;
  const char *win = expWin[0] ? expWin : "window_id_dummy";
  char startOpt[80] = "";
  if (loadStart > 0 && loadStart <= 7 * 86400.0) {
    snprintf(startOpt, sizeof startOpt, "\"transmission\":{\"playTime\":{\"start\":%ld}},", (long)(loadStart * 1000));
    SB_DEBUG_LOG("[video] load asks to start at %.0f s\n", loadStart);
  }
  char *payload = webos_load_json(startOpt, SB_APP_ID, win, url);
  if (!payload) {
    pthread_mutex_lock(&mu);
    S.st = VID_ERROR;
    S.error = 1;
    snprintf(S.err, sizeof S.err, "out of memory");
    pthread_mutex_unlock(&mu);
    return;
  }
  if (expWin[0])
    apply_plane(); /* the exported window gets its frame and place before the load */
  media_load(payload, mine);
  free(payload);
}
void video_buffer_ahead(int secs) { /* (this player buffers on its own) */
  (void)secs;
}
void video_load(const char *u) {
  pauseWanted = 0;
  resume.on = 0;
  timed.on = 0;
  snprintf(url, sizeof url, "%s", u ? u : "");
  start_load(take_silent_next());
}
int video_load_at(const char *u, double sec) {
  loadStart = sec;
  video_load(u);
  loadStart = 0;
  return 1;
}
int video_start_dropped(void) {
  return 0;
}
double video_reported_time(void) {
  pthread_mutex_lock(&mu);
  double t = lastCT;
  pthread_mutex_unlock(&mu);
  return t;
}
void video_load_timed(const char *base, double durSec) {
  video_load_timed_at(base, durSec, 0, 0);
}
void video_load_timed_at(const char *base, double durSec, double start, int paused) {
  if (start < 0)
    start = 0;
  pauseWanted = paused != 0; /* (start_load turns it into the load's state: no play is sent while it holds) */
  resume.on = 0;
  timed.on = 1;
  timed.off = start;
  timed.dur = durSec;
  snprintf(timed.base, sizeof timed.base, "%s", base);
  snprintf(url, sizeof url, "%s?t=%.3f", base, start);
  start_load(take_silent_next());
}
int video_take_load_error(unsigned *gen, char *txt, int cap) {
  pthread_mutex_lock(&mu);
  int e = S.loadErr ? S.loadErr : S.error ? -1 : 0; /* (-1: failed with no code, a refused load; kept while it lasts) */
  S.loadErr = 0;
  *gen = session;
  if (cap > 0)
    snprintf(txt, (size_t)cap, "%s", S.error ? S.err : "");
  pthread_mutex_unlock(&mu);
  return e;
}
int video_clock_seen(void) {
  pthread_mutex_lock(&mu);
  int c = S.clockSeen;
  pthread_mutex_unlock(&mu);
  return c;
}
int video_pause_intent(void) {
  pthread_mutex_lock(&mu);
  int p = pauseWanted;
  pthread_mutex_unlock(&mu);
  return p;
}
static void media_command_locked(const char *method) {
  if (S.muteGate && !S.muteOk && !strcmp(method, "play"))
    return;
  char mid[64];
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  if (!mid[0])
    return;
  char b[160];
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\"}", mid);
  call(method, b, NULL, NULL);
}
void video_play(void) {
  pthread_mutex_lock(&mu);
  pauseWanted = 0;
  S.pausedByUs = 0;
  if (S.st == VID_PAUSED)
    S.st = VID_PLAYING;
  media_command_locked("play");
  unsigned sess = session;
  pthread_mutex_unlock(&mu);
  acb_queue_state(sess);
}
/* the stream's own volume (0-100), reached over easeMs (the media service's own ease: no steps of ours) */
int video_has_media(void) {
  pthread_mutex_lock(&mu);
  int h = S.mediaId[0] != 0;
  pthread_mutex_unlock(&mu);
  return h;
}
void video_silent_start(void) {
  pthread_mutex_lock(&mu);
  silentNext = 1;
  pthread_mutex_unlock(&mu);
}
unsigned video_load_generation(void) {
  return session;
}
int video_silent_ready(void) {
  pthread_mutex_lock(&mu);
  int r = S.silentInFlight == 0 && !S.silentFailed && (!S.muteGate || S.muteOk);
  pthread_mutex_unlock(&mu);
  return r;
}
void video_set_volume(int pct, int easeMs) {
  char mid[64];
  pthread_mutex_lock(&mu);
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  unsigned ses = session;
  pthread_mutex_unlock(&mu);
  if (!mid[0])
    return;
  if (pct < 0)
    pct = 0;
  if (pct > 100)
    pct = 100;
  if (pct == 0 && easeMs <= 0) {
    pthread_mutex_lock(&mu);
    if (ses != session) {
      pthread_mutex_unlock(&mu);
      return;
    }
    silent_begin_locked();
    pthread_mutex_unlock(&mu);
    silent_ask(ses, mid);
    return;
  }
  char b[200];
  if (easeMs > 0)
    snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"volume\":%d,\"ease\":{\"duration\":%d,\"type\":\"Linear\"}}", mid, pct,
             easeMs);
  else
    snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"volume\":%d}", mid, pct);
  call("setVolume", b, NULL, NULL);
}
void video_pause(void) {
  pthread_mutex_lock(&mu);
  pauseWanted = 1;
  S.pausedByUs = 1;
  S.st = VID_PAUSED;
  media_command_locked("pause");
  unsigned sess = session;
  pthread_mutex_unlock(&mu);
  acb_queue_state(sess);
}
/* presses add up: the shown position moves at once, the pipeline gets one seek 350 ms after the last (four
   seeks in under a second were followed by a dead pipeline) */
void video_seek(double sec) {
  if (sec < 0)
    sec = 0;
  pthread_mutex_lock(&mu);
  S.pos = sec;
  posAt = SDL_GetTicks() / 1000.0;
  hold_on();
  pthread_mutex_unlock(&mu);
  seekTarget = sec;
  seekAt = SDL_GetTicks() + 350;
}
void video_seek_now(double sec, int exact) {
  (void)exact;
  video_seek(sec);
  Uint32 t = SDL_GetTicks(), next = seekSentAt + 350;
  seekAt = seekSent && !SDL_TICKS_PASSED(t, next) ? next : t;
}
/* the tracks to come back with, when the load before this one never got as far as choosing them */
static void resume_tracks(int *aud, int *txt) {
  if (!resume.on)
    return;
  *aud = resume.aud;
  *txt = resume.txt;
}
static void seek_now(double sec) {
  if (timed.on) { /* the stream starts again from there, with the tracks it had */
    pthread_mutex_lock(&mu);
    int aud = S.curAud, txt = S.curTxt, requireMute = S.muteGate;
    pthread_mutex_unlock(&mu);
    resume_tracks(&aud, &txt);
    timed.off = sec;
    snprintf(url, sizeof url, "%s?t=%.3f", timed.base, sec);
    SB_DEBUG_LOG("[video] the stream again from %.0f s\n", sec);
    resume.on = 1;
    resume.at = 0;
    resume.aud = aud;
    resume.txt = txt;
    start_load(requireMute);
    return;
  }
  seekWait = 1;
  seekWaitAt = SDL_GetTicks();
  char mid[64];
  pthread_mutex_lock(&mu);
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  pthread_mutex_unlock(&mu);
  if (!mid[0])
    return;
  seekSent = 1;
  seekSentAt = SDL_GetTicks(); /* instant presses must not flood the TV's pipeline */
  char b[160];
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"position\":%d}", mid, (int)(sec * 1000));
  call("seek", b, NULL, NULL);
}
/* the TV reports the time only now and then (on some sets every few seconds): between reports it runs on with the
   clock while playing, and stands where it was when paused (a paused frame asked again lands on the right second),
   while buffering and from a seek until the picture moves again (a set that reports rarely: let go after 10 s of play)
 */
static double pos_now(void) {
  if (hold && S.st == VID_PLAYING && seekTarget < 0 && !seekWait && SDL_GetTicks() / 1000.0 - holdAt > 10) {
    hold = 0;
    posAt = SDL_GetTicks() / 1000.0;
  }
  double p = S.pos;
  if (S.playing && !hold && posAt > 0) {
    p += SDL_GetTicks() / 1000.0 - posAt;
    if (S.dur > 0 && p > S.dur)
      p = S.dur;
  }
  return p;
}
double video_time(void) {
  pthread_mutex_lock(&mu);
  double p = pos_now();
  pthread_mutex_unlock(&mu);
  return p;
}
double video_duration(void) {
  pthread_mutex_lock(&mu);
  double d = S.dur;
  pthread_mutex_unlock(&mu);
  return d;
}
double video_buffered_end(void) {
  pthread_mutex_lock(&mu);
  double b = S.bufEnd;
  pthread_mutex_unlock(&mu);
  return b;
}
VidState video_state(void) {
  pthread_mutex_lock(&mu);
  VidState s = S.silentFailed ? VID_ERROR : S.st;
  pthread_mutex_unlock(&mu);
  return s;
}
const char *video_error(void) {
  static char copy[sizeof S.err]; /* (S.err is rewritten by the glib thread: the caller gets a copy taken under mu) */
  pthread_mutex_lock(&mu);
  snprintf(copy, sizeof copy, "%s", S.err);
  pthread_mutex_unlock(&mu);
  return copy;
}
int video_live(void) {
  pthread_mutex_lock(&mu);
  int l = S.live;
  pthread_mutex_unlock(&mu);
  return l;
}
int video_set_rate(float rate) {
  (void)rate;
  return 0;
}
int video_rate_supported(void) {
  return 0;
}
int video_settling(void) {
  return seekTarget >= 0 || (seekWait && SDL_GetTicks() - seekWaitAt < 8000);
}
int video_width(void) {
  pthread_mutex_lock(&mu);
  int w = S.w;
  pthread_mutex_unlock(&mu);
  return w;
}
int video_height(void) {
  pthread_mutex_lock(&mu);
  int h = S.h;
  pthread_mutex_unlock(&mu);
  return h;
}
float video_frame_rate(void) {
  pthread_mutex_lock(&mu);
  float f = (float)S.fps;
  pthread_mutex_unlock(&mu);
  return f;
} /* (S is cleared on every unload and new load) */
double video_fps(void) {
  pthread_mutex_lock(&mu);
  double f = S.fps;
  pthread_mutex_unlock(&mu);
  return f;
}
int video_hdr(char *out, int cap) {
  pthread_mutex_lock(&mu);
  snprintf(out, (size_t)cap, "%s", S.hdr);
  pthread_mutex_unlock(&mu);
  return out[0] != 0;
}
int video_audio_unsupported(void) {
  pthread_mutex_lock(&mu);
  int u = S.audioUnsup;
  pthread_mutex_unlock(&mu);
  return u;
}
int video_audio_tracks(VidTrack *out, int max) {
  pthread_mutex_lock(&mu);
  int n = S.naud < max ? S.naud : max;
  memcpy(out, S.aud, n * sizeof *out);
  pthread_mutex_unlock(&mu);
  return n;
}
int video_audio_current(void) {
  pthread_mutex_lock(&mu);
  int a = S.curAud;
  pthread_mutex_unlock(&mu);
  return a;
}
void video_select_audio(int idx) {
  char mid[64];
  pthread_mutex_lock(&mu);
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  S.audioUnsup = 0;
  S.curAud = idx; /* a pick clears the refusal, even of the same index: the TV reports a track it hides (TrueHD) as the
                     first listed one */
  pthread_mutex_unlock(&mu);
  if (resume.on)
    resume.aud = idx; /* (picked while the film is loaded again) */
  if (!mid[0])
    return;
  char b[192];
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"type\":\"audio\",\"index\":%d}", mid, idx);
  call("selectTrack", b, NULL, NULL);
}
int video_text_tracks(VidTrack *out, int max) {
  pthread_mutex_lock(&mu);
  int n = S.ntxt < max ? S.ntxt : max;
  memcpy(out, S.txt, n * sizeof *out);
  pthread_mutex_unlock(&mu);
  return n;
}
void video_select_text(int idx) {
  char mid[64];
  pthread_mutex_lock(&mu);
  snprintf(mid, sizeof mid, "%s", S.mediaId);
  S.curTxt = idx;
  int loaded = S.loaded;
  pthread_mutex_unlock(&mu);
  if (!mid[0] || !loaded) {
    txtPending = idx;
    return;
  }
  txtPending = -2;
  char b[192];
  SB_DEBUG_LOG("[video] subtitles: %s%d\n", idx < 0 ? "off" : "track ", idx < 0 ? 0 : idx);
  if (idx < 0) {
    snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"enable\":false}", mid);
    call("setSubtitleEnable", b, NULL, NULL);
    return;
  }
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"enable\":true}", mid);
  call("setSubtitleEnable", b, NULL, NULL);
  snprintf(b, sizeof b, "{\"mediaId\":\"%s\",\"type\":\"text\",\"index\":%d}", mid, idx);
  call("selectTrack", b, NULL, NULL);
}
void video_set_surface(int w, int h) {
  if (w > 0 && h > 0) {
    int changed = w != surfW || h != surfH;
    surfW = w;
    surfH = h;
    SB_DEBUG_LOG("[video] plane rectangles in a %dx%d surface\n", w, h);
    if (changed && expWin[0])
      apply_plane();
  }
}
static int clamp_to_screen(float x, float y, float w, float h, int *ox, int *oy, int *ow, int *oh) {
  int ix = (int)x, iy = (int)y, iw = (int)w, ih = (int)h;
  if (ix < 0) {
    iw += ix;
    ix = 0;
  }
  if (iy < 0) {
    ih += iy;
    iy = 0;
  }
  if (ix + iw > 1920)
    iw = 1920 - ix;
  if (iy + ih > 1080)
    ih = 1080 - iy; /* inside the screen, always */
  *ox = ix;
  *oy = iy;
  *ow = iw;
  *oh = ih;
  return iw >= 1 && ih >= 1;
}
void video_set_window(float x, float y, float w, float h) {
  int ix, iy, iw, ih;
  if (!clamp_to_screen(x, y, w, h, &ix, &iy, &iw, &ih))
    return;
  if (ix == winX && iy == winY && iw == winW && ih == winH && cropSX < 0)
    return;
  winX = ix;
  winY = iy;
  winW = iw;
  winH = ih;
  cropSX = -1;
  pthread_mutex_lock(&mu);
  int have = S.mediaId[0] != 0;
  pthread_mutex_unlock(&mu);
  if (have || expWin[0])
    apply_plane();
}
int video_partial_plane(void) {
  return expWin[0] != 0;
} /* the ACB path: whole screen only */
void video_crop_fallback(float x, float y, float w, float h) {
  fbOn = clamp_to_screen(x, y, w, h, &fbX, &fbY, &fbW, &fbH);
}
int video_set_crop(int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh) {
  int useFb = fbOn;
  fbOn = 0;
  if (noCrop || (!acbCustomWindow && !sdlExpCrop)) {
    video_set_window(dx, dy, dw, dh);
    return 0;
  }
  int ix, iy, iw, ih;
  if (!clamp_to_screen(dx, dy, dw, dh, &ix, &iy, &iw, &ih) || sw < 2 || sh < 2)
    return 0;
  if (sx == cropSX && sy == cropSY && sw == cropSW && sh == cropSH && ix == cropDX && iy == cropDY && iw == cropDW &&
      ih == cropDH)
    return 1;
  cropSX = sx;
  cropSY = sy;
  cropSW = sw;
  cropSH = sh;
  cropDX = ix;
  cropDY = iy;
  cropDW = iw;
  cropDH = ih;
  winX = useFb ? fbX : ix;
  winY = useFb ? fbY : iy;
  winW = useFb ? fbW : iw;
  winH = useFb ? fbH : ih;
  pthread_mutex_lock(&mu);
  int have = S.mediaId[0] != 0;
  pthread_mutex_unlock(&mu);
  if (have)
    apply_plane();
  return !noCrop;
}
void video_pump(void) {
  if (ssRefused == 1) {
    ssRefused = 2;
    char b[160];
    snprintf(b, sizeof b, "{\"subscribe\":true,\"clientName\":\"%s\"}", SB_APP_ID);
    SB_DEBUG_LOG("[video] screen saver requests through the app's luna handle: %s\n",
            plat_luna_subscribe(SS_REGISTER, b, on_screensaver_app, NULL) ? "asked" : "not possible");
  }
  int bind = 0, again = 0, died = 0;
  unsigned sess = 0;
  double pos = 0, dur = 0;
  int aud = 0, txt = -1, loaded = 0, requireMute = 0;
  pthread_mutex_lock(&mu);
  sess = session;
  if (S.silentInFlight && !S.error && SDL_TICKS_PASSED(SDL_GetTicks(), S.silentSince + 2000)) {
    S.silentFailed = 1;
    S.error = 1;
    S.st = VID_ERROR;
    snprintf(S.err, sizeof S.err, "volume 0 not confirmed");
  }
  if (S.bindWanted & 1)
    bind = acb != 0;
  if (S.bindWanted & 2)
    again = 1;
  S.bindWanted = 0;
  if (S.died) {
    S.died = 0;
    died = 1;
    pos = resume.on && resume.at > 1 ? resume.at : S.pos;
    dur = S.dur;
    aud = S.curAud;
    txt = S.curTxt;
    requireMute = S.muteGate;
  }
  loaded = S.loaded;
  pthread_mutex_unlock(&mu);
  if (bind)
    acb_queue(ACB_BIND, sess); /* every loadCompleted binds the plane again */
  else if (again)
    apply_plane();
  if (died && url[0]) {
    fprintf(stderr, "[video] the pipeline died: loading the same source again at %.0f s\n", pos);
    if (timed.on) {
      seek_now(pos);
      return;
    }
    resume_tracks(&aud, &txt);
    resume.on = 1;
    resume.at = pos;
    resume.aud = aud;
    resume.txt = txt;
    start_load(requireMute);
    pthread_mutex_lock(&mu);
    if (!S.error) { /* the place stays where it was, on the bar and for a jump counted from it */
      S.pos = pos;
      S.dur = dur;
      posAt = SDL_GetTicks() / 1000.0;
      hold_on();
    }
    pthread_mutex_unlock(&mu);
    return;
  }
  if (txtPending != -2 && loaded && !resume.on)
    video_select_text(txtPending);
  if (resume.on && loaded) { /* tracks first, then the position: a track change restarts the decode */
    if (seekTarget >= 0 && !timed.on) { /* a jump asked meanwhile: there, not to the old place first */
      resume.at = seekTarget;
      seekTarget = -1;
    }
    if (resume.at > 1) { /* (from here on the reports of the new load's own beginning are not the place) */
      seekWait = 1;
      seekWaitAt = SDL_GetTicks();
    }
    resume.on = 0;
    if (resume.aud > 0)
      video_select_audio(resume.aud);
    if (resume.txt >= 0)
      video_select_text(resume.txt);
    if (resume.at > 1) {
      seek_now(resume.at);
    }
  }
  /* (a load on its way takes it) */
  if (seekTarget >= 0 && (!resume.on || timed.on) && SDL_TICKS_PASSED(SDL_GetTicks(), seekAt)) {
    double t = seekTarget;
    seekTarget = -1;
    seek_now(t);
  }
  if (seekRetryAt && SDL_TICKS_PASSED(SDL_GetTicks(), seekRetryAt)) {
    seekRetryAt = 0;
    double t = video_time();
    fprintf(stderr, "[video] seek refused: again (%d)\n", seekRefusedTries);
    seek_now(t);
  }
}
