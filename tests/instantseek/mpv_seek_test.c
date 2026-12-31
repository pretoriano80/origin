#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core/cutoff.h"

static struct {
  int loaded, seeking;
  double t, buf;
} S;
static CutOff cut;
static struct {
  int on;
  double off, dur;
  char base[4096];
} timed;
static double seekTarget = -1, sent;
static int seekSent, seekExact, commands;
static char flags[32];
enum { R_OTHER = 2 };
static void start_load(const char *url, double at) {
  (void)url;
  (void)at;
  assert(0);
}
static void cmd(int tag, const char **args) {
  assert(tag == R_OTHER && !strcmp(args[0], "seek") && !args[3]);
  sent = strtod(args[1], NULL);
  snprintf(flags, sizeof flags, "%s", args[2]);
  commands++;
}
#include "platform_seek_api.inc"
static void pump(void) {
#include "platform_seek_pump.inc"
}
int main(void) {
  video_seek_now(10, 1);
  pump();
  assert(commands == 0 && video_time() == 10);
  S.loaded = 1;
  pump();
  assert(cut.jump == 10); /* (what a jump that breaks off goes on from) */
  assert(commands == 1 && sent == 10 && !strcmp(flags, "absolute+exact"));
  assert(video_time() == 10 && S.seeking);
  S.t = 10;
  S.seeking = 0;
  pump();
  assert(seekTarget < 0 && video_time() == 10);

  video_seek_now(20, 1);
  video_seek_now(30, 1);
  pump();
  assert(commands == 2 && sent == 30 && !strcmp(flags, "absolute+exact"));
  video_seek_now(40, 1);
  S.seeking = 0; /* The older seek's completion cannot clear a target not yet sent. */
  pump();
  assert(commands == 3 && sent == 40 && video_time() == 40);
  assert(!strcmp(flags, "absolute+exact"));

  video_seek(50);
  pump();
  assert(commands == 4 && sent == 50 && !strcmp(flags, "absolute"));
  video_seek_now(60, 0);
  pump();
  assert(commands == 5 && sent == 60 && !strcmp(flags, "absolute"));
  return 0;
}
