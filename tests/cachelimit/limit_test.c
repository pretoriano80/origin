/* The persistent cache's limit (Settings > Performance): a share of the room there is, never under the free-space
   floor; Off reads and writes nothing and clears the folder; the state is saved either way. */
#include <sys/statvfs.h>
#include <stdio.h>
static unsigned long long testFree = 1000ULL << 20;
static int test_statvfs(const char *p, struct statvfs *s) {
  (void)p;
  s->f_frsize = 1;
  s->f_bavail = testFree;
  return 0;
}
#define statvfs(p, s) test_statvfs(p, s)
#include "../../src/core/store.c"
#include "../../src/core/storescope.c"
#undef statvfs
void plat_thread_background(int nice) {
  (void)nice;
}
static int fails;
#define CHECK(c)                                    \
  do {                                              \
    if (!(c)) {                                     \
      fails++;                                      \
      printf("FAIL line %d: %s\n", __LINE__, #c);   \
    }                                               \
  } while (0)
static int soon(int (*f)(void)) {
  for (int i = 0; i < 300; i++) {
    if (f())
      return 1;
    SDL_Delay(10);
  }
  return 0;
}
static int scanned(void) {
  return cache_kept_bytes() >= 0;
}
static int idle(void) {
  pthread_mutex_lock(&cwMu);
  int r = !cwHead && !cwPending;
  pthread_mutex_unlock(&cwMu);
  return r && cache_kept_bytes() > 0;
}
static int emptied(void) {
  return cache_kept_bytes() == 0;
}
int main(int argc, char **argv) {
  const long long MB = 1 << 20, room = 1000 * MB - FLOOR_BYTES;
  store_init(argv[argc - 1]);
  limit_set(CACHE_LIMIT_AUTO, 0);
  CHECK(cache_cap_bytes() == room / 10);
  CHECK(eff_cap_with_free(100 * MB, 1000 * MB) == (room + 100 * MB) / 10); /* what it holds counts as room */
  limit_set(CACHE_LIMIT_CUSTOM, 50);
  CHECK(cache_cap_bytes() == room / 2);
  limit_set(CACHE_LIMIT_CUSTOM, 47); /* not a choice: 30% */
  CHECK(cache_cap_bytes() == room * 30 / 100);
  limit_set(CACHE_LIMIT_FIXED, 80);
  CHECK(cache_cap_bytes() == 80 * MB);
  CHECK(eff_cap_with_free(0, FLOOR_BYTES - 1) == 0);
  testFree = 6ULL << 40; /* a share of a disk past 32 bits */
  limit_set(CACHE_LIMIT_CUSTOM, 20);
  CHECK(cache_cap_bytes() > (1LL << 40));
  testFree = 1000ULL << 20;

  cache_prune_start(CACHE_LIMIT_AUTO, 0);
  CHECK(soon(scanned));
  cache_write("a", (const unsigned char *)"hello", 5);
  CHECK(soon(idle));
  size_t n = 0;
  unsigned char *b = cache_read("a", 0, &n);
  CHECK(b && n == 5);
  free(b);
  cache_prune_configure(CACHE_LIMIT_OFF, 0);
  CHECK(!cache_persistent_enabled() && !cache_known("a", 0) && !cache_read("a", 0, &n));
  CHECK(soon(emptied));
  store_set("k", "v");
  CHECK(store_flush());
  cache_prune_configure(CACHE_LIMIT_AUTO, 0);
  CHECK(!cache_read("a", 0, &n)); /* cleared, not hidden */
  printf(fails ? "cachelimit: %d FAILED\n" : "cachelimit: ok\n", fails);
  return fails != 0;
}
