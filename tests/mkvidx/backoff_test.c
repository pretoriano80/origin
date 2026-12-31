/* #404: the MKV subtitle reader after a failed read. A timeout is asked again within seconds (only a busy server, 429
   or 5xx, gets the long wait); a jump of the playhead or another track asks at once even then; a read for the
   playhead's lines gives up sooner than one in the background. A file with two text tracks and Cues at the front is
   built here and served by a stub of the ranged reader that fails the reads of one Cluster on demand. The same file
   without Cues is read by scanning near the playhead: once that reached the end of the file, going back reads again.
   Nor does it need the Clusters' sizes (a file written as a live stream), and where nothing can be read it soon stops
   asking. Run by tests/mkvidx/run.sh. */
#include "core/mkvsubs.h"
#include "core/net.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned char *FILEB;
static long FILEN;
static pthread_mutex_t MU = PTHREAD_MUTEX_INITIALIZER;
enum { CL_A, CL_B, CL_C, NCL };
static const double CL_T[NCL] = { 0, 300, 600 }; /* each Cluster's time, s */
static long long CL_AT[NCL], CL_END[NCL]; /* where each Cluster lies in the file */
static int failCl = -1, failErr, failLeft; /* the reads of this Cluster fail with failErr, failLeft times */
static int reads[NCL], lastTmo[NCL];
static double firstAt[NCL], secondAt[NCL];

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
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
  *out = NULL;
  *got = 0;
  if (total)
    *total = FILEN;
  if (httpStatus)
    *httpStatus = 206;
  pthread_mutex_lock(&MU);
  int fail = 0;
  for (int k = 0; k < NCL; k++)
    if (start >= CL_AT[k] && start < CL_END[k]) {
      reads[k]++;
      lastTmo[k] = timeoutMs;
      if (reads[k] == 1)
        firstAt[k] = now_s();
      else if (reads[k] == 2)
        secondAt[k] = now_s();
      if (k == failCl && failLeft > 0) {
        failLeft--;
        fail = failErr;
      }
    }
  pthread_mutex_unlock(&MU);
  if (fail)
    return fail;
  if (start >= FILEN)
    return NR_HTTP;
  long n = start + len > FILEN ? (long)(FILEN - start) : len;
  *out = malloc(n);
  memcpy(*out, FILEB + start, n);
  *got = n;
  return NR_OK;
}
void plat_thread_background(int level) {
  (void)level;
}

/* ---- the file: every size an 8-byte vint, every CueClusterPosition 8 bytes, so places are known before values */
typedef struct {
  unsigned char *b;
  long n, cap;
} Buf;
static void put(Buf *o, const void *p, long n) {
  if (o->n + n > o->cap) {
    o->cap = (o->n + n) * 2 + 1024;
    o->b = realloc(o->b, o->cap);
  }
  memcpy(o->b + o->n, p, n);
  o->n += n;
}
static void put_id(Buf *o, unsigned id) {
  unsigned char t[4];
  int l = id > 0xFFFFFF ? 4 : id > 0xFFFF ? 3 : id > 0xFF ? 2 : 1;
  for (int i = 0; i < l; i++)
    t[i] = (unsigned char)(id >> (8 * (l - 1 - i)));
  put(o, t, l);
}
static void put_el(Buf *o, unsigned id, const Buf *body) {
  unsigned char t[8] = { 0x01 };
  for (int i = 1; i < 8; i++)
    t[i] = (unsigned char)((unsigned long long)body->n >> (8 * (7 - i)));
  put_id(o, id);
  put(o, t, 8);
  put(o, body->b, body->n);
}
static void put_open(Buf *o, unsigned id, const Buf *body) { /* of unknown size */
  static const unsigned char t[8] = { 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
  put_id(o, id);
  put(o, t, 8);
  put(o, body->b, body->n);
}
static void put_raw(Buf *o, unsigned id, const void *p, int n) {
  Buf b = { 0 };
  put(&b, p, n);
  put_el(o, id, &b);
  free(b.b);
}
static void put_uint(Buf *o, unsigned id, unsigned long long v, int bytes) {
  unsigned char t[8];
  for (int i = 0; i < bytes; i++)
    t[i] = (unsigned char)(v >> (8 * (bytes - 1 - i)));
  put_raw(o, id, t, bytes);
}
static void put_track(Buf *o, int num, int type, const char *codec) {
  Buf t = { 0 };
  put_uint(&t, 0xD7, num, 1);
  put_uint(&t, 0x83, type, 1);
  put_raw(&t, 0x86, codec, (int)strlen(codec));
  put_el(o, 0xAE, &t);
  free(t.b);
}
enum { SIZED, OPEN, BROKEN }; /* the Clusters of a file without Cues; BROKEN: junk of unknown size before the second */
static void build(int cued, int how) {
  long long rel[NCL] = { 0 };
  Buf seg = { 0 };
  long long segData = 0;
  for (int pass = 0; pass < 2; pass++) {
    seg.n = 0;
    Buf info = { 0 }, tracks = { 0 }, cues = { 0 };
    put_uint(&info, 0x2AD7B1, 1000000, 4);
    if (!cued) { /* 605 s, as a float: a scan finds its place by the bitrate */
      static const unsigned char dur[8] = { 0x41, 0x22, 0x76, 0x90, 0, 0, 0, 0 };
      put_raw(&info, 0x4489, dur, 8);
    }
    put_el(&seg, 0x1549A966, &info);
    put_track(&tracks, 1, 1, "V_MPEG4/ISO/AVC");
    put_track(&tracks, 2, 17, "S_TEXT/UTF8");
    put_track(&tracks, 3, 17, "S_TEXT/UTF8");
    put_el(&seg, 0x1654AE6B, &tracks);
    for (int k = 0; k < NCL; k++)
      for (int trk = 2; trk <= 3; trk++) {
        Buf cp = { 0 }, tp = { 0 };
        put_uint(&cp, 0xB3, (unsigned long long)(CL_T[k] * 1000), 4);
        put_uint(&tp, 0xF7, trk, 1);
        put_uint(&tp, 0xF1, rel[k], 8);
        put_el(&cp, 0xB7, &tp);
        put_el(&cues, 0xBB, &cp);
        free(cp.b);
        free(tp.b);
      }
    if (cued)
      put_el(&seg, 0x1C53BB6B, &cues);
    for (int k = 0; k < NCL; k++) {
      rel[k] = seg.n;
      Buf cl = { 0 };
      put_uint(&cl, 0xE7, (unsigned long long)(CL_T[k] * 1000), 4);
      for (int trk = 2; trk <= 3; trk++) {
        unsigned char blk[] = { (unsigned char)(0x80 | trk), 0, 0, 0x80, 'h', 'e', 'l', 'l', 'o' };
        put_raw(&cl, 0xA3, blk, sizeof blk);
      }
      if (!cued) { /* a picture: long, and short in the last Cluster, which a jump to the film's end then finds */
        int n = k + 1 < NCL ? 600000 : 20000;
        unsigned char *pic = calloc(1, n);
        pic[0] = 0x81;
        put_raw(&cl, 0xA3, pic, n);
        free(pic);
      }
      if (how == BROKEN && k == 1)
        put_open(&seg, 0x1549A966, &cl);
      else
        (how == OPEN ? put_open : put_el)(&seg, 0x1F43B675, &cl);
      free(cl.b);
    }
    free(info.b);
    free(tracks.b);
    free(cues.b);
  }
  Buf f = { 0 }, hdr = { 0 };
  put_raw(&hdr, 0x4282, "matroska", 8);
  put_el(&f, 0x1A45DFA3, &hdr);
  free(hdr.b);
  segData = f.n + 4 + 8; /* the Segment's ID and size */
  (how == OPEN ? put_open : put_el)(&f, 0x18538067, &seg);
  free(seg.b);
  FILEB = f.b;
  FILEN = f.n;
  for (int k = 0; k < NCL; k++) {
    CL_AT[k] = segData + rel[k];
    CL_END[k] = k + 1 < NCL ? segData + rel[k + 1] : FILEN;
  }
}

/* ---- the cases ---- */
static int fails;
static void ok(const char *name, int cond) {
  printf("  %-66s %s\n", name, cond ? "ok" : "FAIL");
  if (!cond)
    fails++;
}
static void reset(int cl, int err, int n) {
  pthread_mutex_lock(&MU);
  memset(reads, 0, sizeof reads);
  memset(lastTmo, 0, sizeof lastTmo);
  failCl = cl;
  failErr = err;
  failLeft = n;
  pthread_mutex_unlock(&MU);
}
static int reads_of(int k) {
  pthread_mutex_lock(&MU);
  int n = reads[k];
  pthread_mutex_unlock(&MU);
  return n;
}
static void nap(double s) {
  struct timespec ts = { (time_t)s, (long)((s - (time_t)s) * 1e9) };
  nanosleep(&ts, NULL);
}
/* waits up to secs for the k-th read of Cluster cl; 1 when it came */
static int wait_reads(int cl, int k, double secs) {
  for (double t0 = now_s(); now_s() - t0 < secs; nap(0.01))
    if (reads_of(cl) >= k)
      return 1;
  return 0;
}
int main(void) {
  build(1, SIZED);
  { /* a read that timed out: asked again within seconds, not after 10 */
    reset(CL_A, NR_TIMEOUT, 1);
    MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
    mkv_select(s, 0);
    int got = wait_reads(CL_A, 2, 12);
    ok("timeout: the playhead's Cluster is asked again", got);
    ok("timeout: within 3 s (no 10 s wait as for a busy server)", got && secondAt[CL_A] - firstAt[CL_A] < 3);
    ok("the playhead's read gives up sooner than the background's", lastTmo[CL_A] > 0 && lastTmo[CL_A] < 15000);
    int st = 0;
    for (double t0 = now_s(); now_s() - t0 < 3 && st != 1; nap(0.01))
      st = mkv_track_status(s, 0);
    ok("the track is ready once the read answers", st == 1);
    ok("the rest of the chosen track is read in the background", wait_reads(CL_C, 1, 5) && lastTmo[CL_C] == 15000);
    mkv_close(s);
  }
  { /* a busy server: the long wait stays, but a jump of the playhead reads the new place at once */
    reset(CL_A, NR_BUSY, 1000);
    MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
    mkv_select(s, 0);
    ok("busy: the first read is made", wait_reads(CL_A, 1, 5));
    nap(1.5);
    ok("busy: not asked again within 1.5 s", reads_of(CL_A) == 1);
    double t0 = now_s();
    mkv_set_pos(s, CL_T[CL_B] + 1, -1);
    ok("busy, then a jump: the new place is read within 2 s", wait_reads(CL_B, 1, 2) && now_s() - t0 < 2);
    mkv_close(s);
  }
  { /* a busy server, then another track: asked at once */
    reset(CL_A, NR_BUSY, 1000);
    MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
    mkv_select(s, 0);
    ok("busy: the first read is made", wait_reads(CL_A, 1, 5));
    nap(1.0);
    mkv_select(s, 0);
    nap(0.5);
    ok("busy, the same track chosen again: still waiting", reads_of(CL_A) == 1);
    mkv_select(s, 1);
    ok("busy, then another track: asked again within 1 s", wait_reads(CL_A, 2, 1));
    mkv_close(s);
  }
  nap(0.2); /* (the sessions' threads end after their current read) */
  free(FILEB);
  build(0, SIZED);
  { /* no Cues: the lines near the playhead are found by reading there */
    reset(-1, 0, 0);
    MkvSession *s = mkv_open("http://test/file.mkv", 604, 0);
    mkv_select(s, 0);
    MkvLine l[4];
    char buf[200];
    int got = 0;
    for (double t0 = now_s(); now_s() - t0 < 5 && !got; nap(0.02))
      got = mkv_lines_at(s, 0, 600.5, l, 4, buf, sizeof buf);
    ok("no index: the lines at the end of the film", got && !mkv_lines_at(s, 0, 300.5, l, 4, buf, sizeof buf));
    int st = 0;
    for (double t0 = now_s(); now_s() - t0 < 3 && st != 1; nap(0.02)) {
      mkv_set_pos(s, 604.5, -1);
      st = mkv_track_status(s, 0);
    }
    ok("no index: ready there", st == 1);
    nap(1.5); /* (the scan reaches the end of the file) */
    mkv_set_pos(s, 300, -1);
    got = 0;
    for (double t0 = now_s(); now_s() - t0 < 5 && !got; nap(0.02))
      got = mkv_lines_at(s, 0, 300.5, l, 4, buf, sizeof buf);
    ok("no index, back from the end of the film: lines again", got);
    mkv_close(s);
  }
  nap(0.2);
  free(FILEB);
  build(0, OPEN);
  { /* sizes unknown: the same lines, and each place read once */
    reset(-1, 0, 0);
    MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
    mkv_select(s, 0);
    MkvLine l[4];
    char buf[200];
    static const int at[] = { CL_A, CL_B, CL_C };
    for (int i = 0; i < 3; i++) {
      int got = 0;
      char what[80];
      mkv_set_pos(s, CL_T[at[i]] + 4, -1);
      for (double t0 = now_s(); now_s() - t0 < 5 && !got; nap(0.02))
        got = mkv_lines_at(s, 0, CL_T[at[i]] + 0.5, l, 4, buf, sizeof buf);
      snprintf(what, sizeof what, "Clusters of unknown size: the lines at %.0f s", CL_T[at[i]]);
      ok(what, got);
    }
    nap(1.5); /* (the scan reaches the end of the file) */
    int n = reads_of(CL_A) + reads_of(CL_B) + reads_of(CL_C);
    nap(2.5);
    ok("Clusters of unknown size: then nothing more is read", reads_of(CL_A) + reads_of(CL_B) + reads_of(CL_C) == n);
    mkv_close(s);
  }
  nap(0.2);
  free(FILEB);
  build(0, BROKEN);
  { /* a place the scan cannot pass */
    reset(-1, 0, 0);
    MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
    mkv_select(s, 0);
    nap(8);
    int n = reads_of(CL_A);
    ok("nothing readable further on: it is not asked four times a second", n > 1 && n < 12);
    mkv_set_pos(s, 604, -1);
    MkvLine l[4];
    char buf[200];
    int got = 0;
    for (double t0 = now_s(); now_s() - t0 < 5 && !got; nap(0.02))
      got = mkv_lines_at(s, 0, 600.5, l, 4, buf, sizeof buf);
    ok("and a jump past it is read at once", got);
    mkv_close(s);
  }
  nap(0.2);
  free(FILEB);
  printf(fails ? "mkv back-off: %d FAILED\n" : "mkv back-off: all passed\n", fails);
  return fails != 0;
}
