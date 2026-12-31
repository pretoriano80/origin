#include "core/seekpreview.h"
#if SB_SEEK_PREVIEW
#include "core/net.h"
#include "platform/plat.h"
#include "platform/mem.h"
#include "ui/gfx.h"
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef SB_LIB_DIR /* where the app's libraries are, from the folder SDL_GetBasePath gives */
#define SB_LIB_DIR ""
#endif

/* One request at a time across stream changes. Only the drawing thread touches the texture.
   A cancelled worker finishes its current bounded read and discards the result. */
typedef struct {
  char *url;
  unsigned generation, film;
  int second, ok; /* second -1: only the film's index is wanted */
  int opening; /* the head and the index are being read: they serve whichever second is wanted next */
  Uint32 start;
  int calls, bytes;
  int limit;            /* the budget that stopped a read (SP_LIM_*) */
  int fail, status, http; /* a read the server or network failed (fail 1), or answered oddly (2) */
  unsigned char rgb[SP_BYTES];
} Request;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned generation, film = 1; /* they move when another second is wanted, and with every film */
static int busy; /* 1 on a picture, 2 on the index alone */
static Request *ready;
static int target = -1, attempted = -1, shown = -1;
static Uint32 changed, launched, shownAt;
static GLuint texture;
static char path[1200];
/* The film kept open between pictures: one connection and one reading of its index, or each picture would come after
   the seek it is for. The worker's while busy, the drawing thread's otherwise. */
static struct {
  char *url;
  char at[4096]; /* where the link led to: the addon's own address is not asked again for every picture */
  void *lib;
  SpNeed need;
  SpFrame frame;
  SpClose close;
  SpWhy why;
  NetRange *net;
  SpFile *file;
  Request *r; /* whom the reads are for */
} S;
static unsigned hopeless; /* the film (its number) that has no index, or a picture the library does not know */
static unsigned missed; /* the film whose index was not all read... */
static int misses; /* ...and how many times */
static int indexing; /* an index is being read... */
static Uint32 indexAt; /* ...since then */
static int warmed; /* the film's index was asked for ahead, whatever came of it */
static char seen[10][16]; /* the log keys written in this play */

void seek_preview_begin(void) {
  pthread_mutex_lock(&lock);
  memset(seen, 0, sizeof seen);
  pthread_mutex_unlock(&lock);
}
void seek_preview_note(const char *key, const char *fmt, ...) {
  pthread_mutex_lock(&lock);
  int i = 0;
  while (i < 10 && seen[i][0] && strncmp(seen[i], key, sizeof seen[i] - 1))
    i++;
  int fresh = i < 10 && !seen[i][0];
  if (fresh)
    snprintf(seen[i], sizeof seen[i], "%s", key);
  pthread_mutex_unlock(&lock);
  if (!fresh)
    return;
  char msg[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  fprintf(stderr, "[seek] %s\n", msg);
}

int seek_preview_available(void) {
  static int available = -1;
  if (available < 0) {
#ifdef __ANDROID__
    const char *dir = getenv("SB_LIBDIR");
    if (!dir || !*dir)
      return 0;
    snprintf(path, sizeof path, "%s/libseekpreview.so", dir);
#else
    char *dir = SDL_GetBasePath();
    if (!dir)
      return 0;
    snprintf(path, sizeof path, "%s" SB_LIB_DIR "libseekpreview" SB_DL_SUFFIX, dir);
    SDL_free(dir);
#endif
    available = access(path, R_OK) == 0;
  }
  return available;
}

static int current(Request *r) {
  pthread_mutex_lock(&lock);
  int same = r->film == film && (r->opening || r->generation == generation);
  pthread_mutex_unlock(&lock);
  return same;
}
static int read_part(void *opaque, int64_t offset, unsigned char *dst, int n, int64_t *size) {
  (void)opaque;
  Request *r = S.r;
  Uint32 elapsed = SDL_GetTicks() - r->start;
  if (!current(r))
    return -1;
  int limit = sp_limit(r->opening, elapsed, ++r->calls, r->bytes),
      left = (r->opening ? SP_OPEN_BYTES : SP_BUDGET_BYTES) - r->bytes;
  if (!limit && r->opening && !sp_memory_ok(plat_mem_free_mb(), SP_LEAVE_MB))
    limit = SP_LIM_MEMORY; /* (a long film's index takes 10 to 30 MB) */
  if (limit || n <= 0) {
    if (!r->limit)
      r->limit = limit;
    return -1;
  }
  if (n > left)
    n = left;
  if (n > (512 << 10))
    n = 512 << 10;
  long got = 0;
  long long total = 0;
  unsigned char *data = NULL;
  int http = 0;
  int status = net_range_get(S.net, S.at[0] ? S.at : S.url, offset, n, &data, &got, &total, &http,
                             (r->opening ? SP_OPEN_MS : SP_BUDGET_MS) - elapsed);
  if (status != NR_OK || !data || got <= 0 || got > n || total <= 0 || (*size >= 0 && total != *size) || !current(r)) {
    if (status != NR_OK && !r->limit && sp_limit(r->opening, SDL_GetTicks() - r->start, 0, 0))
      r->limit = SP_LIM_TIME; /* (the read was cut there: the server did nothing wrong) */
    if (!r->fail && current(r)) {
      r->fail = status != NR_OK ? 1 : 2;
      r->status = status;
      r->http = http;
    }
    free(data);
    return -1;
  }
  *size = total;
  memcpy(dst, data, got);
  free(data);
  r->bytes += (int)got;
  return (int)got;
}

static const char *range_status(int status) {
  static const char *const name[] = { "ok",  "server has no byte ranges", "http error", "connection busy",
                                      "timed out", "network error", "redirected" };
  return status >= 0 && status < (int)(sizeof name / sizeof *name) ? name[status] : "unknown";
}
/* Said once per play: why an attempt ended without a picture, or how long a good one took */
static void report(Request *r, const char *why) {
  Uint32 ms = SDL_GetTicks() - r->start;
  char what[40];
  if (!current(r))
    return;
  if (r->opening)
    snprintf(what, sizeof what, "the film's index");
  else
    snprintf(what, sizeof what, "preview at %d s", r->second);
  if (r->ok)
    seek_preview_note(r->opening ? "index" : "ok", "%s ready: %u ms, %d reads, %d bytes", what, (unsigned)ms, r->calls,
                      r->bytes);
  else if (r->limit)
    seek_preview_note("budget", "%s stopped, %s: %u ms, %d reads, %d bytes", what, sp_limit_name(r->limit),
                      (unsigned)ms, r->calls, r->bytes);
  else if (r->fail == 1)
    seek_preview_note("read", "%s: read failed, %s (code %d, http %d) after %d reads, %d bytes, %u ms", what,
                      range_status(r->status), r->status, r->http, r->calls, r->bytes, (unsigned)ms);
  else if (r->fail == 2)
    seek_preview_note("read", "%s: a read came back empty or with the wrong range (%d reads, %d bytes)", what, r->calls,
                      r->bytes);
  else
    seek_preview_note("decode", "%s: %s, %s (%d reads, %d bytes, %u ms)", what,
                      r->opening ? "not usable" : "no picture", why && *why ? why : "the decoder gave no reason",
                      r->calls, r->bytes, (unsigned)ms);
}

static void film_close(void) {
  if (S.file)
    S.close(S.file);
  net_range_free(S.net);
  if (S.lib)
    dlclose(S.lib);
  free(S.url);
  memset(&S, 0, sizeof S);
}
static int film_load(void) {
  if (!(S.lib = dlopen(path, RTLD_NOW | RTLD_LOCAL))) {
    const char *e = dlerror();
    seek_preview_note("dlopen", "preview library did not load: %s", e ? e : "no reason given");
    return 0;
  }
  S.need = (SpNeed)dlsym(S.lib, "sp_need_v2");
  S.frame = (SpFrame)dlsym(S.lib, "sp_frame_v2");
  S.close = (SpClose)dlsym(S.lib, "sp_close_v2");
  S.why = (SpWhy)dlsym(S.lib, "sp_why_v2");
  if (!S.need || !S.frame || !S.close || !S.why || !dlsym(S.lib, "sp_open_v2")) {
    seek_preview_note("dlsym", "preview library is another version's");
    return 0;
  }
  if (!(S.net = net_range_new())) {
    seek_preview_note("range", "preview skipped: no memory for the range reader");
    return 0;
  }
  net_range_strict(S.net, 1);
  return 1;
}
static void film_at(void) { /* where the link led to: the next reads go there at once */
  if (strlen(net_range_url(S.net)) < sizeof S.at - 1)
    snprintf(S.at, sizeof S.at, "%s", net_range_url(S.net));
}
/* the film of this request, open: the one kept from the last picture, or read now */
static int film_open(Request *r) {
  if (S.file && !strcmp(S.url, r->url))
    return 1;
  film_close();
  int mb = plat_mem_free_mb();
  if (!sp_memory_ok(mb, SP_OPEN_MB)) {
    seek_preview_note("mem", "preview skipped: %d MB free, needs %d MB", mb, SP_OPEN_MB);
    return 0;
  }
  if (!(S.url = strdup(r->url)) || !film_load())
    return 0;
  pthread_mutex_lock(&lock);
  indexing = 1;
  indexAt = SDL_GetTicks();
  pthread_mutex_unlock(&lock);
  r->opening = 1;
  S.r = r;
  S.file = ((SpOpen)dlsym(S.lib, "sp_open_v2"))(read_part, NULL);
  r->ok = S.file != NULL;
  report(r, S.why());
  if (S.file)
    film_at();
  int same = current(r);
  pthread_mutex_lock(&lock);
  indexing = 0;
  if (missed != r->film)
    misses = 0;
  missed = r->film;
  if (!S.file && same && (sp_index_never(r->limit, r->fail) || ++misses >= SP_OPEN_TRIES))
    hopeless = r->film;
  pthread_mutex_unlock(&lock);
  r->opening = r->ok = r->calls = r->bytes = r->limit = r->fail = 0;
  r->start = SDL_GetTicks();
  return S.file != NULL;
}
static void film_picture(Request *r) {
  int mb = plat_mem_free_mb(), need = S.need(S.file) + SP_LEAVE_MB;
  if (!sp_memory_ok(mb, need)) {
    seek_preview_note("mem", "preview skipped: %d MB free, this film needs %d MB", mb, need);
    return;
  }
  S.r = r;
  r->ok = S.frame(S.file, r->second, r->rgb);
  if (r->ok && !S.at[0])
    film_at();
  report(r, S.why());
}
static void *worker(void *opaque) {
  Request *r = opaque;
  plat_thread_background(15);
  if (current(r)) { /* (else another second is wanted by now: the film stays open for it) */
    int open = film_open(r);
    if (open && r->second >= 0 && current(r))
      film_picture(r);
    if (!open || (r->fail && r->limit != SP_LIM_TIME))
      film_close(); /* (a link that no longer answers is asked of the addon again) */
    else if (r->fail)
      S.at[0] = 0; /* (too slow: a long film's index is kept, and only the address is asked for again) */
  }
  free(r->url);
  r->url = NULL;
  pthread_mutex_lock(&lock);
  if (r->film != film) { /* (closed meanwhile: seek_preview_end left it to this thread) */
    pthread_mutex_unlock(&lock);
    film_close();
    pthread_mutex_lock(&lock);
  }
  busy = 0;
  if (generation == r->generation && r->second >= 0)
    ready = r;
  else
    free(r);
  pthread_mutex_unlock(&lock);
  return NULL;
}
static void launch(const char *url, int second) {
  Request *r = calloc(1, sizeof *r);
  if (!r || !(r->url = strdup(url))) {
    free(r);
    return;
  }
  r->generation = generation;
  r->film = film;
  r->second = second;
  r->start = SDL_GetTicks();
  pthread_mutex_lock(&lock);
  busy = second < 0 ? 2 : 1;
  pthread_mutex_unlock(&lock);
  pthread_t th;
  if (!pthread_create(&th, NULL, worker, r))
    pthread_detach(th);
  else {
    pthread_mutex_lock(&lock);
    busy = 0;
    pthread_mutex_unlock(&lock);
    free(r->url);
    free(r);
  }
}
static int running(void) {
  pthread_mutex_lock(&lock);
  int b = busy;
  pthread_mutex_unlock(&lock);
  return b;
}
static int by_http(const char *url) {
  return !strncmp(url, "https://", 8) || !strncmp(url, "http://", 7);
}

static void invalidate(void) {
  pthread_mutex_lock(&lock);
  generation++;
  free(ready);
  ready = NULL;
  pthread_mutex_unlock(&lock);
}
void seek_preview_clear(void) {
  if (target < 0)
    return;
  invalidate();
  target = attempted = shown = -1;
  if (texture)
    gfx_tex_free(texture);
  texture = 0;
}

void seek_preview_end(void) {
  pthread_mutex_lock(&lock);
  film++;
  int b = busy; /* (then the worker closes it) */
  pthread_mutex_unlock(&lock);
  warmed = 0;
  if (!b)
    film_close();
}
void seek_preview_warm(const char *url) {
  if (warmed || !url || !by_http(url) || !seek_preview_available() || running())
    return;
  warmed = 1;
  launch(url, -1);
}

unsigned seek_preview(const char *url, double seconds) {
  if (!url || !isfinite(seconds) || seconds < 0 || seconds > 86400 || !seek_preview_available())
    return 0;
  if (!by_http(url)) {
    seek_preview_note("scheme", "preview skipped: the stream is not an http(s) address");
    return 0;
  }
  int second = (int)seconds;
  Uint32 now = SDL_GetTicks();
  if (target != second) {
    invalidate();
    target = second;
    attempted = -1;
    changed = now;
  }
  if (shown == target)
    return texture;
  pthread_mutex_lock(&lock);
  Request *done = ready;
  ready = NULL;
  int waiting = busy || hopeless == film;
  pthread_mutex_unlock(&lock);
  if (done) {
    if (done->ok && done->second == target) {
      if (texture)
        gfx_tex_free(texture);
      texture = gfx_tex_create(done->rgb, SP_WIDTH, SP_HEIGHT, 3, 1);
      shown = texture ? target : -1;
      shownAt = SDL_GetTicks();
    }
    free(done);
    return shown == target ? texture : 0;
  }
  if (waiting || attempted == target || now - changed < 140 || (launched && now - launched < 500))
    return 0;
  attempted = target;
  launched = now;
  launch(url, second);
  return 0;
}

int seek_preview_wait(double seconds, double late) {
  if (target != (int)seconds)
    return 0; /* (no place on the screen asked for it) */
  if (shown == target)
    return late < SP_WAIT_S && SDL_GetTicks() - shownAt < SP_SHOW_MS;
  int begun = attempted == target;
  pthread_mutex_lock(&lock);
  int working = busy, coming = begun ? (ready ? ready->ok : busy == 1) : busy != 2 && hopeless != film;
  /* (a long index: the picture would not come in time) */
  coming = coming && !(indexing && SDL_GetTicks() - indexAt >= SP_WAIT_S * 1000);
  pthread_mutex_unlock(&lock);
  if (coming && late < SP_WAIT_S)
    return 1;
  if (coming && begun)
    seek_preview_note("late", "preview at %d s came too late for its seek: not shown %u ms after it was begun", target,
                      (unsigned)(SDL_GetTicks() - launched));
  else if (!begun && working)
    seek_preview_note("late", "preview at %d s not begun before its seek: earlier work was still going on", target);
  return 0;
}
#endif
