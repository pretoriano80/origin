#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t Uint32;
#define SDL_TICKS_PASSED(a, b) ((int32_t)((b) - (a)) <= 0)
#define pthread_mutex_lock(m) ((void)(m))
#define pthread_mutex_unlock(m) ((void)(m))
static int mu, seekWait, seekSent, sends, sent_ms;
static Uint32 clock_at, seekAt, seekSentAt, seekWaitAt, last_send;
static double posAt, seekTarget = -1;
static char url[256];
static struct {
  double pos;
  int curAud, curTxt, muteGate;
  char mediaId[64];
} S;
static struct {
  int on;
  double off;
  char base[64];
} timed;
static struct {
  int on, aud, txt;
  double at;
} resume;
static Uint32 SDL_GetTicks(void) {
  return clock_at;
}
static void hold_on(void) {}
static void start_load(int mute) {
  (void)mute;
  assert(0);
}
static void call(const char *method, const char *body, void *callback, void *data) {
  (void)callback;
  (void)data;
  assert(!strcmp(method, "seek"));
  assert(sscanf(body, "{\"mediaId\":\"test\",\"position\":%d}", &sent_ms) == 1);
  if (sends)
    assert((Uint32)(clock_at - last_send) >= 350);
  last_send = clock_at;
  sends++;
}
#define SB_DEBUG_LOG(...) ((void)0)
#include "webos_seek_api.inc"
#include "webos_seek_send.inc"
static void pump(void) {
#include "webos_seek_pump.inc"
}
static void reset(Uint32 at) {
  clock_at = at;
  seekSent = seekWait = sends = 0;
  seekSentAt = 0;
  seekTarget = -1;
  snprintf(S.mediaId, sizeof S.mediaId, "test");
}
int main(void) {
  reset(0);
  video_seek_now(10, 1);
  pump();
  assert(sends == 1 && sent_ms == 10000);
  clock_at = 100;
  video_seek_now(20, 1);
  clock_at = 200;
  video_seek_now(30, 1);
  clock_at = 349;
  pump();
  assert(sends == 1 && seekAt == 350);
  clock_at = 350;
  pump();
  assert(sends == 2 && sent_ms == 30000);
  clock_at = 400;
  video_seek_now(40, 1);
  clock_at = 700;
  pump();
  assert(sends == 3 && sent_ms == 40000);

  reset(1000);
  video_seek(10);
  clock_at = 1100;
  video_seek(20);
  clock_at = 1449;
  pump();
  assert(sends == 0);
  clock_at = 1450;
  pump();
  assert(sends == 1 && sent_ms == 20000);
  clock_at = 1500;
  video_seek_now(30, 1);
  assert(seekAt == 1800);
  clock_at = 1800;
  pump();
  assert(sends == 2 && sent_ms == 30000);

  reset(UINT32_MAX - 100);
  video_seek_now(10, 1);
  pump();
  clock_at = 10;
  video_seek_now(20, 1);
  assert(seekAt == 249);
  clock_at = 248;
  pump();
  assert(sends == 1);
  clock_at = 249;
  pump();
  assert(sends == 2 && sent_ms == 20000);
  return 0;
}
