/* #81: mkvsubs' classification of how a Matroska file's Cues are reached from its FIRST SeekHead (mkv_index_kind).
   Files are built here byte by byte (a first SeekHead, Info, Tracks, an optional second SeekHead, a Cluster, Cues, at
   known places) and served by a stub of the ranged reader that can misbehave (no exact Content-Range, a P2P stream).
   Run by tests/mkvidx/run.sh. */
#include "core/mkvsubs.h"
#include "core/net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- the stubbed reader: serves FILEB, counts strict reads, can refuse them ---- */
static unsigned char *FILEB;
static long FILEN;
static int REFUSE_STRICT, STRICT_READS;
static const unsigned char *TRACK_PRIV; /* the video track's CodecPrivate (hvcC), when set: the codec is then HEVC */
static int TRACK_PRIVN;
static int SOUNDS; /* three sound tracks follow: no language, spa, en-US (the newer element) */
static long long TOTAL_SKEW; /* the size the server reports, off by this (the file changed between reads) */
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
  (void)url;
  (void)timeoutMs;
  *out = NULL;
  *got = 0;
  if (total)
    *total = FILEN + (r->strict ? TOTAL_SKEW : 0);
  if (httpStatus)
    *httpStatus = 206;
  if (r->strict) {
    STRICT_READS++;
    if (REFUSE_STRICT)
      return NR_NORANGE; /* (what net_range_get answers to a 206 without the exact Content-Range) */
  }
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

/* ---- building files: every size is an 8-byte vint, every SeekPosition 8 bytes, so places are known before values */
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
static void put_size(Buf *o, unsigned long long sz) {
  unsigned char t[8] = { 0x01 };
  for (int i = 1; i < 8; i++)
    t[i] = (unsigned char)(sz >> (8 * (7 - i)));
  put(o, t, 8);
}
static void put_el(Buf *o, unsigned id, const Buf *body) {
  put_id(o, id);
  put_size(o, body->n);
  put(o, body->b, body->n);
}
static void put_uint(Buf *o, unsigned id, unsigned long long v, int bytes) {
  Buf b = { 0 };
  unsigned char t[9];
  for (int i = 0; i < bytes; i++)
    t[i] = bytes - 1 - i >= 8 ? 0 : (unsigned char)(v >> (8 * (bytes - 1 - i))); /* a ninth byte is a zero: no shift by 64 */
  put(&b, t, bytes);
  put_el(o, id, &b);
  free(b.b);
}
static void put_raw_el(Buf *o, unsigned id, const unsigned char *p, int n) {
  Buf b = { 0 };
  put(&b, p, n);
  put_el(o, id, &b);
  free(b.b);
}
enum {
  E_EBML = 0x1A45DFA3,
  E_DOCTYPE = 0x4282,
  E_SEGMENT = 0x18538067,
  E_SEEKHEAD = 0x114D9B74,
  E_SEEK = 0x4DBB,
  E_SEEKID = 0x53AB,
  E_SEEKPOS = 0x53AC,
  E_INFO = 0x1549A966,
  E_TSCALE = 0x2AD7B1,
  E_TRACKS = 0x1654AE6B,
  E_TENTRY = 0xAE,
  E_TNUM = 0xD7,
  E_TTYPE = 0x83,
  E_CODEC = 0x86,
  E_CODECPRIV = 0x63A2,
  E_LANG = 0x22B59C,
  E_LANGBCP = 0x22B59D,
  E_CLUSTER = 0x1F43B675,
  E_TIMECODE = 0xE7,
  E_SIMPLEBLOCK = 0xA3,
  E_CUES = 0x1C53BB6B,
  E_CUEPOINT = 0xBB,
  E_CUETIME = 0xB3,
  E_CUETRACKPOS = 0xB7,
  E_CUETRACK = 0xF7,
  E_CUECLPOS = 0xF1,
  E_VOID = 0xEC
};
typedef struct {
  unsigned which; /* the element named (E_CUES, E_SEEKHEAD...) */
  int target; /* index of the element it names in the layout, -1 = use pos */
  long long pos; /* a raw SeekPosition (for broken files) */
  int idLen; /* 0 = the ID's own length; else a forced SeekID length (broken) */
  int posLen; /* 0 = 8 */
} Seek;
typedef struct {
  unsigned id;
  Seek s[6];
  int ns;
  int truncate; /* the element's declared size runs past the file */
  long pad; /* a Void this long inside a Cluster (to push what follows past the head) */
} Part;
static void part_body(const Part *p, const long long *rel, Buf *body) {
  if (p->id == E_SEEKHEAD) {
    for (int k = 0; k < p->ns; k++) {
      const Seek *s = &p->s[k];
      Buf e = { 0 };
      unsigned char idb[4];
      int l = s->which > 0xFFFFFF ? 4 : s->which > 0xFFFF ? 3 : s->which > 0xFF ? 2 : 1;
      for (int i = 0; i < l; i++)
        idb[i] = (unsigned char)(s->which >> (8 * (l - 1 - i)));
      if (s->idLen) { /* broken: a SeekID whose length does not match its marker */
        unsigned char bad[5] = { 0x00, idb[0], idb[1 % l], idb[2 % l], idb[3 % l] };
        put_raw_el(&e, E_SEEKID, bad, s->idLen);
      } else
        put_raw_el(&e, E_SEEKID, idb, l);
      put_uint(&e, E_SEEKPOS, s->target >= 0 ? (unsigned long long)rel[s->target] : (unsigned long long)s->pos,
               s->posLen ? s->posLen : 8);
      put_el(body, E_SEEK, &e);
      free(e.b);
    }
  } else if (p->id == E_INFO)
    put_uint(body, E_TSCALE, 1000000, 4);
  else if (p->id == E_TRACKS) {
    Buf t = { 0 };
    put_uint(&t, E_TNUM, 1, 1);
    put_uint(&t, E_TTYPE, 1, 1);
    if (TRACK_PRIV) {
      put_raw_el(&t, E_CODEC, (const unsigned char *)"V_MPEGH/ISO/HEVC", 16);
      put_raw_el(&t, E_CODECPRIV, TRACK_PRIV, TRACK_PRIVN);
    } else
      put_raw_el(&t, E_CODEC, (const unsigned char *)"V_MPEG4/ISO/AVC", 15);
    put_el(body, E_TENTRY, &t);
    free(t.b);
    for (int k = 0; SOUNDS && k < 3; k++) {
      Buf a = { 0 };
      put_uint(&a, E_TNUM, 2 + k, 1);
      put_uint(&a, E_TTYPE, 2, 1);
      put_raw_el(&a, E_CODEC, (const unsigned char *)"A_AAC", 5);
      if (k)
        put_raw_el(&a, k == 1 ? E_LANG : E_LANGBCP, (const unsigned char *)(k == 1 ? "spa" : "en-US"), k == 1 ? 3 : 5);
      put_el(body, E_TENTRY, &a);
      free(a.b);
    }
  } else if (p->id == E_CLUSTER) {
    put_uint(body, E_TIMECODE, 0, 1);
    unsigned char blk[8] = { 0x81, 0, 0, 0x80, 1, 2, 3, 4 };
    put_raw_el(body, E_SIMPLEBLOCK, blk, 8);
    if (p->pad > 0) {
      unsigned char *z = calloc(1, p->pad);
      put_raw_el(body, E_VOID, z, (int)p->pad);
      free(z);
    }
  } else if (p->id == E_CUES) {
    Buf cp = { 0 }, tp = { 0 };
    put_uint(&cp, E_CUETIME, 0, 1);
    put_uint(&tp, E_CUETRACK, 1, 1);
    put_uint(&tp, E_CUECLPOS, 0, 8);
    put_el(&cp, E_CUETRACKPOS, &tp);
    put_el(body, E_CUEPOINT, &cp);
    free(cp.b);
    free(tp.b);
  } else if (p->id == E_VOID) {
    long k = p->pad > 0 ? p->pad : 16;
    unsigned char *z = calloc(1, k);
    put(body, z, k);
    free(z);
  }
}
/* the file: an EBML header, then a Segment holding the parts in order; SeekPositions relative to the Segment's data */
static void build(const Part *parts, int np) {
  long long rel[16];
  Buf seg = { 0 };
  for (int pass = 0; pass < 2; pass++) {
    seg.n = 0;
    for (int k = 0; k < np; k++) {
      rel[k] = seg.n;
      Buf body = { 0 };
      part_body(&parts[k], rel, &body);
      put_id(&seg, parts[k].id);
      put_size(&seg, parts[k].truncate ? (unsigned long long)body.n + 100000 : (unsigned long long)body.n);
      put(&seg, body.b, body.n);
      free(body.b);
    }
  }
  Buf f = { 0 }, hdr = { 0 };
  put_raw_el(&hdr, E_DOCTYPE, (const unsigned char *)"matroska", 8);
  put_el(&f, E_EBML, &hdr);
  put_el(&f, E_SEGMENT, &seg);
  free(hdr.b);
  free(seg.b);
  free(FILEB);
  FILEB = f.b;
  FILEN = f.n;
}

/* ---- running one case ---- */
static int fails;
static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
static const char *kname(int k) {
  static const char *const n[] = { "PENDING", "UNKNOWN", "DIRECT", "CHAINED", "ABSENT" };
  return k >= 0 && k <= 4 ? n[k] : "?";
}
static void check(const char *name, int want, int ask, int p2p, int expectStrictReads) {
  STRICT_READS = 0;
  MkvSession *s = mkv_open_index("http://test/file.mkv", 0, p2p, ask);
  int k = MKV_IDX_PENDING;
  for (double t0 = now_s(); now_s() - t0 < 10;) {
    k = mkv_index_kind(s);
    if (k != MKV_IDX_PENDING)
      break;
    struct timespec ts = { 0, 2000000 };
    nanosleep(&ts, NULL);
  }
  mkv_close(s);
  int ok = k == want && (expectStrictReads < 0 || STRICT_READS == expectStrictReads);
  printf("  %-58s %-8s %s\n", name, kname(k), ok ? "ok" : "FAIL");
  if (!ok) {
    printf("    wanted %s, %d strict read(s) (got %d)\n", kname(want), expectStrictReads, STRICT_READS);
    fails++;
  }
}

/* #364: the video track's chroma format from its hvcC. Real records (HEVCDecoderConfigurationRecord: 22 bytes, then one
   VPS array) of three encodes: Main 10 4:2:0, Format Range Extensions 4:2:2 10-bit and 4:4:4 10-bit */
#define HVCC(profile, compat, c0, chroma)                                                                  \
  { 0x01,   profile, compat, 0x00, 0x00, 0x00, c0,   0x00, 0x00, 0x00, 0x00, 0x00, 0x99, 0xF0, 0x00, 0xFC, \
    chroma, 0xFA,    0xFA,   0x00, 0x00, 0x0F, 0x01, 0xA0, 0x00, 0x01, 0x00, 0x04, 0x40, 0x01, 0x0C, 0x01 }
static const unsigned char HVCC_420[] = HVCC(0x02, 0x20, 0x90, 0xFD); /* Main 10 */
static const unsigned char HVCC_422[] = HVCC(0x04, 0x08, 0x90, 0xFE); /* RExt, 4:2:2 */
static const unsigned char HVCC_444[] = HVCC(0x04, 0x08, 0x84, 0xFF); /* RExt, 4:4:4 */
static const unsigned char HVCC_GREY[] = HVCC(0x04, 0x08, 0x84, 0xFC);
static const unsigned char HVCC_BADVER[] = HVCC(0x04, 0x08, 0x84, 0xFF); /* (patched to version 2 below) */
static void check_chroma(const char *name, const unsigned char *priv, int n, int want) {
  Part p[] = { { E_INFO }, { E_TRACKS }, { E_CLUSTER } };
  TRACK_PRIV = priv;
  TRACK_PRIVN = n;
  build(p, 3);
  TRACK_PRIV = NULL;
  MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
  int c = -1, listed = 0;
  for (double t0 = now_s(); now_s() - t0 < 10;) {
    listed = mkv_listed(s);
    if (listed)
      break;
    struct timespec ts = { 0, 2000000 };
    nanosleep(&ts, NULL);
  }
  if (listed)
    c = mkv_video_chroma(s);
  mkv_close(s);
  int ok = listed && c == want;
  printf("  %-58s %-8d %s\n", name, c, ok ? "ok" : "FAIL");
  if (!ok) {
    printf("    wanted %d (listed %d)\n", want, listed);
    fails++;
  }
}
/* a track without a language is English by the format, but nobody said so */
static void check_unsaid(void) {
  Part p[] = { { E_INFO }, { E_TRACKS }, { E_CLUSTER } };
  SOUNDS = 1;
  build(p, 3);
  SOUNDS = 0;
  MkvSession *s = mkv_open("http://test/file.mkv", 0, 0);
  for (double t0 = now_s(); now_s() - t0 < 10 && !mkv_listed(s);) {
    struct timespec ts = { 0, 2000000 };
    nanosleep(&ts, NULL);
  }
  MkvAudio a[4];
  int n = mkv_audio_tracks(s, a, 4), ok = n == 3 && !strcmp(a[0].lang, "eng") && a[0].unsaid &&
                                          !strcmp(a[1].lang, "spa") && !a[1].unsaid && !strcmp(a[2].lang, "en-US") &&
                                          !a[2].unsaid;
  mkv_close(s);
  printf("  %-58s %-8d %s\n", "the language of a sound track, said or not", n, ok ? "ok" : "FAIL");
  fails += !ok;
}

#define BIG 100000 /* a Cluster this big puts what follows it past the 64 KB head */
/* mkvidx_test FILE=KIND...: real files (KIND direct, chained, absent, unknown) instead of the built ones */
static int real_files(int argc, char **argv) {
  static const char *const kinds[] = { "pending", "unknown", "direct", "chained", "absent" };
  for (int a = 1; a < argc; a++) {
    char path[1024];
    snprintf(path, sizeof path, "%s", argv[a]);
    char *eq = strrchr(path, '=');
    if (!eq)
      return 2;
    *eq = 0;
    int want = -1;
    for (int k = 0; k < 5; k++)
      if (!strcmp(eq + 1, kinds[k]))
        want = k;
    FILE *f = fopen(path, "rb");
    if (!f || want < 0)
      return 2;
    fseek(f, 0, SEEK_END);
    FILEN = ftell(f);
    fseek(f, 0, SEEK_SET);
    free(FILEB);
    FILEB = malloc(FILEN);
    if (fread(FILEB, 1, FILEN, f) != (size_t)FILEN)
      return 2;
    fclose(f);
    check(path, want, 1, 0, -1);
  }
  free(FILEB);
  printf(fails ? "mkvidx (files): %d FAILED\n" : "mkvidx (files): all passed\n", fails);
  return fails != 0;
}
int main(int argc, char **argv) {
  if (argc > 1)
    return real_files(argc, argv);
  /* layouts; indices: 0 = first SeekHead */
  { /* A: the first head names the Cues at the end */
    Part p[] = { { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 }, { E_CUES, 4 } }, 3 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_CUES } };
    build(p, 5);
    check("Cues at the end, named by the first SeekHead", MKV_IDX_DIRECT, 1, 0, 0);
  }
  { /* Jellyfin B: a second head at the end, the Cues still named by the first */
    Part p[] = { { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 }, { E_CUES, 4 }, { E_SEEKHEAD, 5 } }, 4 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_CUES },
                 { E_SEEKHEAD, { { E_CUES, 4 } }, 1 } };
    build(p, 6);
    check("Cues named by both heads (Jellyfin B)", MKV_IDX_DIRECT, 1, 0, 0);
  }
  { /* Cues before the first Cluster, named by no head */
    Part p[] = { { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 } }, 2 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CUES },
                 { E_CLUSTER, .pad = BIG } };
    build(p, 5);
    check("Cues at the front, named by no head", MKV_IDX_DIRECT, 1, 0, 0);
  }
  /* the #81 / Jellyfin C-D layout: the first head names only a second head at the end, which names the Cues */
  Part chained[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 5 } }, 1 },
                     { E_INFO },
                     { E_TRACKS },
                     { E_CLUSTER, .pad = BIG },
                     { E_CUES },
                     { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 }, { E_CUES, 4 } }, 3 } };
  build(chained, 6);
  check("chained: second head at the end names the Cues", MKV_IDX_CHAINED, 1, 0, 1);
  check("chained, not asked (no extra read)", MKV_IDX_UNKNOWN, 0, 0, 0);
  check("chained, a P2P stream (no tail read)", MKV_IDX_UNKNOWN, 1, 1, 0);
  REFUSE_STRICT = 1;
  check("chained, the server sends no exact Content-Range", MKV_IDX_UNKNOWN, 1, 0, 1);
  REFUSE_STRICT = 0;
  { /* the second head inside the head's bytes (before the first Cluster): no extra read, asked or not */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 3 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 }, { E_CUES, 5 } }, 3 },
                 { E_CLUSTER, .pad = BIG },
                 { E_CUES } };
    build(p, 6);
    check("chained, second head within the head's bytes", MKV_IDX_CHAINED, 0, 0, 0);
  }
  { /* no Cues anywhere, the first head complete */
    Part p[] = { { E_SEEKHEAD, { { E_INFO, 1 }, { E_TRACKS, 2 } }, 2 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG } };
    build(p, 4);
    check("no Cues, no second head", MKV_IDX_ABSENT, 1, 0, 0);
  }
  { /* the second head names no Cues either */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 4 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_INFO, 1 } }, 1 } };
    build(p, 5);
    check("chained, but neither head names Cues", MKV_IDX_UNKNOWN, 1, 0, 1);
  }
  /* broken files: never CHAINED, never a crash or a hang */
  { /* the link points at itself */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 0 } }, 1 }, { E_INFO }, { E_TRACKS }, { E_CLUSTER, .pad = BIG } };
    build(p, 4);
    check("broken: first head links to itself", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  { /* the link points past the file */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, -1, 50000000 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG } };
    build(p, 4);
    check("broken: link past the end of the file", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  { /* the link points at a Cluster, not a SeekHead */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 3 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_CLUSTER } };
    build(p, 5);
    check("broken: link points at a Cluster", MKV_IDX_UNKNOWN, 1, 0, 1);
  }
  { /* the second head names Cues past the end of the file */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 4 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_CUES, -1, 90000000 } }, 1 } };
    build(p, 5);
    check("broken: second head's Cues past the file", MKV_IDX_UNKNOWN, 1, 0, 1);
  }
  { /* a SeekID whose length does not match its EBML marker */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 4, .idLen = 3 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_CUES, 3 } }, 1 } };
    build(p, 5);
    check("broken: SeekID not a valid EBML ID", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  { /* a SeekPosition of 9 bytes */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 4, .posLen = 9 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_CUES, 3 } }, 1 } };
    build(p, 5);
    check("broken: SeekPosition longer than 8 bytes", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  { /* the second head's declared size runs past the file */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 4 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_CUES, 3 } }, 1, .truncate = 1 } };
    build(p, 5);
    check("broken: second head cut short", MKV_IDX_UNKNOWN, 1, 0, 1);
  }
  { /* a reserved SeekID (all value bits set) */
    Part p[] = { { E_SEEKHEAD, { { 0x1FFFFFFF, 4 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_CLUSTER, .pad = BIG },
                 { E_SEEKHEAD, { { E_CUES, 3 } }, 1 } };
    build(p, 5);
    check("broken: reserved SeekID", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  { /* chained, but a Void pushes the first Cluster past the head: no proof that no Cues come before it */
    Part p[] = { { E_SEEKHEAD, { { E_SEEKHEAD, 6 } }, 1 },
                 { E_INFO },
                 { E_TRACKS },
                 { E_VOID, .pad = 200000 },
                 { E_CLUSTER },
                 { E_CUES },
                 { E_SEEKHEAD, { { E_CUES, 5 } }, 1 } };
    build(p, 7);
    check("chained, the head ends before the first Cluster", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  build(chained, 6);
  TOTAL_SKEW = 1000;
  check("chained, the file's size changed between reads", MKV_IDX_UNKNOWN, 1, 0, 1);
  TOTAL_SKEW = 0;
  { /* not Matroska at all */
    free(FILEB);
    FILEN = 70000;
    FILEB = calloc(1, FILEN);
    memcpy(FILEB, "RIFF....AVI ", 12);
    check("not Matroska", MKV_IDX_UNKNOWN, 1, 0, 0);
  }
  /* the chroma format of an HEVC track, read from the head (#364) */
  check_chroma("hvcC Main 10: 4:2:0", HVCC_420, sizeof HVCC_420, 1);
  check_chroma("hvcC RExt: 4:2:2", HVCC_422, sizeof HVCC_422, 2);
  check_chroma("hvcC RExt: 4:4:4", HVCC_444, sizeof HVCC_444, 3);
  check_chroma("hvcC RExt: monochrome", HVCC_GREY, sizeof HVCC_GREY, 0);
  check_chroma("hvcC cut short (21 bytes)", HVCC_444, 21, -1);
  {
    unsigned char bad[sizeof HVCC_BADVER];
    memcpy(bad, HVCC_BADVER, sizeof bad);
    bad[0] = 2;
    check_chroma("hvcC of another version", bad, sizeof bad, -1);
  }
  check_chroma("an AVC track has no HEVC chroma", NULL, 0, -1);
  check_unsaid();
  if (mkv_hevc_chroma(NULL, 40) != -1 || mkv_hevc_chroma(HVCC_444, 0) != -1) {
    printf("  mkv_hevc_chroma on nothing: FAIL\n");
    fails++;
  }
  free(FILEB);
  printf(fails ? "mkvidx: %d FAILED\n" : "mkvidx: all passed\n", fails);
  return fails != 0;
}
