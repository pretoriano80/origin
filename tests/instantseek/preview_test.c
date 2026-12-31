/* Exercise the player's gate without a decoder, GPU or network. */
#include "core/seekpreview.h"
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static struct {
  double seekT, seekCommitAt, hvP;
  struct {
    float v;
  } barA;
  int open, started, closing, failed, isTrailer, liveCh, isHls, isP2p, hvOn, pvNoted;
  const char *type;
  struct {
    int conv;
  } dts;
  const char *url;
  int pvWarm;
  double pvAt;
} P;
static const char *setting;
static int buffering, touch, settings_reads, freeMb = 300;
__attribute__((unused)) static int plat_mem_free_mb(void) {
  return freeMb;
}
#if SB_SEEK_PREVIEW
static int available;
static char last[160];
static int notes;
int seek_preview_available(void) {
  return available;
}
void seek_preview_note(const char *key, const char *fmt, ...) {
  (void)key;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(last, sizeof last, fmt, ap);
  va_end(ap);
  notes++;
}
static double waited;
int seek_preview_wait(double seconds, double late) {
  assert(seconds == P.seekT);
  waited = late;
  return 1;
}
static const char *warm;
void seek_preview_warm(const char *url) {
  assert(!warm); /* once a play */
  warm = url;
}
#endif
enum { VID_BUFFERING = 1, VID_PLAYING = 2 };
static const char *store_get(const char *k, const char *fallback) {
  ++settings_reads;
  assert(!strcmp(k, "seekPreview"));
  return setting ? setting : fallback;
}
static int video_state(void) {
  return buffering;
}
static double clock_s;
static double now_(void) {
  return clock_s;
}
static int form_touch(void) {
  return touch;
}
static double dur(void) {
  return 100;
}
static double at;
static double video_time(void) {
  return at;
}
static int party, noBar;
static int partyapp_active(void) {
  return party;
}
static int bar_shown(void) {
  return !noBar;
}
static int live_channel(void) { /* (player.c's asks sb_live_play) */
  return !strcmp(P.type, "tv");
}
#include "preview_time.inc"

static void budget_checks(void) {
  assert(sp_limit(0, 0, 1, 0) == SP_LIM_NONE);
  assert(sp_limit(0, SP_BUDGET_MS - 1, SP_BUDGET_READS, SP_BUDGET_BYTES - 1) == SP_LIM_NONE);
  assert(sp_limit(0, SP_BUDGET_MS, 1, 0) == SP_LIM_TIME);
  assert(sp_limit(0, 0, SP_BUDGET_READS + 1, 0) == SP_LIM_READS);
  assert(sp_limit(0, 0, 1, SP_BUDGET_BYTES) == SP_LIM_BYTES);
  /* (the order the reader checks them in) */
  assert(sp_limit(0, SP_BUDGET_MS, SP_BUDGET_READS + 1, SP_BUDGET_BYTES) == SP_LIM_TIME);
  assert(sp_limit(0, 0, SP_BUDGET_READS + 1, SP_BUDGET_BYTES) == SP_LIM_READS);
  /* the index has a budget of its own */
  assert(sp_limit(1, SP_BUDGET_MS, SP_BUDGET_READS + 1, SP_BUDGET_BYTES) == SP_LIM_NONE);
  assert(sp_limit(1, SP_OPEN_MS, 1, 0) == SP_LIM_TIME && sp_limit(1, 0, SP_OPEN_READS + 1, 0) == SP_LIM_READS);
  assert(sp_limit(1, 0, 1, SP_OPEN_BYTES) == SP_LIM_BYTES);
  assert(strcmp(sp_limit_name(SP_LIM_TIME), sp_limit_name(SP_LIM_READS)));
  assert(strcmp(sp_limit_name(SP_LIM_BYTES), sp_limit_name(SP_LIM_NONE)));
  assert(strcmp(sp_limit_name(SP_LIM_MEMORY), sp_limit_name(SP_LIM_NONE)));
  /* an index too long, or none at all, is not asked for again; one that a slow or failing network cut is */
  assert(sp_index_never(SP_LIM_NONE, 0) && sp_index_never(SP_LIM_READS, 0) && sp_index_never(SP_LIM_BYTES, 0));
  assert(!sp_index_never(SP_LIM_TIME, 0) && !sp_index_never(SP_LIM_MEMORY, 0) && !sp_index_never(SP_LIM_NONE, 1));
  assert(sp_memory_ok(-1, 160) && sp_memory_ok(110, 110) && sp_memory_ok(4096, 110));
  assert(!sp_memory_ok(109, 110) && !sp_memory_ok(0, 1));
  puts("seek previews: budget and memory limits OK");
}

int main(void) {
  budget_checks();
  P.type = "movie";
  P.open = P.started = 1;
  P.seekT = 23;
  P.barA.v = 1;
  assert(preview_time() < 0 && !settings_reads && !preview_holds());
#if !SB_SEEK_PREVIEW
  assert(!seek_preview("unused", 23));
  seek_preview_clear();
  seek_preview_begin();
  preview_announce();
  assert(P.pvNoted);
  buffering = VID_PLAYING;
  clock_s = 1;
  preview_warm();
  clock_s = 60;
  preview_warm();
  assert(P.pvWarm);
  puts("seek previews: unsupported target skips settings and decoder OK");
#else
  available = 1;
  assert(preview_time() < 0 && settings_reads == 1);
  assert(!notes); /* (the setting is off: nothing to explain) */
  setting = "true";
  assert(preview_time() == 23 && !notes);
  P.isP2p = 1;
  assert(preview_time() < 0 && notes == 1 && !strcmp(last, "preview skipped: torrent (P2P)"));
  P.isP2p = 0;
  P.isHls = 1;
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: HLS"));
  P.isHls = 0;
  P.dts.conv = 1;
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: converted audio"));
  P.dts.conv = 0;
  P.isTrailer = 1;
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: trailer"));
  P.isTrailer = 0;
  P.liveCh = 1;
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: live TV"));
  P.liveCh = 0;
  P.type = "tv";
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: live TV"));
  P.type = "series";
  buffering = 1;
  assert(preview_time() < 0 && !strcmp(last, "preview skipped: buffering"));
  buffering = 0;
  notes = 0;
  P.closing = 1; /* a play that is ending is not explained */
  assert(preview_time() < 0 && !notes);
  P.closing = 0;
  P.seekT = -1;
  assert(preview_time() < 0);
  P.hvOn = 1;
  P.hvP = .25;
  assert(preview_time() == 25);
  touch = 1;
  assert(preview_time() < 0);
  P.seekT = 42;
  assert(preview_time() == 42);
  setting = "false";
  assert(preview_time() < 0);
  puts("seek previews: default off, explicit toggle, input modes and exclusions OK");

  /* a remote's queued seek waits for its picture, and only where one can be seen */
  assert(!preview_holds());
  setting = "true";
  assert(!preview_holds()); /* (touch) */
  touch = 0;
  P.seekCommitAt = 10;
  clock_s = 10.5;
  assert(preview_holds() && waited == .5);
  party = 1;
  assert(!preview_holds());
  party = 0;
  noBar = 1;
  assert(!preview_holds());
  noBar = 0;
  P.barA.v = 0;
  assert(!preview_holds());
  P.barA.v = 1;
  at = 97; /* the film could end meanwhile */
  assert(!preview_holds());
  at = 40; /* a short jump: the film would get there first */
  assert(!preview_holds());
  at = 0;
  P.isHls = 1;
  assert(!preview_holds());
  P.isHls = 0;
  assert(preview_holds());
  touch = 1;
  clock_s = 0;
  puts("seek previews: a queued seek waits only for a picture that can be seen OK");

  /* the line at the start of a play: on with the memory, or off with the reason; only with the setting on */
  P.type = "movie";
  P.pvNoted = 0;
  setting = "false";
  notes = 0;
  preview_announce();
  assert(P.pvNoted && !notes);
  P.pvNoted = 0;
  setting = "true";
  preview_announce();
  assert(notes == 1 && !strcmp(last, "preview on (300 MB free)"));
  preview_announce();
  assert(notes == 1); /* once */
  P.pvNoted = 0;
  P.isP2p = 1;
  preview_announce();
  assert(notes == 2 && !strcmp(last, "preview off: torrent (P2P)"));
  P.isP2p = 0;
  P.pvNoted = 0;
  available = 0;
  preview_announce();
  assert(!strcmp(last, "preview off: preview library not in the app"));
  puts("seek previews: the start-of-play line names the verdict OK");

  /* the film's index, read ahead: only with the setting on, after the film has run a while without a wait */
  available = 1;
  P.url = "http://x/film.mkv";
  clock_s = 100;
  buffering = VID_PLAYING;
  preview_warm();
  clock_s += 7;
  buffering = VID_BUFFERING;
  preview_warm();
  buffering = VID_PLAYING;
  clock_s += 2;
  preview_warm();
  assert(!warm && !P.pvWarm);
  clock_s += 8;
  preview_warm();
  assert(P.pvWarm && warm == P.url);
  clock_s += 100;
  preview_warm();
  for (int why = 0; why < 2; why++) {
    warm = NULL;
    P.pvWarm = 0;
    setting = why ? "true" : "false";
    P.isHls = why;
    preview_warm();
    assert(P.pvWarm && !warm);
  }
  P.isHls = 0;
  puts("seek previews: the index is read once, while the film plays OK");
#endif
}
