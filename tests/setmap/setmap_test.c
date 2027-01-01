#include "screens/setmap.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define FAIL(...) (printf("FAIL " __VA_ARGS__), putchar('\n'), fails++)

static int places(const char *key) {
  int n = 0;
  for (int p = 0; p < PG_N; p++)
    for (int i = 0; i < setmap_page(p)->n; i++)
      n += setmap_page(p)->row[i].k && setmap_match(setmap_page(p)->row[i].k, key);
  return n;
}
int main(int argc, char **argv) {
  static char key[400][128];
  int n = 0;
  FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
  while (f && n < 400 && fgets(key[n], sizeof key[n], f)) {
    key[n][strcspn(key[n], "\n")] = 0;
    if (key[n][0])
      n++;
  }
  if (f)
    fclose(f);
  if (n < 130)
    FAIL("only %d settings were read from settings.c", n);
  for (int i = 0; i < n; i++) {
    int k = places(key[i]);
    if (k != 1)
      FAIL("%s has %d places", key[i], k);
  }
  for (int p = 0; p < PG_N; p++) {
    const MapPage *m = setmap_page(p);
    int head = 0, adv = 0;
    if (!m || !m->lb || !m->ic || !m->ds || !m->n) {
      FAIL("page %d is not filled in", p);
      continue;
    }
    if (m->up >= 0 && setmap_page(m->up)->sec != m->sec)
      FAIL("%s opens from another section", m->lb);
    for (int i = 0; i < m->n; i++) {
      const MapRow *r = &m->row[i];
      if (!r->k) {
        if (head || i == m->n - 1)
          FAIL("%s: a heading with nothing under it", m->lb);
        if (!r->lb && adv++)
          FAIL("%s: Advanced twice", m->lb);
        head = 1;
        continue;
      }
      head = 0;
      int used = 0;
      for (int j = 0; j < n; j++)
        used += setmap_match(r->k, key[j]);
      if (!used)
        FAIL("%s: no setting is %s", m->lb, r->k);
    }
  }
  if (!setmap_match("a|b_*", "b_x") || !setmap_match("a|b_*", "a") || setmap_match("a|b_*", "ab") ||
      setmap_match("a|b_*", "b") || setmap_match("ab", "a") || setmap_match("a", "ab"))
    FAIL("setmap_match");
  printf(fails ? "setmap: %d FAILED\n" : "setmap: ok, %d settings\n", fails ? fails : n);
  return fails != 0;
}
