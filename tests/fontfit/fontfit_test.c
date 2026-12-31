/* core/fontfit.h on the fonts the app brings: the height libass sizes a line by, and nothing else of the file, changes.
   Run by tests/fontfit/run.sh with the assets folder. */
#include "core/fontfit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void check(const char *what, int ok) {
  printf("  %-60s %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}
static unsigned char *load(const char *dir, const char *name, long *n) {
  char p[1024];
  snprintf(p, sizeof p, "%s/fonts/%s", dir, name);
  FILE *f = fopen(p, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  *n = ftell(f);
  rewind(f);
  unsigned char *d = malloc((size_t)*n);
  if (fread(d, 1, (size_t)*n, f) != (size_t)*n)
    *n = 0;
  fclose(f);
  return d;
}
/* usWinAscent + usWinDescent in em, found without fontfit's own search */
static float height(const unsigned char *d) {
  int em = 0, h = 0;
  for (int i = 0; i < (d[4] << 8 | d[5]); i++) {
    const unsigned char *t = d + 12 + 16 * i, *x = d + ((long)t[8] << 24 | t[9] << 16 | t[10] << 8 | t[11]);
    if (!memcmp(t, "head", 4))
      em = x[18] << 8 | x[19];
    if (!memcmp(t, "OS/2", 4))
      h = (x[74] << 8 | x[75]) + (x[76] << 8 | x[77]);
  }
  return em ? (float)h / (float)em : 0;
}
int main(int argc, char **argv) {
  static const char *const F[] = { "OnestVariable.ttf", "NotoSansArabic.ttf" };
  printf("fontfit:\n");
  for (int i = 0; i < 2 && argc > 1; i++) {
    long n = 0;
    unsigned char *d = load(argv[1], F[i], &n), *o = n ? malloc((size_t)n) : NULL;
    if (!o) {
      check(F[i], 0);
      free(d);
      continue;
    }
    memcpy(o, d, (size_t)n);
    float was = height(d);
    int done = fontfit(d, n, 0.905f, 0.212f), diff = 0;
    for (long k = 0; k < n; k++)
      diff += d[k] != o[k];
    printf("  %s: %.3f em, now %.3f\n", F[i], was, height(d));
    check("... has the height asked for", done && height(d) > 1.115f && height(d) < 1.119f && was > 1.4f);
    check("... and four bytes at most are other ones", diff > 0 && diff <= 4);
    /* a file cut anywhere: nothing outside it is read or written (the sanitizers watch) */
    for (long cut = 0; cut < 600; cut += 7) {
      unsigned char *c = malloc((size_t)cut + 1);
      memcpy(c, o, (size_t)cut);
      fontfit(c, cut, 0.9f, 0.2f);
      free(c);
    }
    check("... a height of nothing is refused", !fontfit(d, n, 0, 0.2f) && !fontfit(d, n, 40, 0.2f));
    free(d);
    free(o);
  }
  unsigned char ttc[64] = "ttcf", junk[64];
  memset(junk, 0xff, sizeof junk);
  check("a collection and nonsense are left alone",
        !fontfit(ttc, sizeof ttc, 1, 0.2f) && !fontfit(junk, sizeof junk, 1, 0.2f));
  printf(fails ? "fontfit: %d FAILED\n" : "fontfit: all passed\n", fails);
  return fails != 0;
}
