/* HTTP for the app: requests run on worker threads (libcurl), answers are handed back on the
   main thread from net_pump(), so screens never touch a lock. On the TV libcurl is the system
   one, opened at run time (it keeps the binary free of a hard dependency on one soname). */
#ifndef SB_NET_H
#define SB_NET_H
#include <stddef.h>

/* status: HTTP status (200..), 0 = network failure, -1 = cancelled. body is NUL-terminated for
   convenience (len excludes the NUL) and is freed after the callback returns. */
typedef void (*NetCb)(int status, const unsigned char *body, size_t len, void *ud);

/* caBundlePath may be NULL. 1 ready, 0 no libcurl (no network), -1 no workers */
int net_init(const char *caBundlePath);
unsigned net_get(const char *url, NetCb cb, void *ud);
/* asked for each address a request is made for: the one to use in its place (malloc'd), or NULL (addon_full) */
extern char *(*net_address)(const char *url);
/* Read cached data up to the default response limit off the drawing thread. Missing, empty or oversized files
   give 404 so the caller can refresh the cache. */
unsigned net_file(const char *path, NetCb cb, void *ud);
/* a file's size from one 1-byte range request (body = the byte count as text, status 0 when unknown); the body is never
 * read */
unsigned net_size(const char *url, NetCb cb, void *ud);
/* a link's final address: its redirects followed with a 1-byte request (a debrid link is made on its first request:
   asked ahead, the player then gets an address that answers at once); body = that address, status = its answer */
unsigned net_resolve(const char *url, NetCb cb, void *ud); /* (on the previews' lane) */
/* a GET on the previews' lane: workers of their own, so a card's preview never holds up a title page */
unsigned net_post_bg(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                     NetCb cb, void *ud); /* (a POST on the previews' lane) */
unsigned net_get_bg(const char *url, int timeoutMs, NetCb cb, void *ud);
unsigned net_get_bg_max(const char *url, int timeoutMs, size_t maxBody, NetCb cb,
                        void *ud); /* an answer over maxBody bytes fails */
/* the same, but an answer over maxBody bytes gives its first maxBody bytes, with its status (the rest is not read) */
unsigned net_get_bg_start(const char *url, int timeoutMs, size_t maxBody, NetCb cb, void *ud);
unsigned net_get_hdr(const char *url, const char *extraHeader, NetCb cb, void *ud); /* several: one per line */
/* the same, and a POST as net_post_hdr_t's, whose callback also gets the final answer's headers (lines ending in CRLF,
   valid until it returns; NULL when they were over 16 KB or there was no memory) */
typedef void (*NetCbEx)(int status, const unsigned char *body, size_t len, const char *headers, void *ud);
unsigned net_get_hdr_ex(const char *url, const char *extraHeader, NetCbEx cb, void *ud);
unsigned net_post_hdr_ex(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                         NetCbEx cb, void *ud);
unsigned net_post_json(const char *url, const char *json, NetCb cb, void *ud);
/* a POST with its own headers: one "Name: value" per line ("\n" between them); a User-Agent among them
   replaces the app's. contentType NULL or "" sends none of ours. net_post_hdr_t: a timeout other than 20 s */
unsigned net_post_hdr_t(const char *url, const char *body, const char *contentType, const char *headers, int timeoutMs,
                        NetCb cb, void *ud);
/* a POST / PUT of raw bytes (safe from any thread); headers: one "Name: value" per line, or NULL */
unsigned net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs,
                  NetCb cb, void *ud);
/* a GET allowed to take longer (or shorter) than the usual 20 s, e.g. stream addons that resolve debrid links */
unsigned net_get_timeout(const char *url, int timeoutMs, NetCb cb, void *ud);
void net_cancel(unsigned id);
void net_cancel_queued(unsigned id); /* only if it has not started: a running one finishes (its connection stays) */
void net_pump(void); /* delivers finished requests; call once per frame */
unsigned net_delivered(void); /* how many it has delivered: a resting loop draws when this moves */
/* inside a callback: the JSON body, already parsed on the network worker (else parsed now); the caller owns the tree */
struct cJSON *net_json(const unsigned char *body);
void net_json_free(struct cJSON *j); /* a parsed answer freed off the drawing thread */
/* inside a net_get callback: for how many seconds the answer's Cache-Control says it holds; 0: ask again each time
   (no-cache, no-store); -1: it does not say */
long net_answer_age(void);
int net_pending(void);
/* TMDB through an ISP block (net.c, "ISP blocks"; TMDB's hosts alone): 0 nothing seen, 1 this network's DNS answer for
   a TMDB host did not connect and a DNS-over-HTTPS answer is used, 2 a TMDB host does not answer at all for now
   (skipped for 5 minutes) */
int net_host_blocked(void);
/* 0 while requests get answered; else why the last ones all failed (2 or more in a row, none answered since, in the
   last 90 seconds): the name lookup, the connection, a timeout, or the secure handshake (often a wrong clock) */
enum { NET_WHY_NAME = 1, NET_WHY_CONNECT, NET_WHY_TIMEOUT, NET_WHY_SECURE };
int net_link_down(void);
void net_link_reset(void); /* a retry by hand starts the count again */
/* synchronous fetch for worker threads of other modules (images); returns malloc'd body or NULL */
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs);
/* a POST's own: the name cache it uses (in) and what it came to besides its body (out) */
typedef struct {
  void *cache; /* net_post_cache_new()'s, or NULL */
  int retryAfter; /* the answer's Retry-After in seconds (0: none, or a libcurl too old to say) */
  int complete; /* 1 when the transfer ended whole (an empty answer included), 0 when it was cut off or none came */
  int nameFailed; /* 1 when it failed at the name lookup (not found, or timed out: libcurl may then have waited for the
                     lookup past the timeout) */
} NetPost;
/* a POST the same way (worker threads only: it blocks), tried once; hdr: one header line (Content-Type...) or NULL.
   The body of a whole answer, any status; NULL when none came or it was cut short (*status: the final HTTP status that
   came, 0 for none). *unsent: 1 when it failed before anything was sent, so trying again cannot post it twice.
   *dnsGen: for net_dns_retry */
unsigned char *net_post_sync(const char *url, const char *hdr, const void *body, size_t blen, size_t *len, int *status,
                             int timeoutMs, int *unsent, int *dnsGen, NetPost *np);
/* a name cache of its own for a run of POSTs on one thread (Share logs): a name looked up once is reused until
   net_post_cache_free, and a DNS-over-HTTPS address pinned in it leaves with it. NULL when libcurl cannot */
void *net_post_cache_new(void);
void net_post_cache_free(void *cache);
/* 1 when libcurl's name lookups end with a request's timeout; 0: a lookup may outlast it (a system libcurl) */
int net_dns_async(void);
/* after a request to one of net.c's ISP-block hosts got no answer: 1 when trying again is worth it, because a new
   address for it (newer than the request had: net_post_sync's dnsGen) came over DNS-over-HTTPS (a lookup under way is
   waited for, waitMs at most) */
int net_dns_retry(const char *url, int waitMs, int gen);
/* 1 while one of those hosts is skipped after it kept failing (its requests fail at once for 5 minutes) */
int net_host_skipped(const char *url);
/* a request asked for by hand (Share logs): that host is tried again now, not after the 5 minutes */
void net_host_retry_now(const char *url);
void net_keep_this_thread(void); /* this worker's net_fetch_sync calls reuse their connections */
/* the same with one extra request header ("Authorization: Bearer ..."), NULL for none */
unsigned char *net_fetch_sync_hdr(const char *url, const char *extraHeader, size_t *len, int *status, int timeoutMs);

/* A GET read as it arrives, for worker threads (it blocks): sink gets each piece, and (p NULL, n 0) now and then
   while nothing comes; returning 0 stops the download. Returns the HTTP status of a finished download, 0 when it
   failed, -1 when the sink stopped it. */
typedef int (*NetSink)(const unsigned char *p, size_t n, void *ud);
int net_stream_sync(const char *url, int timeoutMs, NetSink sink, void *ud);

/* A GET (head: a HEAD) passed on as it arrives, with extra request headers (one "Name: value" per line): hs gets each
   header line of every hop (a status line starts a hop), sink the body as for net_stream_sync; it gives up after
   stallSec seconds without a byte. Worker threads only. The HTTP status, 0 when it failed, -1 when the sink stopped it
 */
typedef void (*NetHdrSink)(const char *line, void *ud);
int net_pipe_sync(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec);
/* The cookies of one stream (the stream proxy), in memory only: what its answers and their redirects set goes along
   with its later requests, by each cookie's own domain, path, Secure and date. headers: the addon's own request headers
   for url; a Cookie there goes with every request to url's host, whatever the answers set, and to no other. The caller
   has one reference and gives it back with net_jar_unref; any thread */
typedef struct NetJar NetJar;
NetJar *net_jar_new(const char *url, const char *headers);
NetJar *net_jar_ref(NetJar *j);
void net_jar_unref(NetJar *j);
/* net_pipe_sync with those cookies (jar NULL: none kept) */
int net_pipe_jar(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec,
                 NetJar *jar);

/* Ranged reads on one kept-alive connection (worker threads only: it blocks). net_range_get reads
   [start, start+len) into *out (malloc'd, *got bytes; a short read returns what came) and the file's
   total size (-1 unknown). Returns NR_OK or why it failed. */
enum { NR_OK = 0, NR_NORANGE, NR_HTTP, NR_BUSY, NR_TIMEOUT, NR_NET, NR_MOVED };
typedef struct NetRange NetRange;
NetRange *net_range_new(void);
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *httpStatus, int timeoutMs);
void net_range_free(NetRange *r);
/* Redirects are followed by default, and the next reads of the same link go straight to where it led until that address
   fails or serves another file. On: the link is followed at every read. Off (a link already resolved): a 3xx returns
   NR_MOVED, its Location in net_range_location. net_range_url: the address the last good read came from, redirects
   followed. net_range_why: the last failure in curl's words (hosts only). net_range_conns: connections opened over the
   handle's reads. net_range_info: once, the libcurl and receive buffer in use, to the log. */
void net_range_follow(NetRange *r, int on);
/* Strict (off by default): a read succeeds only as a 206 whose Content-Range starts where asked and ends where asked
   (or at the file's end), with every byte of it; anything else is NR_NORANGE. For a read whose bytes are trusted as an
   exact place in the file (mkvsubs' second SeekHead) */
void net_range_strict(NetRange *r, int on);
const char *net_range_url(NetRange *r);
const char *net_range_location(NetRange *r);
const char *net_range_why(NetRange *r);
long net_range_conns(NetRange *r);
void net_range_info(void);
/* A connection kept open for a WebSocket: libcurl makes it (TLS included) and the caller speaks over it, from ONE worker
   thread (every call blocks). net_ws_supported: libcurl is loaded and has curl_easy_send / curl_easy_recv. net_ws_open
   takes an http:// or https:// address (of the host; the Upgrade request is the caller's) and gives NULL when it could not
   connect. net_ws_send writes all n bytes: 0 ok, -1 failed or too slow. net_ws_recv: bytes read (1 up to cap), 0 when
   timeoutMs passed with nothing, -1 when the peer closed or the socket failed. */
typedef struct NetWs NetWs;
int net_ws_supported(void);
NetWs *net_ws_open(const char *url, int timeoutMs);
int net_ws_send(NetWs *w, const void *buf, size_t n, int timeoutMs);
int net_ws_recv(NetWs *w, void *buf, size_t cap, int timeoutMs);
void net_ws_close(NetWs *w);

/* A raw connection for a protocol other than HTTP (Usenet's NNTP, core/nntp.c): libcurl connects, with TLS when asked
   (the app's certificates, the host name checked), then only carries bytes. Worker threads only: it blocks. why: the
   reason when it fails. net_sock_recv: the bytes read (0: the server closed), -1 on an error, -2 after timeoutMs with
   nothing; net_sock_send: 1 when all of it went */
typedef struct NetSock NetSock;
NetSock *net_sock_open(const char *host, int port, int tls, int timeoutMs, char *why, size_t whyCap);
int net_sock_send(NetSock *s, const void *p, size_t n, int timeoutMs);
long net_sock_recv(NetSock *s, void *p, size_t cap, int timeoutMs);
void net_sock_close(NetSock *s);
#endif
