#ifdef _WIN32
#include <winsock2.h>
#endif
#include "platform/plat.h"
#include "core/debuglog.h"
#include "core/net.h"
#include "core/file_read.h"
#include "core/logurl.h"
#include "core/update.h"
#include "core/sbthread.h"
#include "core/stall.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <strings.h>
#include <pthread.h>
#include <stdint.h>
#include <curl/curl.h>
#include <time.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#endif
#include <SDL2/SDL.h>
#if !SB_STATIC_CURL
#include <dlfcn.h>
#endif

/* ---- the curl entry points, resolved at run time on the TV -------------------------------- */
static CURL *(*f_easy_init)(void);
static CURLcode (*f_easy_setopt)(CURL *, CURLoption, ...);
static CURLcode (*f_easy_perform)(CURL *);
static CURLcode (*f_easy_getinfo)(CURL *, CURLINFO, ...);
static void (*f_easy_cleanup)(CURL *);
static struct curl_slist *(*f_slist_append)(struct curl_slist *, const char *);
static void (*f_slist_free_all)(struct curl_slist *);
static CURLcode (*f_global_init)(long);
static void (*f_easy_reset)(CURL *); /* (optional: without it every request opens its own connection, as before) */
static CURLSH *(*f_share_init)(void);
static CURLSHcode (*f_share_setopt)(CURLSH *, CURLSHoption, ...); /* (optional too) */
static CURLSHcode (*f_share_cleanup)(CURLSH *); /* (optional: net_post_cache) */
static curl_version_info_data *(*f_version_info)(CURLversion); /* optional: without it use blocking workers */
static CURLM *(*f_multi_init)(void);
static CURLMcode (*f_multi_cleanup)(CURLM *);
static CURLMcode (*f_multi_setopt)(CURLM *, CURLMoption, ...);
static CURLMcode (*f_multi_add_handle)(CURLM *, CURL *);
static CURLMcode (*f_multi_remove_handle)(CURLM *, CURL *);
static CURLMcode (*f_multi_perform)(CURLM *, int *);
static CURLcode (*f_easy_send)(CURL *, const void *, size_t, size_t *); /* optional: net_ws_*, net_sock_* */
static CURLcode (*f_easy_recv)(CURL *, void *, size_t, size_t *);
static CURLMcode (*f_multi_wait)(CURLM *, struct curl_waitfd *, unsigned int, int, int *);
static CURLMsg *(*f_multi_info_read)(CURLM *, int *);
static char caPath[1024];
/* the platform's name in the User-Agent, from plat_device_name() ("LG webOS 6", "tvOS 17.2 AppleTV14,1", "Windows
   10.0.19045", "macOS 15.1 Mac14,2"...): what it begins with or says. Mac is what a name with none of these gets */
static const char *plat_ua_name(void) {
  const char *d = plat_device_name();
  if (!d)
    d = "";
  if (strstr(d, "webOS"))
    return "webOS";
  if (strstr(d, "Tizen"))
    return "Tizen";
  if (strstr(d, "Android"))
    return "Android TV";
  if (!strncmp(d, "tvOS", 4))
    return "tvOS";
  if (!strncmp(d, "iOS", 3))
    return "iOS";
  if (!strncmp(d, "Windows", 7))
    return "Windows";
  return "Mac";
}
/* "StremioOrigin/1.0.0 (webOS; native)": the running version, the platform it runs on */
static const char *ua(void) {
  static char u[96];
  if (!u[0])
    snprintf(u, sizeof u, "StremioOrigin/%s (%s; native)", update_current(), plat_ua_name());
  return u;
}
/* the same for a server that wants a browser's look: "Mozilla/5.0 (Web0S; Linux) StremioOrigin" on webOS, and the
   platform's own name elsewhere */
static const char *web_ua(void) {
  static char u[96];
  if (!u[0]) {
    const char *n = plat_ua_name();
    snprintf(u, sizeof u, "Mozilla/5.0 (%s; Linux) StremioOrigin", !strcmp(n, "webOS") ? "Web0S" : n);
  }
  return u;
}

static int resolve(void) {
#if SB_STATIC_CURL
  f_easy_init = curl_easy_init;
  f_easy_setopt = curl_easy_setopt;
  f_easy_perform = curl_easy_perform;
  f_easy_getinfo = curl_easy_getinfo;
  f_easy_cleanup = curl_easy_cleanup;
  f_slist_append = curl_slist_append;
  f_slist_free_all = curl_slist_free_all;
  f_global_init = curl_global_init;
  f_easy_reset = curl_easy_reset;
  f_share_init = curl_share_init;
  f_share_setopt = curl_share_setopt;
  f_share_cleanup = curl_share_cleanup;
  f_version_info = curl_version_info;
  f_multi_init = curl_multi_init;
  f_multi_cleanup = curl_multi_cleanup;
  f_multi_setopt = curl_multi_setopt;
  f_multi_add_handle = curl_multi_add_handle;
  f_multi_remove_handle = curl_multi_remove_handle;
  f_multi_perform = curl_multi_perform;
  f_multi_wait = curl_multi_wait;
  f_multi_info_read = curl_multi_info_read;
  f_easy_send = curl_easy_send;
  f_easy_recv = curl_easy_recv;
  return 1;
#else
  static const char *names[] = { "libcurl.so.5", "libcurl.so.4", "libcurl.so", NULL };
  void *h = NULL;
  for (int i = 0; names[i] && !h; i++)
    h = dlopen(names[i], RTLD_NOW);
  if (!h) {
    fprintf(stderr, "[net] no libcurl: %s\n", dlerror());
    return 0;
  }
#define L(v, n)                                 \
  do {                                          \
    *(void **)(&v) = dlsym(h, n);               \
    if (!v) {                                   \
      fprintf(stderr, "[net] missing %s\n", n); \
      return 0;                                 \
    }                                           \
  } while (0)
  L(f_easy_init, "curl_easy_init");
  L(f_easy_setopt, "curl_easy_setopt");
  L(f_easy_perform, "curl_easy_perform");
  L(f_easy_getinfo, "curl_easy_getinfo");
  L(f_easy_cleanup, "curl_easy_cleanup");
  L(f_slist_append, "curl_slist_append");
  L(f_slist_free_all, "curl_slist_free_all");
  L(f_global_init, "curl_global_init");
#undef L
  *(void **)(&f_easy_reset) = dlsym(h, "curl_easy_reset");
  *(void **)(&f_share_init) = dlsym(h, "curl_share_init");
  *(void **)(&f_share_setopt) = dlsym(h, "curl_share_setopt");
  *(void **)(&f_share_cleanup) = dlsym(h, "curl_share_cleanup");
  *(void **)(&f_version_info) = dlsym(h, "curl_version_info");
  *(void **)(&f_easy_send) = dlsym(h, "curl_easy_send");
  *(void **)(&f_easy_recv) = dlsym(h, "curl_easy_recv");
#define M(name) *(void **)(&f_multi_##name) = dlsym(h, "curl_multi_" #name)
  M(init);
  M(cleanup);
  M(setopt);
  M(add_handle);
  M(remove_handle);
  M(perform);
  M(wait);
  M(info_read);
#undef M
  return 1;
#endif
}

static unsigned long long ms_now(void) { /* monotonic, any thread */
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (unsigned long long)t.tv_sec * 1000 + (unsigned long long)(t.tv_nsec / 1000000);
}
/* ---- requests ------------------------------------------------------------------------------- */
typedef struct Req {
  unsigned id;
  char *url, *hdr, *post, *ctype, *method;
  size_t postLen;
  NetCb cb;
  NetCbEx cbEx; /* in its place when the answer's headers are asked for: kept in head */
  char *head;
  size_t headLen;
  int headLost;
  void *ud;
  long timeoutMs;
  cJSON *json; /* the body already parsed on the worker */
  int status;
  unsigned char *body;
  size_t len, cap;
  int cancelled; /* under mu */
  int size;
  double total; /* net_size: only the headers are read (2: net_resolve, the final address kept) */
  int bg; /* the previews' lane */
  int oom; /* a copy of the request could not be made: it is finished with status 0 */
  size_t maxBody; /* 0: default limit; a longer answer fails the transfer */
  int keepStart; /* ... unless this is set: then its first maxBody bytes are the body, with its status (cut is set) */
  int cut;
  char *eff;
  int file; /* net_file: url is a local path */
  long maxAge; /* the answer's Cache-Control in seconds, -1 when it has none (net_answer_age) */
  struct curl_slist *res; /* CURLOPT_RESOLVE for this transfer (fix_apply), freed with it */
  unsigned long long qAt; /* ms_now() when it was queued */
  unsigned long long began; /* ... and when it set out */
  double waitMs; /* how long it waited for a worker (for the [net] lines) */
  int spare; /* made from the reserve (no memory for a new record): given back, not freed */
  struct Req *next;
} Req;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static Req *queue, *queueTail, *slowQ, *slowTail, *bgQ, *bgTail, *finished, *finishedTail, *fqueue, *fqueueTail;
static Req *fileInflight;
static pthread_cond_t slowCv = PTHREAD_COND_INITIALIZER, bgCv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t fcv = PTHREAD_COND_INITIALIZER;
static unsigned nextId = 1;
/* A few records are kept aside, so a request made while memory is out still ends with a failed answer from net_pump: the
   caller's callback runs and frees what it holds. Only when these are used up too is 0 returned (no id, no callback). */
#define SPARE_REQS 8
static Req spareReq[SPARE_REQS];
static int spareUsed[SPARE_REQS];
static Req *req_new(void) {
  Req *r = calloc(1, sizeof *r);
  if (r)
    return r;
  pthread_mutex_lock(&mu);
  for (int i = 0; i < SPARE_REQS && !r; i++)
    if (!spareUsed[i]) {
      spareUsed[i] = 1;
      r = &spareReq[i];
      memset(r, 0, sizeof *r);
      r->spare = 1;
      r->oom = 1; /* finished at once, with status 0 */
    }
  pthread_mutex_unlock(&mu);
  return r;
}
static void req_release(Req *r) {
  if (!r->spare) {
    free(r);
    return;
  }
  pthread_mutex_lock(&mu);
  spareUsed[r - spareReq] = 0;
  pthread_mutex_unlock(&mu);
}
static int npending;
#define WORKERS 16
#define SLOW0 5 /* 0-4: quick requests; 5-7: blocking fallback for the slow lane */
#define BG0                                                                                                          \
  8 /* 8-15: the previews' lane (stream lookups and link resolving for a card at rest): never the slots a title page \
       waits on. Eight, because every addon is asked at once: with two, an addon that never answers held a slot for  \
       its whole timeout and the fast ones waited behind it */
static Req *inflight[WORKERS];
#define SLOW_MAX 32
typedef struct {
  Req *req; /* published under mu; only the multi thread touches the easy handle and headers */
  CURL *easy;
  struct curl_slist *headers;
} SlowTransfer;
static SlowTransfer slowActive[SLOW_MAX];
static int slowLimit;
static curl_socket_t slowWake[2] = { CURL_SOCKET_BAD, CURL_SOCKET_BAD };
static int slowWakePending; /* under mu, at most one byte in the wake descriptor */

static int is_cancelled(const Req *r) {
  pthread_mutex_lock(&mu);
  int cancelled = r->cancelled;
  pthread_mutex_unlock(&mu);
  return cancelled;
}

/* What an answer kept in memory may grow to when its request names no limit: the catalogs, metadata, streams, subtitle
   files, pictures and pages the app asks for are a few MB at most, while a server that never stops sending (or a
   compressed answer that unpacks to gigabytes) held its transfer until the timeout, 20 to 45 s, and on a TV with 1 GB
   that is the app killed for memory. Over it the transfer fails like any other. */
#define NET_BODY_MAX ((size_t)32 << 20)
static size_t on_data(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud;
  if (!s || !n || n > SIZE_MAX / s)
    return 0;
  size_t add = s * n;
  if (r->id && is_cancelled(r))
    return 0;
  if (r->len == SIZE_MAX || add > SIZE_MAX - r->len - 1)
    return 0;
  size_t limit = r->maxBody ? r->maxBody : NET_BODY_MAX;
  if (r->len > limit || add > limit - r->len) {
    if (!r->keepStart)
      return 0;
    r->cut = 1; /* (the start that fits is kept, then the transfer stops: read_result keeps its status) */
    if (r->len >= limit)
      return 0; /* (it ended exactly on the limit before) */
    add = limit - r->len;
  }
  size_t need = r->len + add + 1;
  if (need > r->cap) {
    size_t ceiling = limit == SIZE_MAX ? SIZE_MAX : limit + 1; /* room for the terminator */
    size_t cap = need <= ceiling / 2 ? need * 2 : ceiling;
    unsigned char *body = realloc(r->body, cap);
    if (!body)
      return 0;
    r->body = body;
    r->cap = cap;
  }
  memcpy(r->body + r->len, p, add);
  r->len += add;
  r->body[r->len] = 0;
  return r->cut ? 0 : add;
}
/* net_size: "Content-Range: bytes 0-0/<total>" (a 200 instead: its Content-Length); each redirect starts over */
static size_t on_header(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud;
  size_t len = s * n;
  char h[256];
  size_t k = len < sizeof h - 1 ? len : sizeof h - 1;
  memcpy(h, p, k);
  h[k] = 0;
  if (!strncmp(h, "HTTP/", 5)) {
    r->total = 0;
    r->status = atoi(strchr(h, ' ') ? strchr(h, ' ') + 1 : "0");
  } else if (!strncasecmp(h, "content-range:", 14)) {
    char *sl = strrchr(h, '/');
    if (sl)
      r->total = atof(sl + 1);
  } else if (!strncasecmp(h, "content-length:", 15) && r->status == 200)
    r->total = atof(h + 15);
  return len;
}
#define HEAD_MAX 16384
static size_t on_keep_header(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud;
  size_t len = s * n;
  if (len >= 5 && !strncmp(p, "HTTP/", 5)) { /* (a redirect's or an interim answer's: only the last ones count) */
    r->headLen = 0;
    r->headLost = 0;
  }
  if (!r->head)
    r->head = malloc(HEAD_MAX + 1);
  if (!r->head || r->headLen + len > HEAD_MAX) {
    r->headLost = 1;
    return len;
  }
  memcpy(r->head + r->headLen, p, len);
  r->headLen += len;
  r->head[r->headLen] = 0;
  return len;
}
/* Cache-Control: max-age, or 0 when the answer is not to be kept without asking again; each redirect starts over */
static size_t on_age_header(char *p, size_t s, size_t n, void *ud) {
  Req *r = ud;
  size_t len = s * n, k = 0;
  char h[256];
  for (; k < len && k < sizeof h - 1; k++)
    h[k] = (char)(p[k] >= 'A' && p[k] <= 'Z' ? p[k] + 32 : p[k]);
  h[k] = 0;
  if (!strncmp(h, "http/", 5))
    r->maxAge = -1;
  else if (!strncmp(h, "cache-control:", 14)) {
    const char *a = strstr(h, "max-age=");
    if (strstr(h, "no-store") || strstr(h, "no-cache"))
      r->maxAge = 0;
    else if (a && a[8] >= '0' && a[8] <= '9')
      r->maxAge = strtol(a + 8, NULL, 10);
  }
  return len;
}
static size_t on_size_data(char *p, size_t s, size_t n, void *ud) {
  (void)p;
  (void)s;
  (void)n;
  (void)ud;
  return 0;
} /* never the body: a 200 would be the whole film */
/* A worker keeps its curl handle: the connections it opened (with their TLS sessions and DNS answers) stay, and the
   next request to the same addon or API skips the handshake, the slowest part of a request on a TV. Every kept
   connection holds memory, so it is bounded: a device under 1200 MB (a Firestick) keeps them on the quick lane only,
   one per worker. */
static CURL *handles[WORKERS];
static int keepSlots, keepConns;
/* After another Wi-Fi, a VPN, a router's restart or a short sleep the kept connections lead nowhere: what is sent on
   them is never acknowledged, and a request waited out its whole time on one. The system gives such a connection up
   after SILENT_MS instead; libcurl then sends the request again on a new one by itself, as nothing of an answer had
   come. A server that takes its time is not meant: it has acknowledged the request. */
#define SILENT_MS 6000
static unsigned connGen; /* atomic: moves when one was given up so: the other kept ones are not trusted either */
static int slowFresh; /* the slow lane's thread: this many requests more do not take a kept connection */
static int on_socket(void *ud, curl_socket_t fd, curlsocktype why) {
  const unsigned long long *began = ud;
#if defined(_WIN32)
  DWORD s = SILENT_MS / 1000;
  setsockopt(fd, IPPROTO_TCP, 5 /* TCP_MAXRT */, (const char *)&s, sizeof s);
#elif defined(__APPLE__)
  int s = SILENT_MS / 1000;
  setsockopt(fd, IPPROTO_TCP, 0x80 /* TCP_RXT_CONNDROPTIME */, &s, sizeof s);
#else
  unsigned ms = SILENT_MS;
  setsockopt(fd, IPPROTO_TCP, 18 /* TCP_USER_TIMEOUT */, &ms, sizeof ms);
#endif
  (void)why;
  if (began && ms_now() - *began >= SILENT_MS - 500) { /* a new one only now: the first try was on a dead one */
    __atomic_add_fetch(&connGen, 1, __ATOMIC_RELAXED);
    fprintf(stderr, "[net] a kept connection was dead: the others are made anew\n");
  }
  return 0;
}
static void silent_limit(CURL *c, const unsigned long long *began) { /* began: when the request set out, or NULL */
  f_easy_setopt(c, CURLOPT_SOCKOPTFUNCTION, on_socket);
  f_easy_setopt(c, CURLOPT_SOCKOPTDATA, (void *)began);
}
static void keep_limits(void) {
  int mb = plat_mem_total_mb(), lowMemory = mb > 0 && mb < 1200;
  slowLimit = mb < 1200 ? 16 : SLOW_MAX;
  keepSlots = !f_easy_reset ? 0 : lowMemory ? SLOW0 : WORKERS;
  keepConns = lowMemory ? 1 : 2;
  SB_DEBUG_LOG("[net] kept connections: %d workers, up to %d each\n", keepSlots, keepConns);
}
/* DNS answers and TLS sessions shared by every worker: a host one worker has met costs another no lookup, and its TLS
   resumes (a full handshake is the slow part on a TV's CPU). Small and fixed: curl keeps a few dozen of each */
static CURLSH *share;
static pthread_mutex_t shareMu[CURL_LOCK_DATA_LAST];
static void share_lock(CURL *c, curl_lock_data d, curl_lock_access a, void *u) {
  (void)c;
  (void)a;
  (void)u;
  if ((int)d >= 0 && d < CURL_LOCK_DATA_LAST)
    pthread_mutex_lock(&shareMu[d]);
}
static void share_unlock(CURL *c, curl_lock_data d, void *u) {
  (void)c;
  (void)u;
  if ((int)d >= 0 && d < CURL_LOCK_DATA_LAST)
    pthread_mutex_unlock(&shareMu[d]);
}
static void share_make(void) {
  if (!f_share_init || !f_share_setopt || !(share = f_share_init())) {
    SB_DEBUG_LOG("[net] no shared DNS and TLS sessions\n");
    return;
  }
  for (int i = 0; i < CURL_LOCK_DATA_LAST; i++)
    pthread_mutex_init(&shareMu[i], NULL);
  f_share_setopt(share, CURLSHOPT_LOCKFUNC, share_lock);
  f_share_setopt(share, CURLSHOPT_UNLOCKFUNC, share_unlock);
  f_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
  f_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
}
static int nReq, nConn, nShake, nDns;
static double shakeSum, dnsSum, waitSum;
/* per host, for the line every 40 requests: which hosts the time went to, and which never answered */
#define NHOST 24
static struct {
  char host[64];
  int n, fail, logged;
  double ms, worst, kb;
} hst[NHOST];
static int netLog = -1; /* SB_NETLOG: one line for every request over 1 s */
/* the host of url, and nothing else: no user, path or query (keys and tokens live there; the log leaves the device) */
static void url_host(const char *url, char *out, size_t cap) {
  out[0] = 0;
  const char *p = url ? strstr(url, "://") : NULL;
  if (!p)
    return;
  p += 3;
  size_t n = strcspn(p, "/?#");
  const char *at = memchr(p, '@', n);
  if (at) {
    n -= (size_t)(at + 1 - p);
    p = at + 1;
  }
  if (n >= cap)
    n = cap - 1;
  memcpy(out, p, n);
  out[n] = 0;
}
static int hst_slot(const char *h) { /* under mu */
  int lru = 0;
  for (int i = 0; i < NHOST; i++) {
    if (!strcmp(hst[i].host, h))
      return i;
    if (!hst[i].host[0])
      return snprintf(hst[i].host, sizeof hst[i].host, "%s", h), i;
    if (hst[i].n < hst[lru].n)
      lru = i;
  }
  memset(&hst[lru], 0, sizeof hst[lru]);
  snprintf(hst[lru].host, sizeof hst[lru].host, "%s", h);
  return lru;
}
/* ---- ISP blocks. Jio (India) answers api.themoviedb.org with its block page's address, where a connection hangs:
   every TMDB request then waited out the 8 s connect timeout and For You never filled. For the hosts below: a 3 s
   connect timeout; after 2 failed connections (or one to a known block range) the host is looked up once over
   DNS-over-HTTPS (Cloudflare, then Google, reached by their own fixed addresses, certificates checked by name), and
   that answer is given to curl (CURLOPT_RESOLVE) until its TTL. Still failing: the host is skipped for 5 minutes, so
   its requests fail at once instead of holding the quick lane's slots. In memory only.
   The hosts after the TMDB ones (Share logs' relay and Trakt) are tried once, so their first failed connection already starts
   the lookup; net_host_blocked() speaks of TMDB's alone. ---- */
static const char *const FIX_HOSTS[] = { "api.themoviedb.org", "image.tmdb.org", "api.telegra.ph", "api.trakt.tv" };
#define NTMDB 2 /* FIX_HOSTS[0..NTMDB) are TMDB's */
#define NFIX ((int)(sizeof FIX_HOSTS / sizeof FIX_HOSTS[0]))
static pthread_mutex_t fxMu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  char ip[48];
  unsigned long long until, downUntil, triedAt;
  int fails, busy, fixed, gen; /* gen: DoH answers had so far */
} fx[NFIX]; /* under fxMu */
static int fix_idx(const char *host) {
  for (int i = 0; i < NFIX; i++)
    if (!strcasecmp(host, FIX_HOSTS[i]))
      return i;
  return -1;
}
static int fix_idx_url(const char *url) {
  char h[64];
  url_host(url, h, sizeof h);
  char *colon = strchr(h, ':');
  if (colon)
    *colon = 0;
  return h[0] ? fix_idx(h) : -1;
}
/* addresses known to be an ISP's block page: only a hint to look the name up again, never proof by itself */
static int block_hint(const char *ip) {
  return ip && !strncmp(ip, "49.44.", 6); /* Jio */
}
/* before a request: a 3 s connect timeout for these hosts, and the DoH answer while it is valid. *res: free after */
static void fix_apply(CURL *c, const char *url, struct curl_slist **res, int *gen) {
  int i = fix_idx_url(url);
  if (gen)
    *gen = -1; /* (gen: the DoH answers had when this request was made) */
  if (i < 0)
    return;
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 3000L);
  char pair[128];
  pair[0] = 0;
  pthread_mutex_lock(&fxMu);
  if (fx[i].ip[0] && ms_now() < fx[i].until)
    snprintf(pair, sizeof pair, "%s:443:%s", FIX_HOSTS[i], fx[i].ip);
  if (gen)
    *gen = fx[i].gen;
  pthread_mutex_unlock(&fxMu);
  if (pair[0] && (*res = f_slist_append(NULL, pair)))
    f_easy_setopt(c, CURLOPT_RESOLVE, *res);
}
/* the host was given up on for a while: its requests fail at once */
static int fix_down(const char *url) {
  int i = fix_idx_url(url);
  if (i < 0)
    return 0;
  pthread_mutex_lock(&fxMu);
  int down = ms_now() < fx[i].downUntil;
  pthread_mutex_unlock(&fxMu);
  return down;
}
static int http_only(CURL *c);
/* one DoH lookup of FIX_HOSTS[i]'s IPv4 address. 1: out (with its TTL in s) */
static int doh_query(const char *name, const char *server, const char *ipA, const char *ipB, const char *path,
                     char *out, size_t cap, long *ttl) {
  CURL *c = f_easy_init();
  if (!c)
    return 0;
  if (!http_only(c)) {
    f_easy_cleanup(c);
    return 0;
  }
  Req r;
  memset(&r, 0, sizeof r);
  char url[256], ra[96];
  snprintf(url, sizeof url, "https://%s%s?name=%s&type=A", server, path, name);
  snprintf(ra, sizeof ra, "%s:443:%s,%s", server, ipA, ipB);
  struct curl_slist *res = f_slist_append(NULL, ra), *hs = f_slist_append(NULL, "Accept: application/dns-json");
  f_easy_setopt(c, CURLOPT_URL, url);
  if (res)
    f_easy_setopt(c, CURLOPT_RESOLVE, res);
  if (hs)
    f_easy_setopt(c, CURLOPT_HTTPHEADER, hs);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, &r);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 4000L);
  f_easy_setopt(c, CURLOPT_TIMEOUT_MS, 8000L);
  f_easy_setopt(c, CURLOPT_USERAGENT, ua());
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  CURLcode rc = f_easy_perform(c);
  long code = 0;
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  f_easy_cleanup(c);
  if (res)
    f_slist_free_all(res);
  if (hs)
    f_slist_free_all(hs);
  int ok = 0;
  if (rc == CURLE_OK && code == 200 && r.body) {
    cJSON *j = cJSON_ParseWithLength((const char *)r.body, r.len), *a = cJSON_GetObjectItem(j, "Answer"), *e;
    cJSON_ArrayForEach(e, a) {
      cJSON *t = cJSON_GetObjectItem(e, "type"), *d = cJSON_GetObjectItem(e, "data"),
            *tl = cJSON_GetObjectItem(e, "TTL");
      if (cJSON_IsNumber(t) && t->valueint == 1 && cJSON_IsString(d) && strlen(d->valuestring) < cap &&
          strspn(d->valuestring, "0123456789.") == strlen(d->valuestring)) {
        snprintf(out, cap, "%s", d->valuestring);
        *ttl = cJSON_IsNumber(tl) ? (long)tl->valuedouble : 300;
        ok = 1;
        break;
      }
    }
    cJSON_Delete(j);
  }
  free(r.body);
  return ok;
}
static void *doh_main(void *arg) {
  int i = (int)(intptr_t)arg;
  char ip[48] = "";
  long ttl = 0;
  const char *via = "1.1.1.1";
  int ok = doh_query(FIX_HOSTS[i], "cloudflare-dns.com", "1.1.1.1", "1.0.0.1", "/dns-query", ip, sizeof ip, &ttl);
  if (!ok) {
    via = "8.8.8.8";
    ok = doh_query(FIX_HOSTS[i], "dns.google", "8.8.8.8", "8.8.4.4", "/resolve", ip, sizeof ip, &ttl);
  }
  if (ok && block_hint(ip))
    ok = 0; /* (the same block, even here: nothing to gain) */
  if (ttl < 600)
    ttl = 600;
  if (ttl > 3600)
    ttl = 3600;
  pthread_mutex_lock(&fxMu);
  fx[i].busy = 0;
  if (ok) {
    snprintf(fx[i].ip, sizeof fx[i].ip, "%s", ip);
    fx[i].until = ms_now() + (unsigned long long)ttl * 1000;
    fx[i].fails = 0;
    fx[i].downUntil = 0;
    fx[i].fixed = 1;
    fx[i].gen++;
  }
  pthread_mutex_unlock(&fxMu);
  if (ok)
    fprintf(stderr, "[net] %s: this network's DNS answer did not connect; using %s's answer %s for %ld s\n",
            FIX_HOSTS[i], via, ip, ttl);
  else
    fprintf(stderr, "[net] %s: no other address found over DNS-over-HTTPS\n", FIX_HOSTS[i]);
  return NULL;
}
static int link_lost(void);
/* after every request to one of FIX_HOSTS: count connection failures, look up again, give up for a while */
static void fix_result(const char *host, CURLcode rc, long code, const char *ip) {
  char h[64];
  snprintf(h, sizeof h, "%s", host);
  char *colon = strchr(h, ':');
  if (colon)
    *colon = 0;
  int i = fix_idx(h);
  if (i < 0)
    return;
  int conn = rc == CURLE_COULDNT_CONNECT || rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_SSL_CONNECT_ERROR ||
             rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_GOT_NOTHING || rc == CURLE_RECV_ERROR ||
             rc == CURLE_SEND_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION;
  unsigned long long now = ms_now();
  int start = 0, gaveUp = 0, lost = conn && link_lost();
  pthread_mutex_lock(&fxMu);
  if (rc == CURLE_OK && code > 0) {
    fx[i].fails = 0;
    fx[i].downUntil = 0;
  } else if (conn) {
    fx[i].fails++;
    int hint = block_hint(ip);
    if ((fx[i].fails >= (i < NTMDB ? 2 : 1) || hint) && !fx[i].busy &&
        (!fx[i].triedAt || now - fx[i].triedAt > 60000)) {
      fx[i].busy = 1;
      fx[i].triedAt = now;
      start = 1;
    } else if (fx[i].fails >= 4 && !lost && !fx[i].busy && now >= fx[i].downUntil) {
      fx[i].downUntil = now + 5 * 60000;
      fx[i].fails = 0;
      gaveUp = 1;
    }
  }
  pthread_mutex_unlock(&fxMu);
  if (start) {
    pthread_t t;
    if (sb_thread_start(&t, doh_main, (void *)(intptr_t)i) == 0)
      pthread_detach(t);
    else {
      pthread_mutex_lock(&fxMu);
      fx[i].busy = 0;
      pthread_mutex_unlock(&fxMu);
    }
  }
  if (gaveUp)
    fprintf(stderr, "[net] %s does not answer on this network: its requests are skipped for 5 minutes\n", h);
}
/* a request to one of FIX_HOSTS got no answer: 1 when it is worth one more try, because a DNS-over-HTTPS address is
   now known (a lookup under way is waited for, waitMs at most). The requests that set off the lookup were already on
   their way to the blocked address: without this the first ones of a run all failed (For You gave up at 6). gen0 >= 0:
   only an answer newer than that one counts (the request already went to the one it had) */
static int fix_retry_ms(const char *url, int waitMs, int gen0) {
  int i = fix_idx_url(url);
  if (i < 0)
    return 0;
  for (int k = 0; k < waitMs / 100; k++) {
    pthread_mutex_lock(&fxMu);
    int busy = fx[i].busy, ok = fx[i].ip[0] && ms_now() < fx[i].until && (gen0 < 0 || fx[i].gen != gen0);
    pthread_mutex_unlock(&fxMu);
    if (ok)
      return 1;
    if (!busy)
      return 0;
    struct timespec ts = { 0, 100 * 1000000L };
    nanosleep(&ts, NULL);
  }
  return 0;
}
static int fix_retry(const char *url) {
  return fix_retry_ms(url, 2000, -1);
}

/* Is the link itself down? Every request tells it how it ended; connection failures in a row, with no answer between
   them from any host, mean the network (or its DNS, or the TV's clock) and not one addon. */
static pthread_mutex_t lkMu = PTHREAD_MUTEX_INITIALIZER;
static int lkFails, lkWhy, lkOthers; /* lkOthers: of the failures in a row, those of hosts that are not in FIX_HOSTS */
static unsigned long long lkAt;
static void link_note(const char *host, CURLcode rc, long code) {
  int why = rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_COULDNT_RESOLVE_PROXY ? NET_WHY_NAME
            : rc == CURLE_COULDNT_CONNECT                                         ? NET_WHY_CONNECT
            : rc == CURLE_OPERATION_TIMEDOUT                                      ? NET_WHY_TIMEOUT
            : rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT_BADFILE
                ? NET_WHY_SECURE
                : 0;
  pthread_mutex_lock(&lkMu);
  if (rc == CURLE_OK && code > 0)
    lkFails = lkOthers = 0;
  else if (why) {
    lkFails++;
    lkOthers += fix_idx(host) < 0;
    lkWhy = why;
    lkAt = ms_now();
  }
  pthread_mutex_unlock(&lkMu);
}
void net_link_reset(void) {
  pthread_mutex_lock(&lkMu);
  lkFails = lkOthers = 0;
  pthread_mutex_unlock(&lkMu);
}
/* the whole network is gone, not only a provider's way to TMDB: another host failed too, and none has answered since */
static int link_lost(void) {
  pthread_mutex_lock(&lkMu);
  int d = lkFails >= 2 && lkOthers > 0 && ms_now() - lkAt < 90000;
  pthread_mutex_unlock(&lkMu);
  return d;
}
int net_link_down(void) {
  pthread_mutex_lock(&lkMu);
  int d = lkFails >= 2 && ms_now() - lkAt < 90000 ? lkWhy : 0;
  pthread_mutex_unlock(&lkMu);
  return d;
}
int net_host_blocked(void) {
  int r = 0;
  pthread_mutex_lock(&fxMu);
  unsigned long long now = ms_now();
  for (int i = 0; i < NTMDB; i++) { /* (the worst of TMDB's hosts: skipped beats fixed) */
    int v = now < fx[i].downUntil ? 2 : fx[i].fixed ? 1 : 0;
    r = v > r ? v : r;
  }
  pthread_mutex_unlock(&fxMu);
  return r;
}
/* rc: curl's result; waitMs: how long the request sat in the queue before a worker took it (-1: not queued) */
static void net_stats(CURL *c, CURLcode rc, double waitMs) {
  long nc = 0, code = 0;
  double dns = 0, con = 0, tls = 0, ttfb = 0, tot = 0;
  char *eff = NULL, host[64];
  f_easy_getinfo(c, CURLINFO_NUM_CONNECTS, &nc);
  f_easy_getinfo(c, CURLINFO_NAMELOOKUP_TIME, &dns);
  f_easy_getinfo(c, CURLINFO_CONNECT_TIME, &con);
  f_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &tls);
  f_easy_getinfo(c, CURLINFO_STARTTRANSFER_TIME, &ttfb);
  f_easy_getinfo(c, CURLINFO_TOTAL_TIME, &tot);
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  f_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
  url_host(eff, host, sizeof host);
  char *pip = NULL;
  f_easy_getinfo(c, CURLINFO_PRIMARY_IP, &pip);
  fix_result(host, rc, code, pip);
  link_note(host, rc, code);
  int failed = rc != CURLE_OK || code == 0 || code == 429 || code >= 500;
  pthread_mutex_lock(&mu);
  if (netLog < 0)
    netLog = getenv("SB_NETLOG") != NULL;
  nReq++;
  if (nc > 0)
    nConn++;
  if (nc > 0 && tls > con && con > 0) {
    nShake++;
    shakeSum += tls - con; /* the TLS handshake alone (APPCONNECT counts from the start of the request) */
  }
  if (nc > 0 && dns > 0) {
    nDns++;
    dnsSum += dns;
  }
  if (waitMs > 0)
    waitSum += waitMs;
  int h = -1;
  if (host[0]) {
    h = hst_slot(host);
    hst[h].n++;
    hst[h].fail += failed;
    hst[h].ms += tot * 1000;
    curl_off_t got = 0;
    f_easy_getinfo(c, CURLINFO_SIZE_DOWNLOAD_T, &got);
    hst[h].kb += (double)got / 1024;
    if (tot * 1000 > hst[h].worst)
      hst[h].worst = tot * 1000;
  }
  /* a host that does not answer: the first 3 times each, with where it stopped (an ISP block hangs in "connect") */
  if (failed && h >= 0 && hst[h].logged < 3) {
    hst[h].logged++;
    fprintf(stderr, "[net] %s failed: curl %d, http %ld after %.0f ms (dns %.0f, connect %.0f, tls %.0f)\n", host,
            (int)rc, code, tot * 1000, dns * 1000, con * 1000, tls > 0 ? tls * 1000 : 0.0);
  } else if (netLog && tot > 1.0) {
    curl_off_t sz = 0;
    f_easy_getinfo(c, CURLINFO_SIZE_DOWNLOAD_T, &sz);
    SB_DEBUG_LOG("[net] slow %s: %.0f ms (queued %.0f, dns %.0f, connect %.0f, tls %.0f, first byte %.0f), %lld KB%s\n",
            host, tot * 1000, waitMs > 0 ? waitMs : 0.0, dns * 1000, con * 1000, tls * 1000, ttfb * 1000,
            (long long)(sz / 1024), nc > 0 ? ", new connection" : "");
  }
  if (nReq % 40 == 0) {
    SB_DEBUG_LOG("[net] %d requests, %d opened a connection, handshake average %.0f ms, dns average %.0f ms, queued average "
            "%.0f ms\n",
            nReq, nConn, nShake ? shakeSum * 1000 / nShake : 0.0, nDns ? dnsSum * 1000 / nDns : 0.0,
            waitSum / nReq);
    int top[3] = { -1, -1, -1 };
    for (int i = 0; i < NHOST && nReq % 120 == 0; i++) { /* (the hosts every 120: the lines are long) */
      if (!hst[i].n)
        continue;
      for (int k = 0; k < 3; k++)
        if (top[k] < 0 || hst[i].ms > hst[top[k]].ms) {
          for (int j = 2; j > k; j--)
            top[j] = top[j - 1];
          top[k] = i;
          break;
        }
    }
    for (int k = 0; k < 3 && top[k] >= 0; k++)
      SB_DEBUG_LOG("[net]   %s: %d requests, average %.0f ms, worst %.0f ms, %d failed, %.0f KB\n",
              hst[top[k]].host, hst[top[k]].n, hst[top[k]].ms / hst[top[k]].n, hst[top[k]].worst, hst[top[k]].fail,
              hst[top[k]].kb);
  }
  pthread_mutex_unlock(&mu);
}
/* Every transfer speaks HTTP or HTTPS and follows redirects only to those. An addon's poster, subtitle or stream
   address (or a redirect from one) is otherwise handed to libcurl whole: the system libcurl on a TV also speaks FTP,
   gopher, dict, tftp... and reads file://, so a hostile address could make the device talk to a host on the LAN or read
   a local file. The _STR options came with libcurl 7.85; an older one on a TV takes the number masks */
static int http_only(CURL *c) {
#if LIBCURL_VERSION_NUM >= 0x075500
  if (f_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https") == CURLE_OK &&
      f_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https") == CURLE_OK)
    return 1;
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
  CURLcode direct = f_easy_setopt(c, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
  CURLcode redirects = f_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
  return direct == CURLE_OK && redirects == CURLE_OK;
}
static int append_header(struct curl_slist **hs, const char *line) {
  struct curl_slist *next = f_slist_append(*hs, line);
  if (!next)
    return 0;
  *hs = next;
  return 1;
}
static int prepare(CURL *c, Req *r, struct curl_slist **hs) {
  if (!http_only(c))
    return 0;
  if (share)
    f_easy_setopt(c, CURLOPT_SHARE, share);
  f_easy_setopt(c, CURLOPT_URL, r->url);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, r);
  f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  f_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
  f_easy_setopt(c, CURLOPT_TIMEOUT_MS, r->timeoutMs > 0 ? r->timeoutMs : 20000L);
  r->began = ms_now();
  silent_limit(c, &r->began);
  f_easy_setopt(c, CURLOPT_USERAGENT, ua());
  if (!r->size)
    f_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  if (r->res) {
    f_slist_free_all(r->res);
    r->res = NULL;
  }
  fix_apply(c, r->url, &r->res, NULL);
  if (r->cbEx) {
    r->headLen = 0;
    r->headLost = 0;
    f_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_keep_header);
    f_easy_setopt(c, CURLOPT_HEADERDATA, r);
  }
  if (r->size) {
    f_easy_setopt(c, CURLOPT_TIMEOUT_MS, 10000L);
    f_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    f_easy_setopt(c, CURLOPT_HEADERDATA, r);
    f_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_size_data);
    if (!append_header(hs, "Range: bytes=0-0"))
      return 0;
  } else if (!r->post && !r->cbEx) {
    f_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_age_header);
    f_easy_setopt(c, CURLOPT_HEADERDATA, r);
  }
  r->maxAge = -1;
  /* one header per line; one the caller names (User-Agent...) replaces curl's own */
  for (char *h = r->hdr, *nl; h && *h; h = nl ? nl + 1 : NULL) {
    nl = strchr(h, '\n');
    if (nl)
      *nl = 0;
    int ok = !*h || append_header(hs, h);
    if (nl)
      *nl = '\n';
    if (!ok)
      return 0;
  }
  if (r->post) {
    if (r->ctype && *r->ctype) {
      char ct[160];
      snprintf(ct, sizeof ct, "Content-Type: %s", r->ctype);
      if (!append_header(hs, ct))
        return 0;
    }
    f_easy_setopt(c, CURLOPT_POSTFIELDS, r->post);
    f_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)r->postLen);
  }
  if (r->method)
    f_easy_setopt(c, CURLOPT_CUSTOMREQUEST, r->method);
  return !*hs || f_easy_setopt(c, CURLOPT_HTTPHEADER, *hs) == CURLE_OK;
}
static void read_result(CURL *c, Req *r, CURLcode rc) {
  long code = 0;
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  r->status = rc == CURLE_OK || (rc == CURLE_WRITE_ERROR && r->cut) ? (int)code : 0;
  if (r->size == 2) {
    char *e = NULL;
    f_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &e);
    free(r->body);
    r->body = (unsigned char *)strdup(e ? e : "");
    r->len = strlen((char *)r->body);
    r->status = (int)code;
  } else if (r->size) {
    char t[32];
    int k = snprintf(t, sizeof t, "%.0f", r->total > 0 ? r->total : 0);
    free(r->body);
    r->body = (unsigned char *)strdup(t);
    r->len = (size_t)k;
    r->status = (int)code;
  } /* the server's answer even without a size (a 404 says why a film will not play); 0 = no answer */
  net_stats(c, rc == CURLE_WRITE_ERROR && r->cut ? CURLE_OK : rc, r->waitMs); /* (a start kept: not a failure) */
}
static int cancel_progress(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
  (void)a;
  (void)b;
  (void)c;
  (void)d;
  return is_cancelled(ud);
}
static void perform(Req *r, int slot) {
  r->waitMs = r->qAt ? (double)(ms_now() - r->qAt) : -1;
  if (fix_down(r->url)) {
    r->status = 0; /* (a host given up on for a while: no answer, at once) */
    return;
  }
  int kept = slot >= 0 && slot < keepSlots;
  CURL *c = kept ? handles[slot] : NULL;
  static unsigned gens[WORKERS]; /* (each worker its own) */
  unsigned gen = __atomic_load_n(&connGen, __ATOMIC_RELAXED);
  if (c && gens[slot] != gen) { /* (its connections go with it) */
    f_easy_cleanup(c);
    c = handles[slot] = NULL;
  }
  if (kept)
    gens[slot] = gen;
  if (c)
    f_easy_reset(c);
  else
    c = f_easy_init();
  if (!c)
    return;
  if (kept)
    handles[slot] = c;
  for (int attempt = 0; attempt < 2; attempt++) {
    if (attempt) { /* (the retry: a clean handle, an empty body, the DoH address from fix_apply) */
      f_easy_reset(c);
      free(r->body);
      r->body = NULL;
      r->len = r->cap = 0;
      r->cut = 0;
    }
    if (kept) {
      f_easy_setopt(c, CURLOPT_MAXCONNECTS, (long)keepConns);
      f_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
    }
    struct curl_slist *hs = NULL;
    if (prepare(c, r, &hs)) {
      if (slot >= SLOW0 && slot < BG0 && f_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, cancel_progress) == CURLE_OK) {
        f_easy_setopt(c, CURLOPT_XFERINFODATA, r);
        f_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
      }
      read_result(c, r, f_easy_perform(c));
    }
    if (hs)
      f_slist_free_all(hs);
    if (r->res) {
      f_slist_free_all(r->res);
      r->res = NULL;
    }
    if (attempt || r->status != 0 || r->size || is_cancelled(r) || !fix_retry(r->url))
      break;
  }
  if (!kept)
    f_easy_cleanup(c);
}
static void parse_body(Req *r) {
  if (r->body && r->len > 1 && r->len < 16u * 1024 * 1024 && r->status >= 200 && r->status < 300) {
    const unsigned char *b = r->body;
    while (*b == ' ' || *b == '\n' || *b == '\r' || *b == '\t')
      b++;
    if (*b == '{' || *b == '[')
      r->json = cJSON_ParseWithLength((const char *)r->body, r->len);
  }
}
static Req *pop_req(Req **head, Req **tail) { /* under mu, with a nonempty queue */
  Req *r = *head;
  *head = r->next;
  if (!*head)
    *tail = NULL;
  r->next = NULL;
  return r;
}
static void finish_req(Req *r) { /* under mu */
  r->next = NULL;
  if (finishedTail)
    finishedTail->next = r;
  else
    finished = r;
  finishedTail = r;
}
static char *req_dup(Req *r, const char *s) {
  if (!s)
    return NULL;
  char *d = strdup(s);
  if (!d)
    r->oom = 1;
  return d;
}
/* disk copies get a thread of their own: behind six stream addons (45 s each) a cached title page would wait as long */
static void *file_worker(void *arg) {
  plat_thread_background(5);
  (void)arg;
  for (;;) {
    pthread_mutex_lock(&mu);
    while (!fqueue)
      pthread_cond_wait(&fcv, &mu);
    Req *r = pop_req(&fqueue, &fqueueTail);
    fileInflight = r;
    pthread_mutex_unlock(&mu);
    if (!is_cancelled(r)) {
      /* Cached responses have the same memory budget as network responses. */
      r->body = (unsigned char *)file_read_all(r->url, NET_BODY_MAX, &r->len);
      r->status = r->len ? 200 : 404;
      parse_body(r);
    }
    pthread_mutex_lock(&mu);
    fileInflight = NULL;
    finish_req(r);
    pthread_mutex_unlock(&mu);
  }
  return NULL;
}
unsigned net_file(const char *path, NetCb cb, void *ud) {
  Req *r = req_new();
  if (!r)
    return 0;
  r->url = req_dup(r, path);
  r->cb = cb;
  r->ud = ud;
  r->file = 1;
  pthread_mutex_lock(&mu);
  unsigned id = r->id = nextId++;
  if (r->oom) {
    r->status = 0;
    finish_req(r);
  } else {
    if (fqueueTail)
      fqueueTail->next = r;
    else
      fqueue = r;
    fqueueTail = r;
    pthread_cond_signal(&fcv);
  }
  npending++;
  pthread_mutex_unlock(&mu);
  return id;
}
static void *worker(void *arg) {
  plat_thread_background(5);
  int slot = (int)(size_t)arg;
  for (;;) {
    pthread_mutex_lock(&mu);
    if (slot >= BG0)
      while (!bgQ)
        pthread_cond_wait(&bgCv, &mu);
    else if (slot >= SLOW0)
      while (!slowQ)
        pthread_cond_wait(&slowCv, &mu);
    else
      while (!queue)
        pthread_cond_wait(&cv, &mu);
    Req *r;
    if (slot >= BG0)
      r = pop_req(&bgQ, &bgTail);
    else if (slot >= SLOW0)
      r = pop_req(&slowQ, &slowTail);
    else
      r = pop_req(&queue, &queueTail);
    inflight[slot] = r;
    pthread_mutex_unlock(&mu);
    if (!is_cancelled(r)) {
      perform(r, slot);
      /* a JSON answer is parsed here, off the drawing thread (catalogs, metadata, streams: tens of ms each on a TV) */
      parse_body(r);
    }
    pthread_mutex_lock(&mu);
    inflight[slot] = NULL;
    finish_req(r);
    pthread_mutex_unlock(&mu);
  }
  return NULL;
}
static int start_worker(int slot) {
  pthread_t t;
  if (sb_thread_start(&t, worker, (void *)(size_t)slot))
    return 0;
  pthread_detach(t);
  return 1;
}

/* Give curl_multi_wait a descriptor even while curl has no sockets to poll. A queue or cancellation event
   wakes it immediately, including on curl versions that predate curl_multi_wakeup. */
static void slow_wake_close(void) {
  for (int i = 0; i < 2; i++) {
    if (slowWake[i] == CURL_SOCKET_BAD)
      continue;
#ifdef _WIN32
    closesocket(slowWake[i]);
#else
    close(slowWake[i]);
#endif
    slowWake[i] = CURL_SOCKET_BAD;
  }
}
static int slow_wake_open(void) {
#ifdef _WIN32
  struct sockaddr_in addr[2] = { 0 };
  unsigned long nonblock = 1;
  for (int i = 0; i < 2; i++) {
    int len = sizeof addr[i];
    addr[i].sin_family = AF_INET;
    addr[i].sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    slowWake[i] = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (slowWake[i] == CURL_SOCKET_BAD || bind(slowWake[i], (struct sockaddr *)&addr[i], len) != 0 ||
        getsockname(slowWake[i], (struct sockaddr *)&addr[i], &len) != 0 ||
        ioctlsocket(slowWake[i], FIONBIO, &nonblock) != 0)
      return 0;
  }
  return connect(slowWake[0], (struct sockaddr *)&addr[1], sizeof addr[1]) == 0 &&
         connect(slowWake[1], (struct sockaddr *)&addr[0], sizeof addr[0]) == 0;
#else
  return pipe(slowWake) == 0 && fcntl(slowWake[0], F_SETFL, O_NONBLOCK) == 0 &&
         fcntl(slowWake[1], F_SETFL, O_NONBLOCK) == 0;
#endif
}
static void slow_notify(void) { /* under mu */
  if (slowWake[1] == CURL_SOCKET_BAD || slowWakePending)
    return;
#ifdef _WIN32
  slowWakePending = send(slowWake[1], "w", 1, 0) == 1;
#else
  ssize_t n;
  do {
    n = write(slowWake[1], "w", 1);
  } while (n < 0 && errno == EINTR);
  slowWakePending = n == 1;
#endif
}
static void slow_drain_wake(void) { /* under mu, before looking for new work or cancellations */
  if (!slowWakePending)
    return;
  char byte;
#ifdef _WIN32
  recv(slowWake[0], &byte, 1, 0);
#else
  while (read(slowWake[0], &byte, 1) < 0 && errno == EINTR)
    ;
#endif
  slowWakePending = 0;
}
static int slow_add(CURLM *m, SlowTransfer *t) {
  t->req->waitMs = t->req->qAt ? (double)(ms_now() - t->req->qAt) : -1;
  t->easy = f_easy_init();
  if (!t->easy)
    return 0;
  if (!prepare(t->easy, t->req, &t->headers))
    return 0;
  f_easy_setopt(t->easy, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
  static unsigned gen;
  unsigned now = __atomic_load_n(&connGen, __ATOMIC_RELAXED);
  if (gen != now) {
    gen = now;
    slowFresh = keepConns + 1; /* (each new one kept puts the oldest out) */
  }
  if (slowFresh > 0) {
    slowFresh--;
    f_easy_setopt(t->easy, CURLOPT_FRESH_CONNECT, 1L);
  }
  if (f_easy_setopt(t->easy, CURLOPT_PRIVATE, (void *)t) != CURLE_OK)
    return 0;
  return f_multi_add_handle(m, t->easy) == CURLM_OK;
}
static void slow_finish(SlowTransfer *t) {
  Req *r = t->req;
  if (t->easy)
    f_easy_cleanup(t->easy);
  if (t->headers)
    f_slist_free_all(t->headers);
  if (r->res)
    f_slist_free_all(r->res);
  r->res = NULL;
  t->easy = NULL;
  t->headers = NULL;
  if (!is_cancelled(r))
    parse_body(r);
  pthread_mutex_lock(&mu);
  t->req = NULL;
  finish_req(r);
  pthread_mutex_unlock(&mu);
}
static void *slow_worker(void *arg) {
  CURLM *m = arg;
  int active = 0;
  CURLMcode rc;
  plat_thread_background(5);
  for (;;) {
    pthread_mutex_lock(&mu);
    while (!active && !slowQ)
      pthread_cond_wait(&slowCv, &mu);
    slow_drain_wake();
    pthread_mutex_unlock(&mu);

    for (int i = 0; i < slowLimit; i++) {
      SlowTransfer *t = &slowActive[i];
      if (t->req && is_cancelled(t->req)) {
        rc = f_multi_remove_handle(m, t->easy);
        if (rc != CURLM_OK)
          goto failed;
        slow_finish(t);
        active--;
      }
    }
    if (active < slowLimit) {
      pthread_mutex_lock(&mu);
      for (int i = 0; slowQ && i < slowLimit; i++)
        if (!slowActive[i].req)
          slowActive[i].req = pop_req(&slowQ, &slowTail);
      pthread_mutex_unlock(&mu);
    }
    int retry = 0;
    for (int i = 0; i < slowLimit; i++) {
      SlowTransfer *t = &slowActive[i];
      if (t->req && !t->easy) {
        if (!is_cancelled(t->req) && slow_add(m, t))
          active++;
        else {
          slow_finish(t);
          retry = 1; /* a skipped request left a slot free */
        }
      }
    }
    if (!active)
      continue;

    int running;
    do {
      rc = f_multi_perform(m, &running);
    } while (rc == CURLM_CALL_MULTI_PERFORM);
    if (rc != CURLM_OK)
      break;
    int left;
    CURLMsg *msg;
    while ((msg = f_multi_info_read(m, &left))) {
      if (msg->msg != CURLMSG_DONE)
        continue;
      char *slot = NULL;
      if (f_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &slot) != CURLE_OK || !slot) {
        rc = CURLM_INTERNAL_ERROR;
        goto failed;
      }
      SlowTransfer *t = (SlowTransfer *)slot;
      CURLcode result = msg->data.result;
      rc = f_multi_remove_handle(m, t->easy);
      if (rc != CURLM_OK)
        goto failed;
      read_result(t->easy, t->req, result);
      slow_finish(t);
      active--;
      retry = 1;
    }
    if (retry)
      continue;
    struct curl_waitfd wake = { slowWake[0], CURL_WAIT_POLLIN, 0 };
    rc = f_multi_wait(m, &wake, 1, 1000, NULL);
    if (rc != CURLM_OK)
      break;
  }

failed:
  fprintf(stderr, "[net] slow multi error %d, switching to blocking workers\n", (int)rc);
  for (int i = 0; i < slowLimit; i++) {
    SlowTransfer *t = &slowActive[i];
    if (t->req && (!t->easy || f_multi_remove_handle(m, t->easy) == CURLM_OK))
      slow_finish(t);
  }
  f_multi_cleanup(m);
  for (int i = 0; i < slowLimit; i++)
    if (slowActive[i].req)
      slow_finish(&slowActive[i]);
  pthread_mutex_lock(&mu);
  slow_wake_close();
  slowWakePending = 0;
  pthread_mutex_unlock(&mu);
  for (int i = SLOW0 + 1; i < BG0; i++)
    start_worker(i);
  return worker((void *)(size_t)SLOW0);
}
static int start_slow_worker(void) {
  if (!f_multi_init || !f_multi_cleanup || !f_multi_setopt || !f_multi_add_handle || !f_multi_remove_handle ||
      !f_multi_perform || !f_multi_wait || !f_multi_info_read)
    return 0;
  CURLM *m = f_multi_init();
  if (!m)
    return 0;
  pthread_t t;
  if (f_multi_setopt(m, CURLMOPT_MAXCONNECTS, (long)keepConns) != CURLM_OK || !slow_wake_open() ||
      sb_thread_start(&t, slow_worker, m) != 0) {
    slow_wake_close();
    f_multi_cleanup(m);
    return 0;
  }
  pthread_detach(t);
  return 1;
}
#if !SB_STATIC_CURL
/* OpenSSL 1.0 (the TV's, under its libcurl) is safe across threads only with locks the app hands it: without them
   its shared tables were changed by two requests at once, and a long session ended in a crash inside it (a bad
   pointer in memcmp, called from libcrypto). 1.1 and later lock by themselves (no CRYPTO_num_locks to find): left as
   they are, as is a library someone already gave locks to */
static pthread_mutex_t *sslLocks;
static void ssl_lock(int mode, int n, const char *file, int line) {
  (void)file;
  (void)line;
  if (mode & 1)
    pthread_mutex_lock(&sslLocks[n]);
  else
    pthread_mutex_unlock(&sslLocks[n]);
}
static unsigned long ssl_id(void) {
  return (unsigned long)pthread_self();
}
static void (*sslSetNum)(void *, unsigned long);
static void ssl_threadid(void *id) {
  sslSetNum(id, (unsigned long)pthread_self());
} /* (each thread its own id: with one id for all, OpenSSL took them for one thread and they blocked each other) */
static void ssl_locks(void) {
  static const char *names[] = { "libcrypto.so.1.0.0", "libcrypto.so.1.0.2", "libcrypto.so.10", "libcrypto.so", NULL };
  void *h = NULL;
  for (int i = 0; names[i] && !h; i++)
    h = dlopen(names[i], RTLD_NOW | RTLD_NOLOAD); /* the one curl brought in */
  if (!h) {
    SB_DEBUG_LOG("[net] tls: no OpenSSL 1.0 loaded (nothing to lock)\n");
    return;
  }
  int (*num)(void) = NULL;
  void (*setLock)(void (*)(int, int, const char *, int)) = NULL;
  void *(*getLock)(void) = NULL;
  void (*setId)(unsigned long (*)(void)) = NULL;
  int (*setTid)(void (*)(void *)) = NULL;
  *(void **)(&num) = dlsym(h, "CRYPTO_num_locks");
  *(void **)(&setLock) = dlsym(h, "CRYPTO_set_locking_callback");
  *(void **)(&getLock) = dlsym(h, "CRYPTO_get_locking_callback");
  *(void **)(&setId) = dlsym(h, "CRYPTO_set_id_callback");
  *(void **)(&setTid) = dlsym(h, "CRYPTO_THREADID_set_callback");
  if (!num || !setLock) {
    SB_DEBUG_LOG("[net] tls: OpenSSL locks by itself\n");
    return;
  }
  if (getLock && getLock()) {
    SB_DEBUG_LOG("[net] tls: OpenSSL already has locks\n");
    return;
  }
  int n = num();
  if (n <= 0)
    return;
  sslLocks = calloc((size_t)n, sizeof *sslLocks);
  if (!sslLocks)
    return;
  for (int i = 0; i < n; i++)
    pthread_mutex_init(&sslLocks[i], NULL);
  *(void **)(&sslSetNum) =
      dlsym(h, "CRYPTO_THREADID_set_numeric"); /* from the library itself: it is not in the global names */
  if (setTid && sslSetNum)
    setTid(ssl_threadid);
  else if (setId)
    setId(ssl_id);
  else {
    SB_DEBUG_LOG("[net] tls: no thread id call: left as it was\n");
    return;
  }
  setLock(ssl_lock);
  SB_DEBUG_LOG("[net] tls: OpenSSL 1.0 given %d locks for the request threads\n", n);
}
#endif
static int curlReady; /* net_init got libcurl loaded and set up */
static int dnsAsync; /* its name lookups end with the request's timeout (CURL_VERSION_ASYNCHDNS) */
/* 1: ready. 0: no libcurl to load or set up: the app starts without the network, as it always did. -1: a lane's workers
   (or the disk reader) could not be started: requests would wait for ever */
int net_init(const char *ca) {
  (void)ua(); /* both made once here, before any worker thread reads them */
  (void)web_ua();
  if (!resolve())
    return 0;
#if !SB_STATIC_CURL
  ssl_locks(); /* before the first request and the worker threads */
#endif
  if (f_global_init(CURL_GLOBAL_ALL) != CURLE_OK)
    return 0;
  __atomic_store_n(&curlReady, 1, __ATOMIC_RELEASE);
  if (ca)
    snprintf(caPath, sizeof caPath, "%s", ca);
  keep_limits();
  share_make();
  const curl_version_info_data *version = f_version_info ? f_version_info(CURLVERSION_NOW) : NULL;
  int asyncDns = version && (version->features & CURL_VERSION_ASYNCHDNS);
  dnsAsync = asyncDns;
  int multi = asyncDns && start_slow_worker();
  if (multi)
    SB_DEBUG_LOG("[net] slow lane: curl multi, up to %d transfers and %d kept connections\n", slowLimit, keepConns);
  else
    SB_DEBUG_LOG("[net] slow lane: blocking workers (%s)\n", asyncDns ? "curl multi unavailable" : "no async DNS");
  int quick = 0, slow = multi, background = 0;
  for (int i = 0; i < WORKERS; i++) {
    if (i < SLOW0)
      quick += start_worker(i);
    else if (i >= BG0)
      background += start_worker(i);
    else if (!multi)
      slow += start_worker(i);
  }
  pthread_t t;
  if (!quick || !slow || !background || sb_thread_start(&t, file_worker, NULL)) {
    fprintf(stderr, "[net] missing worker (quick %d slow %d background %d)\n", quick, slow, background);
    return -1;
  }
  pthread_detach(t);
  return 1;
}
static void push_req(Req *r) { /* under mu */
  r->qAt = ms_now();
  if (r->bg) {
    if (bgTail)
      bgTail->next = r;
    else
      bgQ = r;
    bgTail = r;
    pthread_cond_signal(&bgCv);
  } else if (r->timeoutMs > 20000) {
    if (!slowQ)
      slow_notify();
    if (slowTail)
      slowTail->next = r;
    else
      slowQ = r;
    slowTail = r;
    pthread_cond_signal(&slowCv);
  } else {
    if (queueTail)
      queueTail->next = r;
    else
      queue = r;
    queueTail = r;
    pthread_cond_signal(&cv);
  }
}
/* A request that could not get its memory is not dropped: it is finished at once with status 0, so its callback still
   runs from net_pump and the caller sees a failed transfer like any other. */
static unsigned submit_req(Req *r) {
  pthread_mutex_lock(&mu);
  unsigned id = r->id = nextId++;
  if (r->oom) {
    r->status = 0;
    finish_req(r);
  } else
    push_req(r);
  npending++;
  pthread_mutex_unlock(&mu);
  return id;
}
/* bg: the previews' lane. maxBody: the answer limit (0: the default). Both travel with the call, so two threads
   asking at once cannot hand each other's lane or limit on. */
char *(*net_address)(const char *url);
static unsigned enqueue_y(const char *url, const char *hdr, const char *post, const char *ctype, long timeoutMs,
                          int size, int bg, size_t maxBody, int keepStart, NetCb cb, void *ud) {
  Req *r = req_new();
  if (!r)
    return 0;
  r->bg = bg;
  r->maxBody = maxBody;
  r->keepStart = keepStart;
  r->url = net_address ? net_address(url) : NULL;
  if (!r->url)
    r->url = req_dup(r, url);
  r->hdr = req_dup(r, hdr);
  r->post = req_dup(r, post);
  r->postLen = post ? strlen(post) : 0;
  r->ctype = post ? req_dup(r, ctype ? ctype : "application/json") : NULL;
  r->cb = cb;
  r->ud = ud;
  r->timeoutMs = timeoutMs;
  r->size = size;
  return submit_req(r);
}
static unsigned enqueue_x(const char *url, const char *hdr, const char *post, const char *ctype, long timeoutMs,
                          int size, int bg, size_t maxBody, NetCb cb, void *ud) {
  return enqueue_y(url, hdr, post, ctype, timeoutMs, size, bg, maxBody, 0, cb, ud);
}
static unsigned enqueue_c(const char *url, const char *hdr, const char *post, const char *ctype, long timeoutMs,
                          NetCb cb, void *ud) {
  return enqueue_x(url, hdr, post, ctype, timeoutMs, 0, 0, 0, cb, ud);
}
static unsigned enqueue_t(const char *url, const char *hdr, const char *post, long timeoutMs, NetCb cb, void *ud) {
  return enqueue_x(url, hdr, post, NULL, timeoutMs, 0, 0, 0, cb, ud);
}
static unsigned enqueue(const char *url, const char *hdr, const char *post, NetCb cb, void *ud) {
  return enqueue_t(url, hdr, post, 0, cb, ud);
}
unsigned net_get_timeout(const char *url, int timeoutMs, NetCb cb, void *ud) {
  return enqueue_t(url, NULL, NULL, timeoutMs, cb, ud);
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  return enqueue(url, NULL, NULL, cb, ud);
}
unsigned net_get_hdr(const char *url, const char *hdr, NetCb cb, void *ud) {
  return enqueue(url, hdr, NULL, cb, ud);
}
unsigned net_size(const char *url, NetCb cb, void *ud) {
  return enqueue_x(url, NULL, NULL, NULL, 10000, 1, 0, 0, cb, ud);
}
unsigned net_resolve(const char *url, NetCb cb, void *ud) {
  return enqueue_x(url, NULL, NULL, NULL, 10000, 2, 1, 0, cb, ud);
}
unsigned net_get_bg(const char *url, int timeoutMs, NetCb cb, void *ud) {
  return enqueue_x(url, NULL, NULL, NULL, timeoutMs, 0, 1, 0, cb, ud);
}
unsigned net_get_bg_max(const char *url, int timeoutMs, size_t maxBody, NetCb cb, void *ud) {
  return enqueue_x(url, NULL, NULL, NULL, timeoutMs, 0, 1, maxBody, cb, ud);
}
unsigned net_get_bg_start(const char *url, int timeoutMs, size_t maxBody, NetCb cb, void *ud) {
  return enqueue_y(url, NULL, NULL, NULL, timeoutMs, 0, 1, maxBody, 1, cb, ud);
}
unsigned net_post_bg(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                     NetCb cb, void *ud) {
  return enqueue_x(url, headers, body ? body : "", contentType ? contentType : "", timeoutMs, 0, 1, 0, cb, ud);
}
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud) {
  return enqueue(url, NULL, json, cb, ud);
}
unsigned net_post_hdr_t(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                        NetCb cb, void *ud) {
  return enqueue_c(url, headers, body ? body : "", contentType ? contentType : "", timeoutMs, cb, ud);
}
unsigned net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs,
                  NetCb cb, void *ud) {
  Req *r = req_new();
  if (!r)
    return 0;
  r->url = req_dup(r, url);
  r->hdr = req_dup(r, headers);
  r->cb = cb;
  r->ud = ud;
  r->timeoutMs = timeoutMs;
  if (len || strcmp(method, "GET")) {
    r->method = strcmp(method, "POST") ? req_dup(r, method) : NULL;
    r->post = malloc(len + 1);
    if (!r->post)
      r->oom = 1;
    else {
      if (len)
        memcpy(r->post, body, len);
      r->post[len] = 0;
      r->postLen = len;
    }
  }
  return submit_req(r);
}
unsigned net_post_hdr_ex(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                         NetCbEx cb, void *ud) {
  Req *r = req_new();
  if (!r)
    return 0;
  r->url = req_dup(r, url);
  r->hdr = req_dup(r, headers);
  r->post = req_dup(r, body);
  r->postLen = body ? strlen(body) : 0;
  r->ctype = body ? req_dup(r, contentType ? contentType : "") : NULL;
  r->cbEx = cb;
  r->ud = ud;
  r->timeoutMs = timeoutMs;
  return submit_req(r);
}
unsigned net_get_hdr_ex(const char *url, const char *hdr, NetCbEx cb, void *ud) {
  return net_post_hdr_ex(url, NULL, NULL, hdr, 0, cb, ud);
}
/* Unlink under mu so a cancelled request can finish even when all workers are busy. */
static int cancel_queued(unsigned id, Req **head, Req **tail) {
  Req *prev = NULL;
  for (Req *r = *head; r; prev = r, r = r->next) {
    if (r->id != id)
      continue;
    if (prev)
      prev->next = r->next;
    else
      *head = r->next;
    if (*tail == r)
      *tail = prev;
    r->cancelled = 1;
    finish_req(r);
    return 1;
  }
  return 0;
}
/* A running request finishes so its connection can be reused. */
void net_cancel_queued(unsigned id) {
  pthread_mutex_lock(&mu);
  if (!cancel_queued(id, &queue, &queueTail) && !cancel_queued(id, &slowQ, &slowTail))
    cancel_queued(id, &bgQ, &bgTail);
  pthread_mutex_unlock(&mu);
}
void net_cancel(unsigned id) {
  pthread_mutex_lock(&mu);
  if (cancel_queued(id, &queue, &queueTail) || cancel_queued(id, &slowQ, &slowTail) ||
      cancel_queued(id, &bgQ, &bgTail) || cancel_queued(id, &fqueue, &fqueueTail)) {
    pthread_mutex_unlock(&mu);
    return;
  }
  if (fileInflight && fileInflight->id == id)
    fileInflight->cancelled = 1;
  for (int i = 0; i < WORKERS; i++)
    if (inflight[i] && inflight[i]->id == id)
      inflight[i]->cancelled = 1;
  for (int i = 0; i < slowLimit; i++) {
    Req *r = slowActive[i].req;
    if (r && r->id == id) {
      r->cancelled = 1;
      slow_notify();
      break;
    }
  }
  for (Req *r = finished; r; r = r->next)
    if (r->id == id)
      r->cancelled = 1;
  pthread_mutex_unlock(&mu);
}
int net_pending(void) {
  pthread_mutex_lock(&mu);
  int n = npending;
  pthread_mutex_unlock(&mu);
  return n;
}
/* parsed answers are freed on a thread of their own: deleting a catalog's tree (thousands of small blocks, made by a
   worker) took 10-25 ms of a frame on the TV */
typedef struct JF {
  cJSON *j;
  struct JF *next;
} JF;
static JF *jfHead;
static pthread_mutex_t jfMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t jfCv = PTHREAD_COND_INITIALIZER;
static int jfThread;
static void *jf_run(void *a) {
  plat_thread_background(15);
  (void)a;
  for (;;) {
    pthread_mutex_lock(&jfMu);
    while (!jfHead)
      pthread_cond_wait(&jfCv, &jfMu);
    JF *f = jfHead;
    jfHead = NULL;
    pthread_mutex_unlock(&jfMu);
    while (f) {
      JF *n = f->next;
      cJSON_Delete(f->j);
      free(f);
      f = n;
    }
  }
  return NULL;
}
void net_json_free(cJSON *j) {
  if (!j)
    return;
  pthread_mutex_lock(&jfMu);
  if (!jfThread) {
    pthread_t t;
    if (sb_thread_start(&t, jf_run, NULL) == 0) {
      pthread_detach(t);
      jfThread = 1;
    }
  }
  if (!jfThread) {
    pthread_mutex_unlock(&jfMu);
    cJSON_Delete(j);
    return;
  }
  JF *f = malloc(sizeof *f);
  f->j = j;
  f->next = jfHead;
  jfHead = f;
  pthread_cond_signal(&jfCv);
  pthread_mutex_unlock(&jfMu);
}
static const unsigned char *curBody;
static cJSON *curJson;
cJSON *net_json(const unsigned char *body) {
  if (body && body == curBody && curJson) {
    cJSON *j = curJson;
    curJson = NULL;
    return j;
  } /* the tree the worker made: the caller owns it */
  return body ? cJSON_Parse((const char *)body) : NULL;
}
/* a frame's share for answers: past it the rest wait, in order, for the next frame (at start or on coming back many
   land at once, and a catalogue's answer is built into its row here) */
#define PUMP_MS 6
static unsigned delivered;
unsigned net_delivered(void) {
  return delivered;
}
static long curAge = -1;
long net_answer_age(void) {
  return curAge;
}
void net_pump(void) {
  Uint32 t0 = SDL_GetTicks();
  pthread_mutex_lock(&mu);
  /* Keep the rest of this batch visible to cancellation, including from a callback. */
  Req *last = finishedTail;
  while (last) {
    Req *r = pop_req(&finished, &finishedTail);
    if (r == last)
      last = NULL;
    int cancelled = r->cancelled;
    pthread_mutex_unlock(&mu);
    curBody = r->body;
    curJson = r->json;
    r->json = NULL;
    curAge = r->file || cancelled ? -1 : r->maxAge;
    {
      static int slowLog = -1;
      if (slowLog < 0)
        slowLog = getenv("SB_SLOWLOG") != NULL;
      Uint32 tc0 = slowLog ? SDL_GetTicks() : 0;
      double stall0 = stall_begin();
      if (r->cbEx)
        r->cbEx(cancelled ? -1 : r->status, cancelled ? NULL : r->body ? r->body : (const unsigned char *)"",
                cancelled ? 0 : r->len, cancelled || r->headLost ? NULL : r->headLen ? r->head : "", r->ud);
      else if (r->cb) {
        if (cancelled)
          r->cb(-1, NULL, 0, r->ud);
        else
          r->cb(r->status, r->body ? r->body : (const unsigned char *)"", r->len, r->ud);
      }
      if (slowLog && SDL_GetTicks() - tc0 > 6) {
        char host[300];
        fprintf(stderr, "[netcb] %u ms for %s (%zu bytes)\n", SDL_GetTicks() - tc0,
                log_url(r->url ? r->url : "", host, sizeof host), r->len);
      }
      double held = stall_over(stall0);
      if (held > 0) {
        char host[300];
        fprintf(stderr, "[stall] %.0f ms: the answer from %s (%zu bytes)\n", held,
                log_url(r->url ? r->url : "", host, sizeof host), r->len);
      }
    } /* development, and the debug logs: which answers cost a frame */
    if (curJson)
      net_json_free(curJson);
    curJson = NULL;
    curBody = NULL; /* the callback did not want the tree */
    curAge = -1;
    free(r->url);
    free(r->hdr);
    free(r->post);
    free(r->ctype);
    free(r->method);
    free(r->body);
    free(r->head);
    req_release(r);
    delivered++;
    pthread_mutex_lock(&mu);
    npending--;
    if (SDL_GetTicks() - t0 >= PUMP_MS)
      break; /* (still in finished: a cancel reaches them there) */
  }
  pthread_mutex_unlock(&mu);
}
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs) {
  return net_fetch_sync_hdr(url, NULL, len, status, timeoutMs);
}
/* a thread that fetches many small things from the same few hosts (the picture workers) keeps one handle: a new TLS
   connection per poster took the TV's connections down when a long Home was scrolled (curl 7, couldn't connect).
   Bounded like the other kept handles. */
#if SB_TPK
static pthread_key_t keepKey, handleKey;
static pthread_once_t netKeys = PTHREAD_ONCE_INIT;
static int netKeysReady;
static void net_keys_destroy_handle(void *handle) {
  f_easy_cleanup(handle);
}
static void net_keys_init(void) {
  if (pthread_key_create(&keepKey, NULL) == 0) {
    if (pthread_key_create(&handleKey, net_keys_destroy_handle) == 0)
      netKeysReady = 1;
    else
      pthread_key_delete(keepKey);
  }
}
void net_keep_this_thread(void) {
  pthread_once(&netKeys, net_keys_init);
  if (netKeysReady)
    pthread_setspecific(keepKey, (void *)(intptr_t)1);
}
static CURL *kept_handle(int *kept) {
  pthread_once(&netKeys, net_keys_init);
  *kept = netKeysReady && pthread_getspecific(keepKey) && f_easy_reset;
  if (!*kept)
    return f_easy_init();
  CURL *handle = pthread_getspecific(handleKey);
  if (handle) {
    f_easy_reset(handle);
  } else {
    handle = f_easy_init();
    if (handle && pthread_setspecific(handleKey, handle) != 0)
      *kept = 0;
  }
  return handle;
}
#else
static __thread int thKeep;
static __thread CURL *thH;
void net_keep_this_thread(void) {
  thKeep = 1;
}
static CURL *kept_handle(int *kept) {
  *kept = thKeep && f_easy_reset;
  if (!*kept)
    return f_easy_init();
  if (thH)
    f_easy_reset(thH);
  else
    thH = f_easy_init();
  return thH;
}
#endif
static unsigned char *fetch_sync_once(const char *url, const char *hdr, const void *post, size_t postLen, size_t *len,
                                      int *status, int timeoutMs, int *early, int *gen, NetPost *np);
unsigned char *net_fetch_sync_hdr(const char *url, const char *hdr, size_t *len, int *status, int timeoutMs) {
  unsigned char *b = fetch_sync_once(url, hdr, NULL, 0, len, status, timeoutMs, NULL, NULL, NULL);
  if (!b && *status == 0 && fix_retry(url))
    b = fetch_sync_once(url, hdr, NULL, 0, len, status, timeoutMs, NULL, NULL,
                        NULL); /* (once more, by the DoH address: see fix_retry) */
  return b;
}
unsigned char *net_post_sync(const char *url, const char *hdr, const void *body, size_t blen, size_t *len, int *status,
                             int timeoutMs, int *unsent, int *dnsGen, NetPost *np) {
  *unsent = 1;
  *dnsGen = -1;
  np->retryAfter = 0;
  np->complete = 0;
  np->nameFailed = 0;
  if (!__atomic_load_n(&curlReady, __ATOMIC_ACQUIRE)) { /* (libcurl not loaded or not set up: no answer) */
    *status = 0;
    *len = 0;
    return NULL;
  }
  return fetch_sync_once(url, hdr, body ? body : "", blen, len, status, timeoutMs, unsent, dnsGen, np);
}
void *net_post_cache_new(void) {
  CURLSH *sh = f_share_init && f_share_setopt && f_share_cleanup ? f_share_init() : NULL;
  if (sh && f_share_setopt(sh, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS) != CURLSHE_OK) {
    f_share_cleanup(sh);
    sh = NULL;
  } /* (one thread uses it at a time: no locks) */
  if (!sh)
    fprintf(stderr, "[net] no name cache of its own for these requests: each looks its name up\n");
  return sh;
}
void net_post_cache_free(void *cache) {
  if (cache)
    f_share_cleanup((CURLSH *)cache);
}
int net_dns_async(void) {
  return dnsAsync;
}
int net_dns_retry(const char *url, int waitMs, int gen) {
  return fix_retry_ms(url, waitMs, gen);
}
int net_host_skipped(const char *url) {
  return fix_down(url);
}
void net_host_retry_now(const char *url) {
  int i = fix_idx_url(url);
  if (i < 0)
    return;
  pthread_mutex_lock(&fxMu);
  fx[i].downUntil = 0;
  fx[i].fails = 0;
  pthread_mutex_unlock(&fxMu);
}
/* early (when given): 1 when the request failed before anything was sent (no connection, or none made safe) */
static unsigned char *fetch_sync_once(const char *url, const char *hdr, const void *post, size_t postLen, size_t *len,
                                      int *status, int timeoutMs, int *early, int *gen, NetPost *np) {
  Req r;
  memset(&r, 0, sizeof r);
  r.url = (char *)url;
  if (fix_down(url)) {
    *status = 0;
    *len = 0;
    return NULL;
  }
  int kept;
  CURL *c = kept_handle(&kept);
  if (!c) {
    *status = 0;
    *len = 0;
    return NULL;
  }
  if (!http_only(c)) {
    if (!kept)
      f_easy_cleanup(c);
    *status = 0;
    *len = 0;
    if (early)
      *early = 0; /* an unsupported policy will not improve after a retry */
    return NULL;
  }
  if (kept) {
    f_easy_setopt(c, CURLOPT_MAXCONNECTS, 6L); /* (the picture workers: posters, backgrounds and logos come from 4-6
                                                   hosts - TMDB, metahub's two, the addons' own - and with 2 kept a
                                                   worker dropped one for each new host: 25 of 42 slow pictures paid a
                                                   new connection and TLS, about 1 s, before their first byte) */
    f_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
  }
  if (np && np->cache) { /* a POST sent again, and telegra.ph's page after its author, take the address looked up a
                           moment before from the run's own cache, kept as long as the run: no new lookup that could
                           hang past the timeout (#43); a DoH address pinned in it (CURLOPT_RESOLVE) leaves with it */
    f_easy_setopt(c, CURLOPT_SHARE, (CURLSH *)np->cache);
    f_easy_setopt(c, CURLOPT_DNS_CACHE_TIMEOUT, 300L); /* (longer than a run; not -1: 8.11 then prunes all) */
  }
  struct curl_slist *hs = hdr ? f_slist_append(NULL, hdr) : NULL;
  if (hs)
    f_easy_setopt(c, CURLOPT_HTTPHEADER, hs);
  f_easy_setopt(c, CURLOPT_URL, url);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, &r);
  f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  f_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
  unsigned long long began = ms_now();
  silent_limit(c, &began);
  f_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)timeoutMs);
  f_easy_setopt(c, CURLOPT_USERAGENT, ua());
  f_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  if (post) {
    f_easy_setopt(c, CURLOPT_POSTFIELDS, post);
    f_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)postLen);
    f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L); /* (a POST is sent once: a redirect is its answer) */
  }
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  char eb[CURL_ERROR_SIZE];
  eb[0] = 0;
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, eb); /* curl's own words for a failure, for the log */
  struct curl_slist *res = NULL;
  fix_apply(c, url, &res, gen);
  CURLcode rc = f_easy_perform(c);
  long code = 0;
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, (char *)NULL);
  /* a POST's Retry-After in s (clamped before it narrows), whether the transfer ended whole, whether it failed at the
     name lookup (a lookup that hung may have outlasted the timeout) */
  if (np && np->cache && kept)
    f_easy_setopt(c, CURLOPT_SHARE, (CURLSH *)NULL); /* (a kept handle lets go of the run's cache) */
  if (np) {
    np->retryAfter = 0;
    np->complete = rc == CURLE_OK;
    np->nameFailed =
        rc == CURLE_COULDNT_RESOLVE_HOST || (rc == CURLE_OPERATION_TIMEDOUT && !strncmp(eb, "Resolving timed out", 19));
#if LIBCURL_VERSION_NUM >= 0x074200 /* (a libcurl older than 7.66 does not know it: none) */
    curl_off_t ra = 0;
    if (f_easy_getinfo(c, CURLINFO_RETRY_AFTER, &ra) == CURLE_OK && ra > 0)
      np->retryAfter = ra > 3600 ? 3600 : (int)ra;
#endif
  }
  if (early) { /* (only failures known to come before the request: no address, no connection, no TLS) */
    double con = 0, tls = 0;
    f_easy_getinfo(c, CURLINFO_CONNECT_TIME, &con);
    f_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &tls);
    *early = rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_COULDNT_CONNECT || rc == CURLE_SSL_CONNECT_ERROR ||
             rc == CURLE_PEER_FAILED_VERIFICATION ||
             (rc == CURLE_OPERATION_TIMEDOUT && (con <= 0 || (!strncmp(url, "https:", 6) && tls <= 0)));
  }
  if (kept)
    net_stats(c, rc, -1);
  else {
    char *pip = NULL, h[64];
    url_host(url, h, sizeof h);
    if (fix_idx_url(url) >= 0) {
      f_easy_getinfo(c, CURLINFO_PRIMARY_IP, &pip);
      fix_result(h, rc, code, pip); /* (net_stats does this for kept handles) */
    }
    link_note(h, rc, code);
    f_easy_cleanup(c);
  }
  if (hs)
    f_slist_free_all(hs);
  if (res)
    f_slist_free_all(res);
  /* (a POST: any final status that came, cut short or not; a 1xx alone is no answer) */
  *status = rc == CURLE_OK || (post && code >= 200) ? (int)code : 0;
  *len = r.len;
  if (post ? *status < 200 || *status > 299 || rc != CURLE_OK : *status != 200 && *status != 206) {
    {
      static unsigned nf;
      if (nf++ < 200 || nf % 50 == 0)
        fprintf(stderr, "[net] %s failed: curl %d, http %ld, %zu bytes%s%s\n", post ? "post" : "fetch", (int)rc, code,
                r.len, eb[0] ? ": " : "", eb);
    }
    if (!post || !*status || rc != CURLE_OK) { /* (a POST keeps a whole answer's body: a 201's, an error's reason) */
      free(r.body);
      *len = 0;
      return NULL;
    }
  }
  return r.body;
}

/* ---- a download read as it arrives (worker threads only: it blocks) ---------------------------- */
typedef struct {
  NetSink sink;
  void *ud;
  int stopped;
} StreamCtx;
static size_t stream_data(char *p, size_t s, size_t n, void *ud) {
  StreamCtx *x = ud;
  if (!x->sink((const unsigned char *)p, s * n, x->ud)) {
    x->stopped = 1;
    return 0;
  }
  return s * n;
}
static int stream_poll(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
  (void)a;
  (void)b;
  (void)c;
  (void)d;
  StreamCtx *x = ud;
  if (!x->sink(NULL, 0, x->ud)) {
    x->stopped = 1;
    return 1;
  }
  return 0;
} /* a stalled transfer can still be stopped */
int net_stream_sync(const char *url, int timeoutMs, NetSink sink, void *ud) {
  if (!f_easy_init && !resolve())
    return 0;
  CURL *c = f_easy_init();
  if (!c)
    return 0;
  if (!http_only(c)) {
    f_easy_cleanup(c);
    return 0;
  }
  StreamCtx x = { sink, ud, 0 };
  f_easy_setopt(c, CURLOPT_URL, url);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, stream_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, &x);
  f_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, stream_poll);
  f_easy_setopt(c, CURLOPT_XFERINFODATA, &x);
  f_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  f_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
  f_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)timeoutMs);
  f_easy_setopt(c, CURLOPT_USERAGENT,
                ua()); /* no Accept-Encoding: the bytes counted are the bytes that crossed the line */
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  CURLcode rc = f_easy_perform(c);
  long code = 0;
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  f_easy_cleanup(c);
  if (x.stopped)
    return -1;
  return rc == CURLE_OK ? (int)code : 0;
}

/* ---- a GET passed through as it arrives, with the caller's headers (the stream proxy: worker threads only) ----------
 */
typedef struct {
  NetHdrSink hs;
  NetSink sink;
  void *ud;
  int stopped;
  CURL *c;
  NetJar *jar; /* NULL: none, or its cookies were taken back */
  struct curl_slist *had;
} PipeCtx;
static void jar_in(NetJar *j, CURL *c, const struct curl_slist *had);
/* Not libcurl's own shared cookies: one request reads those while another replaces them, and the app goes down with it
   (seen with 8.14). Each request has a copy, and what its answers changed is put back */
#define JAR_MAX 100
struct NetJar {
  pthread_mutex_t mu;
  char *line[JAR_MAX]; /* as CURLINFO_COOKIELIST gives them: domain, subdomains too, path, Secure, end, name, value */
  char *own; /* the addon's, one a line in the same form; NULL: none, or they stay the header they are */
  int n, refs;
};
static int is_cookie_line(const char *h) {
  h += strspn(h, " \t");
  return !strncasecmp(h, "cookie", 6) && h[6 + strspn(h + 6, " \t")] == ':';
}
/* The addon's Cookie as cookies of url's host. Left a header beside the ones kept here it would be a second Cookie
   line, which many servers misread, and an older libcurl sends such a header on to the host a redirect names. NULL when
   there is none, or one that cannot be written so */
static char *own_cookies(const char *url, const char *headers) {
  const char *sep = strstr(url, "://"), *h = sep ? sep + 3 : "", *end = h + strcspn(h, "/?#");
  int tls = !strncasecmp(url, "https:", 6);
  for (const char *p = h; p < end; p++)
    if (*p == '@')
      h = p + 1; /* (user:password@) */
  if (h == end)
    return NULL;
  size_t hl = *h == '[' ? strcspn(++h, "]") : strcspn(h, ":/?#"), n = 0, cap = 0;
  for (size_t i = 0; i < hl; i++)
    if ((unsigned char)h[i] <= ' ' || (unsigned char)h[i] >= 127 || h[i] == '%')
      return NULL; /* (libcurl writes such a host another way) */
  char *out = NULL;
  for (const char *p = headers ? headers : ""; *p; p += strcspn(p, "\n"), p += *p == '\n') {
    if (!is_cookie_line(p))
      continue;
    const char *stop = p + strcspn(p, "\n"), *c = strchr(p, ':') + 1;
    while (c < stop) {
      size_t l = strcspn(c, ";\n");
      const char *a = c, *z = c + l, *eq;
      c = z < stop ? z + 1 : stop;
      while (a < z && (*a == ' ' || *a == '\t'))
        a++;
      while (z > a && (z[-1] == ' ' || z[-1] == '\t'))
        z--;
      if (a == z)
        continue;
      eq = memchr(a, '=', (size_t)(z - a));
      size_t need = hl + (size_t)(z - a) + 32;
      char *g = !eq || eq == a || memchr(a, '\t', (size_t)(z - a)) || (!tls && !strncmp(a, "__", 2))
                    ? NULL
                    : realloc(out, cap = n + need);
      if (!g) {
        free(out);
        return NULL;
      }
      out = g;
      /* host, not its subdomains, every path, Secure, no end date, name, value */
      n += (size_t)snprintf(out + n, cap - n, "%.*s\tFALSE\t/\t%s\t0\t%.*s\t%.*s\n", (int)hl, h, tls ? "TRUE" : "FALSE",
                            (int)(eq - a), a, (int)(z - eq - 1), eq + 1);
    }
  }
  return out;
}
NetJar *net_jar_new(const char *url, const char *headers) {
  NetJar *j = calloc(1, sizeof *j);
  if (!j)
    return NULL;
  pthread_mutex_init(&j->mu, NULL);
  j->own = own_cookies(url, headers);
  j->refs = 1;
  return j;
}
NetJar *net_jar_ref(NetJar *j) {
  if (j)
    __atomic_add_fetch(&j->refs, 1, __ATOMIC_RELAXED);
  return j;
}
void net_jar_unref(NetJar *j) {
  if (!j || __atomic_sub_fetch(&j->refs, 1, __ATOMIC_ACQ_REL))
    return;
  for (int i = 0; i < j->n; i++)
    free(j->line[i]);
  free(j->own);
  pthread_mutex_destroy(&j->mu);
  free(j);
}
static int jar_find(NetJar *j, const char *line) { /* that very line's place, -1 when it is not there; under mu */
  for (int i = 0; i < j->n; i++)
    if (!strcmp(j->line[i], line))
      return i;
  return -1;
}
static void jar_drop(NetJar *j, int i) {
  free(j->line[i]);
  memmove(j->line + i, j->line + i + 1, (size_t)(--j->n - i) * sizeof *j->line);
}
static int same_cookie(const char *a, const char *b) { /* one replaces the other: domain, path and name are equal */
  a += strncmp(a, "#HttpOnly_", 10) ? 0 : 10;
  b += strncmp(b, "#HttpOnly_", 10) ? 0 : 10;
  for (int f = 0; f < 6; f++) {
    size_t l = strcspn(a, "\t"), m = strcspn(b, "\t");
    if (f != 3 && f != 4 && (l != m || memcmp(a, b, l))) /* (Secure and the end date may change) */
      return 0;
    a += l + (a[l] != 0);
    b += m + (b[m] != 0);
  }
  return 1;
}
static int in_list(const struct curl_slist *l, const char *line) {
  for (; l; l = l->next)
    if (!strcmp(l->data, line))
      return 1;
  return 0;
}
/* the stream's cookies on a request's handle, the addon's last: an answer may have set another under the same name.
   had: the handle's cookies now. 1: the addon's are among them, so its header is not sent as well */
static int jar_out(NetJar *j, CURL *c, struct curl_slist **had) {
  if (f_easy_setopt(c, CURLOPT_COOKIEFILE, "") != CURLE_OK)
    return 0;
  pthread_mutex_lock(&j->mu);
  for (int i = 0; i < j->n; i++)
    f_easy_setopt(c, CURLOPT_COOKIELIST, j->line[i]);
  pthread_mutex_unlock(&j->mu);
  char *lines = j->own ? strdup(j->own) : NULL;
  int ok = lines != NULL;
  for (char *l = lines, *nl; l && (nl = strchr(l, '\n')); l = nl + 1) {
    *nl = 0;
    ok &= f_easy_setopt(c, CURLOPT_COOKIELIST, l) == CURLE_OK;
  }
  free(lines);
  f_easy_getinfo(c, CURLINFO_COOKIELIST, had);
  return ok;
}
/* what the answers set or took away, for the stream's next requests (others may have changed the rest meanwhile) */
static void jar_in(NetJar *j, CURL *c, const struct curl_slist *had) {
  struct curl_slist *now = NULL;
  if (f_easy_getinfo(c, CURLINFO_COOKIELIST, &now) != CURLE_OK)
    return;
  pthread_mutex_lock(&j->mu);
  for (const struct curl_slist *l = had; l; l = l->next) {
    int i = in_list(now, l->data) ? -1 : jar_find(j, l->data);
    if (i >= 0)
      jar_drop(j, i);
  }
  for (const struct curl_slist *l = now; l; l = l->next) {
    char *line = in_list(had, l->data) ? NULL : strdup(l->data);
    if (!line)
      continue;
    for (int i = j->n - 1; i >= 0; i--)
      if (same_cookie(j->line[i], line))
        jar_drop(j, i);
    if (j->n == JAR_MAX)
      jar_drop(j, 0);
    j->line[j->n++] = line;
  }
  pthread_mutex_unlock(&j->mu);
  f_slist_free_all(now);
}
static size_t pipe_hdr(char *p, size_t s, size_t n, void *ud) {
  PipeCtx *x = ud;
  size_t l = s * n;
  char
      line[4096 + 16]; /* (a redirect's address: cut, a playlist's own addresses would be worked out from half of it) */
  size_t k = l < sizeof line - 1 ? l : sizeof line - 1;
  memcpy(line, p, k);
  line[k] = 0;
  x->hs(line, x->ud);
  return l;
}
static size_t pipe_data(char *p, size_t s, size_t n, void *ud) {
  PipeCtx *x = ud;
  if (x->jar) /* (before the player has a byte: it may ask for the next part while this one goes on) */
    jar_in(x->jar, x->c, x->had);
  x->jar = NULL;
  if (!x->sink((const unsigned char *)p, s * n, x->ud)) {
    x->stopped = 1;
    return 0;
  }
  return s * n;
}
static int pipe_poll(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
  (void)a;
  (void)b;
  (void)c;
  (void)d;
  PipeCtx *x = ud;
  if (!x->sink(NULL, 0, x->ud)) {
    x->stopped = 1;
    return 1;
  }
  return 0;
}
int net_pipe_sync(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec) {
  return net_pipe_jar(url, headers, head, hs, sink, ud, stallSec, NULL);
}
int net_pipe_jar(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec,
                 NetJar *jar) {
  if (!f_easy_init && !resolve())
    return 0;
  CURL *c = f_easy_init();
  if (!c)
    return 0;
  if (!http_only(c)) {
    f_easy_cleanup(c);
    return 0;
  }
  PipeCtx x = { hs, sink, ud, 0, c, jar, NULL };
  int own = jar && jar_out(jar, c, &x.had);
  struct curl_slist *sl = NULL;
  char *hd = headers ? strdup(headers) : NULL;
  for (char *h = hd, *nl; h && *h; h = nl ? nl + 1 : NULL) {
    nl = strchr(h, '\n');
    if (nl)
      *nl = 0;
    if (*h && !(own && is_cookie_line(h)))
      sl = f_slist_append(sl, h);
  }
  f_easy_setopt(c, CURLOPT_URL, url);
  if (!headers || !strcasestr(headers, "cookie:")) /* (the addon's own are sent alone) */
    f_easy_setopt(c, CURLOPT_COOKIEFILE, "");
  f_easy_setopt(c, CURLOPT_HEADERFUNCTION, pipe_hdr);
  f_easy_setopt(c, CURLOPT_HEADERDATA, &x);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, pipe_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, &x);
  f_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, pipe_poll);
  f_easy_setopt(c, CURLOPT_XFERINFODATA, &x);
  f_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  f_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
  f_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
  f_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, (long)(stallSec > 0 ? stallSec : 60));
  f_easy_setopt(c, CURLOPT_USERAGENT,
                web_ua()); /* a User-Agent among the headers replaces it */
  if (head)
    f_easy_setopt(c, CURLOPT_NOBODY, 1L);
  if (sl)
    f_easy_setopt(c, CURLOPT_HTTPHEADER, sl);
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  CURLcode rc = f_easy_perform(c);
  long code = 0;
  f_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  if (x.jar)
    jar_in(x.jar, c, x.had);
  if (x.had)
    f_slist_free_all(x.had);
  f_easy_cleanup(c);
  if (sl)
    f_slist_free_all(sl);
  free(hd);
  if (x.stopped)
    return -1;
  return rc == CURLE_OK ? (int)code : 0;
}

/* ---- ranged reads ---------------------------------------------------------------------------- */
struct NetRange {
  CURL *c;
  int follow; /* 0: a resolved address, a redirect comes back as NR_MOVED; 1: an addon's link, followed at every read;
                 2 (as made): followed once, then read where it led */
  char link[4096], direct[4096]; /* (2) the link last followed and where it led ("" nowhere yet) */
  long long size; /* ...and the file's size there, -1 unknown */
  int fresh; /* ...and nothing read from it yet */
  char eff[4096]; /* where the last good read came from (its redirects followed) */
  char loc[4096]; /* a redirect not followed: where it pointed */
  char why[256]; /* the last failure in curl's words, for the log (hosts only: debrid links carry tokens) */
  long conns, reads; /* connections opened over this handle's reads */
  int strict; /* net_range_strict: the next reads must be the exact part asked for */
};
static void host_of(const char *u, char *o, size_t n) { /* "https://host" of an address, without its path or token */
  const char *p = u ? strstr(u, "://") : NULL;
  p = p ? p + 3 : (u ? u : "");
  size_t k = strcspn(p, "/?#");
  snprintf(o, n, "%.*s", (int)(k < 200 ? k : 200), p);
}
typedef struct {
  unsigned char *buf;
  long len, got;
  int status, isRange;
  long long reqStart, crStart, crEnd, total;
  int norange;
  int strict, crSeen, crExact, hdrDone; /* (net_range_strict) Content-Range lines in the last hop's head (not its
                                           trailers: hdrDone once the blank line ends it); the last one parsed whole */
} RangeCtx;
/* "bytes A-B/T", or a star for T, nothing else after the spaces: unsigned decimals that fit, A <= B, B < T */
static int cr_exact(const char *v, long long *a, long long *b, long long *t) {
  while (*v == ' ' || *v == '\t')
    v++;
  if (strncasecmp(v, "bytes ", 6))
    return 0;
  v += 6;
  long long f[3] = { 0, 0, -1 };
  for (int k = 0; k < 3; k++) {
    if (k == 2 && *v == '*') {
      v++;
      break;
    }
    if (*v < '0' || *v > '9')
      return 0;
    long long x = 0;
    for (; *v >= '0' && *v <= '9'; v++) {
      if (x > (LLONG_MAX - (*v - '0')) / 10)
        return 0;
      x = x * 10 + (*v - '0');
    }
    f[k] = x;
    if (k < 2 && *v++ != (k == 0 ? '-' : '/'))
      return 0;
  }
  while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')
    v++;
  if (*v || f[0] > f[1] || (f[2] >= 0 && f[1] >= f[2]))
    return 0;
  *a = f[0];
  *b = f[1];
  *t = f[2];
  return 1;
}
static size_t range_hdr(char *p, size_t s, size_t n, void *ud) {
  RangeCtx *r = ud;
  size_t l = s * n;
  char line[512];
  size_t k = l < sizeof line - 1 ? l : sizeof line - 1;
  memcpy(line, p, k);
  line[k] = 0;
  int code;
  if (line[0] == '\r' || line[0] == '\n') {
    r->hdrDone = 1; /* (the head's end: what comes after it in this callback is a trailer) */
    return l;
  }
  if (sscanf(line, "HTTP/%*s %d", &code) == 1) {
    r->status = code;
    r->crStart = r->crEnd = -1;
    r->total = -1;
    r->crSeen = r->crExact = r->hdrDone = 0;
  } /* each redirect hop starts again (its size too: a hop's length is not the file's) */
  else if (!strncasecmp(line, "content-range:", 14)) {
    long long a, b, t;
    long long ea, eb, et;
    if (r->strict) { /* the whole value parsed (a line longer than the copy is not exact), its values kept; a trailer's
                        line counts as a second one (refused) */
      r->crSeen += r->hdrDone ? 2 : 1;
      r->crExact = k == l && cr_exact(line + 14, &ea, &eb, &et) && ea >= 0 && eb >= ea;
      if (r->crExact) {
        r->crStart = ea;
        r->crEnd = eb;
        r->total = et;
      }
      return l;
    }
    char star[4];
    if (sscanf(line + 14, " bytes %lld-%lld/%lld", &a, &b, &t) == 3) {
      r->crStart = a;
      r->crEnd = b;
      r->total = t;
    } else if (sscanf(line + 14, " bytes %lld-%lld/%1s", &a, &b, star) == 3) {
      r->crStart = a;
      r->crEnd = b;
    }
  } else if (!strncasecmp(line, "content-length:", 15) && r->status == 200) {
    long long cl = atoll(line + 15);
    if (cl > 0)
      r->total = cl;
  }
  return l;
}
static size_t range_data(char *p, size_t s, size_t n, void *ud) {
  RangeCtx *r = ud;
  size_t add = s * n;
  if (r->status >= 300 && r->status < 400)
    return add; /* a redirect's body */
  if (r->status == 200 && r->isRange) {
    r->norange = 1;
    return 0;
  } /* the server ignored the Range */
  if (r->status == 206 && r->crStart >= 0 && r->crStart != r->reqStart) {
    r->norange = 1;
    return 0;
  } /* another part than asked */
  long need = r->len - r->got;
  if (need <= 0)
    return 0;
  long take = (long)add < need ? (long)add : need;
  memcpy(r->buf + r->got, p, take);
  r->got += take;
  if (take < (long)add)
    return 0; /* more than was asked: stop */
  if (r->got >= r->len && r->status != 206)
    return 0; /* a 200 for the whole file must not keep downloading */
  return add; /* a 206 that ends here completes: stopping it closed the connection, and every read paid a new one
                 (connect, TLS, slow start) */
}
NetRange *net_range_new(void) {
  if (!f_easy_init && !resolve())
    return NULL;
  NetRange *r = calloc(1, sizeof *r);
  r->c = f_easy_init();
  if (!r->c) {
    free(r);
    return NULL;
  }
  r->follow = 2;
  return r;
}
void net_range_strict(NetRange *r, int on) {
  if (r)
    r->strict = on;
}
void net_range_follow(NetRange *r, int on) {
  if (r)
    r->follow = on != 0;
}
const char *net_range_url(NetRange *r) {
  return r ? r->eff : "";
}
const char *net_range_location(NetRange *r) {
  return r ? r->loc : "";
}
const char *net_range_why(NetRange *r) {
  return r ? r->why : "";
}
long net_range_conns(NetRange *r) {
  return r ? r->conns : 0;
}
/* once: what the reading runs on (the TV's own libcurl on webOS), for the log */
void net_range_info(void) {
  static int done;
  if (done || (!f_easy_init && !resolve()))
    return;
  done = 1;
  const char *ver = "?", *ssl = "?";
  int h2 = 0;
  curl_version_info_data *v = f_version_info ? f_version_info(CURLVERSION_NOW) : NULL;
  if (v) {
    ver = v->version ? v->version : "?";
    ssl = v->ssl_version ? v->ssl_version : "none";
    h2 = (v->features & CURL_VERSION_HTTP2) != 0;
  }
  char rmem[64] = "?";
  FILE *f = fopen("/proc/sys/net/ipv4/tcp_rmem", "r");
  if (f) {
    if (!fgets(rmem, sizeof rmem, f))
      snprintf(rmem, sizeof rmem, "?");
    fclose(f);
    rmem[strcspn(rmem, "\r\n")] = 0;
  }
  SB_DEBUG_LOG("[net] ranged reads: libcurl %s, %s, HTTP/2 %s, tcp_rmem %s\n", ver, ssl, h2 ? "yes" : "no", rmem);
}
void net_range_free(NetRange *r) {
  if (!r)
    return;
  if (r->c)
    f_easy_cleanup(r->c);
  free(r);
}
static int range_read(NetRange *h, const char *url, int follow, long long start, long len, unsigned char **out,
                      long *got, long long *total, int *httpStatus, int timeoutMs) {
  *out = NULL;
  *got = 0;
  if (total)
    *total = -1;
  if (httpStatus)
    *httpStatus = 0;
  if (!h || len <= 0 || start < 0 || start > LLONG_MAX - len)
    return NR_NET;
  CURL *c = h->c;
  if (!http_only(c)) {
    h->loc[0] = 0;
    snprintf(h->why, sizeof h->why, "could not restrict libcurl to HTTP and HTTPS");
    return NR_NET;
  }
  RangeCtx r;
  memset(&r, 0, sizeof r);
  r.buf = malloc(len);
  if (!r.buf)
    return NR_NET; /* (no memory for the answer: the transfer would write into nothing) */
  r.len = len;
  r.total = -1;
  r.crStart = r.crEnd = -1;
  r.reqStart = start;
  r.strict = h->strict;
  r.isRange = start > 0; /* asked from past the start: a 200 means no Range support */
  char rg[64];
  snprintf(rg, sizeof rg, "%lld-%lld", start, start + len - 1);
  f_easy_setopt(c, CURLOPT_URL, url);
  f_easy_setopt(c, CURLOPT_COOKIEFILE, ""); /* (a host's redirect may set a cookie its file asks for: this handle's) */
  f_easy_setopt(c, CURLOPT_RANGE, rg);
  f_easy_setopt(c, CURLOPT_HEADERFUNCTION, range_hdr);
  f_easy_setopt(c, CURLOPT_HEADERDATA, &r);
  f_easy_setopt(c, CURLOPT_WRITEFUNCTION, range_data);
  f_easy_setopt(c, CURLOPT_WRITEDATA, &r);
  f_easy_setopt(c, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
  f_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 6000L);
  f_easy_setopt(c, CURLOPT_TIMEOUT_MS, (long)timeoutMs);
  f_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 32768L); /* a stalled body gives up after 10 s under 32 KB/s */
  f_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 10L);
  f_easy_setopt(c, CURLOPT_BUFFERSIZE, 262144L); /* fewer callbacks on the TV's CPU at 100+ Mb/s */
  f_easy_setopt(c, CURLOPT_USERAGENT, web_ua());
  f_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
  if (share)
    f_easy_setopt(c, CURLOPT_SHARE, share); /* a reconnect then skips the DNS lookup and resumes TLS */
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  char eb[CURL_ERROR_SIZE];
  eb[0] = 0;
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, eb);
  CURLcode rc = f_easy_perform(c);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, (char *)NULL);
  long nc = 0;
  f_easy_getinfo(c, CURLINFO_NUM_CONNECTS, &nc);
  h->conns += nc;
  h->reads++;
  if (httpStatus)
    *httpStatus = r.status;
  if (total)
    *total = r.total;
  h->loc[0] = 0;
  if (r.norange) {
    free(r.buf);
    snprintf(h->why, sizeof h->why, "the server sent another part than asked (HTTP %d)", r.status);
    return NR_NORANGE;
  }
  if (h->strict && r.got > 0) {
    long long last = start + len - 1; /* (checked above: no overflow) */
    int ok = rc == CURLE_OK && r.status == 206 && r.crSeen == 1 && r.crExact && r.crStart == start &&
             r.crEnd >= r.crStart && r.crEnd <= last;
    /* all of the part: as asked, or shorter only where the file ends (a known total says so) */
    ok = ok && r.got == r.crEnd - r.crStart + 1 && (r.crEnd == last || (r.total >= 0 && r.crEnd == r.total - 1));
    if (!ok) {
      free(r.buf);
      snprintf(h->why, sizeof h->why, "not the exact part asked for (HTTP %d, %lld-%lld, %ld bytes, curl %d)",
               r.status, r.crStart, r.crEnd, r.got, (int)rc);
      return NR_NORANGE;
    }
  } /* net_range_strict: a 206 whose Content-Range is the part asked for (or its start to the file's end), all of it */
  if (r.got > 0 && (r.status == 200 || r.status == 206)) {
    char *e = NULL;
    f_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &e);
    snprintf(h->eff, sizeof h->eff, "%s", e ? e : url);
    *out = r.buf;
    *got = r.got;
    return NR_OK;
  } /* full, or a server that cut the response: what came */
  free(r.buf);
  if (!follow && r.status >= 300 && r.status < 400) {
    char *l = NULL;
    f_easy_getinfo(c, CURLINFO_REDIRECT_URL, &l);
    snprintf(h->loc, sizeof h->loc, "%s", l ? l : "");
    char hl[220];
    host_of(h->loc, hl, sizeof hl);
    snprintf(h->why, sizeof h->why, "HTTP %d to %s", r.status, hl[0] ? hl : "(no Location)");
    return NR_MOVED;
  } /* a resolved address that moves on: the caller asks the addon again */
  {
    long rcnt = 0;
    char *ip = NULL, *e = NULL, *l = NULL;
    f_easy_getinfo(c, CURLINFO_REDIRECT_COUNT, &rcnt);
    f_easy_getinfo(c, CURLINFO_PRIMARY_IP, &ip);
    f_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &e);
    f_easy_getinfo(c, CURLINFO_REDIRECT_URL, &l);
    char he[220], hl[220];
    host_of(e, he, sizeof he);
    host_of(l, hl, sizeof hl);
    snprintf(h->why, sizeof h->why, "curl %d (%s), HTTP %d, %ld redirects, at %s%s%s, ip %s", (int)rc,
             eb[0] ? eb : "no message", r.status, rcnt, he, hl[0] ? ", next " : "", hl, ip && ip[0] ? ip : "?");
  }
  if (rc == CURLE_OPERATION_TIMEDOUT)
    return NR_TIMEOUT;
  if (r.status == 429 || r.status >= 500)
    return NR_BUSY;
  if (r.status >= 400)
    return NR_HTTP;
  return NR_NET;
}
/* An addon's link most often sends the reader on to the file's server. Asking the link again for every part costs a
   round trip (and the addon's own work) each time, which made small reads several times slower than the server is */
int net_range_get(NetRange *h, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *httpStatus, int timeoutMs) {
  long long t = -1;
  int e;
  if (h && h->follow == 2 && h->direct[0] && !strcmp(h->link, url)) {
    e = range_read(h, h->direct, 0, start, len, out, got, &t, httpStatus, timeoutMs);
    if (total)
      *total = t;
    if (e == NR_OK && (t < 0 || h->size < 0 || t == h->size)) {
      h->fresh = 0;
      return e;
    }
    h->direct[0] = 0; /* expired, moved or failing: the link is asked again */
    if (e == NR_HTTP && h->fresh)
      h->follow = 1; /* (good only through the link: it wants the link's name and password, or serves once) */
    if (e == NR_NET || e == NR_TIMEOUT || e == NR_BUSY)
      return e; /* ...by the caller's next try: this one has had its time */
    free(*out); /* (another file's bytes) */
  }
  e = range_read(h, url, !h || h->follow, start, len, out, got, &t, httpStatus, timeoutMs);
  if (total)
    *total = t;
  if (e == NR_OK && h->follow == 2 && strcmp(h->eff, url) && strlen(url) < sizeof h->link &&
      strlen(h->eff) < sizeof h->eff - 1) { /* (one that may have been cut is not kept) */
    snprintf(h->link, sizeof h->link, "%s", url);
    snprintf(h->direct, sizeof h->direct, "%s", h->eff);
    h->size = t;
    h->fresh = 1;
  }
  return e;
}

/* ---- a connection kept open for a WebSocket (net.h, net_ws_*) ------------------------------------------------ */
/* libcurl's connect-only mode: it makes the connection (the lookup, the TCP, and the TLS for https) and then lets go of
   the protocol; the bytes go through curl_easy_send / curl_easy_recv. Every libcurl since 7.18 has these, which one
   built without WebSocket support (a TV's system one) does too: the WebSocket is spoken in core/wsframe.c. */
struct NetWs {
  CURL *c;
  curl_socket_t s;
};
int net_ws_supported(void) {
  return __atomic_load_n(&curlReady, __ATOMIC_ACQUIRE) && f_easy_send && f_easy_recv;
}
/* 1 ready, 0 time is up, -1 the socket failed */
static int ws_wait(curl_socket_t s, int forWrite, int ms) {
  if (ms < 0)
    ms = 0;
#ifdef _WIN32
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(s, &fds);
  struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
  int r = select(0, forWrite ? NULL : &fds, forWrite ? &fds : NULL, NULL, &tv);
#else
  struct pollfd p = { s, (short)(forWrite ? POLLOUT : POLLIN), 0 };
  int r = poll(&p, 1, ms);
  if (r < 0 && errno == EINTR)
    return 0;
#endif
  return r < 0 ? -1 : r > 0;
}
NetWs *net_ws_open(const char *url, int timeoutMs) {
  if (!net_ws_supported() || !url)
    return NULL;
  CURL *c = f_easy_init();
  if (!c)
    return NULL;
  NetWs *w = calloc(1, sizeof *w);
  if (!w) {
    f_easy_cleanup(c);
    return NULL;
  }
  char eb[CURL_ERROR_SIZE];
  eb[0] = 0;
  f_easy_setopt(c, CURLOPT_URL, url);
  f_easy_setopt(c, CURLOPT_CONNECT_ONLY, 1L);
  /* (no h2 in the ALPN: an Upgrade is HTTP/1.1's) */
  f_easy_setopt(c, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, (long)timeoutMs);
  if (!http_only(c)) {
    f_easy_cleanup(c);
    free(w);
    return NULL;
  }
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, eb);
  CURLcode rc = f_easy_perform(c);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, (char *)NULL);
  curl_socket_t s = CURL_SOCKET_BAD;
  if (rc == CURLE_OK) {
#ifdef CURLINFO_ACTIVESOCKET
    if (f_easy_getinfo(c, CURLINFO_ACTIVESOCKET, &s) != CURLE_OK)
      s = CURL_SOCKET_BAD;
#endif
    if (s == CURL_SOCKET_BAD) { /* (a libcurl before 7.45) */
      long ls = -1;
      if (f_easy_getinfo(c, CURLINFO_LASTSOCKET, &ls) == CURLE_OK && ls >= 0)
        s = (curl_socket_t)ls;
    }
  }
  if (rc != CURLE_OK || s == CURL_SOCKET_BAD) {
    fprintf(stderr, "[net] ws connect failed: curl %d (%s)\n", (int)rc, eb[0] ? eb : "no message");
    f_easy_cleanup(c);
    free(w);
    return NULL;
  }
  w->c = c;
  w->s = s;
  return w;
}
int net_ws_send(NetWs *w, const void *buf, size_t n, int timeoutMs) {
  size_t off = 0;
  unsigned long long end = ms_now() + (unsigned long long)(timeoutMs > 0 ? timeoutMs : 0);
  while (off < n) {
    size_t sent = 0;
    CURLcode rc = f_easy_send(w->c, (const char *)buf + off, n - off, &sent);
    if (rc == CURLE_OK) {
      off += sent;
      continue;
    }
    if (rc != CURLE_AGAIN)
      return -1;
    unsigned long long now = ms_now();
    if (now >= end || ws_wait(w->s, 1, (int)(end - now)) < 0)
      return -1;
  }
  return 0;
}
int net_ws_recv(NetWs *w, void *buf, size_t cap, int timeoutMs) {
  unsigned long long end = ms_now() + (unsigned long long)(timeoutMs > 0 ? timeoutMs : 0);
  for (;;) {
    size_t got = 0;
    CURLcode rc = f_easy_recv(w->c, buf, cap, &got);
    if (rc == CURLE_OK)
      return got ? (int)got : -1; /* (nothing and no error: the peer closed) */
    if (rc != CURLE_AGAIN)
      return -1;
    unsigned long long now = ms_now();
    if (now >= end)
      return 0;
    int r = ws_wait(w->s, 0, (int)(end - now));
    if (r < 0)
      return -1;
    if (r == 0)
      return 0;
  }
}
void net_ws_close(NetWs *w) {
  if (!w)
    return;
  f_easy_cleanup(w->c);
  free(w);
}

/* ---- a raw connection (Usenet's NNTP): libcurl connects, with TLS when asked, then only carries bytes ---- */
struct NetSock {
  CURL *c;
  curl_socket_t fd;
};
static int sock_wait(curl_socket_t fd, int out, int ms) { /* 1 ready, 0 timed out or failed */
#ifdef _WIN32
  fd_set set;
  FD_ZERO(&set);
  FD_SET(fd, &set);
  struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
  return select((int)fd + 1, out ? NULL : &set, out ? &set : NULL, NULL, &tv) > 0;
#else
  struct pollfd p = { fd, (short)(out ? POLLOUT : POLLIN), 0 };
  int r;
  do
    r = poll(&p, 1, ms);
  while (r < 0 && errno == EINTR);
  return r > 0;
#endif
}
NetSock *net_sock_open(const char *host, int port, int tls, int timeoutMs, char *why, size_t whyCap) {
  snprintf(why, whyCap, "%s", "");
  if (!__atomic_load_n(&curlReady, __ATOMIC_ACQUIRE) || !f_easy_send || !f_easy_recv) {
    snprintf(why, whyCap, "%s", "this libcurl cannot carry other protocols");
    return NULL;
  }
  if (!host[0] || strpbrk(host, "/@?#: \t\r\n") || port <= 0 || port > 65535) {
    snprintf(why, whyCap, "%s", "not a server address");
    return NULL;
  }
  CURL *c = f_easy_init();
  if (!c) {
    snprintf(why, whyCap, "%s", "no memory");
    return NULL;
  }
  char url[320], eb[CURL_ERROR_SIZE];
  snprintf(url, sizeof url, "%s://%s:%d/", tls ? "https" : "http", host, port);
  eb[0] = 0;
  http_only(c);
  f_easy_setopt(c, CURLOPT_URL, url);
  f_easy_setopt(c, CURLOPT_CONNECT_ONLY, 1L);
  f_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  f_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, (long)timeoutMs);
  f_easy_setopt(c, CURLOPT_TCP_KEEPALIVE, 1L);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, eb);
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
  f_easy_setopt(c, CURLOPT_SSL_ENABLE_ALPN, 0L); /* (no HTTP is spoken: nothing to offer) */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
  if (caPath[0])
    f_easy_setopt(c, CURLOPT_CAINFO, caPath);
  CURLcode rc = f_easy_perform(c);
  f_easy_setopt(c, CURLOPT_ERRORBUFFER, (char *)NULL);
  curl_socket_t fd = CURL_SOCKET_BAD;
  if (rc == CURLE_OK && f_easy_getinfo(c, CURLINFO_ACTIVESOCKET, &fd) != CURLE_OK) {
    long last = -1; /* (a TV's libcurl older than 7.45) */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
    fd = f_easy_getinfo(c, CURLINFO_LASTSOCKET, &last) == CURLE_OK && last >= 0 ? (curl_socket_t)last : CURL_SOCKET_BAD;
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
  }
  if (rc != CURLE_OK || fd == CURL_SOCKET_BAD) {
    snprintf(why, whyCap, "%s (curl %d)", eb[0] ? eb : "no connection", (int)rc);
    f_easy_cleanup(c);
    return NULL;
  }
  NetSock *s = calloc(1, sizeof *s);
  if (!s) {
    f_easy_cleanup(c);
    snprintf(why, whyCap, "%s", "no memory");
    return NULL;
  }
  s->c = c;
  s->fd = fd;
  return s;
}
int net_sock_send(NetSock *s, const void *p, size_t n, int timeoutMs) {
  const char *b = p;
  unsigned long long until = ms_now() + (unsigned long long)timeoutMs;
  while (n) {
    size_t sent = 0;
    CURLcode rc = f_easy_send(s->c, b, n, &sent);
    if (rc == CURLE_OK) {
      b += sent;
      n -= sent;
      continue;
    }
    unsigned long long now = ms_now();
    if (rc != CURLE_AGAIN || now >= until || !sock_wait(s->fd, 1, (int)(until - now)))
      return 0;
  }
  return 1;
}
long net_sock_recv(NetSock *s, void *p, size_t cap, int timeoutMs) {
  unsigned long long until = ms_now() + (unsigned long long)timeoutMs;
  for (;;) {
    size_t got = 0;
    CURLcode rc = f_easy_recv(s->c, p, cap, &got);
    if (rc == CURLE_OK)
      return (long)got;
    unsigned long long now = ms_now();
    if (rc != CURLE_AGAIN)
      return -1;
    if (now >= until)
      return -2;
    if (!sock_wait(s->fd, 0, (int)(until - now)))
      return ms_now() + 50 < until ? -1 : -2; /* (back before its time: the wait itself failed) */
  }
}
void net_sock_close(NetSock *s) {
  if (!s)
    return;
  f_easy_cleanup(s->c);
  free(s);
}
