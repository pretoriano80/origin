/* The header proxy (core/hproxy.c) and HLS, over sockets: a server that answers "Range: bytes=0-" with 206 (FFmpeg's
   HTTP reader sends it on every first request, and web servers do answer it so for a playlist that is a file) must not
   get its playlist past the rewrite, or the segments are asked of the proxy itself. A part of a playlist, and anything
   that is not one, keep their 206. Built and run by tests/hlsrw/run.sh. */
#include "../../src/core/net.c"
#include "core/hproxy.h"
#include "core/usb.h"
#include "core/usenet.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
int usb_drive(UsbDrive *d) { /* (the Debrid cache is off here) */
  (void)d;
  return 0;
}
void usb_cache_root(char *out, size_t cap, const char *mnt) {
  snprintf(out, cap, "%s/cache", mnt);
}

/* ---- what the code under test takes from the rest of the app ---- */
unsigned SDL_GetTicks(void) {
  return (unsigned)ms_now();
}
void SDL_Delay(unsigned ms) {
  usleep(ms * 1000);
}
char *SDL_GetBasePath(void) {
  return NULL;
}
void SDL_free(void *p) {
  free(p);
}
const char *plat_device_name(void) {
  return "test";
}
int plat_mem_free_mb(void) {
  return 600;
}
int plat_mem_total_mb(void) {
  return 2048;
}
void plat_thread_background(int level) {
  (void)level;
}
int plat_random(void *p, int n) {
  memset(p, 7, (size_t)n);
  return 1;
}
const char *update_current(void) {
  return "0";
}
const char *store_get(const char *key, const char *def) {
  (void)key;
  return def;
}
void usenet_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx) {
  (void)req;
  (void)snd;
  (void)ctx;
}

static int fails;
static void verdict(const char *what, int ok) {
  printf("  %s: %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}

/* ---- the source: it wants the header, and honours ranges ---- */
static const char LIST[] = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nseg0.ts\n#EXT-X-ENDLIST\n";
static const char SEG[] = "the bytes of a segment";
static void *source_main(void *a) {
  int s = (int)(intptr_t)a;
  for (;;) {
    int fd = accept(s, NULL, NULL);
    if (fd < 0)
      continue;
    char req[4096];
    size_t got = 0;
    ssize_t k;
    req[0] = 0;
    while (got < sizeof req - 1 && !strstr(req, "\r\n\r\n") && (k = recv(fd, req + got, sizeof req - 1 - got, 0)) > 0)
      req[got += (size_t)k] = 0;
    const char *body = strstr(req, "/v/list.m3u8") ? LIST : strstr(req, "/v/seg0.ts") ? SEG : "";
    long n = (long)strlen(body), from = 0, to = n - 1;
    const char *rg = strcasestr(req, "range: bytes=");
    if (rg)
      sscanf(rg + 13, "%ld-%ld", &from, &to);
    if (to > n - 1)
      to = n - 1;
    char h[400];
    int hn;
    if (!strstr(req, "X-Pass: 1") || !n)
      hn = snprintf(h, sizeof h, "HTTP/1.1 403 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"), n = 0, to = -1;
    else if (rg)
      hn = snprintf(h, sizeof h,
                    "HTTP/1.1 206 Partial Content\r\nContent-Type: text/plain\r\nContent-Range: bytes %ld-%ld/%ld\r\n"
                    "Content-Length: %ld\r\nConnection: close\r\n\r\n",
                    from, to, n, to - from + 1);
    else
      hn = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n", n);
    send(fd, h, (size_t)hn, 0);
    if (to >= from)
      send(fd, body + from, (size_t)(to - from + 1), 0);
    close(fd);
  }
  return NULL;
}
static int listen_any(int *port) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t al = sizeof a;
  if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 8) || getsockname(s, (struct sockaddr *)&a, &al))
    return -1;
  *port = ntohs(a.sin_port);
  return s;
}
/* what the player gets for url: the status, the head and the body in out */
static int ask(const char *url, const char *range, char *out, size_t cap) {
  int port, st = 0;
  char path[2000];
  out[0] = 0;
  if (sscanf(url, "http://127.0.0.1:%d%1999s", &port, path) != 2)
    return 0;
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons((unsigned short)port);
  if (connect(s, (struct sockaddr *)&a, sizeof a)) {
    close(s);
    return 0;
  }
  char req[2200];
  int k = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: x\r\n%s%s%s\r\n", path, range ? "Range: " : "",
                   range ? range : "", range ? "\r\n" : "");
  send(s, req, (size_t)k, 0);
  size_t got = 0;
  ssize_t r;
  while (got < cap - 1 && (r = recv(s, out + got, cap - 1 - got, 0)) > 0)
    got += (size_t)r;
  out[got] = 0;
  close(s);
  sscanf(out, "HTTP/1.1 %d", &st);
  return st;
}
/* the playlist came rewritten: whole, its length its own, its segment a local address (copied into seg) */
static int rewritten(const char *ans, char *seg, size_t cap) {
  const char *body = strstr(ans, "\r\n\r\n"), *cl = strcasestr(ans, "content-length:"), *u;
  if (!body || !cl || strcasestr(ans, "content-range:") || atol(cl + 15) != (long)strlen(body + 4))
    return 0;
  if (!(u = strstr(body, "http://127.0.0.1:")) || !strstr(u, "/u/"))
    return 0;
  snprintf(seg, cap, "%.*s", (int)strcspn(u, "\n"), u);
  return 1;
}

int main(void) {
  printf("HLS through the header proxy\n");
  int sp, s = listen_any(&sp);
  pthread_t t;
  if (s < 0 || !net_init(NULL) || pthread_create(&t, NULL, source_main, (void *)(intptr_t)s)) {
    printf("could not start\n");
    return 1;
  }
  char url[200], local[600], ans[4096], seg[2100] = "";
  snprintf(url, sizeof url, "http://127.0.0.1:%d/v/list.m3u8", sp);
  verdict("the stream has a local address", hproxy_url(url, "X-Pass: 1", "", local, sizeof local));
  verdict("a playlist asked plainly is rewritten",
          ask(local, NULL, ans, sizeof ans) == 200 && rewritten(ans, seg, sizeof seg));
  seg[0] = 0;
  verdict("one asked with \"Range: bytes=0-\" and answered 206 is too",
          ask(local, "bytes=0-", ans, sizeof ans) == 200 && rewritten(ans, seg, sizeof seg));
  verdict("its segment comes, with the stream's headers, and keeps its 206",
          seg[0] && ask(seg, "bytes=0-", ans, sizeof ans) == 206 && strstr(ans, SEG) &&
              strcasestr(ans, "content-range:"));
  verdict("a part of a playlist is passed on as it is",
          ask(local, "bytes=0-9", ans, sizeof ans) == 206 && strstr(ans, "\r\n\r\n#EXTM3U\n#E") && !strstr(ans, "/u/"));
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
