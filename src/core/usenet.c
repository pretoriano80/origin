#include "core/usenet.h"
#include "core/hproxy.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/nntp.h"
#include "core/nzb.h"
#include "core/rar.h"
#include "core/sbthread.h"
#include "core/store.h"
#include "core/yenc.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifndef _WIN32
#include <regex.h>
#endif

#define MAX_SERVERS 4
#define MAX_CURSORS 8
#define WANT_MAX 4096
#define WORKERS_MAX 16
#define WAIT_S 60 /* a part that has not come in this long: the read fails */
#define READ_MS 30000 /* a server that sends nothing for this long: the connection is given up */
#define NEXT_MS 8000 /* the same while another server is left to ask */
#define QUIET_S 10 /* it is asked after the others for this long, twice as long each time, up to a minute */
/* parts no server has (any more) while it plays: zeros in their place, a short glitch, up to one part in HOLES_IN (3 in
   a short file) and never more than HOLES_RUN one after the other. With more it cannot be watched */
#define HOLES_IN 100
#define HOLES_RUN 8
#define SAMPLES 8 /* parts asked for (STAT) across the file before it plays: a release with holes fails at once */
/* a file's first bytes, kept beside the cache: what it is, and a RAR volume's headers */
#define HEAD_KEEP 1024
#define BUSY_TRIES 3 /* a server with no connection free as a stream starts: asked again so many times (1, 2, 4 s) */
#define PAUSE_NET_S 10 /* a server that does not answer is asked again after 1 s, then up to this many */
#define PAUSE_BUSY_S 60 /* one that allows no more connections now: after 5 s, then up to this many */
#define IDLE_S 50 /* a connection unused this long may have been closed by the server: a new one is opened instead */
#define TRIES 3 /* a part that fails this many times for want of a connection is given up */

/* ---- user-visible lines (English keys, translated on the main thread) ---- */
static const char *const S_NZB = "Getting the NZB file\xe2\x80\xa6";
static const char *const S_CONNECT = "Connecting to the Usenet server\xe2\x80\xa6";
static const char *const S_CHECK = "Checking the release\xe2\x80\xa6";
static const char *const E_NOSERVER = "Add your Usenet provider under Settings > Keys to play NZB sources";
static const char *const E_NZB = "Couldn\xe2\x80\x99t get the NZB file";
static const char *const E_AUTH = "The Usenet server refused the sign-in";
static const char *const E_NET = "Couldn\xe2\x80\x99t reach the Usenet server";
static const char *const E_MISSING = "Parts of this release are missing from the Usenet server";
static const char *const E_PACKED =
    "This release is compressed or password-protected, so it can\xe2\x80\x99t be streamed";
static const char *const E_NOVIDEO = "No video file in this release";

int usenet_piece_at(const UsenetPiece *pc, int n, long long pos) {
  int lo = 0, hi = n - 1;
  while (lo <= hi) {
    int m = (lo + hi) / 2;
    if (pos < pc[m].at)
      hi = m - 1;
    else if (pos >= pc[m].at + pc[m].len)
      lo = m + 1;
    else
      return m;
  }
  return -1;
}
int usenet_is_url(const char *url) {
  return url && !strncmp(url, "nzb:", 4);
}
int usenet_from_stream(const cJSON *s, char *url, size_t urlCap, char *extra, size_t extraCap) {
  const cJSON *nz = cJSON_GetObjectItemCaseSensitive(s, "nzbUrl");
  if (!cJSON_IsString(nz) || (strncmp(nz->valuestring, "http://", 7) && strncmp(nz->valuestring, "https://", 8)))
    return 0;
  if (strlen(nz->valuestring) + 5 > urlCap)
    return 0;
  snprintf(url, urlCap, "nzb:%s", nz->valuestring);
  size_t o = 0;
  extra[0] = 0;
  const cJSON *sv = cJSON_GetObjectItemCaseSensitive(s, "servers"), *e;
  cJSON_ArrayForEach(e, sv) {
    NntpServer t;
    if (cJSON_IsString(e) && nntp_server_parse(e->valuestring, &t) && !strpbrk(e->valuestring, "\r\n") &&
        o + strlen(e->valuestring) + 2 < extraCap)
      o += (size_t)snprintf(extra + o, extraCap - o, "%s\n", e->valuestring);
  }
  const cJSON *m = cJSON_GetObjectItemCaseSensitive(s, "fileMustInclude");
  if (cJSON_IsString(m) && !strpbrk(m->valuestring, "\r\n") && o + strlen(m->valuestring) + 8 < extraCap)
    snprintf(extra + o, extraCap - o, "match:%s\n", m->valuestring);
  return 1;
}

/* ---- a stream being played: its NZB, the files in it, the parts fetched ---- */
typedef struct PConn {
  NntpConn *c;
  double at; /* when it was last put back */
  struct PConn *next;
} PConn;
typedef struct {
  int nz; /* its place in the NZB */
  long long size, part; /* the file's size and every part's but the last (from its first part); 0 until known */
  int base, n; /* its parts are the job's [base, base + n) */
  char yname[256]; /* the name in its first part's yEnc header */
  int sniff; /* NZB_MEDIA or NZB_RAR by its first bytes, NZB_OTHER when neither */
  int vol; /* its RAR volume's place (name, else the archive's own number), -1 unknown */
  unsigned char *head; /* its first headLen bytes (HEAD_KEEP at most), once its first part came */
  int headLen;
} UFile;
enum { P_NONE = 0, P_LOADING, P_READY, P_BAD };
typedef struct {
  unsigned char *d;
  int len, file;
  unsigned char st, fails, filled; /* filled: missing, and zeros were sent in its place */
  unsigned short pins;
  int pos; /* its place in the stream (Job.seq), -1 when the stream does not use it */
  unsigned long long used;
} Part;
typedef struct Job {
  unsigned id, tok;
  int refs, dead;
  pthread_mutex_t mu;
  pthread_cond_t cv;
  char nzbUrl[4100], match[256];
  NntpServer sv[MAX_SERVERS];
  int nsv, open[MAX_SERVERS], limit[MAX_SERVERS];
  int good[MAX_SERVERS]; /* it took the sign-in once: a later refusal is about the number of connections */
  int why[MAX_SERVERS]; /* why it is paused (NNTP_*) */
  double pause[MAX_SERVERS], step[MAX_SERVERS]; /* no new connection before this time; the wait that led to it */
  int quietN[MAX_SERVERS]; /* how many times in a row it sent nothing */
  double quietTo[MAX_SERVERS]; /* until then it is asked after the others */
  PConn *idle[MAX_SERVERS];
  Nzb z;
  UFile *f;
  int nf;
  Part *p;
  int np;
  UsenetPiece *pc;
  int npc;
  int *seq, nseq; /* the stream's parts in the order it plays them (a release's files are listed in any order) */
  long long total, kept, budget;
  unsigned long long clock;
  int ahead, workers, ready, holes; /* holes: how many parts are filled */
  int want[WANT_MAX], wantN;
  int cur[MAX_CURSORS]; /* where each player's request reads: a place in seq; -1 unused */
  char name[128];
  int lastErr; /* the last connection error (NNTP_*), for the message */
} Job;

static pthread_mutex_t gmu = PTHREAD_MUTEX_INITIALIZER;
static Job *jobs[4];
static unsigned nextId = 1, curTok;
static const char *statusKey = "";
static double statusAt;
static struct {
  int ready;
  unsigned tok;
  char url[256];
  const char *err;
  unsigned long long size;
  UsenetCb cb;
  void *ud;
} res;
static UsenetCb pendCb;
static void *pendUd;
static int resolvingNow;

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void conns_close(PConn *c) {
  for (PConn *n; c; c = n) {
    n = c->next;
    nntp_close(c->c);
    free(c);
  }
}
static void job_free(Job *j) {
  for (int s = 0; s < MAX_SERVERS; s++)
    conns_close(j->idle[s]);
  for (int i = 0; i < j->np; i++)
    free(j->p[i].d);
  free(j->p);
  for (int i = 0; i < j->nf; i++)
    free(j->f[i].head);
  free(j->f);
  free(j->pc);
  free(j->seq);
  nzb_free(&j->z);
  memset(j->sv, 0, sizeof j->sv); /* (the sign-in leaves memory with the job) */
  pthread_mutex_destroy(&j->mu);
  pthread_cond_destroy(&j->cv);
  free(j);
}
static Job *job_get(unsigned id) {
  Job *j = NULL;
  pthread_mutex_lock(&gmu);
  for (int i = 0; i < 4; i++)
    if (jobs[i] && jobs[i]->id == id && !jobs[i]->dead && jobs[i]->ready) {
      j = jobs[i];
      j->refs++;
    }
  pthread_mutex_unlock(&gmu);
  return j;
}
static void job_put(Job *j) {
  int gone = 0;
  pthread_mutex_lock(&gmu);
  if (--j->refs == 0) {
    for (int i = 0; i < 4; i++)
      if (jobs[i] == j)
        jobs[i] = NULL;
    gone = 1;
  }
  pthread_mutex_unlock(&gmu);
  if (gone)
    job_free(j);
}
static void job_kill(Job *j) { /* (gmu held) */
  pthread_mutex_lock(&j->mu);
  j->dead = 1;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
}

/* ---- connections: up to each server's count, kept open between parts ---- */
/* server s sent nothing for as long as it was waited for: the others go first for a while. Its other connections are
   likely in the same state (a network that changed, a computer that slept): new ones are opened when it is asked again
 */
static void server_quiet(Job *j, int s) {
  pthread_mutex_lock(&j->mu);
  double now = now_s();
  if (now >= j->quietTo[s] - 1) { /* (once for all that waited at the same time) */
    int k = j->quietN[s] < 3 ? j->quietN[s] : 3;
    double t = QUIET_S << k;
    j->quietTo[s] = now + (t > 60 ? 60 : t);
    j->quietN[s]++;
  }
  PConn *l = j->idle[s];
  j->idle[s] = NULL;
  for (PConn *c = l; c; c = c->next)
    j->open[s]--;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
  conns_close(l);
}
static void server_answered(Job *j, int s) {
  pthread_mutex_lock(&j->mu);
  j->quietN[s] = 0;
  j->quietTo[s] = 0;
  pthread_mutex_unlock(&j->mu);
}
/* the servers in the order they are asked now: as set, the quiet ones after the others, those that refused the sign-in
   last. How many can be asked. A quiet one whose time is over has its place again, for one part: the others do not wait
   for it as well, until it answers */
static int server_order(Job *j, int *ord) {
  int n = 0, can = 0;
  pthread_mutex_lock(&j->mu);
  double now = now_s();
  int group[MAX_SERVERS];
  for (int s = 0; s < j->nsv; s++) {
    group[s] = j->limit[s] <= 0 ? 2 : now < j->quietTo[s];
    can += group[s] < 2;
    if (!group[s] && j->quietN[s])
      j->quietTo[s] = now + NEXT_MS / 1000;
  }
  for (int g = 0; g < 3; g++)
    for (int s = 0; s < j->nsv; s++)
      if (group[s] == g)
        ord[n++] = s;
  pthread_mutex_unlock(&j->mu);
  return can;
}
static PConn *pool_get(Job *j, int s, int waitMs, int *err) {
  pthread_mutex_lock(&j->mu);
  for (;;) {
    if (j->dead) {
      pthread_mutex_unlock(&j->mu);
      *err = NNTP_NET;
      return NULL;
    }
    if (j->idle[s]) {
      PConn *c = j->idle[s];
      j->idle[s] = c->next;
      if (now_s() - c->at < IDLE_S) {
        pthread_mutex_unlock(&j->mu);
        nntp_wait(c->c, waitMs);
        return c;
      }
      j->open[s]--; /* (after a pause: closed, and a new one opened in its place) */
      pthread_mutex_unlock(&j->mu);
      nntp_close(c->c);
      free(c);
      pthread_mutex_lock(&j->mu);
      continue;
    }
    if (j->limit[s] <= 0) { /* (a server that refused the sign-in is not asked again) */
      pthread_mutex_unlock(&j->mu);
      *err = NNTP_AUTH;
      return NULL;
    }
    int paused = now_s() < j->pause[s];
    if (j->open[s] < j->limit[s] && !paused)
      break;
    if (!j->open[s]) { /* (it could not be reached a moment ago) */
      pthread_mutex_unlock(&j->mu);
      *err = j->why[s];
      return NULL;
    }
    pthread_cond_wait(&j->cv, &j->mu); /* (one of the open ones comes back) */
  }
  j->open[s]++;
  pthread_mutex_unlock(&j->mu);
  char why[200], lb[200];
  NntpConn *nc = nntp_open(&j->sv[s], waitMs, &j->dead, err, why, sizeof why);
  PConn *c = nc ? calloc(1, sizeof *c) : NULL;
  if (c) {
    c->c = nc;
    pthread_mutex_lock(&j->mu);
    j->good[s] = 1;
    j->pause[s] = j->step[s] = 0;
    pthread_mutex_unlock(&j->mu);
    return c;
  }
  if (nc)
    *err = NNTP_NET; /* (no memory) */
  nntp_close(nc);
  nntp_server_label(&j->sv[s], lb, sizeof lb);
  fprintf(stderr, "[usenet] %s: %s (%s)\n", lb, nntp_why(*err), why);
  pthread_mutex_lock(&j->mu);
  j->open[s]--;
  if (*err == NNTP_AUTH && j->good[s])
    *err = NNTP_BUSY; /* (the same sign-in worked before: some servers say "too many connections" with this code) */
  j->lastErr = j->why[s] = *err;
  double now = now_s();
  if (*err == NNTP_AUTH)
    j->limit[s] = 0;
  else if (now >= j->pause[s]) { /* asked again later: the network may be back, another stream's connections closed.
                                    (The others that failed at the same time do not make the wait longer) */
    int busy = j->open[s] > 0;
    double top = busy ? PAUSE_BUSY_S : PAUSE_NET_S;
    j->step[s] = j->step[s] > 0 ? j->step[s] * 2 : busy ? 5 : 1;
    if (j->step[s] > top)
      j->step[s] = top;
    j->pause[s] = now + j->step[s];
  }
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
  if (*err == NNTP_QUIET)
    server_quiet(j, s);
  return NULL;
}
static void pool_put(Job *j, int s, PConn *c, int keep) {
  pthread_mutex_lock(&j->mu);
  if (keep && !j->dead) {
    c->at = now_s();
    c->next = j->idle[s];
    j->idle[s] = c;
    c = NULL;
  } else
    j->open[s]--;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
  if (c) {
    nntp_close(c->c);
    free(c);
  }
}

/* one part, decoded: from the first server that has it whole. NNTP_OK, NNTP_MISSING (none has it, or only damaged),
   or why a server could not be asked (*asked: 0 when that goes for every one of them) */
static int fetch_part(Job *j, int g, unsigned char **out, int *outLen, YencInfo *yi, int *asked) {
  const UFile *f = &j->f[j->p[g].file];
  const NzbSeg *sg = &j->z.files[f->nz].segs[g - f->base];
  int fail = 0, missing = 0, refused = 0; /* fail: a server that could not be reached, or did not answer properly */
  int ord[MAX_SERVERS], can = server_order(j, ord);
  *asked = 0;
  for (int i = 0; i < j->nsv; i++) {
    int s = ord[i], next = i + 1 < can; /* next: another one can be asked after it, so it gets less time */
    int last = NNTP_MISSING;
    for (int t = 0; t < TRIES; t++) {
      int err;
      PConn *c = pool_get(j, s, next ? NEXT_MS : READ_MS, &err);
      if (!c) {
        last = err;
        break;
      }
      *asked = 1;
      char *body;
      size_t bl;
      int r = nntp_body(c->c, sg->msgid, &body, &bl);
      pool_put(j, s, c, r == NNTP_OK || r == NNTP_MISSING);
      if (r == NNTP_OK || r == NNTP_MISSING)
        server_answered(j, s);
      else if (r == NNTP_QUIET)
        server_quiet(j, s);
      if (r == NNTP_OK) {
        unsigned char *d = malloc(bl + 1);
        size_t dl = 0;
        int y = d ? yenc_decode(body, bl, d, bl + 1, &dl, yi) : YENC_ROOM;
        free(body);
        if (y == YENC_OK && dl < (1u << 30)) {
          *out = d;
          *outLen = (int)dl;
          return NNTP_OK;
        }
        free(d);
        fprintf(stderr, "[usenet] part %d of file %d: %s\n", g - f->base + 1, f->nz, yenc_why(y));
        last = NNTP_MISSING;
        break;
      }
      last = r;
      if (r == NNTP_MISSING || r == NNTP_AUTH || (r == NNTP_QUIET && next) || j->dead)
        break;
    }
    if (last == NNTP_MISSING)
      missing = 1;
    else if (last == NNTP_AUTH)
      refused = 1;
    else
      fail = last;
  }
  return fail ? fail : refused && !missing ? NNTP_AUTH : NNTP_MISSING;
}

/* ---- the parts wanted: asked for by name (want), or ahead of where a player reads (cursors) ---- */
static int in_window(const Job *j, int g) {
  int at = j->p[g].pos;
  for (int i = 0; i < MAX_CURSORS && at >= 0; i++)
    if (j->cur[i] >= 0 && at >= j->cur[i] && at <= j->cur[i] + j->ahead)
      return 1;
  return 0;
}
static void want_add(Job *j, int g) { /* (mu held) */
  for (int i = 0; i < j->wantN; i++)
    if (j->want[i] == g)
      return;
  if (j->wantN < WANT_MAX)
    j->want[j->wantN++] = g;
}
static int pick(Job *j, int *urgent) { /* (mu held) the next part to fetch, -1 none */
  for (int i = 0; i < j->wantN; i++) {
    int g = j->want[i];
    if (j->p[g].st != P_NONE) {
      j->want[i--] = j->want[--j->wantN];
      continue;
    }
    *urgent = 1;
    return g;
  }
  int best = -1, bd = 1 << 30;
  for (int i = 0; i < MAX_CURSORS; i++) {
    if (j->cur[i] < 0)
      continue;
    for (int d = 0; d <= j->ahead && d < bd; d++) {
      if (j->cur[i] + d >= j->nseq)
        break;
      int g = j->seq[j->cur[i] + d];
      if (j->p[g].st == P_NONE) {
        best = g;
        bd = d;
        break;
      }
    }
  }
  *urgent = bd == 0;
  return best;
}
/* (mu held) room for one more part: the least recently read ones go, never one being read or about to be */
static int make_room(Job *j, int urgent) {
  while (j->kept > j->budget) {
    int lru = -1;
    for (int g = 0; g < j->np; g++)
      if (j->p[g].st == P_READY && !j->p[g].pins && !in_window(j, g) && (lru < 0 || j->p[g].used < j->p[lru].used))
        lru = g;
    if (lru < 0)
      return urgent; /* (a part a player waits for comes anyway, a little over the budget) */
    j->kept -= j->p[lru].len;
    free(j->p[lru].d);
    j->p[lru].d = NULL;
    j->p[lru].len = 0;
    j->p[lru].st = P_NONE;
  }
  return 1;
}
static long long part_len(const UFile *f, long long k) { /* (once the file's first part came) */
  return k < f->n - 1 ? f->part : f->size - f->part * (f->n - 1);
}
static int expect_ok(const UFile *f, int k, const YencInfo *yi, int len) {
  if (!f->part)
    return 1; /* (the file's first part, or one read before it: nothing to check against yet) */
  return len == part_len(f, k) && (!yi->begin || yi->begin - 1 == (long long)k * f->part);
}
static void wait_until(Job *j, double at) { /* (mu held) */
  double left;
  while (!j->dead && (left = at - now_s()) > 0) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += (time_t)left;
    t.tv_nsec += (long)((left - (double)(time_t)left) * 1e9);
    if (t.tv_nsec >= 1000000000L) {
      t.tv_sec++;
      t.tv_nsec -= 1000000000L;
    }
    pthread_cond_timedwait(&j->cv, &j->mu, &t);
  }
}
/* (mu held) when a server may be asked for a connection again; -1 when all of them refused the sign-in */
static double next_try(const Job *j) {
  double at = -1;
  for (int s = 0; s < j->nsv; s++)
    if (j->limit[s] > 0 && (at < 0 || j->pause[s] < at))
      at = j->pause[s];
  return at;
}
static void *worker(void *a) {
  Job *j = a;
  plat_thread_background(3);
  pthread_mutex_lock(&j->mu);
  while (!j->dead) {
    int urgent = 0, g = pick(j, &urgent);
    if (g < 0 || !make_room(j, urgent)) {
      pthread_cond_wait(&j->cv, &j->mu);
      continue;
    }
    j->p[g].st = P_LOADING;
    pthread_mutex_unlock(&j->mu);
    unsigned char *d = NULL;
    int len = 0;
    YencInfo yi;
    int asked, r = fetch_part(j, g, &d, &len, &yi, &asked);
    pthread_mutex_lock(&j->mu);
    UFile *f = &j->f[j->p[g].file];
    int k = g - f->base;
    if (r == NNTP_OK && k == 0 && !f->part) { /* the first part says what the file is */
      f->size = yi.size;
      f->part = yi.begin && yi.end >= yi.begin ? yi.end - yi.begin + 1 : yi.size;
      snprintf(f->yname, sizeof f->yname, "%s", yi.name);
      /* (as many parts as the size needs, counted by a division: the header's numbers multiplied could overflow) */
      if (f->part <= 0 || f->size <= 0 || f->part > f->size || (f->size - 1) / f->part + 1 != f->n) {
        fprintf(stderr, "[usenet] file %d: its parts are not of one size (%lld of %lld, %d parts): not streamable\n",
                f->nz, f->part, f->size, f->n);
        f->part = -1;
      }
      int hl = len < HEAD_KEEP ? len : HEAD_KEEP;
      if (hl > 0 && !f->head && (f->head = malloc((size_t)hl))) {
        memcpy(f->head, d, (size_t)hl);
        f->headLen = hl;
      }
    }
    if (r == NNTP_OK && f->part > 0 && !expect_ok(f, k, &yi, len)) {
      fprintf(stderr, "[usenet] part %d of file %d is not where its size says (begin %lld, %d bytes)\n", k + 1, f->nz,
              yi.begin, len);
      r = NNTP_MISSING;
    }
    if (r == NNTP_OK && !j->dead) {
      j->p[g].d = d;
      j->p[g].len = len;
      j->p[g].st = P_READY;
      j->p[g].used = ++j->clock;
      j->kept += len;
    } else {
      free(d);
      j->p[g].st = P_BAD;
      j->lastErr = r;
      double again = -1;
      if (r == NNTP_MISSING)
        j->p[g].fails = 0; /* (for good) */
      else {
        again = next_try(j);
        /* no server could be asked (the network is down): again once one may be, for as long as a reader waits. One
           that was asked and broke off, or another that does not have the part: a few times */
        if (again >= 0 && (!asked || ++j->p[g].fails < TRIES))
          j->p[g].st = P_NONE;
      }
      pthread_cond_broadcast(&j->cv);
      if (j->p[g].st == P_NONE)
        wait_until(j, again);
    }
    pthread_cond_broadcast(&j->cv);
  }
  j->workers--;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
  job_put(j);
  return NULL;
}
/* part g read (pinned: unpin() after), with cursor ci (-1: none) moved there; 0 when it cannot come */
static int get_part(Job *j, int g, int ci) {
  pthread_mutex_lock(&j->mu);
  if (ci >= 0)
    j->cur[ci] = j->p[g].pos;
  if (j->p[g].st == P_BAD && j->p[g].fails) { /* given up for want of a connection: a new request asks again */
    j->p[g].st = P_NONE;
    j->p[g].fails = 0;
  }
  if (j->p[g].st == P_NONE)
    want_add(j, g);
  pthread_cond_broadcast(&j->cv);
  struct timespec until;
  clock_gettime(CLOCK_REALTIME, &until);
  until.tv_sec += WAIT_S;
  int r = 0;
  while (!j->dead) {
    if (j->p[g].st == P_READY) {
      j->p[g].pins++;
      j->p[g].used = ++j->clock;
      r = 1;
      break;
    }
    if (j->p[g].st == P_BAD)
      break;
    if (j->p[g].st == P_NONE) /* (evicted before it was read, or not asked yet: ask again) */
      want_add(j, g);
    if (pthread_cond_timedwait(&j->cv, &j->mu, &until) == ETIMEDOUT)
      break;
  }
  pthread_mutex_unlock(&j->mu);
  return r;
}
static void unpin(Job *j, int g) {
  pthread_mutex_lock(&j->mu);
  if (j->p[g].pins)
    j->p[g].pins--;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
}
/* bytes [off, off + n) of file fi into buf (n at most): how many came */
static long file_read(Job *j, int fi, long long off, unsigned char *buf, long n) {
  const UFile *f = &j->f[fi];
  long got = 0;
  if (f->part > 0 && off >= 0 && off + n <= f->headLen) { /* (set with part, before any reader sees it) */
    memcpy(buf, f->head + off, (size_t)n);
    return n;
  }
  while (got < n && f->part > 0 && off < f->size) {
    long long k = off / f->part, within = off - k * f->part;
    int g = f->base + (int)k;
    if (k >= f->n || !get_part(j, g, -1))
      break;
    long m = j->p[g].len - (long)within;
    if (m > n - got)
      m = n - got;
    if (m <= 0) {
      unpin(j, g);
      break;
    }
    memcpy(buf + got, j->p[g].d + within, (size_t)m);
    unpin(j, g);
    got += m;
    off += m;
  }
  return got;
}
/* the first part of each file, side by side: what each file is, and its first bytes (UFile.head). The parts themselves
   may leave the cache again before this returns: a release of a hundred volumes has more of them than it holds */
static void want_first_parts(Job *j, const int *files, int n) {
  pthread_mutex_lock(&j->mu);
  for (int i = 0; i < n; i++)
    if (!j->f[files[i]].part && j->p[j->f[files[i]].base].st == P_NONE)
      want_add(j, j->f[files[i]].base);
  pthread_cond_broadcast(&j->cv);
  for (int i = 0; i < n && !j->dead; i++) {
    const UFile *f = &j->f[files[i]];
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += WAIT_S;
    int late = 0;
    while (!j->dead && !late && !f->part && j->p[f->base].st != P_BAD) {
      if (j->p[f->base].st == P_NONE)
        want_add(j, f->base); /* (again, after a failed try) */
      late = pthread_cond_timedwait(&j->cv, &j->mu, &until) == ETIMEDOUT;
    }
    if (late) /* (nothing in a minute: not another minute for every other file) */
      break;
  }
  pthread_mutex_unlock(&j->mu);
}
/* whether some server has the article (STAT), for the checks before playing: NNTP_OK, NNTP_MISSING, or why none could
   say */
static int part_exists(Job *j, int g) {
  const UFile *f = &j->f[j->p[g].file];
  const char *id = j->z.files[f->nz].segs[g - f->base].msgid;
  int fail = 0, ord[MAX_SERVERS], can = server_order(j, ord);
  for (int i = 0; i < j->nsv; i++) {
    int s = ord[i], next = i + 1 < can, r = NNTP_NET;
    for (int t = 0; t < TRIES && r != NNTP_OK && r != NNTP_MISSING && !j->dead; t++) { /* (a connection may be stale) */
      PConn *c = pool_get(j, s, next ? NEXT_MS : READ_MS, &r);
      if (!c)
        break;
      r = nntp_stat(c->c, id);
      pool_put(j, s, c, r == NNTP_OK || r == NNTP_MISSING);
      if (r == NNTP_QUIET)
        server_quiet(j, s);
      if (r == NNTP_QUIET && next)
        break;
    }
    if (r == NNTP_OK)
      return r;
    if (r != NNTP_MISSING && r != NNTP_AUTH)
      fail = r;
  }
  return fail ? fail : NNTP_MISSING;
}

/* ---- what the release holds ---- */
static int sniff_kind(const unsigned char *b, long n) {
  if (n >= 7 && !memcmp(b, "Rar!\x1a\x07", 6))
    return NZB_RAR;
  if (n >= 4 && b[0] == 0x1a && b[1] == 0x45 && b[2] == 0xdf && b[3] == 0xa3)
    return NZB_MEDIA; /* Matroska / WebM */
  if (n >= 12 && !memcmp(b + 4, "ftyp", 4))
    return NZB_MEDIA; /* MP4 / MOV */
  if (n >= 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "AVI ", 4))
    return NZB_MEDIA;
  if (n >= 189 && b[0] == 0x47 && b[188] == 0x47)
    return NZB_MEDIA; /* MPEG-TS */
  return NZB_OTHER;
}
typedef struct {
#ifndef _WIN32
  regex_t re;
#endif
  int on;
} Match;
static void match_init(Match *m, const char *pat) {
  memset(m, 0, sizeof *m);
#ifndef _WIN32
  /* "/.mkv$|.mp4$/i" as Stremio writes it: the slashes and the flags are JavaScript's */
  char p[256];
  int fl = REG_EXTENDED | REG_NOSUB;
  snprintf(p, sizeof p, "%s", pat);
  size_t l = strlen(p);
  if (l >= 2 && p[0] == '/') {
    char *end = strrchr(p, '/');
    if (end > p) {
      if (strchr(end, 'i'))
        fl |= REG_ICASE;
      *end = 0;
      memmove(p, p + 1, strlen(p));
    }
  }
  if (p[0] && !regcomp(&m->re, p, fl))
    m->on = 1;
#else
  (void)pat;
#endif
}
static int match_ok(const Match *m, const char *name) {
#ifndef _WIN32
  return !m->on || !regexec(&m->re, name, 0, NULL, 0);
#else
  (void)m;
  (void)name;
  return 1;
#endif
}
static void match_free(Match *m) {
#ifndef _WIN32
  if (m->on)
    regfree(&m->re);
#endif
  m->on = 0;
}
static const char *fname(const Job *j, const UFile *f) {
  return j->z.files[f->nz].name[0] ? j->z.files[f->nz].name : f->yname;
}
static const Job *sortJob;
static int vol_cmp(const void *a, const void *b) {
  const UFile *x = &sortJob->f[*(const int *)a], *y = &sortJob->f[*(const int *)b];
  if (x->vol != y->vol)
    return x->vol < y->vol ? -1 : 1;
  return x->nz < y->nz ? -1 : x->nz > y->nz;
}
/* A post may hold more than one archive (the film's, the subtitles', a sample's; a season's episodes): the files of
   the one that holds the video, by their names, kept in ids; how many. The largest one, of those whose name matches
   when some do. All of them when the names do not tell volumes apart (no two are the same volume of anything) */
static int pick_set(const Job *j, const Match *m, int *ids, int n) {
  int twice = 0;
  for (int i = 0; i < n; i++) {
    int v = nzb_rar_vol(fname(j, &j->f[ids[i]]));
    if (v < 0)
      return n;
    for (int k = 0; k < i && !twice; k++)
      twice = nzb_rar_vol(fname(j, &j->f[ids[k]])) == v;
  }
  if (!twice)
    return n;
  int best = -1, bestOk = 0;
  long long bestSz = -1;
  for (int i = 0; i < n; i++) {
    const char *a = fname(j, &j->f[ids[i]]);
    size_t al = nzb_rar_set(a);
    long long sz = 0;
    int first = 1;
    for (int k = 0; k < n; k++) {
      const char *b = fname(j, &j->f[ids[k]]);
      if (nzb_rar_set(b) == al && !strncasecmp(a, b, al)) {
        if (k < i)
          first = 0; /* (a set seen already) */
        sz += j->z.files[j->f[ids[k]].nz].bytes;
      }
    }
    int ok = m->on && match_ok(m, a);
    if (first && (ok > bestOk || (ok == bestOk && sz > bestSz))) {
      best = ids[i];
      bestOk = ok;
      bestSz = sz;
    }
  }
  const char *a = fname(j, &j->f[best]);
  size_t al = nzb_rar_set(a);
  int o = 0;
  for (int i = 0; i < n; i++) {
    const char *b = fname(j, &j->f[ids[i]]);
    if (nzb_rar_set(b) == al && !strncasecmp(a, b, al))
      ids[o++] = ids[i];
  }
  fprintf(stderr, "[usenet] more than one archive: the one of %d volume(s) of %d is read\n", o, n);
  return o;
}
static void set_status(const Job *j, const char *k) {
  pthread_mutex_lock(&gmu);
  if (j->tok == curTok)
    statusKey = k;
  pthread_mutex_unlock(&gmu);
}
/* the block at at in volume fi: from the bytes kept of its start when they hold it all, else read, a little first */
static int vol_block(Job *j, int fi, const RarArc *arc, long long at, unsigned char *b, long cap, RarEntry *e,
                     long long *nx) {
  const UFile *f = &j->f[fi];
  long sizes[3] = { at < f->headLen ? (long)(f->headLen - at) : 0, 4096, cap };
  int r = RAR_SHORT;
  for (int i = 0; i < 3 && r == RAR_SHORT && !j->dead; i++) {
    if (!sizes[i])
      continue;
    long n = file_read(j, fi, at, b, sizes[i]);
    r = rar_block(arc, b, (size_t)n, at, e, nx);
    if (n < sizes[i])
      break;
  }
  return r;
}
/* the video as pieces of files, for a release of stored RAR volumes; 0 and *err when it cannot play */
static int rar_layout(Job *j, int *vols, int nv, const Match *m, const char **err) {
  static pthread_mutex_t sortMu = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&sortMu); /* (qsort has no context argument everywhere) */
  sortJob = j;
  qsort(vols, (size_t)nv, sizeof *vols, vol_cmp);
  pthread_mutex_unlock(&sortMu);
  enum { HB = 65536 };
  unsigned char *b = malloc(HB);
  if (!b)
    return 0;
  char target[256] = "";
  long long tsize = -1, cum = 0;
  int ok = 0;
  *err = E_NOVIDEO;
  j->pc = calloc((size_t)nv, sizeof *j->pc);
  for (int v = 0; v < nv && j->pc && !j->dead; v++) {
    UFile *f = &j->f[vols[v]];
    if (f->part <= 0) {
      *err = E_MISSING;
      break;
    }
    RarArc arc;
    long long at;
    if (!rar_open(f->head, (size_t)f->headLen, &arc, &at) &&
        !rar_open(b, (size_t)file_read(j, vols[v], 0, b, HB), &arc, &at)) {
      fprintf(stderr, "[usenet] volume %d is not a RAR volume\n", v + 1);
      *err = v ? E_MISSING : E_NOVIDEO;
      break;
    }
    if (arc.encHeaders) {
      *err = E_PACKED;
      break;
    }
    RarEntry best, e;
    int found = 0;
    long long bestSz = -1;
    for (int blocks = 0; blocks < 256 && at < f->size && !j->dead; blocks++) {
      long long nx;
      int r = vol_block(j, vols[v], &arc, at, b, HB, &e, &nx);
      if (r <= 0 || r == RAR_END)
        break;
      if (r == RAR_FILE && !e.dir) {
        if (v == 0) { /* the first volume: the largest video that matches, else the largest file */
          long long sc = e.size + (nzb_is_media_name(e.name) && match_ok(m, e.name) ? (1LL << 50) : 0);
          if (!e.splitBefore && sc > bestSz) {
            best = e;
            bestSz = sc;
            found = 1;
          }
        } else if (!strcmp(e.name, target)) {
          best = e;
          found = 1;
          break;
        }
      }
      if (nx <= at)
        break;
      at = nx;
    }
    if (!found) {
      fprintf(stderr, "[usenet] volume %d: %s\n", v + 1, v ? "the file does not go on in it" : "no file in it");
      *err = v ? E_MISSING : E_NOVIDEO;
      break;
    }
    if (v == 0) {
      snprintf(target, sizeof target, "%s", best.name);
      tsize = best.size;
      fprintf(stderr, "[usenet] RAR %d: %s, %lld bytes%s%s\n", arc.version,
              nzb_is_media_name(best.name) ? "a video" : "a file", best.size, best.stored ? "" : ", compressed",
              best.encrypted ? ", encrypted" : "");
      if (!best.stored || best.encrypted) {
        *err = E_PACKED;
        break;
      }
      const char *sl = strrchr(target, '/');
      snprintf(j->name, sizeof j->name, "%s", sl ? sl + 1 : target);
    } else if (!best.stored || best.encrypted) {
      *err = E_PACKED;
      break;
    }
    if (best.dataAt < 0 || best.packed < 0 || best.dataAt > f->size || best.packed > f->size - best.dataAt) {
      *err = E_MISSING;
      break;
    }
    UsenetPiece *p = &j->pc[j->npc++];
    p->at = cum;
    p->len = best.packed;
    p->off = best.dataAt;
    p->file = vols[v];
    cum += best.packed;
    if (!best.splitAfter) {
      ok = cum == tsize || tsize < 0;
      if (!ok)
        *err = E_MISSING;
      break;
    }
  }
  if (!ok && j->npc && cum < tsize && *err == E_NOVIDEO)
    *err = E_MISSING; /* (the volumes ran out before the file did) */
  free(b);
  j->total = cum;
  return ok && cum > 0;
}
/* the parts the stream is made of, in the order it plays them: what is read ahead */
static int stream_order(Job *j) {
  long long n = 0;
  for (int i = 0; i < j->npc; i++) {
    const UsenetPiece *p = &j->pc[i];
    if (p->len > 0)
      n += (p->off + p->len - 1) / j->f[p->file].part - p->off / j->f[p->file].part + 1;
  }
  int *seq = n > 0 && n <= j->np ? malloc((size_t)n * sizeof *seq) : NULL;
  if (!seq)
    return 0;
  pthread_mutex_lock(&j->mu);
  j->seq = seq;
  for (int i = 0; i < j->npc; i++) {
    const UsenetPiece *p = &j->pc[i];
    const UFile *f = &j->f[p->file];
    for (long long k = p->off / f->part; p->len > 0 && k <= (p->off + p->len - 1) / f->part && k < f->n; k++) {
      j->p[f->base + (int)k].pos = j->nseq;
      seq[j->nseq++] = f->base + (int)k;
    }
  }
  pthread_mutex_unlock(&j->mu);
  return 1;
}
static void safe_name(char *s) {
  for (; *s; s++)
    if (!(isalnum((unsigned char)*s) || *s == '.' || *s == '-' || *s == '_'))
      *s = '_';
}
static void finish(Job *j, const char *err) {
  char url[256] = "";
  if (!err) {
    char base[96];
    if (!hproxy_base(base, sizeof base))
      err = E_NET;
    else {
      safe_name(j->name);
      snprintf(url, sizeof url, "%s/n/%u/%s", base, j->id, j->name[0] ? j->name : "video.mkv");
    }
  }
  pthread_mutex_lock(&gmu);
  if (j->tok == curTok) {
    res.ready = 1;
    res.tok = j->tok;
    snprintf(res.url, sizeof res.url, "%s", url);
    res.err = err;
    res.size = err ? 0 : (unsigned long long)j->total;
    res.cb = pendCb;
    res.ud = pendUd;
    statusKey = "";
  }
  if (!err) {
    pthread_mutex_lock(&j->mu);
    j->ready = 1;
    pthread_mutex_unlock(&j->mu);
  }
  pthread_mutex_unlock(&gmu);
  if (err)
    fprintf(stderr, "[usenet] cannot play: %s\n", err);
  else
    fprintf(stderr, "[usenet] ready: %lld bytes in %d piece(s), %d connections, cache %lld MB\n", j->total, j->npc,
            j->workers, j->budget >> 20);
}
static const char *conn_err(int e) {
  return e == NNTP_AUTH ? E_AUTH : E_NET;
}
static void *resolve_main(void *a) {
  Job *j = a;
  plat_thread_background(3);
  const char *err = NULL;
  Match m;
  match_init(&m, j->match);
  set_status(j, S_NZB);
  size_t len = 0;
  int st = 0;
  unsigned char *body = net_fetch_sync(j->nzbUrl, &len, &st, 30000);
  if (!body || st != 200 || !nzb_parse((const char *)body, len, &j->z)) {
    fprintf(stderr, "[usenet] the NZB did not come or is not one (HTTP %d, %u bytes)\n", st, (unsigned)len);
    free(body);
    finish(j, E_NZB);
    goto out;
  }
  free(body);
  memset(j->nzbUrl, 0, sizeof j->nzbUrl);
  /* every file but the PAR2 ones gets its place among the job's parts */
  j->f = calloc((size_t)j->z.n, sizeof *j->f);
  long long np = 0;
  for (int i = 0; i < j->z.n; i++)
    if (j->z.files[i].kind != NZB_PAR2)
      np += j->z.files[i].nsegs;
  if (!j->f || np <= 0 || np > 4000000 || !(j->p = calloc((size_t)np, sizeof *j->p))) {
    finish(j, j->f && np == 0 ? E_NOVIDEO : E_NZB);
    goto out;
  }
  for (int i = 0; i < j->z.n; i++) {
    if (j->z.files[i].kind == NZB_PAR2)
      continue;
    UFile *f = &j->f[j->nf];
    f->nz = i;
    f->base = j->np;
    f->n = j->z.files[i].nsegs;
    f->vol = j->z.files[i].vol;
    for (int k = 0; k < f->n; k++) {
      j->p[j->np + k].file = j->nf;
      j->p[j->np + k].pos = -1;
    }
    j->np += f->n;
    j->nf++;
  }
  fprintf(stderr, "[usenet] NZB: %d files (%d without PAR2), %d parts%s\n", j->z.n, j->nf, j->np,
          j->z.password[0] ? ", a password" : "");
  set_status(j, S_CONNECT);
  int primary = 0;
  {
    int ok = 0, e = NNTP_NET, first = 0;
    for (int s = 0; s < j->nsv && !ok; s++) {
      int ce;
      int waitMs = s + 1 < j->nsv ? NEXT_MS : READ_MS;
      PConn *c = pool_get(j, s, waitMs, &ce);
      for (int t = 0; t < BUSY_TRIES && !c && ce == NNTP_BUSY && !j->dead; t++) {
        /* the account's connections are all in use: often the last stream's, which are being closed */
        pthread_mutex_lock(&j->mu);
        wait_until(j, j->pause[s]);
        pthread_mutex_unlock(&j->mu);
        c = pool_get(j, s, waitMs, &ce);
      }
      if (c) {
        pool_put(j, s, c, 1);
        ok = 1;
        primary = s;
      } else if (!first++)
        e = ce;
    }
    if (!ok) {
      finish(j, conn_err(e));
      goto out;
    }
  }
  pthread_mutex_lock(&j->mu);
  int nw = j->limit[primary] < WORKERS_MAX ? j->limit[primary] : WORKERS_MAX; /* one per connection it allows */
  pthread_mutex_unlock(&j->mu);
  for (int i = 0; i < nw; i++) { /* (gmu is never taken under a job's lock) */
    pthread_t t;
    pthread_mutex_lock(&gmu);
    j->refs++; /* each worker holds the job; this thread's own reference keeps it above 0 meanwhile */
    pthread_mutex_unlock(&gmu);
    if (sb_thread_start(&t, worker, j)) {
      pthread_mutex_lock(&gmu);
      j->refs--;
      pthread_mutex_unlock(&gmu);
      break;
    }
    pthread_detach(t);
    pthread_mutex_lock(&j->mu);
    j->workers++;
    pthread_mutex_unlock(&j->mu);
  }
  set_status(j, S_CHECK);
  /* the video: a file named as one (the largest that matches), else RAR volumes by name, else what the posts' own
     first bytes say (obfuscated releases) */
  int *ids = calloc((size_t)j->nf, sizeof *ids), nid = 0, media = -1;
  long long allBytes = 0;
  if (!ids) {
    finish(j, E_NZB);
    goto out;
  }
  for (int i = 0; i < j->nf; i++)
    allBytes += j->z.files[j->f[i].nz].bytes;
  for (int i = 0; i < j->nf; i++) {
    const NzbFile *z = &j->z.files[j->f[i].nz];
    if (z->kind == NZB_MEDIA && match_ok(&m, z->name) && (media < 0 || z->bytes > j->z.files[j->f[media].nz].bytes))
      media = i;
  }
  int haveRar = 0;
  for (int i = 0; i < j->nf; i++)
    haveRar |= j->z.files[j->f[i].nz].kind == NZB_RAR;
  if (media >= 0 && haveRar && j->z.files[j->f[media].nz].bytes * 2 < allBytes)
    media = -1; /* (a sample beside the archive that holds the film) */
  if (media < 0) {
    /* the volumes by name, else every file whose name says nothing: its first bytes will */
    for (int i = 0; i < j->nf && nid < 2000; i++) {
      const NzbFile *z = &j->z.files[j->f[i].nz];
      if (haveRar ? z->kind == NZB_RAR : z->kind == NZB_OTHER)
        ids[nid++] = i;
    }
    nid = pick_set(j, &m, ids, nid);
    want_first_parts(j, ids, nid);
    int nr = 0;
    for (int i = 0; i < nid; i++) {
      UFile *f = &j->f[ids[i]];
      f->sniff = sniff_kind(f->head, f->headLen);
      if (f->vol < 0 && f->yname[0])
        f->vol = nzb_rar_vol(f->yname); /* the name inside the post, when the subject hides it */
      if (f->sniff == NZB_RAR)
        ids[nr++] = ids[i];
    }
    if (!nr) { /* no archive: the largest file whose first bytes are a video's */
      for (int i = 0; i < j->nf; i++)
        if (j->f[i].sniff == NZB_MEDIA && match_ok(&m, fname(j, &j->f[i])) &&
            (media < 0 || j->f[i].size > j->f[media].size))
          media = i;
      if (media < 0) { /* (by its name, then, even a small one) */
        for (int i = 0; i < j->nf; i++)
          if (j->z.files[j->f[i].nz].kind == NZB_MEDIA && match_ok(&m, j->z.files[j->f[i].nz].name) &&
              (media < 0 || j->z.files[j->f[i].nz].bytes > j->z.files[j->f[media].nz].bytes))
            media = i;
      }
    } else {
      nr = pick_set(j, &m, ids, nr); /* (by the names inside the posts, when the subjects had none) */
      /* the volumes in order: by their names, else by the number RAR 5 keeps in each, else as listed */
      int named = 1;
      for (int i = 0; i < nr && named; i++)
        for (int k = i + 1; k < nr && named; k++)
          named = j->f[ids[i]].vol >= 0 && j->f[ids[i]].vol != j->f[ids[k]].vol;
      if (nr == 1 && j->f[ids[0]].vol < 0)
        j->f[ids[0]].vol = 0;
      if (!named)
        for (int i = 0; i < nr; i++) {
          RarArc arc;
          long long at;
          int ok = rar_open(j->f[ids[i]].head, (size_t)j->f[ids[i]].headLen, &arc, &at);
          /* RAR 5 numbers its volumes; RAR 4 marks the first, and the rest keep the NZB's order */
          j->f[ids[i]].vol = ok && arc.version == 5 ? arc.volNum : ok && arc.first ? 0 : i + 1;
        }
      for (int i = 0; i < nr; i++)
        if (j->f[ids[i]].part <= 0) {
          fprintf(stderr, "[usenet] the first part of volume %d did not come\n", i + 1);
          finish(j, j->lastErr && j->lastErr != NNTP_MISSING ? conn_err(j->lastErr) : E_MISSING);
          free(ids);
          goto out;
        }
      if (!rar_layout(j, ids, nr, &m, &err)) {
        finish(j, err);
        free(ids);
        goto out;
      }
    }
  }
  if (media >= 0 && !j->npc) {
    UFile *f = &j->f[media];
    int one = media;
    want_first_parts(j, &one, 1);
    if (f->part <= 0) {
      finish(j, f->part < 0 ? E_MISSING : j->lastErr && j->lastErr != NNTP_MISSING ? conn_err(j->lastErr) : E_MISSING);
      free(ids);
      goto out;
    }
    j->pc = calloc(1, sizeof *j->pc);
    if (!j->pc) {
      finish(j, E_NZB);
      free(ids);
      goto out;
    }
    j->pc[0].len = f->size;
    j->pc[0].file = media;
    j->npc = 1;
    j->total = f->size;
    snprintf(j->name, sizeof j->name, "%s", nzb_is_media_name(fname(j, f)) ? fname(j, f) : "video.mkv");
  }
  free(ids);
  if (!j->npc) {
    finish(j, E_NOVIDEO);
    goto out;
  }
  if (!stream_order(j)) {
    finish(j, E_NZB);
    goto out;
  }
  if (!strchr(j->name, '.') || !nzb_is_media_name(j->name))
    snprintf(j->name + strlen(j->name), sizeof j->name - strlen(j->name), "%s", ".mkv");
  {
    const UFile *f0 = &j->f[j->pc[0].file];
    long long a = j->budget / 2 / (f0->part > 0 ? f0->part : 1);
    pthread_mutex_lock(&j->mu);
    j->ahead = a < 4 ? 4 : a > 64 ? 64 : (int)a; /* (read ahead: half the cache) */
    pthread_mutex_unlock(&j->mu);
  }
  /* before it plays: the video's last part comes (a player reads the end first: Matroska's index, MP4's moov), and a
     few across it are asked for, so a release with holes fails now rather than half way */
  {
    const UsenetPiece *lp = &j->pc[j->npc - 1];
    const UFile *f = &j->f[lp->file];
    long long endOff = lp->off + lp->len - 1;
    if (endOff < 0 || endOff / f->part >= f->n) { /* (rar_layout keeps a piece inside its volume: never, but checked) */
      finish(j, E_MISSING);
      goto out;
    }
    int gl = f->base + (int)(endOff / f->part);
    int good = get_part(j, gl, -1), hole = 0;
    if (good)
      unpin(j, gl);
    for (int i = 1; i < SAMPLES && good && !j->dead; i++) {
      long long pos = j->total * i / SAMPLES;
      int pi = usenet_piece_at(j->pc, j->npc, pos);
      if (pi < 0)
        continue;
      const UFile *sf = &j->f[j->pc[pi].file];
      int g = sf->base + (int)((j->pc[pi].off + pos - j->pc[pi].at) / sf->part);
      pthread_mutex_lock(&j->mu);
      int have = j->p[g].st == P_READY;
      pthread_mutex_unlock(&j->mu);
      int e = have ? NNTP_OK : part_exists(j, g);
      if (e != NNTP_OK) {
        fprintf(stderr, "[usenet] part %d of %d: %s\n", g - sf->base + 1, sf->n, nntp_why(e));
        good = 0;
        hole = e;
      }
    }
    if (!good) {
      int e = hole ? hole : j->lastErr;
      finish(j, e && e != NNTP_MISSING ? conn_err(e) : E_MISSING);
      goto out;
    }
  }
  finish(j, NULL);
out:
  match_free(&m);
  pthread_mutex_lock(&gmu);
  if (j->tok == curTok)
    resolvingNow = 0;
  pthread_mutex_unlock(&gmu);
  job_put(j);
  return NULL;
}

/* ---- the main thread's side ---- */
static long long cache_budget(void) {
  int mb = plat_mem_total_mb();
  return (long long)(mb > 0 && mb < 1500 ? 24 : mb > 0 && mb < 3000 ? 48 : 96) << 20;
}
int usenet_provider_label(char *host, size_t cap) {
  NntpServer sv;
  const char *v = store_get(USENET_STORE_KEY, "");
  if (!v[0] || !nntp_server_parse(v, &sv)) {
    if (cap)
      host[0] = 0;
    return 0;
  }
  snprintf(host, cap, "%s:%d", sv.host, sv.port);
  memset(&sv, 0, sizeof sv);
  return 1;
}
void usenet_resolve(const char *url, const char *extra, UsenetCb cb, void *ud) {
  usenet_player_closed();
  Job *j = calloc(1, sizeof *j);
  const char *err = NULL;
  int inited = 0;
  if (!j || !usenet_is_url(url))
    err = E_NZB;
  if (!err) {
    inited = 1;
    pthread_mutex_init(&j->mu, NULL);
    pthread_cond_init(&j->cv, NULL);
    snprintf(j->nzbUrl, sizeof j->nzbUrl, "%s", url + 4);
    for (const char *l = extra ? extra : ""; *l;) {
      size_t n = strcspn(l, "\n");
      char line[512];
      snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line ? n : sizeof line - 1), l);
      if (!strncmp(line, "match:", 6))
        snprintf(j->match, sizeof j->match, "%s", line + 6);
      else if (j->nsv < MAX_SERVERS - 1 && nntp_server_parse(line, &j->sv[j->nsv]))
        j->nsv++;
      memset(line, 0, sizeof line);
      l += n + (l[n] == '\n');
    }
    NntpServer own;
    const char *v = store_get(USENET_STORE_KEY, "");
    if (v[0] && nntp_server_parse(v, &own)) { /* the viewer's own provider: after the addon's, or alone */
      int dup = 0;
      for (int s = 0; s < j->nsv; s++)
        dup |= !strcasecmp(j->sv[s].host, own.host) && !strcmp(j->sv[s].user, own.user);
      if (!dup)
        j->sv[j->nsv++] = own;
      memset(&own, 0, sizeof own);
    }
    if (!j->nsv)
      err = E_NOSERVER;
    for (int s = 0; s < j->nsv; s++)
      j->limit[s] = j->sv[s].conns > 0 ? j->sv[s].conns : 4;
    for (int i = 0; i < MAX_CURSORS; i++)
      j->cur[i] = -1;
    j->budget = cache_budget();
  }
  pthread_mutex_lock(&gmu);
  unsigned tok = ++curTok;
  pendCb = cb;
  pendUd = ud;
  int slot = -1;
  for (int i = 0; i < 4 && !err; i++)
    if (!jobs[i])
      slot = i;
  if (!err && slot < 0)
    err = E_NET; /* (never: the streams before it gave their places back above) */
  if (err) {
    res.ready = 1;
    res.tok = tok;
    res.url[0] = 0;
    res.err = err;
    res.size = 0;
    res.cb = cb;
    res.ud = ud;
    pthread_mutex_unlock(&gmu);
    if (j) {
      memset(j->sv, 0, sizeof j->sv);
      if (inited) {
        pthread_mutex_destroy(&j->mu);
        pthread_cond_destroy(&j->cv);
      }
      free(j);
    }
    return;
  }
  j->id = nextId++;
  j->tok = tok;
  j->refs = 1;
  jobs[slot] = j;
  resolvingNow = 1;
  statusKey = "";
  statusAt = now_s();
  pthread_mutex_unlock(&gmu);
  char lb[200] = "";
  if (j->nsv)
    nntp_server_label(&j->sv[0], lb, sizeof lb);
  fprintf(stderr, "[usenet] resolving through %s%s\n", lb, j->nsv > 1 ? " and others" : "");
  pthread_t t;
  if (sb_thread_start(&t, resolve_main, j)) {
    pthread_mutex_lock(&gmu);
    resolvingNow = 0;
    res.ready = 1;
    res.tok = tok;
    res.url[0] = 0;
    res.err = E_NET;
    res.cb = cb;
    res.ud = ud;
    job_kill(j);
    pthread_mutex_unlock(&gmu);
    job_put(j);
    return;
  }
  pthread_detach(t);
}
int usenet_resolving(void) {
  pthread_mutex_lock(&gmu);
  int r = resolvingNow || res.ready;
  pthread_mutex_unlock(&gmu);
  return r;
}
const char *usenet_status(void) {
  pthread_mutex_lock(&gmu);
  const char *k = statusKey;
  double at = statusAt;
  pthread_mutex_unlock(&gmu);
  return k[0] && now_s() - at > 1.0 ? T(k) : "";
}
void usenet_pump(void) {
  pthread_mutex_lock(&gmu);
  if (!res.ready) {
    pthread_mutex_unlock(&gmu);
    return;
  }
  int mine = res.tok == curTok;
  char url[256];
  snprintf(url, sizeof url, "%s", res.url);
  const char *err = res.err;
  unsigned long long size = res.size;
  UsenetCb cb = res.cb;
  void *ud = res.ud;
  res.ready = 0;
  pthread_mutex_unlock(&gmu);
  if (mine && cb)
    cb(ud, err ? NULL : url, err ? T(err) : NULL, size);
}
void usenet_player_closed(void) {
  pthread_mutex_lock(&gmu);
  curTok++;
  res.ready = 0;
  resolvingNow = 0;
  statusKey = "";
  for (int i = 0; i < 4; i++)
    if (jobs[i]) { /* (its place is free at once: its threads may still wait for an NZB, and end on their own) */
      job_kill(jobs[i]);
      jobs[i] = NULL;
    }
  pthread_mutex_unlock(&gmu);
}

/* ---- the player's requests ---- */
static const char *ctype_of(const char *name) {
  const char *x = strrchr(name, '.');
  x = x ? x + 1 : "";
  if (!strcasecmp(x, "mp4") || !strcasecmp(x, "m4v"))
    return "video/mp4";
  if (!strcasecmp(x, "webm"))
    return "video/webm";
  if (!strcasecmp(x, "avi"))
    return "video/x-msvideo";
  if (!strcasecmp(x, "mov"))
    return "video/quicktime";
  if (!strcasecmp(x, "ts") || !strcasecmp(x, "m2ts"))
    return "video/mp2t";
  if (!strcasecmp(x, "mkv"))
    return "video/x-matroska";
  return "application/octet-stream";
}
static int cursor_take(Job *j) {
  pthread_mutex_lock(&j->mu);
  int ci = -1;
  for (int i = 0; i < MAX_CURSORS && ci < 0; i++)
    if (j->cur[i] < 0) {
      ci = i;
      j->cur[i] = j->nseq; /* (taken; nothing ahead of it until its first part is asked for) */
    }
  pthread_mutex_unlock(&j->mu);
  return ci;
}
static void cursor_drop(Job *j, int ci) {
  if (ci < 0)
    return;
  pthread_mutex_lock(&j->mu);
  j->cur[ci] = -1;
  pthread_cond_broadcast(&j->cv);
  pthread_mutex_unlock(&j->mu);
}
/* part g will not come: 1 when that is because no server has it and there are few such parts, so zeros go in its place
 */
static int hole_ok(Job *j, int g) {
  pthread_mutex_lock(&j->mu);
  Part *p = &j->p[g];
  int most = j->nseq / HOLES_IN > 3 ? j->nseq / HOLES_IN : 3, run = 0;
  int ok = !j->dead && p->st == P_BAD && !p->fails;
  for (int at = p->pos; ok && at >= 0 && run <= HOLES_RUN && j->p[j->seq[at]].st == P_BAD; at--)
    run++;
  ok = ok && run <= HOLES_RUN && (p->filled || j->holes < most);
  if (ok && !p->filled) {
    p->filled = 1;
    j->holes++;
    fprintf(stderr, "[usenet] part %d of %d in the stream is missing: zeros in its place (%d so far, %d at most)\n",
            p->pos + 1, j->nseq, j->holes, most);
  }
  pthread_mutex_unlock(&j->mu);
  return ok;
}
static int send_zeros(int (*snd)(void *ctx, const void *p, size_t n), void *ctx, long long n) {
  static const unsigned char z[16384];
  for (long long k; n > 0; n -= k) {
    k = n < (long long)sizeof z ? n : (long long)sizeof z;
    if (!snd(ctx, z, (size_t)k))
      return 0;
  }
  return 1;
}
void usenet_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx) {
  char method[8] = "", path[256] = "";
  unsigned id = 0;
  char h[512];
  int k;
  if (sscanf(req, "%7s %255s", method, path) != 2 || sscanf(path, "/n/%u", &id) != 1) {
    k = snprintf(h, sizeof h, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    snd(ctx, h, (size_t)k);
    return;
  }
  Job *j = job_get(id);
  if (!j) {
    k = snprintf(h, sizeof h, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    snd(ctx, h, (size_t)k);
    return;
  }
  long long total = j->total, a = 0, b = total - 1;
  int ranged = 0;
  const char *rg = strcasestr(req, "\r\nrange:");
  if (rg) {
    rg += 8;
    while (*rg == ' ')
      rg++;
    long long x = -1, y = -1;
    if (!strncasecmp(rg, "bytes=", 6)) {
      rg += 6;
      if (*rg == '-') { /* the last N bytes */
        y = strtoll(rg + 1, NULL, 10);
        if (y > 0) {
          a = total > y ? total - y : 0;
          ranged = 1;
        }
      } else if (isdigit((unsigned char)*rg)) {
        char *e;
        x = strtoll(rg, &e, 10);
        a = x;
        if (*e == '-' && isdigit((unsigned char)e[1])) {
          y = strtoll(e + 1, NULL, 10);
          if (y < b)
            b = y;
        }
        ranged = 1;
      }
    }
  }
  if (a > b || a >= total) {
    k = snprintf(h, sizeof h,
                 "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%lld\r\nContent-Length: 0\r\n"
                 "Connection: close\r\n\r\n",
                 total);
    snd(ctx, h, (size_t)k);
    job_put(j);
    return;
  }
  if (ranged)
    k = snprintf(h, sizeof h,
                 "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\nContent-Length: %lld\r\n"
                 "Content-Range: bytes %lld-%lld/%lld\r\nConnection: close\r\n\r\n",
                 ctype_of(j->name), b - a + 1, a, b, total);
  else
    k = snprintf(h, sizeof h,
                 "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\nContent-Length: %lld\r\n"
                 "Connection: close\r\n\r\n",
                 ctype_of(j->name), total);
  if (!snd(ctx, h, (size_t)k) || !strcmp(method, "HEAD")) {
    job_put(j);
    return;
  }
  int ci = cursor_take(j);
  long long pos = a;
  while (pos <= b && !j->dead) {
    int pi = usenet_piece_at(j->pc, j->npc, pos);
    if (pi < 0)
      break;
    const UsenetPiece *pc = &j->pc[pi];
    const UFile *f = &j->f[pc->file];
    long long off = pc->off + (pos - pc->at), kk = off / f->part, within = off - kk * f->part;
    int g = f->base + (int)kk;
    int got = kk < f->n && get_part(j, g, ci);
    if (!got && (kk >= f->n || !hole_ok(j, g))) {
      fprintf(stderr, "[usenet] part %lld of %d did not come: the stream stops at %lld of %lld\n", kk + 1, f->n, pos,
              total);
      break;
    }
    long long n = (got ? j->p[g].len : part_len(f, kk)) - within, left = pc->at + pc->len - pos;
    if (n > left)
      n = left;
    if (n > b - pos + 1)
      n = b - pos + 1;
    int sent = n > 0 && (got ? snd(ctx, j->p[g].d + within, (size_t)n) : send_zeros(snd, ctx, n));
    if (got)
      unpin(j, g);
    if (!sent)
      break;
    pos += n;
  }
  cursor_drop(j, ci);
  job_put(j);
}
