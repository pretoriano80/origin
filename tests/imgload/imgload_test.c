/* A picture that failed, or whose colours were asked for late, still arrives, and one is never loaded twice at once
   (see run.sh). */
#include <SDL2/SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
static _Atomic long fakeMs = 1000;
static int fake_clock(clockid_t c, struct timespec *t) {
  (void)c;
  long ms = fakeMs;
  t->tv_sec = ms / 1000;
  t->tv_nsec = (ms % 1000) * 1000000L;
  return 0;
}
#define clock_gettime fake_clock
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "ui/img.c"
#undef clock_gettime

/* ---- what stands in ---- */
const char *store_get(const char *k, const char *d) {
  (void)k;
  return d;
}
static unsigned char *png;
static int pngLen;
static _Atomic int netStatus, asked; /* 200: the picture; anything else: that status and no body */
static _Atomic int held, inNet, mostNet; /* held: no answer comes; how many wait for one at once */
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs) {
  (void)url;
  (void)timeoutMs;
  asked++;
  int in = ++inNet;
  if (in > mostNet)
    mostNet = in;
  while (held)
    usleep(200);
  inNet--;
  *status = netStatus;
  *len = 0;
  if (*status != 200)
    return NULL;
  unsigned char *b = malloc((size_t)pngLen);
  memcpy(b, png, (size_t)pngLen);
  *len = (size_t)pngLen;
  return b;
}
void net_keep_this_thread(void) {}
int cache_file(const char *k, long a, char *p, size_t n) {
  (void)k, (void)a, (void)p, (void)n;
  return 0;
}
int cache_known(const char *k, long a) {
  (void)k, (void)a;
  return 0;
}
unsigned char *cache_read(const char *k, long a, size_t *l) {
  (void)k, (void)a;
  *l = 0;
  return NULL;
}
void cache_write(const char *k, const unsigned char *d, size_t l) {
  (void)k, (void)d, (void)l;
}
void fill_dev_decode_delay(void) {}
unsigned char *jpeg_scaled_rgba(const unsigned char *d, size_t l, float s, int *w, int *h) {
  (void)d, (void)l, (void)s, (void)w, (void)h;
  return NULL;
}
Uint64 SDLCALL SDL_GetPerformanceCounter(void) {
  return 0;
}
Uint64 SDLCALL SDL_GetPerformanceFrequency(void) {
  return 1000;
}
static GLuint texN;
GLuint gfx_tex_create(const unsigned char *p, int w, int h, int c, int l) {
  (void)p, (void)w, (void)h, (void)c, (void)l;
  return ++texN;
}
void gfx_tex_update(GLuint t, const unsigned char *p, int x, int y, int w, int h, int c) {
  (void)t, (void)p, (void)x, (void)y, (void)w, (void)h, (void)c;
}
void gfx_tex_recycle(GLuint t, int w, int h, int c, int l) {
  (void)t, (void)w, (void)h, (void)c, (void)l;
}
void gfx_tex_fade_in(GLuint t) {
  (void)t;
}
void gfx_tex_set_corner(GLuint t, float r) {
  (void)t, (void)r;
}
int gfx_etc_caps(void) {
  return 0;
}
GLuint gfx_ctex_create(int f, const unsigned char *d, int w, int h) {
  (void)f, (void)d, (void)w, (void)h;
  return ++texN;
}
void gfx_ctex_update(GLuint t, int f, const unsigned char *b, int y, int w, int r) {
  (void)t, (void)f, (void)b, (void)y, (void)w, (void)r;
}
void gfx_pool_clear(void) {}
const char *plat_asset_dir(void) {
  return "/nowhere";
}
int plat_mem_total_mb(void) {
  return 0;
}
void plat_thread_background(int n) {
  (void)n;
}
int WebPGetInfo(const uint8_t *d, size_t l, int *w, int *h) {
  (void)d, (void)l, (void)w, (void)h;
  return 0;
}
int WebPInitDecoderConfigInternal(WebPDecoderConfig *c, int v) {
  (void)c, (void)v;
  return 0;
}
VP8StatusCode WebPDecode(const uint8_t *d, size_t l, WebPDecoderConfig *c) {
  (void)d, (void)l, (void)c;
  return VP8_STATUS_INVALID_PARAM;
}
uint8_t *WebPDecodeRGBA(const uint8_t *d, size_t l, int *w, int *h) {
  (void)d, (void)l, (void)w, (void)h;
  return NULL;
}
void WebPFreeDecBuffer(WebPDecBuffer *b) {
  (void)b;
}

/* ---- the test ---- */
static int bad;
#define CHECK(c)                                      \
  do {                                                \
    if (!(c)) {                                       \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      bad = 1;                                        \
    }                                                 \
  } while (0)
static int resting(void) { /* nothing queued, no worker at work */
  int q, w, b = 0;
  img_queue_stats(&q, &w);
  pthread_mutex_lock(&mu);
  for (int i = 0; i < 8; i++)
    b |= busy[i] != NULL;
  pthread_mutex_unlock(&mu);
  return !q && !b;
}
static void rest(void) {
  for (int i = 0; i < 5000 && !resting(); i++)
    usleep(1000);
  CHECK(resting());
}
/* asks for it once a second (on the clock that stands in) for s seconds, as a page that shows it does */
static GLuint show(const char *url, int s) {
  GLuint t = 0;
  for (int i = 0; i < s; i++) {
    fakeMs += 1000;
    img_frame();
    t = img_get(url, 64, 64, NULL);
    rest();
    img_pump();
  }
  return t;
}
/* a picture on the screen is read again for its colours, and its texture is let go meanwhile (the app sent to the back,
   or the memory guard): asked for once more, it is still one worker's */
static void twice(const char *url, int guard) {
  Palette p;
  CHECK(show(url, 3) != 0);
  for (int i = 0; i < 80 && guard; i++) { /* (over the guard's 1 MB) */
    char u[40];
    snprintf(u, sizeof u, "http://h/fill%d", i);
    CHECK(show(u, 3) != 0);
  }
  held = 1;
  mostNet = 0;
  img_palette(url, 64, 64, 0, &p);
  for (int i = 0; i < 5000 && !inNet; i++)
    usleep(200);
  CHECK(inNet == 1);
  if (guard)
    img_release_unused(1);
  else
    img_background();
  CHECK(!find(url, fnv(url))->tex);
  img_palette(url, 64, 64, 0, &p);
  usleep(30000);
  CHECK(mostNet == 1);
  held = 0;
  rest();
  CHECK(show(url, 3) != 0); /* (and it comes back) */
}
int main(void) {
  unsigned char px[64 * 64 * 4];
  for (int i = 0; i < 64 * 64; i++) {
    px[i * 4] = 200;
    px[i * 4 + 1] = 40;
    px[i * 4 + 2] = 40;
    px[i * 4 + 3] = 255;
  }
  png = stbi_write_png_to_mem(px, 64 * 4, 64, 64, 4, &pngLen);
  CHECK(img_init("/nowhere"));

  /* the colours asked for while the picture waits to go up: they come */
  netStatus = 200;
  img_frame();
  img_get("http://h/late", 64, 64, NULL);
  rest(); /* decoded, not uploaded: no img_pump yet */
  Palette p;
  int got = 0;
  for (int i = 0; i < 50 && !got; i++) {
    img_frame();
    got = img_palette("http://h/late", 64, 64, 0, &p);
    rest();
    img_pump();
  }
  CHECK(got == 1 && p.n > 0 && p.vibrant.ok);
  CHECK(img_get("http://h/late", 64, 64, NULL) != 0); /* (and it stays on the screen) */
  /* and asked for once it is up */
  CHECK(show("http://h/up", 3) != 0);
  got = 0;
  for (int i = 0; i < 50 && !got; i++) {
    img_frame();
    got = img_palette("http://h/up", 64, 64, 0, &p);
    rest();
    img_pump();
  }
  CHECK(got == 1);
  int n = asked; /* (not loaded over and over once they are known) */
  for (int i = 0; i < 20; i++)
    img_palette("http://h/up", 64, 64, 0, &p);
  rest();
  CHECK(asked == n);

  twice("http://h/back", 0);
  twice("http://h/guard", 1);

  /* the network goes for three minutes with a picture on the screen: it comes in the minute after */
  netStatus = 0;
  CHECK(show("http://h/away", 180) == 0);
  netStatus = 200;
  CHECK(show("http://h/away", 65) != 0);
  /* a server that says no: six tries and no more; one that says there is no such picture: one */
  netStatus = 403;
  asked = 0;
  CHECK(show("http://h/no", 400) == 0);
  CHECK(asked == 6);
  netStatus = 404;
  asked = 0;
  CHECK(show("http://h/gone", 400) == 0);
  CHECK(asked == 1);
  puts(bad ? "imgload: FAILED" : "imgload: ok");
  return bad;
}
