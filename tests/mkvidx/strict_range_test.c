/* #81: net_range_get in strict mode (net_range_strict) against tests/mkvidx/range_server.py, which answers each mode
   the way a bad server might. Only an exact 206 for the part asked (or its start to the file's end, with the size
   given) may come back as NR_OK. Run by tests/mkvidx/run.sh when python3 and libcurl are there. */
#include "core/net.h"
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
  return 1024;
}
void plat_thread_background(int level) {
  (void)level;
}
const char *update_current(void) {
  return "0";
}
static int fails;
static void one(int port, const char *mode, long long start, long len, int strict, int wantOk) {
  char url[160];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/%s", port, mode);
  NetRange *r = net_range_new();
  net_range_strict(r, strict);
  unsigned char *b = NULL;
  long got = 0;
  long long total;
  int st;
  int e = net_range_get(r, url, start, len, &b, &got, &total, &st, 4000);
  int ok = (e == NR_OK) == wantOk;
  if (ok && e == NR_OK) /* the bytes are the file's (byte k is k % 251) */
    for (long k = 0; k < got; k++)
      if (b[k] != (unsigned char)((start + k) % 251)) {
        ok = 0;
        break;
      }
  printf("  %-6s %-14s %lld+%ld: %s (HTTP %d, %ld bytes) %s\n", strict ? "strict" : "lax", mode, start, len,
         e == NR_OK ? "ok" : "refused", st, got, ok ? "as expected" : "WRONG");
  if (!ok)
    fails++;
  free(b);
  net_range_free(r);
}
/* a link that sends the reader on: n reads of 1000 bytes, `bad` of them failing, the link asked `asks` times. follow
   -1: as made */
static void link_reads(int port, const char *what, int each, const char *id, int follow, int n, int bad, int asks) {
  char url[160], cnt[160];
  snprintf(url, sizeof url, "http://127.0.0.1:%d/go/%d/%s", port, each, id);
  snprintf(cnt, sizeof cnt, "http://127.0.0.1:%d/count/%d/%s", port, each, id);
  NetRange *r = net_range_new();
  if (follow >= 0)
    net_range_follow(r, follow);
  int failed = 0, wrong = 0, st;
  unsigned char *b;
  long got;
  long long total = -1;
  for (int i = 0; i < n; i++) {
    long long at = 3000 + i * 5000;
    if (net_range_get(r, url, at, 1000, &b, &got, &total, &st, 4000) != NR_OK) {
      failed++;
      continue;
    }
    wrong += got != 1000 || total != 100000;
    for (long k = 0; k < got; k++)
      wrong += b[k] != (unsigned char)((at + k) % 251);
    free(b);
  }
  net_range_free(r);
  r = net_range_new();
  net_range_get(r, cnt, 0, 1, &b, &got, &total, &st, 4000);
  free(b);
  net_range_free(r);
  int ok = failed == bad && !wrong && total - 1 == asks;
  printf("  link   %-34s %d reads, %d failed, asked %lld times: %s\n", what, n, failed, total - 1,
         ok ? "as expected" : "WRONG");
  fails += !ok;
}
int main(int argc, char **argv) {
  int port = argc > 1 ? atoi(argv[1]) : 8081;
  long long size = 100000;
  one(port, "good", 4096, 1024, 1, 1); /* exact */
  one(port, "good", size - 500, 1024, 1, 1); /* to the file's end, the size given */
  one(port, "star", 4096, 1024, 1, 1); /* exact, size "*" */
  one(port, "star", size - 500, 1024, 1, 0); /* short, size unknown: can't tell it is the end */
  one(port, "nocr", 4096, 1024, 1, 0); /* 206 without Content-Range */
  one(port, "two", 4096, 1024, 1, 0); /* two Content-Range lines */
  one(port, "junk", 4096, 1024, 1, 0); /* "bytes 4096-5119/100000xyz" */
  one(port, "badtotal", 4096, 1024, 1, 0); /* total at or below the end */
  one(port, "longjunk", 4096, 1024, 1, 0); /* junk past what the header parser copies */
  one(port, "other", 4096, 1024, 1, 0); /* another part */
  one(port, "trailer", 4096, 1024, 1, 0); /* Content-Range only in a trailer */
  one(port, "short", 4096, 1024, 1, 0); /* the body cut short */
  one(port, "long", 4096, 1024, 1, 0); /* more body than the range says */
  one(port, "whole", 4096, 1024, 1, 0); /* a 200 with the whole file */
  one(port, "junk", 4096, 1024, 0, 1); /* lax reads keep taking what came, as before */
  one(port, "short", 4096, 1024, 0, 1);
  link_reads(port, "asked once", 99, "1g", -1, 6, 0, 1);
  link_reads(port, "the address expires", 2, "2g", -1, 6, 0, 3); /* the link again, within the same read */
  link_reads(port, "the address moves on", 2, "3m", -1, 6, 0, 3);
  link_reads(port, "the address serves another file", 2, "4s", -1, 6, 0, 3);
  link_reads(port, "the server is busy", 2, "5b", -1, 6, 2, 2); /* said to the caller, whose next try asks the link */
  link_reads(port, "the address serves once", 1, "7g", -1, 6, 0, 6); /* no more tries of an address that is refused */
  link_reads(port, "followed at every read", 99, "6g", 1, 6, 0, 6);
  printf(fails ? "strict range: %d FAILED\n" : "strict range: all as expected\n", fails);
  return fails != 0;
}
