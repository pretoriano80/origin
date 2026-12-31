/* pickone_test.c : a title of My List at random (core/pickone.h) */
#include "core/pickone.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(x)                             \
  do {                                       \
    checks++;                                \
    if (!(x)) {                              \
      printf("FAIL %d: %s\n", __LINE__, #x); \
      fails++;                               \
    }                                        \
  } while (0)

int main(void) {
  unsigned key[100], r = 1;
  for (int i = 0; i < 100; i++)
    key[i] = 1000u + (unsigned)i * 7;
  Picks none = { 0 }, one = { 0 }, two = { 0 };
  CHECK(pick_one(&none, key, 0, 5) == -1);
  for (int i = 0; i < 5; i++)
    CHECK(pick_one(&one, key, 1, (unsigned)i) == 0); /* the only one, however often */
  int a = pick_one(&two, key, 2, 9);
  for (int i = 0; i < 6; i++) { /* of two, the other one each time */
    int b = pick_one(&two, key, 2, 9);
    CHECK(b == !a);
    a = b;
  }
  for (int n = 3; n <= 100; n += 13) { /* never one of the last half (24 at most), and every one comes some time */
    Picks p = { 0 };
    int seen[100] = { 0 }, when[100], all = 0;
    for (int i = 0; i < 100; i++)
      when[i] = -1000;
    for (int t = 0; t < 4000; t++) {
      r = r * 1103515245u + 12345u;
      int i = pick_one(&p, key, n, r >> 8), gap = n / 2 < PICKS_KEPT ? n / 2 : PICKS_KEPT;
      CHECK(i >= 0 && i < n && t - when[i] > gap);
      if (i < 0)
        break;
      when[i] = t;
      seen[i] = 1;
    }
    for (int i = 0; i < n; i++)
      all += seen[i];
    CHECK(all == n);
  }
  Picks p = { 0 }; /* titles come and go between two picks */
  for (int t = 0; t < 40; t++)
    pick_one(&p, key, 60, (unsigned)t * 31);
  CHECK(pick_one(&p, key + 90, 3, 1) >= 0 && pick_one(&p, key, 3, 4) >= 0);
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
