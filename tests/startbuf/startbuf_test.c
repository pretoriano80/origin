/* tests/startbuf: how long a film waits to be read ahead before it starts (core/startbuf.h) */
#include "core/startbuf.h"
#include <stdio.h>
static int fails;
#define CHECK(c, m) (printf("%s %s\n", (c) ? "ok  " : "FAIL", m), fails += !(c))
/* the second the wait ends when rate seconds of film come in each second, up to most (0: no limit) */
static double ends(double want, double rate, double most) {
  StartBuf b = { 0 };
  for (double t = 0; t < 1000; t += 0.02) {
    double a = t * rate;
    int full = most > 0 && a >= most;
    if (!startbuf_wait(&b, 100 + t, want, full ? most : a, full))
      return t;
  }
  return -1;
}
static int near_(double a, double b) {
  return a > b - 0.1 && a < b + 0.1;
}
int main(void) {
  StartBuf b = { 0 };
  CHECK(!startbuf_wait(&b, 100, 0, 0, 0), "off: no wait");
  CHECK(near_(ends(30, 3, 0), 10), "a fast line: until the seconds chosen are there");
  CHECK(near_(ends(30, 0.5, 0), 60), "a slow line: the same, later");
  CHECK(near_(ends(60, 4, 12), 3), "the memory full before that: it starts with what fits");
  CHECK(near_(ends(120, 0.2, 0), STARTBUF_MOST), "never longer than two minutes");
  CHECK(near_(ends(30, 0, 0), STARTBUF_STUCK), "nothing comes in: it starts all the same");
  b = (StartBuf){ 0 };
  double t = 0;
  for (; t < 100 && startbuf_wait(&b, 100 + t, 30, t < 5 ? t : 5, 0); t += 0.02) {}
  CHECK(near_(t, 15), "the line goes silent half way: ten seconds more, then it starts");
  b = (StartBuf){ 0 };
  for (t = 0; t < 100 && startbuf_wait(&b, 100 + t, 30, -1, 0); t += 0.02) {}
  CHECK(near_(t, STARTBUF_NONE), "nothing reads ahead: a short wait only");
  b = (StartBuf){ 0 };
  CHECK(startbuf_wait(&b, 100, 30, -1, 1), "not known yet is not full");
  b = (StartBuf){ 0 };
  CHECK(!startbuf_wait(&b, 100, 30, 400, 0), "already on the drive: at once");
  StartBuf k = { .stuck = 20 };
  startbuf_wait(&k, 100, 15, 0, 0);
  CHECK(startbuf_wait(&k, 115, 15, 0, 0) && !startbuf_wait(&k, 121, 15, 0, 0), "a longer patience of its own");
  CHECK(rebuf_want(0, 50, 80, 0) == 15 && rebuf_want(0.4, 50, 80, 1) == 30, "ran dry on a slow line: 15 s, then 30");
  CHECK(rebuf_want(0, 0, 80, 0) == 15, "the speed not known: the same");
  CHECK(rebuf_want(0, 200, 80, 3) == 5, "a short gap on a fast line: 5 s");
  CHECK(!rebuf_want(20, 50, 80, 0) && !rebuf_want(-1, 50, 80, 0) && !rebuf_want(0, 50, 0, 0),
        "enough ready, not read ahead, or no length: no hold");
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
