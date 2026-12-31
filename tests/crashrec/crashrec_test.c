/* Android's own crash record, made here as debuggerd writes it (tombstone.proto): the lines it gives for the log, and
   the same record cut at every byte and damaged at random. */
#include "platform/android/crashrec.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static int fails;
#define OK(c, ...)                                                                                   \
  ((c) ? 0                                                                                           \
       : (fails++, fprintf(stderr, "FAIL %s:%d ", __FILE__, __LINE__), fprintf(stderr, __VA_ARGS__), \
          fputc('\n', stderr)))

typedef struct {
  unsigned char b[8192];
  size_t n;
} Buf;
static void vint(Buf *o, uint64_t v) {
  do {
    o->b[o->n++] = (unsigned char)((v & 127) | (v > 127 ? 128 : 0));
    v >>= 7;
  } while (v);
}
static void num(Buf *o, int f, uint64_t v) {
  vint(o, (uint64_t)f << 3);
  vint(o, v);
}
static void bytes(Buf *o, int f, const void *p, size_t n) {
  vint(o, (uint64_t)f << 3 | 2);
  vint(o, n);
  memcpy(o->b + o->n, p, n);
  o->n += n;
}
static void str(Buf *o, int f, const char *s) {
  bytes(o, f, s, strlen(s));
}
static void frame(Buf *th, uint64_t pc, const char *fn, uint64_t off, const char *file) {
  Buf m = { .n = 0 };
  num(&m, 1, pc);
  num(&m, 2, 0x7a00000000 + pc);
  if (fn)
    str(&m, 4, fn);
  num(&m, 5, off);
  str(&m, 6, file);
  bytes(th, 4, m.b, m.n);
}
static void thread(Buf *o, int id, const char *name, int frames) {
  Buf t = { .n = 0 }, e = { .n = 0 }, r = { .n = 0 };
  num(&t, 1, (uint64_t)id);
  str(&t, 2, name);
  str(&r, 1, "x0");
  num(&r, 2, ~0ull);
  bytes(&t, 3, r.b, r.n);
  frame(&t, 0x51a3c, "abort", 164, "/apex/com.android.runtime/lib64/bionic/libc.so");
  frame(&t, 0x9f10, NULL, 0, "/data/app/~~abc==/tv.stremioorigin.app-x/lib/arm64/libmain.so");
  for (int i = 0; i < frames; i++)
    frame(&t, 16, "deep", 1, "/system/lib64/libart.so");
  num(&e, 1, (uint64_t)id);
  bytes(&e, 2, t.b, t.n);
  bytes(o, 16, e.b, e.n);
}
static void record(Buf *o) {
  Buf s = { .n = 0 }, c = { .n = 0 };
  num(o, 1, 1);
  str(o, 2, "TCL/fingerprint:12");
  num(o, 5, 4000);
  num(o, 6, 4321);
  num(&s, 1, 6);
  str(&s, 2, "SIGABRT");
  num(&s, 3, (uint64_t)-6);
  str(&s, 4, "SI_TKILL");
  bytes(o, 10, s.b, s.n);
  str(o, 14, "terminating due to uncaught exception\nof type std::bad_alloc");
  str(&c, 1, "null pointer dereference");
  bytes(o, 15, c.b, c.n);
  thread(o, 4000, "tv.origin", 0);
  thread(o, 4321, "SDLThread", 40);
  num(o, 20, 132);
}
static char *run(int anr, const void *d, size_t n, int *lines) {
  char *s = NULL;
  size_t sn = 0;
  FILE *f = open_memstream(&s, &sn);
  int l = anr ? crashrec_anr(d, n, f) : crashrec_native(d, n, f);
  fclose(f);
  if (lines)
    *lines = l;
  return s;
}
static int count(const char *s, char c) {
  int n = 0;
  for (; *s; s++)
    n += *s == c;
  return n;
}
int main(void) {
  Buf r = { .n = 0 };
  int n;
  record(&r);
  char *s = run(0, r.b, r.n, &n);
  OK(strstr(s, "signal 6 (SIGABRT), code -6 (SI_TKILL), thread \"SDLThread\", 132 s after the start\n"), "head: %s", s);
  OK(strstr(s, "abort message: terminating due to uncaught exception of type std::bad_alloc\n"), "abort: %s", s);
  OK(strstr(s, "cause: null pointer dereference\n"), "cause: %s", s);
  OK(strstr(s, "#00 libc.so+51a3c (abort+164)\n"), "frame 0: %s", s);
  OK(strstr(s, "#01 libmain.so+9f10\n") && !strstr(s, "/data/app"), "frame 1, without its folder: %s", s);
  OK(strstr(s, "#23 ") && !strstr(s, "#24 "), "24 frames at most: %s", s);
  OK(n == count(s, '\n') && n == 27, "lines %d of %d", n, count(s, '\n'));
  free(s);

  for (size_t k = 0; k <= r.n; k++) { /* cut anywhere: a buffer of just that size, so reading on is seen */
    unsigned char *c = malloc(k ? k : 1);
    memcpy(c, r.b, k);
    free(run(0, c, k, NULL));
    free(c);
  }
  srand(7);
  for (int k = 0; k < 60000; k++) {
    unsigned char *c = malloc(r.n);
    memcpy(c, r.b, r.n);
    for (int j = rand() % 6; j >= 0; j--)
      c[(size_t)rand() % r.n] = (unsigned char)rand();
    free(run(0, c, r.n, NULL));
    free(c);
  }
  s = run(0, "", 0, &n);
  OK(n == 0 && !*s, "nothing from nothing");
  free(s);

  static const char anr[] =
      "Subject: Input dispatching timed out\n\n----- pid 4000 at 2026-12-28 -----\nCmd line: tv\n\n"
      "\"Signal Catcher\" daemon prio=10 tid=2 Runnable\n  | group=\"system\"\n  native: #00 pc 1 x\n\n"
      "\"main\" prio=5 tid=1 Native\n  | group=\"main\" sCount=1\n"
      "  native: #00 pc 000000000009a5f4 libc.so (__ppoll+4)\n  at android.os.MessageQueue.nativePollOnce(Native method)\n"
      "  - waiting on <0x1> (a java.lang.Object)\n\n"
      "\"SDLThread\" prio=5 tid=30 Native\n  at org.libsdl.app.SDLActivity.nativeRunMain(Native method)\n\n"
      "----- end 4000 -----\n\"main\" prio=5 tid=1 of another app\n";
  s = run(1, anr, sizeof anr - 1, &n);
  OK(n == 6 && count(s, '\n') == 6, "%d lines: %s", n, s);
  OK(strstr(s, "not responding: \"main\" prio=5 tid=1 Native\n") && strstr(s, "nativePollOnce") &&
         strstr(s, "nativeRunMain"),
     "both threads: %s", s);
  OK(!strstr(s, "Catcher") && !strstr(s, "group=") && !strstr(s, "another"), "nothing else: %s", s);
  free(s);
  for (size_t k = 0; k < sizeof anr; k++) {
    char *c = malloc(k ? k : 1);
    memcpy(c, anr, k);
    free(run(1, c, k, NULL));
    free(c);
  }

  const char *tmp = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
  char path[600];
  snprintf(path, sizeof path, "%s/crashrec-test.bin", tmp);
  FILE *f = fopen(path, "wb");
  fwrite(r.b, 1, r.n, f);
  fclose(f);
  char *m = NULL;
  size_t mn = 0;
  f = open_memstream(&m, &mn);
  crashrec_log(path, 0, f);
  crashrec_log(path, 0, f); /* read once: the file is gone */
  fclose(f);
  OK(count(m, '\n') == 27, "from the file, once: %s", m);
  free(m);
  fprintf(stderr, fails ? "%d FAILED\n" : "crashrec: ok\n", fails);
  return fails != 0;
}
