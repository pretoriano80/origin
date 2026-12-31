/* The lines a viewer gets of the subtitles inside a Matroska file (core/mkvsubs.c): many tracks that start together, as
   ffmpeg indexes them, a styled track drawn plain, and what is read first after a jump. The file is built here, byte by
   byte. Run by tests/mkvidx/run.sh. */
#include "core/mkvsubs.h"
#include "core/net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
  unsigned char *b;
  long n, cap;
} Buf;
static Buf file;
static long starts[4096]; /* the places read, in order */
static int nstarts;
struct NetRange {
  int strict;
};
NetRange *net_range_new(void) {
  return calloc(1, sizeof(NetRange));
}
void net_range_free(NetRange *r) {
  free(r);
}
void net_range_strict(NetRange *r, int on) {
  r->strict = on;
}
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *httpStatus, int timeoutMs) {
  (void)r;
  (void)url;
  (void)timeoutMs;
  *out = NULL;
  *got = 0;
  if (total)
    *total = file.n;
  if (httpStatus)
    *httpStatus = 206;
  if (start >= file.n)
    return NR_HTTP;
  int k = __atomic_fetch_add(&nstarts, 1, __ATOMIC_ACQ_REL);
  if (k < (int)(sizeof starts / sizeof *starts))
    starts[k] = (long)start;
  long n = start + len > file.n ? (long)(file.n - start) : len;
  *out = malloc((size_t)n);
  memcpy(*out, file.b + start, (size_t)n);
  *got = n;
  return NR_OK;
}
void plat_thread_background(int level) {
  (void)level;
}

static void put(Buf *o, const void *p, long n) {
  if (o->n + n > o->cap) {
    o->cap = (o->n + n) * 2 + 1024;
    o->b = realloc(o->b, (size_t)o->cap);
  }
  memcpy(o->b + o->n, p, (size_t)n);
  o->n += n;
}
static void el(Buf *o, unsigned id, const void *p, long n) { /* every size is written in 8 bytes */
  unsigned char t[12];
  int l = id > 0xFFFFFF ? 4 : id > 0xFFFF ? 3 : id > 0xFF ? 2 : 1;
  for (int i = 0; i < l; i++)
    t[i] = (unsigned char)(id >> (8 * (l - 1 - i)));
  t[l] = 1;
  for (int i = 1; i < 8; i++)
    t[l + i] = (unsigned char)((unsigned long long)n >> (8 * (7 - i)));
  put(o, t, l + 8);
  put(o, p, n);
}
static void uel(Buf *o, unsigned id, unsigned long long v) {
  unsigned char t[8];
  for (int i = 0; i < 8; i++)
    t[i] = (unsigned char)(v >> (8 * (7 - i)));
  el(o, id, t, 8);
}
static void sel(Buf *o, unsigned id, const char *s) {
  el(o, id, s, (long)strlen(s));
}
static void in(Buf *o, unsigned id, Buf *body) {
  el(o, id, body->b, body->n);
  free(body->b);
  *body = (Buf){ 0 };
}
typedef struct {
  int trk, ms, len;
  char t[120];
} Ev;
static Ev ev[20000];
static int nev;
static void add(int trk, int ms, int len, const char *t) {
  Ev *e = &ev[nev++];
  e->trk = trk;
  e->ms = ms;
  e->len = len;
  snprintf(e->t, sizeof e->t, "%s", t);
}
static int by_time(const void *a, const void *b) {
  const Ev *x = a, *y = b;
  return x->ms != y->ms ? (x->ms > y->ms) - (x->ms < y->ms) : (x > y) - (x < y);
}
static long clusterAt[400]; /* where each second's Cluster begins */
/* one Cluster a second, and one index point for all that starts at the same moment */
static void build(int tracks, int styled, int seconds) {
  static const char HEAD[] = "[Script Info]\nPlayResX: 1920\nPlayResY: 1080\n[V4+ Styles]\n"
                             "Format: Name, Fontname, Fontsize, Alignment\nStyle: Default,Arial,60,2\n[Events]\n"
                             "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
  qsort(ev, (size_t)nev, sizeof *ev, by_time);
  Buf seg = { 0 }, b = { 0 }, c = { 0 }, cues = { 0 };
  uel(&b, 0x2AD7B1, 1000000);
  in(&seg, 0x1549A966, &b);
  for (int i = 1; i <= tracks; i++) {
    uel(&c, 0xD7, (unsigned)i);
    uel(&c, 0x83, 17);
    sel(&c, 0x86, i == styled ? "S_TEXT/ASS" : "S_TEXT/UTF8");
    if (i == styled)
      sel(&c, 0x63A2, HEAD);
    in(&b, 0xAE, &c);
  }
  in(&seg, 0x1654AE6B, &b);
  int lastMs = -1;
  Buf point = { 0 };
  for (int s = 0, i = 0; s < seconds; s++) {
    Buf cl = { 0 };
    long at = seg.n;
    uel(&cl, 0xE7, (unsigned)s * 1000);
    for (; i < nev && ev[i].ms < (s + 1) * 1000; i++) {
      Buf g = { 0 }, blk = { 0 }, pos = { 0 };
      int rel = ev[i].ms - s * 1000;
      unsigned char h[4] = { (unsigned char)(0x80 | ev[i].trk), (unsigned char)(rel >> 8), (unsigned char)rel, 0 };
      put(&blk, h, 4);
      put(&blk, ev[i].t, (long)strlen(ev[i].t));
      in(&g, 0xA1, &blk);
      uel(&g, 0x9B, (unsigned)ev[i].len);
      if (ev[i].ms != lastMs) {
        if (point.n)
          in(&cues, 0xBB, &point);
        uel(&point, 0xB3, (unsigned)ev[i].ms);
        lastMs = ev[i].ms;
      }
      uel(&pos, 0xF7, (unsigned)ev[i].trk);
      uel(&pos, 0xF1, (unsigned long long)at);
      uel(&pos, 0xF0, (unsigned long long)cl.n);
      uel(&pos, 0xB2, (unsigned)ev[i].len);
      in(&point, 0xB7, &pos);
      in(&cl, 0xA0, &g);
    }
    /* (the film itself, so that the head's read does not hold it all) */
    static const unsigned char film[30000];
    el(&cl, 0xEC, film, sizeof film);
    clusterAt[s] = at;
    in(&seg, 0x1F43B675, &cl);
  }
  if (point.n)
    in(&cues, 0xBB, &point);
  long cuesAt = seg.n;
  in(&seg, 0x1C53BB6B, &cues);
  /* the SeekHead that names the index, first in the Segment: its own length is known (all sizes are 8 bytes) */
  static const unsigned char CUES[] = { 0x1C, 0x53, 0xBB, 0x6B };
  long headLen = 0;
  Buf head = { 0 };
  for (int pass = 0; pass < 2; pass++) {
    head.n = 0;
    el(&c, 0x53AB, CUES, 4);
    uel(&c, 0x53AC, (unsigned long long)(cuesAt + headLen));
    in(&b, 0x4DBB, &c);
    in(&head, 0x114D9B74, &b);
    headLen = head.n;
  }
  /* (the index counts from the Segment's start too: with the SeekHead before it, every place moves by its length) */
  Buf all = { 0 };
  put(&all, head.b, head.n);
  put(&all, seg.b, seg.n);
  for (long i = headLen + cuesAt; i + 17 < all.n; i++)
    if (all.b[i] == 0xF1 && all.b[i + 1] == 1 && !all.b[i + 2] && !all.b[i + 3] && !all.b[i + 4] && !all.b[i + 5] &&
        !all.b[i + 6] && !all.b[i + 7] && all.b[i + 8] == 8) {
      unsigned long long v = 0;
      for (int k = 0; k < 8; k++)
        v = v << 8 | all.b[i + 9 + k];
      v += (unsigned long long)headLen;
      for (int k = 0; k < 8; k++)
        all.b[i + 9 + k] = (unsigned char)(v >> (8 * (7 - k)));
      i += 16;
    }
  file.n = 0;
  sel(&b, 0x4282, "matroska");
  in(&file, 0x1A45DFA3, &b);
  long base = file.n + 12;
  in(&file, 0x18538067, &all);
  for (int s = 0; s < seconds; s++)
    clusterAt[s] += base + headLen;
  free(head.b);
  free(seg.b);
  nev = 0;
}

static int fails;
static void check(const char *name, int ok) {
  printf("  %-70s %s\n", name, ok ? "ok" : "FAIL");
  fails += !ok;
}
static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void nap(void) {
  struct timespec ts = { 0, 5000000 };
  nanosleep(&ts, NULL);
}
/* opened at pos with subtitle track n chosen (0 is the first), until want lines of it were read (or seconds went by) */
static MkvSession *watch(double pos, int n, int want, double seconds) {
  nstarts = 0;
  MkvSession *s = mkv_open("http://test/file.mkv", pos, 0);
  int chosen = 0;
  for (double t0 = now_s(); now_s() - t0 < seconds; nap()) {
    if (!chosen && mkv_listed(s)) {
      mkv_select(s, n);
      chosen = 1;
    }
    mkv_set_pos(s, pos, 60);
    if (chosen && mkv_lines_in(s, n, 0, 1e9, NULL, 0, NULL, 0) >= want)
      break;
  }
  return s;
}
static MkvLine ls[8];
static char tb[4096];
static int shows(MkvSession *s, int n, double t, const char *words) { /* how many lines at t say so */
  int k = mkv_lines_at(s, n, t, ls, 8, tb, sizeof tb), r = 0;
  for (int i = 0; i < k; i++)
    r += !strcmp(ls[i].t, words);
  return r;
}

int main(void) {
  char t[120];
  printf("lines_test:\n");
  /* twelve languages translated from the same times */
  for (int s = 0; s < 20; s++)
    for (int k = 1; k <= 12; k++) {
      snprintf(t, sizeof t, "Line %d of language %d", s, k);
      add(k, s * 1000, 900, t);
    }
  add(1, 20000, 900, "if a < b and c > d, <i>then</i> e &amp; f");
  add(1, 21000, 900, "I <3 you");
  add(1, 22000, 900, "Hello<00:00:00.480> there<00:01.900><c> friend</c>, 1 <2.5> 2");
  add(12, 19950, 900, "A start of its own");
  add(2, 45000, 900, " ");
  build(12, 0, 50);
  MkvSession *s = watch(0, 11, 21, 5);
  check("the twelfth language has all its lines", mkv_lines_in(s, 11, 0, 1e9, NULL, 0, NULL, 0) == 21);
  check("... and shows them", shows(s, 11, 7.5, "Line 7 of language 12") == 1);
  mkv_close(s);
  s = watch(0, 0, 23, 5);
  check("a < b and c > d", shows(s, 0, 20.5, "if a < b and c > d, then e & f") == 1);
  check("I <3 you", shows(s, 0, 21.5, "I <3 you") == 1);
  check("WebVTT's word times", shows(s, 0, 22.5, "Hello there friend, 1 <2.5> 2") == 1);
  mkv_close(s);
  s = watch(45, 1, 99, 0.5);
  for (double t0 = now_s(); now_s() - t0 < 2 && mkv_track_status(s, 1) != 1; nap())
    ;
  check("a line with no words does not keep the track waiting", mkv_track_status(s, 1) == 1);
  mkv_close(s);

  /* a styled track drawn plain: a sign that follows the camera, a line for each frame and layer, over a dialogue */
  add(1, 0, 10000, "0,0,Default,,0,0,0,,Stay with me");
  for (int i = 0; i < 6 * 72; i++) {
    snprintf(t, sizeof t, "%d,1,Default,,0,0,0,,{\\pos(%d,200)}SHOP", i + 1, 300 + i);
    add(1, 500 + i * 1000 / 72, 42, t);
  }
  add(1, 12000, 2000, "900,0,Default,,0,0,0,,{\\blur8}A line with a glow");
  add(1, 12000, 2000, "901,1,Default,,0,0,0,,A line with a glow");
  for (int i = 0; i < 11; i++) {
    snprintf(t, sizeof t, "%d,0,Default,,0,0,0,,{\\pos(%d,300)}Sign %d", 950 + i, 100 + i * 100, i);
    add(1, 15000, 2000, t);
  }
  add(1, 15000, 2000, "990,0,Default,,0,0,0,,Said under the signs");
  build(1, 1, 20);
  s = watch(0, 0, 1 + 6 * 72 + 2 + 11 + 1, 8);
  check("signs that start together are all read", mkv_lines_in(s, 0, 14.9, 15.1, NULL, 0, NULL, 0) == 12);
  check("the dialogue stays while a sign moves",
        shows(s, 0, 5.0, "Stay with me") == 1 && shows(s, 0, 5.0, "SHOP") >= 1);
  check("... and after it", shows(s, 0, 9.5, "Stay with me") == 1);
  check("... and goes at its end", mkv_lines_at(s, 0, 10.5, ls, 8, tb, sizeof tb) == 0);
  check("a line drawn in two layers shows once", shows(s, 0, 13, "A line with a glow") == 1);
  check("more signs than fit: the words said are there", shows(s, 0, 16, "Said under the signs") == 1);
  mkv_close(s);

  /* a jump into a song with a line for each letter and frame: what shows then is read before what is over */
  for (int k = 0; k < 90 * 100; k++) {
    snprintf(t, sizeof t, "%d,0,Default,,0,0,0,,{\\pos(%d,200)}x%d", k, k % 1900, k);
    add(1, k * 10, 60, t);
  }
  add(1, 55000, 9000, "9999,0,Default,,0,0,0,,Said since a while");
  build(1, 1, 90);
  s = watch(60, 0, 300, 5);
  int first = -1;
  for (int i = 0; i < nstarts && first < 0; i++)
    if (starts[i] >= clusterAt[10] && starts[i] < clusterAt[80])
      for (first = 10; first < 79 && starts[i] >= clusterAt[first + 1];)
        first++;
  check("after a jump, a line that still shows is read first", first == 55);
  check("... then those of the moment, before any that is over", mkv_lines_in(s, 0, 60, 61, NULL, 0, NULL, 0) > 50);
  mkv_close(s);
  struct timespec ts = { 0, 300000000 };
  nanosleep(&ts, NULL); /* (the readers' threads end by themselves) */
  free(file.b);
  printf(fails ? "lines_test: %d FAILED\n" : "lines_test: all passed\n", fails);
  return fails != 0;
}
