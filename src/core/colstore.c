#include "core/file_read.h"
#include "core/colstore.h"
#include "core/store.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a set replaced stays allocated until the next one: rows on screen may still point into it until they rebuild */
static ColSet cur, old;
static int loaded;
static unsigned gen;
unsigned colstore_gen(void) {
  return gen;
}
static void file_path(char *out, size_t cap) {
  snprintf(out, cap, "%s/collections.json", plat_data_dir());
}
const ColSet *colstore(void) {
  if (!loaded) {
    loaded = 1;
    char p[1200];
    file_path(p, sizeof p);
    char *t = file_read_all(p, COL_MAX_BYTES, NULL);
    if (t) {
      if (col_parse_text(t, &cur) < 0)
        memset(&cur, 0, sizeof cur);
      free(t);
    }
  }
  return &cur;
}
int colstore_import(const char *json) {
  if (!json || strlen(json) > COL_MAX_BYTES)
    return -1;
  ColSet s;
  int n = col_parse_text(json, &s);
  if (n <= 0) {
    col_free(&s);
    return -1;
  }
  char p[1200];
  file_path(p, sizeof p);
  if (!store_write_atomic(p, json, strlen(json))) { /* (whole on the disk before it takes the old one's place) */
    col_free(&s);
    return -1;
  }
  colstore();
  col_free(&old);
  old = cur;
  cur = s;
  gen++;
  return n;
}
void colstore_clear(void) {
  colstore();
  char p[1200];
  file_path(p, sizeof p);
  remove(p);
  col_free(&old);
  old = cur;
  memset(&cur, 0, sizeof cur);
  gen++;
}
