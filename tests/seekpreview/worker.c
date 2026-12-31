/* Run the real worker and decoder against the generated clip, with a controllable range reader, clock and GPU. */
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "core/seekpreview.c"

static atomic_int ticks, reads, blocked, refuse, late, conns, open_conns, memory = 512;
static const char *wanted; /* the address the next reads are for */
static int textures, freed;
static const char *movie;
Uint32 SDL_GetTicks(void) {
  return ticks;
}
char *SDL_GetBasePath(void) {
  return strdup("./");
}
void SDL_free(void *p) {
  free(p);
}
int plat_mem_free_mb(void) {
  return memory;
}
void plat_thread_background(int level) {
  assert(level > 0);
}
void gfx_tex_free(GLuint id) {
  assert(id);
  freed++;
}
GLuint gfx_tex_create(const unsigned char *p, int w, int h, int ch, int linear) {
  assert(w == SP_WIDTH && h == SP_HEIGHT && ch == 3 && linear);
  assert(p[2] > 180 && p[0] < 60); /* never publish the cancelled red frame */
  return ++textures;
}
NetRange *net_range_new(void) {
  conns++;
  open_conns++;
  return (NetRange *)malloc(1);
}
void net_range_strict(NetRange *r, int on) {
  assert(r && on);
}
void net_range_free(NetRange *r) {
  open_conns -= r != NULL;
  free(r);
}
const char *net_range_url(NetRange *r) {
  assert(r);
  return "https://cdn.invalid/token";
}
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *status, int timeout) {
  (void)r;
  (void)status;
  assert(timeout > 0 && timeout <= SP_OPEN_MS);
  assert(!wanted || !strcmp(url, wanted));
  reads++;
  while (blocked)
    usleep(1000);
  if (refuse)
    return NR_HTTP;
  if (late) { /* the read is cut at its time limit */
    ticks += timeout;
    return NR_TIMEOUT;
  }
  FILE *f = fopen(movie, "rb");
  assert(f && !fseek(f, 0, SEEK_END));
  *total = ftell(f);
  assert(!fseek(f, start, SEEK_SET));
  *out = malloc(len);
  *got = fread(*out, 1, len, f);
  fclose(f);
  return NR_OK;
}
static void wait_done(void) {
  for (int i = 0; i < 5000; i++) {
    pthread_mutex_lock(&lock);
    int running = busy;
    pthread_mutex_unlock(&lock);
    if (!running)
      return;
    usleep(1000);
  }
  assert(0);
}
int main(int argc, char **argv) {
  assert(argc == 2);
  movie = argv[1];
  const char *url = "https://example.invalid/test.mkv";
  unsigned char tmp;
  int64_t size = -1;
  Request limits = { .film = film, .generation = generation, .bytes = SP_BUDGET_BYTES };
  S.r = &limits;
  assert(read_part(NULL, 0, &tmp, 1, &size) < 0);
  limits.bytes = 0;
  limits.calls = SP_BUDGET_READS;
  assert(read_part(NULL, 0, &tmp, 1, &size) < 0);
  limits.calls = 0;
  limits.start = ticks - (Uint32)SP_BUDGET_MS;
  assert(read_part(NULL, 0, &tmp, 1, &size) < 0 && !reads);
  S.r = NULL;
  assert(seek_preview_available());
  assert(!seek_preview("file:///ignored", 1) && !seek_preview(url, NAN));
  assert(!seek_preview_wait(1, 0));
  assert(!seek_preview(url, 1));
  ticks = 100;
  assert(!seek_preview(url, 1) && !reads);
  assert(seek_preview_wait(1, 0)); /* about to begin */
  blocked = 1;
  ticks = 200;
  assert(!seek_preview(url, 1));
  for (int i = 0; i < 5000 && !reads; ++i)
    usleep(1000);
  assert(reads == 1);
  /* a queued seek waits for the picture being made for it, not for another second's, and not for ever */
  assert(seek_preview_wait(1.5, 0) && seek_preview_wait(1, SP_WAIT_S - .1));
  assert(!seek_preview_wait(2, 0) && !seek_preview_wait(1, SP_WAIT_S));
  /* the seek is over before its picture: nothing is shown, but the film's index stays for the next one */
  seek_preview_clear();
  assert(!seek_preview_wait(1, 0));
  assert(!seek_preview(url, 2) && running());
  assert(seek_preview_wait(2, 0) && !seek_preview_wait(2, SP_WAIT_S)); /* its turn is after the one before */
  seek_preview_clear();
  blocked = 0;
  wait_done();
  assert(!ready && !textures && S.file && conns == 1);
  int head = reads;
  memory = 55;
  assert(!seek_preview(url, 4));
  ticks = 800;
  assert(!seek_preview(url, 4));
  wait_done();
  assert(ready && !seek_preview_wait(4, 0)); /* no picture came of it */
  assert(!seek_preview(url, 4) && reads == head && !seek_preview_wait(4, 0));
  seek_preview_clear();
  memory = 512;
  wanted = "https://cdn.invalid/token"; /* where the link led to, not the link again */
  assert(!seek_preview(url, 4));
  ticks = 1400;
  assert(!seek_preview(url, 4));
  wait_done();
  assert(seek_preview_wait(4, 0)); /* made, not drawn yet */
  assert(seek_preview(url, 4) == 1 && reads > head && conns == 1);
  assert(seek_preview_wait(4, 0) && !seek_preview_wait(4, SP_WAIT_S)); /* seen for a moment */
  ticks += SP_SHOW_MS;
  assert(!seek_preview_wait(4, 0));
  ticks -= SP_SHOW_MS;
  int count = reads;
  assert(seek_preview(url, 4.5) == 1 && reads == count);
  seek_preview_clear();
  assert(freed == 1 && !texture && !ready);
  /* the server no longer takes that address: the film is opened again from its link */
  refuse = 1;
  assert(!seek_preview(url, 5));
  ticks = 2000;
  assert(!seek_preview(url, 5));
  wait_done();
  assert(!seek_preview(url, 5) && !S.file && !open_conns);
  /* only the index is being read after a picture that failed: a seek there has none to wait for */
  refuse = 0;
  wanted = NULL;
  blocked = 1;
  int before = reads;
  seek_preview_warm(url);
  assert(running() && !seek_preview_wait(5, 0));
  for (int i = 0; i < 5000 && reads == before; ++i)
    usleep(1000);
  assert(!seek_preview(url, 6) && !seek_preview_wait(6, 0));
  blocked = 0;
  wait_done();
  assert(S.file && conns == 2);
  warmed = 0;
  seek_preview_clear();
  assert(!seek_preview(url, 4));
  ticks = 2600;
  assert(!seek_preview(url, 4));
  wait_done();
  assert(seek_preview(url, 4) == 2 && conns == 2 && open_conns == 1);
  /* closed, and closed while it is read: the connection goes */
  seek_preview_clear();
  seek_preview_end();
  assert(!S.file && !open_conns);
  blocked = 1;
  count = reads;
  seek_preview_warm(url);
  for (int i = 0; i < 5000 && reads == count; ++i)
    usleep(1000);
  seek_preview_end();
  blocked = 0;
  wait_done();
  assert(!S.file && !open_conns && !ready);
  /* read ahead of the first seek, once: the picture then takes its key frame only */
  seek_preview_warm(url);
  wait_done();
  assert(S.file && conns == 4 && !ready);
  count = reads;
  seek_preview_warm(url);
  assert(!running() && reads == count);
  assert(!seek_preview(url, 4));
  ticks = 3200;
  assert(!seek_preview(url, 4));
  wait_done();
  assert(seek_preview(url, 4) == 3 && conns == 4);
  /* pressed again while a picture is made: the second place waits for its turn, and its picture is shown */
  blocked = 1;
  count = reads;
  assert(!seek_preview(url, 1));
  ticks = 3800;
  assert(!seek_preview(url, 1));
  for (int i = 0; i < 5000 && reads == count; ++i)
    usleep(1000);
  assert(!seek_preview(url, 3));
  ticks = 4400;
  assert(!seek_preview(url, 3) && running() && seek_preview_wait(3, 0));
  blocked = 0;
  wait_done();
  assert(!ready && seek_preview_wait(3, 0));
  assert(!seek_preview(url, 3) && seek_preview_wait(3, 0));
  wait_done();
  assert(seek_preview(url, 3) == 4 && seek_preview_wait(3, 0));
  ticks += SP_SHOW_MS;
  assert(!seek_preview_wait(3, 0));
  seek_preview_clear();
  /* a picture that takes too long: the film stays open with its index, only the address is asked for again */
  late = 1;
  ticks += 1000;
  assert(!seek_preview(url, 5));
  ticks += 1000;
  assert(!seek_preview(url, 5));
  wait_done();
  assert(!seek_preview(url, 5) && S.file && conns == 4 && !S.at[0]);
  seek_preview_clear();
  late = 0;
  wanted = url;
  ticks += 1000;
  assert(!seek_preview(url, 4));
  ticks += 1000;
  assert(!seek_preview(url, 4));
  wait_done();
  assert(seek_preview(url, 4) == 5 && conns == 4 && !strcmp(S.at, "https://cdn.invalid/token"));
  wanted = NULL;
  seek_preview_clear();
  seek_preview_end();
  /* an index that comes slowly: a seek does not wait for all of it, and it still serves the next one */
  blocked = 1;
  count = reads;
  ticks = 5000;
  assert(!seek_preview(url, 4));
  ticks = 5600;
  assert(!seek_preview(url, 4) && seek_preview_wait(4, 0));
  for (int i = 0; i < 5000 && reads == count; ++i)
    usleep(1000);
  ticks += (int)(SP_WAIT_S * 1000);
  assert(running() && !seek_preview_wait(4, 0));
  blocked = 0;
  wait_done();
  assert(S.file);
  seek_preview_clear();
  seek_preview_end();
  /* a server that does not answer is tried again, and then no more in this film */
  refuse = 1;
  for (int i = 0; i < 4; i++) {
    count = reads;
    ticks += 1000;
    assert(!seek_preview(url, i));
    ticks += 1000;
    assert(!seek_preview(url, i));
    wait_done();
    assert(!S.file && (reads > count) == (i < SP_OPEN_TRIES) && !seek_preview_wait(i, 0));
    seek_preview_clear();
  }
  refuse = 0;
  seek_preview_end();
  /* the memory runs out while the index is read */
  memory = SP_LEAVE_MB - 1;
  Request few = { .film = film, .opening = 1, .start = ticks };
  S.r = &few;
  assert(read_part(NULL, 0, &tmp, 1, &size) < 0 && few.limit == SP_LIM_MEMORY);
  S.r = NULL;
  memory = 512;
  /* not a film the library knows: asked once */
  movie = "OpenGL/gl.h"; /* (any text) */
  seek_preview_warm(url);
  wait_done();
  count = reads;
  assert(!S.file && count > 0 && !seek_preview(url, 2));
  ticks += 1000;
  assert(!seek_preview(url, 2) && !running() && reads == count && !seek_preview_wait(2, 0));
  seek_preview_clear();
  seek_preview_end();
  puts(
      "debounce, cancellation, low memory, a slow, failing or too large index, one connection a film, reading ahead, the wait of a queued seek, texture "
      "reuse and cleanup OK");
}
