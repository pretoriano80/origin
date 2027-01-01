/* The state's writes: a pump behind a long queue of cache pictures still ends with the newest state.json (no older copy
   lands over it), the file is whole JSON, and no .tmp is left in the folder. */
#include "core/store.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* Refuse index growth only during the tiny-table test. */
static int failGrowth;
static void *test_calloc(size_t count, size_t size) {
  return failGrowth ? NULL : calloc(count, size);
}
#define calloc test_calloc
#include "../../src/core/store.c"
#include "../../src/core/storescope.c" /* (the acct/ side of the store, split from it) */
#undef calloc
static pthread_mutex_t workerMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t workerCv = PTHREAD_COND_INITIALIZER;
static int workerReleased;
void plat_thread_background(int nice) {
  (void)nice;
  pthread_mutex_lock(&workerMu);
  while (!workerReleased)
    pthread_cond_wait(&workerCv, &workerMu);
  pthread_mutex_unlock(&workerMu);
}
static int fails;
#define CHECK(c, what)                               \
  do {                                               \
    if (!(c)) {                                      \
      fails++;                                       \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
    }                                                \
  } while (0)
static int tmp_left(const char *dir) {
  int n = 0;
  DIR *d = opendir(dir);
  struct dirent *e;
  while (d && (e = readdir(d)))
    if (strstr(e->d_name, ".tmp"))
      n++;
  if (d)
    closedir(d);
  return n;
}
static int state_has(const char *dir, const char *needle) {
  char p[1300];
  snprintf(p, sizeof p, "%s/state.json", dir);
  FILE *f = fopen(p, "rb");
  if (!f)
    return 0;
  char b[4096];
  size_t n = fread(b, 1, sizeof b - 1, f);
  fclose(f);
  b[n] = 0;
  return b[0] == '{' && n && b[n - 1] == '}' && strstr(b, needle) != NULL;
}
static volatile int writing;
static void *slow_writer(void *a) { /* the writer in the middle of a long write */
  pthread_mutex_lock(&stateMu);
  writing = 1;
  SDL_Delay(600);
  pthread_mutex_unlock(&stateMu);
  return a;
}
int main(int argc, char **argv) {
  const char *base = argc > 1 ? argv[1] : "/tmp";
  char d[1200];
  snprintf(d, sizeof d, "%s/sw", base);
  mkdir(d, 0755);
  store_init(d);
  cixCap = 2;
  cix = calloc(cixCap, sizeof *cix);
  failGrowth = 1;
  cix_put(1, 1, 10);
  cix_put(2, 2, 20);
  cix_del(1, 1);
  cix_put(3, 3, 30);
  CHECK(cix_get(3, 3) == 30 && cixN == 2, "reuses a deleted slot without an empty slot");
  cix_put(4, 4, 40);
  CHECK(!cix_get(4, 4) && cixIncomplete && cix_get(2, 2) == 20, "failed growth leaves a usable partial index");
  failGrowth = 0;
  unsigned char *pic = calloc(1, 96 * 1024);
  for (int i = 0; i < 150; i++) {
    char k[40];
    snprintf(k, sizeof k, "picture-%d", i);
    cache_write(k, pic, 96 * 1024);
  }
  /* a copy the writer has not got to is read from the memory it waits in, its newest version, and stays known */
  __atomic_store_n(&cixReady, 1, __ATOMIC_RELEASE);
  __atomic_store_n(&cixIncomplete, 0, __ATOMIC_RELEASE);
  cache_write("waiting", (const unsigned char *)"old", 3);
  cache_write("waiting", (const unsigned char *)"newer", 5);
  size_t wl = 0;
  unsigned char *wb = cache_read("waiting", 0, &wl);
  CHECK(wb && wl == 5 && !strcmp((char *)wb, "newer"), "a copy waiting to be written is read");
  free(wb);
  CHECK(cache_known("waiting", 0), "and is not forgotten");
  __atomic_store_n(&cixReady, 0, __ATOMIC_RELEASE);
  store_set("marker", "v1");
  SDL_Delay(1600);
  store_pump();
  CHECK(!state_has(d, "\"marker\":\"v1\""), "the worker has not saved the queued snapshot");
  CHECK(store_flush() && state_has(d, "\"marker\":\"v1\""), "flush persists a queued save before returning");

  unsigned long long there = store_save_begin();
  pthread_t slow;
  pthread_create(&slow, NULL, slow_writer, NULL);
  while (!writing)
    SDL_Delay(1);
  Uint32 asked = SDL_GetTicks();
  CHECK(store_save_state(there) == 1 && store_save_begin() == there && !store_save_state(there + 1),
        "what is saved is known during a write");
  CHECK(SDL_GetTicks() - asked < 200, "and asking does not wait for the write");
  pthread_join(slow, NULL);

  char keyPath[1300];
  snprintf(keyPath, sizeof keyPath, "%s/test.key", d);
  CHECK(store_write_atomic(keyPath, "old", 3), "write initial key");
  CHECK(store_write_atomic(keyPath, "new", 3), "replace key");
  FILE *key = fopen(keyPath, "rb");
  char bytes[4] = { 0 };
  CHECK(key && fread(bytes, 1, 3, key) == 3 && !strcmp(bytes, "new"), "replacement persisted");
  if (key)
    fclose(key);
  CHECK(!store_write_atomic(d, "bad", 3), "cannot replace a directory");

  store_set("marker", "v2");
  SDL_Delay(1600);
  store_pump();
  store_set("marker", "v3");
  CHECK(store_flush() && state_has(d, "\"marker\":\"v3\""), "flush persists the latest state");

  /* A cache-room job is queued after the old state and cache jobs, so its completion proves they drained. */
  int cleared = cache_room_start(LONG_MAX);
  CHECK(!cleared, "the completion marker was queued behind the writer jobs");
  pthread_mutex_lock(&workerMu);
  workerReleased = 1;
  pthread_cond_signal(&workerCv);
  pthread_mutex_unlock(&workerMu);
  for (int i = 0; i < 300 && !cleared; i++) {
    SDL_Delay(20);
    cleared = cache_room_done();
  }
  CHECK(cleared, "the older queued snapshot has drained");
  CHECK(state_has(d, "\"marker\":\"v3\""), "the older snapshot did not overwrite the flush");
  CHECK(tmp_left(d) == 0, "no .tmp is left behind");
  store_init(d);
  CHECK(!strcmp(store_get("marker", ""), "v3"), "a new start reads the newest state back");
  /* a film's place (kept every 10 s while it plays) waits up to a minute to be printed; another change or a flush takes
   * it sooner */
  cJSON *lz = store_branch("lazy", 0);
  CHECK(store_flush(), "flush before the lazy changes");
  cJSON_AddStringToObject(lz, "at", "p1");
  store_touch_lazy();
  Uint32 lazyAt = dirtyAt;
  SDL_Delay(1600);
  store_touch_lazy();
  CHECK(dirtyAt == lazyAt, "a second lazy change does not push the save back");
  store_pump();
  SDL_Delay(300);
  CHECK(dirty && !state_has(d, "\"p1\""), "a lazy change is not printed after the short wait");
  dirtyAt = SDL_GetTicks() - SAVE_LAZY_MS - 1;
  store_pump();
  for (int w = 0; w < 30 && !state_has(d, "\"p1\""); w++)
    SDL_Delay(100);
  CHECK(!dirty && state_has(d, "\"p1\""), "a lazy change is saved after a minute");
  cJSON_ReplaceItemInObjectCaseSensitive(lz, "at", cJSON_CreateString("p2"));
  store_touch_lazy();
  store_set("marker", "v5");
  SDL_Delay(1600);
  store_pump();
  for (int w = 0; w < 30 && !state_has(d, "\"p2\""); w++)
    SDL_Delay(100);
  CHECK(state_has(d, "\"p2\"") && state_has(d, "\"marker\":\"v5\""), "another change saves the lazy one with it");
  /* keys being pressed: the save waits, but not for ever, and not one wanted at once */
  store_set("marker", "v6");
  store_busy(1);
  dirtyAt = SDL_GetTicks() - SAVE_WAIT_MS - 1000;
  store_pump();
  CHECK(dirty, "a change waits while keys are pressed");
  dirtyAt = SDL_GetTicks() - SAVE_WAIT_MS - HOLD_MS - 1;
  store_pump();
  CHECK(!dirty, "and is saved after a few seconds all the same");
  store_set("marker", "v7");
  store_soon();
  store_pump();
  CHECK(!dirty, "one wanted at once does not wait");
  store_busy(0);
  store_set("marker", "soon"); /* (the next frame, not a second and a half later, and by the writer thread) */
  store_soon();
  store_pump();
  int came = 0;
  for (int i = 0; i < 100 && !(came = state_has(d, "\"marker\":\"soon\"")); i++)
    SDL_Delay(10);
  CHECK(came, "store_soon: saved without the wait");
  store_soon(); /* (nothing to save) */
  store_pump();
  cJSON_ReplaceItemInObjectCaseSensitive(lz, "at", cJSON_CreateString("p3"));
  store_touch_lazy();
  CHECK(store_flush() && state_has(d, "\"p3\""), "a flush saves a lazy change at once");
  /* a write that fails (a folder that takes no new file) is tried again, and the state is saved once the folder allows
   * it */
  if (geteuid() != 0) { /* (root writes in a folder whatever its mode) */
    store_set("marker", "v4");
    chmod(d, 0555);
    SDL_Delay(1600);
    store_pump(); /* the writer thread fails to write it */
    SDL_Delay(300);
    store_pump(); /* takes the failure: the state is to be saved again, after 3 s */
    chmod(d, 0755);
    SDL_Delay(3100);
    store_pump();
    for (int w = 0; w < 30 && !state_has(d, "\"marker\":\"v4\""); w++)
      SDL_Delay(100);
    CHECK(state_has(d, "\"marker\":\"v4\""), "a failed write is made again, and the last state reaches the disk");
    CHECK(tmp_left(d) == 0, "no .tmp is left behind by the failed writes");
  }
  /* an index that missed an insertion is built again from the disk, and trusted again when the scan missed nothing */
  limit_set(CACHE_LIMIT_FIXED, 64); /* (the test never set a cap: the scan would empty the folder) */
  cache_write("rescan-me", pic, 1024);
  for (int w = 0; w < 50; w++)
    SDL_Delay(20);
  __atomic_store_n(&cixIncomplete, 1, __ATOMIC_RELEASE);
  cixRescanning = 1;
  cix_rescan(NULL);
  unsigned long long h1;
  unsigned h2;
  cache_hash("rescan-me", &h1, &h2);
  CHECK(!cixIncomplete && !cixRescanning && cix_get(h1, h2) > 0, "a rescan puts the files back and clears the flag");
  /* a read with the index ready: the copy's age is the index's (no stat), its access time is set by the writer */
  __atomic_store_n(&cixReady, 1, __ATOMIC_RELEASE);
  char rp[1200];
  cache_path("rescan-me", rp, sizeof rp);
  struct timespec old[2] = { { 1000, 0 }, { 0, UTIME_OMIT } };
  utimensat(AT_FDCWD, rp, old, 0);
  size_t rl = 0;
  unsigned char *rb = cache_read("rescan-me", 0, &rl);
  CHECK(rb && rl == 1024, "an indexed copy is read");
  free(rb);
  struct stat rs;
  int touched = 0;
  for (int w = 0; w < 50 && !touched; w++) {
    SDL_Delay(20);
    touched = !stat(rp, &rs) && rs.st_atime > 1000;
  }
  CHECK(touched && !cwTouches, "the read copy's access time is set by the writer thread");
  cix_del(h1, h2);
  cix_put(h1, h2, (long)time(NULL) - 100);
  CHECK(!cache_read("rescan-me", 50, &rl), "the index's age decides, not the file's");
  remove(rp);
  CHECK(!cache_read("rescan-me", 0, &rl) && !cix_get(h1, h2), "a copy gone from the disk leaves the index");
  free(pic);
  printf(fails ? "FAILED\n" : "ALL PASSED\n");
  return fails != 0;
}
