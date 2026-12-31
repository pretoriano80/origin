#include "core/dcache.h"
#include "core/debuglog.h"
#include "core/net.h"
#include "platform/mem.h"
#include "platform/plat.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef DC_SHIFT
#define DC_SHIFT 23 /* (a test uses smaller pieces) */
#endif
#define PIECE (1LL << DC_SHIFT)
#define BLOCK 65536LL /* what a piece is filled in; the player gets whole ones */
#define NBLOCK ((int)(PIECE / BLOCK))
#define SLOTS 16
#define SLOTS_MIN 5
#define NFETCH 4
#define SIDE_AHEAD (PIECE / 2) /* how far a request that is not the playback is read ahead of */
#define RUN_MIN (2 * PIECE) /* what is here already, and shorter than this, does not end the reading ahead */
#ifndef DC_AHEAD
#define DC_AHEAD (4LL << 30) /* the furthest the drive is filled ahead of the player */
#endif
#define QUIET_S 3 /* a download that brought data and then nothing for this long is begun again on a new connection */
#define FIRST_S                                                                                        \
  8 /* the first data of a new one; FIRST_LONG_S once that failed twice (a server that takes its time) \
     */
#define FIRST_LONG_S 15
#define RATE_S 10.0 /* the speed is that of about the last this many seconds */
#define GIVE_UP_S 40 /* the player's request ends after waiting this long for the network */

typedef struct {
  int piece, writing; /* piece -1: free */
  unsigned char *b;
  uint64_t have[2];
} Slot;
typedef struct Client {
  long long pos, sent;
  unsigned id;
  int open; /* no end was asked for: how a player reads on */
  int waiting;
  struct Client *next;
} Client;
typedef struct Sess Sess;
typedef struct {
  Sess *s;
  long long at, pos, end; /* asked from, reached, up to */
  int main, stop, ok, status, got, skip;
  Client *own;
  double held; /* seconds it waited here, not on the network */
  int holding; /* it waits here now */
  double lastAt; /* when its last data came */
  const char *why; /* what ended it, when that was here */
  char hdr[1024];
  size_t hl;
  long long crStart, crTotal;
  int list; /* an HLS playlist */
} Fetch;
enum { S_NEW, S_READY, S_PASS };
struct Sess {
  pthread_mutex_t lk;
  pthread_cond_t cv;
  int refs, stop, state, loading, infoSaved;
  unsigned char key[32];
  char *url, *req, *resp;
  char dir[1200], hdr[1024];
  uint64_t minTotal, cap;
  long long (*room)(const char *, uint64_t, uint64_t);
  int (*opened)(const char *);
  void (*closed)(const char *);
  long long total;
  int np;
  unsigned char *disk; /* per piece: 1 on the drive */
  int diskOn, diskBad, noRoom, wrongFile;
  double noRoomAt;
  long long budget;
  double budgetAt;
  Slot sl[SLOTS];
  int maxs;
  Client *cl, *main;
  unsigned nextCl, mainId;
  long long play; /* where the player reads; -1 not known yet */
  long long chainEnd, chain; /* requests with an end, one after another: how some readers go on */
  Fetch *f[NFETCH];
  int full, threads;
  int failN, failStatus;
  double failAt;
  double rateAt, rateB, rateS, waited, wroteS, saidAt, touchedAt;
  long long netB, rateFrom, fromRam, fromUsb, fromNet, wroteB;
  int dropped;
};
typedef struct {
  char magic[8];
  uint32_t version, done;
  uint64_t total, play;
  unsigned char key[32];
  char hdr[1024];
} Info;

static pthread_mutex_t gmu = PTHREAD_MUTEX_INITIALIZER; /* taken before a session's own, never after it */
static Sess *cur;

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec / 1e9;
}
static void wait_ms(Sess *s, int ms) {
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  t.tv_nsec += (long)ms * 1000000L;
  t.tv_sec += t.tv_nsec / 1000000000L;
  t.tv_nsec %= 1000000000L;
  pthread_cond_timedwait(&s->cv, &s->lk, &t);
}
static int send_all(int fd, const void *p, size_t n) {
  const char *c = p;
  while (n) {
    ssize_t k = send(fd, c, n, MSG_NOSIGNAL);
    if (k <= 0)
      return 0;
    c += k;
    n -= (size_t)k;
  }
  return 1;
}
static int gone(int fd) { /* the player closed its end */
  struct pollfd p = { fd, POLLIN, 0 };
  char c;
  if (poll(&p, 1, 0) <= 0)
    return 0;
  return (p.revents & (POLLERR | POLLNVAL)) || recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT) == 0;
}
#define MB(b) ((long long)(b) >> 20)

/* ---- pieces (all under lk) ---- */
static long long piece_len(const Sess *s, int p) {
  long long at = (long long)p << DC_SHIFT;
  return s->total - at < PIECE ? s->total - at : PIECE;
}
static int blocks_of(const Sess *s, int p) {
  return (int)((piece_len(s, p) + BLOCK - 1) / BLOCK);
}
static int bit(const Slot *k, int b) {
  return (int)(k->have[b >> 6] >> (b & 63) & 1);
}
static Slot *slot_of(Sess *s, int p) {
  for (int i = 0; i < SLOTS; i++)
    if (s->sl[i].b && s->sl[i].piece == p)
      return &s->sl[i];
  return NULL;
}
static int slot_missing(const Sess *s, const Slot *k, int from) { /* the first block not there; -1 none */
  for (int b = from, n = blocks_of(s, k->piece); b < n; b++)
    if (!bit(k, b))
      return b;
  return -1;
}
static int whole(Sess *s, int p) {
  Slot *k;
  return s->disk[p] || ((k = slot_of(s, p)) && slot_missing(s, k, 0) < 0);
}
static int there(Sess *s, long long pos) {
  int p = (int)(pos >> DC_SHIFT);
  Slot *k;
  return s->disk[p] || ((k = slot_of(s, p)) && bit(k, (int)((pos & (PIECE - 1)) / BLOCK)));
}
static int using_disk(const Sess *s) {
  return s->diskOn && !s->noRoom;
}
static long long ahead_max(const Sess *s) {
  long long ram = (long long)(s->maxs - 3) << DC_SHIFT, usb = DC_AHEAD;
  if (!using_disk(s))
    return ram;
  if (s->cap && (long long)(s->cap / 2) < usb)
    usb = (long long)(s->cap / 2);
  return usb > ram ? usb : ram;
}
/* the first place from `from` on that is not here, at most up to `to` (then to) */
static long long first_gap(Sess *s, long long from, long long to) {
  if (to > s->total)
    to = s->total;
  while (from < to) {
    int p = (int)(from >> DC_SHIFT);
    long long at = (long long)p << DC_SHIFT;
    if (!s->disk[p]) {
      Slot *k = slot_of(s, p);
      int b0 = (int)((from - at) / BLOCK), b = k ? slot_missing(s, k, b0) : b0;
      if (b >= 0) {
        long long g = at + b * BLOCK;
        return g > to ? to : g > from ? g : from;
      }
    }
    from = at + PIECE;
  }
  return to;
}
static int in_use(Sess *s, int p) { /* a reader or a download is in it */
  for (Client *c = s->cl; c; c = c->next)
    if (c->pos >> DC_SHIFT == p)
      return 1;
  for (int i = 0; i < NFETCH; i++)
    if (s->f[i] && s->f[i]->pos >> DC_SHIFT == p)
      return 1;
  return 0;
}
/* memory for a piece. What is on the drive goes first, the furthest from the player; then what lies behind it (with a
   drive that has fallen behind, only once little is ready ahead); a request that is not the playback may take a piece
   far ahead. NULL: none can go now */
static Slot *slot_get(Sess *s, int p, int main) {
  Slot *k = slot_of(s, p), *freeOne = NULL, *best = NULL;
  if (k)
    return k;
  int n = 0, at = s->play >= 0 ? (int)(s->play >> DC_SHIFT) : p, bestRank = 9, bestFar = -1;
  int lim = at + (int)(ahead_max(s) >> DC_SHIFT) + 1;
  int low = s->play < 0 || first_gap(s, s->play, s->play + 4 * PIECE) < s->play + 4 * PIECE;
  for (int i = 0; i < SLOTS; i++) {
    Slot *o = &s->sl[i];
    if (!o->b) {
      freeOne = freeOne ? freeOne : o;
      continue;
    }
    n++;
    if (o->writing || in_use(s, o->piece))
      continue;
    int far = abs(o->piece - at), out = o->piece < at || o->piece > lim, rank;
    if (s->disk[o->piece])
      rank = 0;
    else if (out && (!using_disk(s) || low || !main))
      rank = 1;
    else if (!main)
      rank = 2;
    else
      continue;
    if (rank < bestRank || (rank == bestRank && far > bestFar))
      best = o, bestRank = rank, bestFar = far;
  }
  if (n < s->maxs && freeOne && (freeOne->b = malloc((size_t)PIECE)))
    k = freeOne;
  else if (best) {
    k = best;
    if (bestRank == 1 && s->diskOn && slot_missing(s, k, 0) < 0)
      s->dropped++;
  } else
    return NULL;
  k->piece = p;
  k->have[0] = k->have[1] = 0;
  return k;
}

/* ---- the title's folder ---- */
static int info_path(const Sess *s, char *o, size_t cap, const char *name) {
  return snprintf(o, cap, "%s/%s", s->dir, name) < (int)cap;
}
static void piece_path(const Sess *s, int p, int tmp, char *o, size_t cap) {
  snprintf(o, cap, "%s/%s%05d.%s", s->dir, tmp ? "." : "", p, tmp ? "tmp" : "pc");
}
static int info_save(const Sess *s, long long play) {
  Info i;
  memset(&i, 0, sizeof i);
  memcpy(i.magic, "ORIGDC3", 8);
  i.version = DC_SHIFT;
  i.total = (uint64_t)s->total;
  i.play = play > 0 ? (uint64_t)play : 0;
  i.done = play > s->total / 100 * 92;
  memcpy(i.key, s->key, 32);
  snprintf(i.hdr, sizeof i.hdr, "%s", s->hdr);
  char p[1300], t[1300];
  if (!info_path(s, p, sizeof p, DC_INFO) || !info_path(s, t, sizeof t, "." DC_INFO ".tmp"))
    return 0;
  FILE *f = fopen(t, "wb");
  if (!f)
    return 0;
  int ok = fwrite(&i, sizeof i, 1, f) == 1 && !fflush(f) && !fsync(fileno(f));
  ok = !fclose(f) && ok;
  if (!ok || rename(t, p)) {
    unlink(t);
    return 0;
  }
  return 1;
}
static void dir_empty(const char *dir) {
  DIR *d = opendir(dir);
  struct dirent *e;
  char p[1500];
  while (d && (e = readdir(d)))
    if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") &&
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < (int)sizeof p)
      unlink(p);
  if (d)
    closedir(d);
}
static int set_total(Sess *s, long long total) {
  long long np = (total + PIECE - 1) >> DC_SHIFT;
  if (total <= 0 || np > 1 << 20 || !(s->disk = calloc((size_t)np, 1)))
    return 0;
  s->total = total;
  s->np = (int)np;
  return 1;
}
/* what an earlier play left on the drive: the file's size and type, and its pieces. Without lk: everyone else waits
   for `loading` to end. 1: the file is known */
static int dir_load(Sess *s) {
  struct stat st;
  if ((mkdir(s->dir, 0700) && errno != EEXIST) || lstat(s->dir, &st) || !S_ISDIR(st.st_mode) ||
      st.st_uid != geteuid()) {
    s->diskOn = 0;
    return 0;
  }
  char p[1500];
  Info i;
  FILE *f = info_path(s, p, sizeof p, DC_INFO) ? fopen(p, "rb") : NULL;
  int ok = f && fread(&i, sizeof i, 1, f) == 1 && !memcmp(i.magic, "ORIGDC3", 8) && i.version == DC_SHIFT &&
           !memcmp(i.key, s->key, 32) && memchr(i.hdr, 0, sizeof i.hdr) && i.total >= s->minTotal &&
           set_total(s, (long long)i.total);
  if (f)
    fclose(f);
  if (!ok) {
    dir_empty(s->dir); /* (nothing of use: another version's, or a write cut short) */
    return 0;
  }
  snprintf(s->hdr, sizeof s->hdr, "%s", i.hdr);
  DIR *d = opendir(s->dir);
  struct dirent *e;
  int n = 0;
  while (d && (e = readdir(d))) {
    int pc = -1;
    char x;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, DC_INFO) ||
        snprintf(p, sizeof p, "%s/%s", s->dir, e->d_name) >= (int)sizeof p)
      continue;
    if (sscanf(e->d_name, "%d.p%c", &pc, &x) == 2 && x == 'c' && pc >= 0 && pc < s->np && !lstat(p, &st) &&
        S_ISREG(st.st_mode) && st.st_size == piece_len(s, pc)) {
      s->disk[pc] = 1;
      n++;
    } else
      unlink(p);
  }
  if (d)
    closedir(d);
  s->infoSaved = 1;
  utime(info_path(s, p, sizeof p, DC_INFO) ? p : s->dir, NULL);
  SB_DEBUG_LOG("[ahead] on the drive already: %d of %d pieces (%lld MB of %lld)\n", n, s->np, MB(n * PIECE),
               MB(s->total));
  return 1;
}

/* ---- a session's life ---- */
static void sess_unref(Sess *s) { /* lk held; it is let go here */
  int last = --s->refs == 0;
  pthread_mutex_unlock(&s->lk);
  if (!last)
    return;
  if (s->wrongFile && s->diskOn)
    dir_empty(s->dir);
  else if (s->state == S_READY && s->diskOn && s->play >= 0)
    info_save(s, s->play); /* (played to its end or not: the first to go when room is needed) */
  if (s->opened && s->closed)
    s->closed(s->dir);
  for (int i = 0; i < SLOTS; i++)
    free(s->sl[i].b);
  pthread_cond_destroy(&s->cv);
  pthread_mutex_destroy(&s->lk);
  free(s->disk);
  free(s->url);
  free(s->req);
  free(s->resp);
  free(s);
}
/* Mb/s of late, while a download was free to run; 0 not known yet */
static double rate(const Sess *s) {
  return s->rateS >= 2 ? s->rateB * 8 / 1e6 / s->rateS : 0;
}
static void rate_tick(Sess *s, double now) {
  double dt = now - s->rateAt;
  if (s->rateAt > 0 && dt < 1)
    return;
  int idle = s->full || !(s->rateAt > 0); /* (all that may be ready is: the network is not what it waits for) */
  for (int i = 0; i < NFETCH; i++)
    idle |= s->f[i] && s->f[i]->main && s->f[i]->holding;
  if (!idle) {
    double k = dt < RATE_S ? 1 - dt / RATE_S : 0;
    s->rateB = s->rateB * k + (double)(s->netB - s->rateFrom);
    s->rateS = s->rateS * k + dt;
  }
  s->rateAt = now;
  s->rateFrom = s->netB;
}
static void say_locked(Sess *s, const char *what) {
  long long a = s->play >= 0 && s->total ? first_gap(s, s->play, s->total) - s->play : 0;
  int held = 0;
  for (int i = 0; i < SLOTS; i++)
    held += s->sl[i].b != NULL;
  SB_DEBUG_LOG(
      "[ahead] %s: at %lld of %lld MB, %lld MB ready; %lld MB in memory; in at %.0f Mb/s; drive %s, %.0f MB/s, "
      "%d not saved; given from memory %lld, drive %lld, network %lld MB; waited %.1f s\n",
      what, MB(s->play < 0 ? 0 : s->play), MB(s->total), MB(a), MB(held * PIECE), rate(s),
      s->diskOn   ? s->noRoom ? "full" : "on"
      : s->dir[0] ? "given up"
                  : "none",
      s->wroteS > 0 ? s->wroteB / 1048576.0 / s->wroteS : 0, s->dropped, MB(s->fromRam), MB(s->fromUsb), MB(s->fromNet),
      s->waited);
}
static void sess_end(Sess *s) { /* gmu held, and the global's reference */
  pthread_mutex_lock(&s->lk);
  s->stop = 1;
  if (s->state == S_READY)
    say_locked(s, "left");
  for (int i = 0; i < SLOTS; i++)
    if (!s->sl[i].writing) {
      free(s->sl[i].b);
      s->sl[i].b = NULL;
    }
  pthread_cond_broadcast(&s->cv);
  sess_unref(s);
}
void dc_end(void) {
  pthread_mutex_lock(&gmu);
  Sess *s = cur;
  cur = NULL;
  if (s)
    sess_end(s);
  pthread_mutex_unlock(&gmu);
}
static int ram_slots(void) { /* 128 MiB at most, and 300 MB are left to the rest of the TV */
  int mb = plat_mem_free_mb();
  long long n = mb < 0 ? 8 : ((long long)(mb - 300) << 20) >> DC_SHIFT;
  return n < SLOTS_MIN ? SLOTS_MIN : n > SLOTS ? SLOTS : (int)n;
}
static Sess *sess_for(const DcOpen *o) { /* the session of this file, with a reference; NULL no memory */
  pthread_mutex_lock(&gmu);
  Sess *s = cur;
  if (s && !memcmp(s->key, o->key, 32) && !strcmp(s->dir, o->dir)) {
    pthread_mutex_lock(&s->lk);
    if (strcmp(s->url, o->url)) { /* a refreshed link to the same file: it goes on from there */
      char *u = strdup(o->url);
      if (u) {
        free(s->url);
        s->url = u;
        s->failN = 0;
      }
    }
    s->refs++;
    pthread_mutex_unlock(&gmu);
    while (s->loading)
      wait_ms(s, 200);
    pthread_mutex_unlock(&s->lk);
    return s;
  }
  if (s)
    sess_end(s);
  cur = NULL;
  s = calloc(1, sizeof *s);
  if (s) {
    pthread_mutex_init(&s->lk, NULL);
    pthread_cond_init(&s->cv, NULL);
    s->refs = 2;
    memcpy(s->key, o->key, 32);
    s->url = strdup(o->url);
    s->req = strdup(o->req ? o->req : "");
    s->resp = strdup(o->resp ? o->resp : "");
    snprintf(s->dir, sizeof s->dir, "%s", o->dir);
    s->minTotal = o->minTotal;
    s->cap = o->cap;
    s->room = o->room;
    s->play = s->chainEnd = -1;
    s->maxs = ram_slots();
    s->diskOn = s->dir[0] != 0;
    s->saidAt = s->touchedAt = now_s();
    if (!s->url || !s->req || !s->resp) {
      s->refs = 1;
      pthread_mutex_lock(&s->lk);
      sess_unref(s);
      s = NULL;
    } else {
      s->loading = 1;
      cur = s;
    }
  }
  pthread_mutex_unlock(&gmu);
  if (!s)
    return NULL;
  if (s->diskOn && o->opened) {
    if (o->opened(s->dir)) {
      s->opened = o->opened;
      s->closed = o->closed;
    } else
      s->diskOn = 0;
  }
  int known = s->diskOn && dir_load(s);
  pthread_mutex_lock(&s->lk);
  if (known)
    s->state = S_READY;
  s->loading = 0;
  pthread_cond_broadcast(&s->cv);
  pthread_mutex_unlock(&s->lk);
  return s;
}

/* ---- downloads ---- */
static const char *const KEEP[] = { "content-type:", "last-modified:", "etag:", NULL };
static void f_head(const char *line, void *ud) {
  Fetch *f = ud;
  int code;
  if (sscanf(line, "HTTP/%*s %d", &code) == 1) { /* a new hop */
    f->status = code;
    f->hl = 0;
    f->hdr[0] = 0;
    f->crStart = f->crTotal = -1;
    f->list = 0;
    return;
  }
  size_t l = strcspn(line, "\r\n");
  if (!strncasecmp(line, "content-range:", 14))
    (void)!(sscanf(line + 14, " bytes %lld-%*d/%lld", &f->crStart, &f->crTotal) == 2);
  if (!strncasecmp(line, "content-type:", 13) && strcasestr(line, "mpegurl"))
    f->list = 1;
  for (int i = 0; KEEP[i]; i++)
    if (!strncasecmp(line, KEEP[i], strlen(KEEP[i])) && f->hl + l + 3 < sizeof f->hdr)
      f->hl += (size_t)snprintf(f->hdr + f->hl, sizeof f->hdr - f->hl, "%.*s\r\n", (int)l, line);
  if (l || f->status < 200 || (f->status >= 300 && f->status < 400))
    return;
  Sess *s = f->s;
  pthread_mutex_lock(&s->lk);
  if (f->status == 206 && f->crStart == f->at && f->crTotal > 0 && !f->list) {
    if (s->state == S_NEW) {
      if ((uint64_t)f->crTotal < s->minTotal) {
        SB_DEBUG_LOG("[ahead] not kept: a file of %lld KB where the addon promised over %lld MB\n", f->crTotal >> 10,
                     MB(s->minTotal));
        s->state = S_PASS;
      } else if (!set_total(s, f->crTotal))
        s->state = S_PASS;
      else {
        snprintf(s->hdr, sizeof s->hdr, "%s", f->hdr);
        s->state = S_READY;
        SB_DEBUG_LOG("[ahead] a file of %lld MB; up to %d MB of memory; drive: %s\n", MB(s->total),
                     (int)MB(s->maxs * PIECE), s->diskOn ? "yes" : "no");
      }
      if (f->end <= 0 || f->end > s->total)
        f->end = s->total;
    } else if (s->state == S_READY && f->crTotal != s->total) {
      fprintf(stderr, "[ahead] the link brings another file now (%lld bytes, not %lld): passed on as it is\n",
              f->crTotal, s->total);
      s->state = S_PASS;
      s->wrongFile = 1;
    }
    f->ok = s->state == S_READY;
  } else if (f->status >= 200 && f->status < 300 && s->state == S_NEW) {
    SB_DEBUG_LOG("[ahead] %s: passed on as it is\n", f->list ? "a playlist" : "the server gives no parts");
    s->state = S_PASS;
  }
  pthread_cond_broadcast(&s->cv);
  pthread_mutex_unlock(&s->lk);
}
/* a part asked for inside what is read ahead anyway (the app's reader of the file's subtitles): the reading ahead comes
   by there, and does not stand aside for it as it does for a seek */
static int on_the_way(const Sess *s, const Client *c) {
  return s->main && c != s->main && !c->open && c->pos >= s->play && c->pos < s->play + ahead_max(s);
}
static int others_wait(Sess *s) {
  for (Client *c = s->cl; c; c = c->next)
    if (c->waiting && c != s->main && !on_the_way(s, c))
      return 1;
  return 0;
}
static int may_go(Sess *s, Fetch *f) {
  if (!f->main)
    return f->own && f->pos < f->own->pos + SIDE_AHEAD;
  if (f->pos >= s->play + ahead_max(s)) {
    s->full = 1;
    return 0;
  }
  return !(others_wait(s) && f->pos > s->play + 2 * PIECE); /* (a seek is served first) */
}
/* the reading ahead meets something that is here already: 1 when there is enough of it to begin again after it. Less is
   read past: a new connection takes a second or more to come up to speed */
static int long_run(Sess *s, long long pos) {
  for (long long at = pos; at < pos + RUN_MIN && at < s->total; at += BLOCK)
    if (!there(s, at))
      return 0;
  return 1;
}
static int f_body(const unsigned char *p, size_t n, void *ud) {
  Fetch *f = ud;
  Sess *s = f->s;
  int go = 1;
  pthread_mutex_lock(&s->lk);
  if (p && f->ok)
    s->netB += (long long)n;
  if (!p && f->got && now_s() - f->lastAt > QUIET_S) {
    f->why = "it went quiet: again on a new connection";
    go = 0;
  }
  while (go) {
    if (s->stop || f->stop || s->state == S_PASS || (!f->main && !f->own) || (p && !f->ok)) {
      go = 0;
      break;
    }
    if (!p || !n)
      break;
    if (f->pos >= f->end) {
      go = 0;
      break;
    }
    int pc = (int)(f->pos >> DC_SHIFT), off = (int)(f->pos & (PIECE - 1)), b = (int)(off / BLOCK);
    if (off % BLOCK == 0) {
      f->skip = there(s, f->pos);
      if (f->skip && (f->main ? long_run(s, f->pos) : whole(s, pc))) { /* here already: this download is over */
        f->why = "what follows is here already";
        go = 0;
        break;
      }
    }
    Slot *k = NULL;
    double t0 = now_s();
    f->holding = 1;
    while (!f->skip && !s->stop && !f->stop && (f->main || f->own)) {
      if ((off % BLOCK || may_go(s, f)) && (k = slot_get(s, pc, f->main)))
        break;
      if (now_s() - t0 > 3)
        break; /* (the connection is not kept idle for long: another is made when there is room) */
      wait_ms(s, 200);
    }
    f->holding = 0;
    f->held += now_s() - t0;
    if (!f->skip && !k) {
      f->why = "enough is ready";
      go = 0;
      break;
    }
    long long left = BLOCK - off % BLOCK;
    if (left > s->total - f->pos)
      left = s->total - f->pos;
    size_t m = n < (size_t)left ? n : (size_t)left;
    if (k)
      memcpy(k->b + off, p, m);
    p += m;
    n -= m;
    f->pos += (long long)m;
    f->got = 1;
    if ((long long)m == left) {
      if (k)
        k->have[b >> 6] |= 1ull << (b & 63);
      s->failN = 0;
      pthread_cond_broadcast(&s->cv);
    }
  }
  if (p)
    f->lastAt = now_s(); /* (after a wait here: that was not the network's) */
  pthread_mutex_unlock(&s->lk);
  return go;
}
static void *fetch_main(void *a) {
  Fetch *f = a;
  Sess *s = f->s;
  plat_thread_background(5);
  pthread_mutex_lock(&s->lk);
  size_t hn = strlen(s->req) + 96;
  char *url = strdup(s->url), *h = malloc(hn);
  if (h) {
    size_t k = strlen(s->req);
    const char *nl = k && s->req[k - 1] != '\n' ? "\n" : "";
    if (f->end > 0)
      snprintf(h, hn, "%s%sRange: bytes=%lld-%lld\n", s->req, nl, f->at, f->end - 1);
    else
      snprintf(h, hn, "%s%sRange: bytes=%lld-\n", s->req, nl, f->at);
  }
  int first = s->state == S_READY && s->failN < 2 ? FIRST_S : FIRST_LONG_S, r = 0;
  pthread_mutex_unlock(&s->lk);
  double t0 = now_s();
  if (url && h)
    r = net_pipe_sync(url, h, 0, f_head, f_body, f, first);
  free(url);
  free(h);
  pthread_mutex_lock(&s->lk);
  double t = now_s() - t0 - f->held;
  if (f->got && t > 0 && (f->main || f->why)) {
    double mb = (double)(f->pos - f->at) / 1048576.0;
    SB_DEBUG_LOG("[ahead] a download from %lld MB ended after %.0f MB in %.1f s (%.0f Mb/s): %s\n", MB(f->at), mb, t,
                 mb * 8.388608 / t,
                 s->stop || f->stop               ? "the player left or moved"
                 : f->why                         ? f->why
                 : f->end > 0 && f->pos >= f->end ? "all of it came"
                 : r > 0                          ? "the server ended it"
                                                  : "the connection broke");
  }
  int left = s->state == S_READY && !f->main && !f->own; /* (who asked has gone, or got it from another download) */
  if (!f->got && !f->stop && !s->stop && !f->ok && !left && s->state != S_PASS) {
    s->failN++;
    s->failAt = now_s();
    s->failStatus = f->status;
    if (s->failN <= 3 || s->failN % 10 == 0)
      fprintf(stderr, "[ahead] reading at %lld MB failed (HTTP %d), try %d\n", MB(f->at), f->status, s->failN);
  }
  for (int i = 0; i < NFETCH; i++)
    if (s->f[i] == f)
      s->f[i] = NULL;
  pthread_cond_broadcast(&s->cv);
  sess_unref(s);
  free(f);
  return NULL;
}
static int thread_go(Sess *s, void *(*fn)(void *), void *a) { /* lk held; the thread has a reference */
  pthread_t t;
  s->refs++;
  if (pthread_create(&t, NULL, fn, a)) {
    s->refs--;
    return 0;
  }
  pthread_detach(t);
  return 1;
}
static int fetch_start(Sess *s, long long pos, long long end, Client *own) { /* own NULL: the reading ahead */
  if (s->failN) {
    double w = s->failN > 5 ? 10 : 0.5 * (1 << (s->failN - 1));
    if (now_s() < s->failAt + w)
      return 0;
  }
  int i = 0;
  while (i < NFETCH && s->f[i])
    i++;
  Fetch *f = i < NFETCH ? calloc(1, sizeof *f) : NULL;
  if (!f)
    return 0;
  f->s = s;
  f->at = f->pos = pos & ~(BLOCK - 1);
  f->end = end;
  f->own = own;
  f->main = !own;
  s->f[i] = f;
  if (!thread_go(s, fetch_main, f)) {
    s->f[i] = NULL;
    free(f);
    return 0;
  }
  return 1;
}
static long long gap_end(Sess *s, long long from, int main) { /* up to the next piece that is here */
  int p = (int)(from >> DC_SHIFT) + 1;
  while (p < s->np && !(whole(s, p) && (!main || long_run(s, (long long)p << DC_SHIFT))))
    p++;
  return p >= s->np ? s->total : (long long)p << DC_SHIFT;
}

/* ---- reading ahead ---- */
static void *ahead_main(void *a) {
  Sess *s = a;
  double memAt = 0;
  plat_thread_background(5);
  char info[1300] = "";
  if (s->dir[0] && !info_path(s, info, sizeof info, DC_INFO))
    info[0] = 0;
  pthread_mutex_lock(&s->lk);
  while (!s->stop && s->state != S_PASS) {
    double now = now_s();
    rate_tick(s, now);
    if (now - memAt > 5) { /* the TV is short of memory: less of it is held from here on */
      memAt = now;
      int mb = plat_mem_free_mb();
      if (mb >= 0 && mb < 150 && s->maxs > SLOTS_MIN) {
        s->maxs = s->maxs - 2 < SLOTS_MIN ? SLOTS_MIN : s->maxs - 2;
        SB_DEBUG_LOG("[ahead] %d MB free on the TV: at most %d MB held now\n", mb, (int)MB(s->maxs * PIECE));
      }
      int n = 0, at = (int)(s->play >> DC_SHIFT);
      for (int i = 0; i < SLOTS; i++)
        n += s->sl[i].b != NULL;
      for (int i = 0; i < SLOTS && n > s->maxs; i++) {
        Slot *k = &s->sl[i];
        if (k->b && !k->writing && !in_use(s, k->piece) && (s->disk[k->piece] || k->piece < at)) {
          free(k->b);
          k->b = NULL;
          n--;
        }
      }
    }
    if (now - s->saidAt > 60) {
      s->saidAt = now;
      say_locked(s, "reading");
    }
    if (now - s->touchedAt > 60 && info[0] && s->diskOn) { /* (in use: the expiry counts from the last time) */
      s->touchedAt = now;
      utime(info, NULL);
    }
    if (s->noRoom && now - s->noRoomAt > 30)
      s->noRoom = 0;
    int busy = 0;
    for (int i = 0; i < NFETCH; i++)
      busy |= s->f[i] && s->f[i]->main;
    long long max = ahead_max(s), gap = first_gap(s, s->play, s->play + max), top = s->play + max;
    if (top > s->total)
      top = s->total;
    long long slack = max / 4 < 8 * PIECE ? max / 4 : 8 * PIECE;
    if (gap >= top)
      s->full = 1;
    else if (gap < top - slack)
      s->full = 0;
    if (!busy && !s->full && !others_wait(s) && slot_get(s, (int)(gap >> DC_SHIFT), 1))
      fetch_start(s, gap, gap_end(s, gap, 1), NULL);
    else if (!busy && s->full && using_disk(s) && !others_wait(s)) /* pieces a seek or the index left with holes */
      for (int i = 0; i < SLOTS; i++) {
        Slot *k = &s->sl[i];
        int b = k->b && !s->disk[k->piece] ? slot_missing(s, k, 0) : -1, e = b;
        if (b < 0 || in_use(s, k->piece))
          continue;
        while (e < blocks_of(s, k->piece) && !bit(k, e))
          e++;
        long long at = (long long)k->piece << DC_SHIFT, to = at + e * BLOCK;
        fetch_start(s, at + b * BLOCK, to > s->total ? s->total : to, NULL);
        break;
      }
    wait_ms(s, 250);
  }
  sess_unref(s);
  return NULL;
}

/* ---- the drive ---- */
static int write_piece(const Sess *s, int p, const unsigned char *b, size_t n) { /* 1 written; 0 not; -1 no folder */
  char t[1300], o[1300];
  piece_path(s, p, 1, t, sizeof t);
  piece_path(s, p, 0, o, sizeof o);
  int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), ok = 1;
  if (fd < 0)
    return -1;
  for (size_t at = 0; ok && at < n;) {
    ssize_t k = write(fd, b + at, n - at < 1u << 20 ? n - at : 1u << 20);
    if (k > 0)
      at += (size_t)k;
    else if (!(k < 0 && errno == EINTR))
      ok = 0;
  }
#ifdef __linux__
  ok = ok && !fdatasync(fd);
  posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); /* (it is in our own memory) */
#endif
  ok = !close(fd) && ok;
  if (ok && !rename(t, o))
    return 1;
  unlink(t);
  return 0;
}
/* a piece of this film the player is done with, the furthest behind; then one far ahead of where it is now (left by an
   earlier play). The first and the last stay: a start needs them */
static int drop_own(Sess *s) {
  int at = (int)(s->play >> DC_SHIFT), p = -1; /* (lk is let go for the removal: a slow drive takes its time) */
  for (int i = 1; i < at - 2 && p < 0; i++)
    if (s->disk[i])
      p = i;
  for (int i = s->np - 2; i > at + (int)(ahead_max(s) >> DC_SHIFT) + 1 && p < 0; i--)
    if (s->disk[i])
      p = i;
  if (p < 0)
    return 0;
  char o[1300];
  piece_path(s, p, 0, o, sizeof o);
  s->disk[p] = 0;
  pthread_mutex_unlock(&s->lk);
  int ok = !unlink(o);
  pthread_mutex_lock(&s->lk);
  return ok;
}
static void *writer_main(void *a) {
  Sess *s = a;
  plat_thread_background(5);
  if (!s->infoSaved && !info_save(s, 0)) /* (it names the folder: before any piece) */
    s->diskBad = 3;
  pthread_mutex_lock(&s->lk);
  if (s->diskBad)
    s->diskOn = 0;
  while (!s->stop && s->diskOn && s->state != S_PASS) {
    Slot *k = NULL;
    for (int i = 0; i < SLOTS && !s->noRoom; i++) {
      Slot *o = &s->sl[i];
      if (o->b && !s->disk[o->piece] && slot_missing(s, o, 0) < 0 && (!k || o->piece < k->piece))
        k = o;
    }
    if (!k) {
      wait_ms(s, 500);
      continue;
    }
    k->writing = 1;
    int p = k->piece;
    size_t n = (size_t)piece_len(s, p);
    int look = s->room && (s->budget < (long long)n || now_s() - s->budgetAt > 60);
    pthread_mutex_unlock(&s->lk);
    long long r = look ? s->room(s->dir, s->cap, n) : 0;
    pthread_mutex_lock(&s->lk);
    if (look) {
      s->budget = r;
      s->budgetAt = now_s();
    }
    while (s->room && s->budget < (long long)n && !s->stop && drop_own(s))
      s->budget += PIECE;
    int w = 0;
    if (s->room && s->budget < (long long)n) {
      if (!s->stop)
        SB_DEBUG_LOG("[ahead] no more room on the drive for this film: only memory for now\n");
      s->noRoom = 1;
      s->noRoomAt = now_s();
    } else if (!s->stop) {
      pthread_mutex_unlock(&s->lk);
      double t0 = now_s();
      w = write_piece(s, p, k->b, n);
      double t = now_s() - t0;
      pthread_mutex_lock(&s->lk);
      if (w > 0) {
        s->disk[p] = 1;
        s->diskBad = 0;
        s->budget -= (long long)n;
        s->wroteB += (long long)n;
        s->wroteS += t;
      } else if (w < 0 || ++s->diskBad >= 3) { /* pulled out, or emptied from Settings */
        fprintf(stderr, "[ahead] the drive can't be written: only memory from here on\n");
        s->diskOn = 0;
        memset(s->disk, 0, (size_t)s->np);
      }
    }
    k->writing = 0;
    if (s->stop) {
      free(k->b);
      k->b = NULL;
    }
    pthread_cond_broadcast(&s->cv);
  }
  sess_unref(s);
  return NULL;
}
static void threads_go(Sess *s) { /* once the player reads on */
  if (!(s->threads & 1) && thread_go(s, ahead_main, s))
    s->threads |= 1;
  if (!(s->threads & 2) && s->diskOn && thread_go(s, writer_main, s))
    s->threads |= 2;
}

/* ---- the player's requests ---- */
static int overridden(const char *resp, const char *line) {
  const char *c = strchr(line, ':');
  size_t n = c ? (size_t)(c - line) + 1 : 0;
  for (const char *p = resp; n && *p; p += strcspn(p, "\n"), p += *p == '\n')
    if (!strncasecmp(p, line, n))
      return 1;
  return 0;
}
static int send_head(int fd, Sess *s, int part, long long a, long long b) {
  char h[4096];
  int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nAccept-Ranges: bytes\r\nContent-Length: %lld\r\nConnection: close\r\n",
                   part ? "206 Partial Content" : "200 OK", b - a + 1);
  if (part)
    k += snprintf(h + k, sizeof h - (size_t)k, "Content-Range: bytes %lld-%lld/%lld\r\n", a, b, s->total);
  for (const char *p = s->hdr; *p && k < (int)sizeof h - 1100;) {
    size_t l = strcspn(p, "\r\n");
    if (l && !overridden(s->resp, p))
      k += snprintf(h + k, sizeof h - (size_t)k, "%.*s\r\n", (int)l, p);
    p += l + strspn(p + l, "\r\n");
  }
  for (const char *p = s->resp; *p && k < (int)sizeof h - 400;) {
    size_t l = strcspn(p, "\r\n");
    if (l && l < 300 && strncasecmp(p, "content-length:", 15) && strncasecmp(p, "content-range:", 14))
      k += snprintf(h + k, sizeof h - (size_t)k, "%.*s\r\n", (int)l, p);
    p += l + strspn(p + l, "\r\n");
  }
  k += snprintf(h + k, sizeof h - (size_t)k, "\r\n");
  return send_all(fd, h, (size_t)k);
}
static void send_error(int fd, int status) {
  char b[128];
  int k = snprintf(b, sizeof b, "HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status,
                   status == 416 ? "Range Not Satisfiable" : "Error");
  send_all(fd, b, (size_t)k);
}
/* this request is the playback: the reading ahead follows it from now on */
static void follow(Sess *s, Client *c) {
  s->main = c;
  s->mainId = c->id;
  s->play = c->pos;
  s->full = 0;
  long long top = s->play + ahead_max(s);
  for (int i = 0; i < NFETCH; i++) {
    Fetch *f = s->f[i];
    if (!f)
      continue;
    if (f->own == c)
      f->main = 1;
    else if (f->main && (f->pos < s->play || f->pos > top || first_gap(s, s->play, f->pos + 1) != f->pos))
      f->stop = 1;
  }
  threads_go(s);
}
static void moved(Sess *s, Client *c) { /* c has read on */
  if (s->main == c) {
    s->play = c->pos;
    return;
  }
  if (c->open ? c->sent >= PIECE && (!s->main || c->id > s->mainId) : !s->main && s->chain + c->sent >= 2 * PIECE)
    follow(s, c);
}
/* the reading ahead is about to come by where c waits: a request of its own would be answered after that */
#define SOON_S 2
static int soon_there(const Sess *s, const Client *c, const Fetch *f, double now) {
  double far = (double)(c->pos - f->pos);
  return f->main && !f->stop && f->got && !f->holding && far >= 0 && now - f->lastAt < 1 && on_the_way(s, c) &&
         (f->end <= 0 || f->end > c->pos) && s->rateS > 0 && far < s->rateB / s->rateS * SOON_S;
}
static void want(Sess *s, Client *c, long long end) { /* what c waits for is on its way, or is asked for */
  double now = now_s();
  for (int i = 0; i < NFETCH; i++) {
    Fetch *f = s->f[i];
    if (f && c != s->main && soon_there(s, c, f, now))
      return;
    if (f && f->main && c != s->main && f->pos > s->play + 2 * PIECE && !on_the_way(s, c))
      continue; /* (it stands aside for a request that waits: may_go) */
    if (f && !f->stop && (f->main || f->own) && (f->pos & ~(BLOCK - 1)) <= c->pos &&
        c->pos - f->pos <= (f->main && c == s->main ? RUN_MIN : SIDE_AHEAD) && /* (it reads past what is here) */
        (f->end <= 0 || f->end > c->pos)) {
      if (c == s->main)
        f->main = 1;
      else if (!f->main && f->own->pos < c->pos)
        f->own = c;
      return;
    }
  }
  long long g = gap_end(s, c->pos, c == s->main);
  if (c == s->main) {
    for (int i = 0; i < NFETCH; i++) /* it left the reading ahead behind */
      if (s->f[i] && s->f[i]->main)
        s->f[i]->stop = 1;
    fetch_start(s, c->pos, g, NULL);
  } else {
    end = (end / BLOCK + 1) * BLOCK; /* (whole blocks, or the file's end) */
    end = end > s->total ? s->total : end;
    fetch_start(s, c->pos, g < end ? g : end, c);
  }
}
static int parse(const char *r, long long total, long long *a, long long *b) { /* 1 fine, 0 not one of ours */
  char x;
  *a = 0;
  *b = total - 1;
  if (!*r)
    return 1;
  if (strncmp(r, "bytes=", 6) || strchr(r, ','))
    return 0;
  r += 6;
  if (*r == '-') {
    long long n;
    if (total <= 0 || sscanf(r + 1, "%lld%c", &n, &x) != 1 || n <= 0)
      return 0;
    *a = n >= total ? 0 : total - n;
    return 1;
  }
  int k = sscanf(r, "%lld-%lld%c", a, b, &x);
  if (k == 1)
    return *a >= 0 && r[strlen(r) - 1] == '-';
  if (total > 0 && *b >= total)
    *b = total - 1;
  return k == 2 && *a >= 0;
}
static int serve_from(int fd, Sess *s, Client *c, const char *range, int head) {
  long long a, b;
  int part = *range != 0;
  if (!parse(range, s->total, &a, &b) || (head && s->state != S_READY))
    return 0;
  c->pos = a;
  double t0 = now_s();
  while (s->state == S_NEW && !s->stop) { /* the first request: the file's size comes with its answer */
    int busy = 0;
    for (int i = 0; i < NFETCH; i++)
      busy |= s->f[i] != NULL;
    if (!busy) {
      if (s->failN && (s->failStatus >= 400 || s->failN >= 3 || now_s() - t0 > GIVE_UP_S)) {
        send_error(fd, s->failStatus >= 400 ? s->failStatus : 502);
        s->failN = 0; /* (the player's next try is a new one) */
        return 1;
      }
      fetch_start(s, a, 0, c);
    }
    wait_ms(s, 250);
    if (gone(fd))
      return 1;
  }
  if (s->state != S_READY)
    return s->stop;
  if (!parse(range, s->total, &a, &b))
    return 0;
  if (a >= s->total || b < a) {
    send_error(fd, 416);
    return 1;
  }
  if (s->failN >= 3 && s->failStatus >= 400 && s->failStatus < 500 && s->failStatus != 429 && !there(s, a)) {
    send_error(fd, s->failStatus); /* the link is dead, and what was ready has been played */
    s->failN = 0; /* (the player's next try is a new one) */
    return 1;
  }
  c->open = b == s->total - 1 && a < s->total - PIECE;
  if (!c->open) {
    if (a != s->chainEnd)
      s->chain = 0;
    s->chainEnd = b + 1;
  }
  pthread_mutex_unlock(&s->lk);
  int ok = send_head(fd, s, part, a, b), dfd = -1, dp = -1;
  unsigned char *buf = malloc(4 * BLOCK);
  pthread_mutex_lock(&s->lk);
  double since = now_s();
  int waited = 0;
  while (ok && !head && buf && c->pos <= b && !s->stop && s->state == S_READY) {
    int p = (int)(c->pos >> DC_SHIFT), off = (int)(c->pos & (PIECE - 1));
    long long most = b - c->pos + 1, n = 0, len = piece_len(s, p);
    Slot *k = slot_of(s, p);
    for (int q = (int)(off / BLOCK); k && q < blocks_of(s, p) && bit(k, q) && n < 3 * BLOCK; q++)
      n = ((q + 1) * BLOCK < len ? (q + 1) * BLOCK : len) - off;
    if (n > most)
      n = most;
    long long *from = waited ? &s->fromNet : &s->fromRam;
    if (n > 0)
      memcpy(buf, k->b + off, (size_t)n);
    else if (s->disk[p]) {
      pthread_mutex_unlock(&s->lk);
      if (dp != p) {
        char o[1300];
        if (dfd >= 0)
          close(dfd);
        piece_path(s, p, 0, o, sizeof o);
        dfd = open(o, O_RDONLY | O_CLOEXEC);
        dp = p;
      }
      n = len - off < 4 * BLOCK ? len - off : 4 * BLOCK;
      if (n > most)
        n = most;
      ssize_t r = dfd >= 0 ? pread(dfd, buf, (size_t)n, off) : -1;
#ifdef __linux__
      if (r > 0 && off + r >= len)
        posix_fadvise(dfd, 0, 0, POSIX_FADV_DONTNEED);
#endif
      pthread_mutex_lock(&s->lk);
      if (r <= 0) { /* the drive is gone, or the file is: it is downloaded */
        s->disk[p] = 0;
        dp = -1;
        if (dfd >= 0)
          close(dfd);
        dfd = -1;
        continue;
      }
      n = r;
      from = &s->fromUsb;
    } else {
      if (!waited) {
        waited = 1;
        since = now_s();
      }
      c->waiting = 1;
      want(s, c, b);
      double w = now_s();
      wait_ms(s, 250);
      if (c == s->main)
        s->waited += now_s() - w;
      c->waiting = 0;
      int refused = s->failN >= 3 && s->failStatus >= 400 && s->failStatus < 500 && s->failStatus != 429;
      if (gone(fd) || refused || now_s() - since > GIVE_UP_S) {
        if (refused || now_s() - since > GIVE_UP_S)
          fprintf(stderr, "[ahead] nothing came at %lld MB for %.0f s (HTTP %d): the request ends\n", MB(c->pos),
                  now_s() - since, s->failStatus);
        break;
      }
      continue;
    }
    *from += n;
    waited = 0;
    pthread_mutex_unlock(&s->lk);
    ok = send_all(fd, buf, (size_t)n);
    pthread_mutex_lock(&s->lk);
    if (ok) {
      c->pos += n;
      c->sent += n;
      moved(s, c);
      pthread_cond_broadcast(&s->cv);
    }
  }
  if (!c->open)
    s->chain += c->sent;
  if (dfd >= 0)
    close(dfd);
  free(buf);
  return 1;
}
int dc_serve(int fd, const DcOpen *o, const char *range, int head) {
  Sess *s = sess_for(o);
  if (!s)
    return 0;
  Client c;
  memset(&c, 0, sizeof c);
  pthread_mutex_lock(&s->lk);
  int r = 0;
  if (s->state != S_PASS) {
    c.id = ++s->nextCl;
    c.next = s->cl;
    s->cl = &c;
    r = serve_from(fd, s, &c, range ? range : "", head);
    for (Client **q = &s->cl; *q; q = &(*q)->next)
      if (*q == &c) {
        *q = c.next;
        break;
      }
    for (int i = 0; i < NFETCH; i++)
      if (s->f[i] && s->f[i]->own == &c)
        s->f[i]->own = NULL;
    if (s->main == &c)
      s->main = NULL; /* (what it was for goes on: the player may only be paused) */
    pthread_cond_broadcast(&s->cv);
  }
  sess_unref(s);
  return r;
}
void dc_playing(void) {
  if (pthread_mutex_trylock(&gmu))
    return; /* (busy: asked again by the caller) */
  Sess *s = cur;
  if (s && !pthread_mutex_trylock(&s->lk)) {
    Client *best = NULL;
    for (Client *c = s->cl; c && !s->main; c = c->next)
      if (c->open && c->sent > 0 && (!best || c->sent > best->sent))
        best = c;
    if (best && s->state == S_READY && !s->stop)
      follow(s, best);
    pthread_mutex_unlock(&s->lk);
  }
  pthread_mutex_unlock(&gmu);
}
int dc_state(DcState *o) {
  static pthread_mutex_t lastMu = PTHREAD_MUTEX_INITIALIZER;
  static DcState last;
  static int lastOk;
  if (pthread_mutex_trylock(&gmu)) { /* busy: what was said last */
    pthread_mutex_lock(&lastMu);
    *o = last;
    int r = lastOk;
    pthread_mutex_unlock(&lastMu);
    return r;
  }
  Sess *s = cur;
  int ok = 0;
  if (s) {
    pthread_mutex_lock(&s->lk);
    if (s->state == S_READY && s->play >= 0) {
      memset(o, 0, sizeof *o);
      o->total = s->total;
      o->play = s->play;
      o->ahead = first_gap(s, s->play, s->total) - s->play;
      for (int i = 0; i < SLOTS; i++)
        o->ramMb += s->sl[i].b ? (int)MB(PIECE) : 0;
      o->usb = using_disk(s);
      o->mbps = rate(s);
      o->full = s->full;
      o->waited = s->waited;
      o->fromRam = s->fromRam;
      o->fromUsb = s->fromUsb;
      o->fromNet = s->fromNet;
      ok = 1;
    }
    pthread_mutex_unlock(&s->lk);
  }
  pthread_mutex_unlock(&gmu);
  pthread_mutex_lock(&lastMu);
  lastOk = ok;
  if (ok)
    last = *o;
  pthread_mutex_unlock(&lastMu);
  return ok;
}
