/* The folder of the settings: the first that takes a file, unless the settings are in a later one. */
#include "platform/webos/datadir.h"
#include <string.h>
#include <sys/stat.h>
static int bad;
#define T(name, got, want)                                  \
  do {                                                      \
    int g_ = (got);                                         \
    if (g_ != (want)) {                                     \
      printf("FAIL %s: got %d, want %d\n", name, g_, want); \
      bad++;                                                \
    }                                                       \
  } while (0)
static char d[4][1024]; /* the last one is RAM */
static int closed; /* a bit for each folder that takes no file */
static int usable(const char *p) {
  for (int i = 0; i < 4; i++)
    if (!strcmp(p, d[i]))
      return !(closed >> i & 1);
  return 0;
}
static void put(int i, const char *name, const char *text) {
  char p[1100];
  snprintf(p, sizeof p, "%s/%s", d[i], name);
  if (!text) {
    remove(p);
    return;
  }
  FILE *f = fopen(p, "wb");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  for (int i = 0; i < 4; i++) {
    snprintf(d[i], sizeof d[i], "%s/%d", argv[1], i);
    mkdir(d[i], 0755);
  }
  const char *kept = "{\"authKey\":\"x\"}";
  T("a new install", datadir_pick(d, 4, 1, usable), 0);
  closed = 1;
  T("a new install, the first closed", datadir_pick(d, 4, 1, usable), 1);
  put(1, "state.json", kept);
  closed = 0; /* the first one opens after an update */
  T("the settings are in the second", datadir_pick(d, 4, 1, usable), 1);
  put(0, "state.json", "");
  T("an empty file is no settings", datadir_pick(d, 4, 1, usable), 1);
  put(0, "state.json", "{}");
  T("nor is a bare {}", datadir_pick(d, 4, 1, usable), 1);
  put(0, "state.json", kept);
  T("the first has its own", datadir_pick(d, 4, 1, usable), 0);
  put(0, "state.json", NULL);
  put(0, "state.json.bak", kept);
  T("the first has the copy", datadir_pick(d, 4, 1, usable), 0);
  put(0, "state.json.bak", NULL);
  closed = 2;
  T("the second can be read, not written", datadir_pick(d, 4, 1, usable), 0);
  closed = 0;
  put(1, "state.json", NULL);
  put(3, "state.json", kept);
  T("what is in RAM is no reason", datadir_pick(d, 4, 1, usable), 0);
  closed = 7;
  T("only RAM is left", datadir_pick(d, 4, 1, usable), 3);
  closed = 15;
  T("nothing takes a file", datadir_pick(d, 4, 1, usable), -1);
  printf(bad ? "webos-datadir: %d FAILED\n" : "webos-datadir: ok\n", bad);
  return bad != 0;
}
