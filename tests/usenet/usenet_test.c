/* Usenet streams (core/usenet.c and the pure parts under it). With no arguments: yEnc decoding (known vectors, escapes,
   parts, CRC and size checks), NZB parsing, RAR 4 and RAR 5 stored-file headers, the provider's address, the stream
   object's fields and the byte -> piece mapping. With NNTP_PORT HTTP_PORT FIXTURES (tests/usenet/server.py running):
   whole releases resolved and read through the local server's ranges, as a player does, compared byte for byte, and
   the failures that must come at once (a missing part, a compressed archive, a refused sign-in, no server); then what
   must not end a film (a part missing in the middle, a server that goes silent). Run by tests/usenet/run.sh. */
#include "../../src/core/net.c"
#include "core/nntp.h"
#include "core/nzb.h"
#include "core/rar.h"
#include "core/usenet.h"
#include "core/yenc.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <zlib.h>

/* ---- what the code under test takes from the rest of the app ---- */
unsigned SDL_GetTicks(void) {
  return (unsigned)ms_now();
}
const char *plat_device_name(void) {
  return "test";
}
static int memMb = 2048;
int plat_mem_total_mb(void) {
  return memMb;
}
void plat_thread_background(int level) {
  (void)level;
}
const char *update_current(void) {
  return "0";
}
const char *T(const char *en) {
  return en;
}
static char provider[256];
const char *store_get(const char *key, const char *def) {
  return !strcmp(key, USENET_STORE_KEY) ? provider : def;
}
static int lport = -1;
static int sendfd(void *ctx, const void *p, size_t n) {
  const char *c = p;
  while (n) {
    ssize_t k = send(*(int *)ctx, c, n, 0);
    if (k <= 0)
      return 0;
    c += k;
    n -= (size_t)k;
  }
  return 1;
}
static void *conn_main(void *a) {
  int fd = (int)(intptr_t)a;
  char req[8192];
  size_t got = 0;
  while (got < sizeof req - 1) {
    ssize_t k = recv(fd, req + got, sizeof req - 1 - got, 0);
    if (k <= 0)
      break;
    got += (size_t)k;
    req[got] = 0;
    if (strstr(req, "\r\n\r\n"))
      break;
  }
  req[got] = 0;
  usenet_serve(req, sendfd, &fd);
  close(fd);
  return NULL;
}
static void *accept_main(void *a) {
  int s = (int)(intptr_t)a;
  for (;;) {
    int fd = accept(s, NULL, NULL);
    if (fd < 0)
      continue;
    pthread_t t;
    if (pthread_create(&t, NULL, conn_main, (void *)(intptr_t)fd))
      close(fd);
    else
      pthread_detach(t);
  }
  return NULL;
}
int hproxy_base(char *out, size_t cap) { /* (the app's is core/hproxy.c: the same /n/ requests, the same calls) */
  static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&m);
  if (lport < 0) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t al = sizeof a;
    if (s >= 0 && !bind(s, (struct sockaddr *)&a, sizeof a) && !listen(s, 16) &&
        !getsockname(s, (struct sockaddr *)&a, &al)) {
      pthread_t t;
      lport = ntohs(a.sin_port);
      pthread_create(&t, NULL, accept_main, (void *)(intptr_t)s);
      pthread_detach(t);
    }
  }
  pthread_mutex_unlock(&m);
  snprintf(out, cap, "http://127.0.0.1:%d", lport);
  return lport > 0;
}

static int fails;
static void verdict(const char *what, int ok) {
  printf("  %-60s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok)
    fails++;
}

/* ---- yEnc ---- */
static size_t yenc_enc(const unsigned char *d, size_t n, char *out) { /* the encoder posters use, 128 per line */
  size_t o = 0;
  int col = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)(d[i] + 42);
    if (c == 0 || c == 10 || c == 13 || c == 61 || ((c == 9 || c == 32) && (col == 0 || i == n - 1))) {
      out[o++] = '=';
      c = (unsigned char)(c + 64);
      col++;
    }
    out[o++] = (char)c;
    if (++col >= 128) {
      out[o++] = '\n';
      col = 0;
    }
  }
  if (col)
    out[o++] = '\n';
  return o;
}
static void test_yenc(void) {
  printf("yEnc\n");
  unsigned char out[4096];
  size_t n;
  YencInfo yi;
  const char hello[] =
      "=ybegin line=128 size=5 name=hello.txt\r\n\x72\x8f\x96\x96\x99\r\n=yend size=5 crc32=f7d18982\r\n";
  int r = yenc_decode(hello, sizeof hello - 1, out, sizeof out, &n, &yi);
  verdict("\"Hello\": the known vector decodes, CRC32 f7d18982",
          r == YENC_OK && n == 5 && !memcmp(out, "Hello", 5) && yi.hasCrc && yi.crc == 0xf7d18982u);
  verdict("its name and size", !strcmp(yi.name, "hello.txt") && yi.size == 5 && !yi.begin);
  const char esc[] = "=ybegin line=128 size=4 name=e\n=@=J=M=}\n=yend size=4\n";
  r = yenc_decode(esc, sizeof esc - 1, out, sizeof out, &n, &yi);
  verdict("the four critical bytes, escaped",
          r == YENC_OK && n == 4 && out[0] == 0xd6 && out[1] == 0xe0 && out[2] == 0xe3 && out[3] == 0x13);
  const char bad[] = "=ybegin line=128 size=5 name=hello.txt\n\x72\x8f\x96\x96\x99\n=yend size=5 crc32=f7d18983\n";
  verdict("a wrong CRC is caught", yenc_decode(bad, sizeof bad - 1, out, sizeof out, &n, &yi) == YENC_CRC);
  const char cut[] = "=ybegin line=128 size=5 name=hello.txt\n\x72\x8f\x96\n";
  verdict("a post cut short is caught", yenc_decode(cut, sizeof cut - 1, out, sizeof out, &n, &yi) == YENC_NOEND);
  const char sz[] = "=ybegin line=128 size=5 name=a\n\x72\x8f\x96\x96\n=yend size=5\n";
  verdict("a size that does not match", yenc_decode(sz, sizeof sz - 1, out, sizeof out, &n, &yi) == YENC_SIZE);
  verdict("text that is not yEnc", yenc_decode("hello\r\n", 7, out, sizeof out, &n, &yi) == YENC_NOHEAD);
  /* a part of a larger file, every byte value, through the encoder above */
  unsigned char src[1000];
  for (int i = 0; i < 1000; i++)
    src[i] = (unsigned char)(i * 7 + 3);
  char enc[4096];
  int k = snprintf(enc, sizeof enc,
                   "=ybegin part=2 total=3 line=128 size=3000 name=file name with spaces.mkv\n"
                   "=ypart begin=1001 end=2000\n");
  k += (int)yenc_enc(src, 1000, enc + k);
  k += snprintf(enc + k, sizeof enc - k, "=yend size=1000 part=2 pcrc32=%08lx crc32=deadbeef\n",
                (unsigned long)crc32(0L, src, 1000));
  r = yenc_decode(enc, (size_t)k, out, sizeof out, &n, &yi);
  verdict("a part: every byte value comes back", r == YENC_OK && n == 1000 && !memcmp(out, src, 1000));
  verdict("its begin, end, part and name (spaces kept)", yi.begin == 1001 && yi.end == 2000 && yi.part == 2 &&
                                                             yi.total == 3 && yi.size == 3000 &&
                                                             !strcmp(yi.name, "file name with spaces.mkv"));
  verdict("too small an output is refused", yenc_decode(enc, (size_t)k, out, 10, &n, &yi) == YENC_ROOM);
  YencInfo h;
  verdict("the header alone", yenc_head(enc, (size_t)k, &h) && h.begin == 1001 && h.size == 3000);
}

/* ---- NZB ---- */
static void test_nzb(void) {
  printf("NZB\n");
  const char *x =
      "<?xml version=\"1.0\"?>\n<!DOCTYPE nzb>\n<nzb xmlns=\"http://www.newzbin.com/DTD/2003/nzb\">\n"
      "<head><meta type=\"title\">T</meta><meta type=\"password\">p&amp;w</meta></head>\n"
      "<file poster=\"a\" date=\"1\" subject=\"[1/3] - &quot;Film.2024.mkv&quot; yEnc (1/3)\">\n"
      " <groups><group>alt.binaries.x</group></groups><segments>\n"
      "  <segment bytes=\"300\" number=\"3\">c@x</segment>\n"
      "  <segment bytes=\"100\" number=\"1\">&lt;a@x&gt;</segment>\n"
      "  <segment bytes=\"200\" number=\"2\">b&amp;1@x</segment>\n"
      "  <segment bytes=\"999\" number=\"2\">dup@x</segment>\n"
      "  <segment bytes=\"5\" number=\"4\">bad id@x</segment>\n"
      "</segments></file>\n"
      "<file subject='Film.2024.vol01+02.par2 yEnc (1/1)'><segments><segment bytes='7' number='1'>p@x</segment>"
      "</segments></file>\n"
      "<file subject=\"Film.2024.part10.rar (1/1)\"><segments><segment bytes=\"7\" number=\"1\">r@x</segment>"
      "</segments></file>\n"
      "<file subject=\"empty\"><segments></segments></file>\n"
      "</nzb>\n";
  Nzb z;
  int ok = nzb_parse(x, strlen(x), &z);
  verdict("three files with parts (the empty one left out)", ok && z.n == 3);
  if (!ok || z.n != 3)
    return;
  const NzbFile *f = &z.files[0];
  verdict("the name from the quoted subject", !strcmp(f->name, "Film.2024.mkv") && f->kind == NZB_MEDIA);
  verdict("parts sorted, a repeated number once, a bad id left out",
          f->nsegs == 3 && f->segs[0].number == 1 && f->segs[1].number == 2 && f->segs[2].number == 3);
  verdict("ids without brackets, entities decoded",
          !strcmp(f->segs[0].msgid, "a@x") && !strcmp(f->segs[1].msgid, "b&1@x") && !strcmp(f->segs[2].msgid, "c@x"));
  verdict("the posted sizes added up", f->bytes == 600);
  verdict("the PAR2 file is known", z.files[1].kind == NZB_PAR2);
  verdict("a RAR volume's place from its name", z.files[2].kind == NZB_RAR && z.files[2].vol == 9);
  verdict("the password", !strcmp(z.password, "p&w"));
  nzb_free(&z);
  verdict("not an NZB", !nzb_parse("<html>hi</html>", 15, &z));
  { /* 200,000 segment tags with no id (self-closing, or never closed): read in one pass, not one pass for each */
    enum { N = 100000 };
    const char *h = "<nzb><file subject=\"a.mkv\"><segments>", *t = "<segment bytes=\"5\" number=\"1\">ok@x</segment>"
                                                                    "</segments></file></nzb>";
    const char *s1 = "<segment number=\"1\" bytes=\"1\"/>", *s2 = "<segment number=\"2\" bytes=\"1\">";
    size_t cap = strlen(h) + N * (strlen(s1) + strlen(s2)) + strlen(t) + 1, k = 0;
    char *big = malloc(cap);
    if (big) {
      k += (size_t)sprintf(big + k, "%s", h);
      for (int i = 0; i < N; i++)
        k += (size_t)sprintf(big + k, "%s%s", s1, s2);
      k += (size_t)sprintf(big + k, "%s", t);
      clock_t c0 = clock();
      int bok = nzb_parse(big, k, &z);
      double secs = (double)(clock() - c0) / CLOCKS_PER_SEC;
      verdict("200,000 segment tags without an id: read at once",
              bok && z.n == 1 && z.files[0].nsegs == 1 && !strcmp(z.files[0].segs[0].msgid, "ok@x") && secs < 3);
      if (bok)
        nzb_free(&z);
      free(big);
    }
  }
  verdict("volume names", nzb_rar_vol("a.rar") == 0 && nzb_rar_vol("a.part01.rar") == 0 &&
                              nzb_rar_vol("a.part003.rar") == 2 && nzb_rar_vol("a.r00") == 1 &&
                              nzb_rar_vol("a.r15") == 16 && nzb_rar_vol("a.mkv") == -1);
  verdict("kinds", nzb_kind("x.MKV") == NZB_MEDIA && nzb_kind("x.mp4") == NZB_MEDIA && nzb_kind("x.r01") == NZB_RAR &&
                       nzb_kind("x.nfo") == NZB_OTHER && nzb_kind("") == NZB_OTHER);
}

/* ---- RAR ---- */
static size_t vint_put(unsigned char *p, unsigned long long v) {
  size_t n = 0;
  do {
    p[n] = (unsigned char)(v & 0x7f);
    v >>= 7;
    if (v)
      p[n] |= 0x80;
    n++;
  } while (v);
  return n;
}
static size_t rar5_block(unsigned char *out, const unsigned char *body, size_t bl) {
  unsigned char h[512];
  size_t k = vint_put(h, bl);
  memcpy(h + k, body, bl);
  k += bl;
  unsigned long c = crc32(0L, h, (uInt)k);
  out[0] = (unsigned char)c;
  out[1] = (unsigned char)(c >> 8);
  out[2] = (unsigned char)(c >> 16);
  out[3] = (unsigned char)(c >> 24);
  memcpy(out + 4, h, k);
  return 4 + k;
}
/* a RAR 5 volume's headers: vol (0 first), a file "name" with dataLen bytes here of total, method, encrypted */
static size_t rar5_vol(unsigned char *out, int vol, int last, const char *name, size_t dataLen, size_t total,
                       int method, int enc) {
  size_t o = 0;
  memcpy(out, "Rar!\x1a\x07\x01\x00", 8);
  o = 8;
  unsigned char b[512];
  size_t k = 0;
  k += vint_put(b + k, 1);
  k += vint_put(b + k, 0);
  k += vint_put(b + k, 1 | (vol ? 2 : 0));
  if (vol)
    k += vint_put(b + k, (unsigned long long)vol);
  o += rar5_block(out + o, b, k);
  unsigned char extra[16];
  size_t ek = 0;
  if (enc) { /* an encryption record: size, type 1, a little body */
    unsigned char rec[8];
    size_t rk = vint_put(rec, 1);
    rec[rk++] = 0;
    ek += vint_put(extra, rk);
    memcpy(extra + ek, rec, rk);
    ek += rk;
  }
  k = 0;
  k += vint_put(b + k, 2);
  k += vint_put(b + k, 2 | (ek ? 1 : 0) | (vol ? 8 : 0) | (last ? 0 : 0x10));
  if (ek)
    k += vint_put(b + k, ek);
  k += vint_put(b + k, dataLen);
  k += vint_put(b + k, 0);
  k += vint_put(b + k, total);
  k += vint_put(b + k, 0x20);
  k += vint_put(b + k, (unsigned long long)method << 7);
  k += vint_put(b + k, 0);
  k += vint_put(b + k, strlen(name));
  memcpy(b + k, name, strlen(name));
  k += strlen(name);
  memcpy(b + k, extra, ek);
  k += ek;
  o += rar5_block(out + o, b, k);
  return o;
}
static size_t rar4_vol(unsigned char *out, int vol, int last, const char *name, unsigned dataLen, unsigned total,
                       int method, int enc) {
  memcpy(out, "Rar!\x1a\x07\x00", 7);
  size_t o = 7;
  unsigned char *m = out + o; /* main header: 13 bytes */
  unsigned fl = 0x0001 | 0x0010 | (vol ? 0 : 0x0100);
  m[2] = 0x73;
  m[3] = (unsigned char)fl;
  m[4] = (unsigned char)(fl >> 8);
  m[5] = 13;
  m[6] = 0;
  memset(m + 7, 0, 6);
  unsigned c = (unsigned)crc32(0L, m + 2, 11) & 0xffff;
  m[0] = (unsigned char)c;
  m[1] = (unsigned char)(c >> 8);
  o += 13;
  unsigned char *f = out + o;
  size_t nl = strlen(name), hs = 32 + nl;
  unsigned ff = 0x8000 | (vol ? 1 : 0) | (last ? 0 : 2) | (enc ? 4 : 0);
  memset(f, 0, hs);
  f[2] = 0x74;
  f[3] = (unsigned char)ff;
  f[4] = (unsigned char)(ff >> 8);
  f[5] = (unsigned char)hs;
  f[6] = (unsigned char)(hs >> 8);
  for (int i = 0; i < 4; i++) {
    f[7 + i] = (unsigned char)(dataLen >> (8 * i));
    f[11 + i] = (unsigned char)(total >> (8 * i));
  }
  f[24] = 29;
  f[25] = (unsigned char)method;
  f[26] = (unsigned char)nl;
  f[27] = (unsigned char)(nl >> 8);
  memcpy(f + 32, name, nl);
  c = (unsigned)crc32(0L, f + 2, (uInt)(hs - 2)) & 0xffff;
  f[0] = (unsigned char)c;
  f[1] = (unsigned char)(c >> 8);
  return o + hs;
}
static void test_rar(void) {
  printf("RAR\n");
  verdict("a volume's archive", nzb_rar_set("a.b.part01.rar") == 3 && nzb_rar_set("a.b.rar") == 3 &&
                                    nzb_rar_set("a.b.r00") == 3 && nzb_rar_set("a.b.mkv") == 7 &&
                                    nzb_rar_set("part1.rar") == 5 && nzb_rar_set(".rar") == 0);
  unsigned char b[1024];
  RarArc a;
  RarEntry e;
  long long at, nx;
  size_t n = rar4_vol(b, 0, 0, "Dir\\Film.mkv", 50000, 120000, 0x30, 0);
  int ok = rar_open(b, n, &a, &at);
  verdict("RAR 4: the first volume", ok && a.version == 4 && a.volume && a.first && at == 20);
  int r = ok ? rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) : 0;
  verdict("its stored file: name, where its bytes are, how many",
          r == RAR_FILE && !strcmp(e.name, "Dir/Film.mkv") && e.dataAt == (long long)n && e.packed == 50000 &&
              e.size == 120000 && e.stored && !e.encrypted && e.splitAfter && !e.splitBefore &&
              nx == (long long)n + 50000);
  verdict("RAR 4: cut short asks for more", rar_block(&a, b + at, 10, at, &e, &nx) == RAR_SHORT);
  b[at + 9] ^= 1;
  verdict("RAR 4: a damaged header is refused", rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) == RAR_BAD);
  n = rar4_vol(b, 1, 1, "Film.mkv", 20000, 120000, 0x30, 0);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 4: a later volume goes on from the one before",
          !a.first && r == RAR_FILE && e.splitBefore && !e.splitAfter && e.packed == 20000);
  n = rar4_vol(b, 0, 1, "Film.mkv", 20000, 90000, 0x33, 0);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 4: a compressed file says so", r == RAR_FILE && !e.stored);
  n = rar4_vol(b, 0, 1, "Film.mkv", 20000, 20000, 0x30, 1);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 4: an encrypted file says so", r == RAR_FILE && e.encrypted);

  n = rar5_vol(b, 0, 0, "Film.2024.mkv", 70000, 200000, 0, 0);
  ok = rar_open(b, n, &a, &at);
  verdict("RAR 5: the first volume", ok && a.version == 5 && a.volume && a.volNum == 0 && a.first);
  r = ok ? rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) : 0;
  verdict("its stored file", r == RAR_FILE && !strcmp(e.name, "Film.2024.mkv") && e.dataAt == (long long)n &&
                                 e.packed == 70000 && e.size == 200000 && e.stored && e.splitAfter && !e.encrypted);
  n = rar5_vol(b, 3, 1, "Film.2024.mkv", 1000, 200000, 0, 0);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 5: volume 4 has its number", a.volNum == 3 && !a.first && r == RAR_FILE && e.splitBefore);
  n = rar5_vol(b, 0, 1, "F.mkv", 1000, 1000, 3, 0);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 5: a compressed file says so", r == RAR_FILE && !e.stored);
  n = rar5_vol(b, 0, 1, "F.mkv", 1000, 1000, 0, 1);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 5: an encrypted file says so", r == RAR_FILE && e.encrypted);
  b[at + 2] ^= 0x40;
  verdict("RAR 5: a damaged header is refused", rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) == RAR_BAD);
  verdict("not RAR at all", !rar_open((const unsigned char *)"\x1a\x45\xdf\xa3 matroska....", 20, &a, &at));
  /* a header that gives 2^63 bytes or so: the sums made with it would overflow (and a part index far outside the
     release be read), so it is refused */
  n = rar5_vol(b, 0, 1, "F.mkv", (size_t)0x7fffffffffffffffULL, 1000, 0, 0);
  rar_open(b, n, &a, &at);
  verdict("RAR 5: a piece of 2^63 bytes is refused", rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) == RAR_BAD);
  n = rar5_vol(b, 0, 1, "F.mkv", 1000, (size_t)1 << 62, 0, 0);
  rar_open(b, n, &a, &at);
  verdict("RAR 5: a file of 2^62 bytes is refused", rar_block(&a, b + at, n - (size_t)at, at, &e, &nx) == RAR_BAD);
  n = rar5_vol(b, 0, 1, "F.mkv", (size_t)RAR_SIZE_MAX, (size_t)RAR_SIZE_MAX, 0, 0);
  rar_open(b, n, &a, &at);
  r = rar_block(&a, b + at, n - (size_t)at, at, &e, &nx);
  verdict("RAR 5: the largest size taken",
          r == RAR_FILE && e.packed == RAR_SIZE_MAX && nx == (long long)n + RAR_SIZE_MAX);
}

/* ---- the provider's address, the stream's fields, the mapping ---- */
static void test_misc(void) {
  printf("Addresses and mapping\n");
  NntpServer s;
  verdict("Stremio's example", nntp_server_parse("nntps://myuser:mypass@news.example.com:563/4", &s) && s.tls &&
                                   s.port == 563 && s.conns == 4 && !strcmp(s.user, "myuser") &&
                                   !strcmp(s.pass, "mypass") && !strcmp(s.host, "news.example.com"));
  verdict("plain NNTP, an encoded '@' in the password", nntp_server_parse("nntp://u:p%40ss@h.example:119/2", &s) &&
                                                            !s.tls && !strcmp(s.pass, "p@ss") && s.conns == 2);
  verdict("a host alone: TLS on 563, 4 connections",
          nntp_server_parse("news.example.com", &s) && s.tls && s.port == 563 && s.conns == 4 && !s.user[0]);
  verdict("not a server", !nntp_server_parse("http://x.example", &s) && !nntp_server_parse("", &s) &&
                              !nntp_server_parse("nntps://u:p@/4", &s) && !nntp_server_parse("bad host", &s));
  char f[300];
  nntp_server_parse("nntps://us%20er:p@ss:w@news.example.com:443/12", &s);
  nntp_server_format(&s, f, sizeof f);
  NntpServer t;
  verdict("written back and read again", nntp_server_parse(f, &t) && !strcmp(t.user, "us er") &&
                                             !strcmp(t.pass, "p@ss:w") && t.port == 443 && t.conns == 12);
  nntp_server_label(&s, f, sizeof f);
  verdict("the label shows no sign-in", !strstr(f, "p@ss") && !strstr(f, "us er") && strstr(f, "news.example.com"));
  cJSON *j = cJSON_Parse("{\"nzbUrl\":\"https://idx.example/get/1.nzb?apikey=k\",\"servers\":[\"nntps://u:p@h.example:"
                         "563/4\",\"ftp://x\",7],\"fileMustInclude\":\"/.mkv$|.mp4$/i\"}");
  char url[200], ex[300];
  int ok = usenet_from_stream(j, url, sizeof url, ex, sizeof ex);
  verdict("a stream with nzbUrl: its address and servers",
          ok && !strcmp(url, "nzb:https://idx.example/get/1.nzb?apikey=k") &&
              !strcmp(ex, "nntps://u:p@h.example:563/4\nmatch:/.mkv$|.mp4$/i\n"));
  cJSON_Delete(j);
  j = cJSON_Parse("{\"nzbUrl\":\"file:///etc/passwd\"}");
  verdict("an NZB address that is not http(s) is no stream", !usenet_from_stream(j, url, sizeof url, ex, sizeof ex));
  cJSON_Delete(j);
  UsenetPiece pc[3] = { { 0, 10, 100, 0 }, { 10, 5, 7, 1 }, { 15, 20, 7, 2 } };
  verdict("a byte's piece", usenet_piece_at(pc, 3, 0) == 0 && usenet_piece_at(pc, 3, 9) == 0 &&
                                usenet_piece_at(pc, 3, 10) == 1 && usenet_piece_at(pc, 3, 14) == 1 &&
                                usenet_piece_at(pc, 3, 15) == 2 && usenet_piece_at(pc, 3, 34) == 2 &&
                                usenet_piece_at(pc, 3, 35) == -1 && usenet_piece_at(pc, 3, -1) == -1);
}

/* ---- whole releases through a fake server ---- */
static char gotUrl[256], gotErr[256];
static unsigned long long gotSize;
static int done;
static void on_done(void *ud, const char *url, const char *err, unsigned long long size) {
  (void)ud;
  snprintf(gotUrl, sizeof gotUrl, "%s", url ? url : "");
  snprintf(gotErr, sizeof gotErr, "%s", err ? err : "");
  gotSize = size;
  done = 1;
}
static int play_nzb(const char *url, const char *extra) {
  done = 0;
  gotUrl[0] = gotErr[0] = 0;
  usenet_resolve(url, extra, on_done, NULL);
  for (int i = 0; i < 3000 && !done; i++) {
    usenet_pump();
    struct timespec ts = { 0, 10000000 };
    nanosleep(&ts, NULL);
  }
  return done && gotUrl[0];
}
static unsigned char *load(const char *path, long *n) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  *n = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc((size_t)*n);
  if (fread(b, 1, (size_t)*n, f) != (size_t)*n) {
    free(b);
    b = NULL;
  }
  fclose(f);
  return b;
}
/* an HTTP request to the local address: status, the body in *body (malloc'd), its length */
static int http(const char *url, const char *method, const char *range, unsigned char **body, long *len, char *hdrs,
                size_t hcap) {
  int port;
  char path[200];
  if (sscanf(url, "http://127.0.0.1:%d%199s", &port, path) != 2)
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
  char req[400];
  int k = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: x\r\n%s%s%s\r\n", method, path, range ? "Range: " : "",
                   range ? range : "", range ? "\r\n" : "");
  send(s, req, (size_t)k, 0);
  size_t cap = 1 << 20, got = 0;
  unsigned char *b = malloc(cap);
  for (;;) {
    if (got == cap)
      b = realloc(b, cap *= 2);
    ssize_t r = recv(s, b + got, cap - got, 0);
    if (r <= 0)
      break;
    got += (size_t)r;
  }
  close(s);
  unsigned char *e = NULL;
  for (size_t i = 0; i + 3 < got; i++)
    if (!memcmp(b + i, "\r\n\r\n", 4)) {
      e = b + i + 4;
      break;
    }
  int st = 0;
  sscanf((char *)b, "HTTP/1.1 %d", &st);
  if (hdrs)
    snprintf(hdrs, hcap, "%.*s", e ? (int)(e - b) : 0, (char *)b);
  *len = e ? (long)(got - (size_t)(e - b)) : 0;
  *body = malloc((size_t)*len + 1);
  if (e)
    memcpy(*body, e, (size_t)*len);
  free(b);
  return st;
}
static int range_ok(const char *url, const unsigned char *src, long n, long a, long b) {
  char rg[64];
  snprintf(rg, sizeof rg, "bytes=%ld-%ld", a, b);
  unsigned char *body;
  long len;
  int st = http(url, "GET", rg, &body, &len, NULL, 0);
  if (b >= n)
    b = n - 1;
  int ok = st == 206 && len == b - a + 1 && !memcmp(body, src + a, (size_t)len);
  free(body);
  return ok;
}
static void read_all(const char *what, const char *url, const char *fix) {
  long n = 0;
  unsigned char *src = load(fix, &n);
  char t[160];
  if (!src) {
    verdict("the fixture is there", 0);
    return;
  }
  snprintf(t, sizeof t, "%s: the size", what);
  verdict(t, (long)gotSize == n);
  unsigned char *body;
  long len;
  char h[1024];
  int st = http(url, "GET", NULL, &body, &len, h, sizeof h);
  snprintf(t, sizeof t, "%s: the whole file, byte for byte", what);
  verdict(t, st == 200 && len == n && !memcmp(body, src, (size_t)n));
  free(body);
  st = http(url, "HEAD", NULL, &body, &len, h, sizeof h);
  char cl[64];
  snprintf(cl, sizeof cl, "Content-Length: %ld", n);
  snprintf(t, sizeof t, "%s: HEAD gives the length and ranges", what);
  verdict(t, st == 200 && len == 0 && strstr(h, cl) && strstr(h, "Accept-Ranges: bytes"));
  free(body);
  int good = 1;
  long cuts[] = { 0, 99, 3990, 4010, 11999, 16001, 1, 2, n - 2, n - 1 };
  for (int i = 0; i + 1 < (int)(sizeof cuts / sizeof cuts[0]); i += 2)
    if (cuts[i] < n) /* (a smaller file: the ranges within it) */
      good &= range_ok(url, src, n, cuts[i], cuts[i + 1]);
  unsigned seed = 7;
  for (int i = 0; i < 25; i++) {
    seed = seed * 1103515245u + 12345u;
    long a = (long)(seed >> 8) % n;
    seed = seed * 1103515245u + 12345u;
    long b = a + (long)(seed >> 8) % 20000;
    good &= range_ok(url, src, n, a, b);
  }
  snprintf(t, sizeof t, "%s: 30 ranges across parts and volumes", what);
  verdict(t, good);
  st = http(url, "GET", "bytes=-500", &body, &len, h, sizeof h);
  snprintf(t, sizeof t, "%s: the last 500 bytes", what);
  verdict(t, st == 206 && len == 500 && !memcmp(body, src + n - 500, 500));
  free(body);
  st = http(url, "GET", "bytes=999999999-", &body, &len, h, sizeof h);
  snprintf(t, sizeof t, "%s: a range past the end", what);
  verdict(t, st == 416);
  free(body);
  free(src);
}
static void test_releases(int nntp, int hport, const char *fix) {
  printf("Releases through the fake server\n");
  char u[200], f[400], ok[400];
  snprintf(provider, sizeof provider, "nntp://viewer:s3cretpw@127.0.0.1:%d/3", nntp);
  struct {
    const char *nzb, *fix, *extra;
  } plays[] = { { "single", "movie.bin", "" },
                { "rar4", "big.bin", "" },
                { "rar5obf", "big.bin", "" },
                { "match", "tiny.bin", "match:/wanted/i\n" },
                { "twosets", "big.bin", "" } };
  for (int i = 0; i < (int)(sizeof plays / sizeof plays[0]); i++) {
    snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/%s.nzb", hport, plays[i].nzb);
    snprintf(f, sizeof f, "%s/%s", fix, plays[i].fix);
    int r = play_nzb(u, plays[i].extra);
    snprintf(ok, sizeof ok, "%s: resolves to a local address%s%s", plays[i].nzb, r ? "" : " - ", r ? "" : gotErr);
    verdict(ok, r && !strncmp(gotUrl, "http://127.0.0.1:", 17) && strstr(gotUrl, ".mkv"));
    if (r)
      read_all(plays[i].nzb, gotUrl, f);
    usenet_player_closed();
  }
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/missing.nzb", hport);
  verdict("a part missing: fails at once, saying so", !play_nzb(u, "") && strstr(gotErr, "missing"));
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/packed.nzb", hport);
  verdict("a compressed archive: fails, saying so", !play_nzb(u, "") && strstr(gotErr, "compressed"));
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/nothere.nzb", hport);
  verdict("an NZB that is not there", !play_nzb(u, "") && strstr(gotErr, "NZB"));
  char ex[200];
  snprintf(ex, sizeof ex, "nntp://viewer:s3cretpw@127.0.0.1:%d/2\n", nntp);
  provider[0] = 0;
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/single.nzb", hport);
  verdict("the addon's own server, no provider set", play_nzb(u, ex));
  usenet_player_closed();
  snprintf(ex, sizeof ex, "nntp://viewer:wrong@127.0.0.1:%d/2\nnntp://viewer:s3cretpw@127.0.0.1:%d/2\n", nntp, nntp);
  verdict("a second server when the first refuses", play_nzb(u, ex));
  usenet_player_closed();
  verdict("no server at all: says where to add one", !play_nzb(u, "") && strstr(gotErr, "Settings"));
  snprintf(provider, sizeof provider, "nntp://viewer:wrong@127.0.0.1:%d/3", nntp);
  verdict("a refused sign-in: says so", !play_nzb(u, "") && strstr(gotErr, "refused"));
  snprintf(provider, sizeof provider, "nntp://viewer:s3cretpw@127.0.0.1:%d/3", nntp == 1 ? 2 : 1);
  verdict("a server that does not answer: says so", !play_nzb(u, "") && strstr(gotErr, "reach"));
  usenet_player_closed();
}

/* ---- a server that goes away, one with fewer connections than set, and what is asked of it ---- */
static char *order(int hport, const char *path) { /* the fake server's own page (malloc'd) */
  char u[100];
  unsigned char *b;
  long n;
  snprintf(u, sizeof u, "http://127.0.0.1:%d%s", hport, path);
  http(u, "GET", NULL, &b, &n, NULL, 0);
  b[n] = 0;
  return (char *)b;
}
static void pause_ms(int ms) {
  struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
  nanosleep(&ts, NULL);
}
typedef struct {
  const char *url;
  const unsigned char *src;
  long n;
  int ok;
} ReadJob;
static void *read_main(void *a) {
  ReadJob *r = a;
  r->ok = range_ok(r->url, r->src, r->n, 0, r->n - 1);
  return NULL;
}
static void test_trouble(int nntp, int hport, const char *fix) {
  printf("Trouble, and what is asked of the server\n");
  char u[200], f[400];
  long n = 0;
  snprintf(f, sizeof f, "%s/many.bin", fix);
  unsigned char *src = load(f, &n);
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/many.nzb", hport);
  snprintf(provider, sizeof provider, "nntp://viewer:s3cretpw@127.0.0.1:%d/8", nntp);
  memMb = 1000; /* a cache of 24 MB, and 36 MB of volumes, each one part */
  free(order(hport, "/ctl?reset=1"));
  verdict("60 volumes, more than the cache holds: resolves", play_nzb(u, ""));
  char *a = order(hport, "/asked");
  int asked = 0;
  for (char *p = a; (p = strchr(p, '\n')); p++)
    asked++;
  free(a);
  printf("  (%d parts asked for)\n", asked);
  verdict("each volume's first part is asked for once", asked >= 60 && asked <= 62);
  verdict("the whole of it, byte for byte", range_ok(gotUrl, src, n, 0, n - 1)); /* (the cache then holds its end) */
  pause_ms(300);
  free(order(hport, "/ctl?reset=1"));
  verdict("bytes of volume 3", range_ok(gotUrl, src, n, 1300000, 1399999));
  pause_ms(700);
  a = order(hport, "/asked");
  int ahead = 0, other = 0, v;
  for (char *p = a; *p; p = strchr(p, '\n') + 1)
    if (sscanf(p, "many.Movie.2024.part%d.rar", &v) == 1)
      *(v >= 3 && v <= 21 ? &ahead : &other) += 1;
  free(a);
  printf("  (read ahead: %d parts of the next volumes, %d others)\n", ahead, other);
  verdict("what is read ahead is what plays next, whatever the NZB's order", ahead >= 2 && !other);
  free(order(hport, "/ctl?down=1"));
  pthread_t t;
  ReadJob r = { gotUrl, src, n, 0 };
  pthread_create(&t, NULL, read_main, &r);
  pause_ms(4000);
  free(order(hport, "/ctl?down=0"));
  pthread_join(t, NULL);
  verdict("the server gone for 4 s: a read of the whole film waits and goes on", r.ok);
  verdict("and so does the next", range_ok(gotUrl, src, n, 0, n - 1));
  usenet_player_closed();
  pause_ms(300);
  free(order(hport, "/ctl?max=3"));
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/rar4.nzb", hport);
  int ok = play_nzb(u, "");
  verdict("3 connections allowed of the 8 set: resolves", ok);
  if (ok) {
    snprintf(f, sizeof f, "%s/big.bin", fix);
    read_all("3 of 8", gotUrl, f);
  }
  usenet_player_closed();
  free(order(hport, "/ctl?max=0"));
  double t0 = (double)ms_now();
  verdict("no connection free at all: not said to be the sign-in", !play_nzb(u, "") && !strstr(gotErr, "refused"));
  printf("  (after %.1f s)\n", ((double)ms_now() - t0) / 1000);
  free(order(hport, "/ctl?max=1000"));
  usenet_player_closed();
  free(src);
}

/* ---- what must not end a film ---- */
static double secs_since(double t0) {
  return ((double)ms_now() - t0) / 1000;
}
static void test_gaps(int hport, const char *fix) {
  printf("Parts missing in the middle\n");
  char u[200];
  long n, l;
  unsigned char *b, *got;
  snprintf(u, sizeof u, "%s/gaps.bin", fix);
  unsigned char *src = load(u, &n);
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/hole.nzb", hport);
  int ok = play_nzb(u, "");
  b = malloc((size_t)n);
  memcpy(b, src, (size_t)n);
  memset(b + 44000, 0, 1000);
  verdict("one part of 100: the whole film comes, zeros in its place", ok && range_ok(gotUrl, b, n, 0, n - 1));
  verdict("and again, and from inside the gap",
          range_ok(gotUrl, b, n, 0, n - 1) && range_ok(gotUrl, b, n, 44500, 45499));
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/holes.nzb", hport);
  ok = play_nzb(u, "");
  http(gotUrl, "GET", "bytes=0-", &got, &l, NULL, 0);
  verdict("four of 100: three are filled, then the stream stops", ok && l == 46000);
  free(got);
  verdict("past them it plays", range_ok(gotUrl, src, n, 47000, n - 1));
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/cut.nzb", hport);
  ok = play_nzb(u, "");
  http(gotUrl, "GET", "bytes=0-", &got, &l, NULL, 0);
  verdict("nine in a row: it stops after eight", ok && l == 40700);
  free(got);
  usenet_player_closed();
  free(b);
  free(src);
}
static void test_waits(int nntp, int hport, const char *fix) {
  printf("Waits\n");
  char u[200], ex[200];
  long n;
  snprintf(u, sizeof u, "%s/many.bin", fix);
  unsigned char *src = load(u, &n);
  snprintf(ex, sizeof ex, "nntp://viewer:s3cretpw@127.0.0.1:%d/4\n", nntp);
  snprintf(provider, sizeof provider, "nntp://viewer:s3cretpw@localhost:%d/4", hport + 1);
  snprintf(u, sizeof u, "nzb:http://127.0.0.1:%d/many.nzb", hport);
  int ok = play_nzb(u, ex);
  free(order(hport, "/ctl?hang=1"));
  double t0 = (double)ms_now();
  ok = ok && range_ok(gotUrl, src, n, 0, n - 1);
  double t = secs_since(t0);
  printf("  (%.1f s)\n", t);
  verdict("the first of two servers goes silent: the film goes on by the second", ok && t < 20);
  t0 = (double)ms_now();
  verdict("and does not wait for it again", range_ok(gotUrl, src, n, 0, n - 1) && secs_since(t0) < 5);
  t0 = (double)ms_now();
  verdict("a title opened while it is silent", play_nzb(u, ex) && secs_since(t0) < 25);
  printf("  (%.1f s)\n", secs_since(t0));
  usenet_player_closed();
  free(order(hport, "/ctl?hang=0"));
  free(order(hport, "/ctl?hangnzb=1"));
  for (int i = 0; i < 6; i++) {
    usenet_resolve(u, ex, on_done, NULL);
    pause_ms(50);
    usenet_player_closed();
  }
  free(order(hport, "/ctl?hangnzb=0"));
  t0 = (double)ms_now();
  verdict("six titles left while their NZB was on its way: the next one plays", play_nzb(u, ex) && secs_since(t0) < 5);
  usenet_player_closed();
  free(src);
}

int main(int argc, char **argv) {
  test_yenc();
  test_nzb();
  test_rar();
  test_misc();
  if (argc >= 4) {
    if (!net_init(NULL)) {
      printf("net_init failed\n");
      return 1;
    }
    test_releases(atoi(argv[1]), atoi(argv[2]), argv[3]);
    test_trouble(atoi(argv[1]), atoi(argv[2]), argv[3]);
    test_gaps(atoi(argv[2]), argv[3]);
    test_waits(atoi(argv[1]), atoi(argv[2]), argv[3]);
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
