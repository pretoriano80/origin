/* core/partread.h: a large font inside the film, read over a connection that is slow, breaks or answers nonsense.
   Run by tests/partread/run.sh. */
#include "core/partread.h"
#include <stdio.h>

struct NetRange {
  int calls;
};
static unsigned char file[5 * PART_BYTES + 777];
static long largest; /* the largest piece asked for */
static int (*answer)(int call, long want, long *gives); /* how a call goes: its NR_ code and how much it brings */
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *httpStatus, int timeoutMs) {
  (void)url;
  (void)timeoutMs;
  *out = NULL;
  *got = 0;
  *total = sizeof file;
  *httpStatus = 206;
  if (len > largest)
    largest = len;
  long gives = len;
  int e = answer(r->calls++, len, &gives);
  if (gives > 0) {
    *out = malloc((size_t)gives);
    memcpy(*out, file + start, (size_t)gives);
    *got = gives;
  }
  return e;
}
static int fine(int call, long want, long *gives) {
  (void)call, (void)want, (void)gives;
  return NR_OK;
}
static int slow(int call, long want, long *gives) { /* time is up with a part of it here */
  (void)call;
  *gives = want / 3 + 1;
  return NR_TIMEOUT;
}
static int breaks(int call, long want, long *gives) { /* two answers in three bring nothing */
  (void)want;
  if (call % 3 == 2)
    return NR_OK;
  *gives = 0;
  return call % 3 ? NR_TIMEOUT : NR_NET;
}
static int gone(int call, long want, long *gives) {
  (void)call, (void)want;
  *gives = 0;
  return NR_NET;
}
static int busy(int call, long want, long *gives) { /* "one moment" (429, 503) before each part */
  (void)want;
  if (call % 3 == 2)
    return NR_OK;
  *gives = 0;
  return NR_BUSY;
}
static int refused(int call, long want, long *gives) {
  (void)call, (void)want;
  *gives = 0;
  return NR_HTTP;
}
static int silent(int call, long want, long *gives) { /* says all is well and brings nothing */
  (void)call, (void)want;
  *gives = 0;
  return NR_OK;
}
static int asked, stopAt;
static int go(void *ud, int missed) {
  (void)ud, (void)missed;
  return ++asked != stopAt;
}
static int fails;
static void check(const char *name, int (*how)(int, long, long *), int stop, int whole, int calls) {
  struct NetRange r = { 0 };
  long at = 100, len = (long)sizeof file - at;
  answer = how;
  asked = 0;
  stopAt = stop;
  unsigned char *b = part_read(&r, "http://test/film.mkv", at, len, go, NULL);
  int ok = whole ? b && !memcmp(b, file + at, (size_t)len) : !b;
  ok = ok && (calls < 0 || r.calls == calls);
  printf("  %-52s %s (%d reads)\n", name, ok ? "ok" : "FAIL", r.calls);
  fails += !ok;
  free(b);
}
int main(void) {
  for (size_t i = 0; i < sizeof file; i++)
    file[i] = (unsigned char)(i * 31 + i / 4096);
  printf("partread:\n");
  check("a good connection", fine, 0, 1, 6);
  check("a slow one: each part goes on from where it came", slow, 0, 1, -1);
  check("one that breaks and comes back", breaks, 0, 1, 18);
  check("one that does not come back", gone, 0, 0, PART_TRIES);
  check("one that asks to wait: it is asked again", busy, 0, 1, 18);
  check("a server that refuses is not asked again", refused, 0, 0, 1);
  check("empty answers end", silent, 0, 0, PART_TRIES);
  check("the track is closed after two parts", fine, 3, 0, 2);
  struct NetRange r = { 0 };
  if (part_read(&r, "x", 0, 0, go, NULL) || r.calls || largest > PART_BYTES)
    fails++, printf("  nothing to read, or a part too large: FAIL\n");
  printf(fails ? "partread: %d FAILED\n" : "partread: all passed\n", fails);
  return fails != 0;
}
