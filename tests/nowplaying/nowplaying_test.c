/* The system's media commands (platform/apple/nowplaying_queue.c): they run in the order they arrived, none is merged
   or given priority, and none noted while the app is away (or before it left) ever reaches the player that comes back.
 */
#include "platform/apple/nowplaying_queue.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...)                     \
  do {                                    \
    if (!(c)) {                           \
      printf("FAIL line %d: ", __LINE__); \
      printf(__VA_ARGS__);                \
      printf("\n");                       \
      fails++;                            \
    }                                     \
  } while (0)

static struct {
  int cmd;
  double pos;
} casts[64];
static int ncasts;
static void cast(int cmd, double pos) {
  if (ncasts < 64) {
    casts[ncasts].cmd = cmd;
    casts[ncasts].pos = pos;
  }
  ncasts++;
}
static void run(NpqCommand *c, unsigned n, int state, double pos, double dur) {
  ncasts = 0;
  npq_run(c, n, state, pos, dur, cast);
}

int main(void) {
  NpqCommand out[NPQ_SIZE];
  /* nothing is kept before the player allows it */
  CHECK(!npq_note(NPQ_PLAY, 0), "a command was kept before any tick");
  CHECK(npq_take(out, 1, 1) == 0, "commands before the first allowed take");
  /* in arrival order: Pause then Play ends playing, Play then Pause ends paused */
  CHECK(npq_note(NPQ_PAUSE, 0) && npq_note(NPQ_PLAY, 0), "refused while accepting");
  unsigned n = npq_take(out, 1, 1);
  CHECK(n == 2 && out[0].kind == NPQ_PAUSE && out[1].kind == NPQ_PLAY, "order kept: %u", n);
  run(out, n, 2, 100, 1000);
  CHECK(ncasts == 2 && casts[0].cmd == 1 && casts[1].cmd == 2, "pause then play: %d casts", ncasts);
  CHECK(npq_note(NPQ_PLAY, 0) && npq_note(NPQ_PAUSE, 0), "refused");
  n = npq_take(out, 1, 1);
  run(out, n, 3, 100, 1000);
  CHECK(ncasts == 2 && casts[0].cmd == 2 && casts[1].cmd == 1, "play then pause ends paused");
  /* a toggle follows the state the commands before it left */
  npq_note(NPQ_PAUSE, 0);
  npq_note(NPQ_TOGGLE, 0);
  npq_note(NPQ_TOGGLE, 0);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 0, 0);
  CHECK(ncasts == 3 && casts[0].cmd == 1 && casts[1].cmd == 2 && casts[2].cmd == 1, "toggles: %d casts", ncasts);
  /* two Skip Forward presses move twice; skips and a seek chain on the position they leave */
  npq_note(NPQ_SKIP_FWD, 0);
  npq_note(NPQ_SKIP_FWD, 0);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 100, 1000);
  CHECK(ncasts == 2 && casts[0].cmd == 3 && casts[0].pos == 110 && casts[1].pos == 120, "two skips: %d casts", ncasts);
  npq_note(NPQ_SEEK, 500);
  npq_note(NPQ_SKIP_BACK, 0);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 100, 1000);
  CHECK(ncasts == 2 && casts[0].pos == 500 && casts[1].pos == 490, "seek then skip: %g %g", casts[0].pos, casts[1].pos);
  /* the ends of the film */
  npq_note(NPQ_SKIP_BACK, 0);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 4, 1000);
  CHECK(casts[0].pos == 0, "skip back below 0: %g", casts[0].pos);
  npq_note(NPQ_SEEK, 5000);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 4, 1000);
  CHECK(casts[0].pos == 999, "seek past the end: %g", casts[0].pos);
  /* the queue is bounded: the extra command is refused, the kept ones stay in order */
  for (int i = 0; i < NPQ_SIZE; i++)
    CHECK(npq_note(NPQ_SEEK, i), "refused at %d", i);
  CHECK(!npq_note(NPQ_SEEK, 99), "a command past the bound was kept");
  n = npq_take(out, 1, 1);
  CHECK(n == NPQ_SIZE && out[0].position == 0 && out[NPQ_SIZE - 1].position == NPQ_SIZE - 1, "bounded queue order");
  /* The timeline disappears between a callback and the next tick. */
  npq_note(NPQ_SKIP_FWD, 0);
  npq_note(NPQ_PAUSE, 0);
  npq_note(NPQ_SEEK, 100);
  CHECK(npq_take(out, 1, 0) == 1 && out[0].kind == NPQ_PAUSE, "only pause survives timeline loss");
  CHECK(!npq_note(NPQ_SEEK, 1) && !npq_note(NPQ_SKIP_BACK, 0) && !npq_note(NPQ_SKIP_FWD, 0), "seek while loading");
  CHECK(npq_note(NPQ_PLAY, 0), "play while loading");
  CHECK(npq_take(out, 1, 1) == 1 && out[0].kind == NPQ_PLAY, "stale seek after loading");
  CHECK(npq_note(NPQ_SEEK, 42) && npq_take(out, 1, 1) == 1, "seek after loading");
  /* away: commands noted before the next tick are dropped, then none are kept */
  npq_note(NPQ_PLAY, 0);
  npq_note(NPQ_SKIP_FWD, 0);
  CHECK(npq_take(out, 0, 0) == 0, "commands taken while away");
  CHECK(!npq_note(NPQ_PLAY, 0), "a play command was kept while away");
  CHECK(npq_take(out, 0, 0) == 0, "commands taken while still away");
  /* back: the stale ones are gone, new ones are kept */
  CHECK(npq_take(out, 1, 1) == 0, "a stale command reached the resumed player");
  CHECK(npq_note(NPQ_PLAY, 0), "a command was refused after the return");
  CHECK(npq_take(out, 1, 1) == 1 && out[0].kind == NPQ_PLAY, "the command after the return");
  /* Next and Previous: kept while loading (no timeline needed), run as 5 and 6; what came after an episode change was
     meant for the episode before and is dropped */
  CHECK(npq_note(NPQ_NEXT, 0) && npq_note(NPQ_PREV, 0), "next or previous refused while loading");
  n = npq_take(out, 1, 0);
  CHECK(n == 2 && out[0].kind == NPQ_NEXT && out[1].kind == NPQ_PREV, "next and previous kept: %u", n);
  run(out, n, 2, 100, 1000);
  CHECK(ncasts == 1 && casts[0].cmd == 5, "next episode: %d casts, cmd %d", ncasts, casts[0].cmd);
  npq_note(NPQ_PAUSE, 0);
  npq_note(NPQ_PREV, 0);
  npq_note(NPQ_SEEK, 10);
  n = npq_take(out, 1, 1);
  run(out, n, 2, 100, 1000);
  CHECK(ncasts == 2 && casts[0].cmd == 1 && casts[1].cmd == 6, "pause, then the episode before: %d casts", ncasts);
  /* the film ends: the commands dropped, and none kept until another film allows them */
  npq_note(NPQ_PLAY, 0);
  CHECK(npq_take(out, 0, 0) == 0 && !npq_note(NPQ_PLAY, 0), "commands kept with no film");
  /* a call: paused, and on again when it is over */
  CHECK(npq_cut_take(1, 2) == 0, "no cut");
  npq_cut(NPQ_CUT_BEGAN);
  CHECK(npq_cut_take(1, 2) == 1 && npq_cut_take(1, 3) == 0, "a call pauses once");
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 2 && npq_cut_take(1, 2) == 0, "on again after the call");
  /* both before one tick, with the player a tick late to say that it is paused */
  npq_cut(NPQ_CUT_BEGAN);
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 2) == 1 && npq_cut_take(1, 2) == 0 && npq_cut_take(1, 3) == 2, "a very short cut");
  /* over, but the sound may not go on; or the film was paused before it */
  npq_cut(NPQ_CUT_BEGAN);
  npq_cut_take(1, 2);
  npq_cut_take(1, 3);
  npq_cut(NPQ_CUT_ENDED);
  CHECK(npq_cut_take(1, 3) == 0, "no leave to play");
  npq_cut(NPQ_CUT_BEGAN);
  CHECK(npq_cut_take(1, 3) == 0, "already paused");
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 0, "it was paused before the call");
  /* played and paused by hand during the cut: theirs */
  npq_cut(NPQ_CUT_BEGAN);
  npq_cut_take(1, 2);
  npq_cut_take(1, 3);
  npq_cut_take(1, 2);
  npq_cut_take(1, 3);
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 0, "touched meanwhile");
  /* the call was answered: the app was left */
  npq_cut(NPQ_CUT_BEGAN);
  npq_cut_take(1, 2);
  npq_cut_take(0, 3);
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 0, "never by itself on the return");
  /* the headphones: paused, and a call's end does not play it out loud */
  npq_cut(NPQ_CUT_ROUTE);
  CHECK(npq_cut_take(1, 2) == 1, "headphones pause");
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 0, "not out loud");
  npq_cut(NPQ_CUT_BEGAN);
  npq_cut_take(1, 2);
  npq_cut(NPQ_CUT_ROUTE);
  npq_cut_take(1, 3);
  npq_cut(NPQ_CUT_RESUME);
  CHECK(npq_cut_take(1, 3) == 0, "headphones gone during a call");
  /* no film: nothing is kept for the next one */
  npq_cut(NPQ_CUT_ROUTE);
  CHECK(npq_cut_take(0, 0) == 0 && npq_cut_take(1, 2) == 0, "no film");
  if (fails) {
    printf("%d FAILED\n", fails);
    return 1;
  }
  printf("nowplaying: ok\n");
  return 0;
}
