/* Every transfer in net.c speaks HTTP or HTTPS and follows redirects only to those: an address from an addon (or a
   redirect from one) naming file://, ftp:// and the like fails, however it is fetched. Against
   tests/netproto/server.py. Run by tests/netproto/run.sh. */
#include "../../src/core/net.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
/* what net.c takes from the rest of the app */
unsigned SDL_GetTicks(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (unsigned)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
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
const char *update_current(void) {
  return "0";
}
static int fails;
static void verdict(const char *what, int ok) {
  printf("  %-52s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok)
    fails++;
}
static int sink_calls;
static int sink(const unsigned char *p, size_t n, void *ud) {
  (void)p;
  (void)n;
  (void)ud;
  sink_calls++;
  return 1;
}
static void hdr_sink(const char *line, void *ud) {
  (void)line;
  (void)ud;
  sink_calls++;
}
/* a body fetched on a worker thread, as the app does it */
static int async_status = -2;
static long async_age;
static void on_async(int st, const unsigned char *b, size_t n, void *ud) {
  async_age = net_answer_age();
  (void)b;
  (void)n;
  (void)ud;
  async_status = st;
}
static int async_get(const char *url) {
  async_status = -2;
  net_get(url, on_async, NULL);
  for (int i = 0; i < 5000 && async_status == -2; i++) {
    net_pump();
    struct timespec ts = { 0, 2000000 };
    nanosleep(&ts, NULL);
  }
  return async_status;
}
/* what the answer's Cache-Control says, as the callback sees it */
static long age_of(int port, const char *path) {
  char u[160];
  snprintf(u, sizeof u, "http://127.0.0.1:%d%s", port, path);
  return async_get(u) == 200 ? async_age : -2;
}
/* a body fetched from the calling thread: 1 when it came whole as "ok" */
static int sync_ok(const char *url) {
  size_t len = 0;
  int st = 0;
  unsigned char *b = net_fetch_sync(url, &len, &st, 4000);
  int ok = b && st == 200 && len == 2 && !memcmp(b, "ok", 2);
  free(b);
  return ok;
}
/* how many connections the "LAN host" (port + 1) has taken */
static int hits(int port) {
  struct timespec pause = { 0, 50000000 }; /* (the server counts a moment after the connection) */
  nanosleep(&pause, NULL);
  char u[96];
  snprintf(u, sizeof u, "http://127.0.0.1:%d/hits", port);
  size_t len = 0;
  int st = 0;
  unsigned char *b = net_fetch_sync(u, &len, &st, 4000);
  int n = b ? atoi((const char *)b) : -1;
  free(b);
  return n;
}
static int sync_none(const char *url) {
  size_t len = 0;
  int st = -1;
  unsigned char *b = net_fetch_sync(url, &len, &st, 4000);
  int none = !b && st != 200;
  free(b);
  return none;
}
#if LIBCURL_VERSION_NUM >= 0x075500
static CURLoption rejectString;
#endif
static int rejectLegacyDirect, rejectLegacyRedirects, legacySets;

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
static CURLcode set_policy_option(CURL *c, CURLoption option, ...) {
  (void)c;
#if LIBCURL_VERSION_NUM >= 0x075500
  if (option == rejectString)
    return CURLE_UNKNOWN_OPTION;
#endif
  if (option == CURLOPT_PROTOCOLS || option == CURLOPT_REDIR_PROTOCOLS) {
    legacySets++;
    if ((option == CURLOPT_PROTOCOLS && rejectLegacyDirect) ||
        (option == CURLOPT_REDIR_PROTOCOLS && rejectLegacyRedirects))
      return CURLE_UNKNOWN_OPTION;
  }
  return CURLE_OK;
}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
static void check_policy_setup(void) {
  f_easy_setopt = set_policy_option;
#if LIBCURL_VERSION_NUM >= 0x075500
  verdict("two accepted string options are enough", http_only(NULL) && !legacySets);
  rejectString = CURLOPT_REDIR_PROTOCOLS_STR;
#endif
  verdict("fallback applies both legacy options", http_only(NULL) && legacySets == 2);
  rejectLegacyRedirects = 1;
  Req r = { 0 };
  struct curl_slist *headers = NULL;
  verdict("a rejected redirect option prevents request setup", !prepare(NULL, &r, &headers));
  rejectLegacyRedirects = 0;
  rejectLegacyDirect = 1;
  verdict("a rejected direct option prevents request setup", !prepare(NULL, &r, &headers));
  f_easy_setopt = NULL;
}
int main(int argc, char **argv) {
  check_policy_setup();
  int port = argc > 1 ? atoi(argv[1]) : 8082;
  char u[160];
  if (!net_init(NULL)) {
    printf("net_init failed\n");
    return 1;
  }
  snprintf(u, sizeof u, "http://127.0.0.1:%d/ok", port);
  verdict("http: an answer comes", sync_ok(u));
  snprintf(u, sizeof u, "http://127.0.0.1:%d/to-ok", port);
  verdict("http: a redirect to http is followed", sync_ok(u));
  verdict("Cache-Control: max-age reaches the callback",
          age_of(port, "/age/public,%20s-maxage=5,%20max-age=3600") == 3600);
  verdict("no-cache and no-store: 0", !age_of(port, "/age/no-cache") && !age_of(port, "/age/no-store,%20max-age=9"));
  verdict("no Cache-Control: -1, also after one that had it", age_of(port, "/ok") == -1);
  verdict("after a redirect the last answer counts",
          age_of(port, "/to-age") == 600 && age_of(port, "/age-to-ok") == -1);
  verdict("outside a callback: -1", net_answer_age() == -1);
  verdict("file:// is refused (sync)", sync_none("file:///etc/hosts"));
  snprintf(u, sizeof u, "ftp://127.0.0.1:%d/", port + 1);
  verdict("ftp:// is refused (sync)", sync_none(u) && hits(port) == 0);
  snprintf(u, sizeof u, "dict://127.0.0.1:%d/d:x", port + 1);
  verdict("dict:// is not spoken (sync)", sync_none(u) && hits(port) == 0);
  snprintf(u, sizeof u, "gopher://127.0.0.1:%d/_x", port + 1);
  verdict("gopher:// is not spoken (queue)", async_get(u) == 0 && hits(port) == 0);
  snprintf(u, sizeof u, "http://127.0.0.1:%d/to-file", port);
  verdict("a redirect to file:// is not followed (sync)", sync_none(u));
  snprintf(u, sizeof u, "http://127.0.0.1:%d/to-ftp", port);
  verdict("a redirect to ftp:// is not followed (sync)", sync_none(u) && hits(port) == 0);
  snprintf(u, sizeof u, "http://127.0.0.1:%d/ok", port);
  verdict("http: an answer comes (queue)", async_get(u) == 200);
  verdict("file:// is refused (queue)", async_get("file:///etc/hosts") == 0);
  snprintf(u, sizeof u, "http://127.0.0.1:%d/to-file", port);
  verdict("a redirect to file:// is not followed (queue)", async_get(u) == 0);
  sink_calls = 0;
  int rc = net_stream_sync("file:///etc/hosts", 4000, sink, NULL);
  verdict("file:// is refused (stream)", !rc && !sink_calls);
  rc = net_pipe_sync("file:///etc/hosts", NULL, 0, hdr_sink, sink, NULL, 5);
  verdict("file:// is refused (pipe)", !rc && !sink_calls);
  NetRange *r = net_range_new();
  unsigned char *b = NULL;
  long got = 0;
  long long total;
  int st;
  rc = net_range_get(r, "file:///etc/hosts", 0, 16, &b, &got, &total, &st, 4000);
  verdict("file:// is refused (range)", rc != NR_OK && !got);
  free(b);
  snprintf(u, sizeof u, "http://127.0.0.1:%d/link", port);
  b = NULL;
  rc = net_range_get(r, u, 0, 2, &b, &got, &total, &st, 4000);
  verdict("a redirect's cookie reaches the file (range)", rc == NR_OK && got == 2 && b && !memcmp(b, "ok", 2));
  free(b);
  net_range_free(r);
  verdict("a redirect's cookie reaches the file (pipe)", net_pipe_sync(u, NULL, 0, hdr_sink, sink, NULL, 5) == 200);
  printf(fails ? "netproto: %d FAILED\n" : "netproto: all passed\n", fails);
  return fails != 0;
}
