/* Exercise the reader's private range window with a deterministic file. */
#include "core/mkvsubs.c"
#include <assert.h>

static int requests, fail;
static long long last;
NetRange *net_range_new(void) {
  return NULL;
}
void net_range_free(NetRange *r) {
  (void)r;
}
void net_range_strict(NetRange *r, int on) {
  (void)r;
  (void)on;
}
void plat_thread_background(int level) {
  (void)level;
}
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *status, int timeout) {
  (void)r;
  (void)url;
  (void)timeout;
  requests++;
  last = start;
  *total = 2000000;
  *status = fail ? 0 : 206;
  *got = fail ? 0 : start + len > *total ? (long)(*total - start) : len; /* a file of 2000000 bytes */
  *out = fail ? NULL : malloc(len);
  for (long i = 0; i < *got; i++)
    (*out)[i] = (unsigned char)(start + i);
  return fail ? NR_TIMEOUT : NR_OK;
}
static void check_range(MkvSession *s, long start, long length, int count) {
  unsigned char *b;
  long n;
  int e = subtitle_range(s, start, length, &b, &n);
  assert(requests == count);
  if (fail)
    assert(e == NR_TIMEOUT && !b && !n);
  else {
    assert(!e && n == length);
    for (long i = 0; i < n; i++)
      assert(b[i] == (unsigned char)(start + i));
  }
  free(b);
}
int main(void) {
  MkvSession *s = calloc(1, sizeof *s);
  pthread_mutex_init(&s->mu, NULL);
  check_range(s, 100, 16, 1);
  check_range(s, 100, 1024, 2);
  assert(last == 116);
  check_range(s, 140, 50, 2);
  fail = 1;
  check_range(s, 1000, 500, 3);
  fail = 0;
  check_range(s, 1000, 500, 4);
  assert(last == 1124);
  check_range(s, 0, 600000, 5);
  assert(s->windowLen == 500);
  check_range(s, 1000, 500, 5);
  { /* a read that runs past the end of the file (a cut last Cluster) brings what is there, not an error */
    unsigned char *b;
    long n;
    int e = subtitle_range(s, 1999900, 300, &b, &n);
    assert(!e && n == 100 && b[0] == (unsigned char)1999900);
    free(b);
    /* and with those last bytes at hand, the size known, nothing is asked past the end (a server says 416 there) */
    s->info.size = 2000000;
    int before = requests;
    fail = 1;
    e = subtitle_range(s, 1999950, 300, &b, &n);
    assert(!e && n == 50 && requests == before && b[0] == (unsigned char)1999950);
    fail = 0;
    free(b);
  }
  { /* a film the app reads ahead itself: only the lines that are here are asked for */
    Point all[4] = { { .num = 1, .t = 5 }, { .num = 1, .t = 30 }, { .num = 1, .t = 80 }, { .num = 1, .t = 400 } };
    unsigned char st[4] = { 0 };
    int urgent;
    s->all = all;
    s->nall = 4;
    s->status = (void *)st;
    s->sel = -1;
    s->posAt = mono();
    s->buffered = -1;
    st[0] = 2;
    s->ready = 10;
    assert(pick(s, &urgent) == -1);
    s->ready = 40;
    assert(pick(s, &urgent) == 1);
    st[1] = 2;
    assert(pick(s, &urgent) == -1);
    s->ready = 300;
    assert(pick(s, &urgent) == 2 && urgent);
    s->ready = 0;
    assert(pick(s, &urgent) == -1);
    s->ready = -1; /* not such a film: as before */
    assert(pick(s, &urgent) == 2);
    s->all = NULL;
    s->status = NULL;
  }
  pthread_mutex_destroy(&s->mu);
  free(s->window);
  free(s);
  puts("subtitle range reuse passed");
}
