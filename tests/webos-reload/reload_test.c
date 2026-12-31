/* the whole player file, its media service played by this test: every call it makes is noted, every event is handed to
 * it */
#include "platform/webos/video_webos.c"

static Uint32 ticks = 1000;
Uint32 SDL_GetTicks(void) {
  return ticks;
}
double clock_now(void) {
  return ticks / 1000.0;
}
const char *log_url(const char *u, char *b, size_t n) {
  (void)u;
  snprintf(b, n, "-");
  return b;
}
const char *log_player_message(const char *t) {
  return t;
}
int hproxy_url(const char *u, const char *a, const char *b, char *out, size_t cap) {
  (void)u, (void)a, (void)b, (void)out, (void)cap;
  return 0;
}
int hls_conv_state(char *out, size_t cap) {
  (void)out, (void)cap;
  return 0;
}
unsigned long plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb, void *ud) {
  (void)uri, (void)payload, (void)cb, (void)ud;
  return 0;
}
int plat_luna_send(const char *uri, const char *payload) {
  (void)uri, (void)payload;
  return 0;
}

static int fails, nLoad, nSeek, seekTo, nAudio, audioIdx;
static LSFilterFunc onLoad, onEvent;
static void *loadCtx, *eventCtx;
static bool fake_call(LSHandle *h, const char *uri, const char *payload, LSFilterFunc cb, void *ctx, unsigned long *tok,
                      void *err) {
  (void)h, (void)tok, (void)err;
  const char *m = strrchr(uri, '/') + 1;
  if (!strcmp(m, "load")) {
    nLoad++;
    onLoad = cb;
    loadCtx = ctx;
  } else if (!strcmp(m, "subscribe")) {
    onEvent = cb;
    eventCtx = ctx;
  } else if (!strcmp(m, "seek")) {
    nSeek++;
    seekTo = (int)num_of(payload, "\"position\":");
  } else if (!strcmp(m, "selectTrack") && strstr(payload, "\"audio\"")) {
    nAudio++;
    audioIdx = (int)num_of(payload, "\"index\":");
  }
  return true;
}
static const char *fake_payload(LSMessage *m) {
  return (const char *)m;
}
static void ev(const char *json) {
  onEvent(NULL, (LSMessage *)(uintptr_t)json, eventCtx);
}
static void at(int ms) { /* the TV says where it is */
  char b[96];
  snprintf(b, sizeof b, "{\"currentTime\":{\"currentTime\":%d}}", ms);
  ev(b);
}
static void answer(const char *mid) { /* the TV has made the pipeline that was asked for */
  char b[96];
  snprintf(b, sizeof b, "{\"returnValue\":true,\"mediaId\":\"%s\"}", mid);
  onLoad(NULL, (LSMessage *)b, loadCtx);
}
static void frames(int ms) {
  for (int t = 0; t < ms; t += 16) {
    ticks += 16;
    video_pump();
  }
}
#define DIES "{\"error\":{\"errorCode\":-1,\"errorText\":\"com.webos.pipeline.x is not running\"}}"
#define LENGTH "{\"sourceInfo\":{\"duration\":7200000}}"
static void check(const char *what, double got, double want, double by) {
  int ok = got >= want - by && got <= want + by;
  printf("%-72s %s", what, ok ? "ok\n" : "");
  if (!ok)
    printf("FAIL (%.2f, not %.2f)\n", got, want);
  fails += !ok;
}
static void playing_at(int ms) {
  video_load("http://example.test/film.mkv");
  answer("a");
  ev(LENGTH);
  ev("{\"loadCompleted\":true}");
  ev("{\"playing\":true}");
  frames(100);
  at(ms);
  at(ms + 200);
}

int main(void) {
  static LSHandle *some;
  bus = (LSHandle *)&some;
  lsCall = fake_call;
  lsPayload = fake_payload;
  ready = 1;

  playing_at(600000);
  video_select_audio(2);
  ev(DIES);
  frames(32);
  check("a dead pipeline: the film is loaded again", nLoad, 2, 0);
  check("the place on the bar stays while it loads", video_time(), 600.2, .5);
  check("the length too", video_duration(), 7200, 0);
  answer("b");
  ev(LENGTH);
  at(0);
  check("the new load's own beginning is not taken for the place", video_time(), 600.2, .5);
  nSeek = nAudio = 0;
  ev("{\"loadCompleted\":true}");
  frames(32);
  check("one jump to the place", nSeek, 1, 0);
  check("which is where it was", seekTo, 600200, 500);
  check("with the sound that was chosen", audioIdx, 2, 0);
  at(0);
  ev("{\"error\":{\"errorCode\":108,\"errorText\":\"seek Failure\"}}");
  frames(1000);
  check("refused, it is asked again", nSeek, 2, 0);
  check("for the same place, not the beginning", seekTo, 600200, 500);
  ev("{\"seekDone\":true}");
  ev("{\"playing\":true}");
  at(600200);
  at(600400);
  check("and the film goes on", video_time(), 600.4, .1);

  ev(DIES);
  frames(32);
  video_seek(900);
  frames(1000);
  check("a jump asked while it loads shows at once", video_time(), 900, .1);
  answer("c");
  ev(LENGTH);
  nSeek = 0;
  ev("{\"loadCompleted\":true}");
  frames(1000);
  check("one jump once it is loaded", nSeek, 1, 0);
  check("to the place asked for", seekTo, 900000, 0);
  ev("{\"seekDone\":true}");
  ev("{\"playing\":true}");
  at(900000);
  at(900200);

  ev(DIES);
  frames(32);
  ev(DIES);
  answer("d");
  ev(DIES);
  frames(32);
  answer("e");
  ev(LENGTH);
  nSeek = nAudio = 0;
  audioIdx = -1;
  ev("{\"loadCompleted\":true}");
  frames(32);
  check("dead again before it had loaded: the same place", seekTo, 900200, 500);
  check("and the same sound", audioIdx, 2, 0);

  /* a stream that starts again from the place (a converted one) counts from there */
  video_load_timed("http://127.0.0.1:1/h/x", 7200);
  answer("f");
  ev("{\"loadCompleted\":true}");
  ev("{\"playing\":true}");
  at(1000);
  nLoad = 0;
  video_seek(3000);
  frames(500);
  check("a converted stream: a jump is a load from there", nLoad, 1, 0);
  answer("g");
  ev("{\"bufferingStart\":true}");
  ev("{\"loadCompleted\":true}");
  ev("{\"bufferingEnd\":true}");
  ev("{\"playing\":true}");
  at(200);
  at(400);
  frames(2000);
  check("its clock runs on between the TV's reports", video_time(), 3002.4, .1);
  ev(DIES);
  frames(32);
  check("dead, it is loaded once more", nLoad, 2, 0);
  check("from where it was", timed.off, 3000.4, 2.1);
  answer("h");
  ev("{\"loadCompleted\":true}");
  frames(1000);
  check("and no more than once", nLoad, 2, 0);

  puts(fails ? "FAILED" : "all passed");
  return fails != 0;
}
