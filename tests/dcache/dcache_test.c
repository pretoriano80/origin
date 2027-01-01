/* A Debrid film read ahead of the player (core/dcache.c), over sockets: the server here gives the file at a chosen
   speed, cuts connections, refuses, or brings another file. Every byte the "player" gets is checked. */
#include "../../src/core/net.c"
#include "core/dcache.h"
#include "core/debuglog.h"
#include "core/hproxy.h"
#include "core/usb.h"
#include "core/usenet.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
static char mnt[256];
static const char *capMb = "0";
int usb_drive(UsbDrive *d) {
  memset(d, 0, sizeof *d);
  snprintf(d->mnt, sizeof d->mnt, "%s", mnt);
  snprintf(d->id, sizeof d->id, "drv");
  return mnt[0] != 0;
}
void usb_cache_root(char *out, size_t cap, const char *m) {
  snprintf(out, cap, "%s/cache", m);
}
const char *store_get(const char *key, const char *def) {
  if (!strcmp(key, "debugLogs"))
    return getenv("SAY") ? "true" : "false";
  return !strcmp(key, "debridCacheMax_drv") ? capMb : def;
}
static volatile int syncMs, memMb = 800;
int slow_sync(int fd) {
  (void)fd;
  if (syncMs)
    usleep((unsigned)syncMs * 1000);
  return 0;
}
int plat_mem_free_mb(void) {
  return memMb;
}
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
  fflush(stdout);
  fails += !ok;
}
static double t_now(void) {
  return ms_now() / 1000.0;
}

/* ---- the server. A path names the file: /f<seed>.mkv */
static volatile long long SIZE = 20000003, cutAfter; /* cutAfter: a connection dies after this many bytes */
static volatile int firstMs; /* the server's wait before each answer */
static volatile int oneLine; /* the speed is that of all connections together */
static pthread_mutex_t lineMu = PTHREAD_MUTEX_INITIALIZER;
static double lineAt;
static volatile int status, noRange, reqs, live; /* status: it refuses with this */
static volatile long mbs = 200; /* MB/s, for each connection */
static volatile long long sentB,
    freezeAt; /* freezeAt: a connection stays open and says no more after this many bytes */
static unsigned char byte_at(int seed, long long at) {
  unsigned x = (unsigned)(at >> 2) * 2654435761u + (unsigned)seed * 97u;
  return (unsigned char)(x >> ((at & 3) * 8));
}
static int gone_(int fd) {
  char c;
  return recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT) == 0;
}
static void *one(void *a) {
  int fd = (int)(intptr_t)a, seed = 0;
  int sb = 65536; /* (the rest of a file must not fit into the connection: it would arrive though nobody asks) */
  setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, sizeof sb);
  char rq[4096];
  size_t n = 0;
  ssize_t k;
  while (n < sizeof rq - 1 && (k = recv(fd, rq + n, sizeof rq - 1 - n, 0)) > 0) {
    n += (size_t)k;
    rq[n] = 0;
    if (strstr(rq, "\r\n\r\n"))
      break;
  }
  __atomic_add_fetch(&reqs, 1, __ATOMIC_RELAXED);
  __atomic_add_fetch(&live, 1, __ATOMIC_RELAXED);
  long long from = 0, to = SIZE - 1, sent = 0;
  const char *r = strcasestr(rq, "range: bytes="), *f = strstr(rq, "/f");
  if (f)
    seed = atoi(f + 2);
  char h[400];
  usleep((unsigned)firstMs * 1000);
  if (status) {
    snprintf(h, sizeof h, "HTTP/1.1 %d No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status);
    send(fd, h, strlen(h), MSG_NOSIGNAL);
  } else {
    if (r && !noRange) {
      sscanf(r + 13, "%lld-%lld", &from, &to);
      if (to >= SIZE)
        to = SIZE - 1;
      snprintf(
          h, sizeof h,
          "HTTP/1.1 206 P\r\nContent-Type: video/x-matroska\r\nETag: \"e\"\r\nContent-Range: bytes %lld-%lld/%lld\r\n"
          "Content-Length: %lld\r\nConnection: close\r\n\r\n",
          from, to, (long long)SIZE, to - from + 1);
    } else
      snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n", to + 1);
    send(fd, h, strlen(h), MSG_NOSIGNAL);
    unsigned char b[16384];
    double t0 = t_now();
    for (long long at = from; at <= to;) {
      size_t m = to - at + 1 < (long long)sizeof b ? (size_t)(to - at + 1) : sizeof b;
      for (size_t i = 0; i < m; i++)
        b[i] = byte_at(seed, at + (long long)i);
      for (int i = 0; freezeAt && sent > freezeAt && i < 200 && !gone_(fd); i++)
        usleep(100000);
      if ((freezeAt && sent > freezeAt) || (cutAfter && sent > cutAfter) || send(fd, b, m, MSG_NOSIGNAL) != (ssize_t)m)
        break;
      at += (long long)m;
      sent += (long long)m;
      __atomic_add_fetch(&sentB, (long long)m, __ATOMIC_RELAXED);
      double due = (double)sent / (mbs * 1e6) - (t_now() - t0);
      if (oneLine) {
        pthread_mutex_lock(&lineMu);
        lineAt = (lineAt > t_now() ? lineAt : t_now()) + (double)m / (mbs * 1e6);
        due = lineAt - t_now();
        pthread_mutex_unlock(&lineMu);
      }
      if (due > 0.002)
        usleep((unsigned)(due * 1e6));
    }
  }
  shutdown(fd, SHUT_WR);
  close(fd);
  __atomic_sub_fetch(&live, 1, __ATOMIC_RELAXED);
  return NULL;
}
static void *server(void *a) {
  for (;;) {
    int fd = accept((int)(intptr_t)a, NULL, NULL);
    pthread_t t;
    if (fd >= 0 && !pthread_create(&t, NULL, one, (void *)(intptr_t)fd))
      pthread_detach(t);
  }
  return NULL;
}
static int sport;
static void server_start(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  socklen_t l = sizeof a;
  bind(s, (struct sockaddr *)&a, sizeof a);
  listen(s, 32);
  getsockname(s, (struct sockaddr *)&a, &l);
  sport = ntohs(a.sin_port);
  pthread_t t;
  pthread_create(&t, NULL, server, (void *)(intptr_t)s);
}

/* ---- the player */
typedef struct {
  int fd, seed, status;
  long long at, len; /* the next byte; the answer's length */
  char head[4096];
} Player;
static void film(int mode, int seed, const char *id, double size, char *u, size_t cap) {
  char up[200];
  snprintf(up, sizeof up, "http://127.0.0.1:%d/f%d.mkv", sport, seed);
  hproxy_url_ex(up, "", "", mode, id, size, u, cap);
}
static Player ask(const char *u, int seed, const char *range) {
  Player p = { -1, seed, 0, 0, 0, "" };
  int port = 0;
  sscanf(u, "http://127.0.0.1:%d", &port);
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
  a.sin_port = htons((unsigned short)port);
  p.fd = socket(AF_INET, SOCK_STREAM, 0);
  int rb = 65536;
  setsockopt(p.fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb);
  struct timeval tv = { 20, 0 };
  setsockopt(p.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  if (connect(p.fd, (struct sockaddr *)&a, sizeof a))
    return p;
  char q[600];
  snprintf(q, sizeof q, "GET %s HTTP/1.1\r\nHost: x\r\n%s%s%s\r\n", strchr(u + 8, '/'), range ? "Range: bytes=" : "",
           range ? range : "", range ? "\r\n" : "");
  send(p.fd, q, strlen(q), MSG_NOSIGNAL);
  size_t n = 0;
  while (n < sizeof p.head - 1 && recv(p.fd, p.head + n, 1, 0) == 1)
    if (++n >= 4 && !memcmp(p.head + n - 4, "\r\n\r\n", 4))
      break;
  sscanf(p.head, "HTTP/1.1 %d", &p.status);
  const char *c = strcasestr(p.head, "content-range: bytes "), *l = strcasestr(p.head, "content-length: ");
  p.at = c ? atoll(c + 21) : 0;
  p.len = l ? atoll(l + 16) : -1;
  return p;
}
/* reads n bytes (-1: to the end); the bytes that were right before the first wrong one or the end */
static long long take(Player *p, long long n) {
  unsigned char b[32768];
  long long got = 0;
  while (n < 0 || got < n) {
    size_t w = n < 0 || n - got > (long long)sizeof b ? sizeof b : (size_t)(n - got);
    ssize_t k = recv(p->fd, b, w, 0);
    if (k <= 0)
      break;
    for (ssize_t i = 0; i < k; i++)
      if (b[i] != byte_at(p->seed, p->at + i)) {
        printf("    wrong byte at %lld\n", p->at + i);
        return -1;
      }
    p->at += k;
    got += k;
  }
  return got;
}
static void bye(Player *p) {
  close(p->fd);
  p->fd = -1;
}
static int part(const char *u, int seed, const char *range, long long from, long long len) {
  Player p = ask(u, seed, range);
  int ok = p.status == 206 && p.at == from && p.len == len && take(&p, -1) == len;
  bye(&p);
  return ok;
}
static int files(const char *ext) { /* in the persistent cache */
  char c[600];
  snprintf(c, sizeof c, "find %s/cache/debrid-persistent -name '%s' 2>/dev/null | wc -l", mnt, ext);
  FILE *f = popen(c, "r");
  int n = -1;
  if (fscanf(f, "%d", &n) != 1)
    n = -1;
  pclose(f);
  return n;
}
static int ready(long long bytes, double sec) { /* that much is ready ahead, within sec */
  DcState s;
  for (double t = t_now(); t_now() - t < sec; usleep(20000))
    if (dc_state(&s) && s.ahead >= bytes)
      return 1;
  return 0;
}
static int quiet(double sec) { /* no download runs any more: for 0.7 s, as one may follow another at once */
  double since = t_now();
  for (double t = since; t_now() - t < sec; usleep(20000)) {
    if (live)
      since = t_now();
    if (t_now() - since > 0.7)
      return 1;
  }
  return 0;
}
static void end(void) {
  hproxy_cache_playback_end();
  usleep(300000); /* (its threads let the folder go) */
}
typedef struct {
  const char *u;
  int seed, n, bad;
  unsigned rnd;
} Many;
static void *many(void *a) {
  Many *m = a;
  for (int i = 0; i < m->n; i++) {
    long long at = (long long)(rand_r(&m->rnd) % (unsigned)SIZE), len = 1 + rand_r(&m->rnd) % 700000;
    char r[80];
    if (at + len > SIZE)
      len = SIZE - at;
    snprintf(r, sizeof r, "%lld-%lld", at, at + len - 1);
    if (!part(m->u, m->seed, r, at, len)) {
      printf("    %s\n", r);
      m->bad++;
    }
  }
  return NULL;
}
#define MEGA 1000000LL
typedef struct {
  const char *u;
  const Player *p;
  int seed, bad, n, k;
} Ahead;
static void *ahead_reader(void *a) { /* 20 KB here and there, 3 to 7 MB ahead of the player, several a second */
  Ahead *m = a;
  while (m->p->at < SIZE - 8 * MEGA) {
    long long at = m->p->at + 3 * MEGA + 1100000 * m->k + 130000 * (m->n % 7);
    char r[80];
    snprintf(r, sizeof r, "%lld-%lld", at, at + 19999);
    m->bad += !part(m->u, m->seed, r, at, 20000);
    m->n++;
    usleep(150000);
  }
  return NULL;
}

int main(void) {
  char u[600], u2[600], c[600];
  setvbuf(stderr, NULL, _IOLBF, 0);
  char tmp[] = "/tmp/origin-dcache-test.XXXXXX";
  if (!mkdtemp(tmp))
    return 1;
  snprintf(mnt, sizeof mnt, "%s", tmp);
  snprintf(c, sizeof c, "%s/cache", mnt);
  mkdir(c, 0700);
  curl_global_init(CURL_GLOBAL_ALL);
  server_start();
  const int KEEP_ = HPROXY_CACHE_PERSISTENT;

  /* as a player opens a file: its start, its end, then on from a place */
  film(KEEP_, 1, "one", (double)SIZE, u, sizeof u);
  Player p = ask(u, 1, "0-");
  verdict("the head: 206, the size, the type", p.status == 206 && p.len == SIZE && strstr(p.head, "x-matroska") &&
                                                   strstr(p.head, "ETag: \"e\"") && strstr(p.head, "/20000003\r\n"));
  verdict("the start", take(&p, 300000) == 300000);
  bye(&p);
  verdict("the file's last bytes", part(u, 1, "-70000", SIZE - 70000, 70000));
  verdict("a part of it", part(u, 1, "5000001-5100000", 5000001, 100000));
  verdict("a few bytes", part(u, 1, "7-7", 7, 1));
  p = ask(u, 1, "20000003-");
  verdict("past the end: 416", p.status == 416);
  bye(&p);
  p = ask(u, 1, "4000000-");
  verdict("reading on from a place", take(&p, 2 * MEGA) == 2 * MEGA);
  /* paused: the player reads nothing more */
  verdict("paused: 8 MB ready ahead", ready(8 * MEGA, 6));
  verdict("and no further: the connection ends", quiet(15));
  long long before = sentB;
  usleep(700000);
  verdict("nothing more is asked", sentB == before);
  status = 503;
  double t0 = t_now();
  verdict("the network gone: what was ready plays on", take(&p, 7 * MEGA) == 7 * MEGA && t_now() - t0 < 3);
  status = 0;
  verdict("back: on to the end, every byte right", take(&p, -1) == SIZE - 13 * MEGA);
  bye(&p);
  end();
  int kept = files("*.pc");
  verdict("nearly all of it from there is on the drive", kept >= 58 && files(".*.tmp") == 0);
  /* a refreshed link to the same file */
  film(KEEP_, 1, "one", (double)SIZE, u, sizeof u);
  int r0 = reqs;
  p = ask(u, 1, "4300000-");
  verdict("again: from the drive", take(&p, 14 * MEGA) == 14 * MEGA);
  bye(&p);
  printf("    %d requests for it, %d pieces\n", reqs - r0, kept);
  verdict("with hardly a request", reqs - r0 <= 3);
  p = ask(u, 1, NULL);
  verdict("whole, no range: 200", p.status == 200 && p.len == SIZE && take(&p, -1) == SIZE);
  bye(&p);
  end();
  film(KEEP_, 1, "one", (double)SIZE, u, sizeof u);
  r0 = reqs;
  p = ask(u, 1, "0-");
  verdict("all of it, without the network", take(&p, -1) == SIZE && reqs == r0);
  bye(&p);
  end();
  p = ask(u, 1, "0-99");
  DcState st;
  verdict("a late request after leaving is only passed on", p.status == 206 && take(&p, -1) == 100 && !dc_state(&st));
  bye(&p);

  /* connections that die */
  cutAfter = 900000;
  film(KEEP_, 2, "two", (double)SIZE, u, sizeof u);
  p = ask(u, 2, "0-");
  verdict("a connection cut again and again", take(&p, -1) == SIZE);
  bye(&p);
  cutAfter = 0;
  end();

  /* a dead link, then a fresh one for the same file */
  film(KEEP_, 3, "three", (double)SIZE, u, sizeof u);
  p = ask(u, 3, "0-");
  take(&p, MEGA);
  verdict("8 MB ready, and its connection ended", ready(8 * MEGA, 15) && quiet(15));
  status = 403;
  long long g = take(&p, -1);
  printf("    %lld KB came\n", g >> 10);
  verdict("a dead link: what was ready, then the end", g >= 7 * MEGA && g < SIZE - MEGA);
  bye(&p);
  p = ask(u, 3, "15000000-");
  verdict("then its refusal is passed on", p.status == 403);
  bye(&p);
  status = 0;
  snprintf(c, sizeof c, "http://127.0.0.1:%d/f3.mkv?new", sport);
  hproxy_url_ex(c, "", "", KEEP_, "three", (double)SIZE, u2, sizeof u2);
  snprintf(c, sizeof c, "%lld-", 1 * MEGA + g);
  p = ask(u2, 3, c);
  verdict("a fresh link goes on from there", take(&p, -1) == SIZE - MEGA - g);
  bye(&p);
  end();

  /* what must not be kept */
  long long full = SIZE;
  int n0 = files("*.pc");
  SIZE = 300000;
  film(KEEP_, 4, "clip", (double)full, u, sizeof u);
  p = ask(u, 4, "0-");
  verdict("a notice clip is passed on", p.status == 206 && p.len == 300000 && take(&p, -1) == 300000);
  bye(&p);
  end();
  SIZE = full;
  noRange = 1;
  film(KEEP_, 5, "norange", (double)full, u, sizeof u);
  p = ask(u, 5, "0-");
  verdict("a server without parts is passed on", p.status == 200 && take(&p, -1) == SIZE);
  bye(&p);
  noRange = 0;
  end();
  verdict("neither is kept", files("*.pc") == n0);
  status = 404;
  film(KEEP_, 6, "gone", (double)full, u, sizeof u);
  t0 = t_now();
  p = ask(u, 6, "0-");
  verdict("a link that is dead from the start says so at once", p.status == 404 && t_now() - t0 < 1.5);
  bye(&p);
  status = 0;
  end();
  film(KEEP_, 1, "one", (double)full, u, sizeof u); /* same name, another file: nothing of the old one is mixed in */
  SIZE = 19000000;
  snprintf(c, sizeof c, "rm $(ls %s/cache/debrid-persistent/*/00040.pc)", mnt);
  verdict("(a piece is missing)", system(c) == 0);
  p = ask(u, 1, "9000000-");
  take(&p, -1);
  bye(&p);
  p = ask(u, 1, "0-");
  verdict("the file changed: passed on as it is now", p.len == SIZE && take(&p, -1) == SIZE);
  bye(&p);
  end();
  SIZE = full;

  /* a film held on its first picture has taken less than a piece: it is told which request plays */
  film(HPROXY_CACHE_MEMORY, 7, "held", (double)SIZE, u, sizeof u);
  mbs = 1; /* (a piece takes a quarter of a second) */
  p = ask(u, 7, "0-");
  take(&p, 1000);
  verdict("a little read is not the playback yet", !dc_state(&st));
  int told = 0; /* (either call may find it busy: asked on every frame, as the player does) */
  for (int i = 0; i < 20 && !told; i++, usleep(2000)) {
    dc_playing();
    told = dc_state(&st);
  }
  verdict("told so, it is", told && st.play < 1 << 18);
  mbs = 0;
  verdict("and read ahead", ready(2 * MEGA, 15));
  verdict("and all of it right", take(&p, -1) == SIZE - 1000);
  bye(&p);
  end();

  /* memory only */
  n0 = files("*.pc");
  film(HPROXY_CACHE_MEMORY, 7, "ram", (double)SIZE, u, sizeof u);
  p = ask(u, 7, "0-");
  take(&p, MEGA);
  verdict("no drive: memory filled ahead", ready(3 * MEGA, 5) && quiet(15) && dc_state(&st) && !st.usb && st.ramMb <= 4);
  verdict("and all of it right", take(&p, -1) == SIZE - MEGA);
  bye(&p);
  p = ask(u, 7, "2000000-");
  verdict("a step back", take(&p, 3 * MEGA) == 3 * MEGA);
  memMb = 100;
  verdict("the TV short of memory: it goes on with less", take(&p, -1) == SIZE - 5 * MEGA);
  memMb = 800;
  bye(&p);
  end();
  verdict("nothing written", files("*.pc") == n0);

  /* a drive that can't follow must not hold the film back */
  syncMs = 400; /* 0.6 MB/s */
  mbs = 10;
  film(KEEP_, 8, "slow", (double)SIZE, u, sizeof u);
  p = ask(u, 8, "0-");
  t0 = t_now();
  g = take(&p, -1);
  printf("    %.1f s for what the network brings in %.1f s\n", t_now() - t0, SIZE / 1e7);
  verdict("a slow drive does not slow the film", g == SIZE && t_now() - t0 < SIZE / 1e7 + 2);
  bye(&p);
  syncMs = 0;
  end();

  /* a seek while it reads ahead, on a slow line */
  mbs = 4;
  film(KEEP_, 9, "seek", (double)SIZE, u, sizeof u);
  p = ask(u, 9, "0-");
  take(&p, MEGA);
  Player q = ask(u, 9, "12000000-");
  t0 = t_now();
  verdict("a seek is answered at once", take(&q, 200000) == 200000 && t_now() - t0 < 1.0);
  bye(&p);
  take(&q, 2 * MEGA);
  verdict("the reading ahead moves there", dc_state(&st) && st.play > 12 * MEGA);
  mbs = 200;
  for (t0 = t_now(); t_now() - t0 < 5 && !(dc_state(&st) && st.play + st.ahead == SIZE);)
    usleep(20000);
  verdict("and fills up to the end", dc_state(&st) && st.play + st.ahead == SIZE);
  bye(&q);
  /* emptied from Settings while it plays */
  p = ask(u, 9, "1000000-");
  take(&p, MEGA);
  verdict("emptied while playing", hproxy_cache_clear_persistent("drv") == 1);
  verdict("it plays on", take(&p, -1) == SIZE - 2 * MEGA);
  bye(&p);
  end();
  usleep(300000);
  verdict("and is empty", files("*.pc") == 0);

  /* many at once, over memory and drive */
  film(KEEP_, 10, "many", (double)SIZE, u, sizeof u);
  p = ask(u, 10, "0-");
  take(&p, MEGA);
  Many m[5];
  pthread_t th[5];
  for (int i = 0; i < 5; i++) {
    m[i] = (Many){ u, 10, 12, 0, (unsigned)i + 1 };
    pthread_create(&th[i], NULL, many, &m[i]);
  }
  g = take(&p, -1);
  int bad = 0;
  for (int i = 0; i < 5; i++) {
    pthread_join(th[i], NULL);
    bad += m[i].bad;
  }
  verdict("60 parts asked for while it plays", !bad && g == SIZE - MEGA);
  bye(&p);
  end();

  /* the limit for all titles: 24 MB, and this one has nearly 20 */
  capMb = "24";
  film(KEEP_, 11, "next", (double)SIZE, u, sizeof u);
  p = ask(u, 11, "0-");
  verdict("another film", take(&p, -1) == SIZE);
  bye(&p);
  ready(1, 0.1);
  end();
  snprintf(c, sizeof c, "du -sb --apparent-size %s/cache/debrid-persistent | cut -f1", mnt);
  FILE *f = popen(c, "r");
  long long used = 0;
  if (fscanf(f, "%lld", &used) != 1)
    used = -1;
  pclose(f);
  printf("    %lld KB of %d\n", used >> 10, 24 << 10);
  verdict("under the limit: the finished one made room", used > 0 && used <= 24 << 20 && files("info") == 1);
  capMb = "6";
  film(KEEP_, 12, "small", (double)SIZE, u, sizeof u);
  p = ask(u, 12, "0-");
  verdict("a film larger than the limit plays through", take(&p, -1) == SIZE);
  bye(&p);
  end();
  verdict("and keeps its last part", files("*.pc") > 4 && files("*.pc") <= 24);
  capMb = "0";

  /* a connection that goes quiet and stays open: another takes over after 3 s */
  mbs = 200;
  freezeAt = 8000000;
  film(KEEP_, 14, "quiet", (double)SIZE, u, sizeof u);
  p = ask(u, 14, "0-");
  t0 = t_now();
  g = take(&p, -1);
  printf("    %.1f s with two silences\n", t_now() - t0);
  verdict("a quiet connection is replaced, every byte right", g == SIZE && t_now() - t0 < 12);
  freezeAt = 0;
  bye(&p);
  end();

  /* a reader of small parts ahead of the player (the file's subtitles) must not keep stopping the download: each new
     connection takes the server 0.6 s to answer */
  mbs = 5;
  firstMs = 600;
  oneLine = 1;
  film(KEEP_, 16, "subs", (double)SIZE, u, sizeof u);
  p = ask(u, 16, "0-");
  take(&p, MEGA);
  int asked = reqs;
  Ahead ar[4];
  pthread_t at[4];
  for (int i = 0; i < 4; i++) {
    ar[i] = (Ahead){ u, &p, 16, 0, 0, i };
    pthread_create(&at[i], NULL, ahead_reader, &ar[i]);
  }
  t0 = t_now();
  g = take(&p, SIZE - MEGA);
  double took = t_now() - t0;
  int parts = 0, badParts = 0;
  for (int i = 0; i < 4; i++) {
    pthread_join(at[i], NULL);
    parts += ar[i].n;
    badParts += ar[i].bad;
  }
  printf("    %.1f s for what the line brings in %.1f s; %d parts, %d requests\n", took, (SIZE - MEGA) / 5e6, parts,
         reqs - asked);
  verdict("small parts read ahead do not hold the film up", g == SIZE - MEGA && took < (SIZE - MEGA) / 5e6 * 1.5);
  verdict("and are right", parts > 8 && !badParts);
  oneLine = 0;
  firstMs = 0;
  bye(&p);
  end();

  /* a reader just ahead of a fast download, as the one of the film's subtitles: it waits for the download */
  mbs = 2;
  firstMs = 300;
  film(KEEP_, 17, "near", (double)SIZE, u, sizeof u);
  p = ask(u, 17, "0-");
  take(&p, MEGA);
  verdict("the download is on its way", ready(2 * MEGA, 6));
  asked = reqs;
  int right = 1;
  for (int i = 0; i < 4; i++) {
    dc_state(&st);
    long long from = st.play + st.ahead + MEGA;
    char r[80];
    snprintf(r, sizeof r, "%lld-%lld", from, from + 19999);
    right &= part(u, 17, r, from, 20000);
  }
  printf("    %d requests for 4 parts just ahead\n", reqs - asked);
  verdict("parts the download is about to bring are not asked for", right && reqs == asked);
  firstMs = 0;
  bye(&p);
  end();

  /* the speed is known while the one download still runs, and is the line's */
  mbs = 2;
  film(KEEP_, 15, "speed", (double)SIZE, u, sizeof u);
  p = ask(u, 15, "0-");
  take(&p, MEGA);
  sleep(5);
  int known = dc_state(&st);
  printf("    %.1f Mb/s said of 16\n", known ? st.mbps : -1);
  verdict("the speed said is the line's", known && st.mbps > 12 && st.mbps < 20);
  bye(&p);
  end();

  /* left in the middle: everything stops */
  mbs = 5;
  film(HPROXY_CACHE_TEMPORARY, 13, "temp", (double)SIZE, u, sizeof u);
  p = ask(u, 13, "0-");
  take(&p, 2 * MEGA);
  t0 = t_now();
  hproxy_cache_playback_end();
  verdict("leaving takes no time", t_now() - t0 < 0.05);
  verdict("and ends the download", quiet(2.5) && !dc_state(&st));
  bye(&p);
  sleep(3);
  snprintf(c, sizeof c, "[ -z \"$(ls -A %s/cache/debrid-session)\" ]", mnt);
  verdict("a temporary cache is gone", system(c) == 0);

  snprintf(c, sizeof c, "rm -rf '%s'", tmp);
  if (system(c))
    fails++;
  printf(fails ? "FAILED: %d\n" : "ALL PASSED\n", fails);
  return fails != 0;
}
