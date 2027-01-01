/* The header proxy (core/hproxy.c) and HLS, over sockets: a server that answers "Range: bytes=0-" with 206 (FFmpeg's
   HTTP reader sends it on every first request, and web servers do answer it so for a playlist that is a file) must not
   get its playlist past the rewrite, or the segments are asked of the proxy itself. A part of a playlist, and anything
   that is not one, keep their 206. The cookies the servers set go along with the stream's later requests, and with no
   other's. Built and run by tests/hlsrw/run.sh. */
#include "../../src/core/net.c"
#include "core/hproxy.h"
#include "core/hlsrw.h"
#include "core/usb.h"
#include "core/usenet.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <zlib.h>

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
void lf_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx) {
  (void)req;
  (void)snd;
  (void)ctx;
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

/* ---- the source: it wants the header, and honours ranges. /l/ wants a login; /l/away sends to another host, which
   notes whether the login came along ---- */
static int srcPort;
static volatile int awayAsked, awayLogin;
static const char LIST[] = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nseg0.ts\n#EXT-X-ENDLIST\n";
static const char SEG[] = "the bytes of a segment";
/* what the source was last asked: how many Cookie lines, the first one's value, and the head as it came */
static int nCookie;
static char cookie[600], lastReq[4096];
static void note(const char *req) {
  snprintf(lastReq, sizeof lastReq, "%s", req);
  nCookie = 0;
  cookie[0] = 0;
  for (const char *p = req; (p = strcasestr(p, "\r\ncookie:")); p += 9)
    if (!nCookie++)
      snprintf(cookie, sizeof cookie, "%.*s", (int)strcspn(p + 10, "\r"), p + 10);
}
/* /c/...: the places that set and want cookies; its whole answer into out, 0 for another place */
static size_t cookie_answer(const char *req, char *out, size_t cap) {
  if (strncmp(req, "GET /c/", 7))
    return 0;
  static const char list[] = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-KEY:METHOD=AES-128, URI=\"key\"\n#EXTINF:6,\n"
                             "seg.ts\n#EXT-X-ENDLIST\n";
  if (!strncmp(req, "GET /c/list", 11))
    return (size_t)snprintf(out, cap,
                            "HTTP/1.1 200 OK\r\nContent-Type: application/x-mpegurl\r\nSet-Cookie: tok=abc; Path=/c\r\n"
                            "Set-Cookie: mine=theirs; Path=/\r\nSet-Cookie: deep=1; Path=/c/deeper\r\n"
                            "Set-Cookie: far=1; Domain=else.test\r\nSet-Cookie: past=1; Max-Age=0\r\n"
                            "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                            sizeof list - 1, list);
  if (!strncmp(req, "GET /c/hop", 10))
    return (size_t)snprintf(out, cap,
                            "HTTP/1.1 302 Found\r\nLocation: /c/film\r\nSet-Cookie: hop=1; Path=/\r\n"
                            "Content-Length: 0\r\nConnection: close\r\n\r\n");
  if (!strncmp(req, "GET /c/packed", 13)) {
    unsigned char z[400];
    z_stream s;
    memset(&s, 0, sizeof s);
    deflateInit2(&s, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    s.next_in = (Bytef *)list;
    s.avail_in = sizeof list - 1;
    s.next_out = z;
    s.avail_out = sizeof z;
    deflate(&s, Z_FINISH);
    deflateEnd(&s);
    int k = snprintf(out, cap,
                     "HTTP/1.1 200 OK\r\nContent-Type: application/x-mpegurl\r\nContent-Encoding: gzip\r\n"
                     "Content-Length: %lu\r\nConnection: close\r\n\r\n",
                     (unsigned long)s.total_out);
    memcpy(out + k, z, s.total_out);
    return (size_t)k + s.total_out;
  }
  return (size_t)snprintf(out, cap, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\nfilm");
}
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
    note(req);
    char c[2000];
    size_t cn = cookie_answer(req, c, sizeof c);
    if (cn) {
      send(fd, c, cn, 0);
      close(fd);
      continue;
    }
    const char *body = strstr(req, "/v/list.m3u8") ? LIST : strstr(req, "/v/seg0.ts") ? SEG : "";
    long n = (long)strlen(body), from = 0, to = n - 1;
    const char *rg = strcasestr(req, "range: bytes=");
    if (rg)
      sscanf(rg + 13, "%ld-%ld", &from, &to);
    if (to > n - 1)
      to = n - 1;
    char h[400];
    int hn;
    if (strstr(req, " /away.ts")) {
      awayAsked = 1;
      awayLogin = strcasestr(req, "authorization:") != NULL;
    }
    if (strstr(req, " /l/")) {
      int in = strstr(req, "Authorization: Basic dTpwIHc=\r\n") != NULL;
      if (in && strstr(req, " /l/away"))
        hn = snprintf(h, sizeof h,
                      "HTTP/1.1 302 Found\r\nLocation: http://localhost:%d/away.ts\r\nContent-Length: 0\r\nConnection: "
                      "close\r\n\r\n",
                      srcPort);
      else
        hn = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
                      in ? "200 OK" : "401 No", in ? 5 : 0, in ? "hello" : "");
      to = -1;
    } else if (!strstr(req, "X-Pass: 1") || !n)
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

static int has(const char *pair) { /* that cookie came, whole */
  size_t n = strlen(pair);
  for (const char *p = cookie; (p = strstr(p, pair)); p += n)
    if ((p == cookie || p[-1] == ' ') && (!p[n] || p[n] == ';'))
      return 1;
  return 0;
}
static int local_in(const char *ans, const char *before, char *out,
                    size_t cap) { /* the local address after that text */
  const char *p = strstr(ans, before);
  snprintf(out, cap, "%.*s", p ? (int)strcspn(p + strlen(before), "\"\r\n") : 0, p ? p + strlen(before) : "");
  return !strncmp(out, "http://127.0.0.1:", 17);
}
static void cookies(int sp) {
  char url[200], list[600], other[600], film[600], ans[4096], key[2100] = "", seg[2100] = "", away[2100];
  unsigned id = 0;
  snprintf(url, sizeof url, "http://127.0.0.1:%d/c/list.m3u8", sp);
  hproxy_url(url, "Cookie: mine=1; empty=; q=\"a b\"\nReferer: http://r.test/\n", "", list, sizeof list);
  verdict("a playlist that sets cookies comes, asked with the addon's own",
          ask(list, NULL, ans, sizeof ans) == 200 && nCookie == 1 && has("mine=1") && has("empty=") &&
              has("q=\"a b\"") && !has("tok=abc") && strstr(lastReq, "Referer: http://r.test/"));
  verdict("its key and its segment are local",
          local_in(ans, "URI=\"", key, sizeof key) && local_in(ans, "#EXTINF:6,\n", seg, sizeof seg));
  int k = ask(key, NULL, ans, sizeof ans) == 200 && nCookie == 1 && has("tok=abc") && has("mine=1");
  verdict("both are asked with the playlist's cookie and the addon's, in one line",
          k && ask(seg, NULL, ans, sizeof ans) == 200 && nCookie == 1 && has("tok=abc") && has("mine=1"));
  verdict("the addon's keeps its value, though the server set one so named", !has("mine=theirs"));
  verdict("a cookie for another path, another site, or past its date stays behind",
          !strstr(cookie, "deep") && !strstr(cookie, "far") && !strstr(cookie, "past"));
  sscanf(strstr(list, "/s/"), "/s/%u", &id);
  char abs[200];
  snprintf(abs, sizeof abs, "http://localhost:%d/c/seg.ts", sp);
  hls_local(atoi(list + 17), id, abs, away, sizeof away);
  verdict("another host the playlist names gets none", ask(away, NULL, ans, sizeof ans) == 200 && !nCookie);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/c/film?2", sp);
  hproxy_url(url, "X: 1\n", "", other, sizeof other);
  verdict("nor does another stream of the same server", ask(other, NULL, ans, sizeof ans) == 200 && !nCookie);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/c/hop", sp);
  hproxy_url(url, "X: 1\n", "", film, sizeof film);
  verdict("a cookie set by a redirect is there where it leads",
          ask(film, NULL, ans, sizeof ans) == 200 && strstr(lastReq, "GET /c/film ") && nCookie == 1 && has("hop=1"));
  hproxy_player_closed();
  verdict("the player closed: the servers' cookies are gone, the addon's is not",
          ask(seg, NULL, ans, sizeof ans) == 200 && nCookie == 1 && has("mine=1") && !has("tok=abc"));
  char *own = own_cookies("https://u:p@a.test:8443/x", "X: 1\ncookie: a=b=c; __Host-s=1\n");
  verdict("an https stream's own cookies are for its host, and for https only",
          own && !strcmp(own, "a.test\tFALSE\t/\tTRUE\t0\ta\tb=c\na.test\tFALSE\t/\tTRUE\t0\t__Host-s\t1\n"));
  free(own);
  verdict("one that is no name=value stays the header it is", !own_cookies("https://a.test/", "Cookie: a=b; c\n"));

  char big[SB_HDRS_MAX], end[64];
  memset(big, 'a', sizeof big);
  memcpy(big, "Authorization: ", 15);
  strcpy(big + 1700, "\nAccept-Encoding: gzip, br\nX-Last: yes\n");
  snprintf(url, sizeof url, "http://127.0.0.1:%d/c/packed.m3u8", sp);
  hproxy_url(url, big, "", film, sizeof film);
  int st = ask(film, "bytes=0-", ans, sizeof ans);
  snprintf(end, sizeof end, "a\r\nAccept-Encoding: identity\r\nX-Last: yes\r\n");
  const char *au = strstr(lastReq, "Authorization: ");
  verdict("1,700 bytes of headers arrive whole, the ones after them and the Range too",
          au && strcspn(au, "\r") == 1700 && strstr(au, end) && strstr(lastReq, "Range: bytes=0-\r\n"));
  verdict("a playlist sent packed is unpacked and rewritten", st == 200 && rewritten(ans, seg, sizeof seg));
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
  srcPort = sp;
  char bare[200], login[200];
  snprintf(url, sizeof url, "http://u:p%%20w@127.0.0.1:%d/l/ch", sp);
  verdict("a channel with its login in the address plays", hls_url_login(url, bare, sizeof bare, login, sizeof login) &&
                                                               hproxy_url(bare, login, NULL, local, sizeof local) &&
                                                               ask(local, NULL, ans, sizeof ans) == 200 &&
                                                               strstr(ans, "\r\n\r\nhello"));
  verdict("and is refused without it",
          hproxy_url(bare, "", NULL, local, sizeof local) && ask(local, NULL, ans, sizeof ans) == 401);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/l/away", sp);
  hproxy_url(url, login, NULL, local, sizeof local);
  ask(local, NULL, ans, sizeof ans);
  verdict("sent on to another host, the login stays behind", awayAsked && !awayLogin);
  snprintf(url, sizeof url, "http://127.0.0.1:%d/v/list.m3u8", sp);
  hproxy_url(url, "X-Pass: 1", "", local, sizeof local);
  verdict("a part of a playlist is passed on as it is",
          ask(local, "bytes=0-9", ans, sizeof ans) == 206 && strstr(ans, "\r\n\r\n#EXTM3U\n#E") && !strstr(ans, "/u/"));
  cookies(sp);
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
