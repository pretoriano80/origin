/* json_print_fast against cJSON_PrintUnformatted: the same bytes for every kind of value, and for random trees */
#include "core/jsonfast.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int bad;
static void same(const cJSON *v, const char *what) {
  char *a = cJSON_PrintUnformatted(v), *b = json_print_fast(v, 0);
  if (!a != !b || (a && strcmp(a, b))) {
    printf("FAIL %s: %.200s | %.200s\n", what, a ? a : "-", b ? b : "-");
    bad = 1;
  }
  cJSON_free(a);
  cJSON_free(b);
}
static unsigned seed = 7;
static unsigned rnd(unsigned n) {
  seed = seed * 1103515245u + 12345u;
  return (seed >> 8) % n;
}
static cJSON *tree(int deep) {
  char s[40];
  switch (rnd(deep > 5 ? 6 : 8)) {
  case 0:
    return cJSON_CreateNull();
  case 1:
    return cJSON_CreateBool((int)rnd(2));
  case 2:
    return cJSON_CreateNumber((double)rnd(1000000) * 1789000.0);
  case 3:
    return cJSON_CreateNumber(((double)rnd(1000000) - 500000) / (1 + rnd(900)));
  case 4:
  case 5: {
    unsigned n = rnd(sizeof s - 1);
    for (unsigned i = 0; i < n; i++)
      s[i] = (char)(1 + rnd(255));
    s[n] = 0;
    return cJSON_CreateString(s);
  }
  default: {
    int obj = (int)rnd(2);
    cJSON *o = obj ? cJSON_CreateObject() : cJSON_CreateArray();
    for (unsigned i = rnd(7); i > 0; i--) {
      snprintf(s, sizeof s, "k\"%u\n", rnd(100));
      if (obj)
        cJSON_AddItemToObject(o, s, tree(deep + 1));
      else
        cJSON_AddItemToArray(o, tree(deep + 1));
    }
    return o;
  }
  }
}
static double ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}
int main(int argc, char **argv) {
  static const double N[] = { 0,
                              -0.0,
                              1,
                              -1,
                              0.5,
                              -0.1,
                              1e14,
                              999999999999999.0,
                              1e15,
                              -1e15,
                              1e16,
                              1e300,
                              1783900000000.0,
                              -1783900000000.0,
                              1783900000000.25,
                              INT_MAX,
                              INT_MIN,
                              2147483648.0,
                              -2147483649.0,
                              DBL_MAX,
                              DBL_MIN,
                              1.0 / 3,
                              NAN,
                              INFINITY,
                              -INFINITY };
  for (size_t i = 0; i < sizeof N / sizeof *N; i++) {
    cJSON *v = cJSON_CreateNumber(N[i]);
    same(v, "a number");
    cJSON_Delete(v);
  }
  cJSON *o = cJSON_CreateObject(), *ref = cJSON_CreateObject(), *nul = cJSON_CreateString("x");
  cJSON_AddItemToObject(o, "raw", cJSON_CreateRaw("[1, 2]"));
  cJSON_AddItemToObjectCS(o, "a \\ \" key", cJSON_CreateString("\x01\x1f\x7f\b\f\n\r\t/\xc3\xa8"));
  cJSON_AddItemReferenceToObject(ref, "o", o);
  same(o, "an object");
  same(ref, "a reference");
  free(nul->valuestring);
  nul->valuestring = NULL;
  same(nul, "a string that is missing");
  nul->type = 0;
  same(nul, "a value of no kind");
  cJSON_Delete(nul);
  cJSON_Delete(ref);
  cJSON_Delete(o);
  for (int i = 0; i < 3000; i++) {
    cJSON *t = tree(0);
    same(t, "a random tree");
    cJSON_Delete(t);
  }
  /* run.sh <file>: how long each takes for it */
  FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
  if (f) {
    static char b[16 << 20];
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    fclose(f);
    cJSON *v = cJSON_Parse(b);
    double ta = 1e9, tb = 1e9;
    for (int i = 0; i < 20; i++) {
      double t0 = ms();
      cJSON_free(cJSON_PrintUnformatted(v));
      double t1 = ms();
      cJSON_free(json_print_fast(v, 0));
      double t2 = ms();
      ta = t1 - t0 < ta ? t1 - t0 : ta;
      tb = t2 - t1 < tb ? t2 - t1 : tb;
    }
    same(v, "the file");
    printf("%.1f ms with cJSON, %.1f ms here\n", ta, tb);
    cJSON_Delete(v);
  }
  if (!bad)
    printf("jsonfast: PASS\n");
  return bad;
}
