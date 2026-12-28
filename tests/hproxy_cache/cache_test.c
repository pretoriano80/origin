#include <sys/socket.h>
#include "core/usb.h"
#include "core/hproxy.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <stdint.h>
#include <unistd.h>
#include <utime.h>

static char testMount[512];
static char testDriveId[96] = "drive-test";
static const char *testExpiry = "7";
int hproxy_cache_test_reader_enter(const char *data);
void hproxy_cache_test_reader_leave(const char *data);
int usb_drive(UsbDrive *out) {
  if (!testMount[0])
    return 0;
  memset(out, 0, sizeof *out);
  snprintf(out->mnt, sizeof out->mnt, "%s", testMount);
  snprintf(out->id, sizeof out->id, "%s", testDriveId);
  return 1;
}
void usb_cache_root(char *out, size_t cap, const char *mnt) {
  snprintf(out, cap, "%s/io.github.betterstremio.origin-cache", mnt ? mnt : "");
}
const char *store_get(const char *key, const char *def) {
  if (!strcmp(key, "debridCacheExpiry_drive-test"))
    return testExpiry;
  return def;
}

static void mkdir_ok(const char *p) {
  assert(mkdir(p, 0700) == 0);
}
static void write_file(const char *p, const char *s) {
  FILE *f = fopen(p, "wb");
  assert(f);
  assert(fwrite(s, 1, strlen(s), f) == strlen(s));
  assert(fclose(f) == 0);
}
/* the note a title's folder is known by (core/dcache.c) */
static void write_info(const char *dir, uint32_t done, time_t age) {
  char p[2600];
  unsigned char h[64] = "ORIGDC3";
  memcpy(h + 12, &done, sizeof done);
  snprintf(p, sizeof p, "%s/info", dir);
  FILE *f = fopen(p, "wb");
  assert(f && fwrite(h, 1, sizeof h, f) == sizeof h && !fclose(f));
  struct utimbuf t = { time(NULL) - age, time(NULL) - age };
  assert(!utime(p, &t) && !utime(dir, &t));
}
static void set_age(const char *p, time_t age) {
  struct utimbuf t = { time(NULL) - age, time(NULL) - age };
  assert(utime(p, &t) == 0);
}
static int exists(const char *p) {
  struct stat st;
  return lstat(p, &st) == 0;
}
static void wait_for_gone(const char *p) {
  for (int i = 0; i < 100 && exists(p); i++)
    usleep(20000);
  assert(!exists(p));
}
static int has_clearing_dir(const char *base) {
  DIR *d = opendir(base);
  assert(d);
  struct dirent *e;
  int found = 0;
  while ((e = readdir(d)))
    if (!strncmp(e->d_name, "debrid-persistent.clearing-", 27))
      found++;
  closedir(d);
  return found;
}

int main(int argc, char **argv) {
  int never = argc > 1 && !strcmp(argv[1], "never");
  if (never)
    testExpiry = "0";
  char temp[] = "/tmp/origin-hproxy-cache-test.XXXXXX";
  assert(mkdtemp(temp));
  snprintf(testMount, sizeof testMount, "%s", temp);

  char base[2048], root[2304], expired[2500], recent[2500], older[2500], active[2500], data[2600];
  snprintf(base, sizeof base, "%s/io.github.betterstremio.origin-cache", testMount);
  mkdir_ok(base);
  snprintf(root, sizeof root, "%s/debrid-persistent", base);
  mkdir_ok(root);

  if (never) {
    snprintf(expired, sizeof expired, "%s/%064d", root, 1);
    mkdir_ok(expired);
    snprintf(data, sizeof data, "%s/old.dat", expired);
    write_file(data, "old range");
    set_age(data, 90 * 24 * 60 * 60);
    write_info(expired, 1, 90 * 24 * 60 * 60);
    hproxy_cache_maintenance();
    usleep(100000);
    assert(exists(expired));
    printf("hproxy cache Never-expiration test passed\n");
    return 0;
  }

  /* A whole content directory expires when every cached range has been idle for more than seven days. */
  snprintf(expired, sizeof expired, "%s/%064d", root, 1);
  mkdir_ok(expired);
  snprintf(data, sizeof data, "%s/old.dat", expired);
  write_file(data, "old range");
  set_age(data, 8 * 24 * 60 * 60);
  write_info(expired, 0, 8 * 24 * 60 * 60);

  /* Recently used content remains available. */
  snprintf(recent, sizeof recent, "%s/%064d", root, 2);
  mkdir_ok(recent);
  snprintf(data, sizeof data, "%s/recent.dat", recent);
  write_file(data, "recent range");
  write_info(recent, 0, 0);

  /* What an older version kept has no such note: it goes at once, whatever its age. */
  snprintf(older, sizeof older, "%s/%064d", root, 4);
  mkdir_ok(older);
  snprintf(data, sizeof data, "%s/part.dat", older);
  write_file(data, "an older version's range");

  /* An old content directory with an active cached reader is protected from expiration. */
  snprintf(active, sizeof active, "%s/%064d", root, 3);
  mkdir_ok(active);
  snprintf(data, sizeof data, "%s/active.dat", active);
  write_file(data, "active range");
  set_age(data, 8 * 24 * 60 * 60);
  set_age(active, 8 * 24 * 60 * 60);
  assert(hproxy_cache_test_reader_enter(active));

  hproxy_cache_maintenance();
  wait_for_gone(expired);
  wait_for_gone(older);
  assert(exists(recent));
  assert(exists(active));
  int activeFd = open(data, O_RDONLY);
  assert(activeFd >= 0);

  /* A mismatched drive identity must never clear the currently mounted drive. */
  assert(hproxy_cache_clear_persistent("another-drive") == 0);
  assert(exists(recent));

  /* Clearing detaches the persistent root immediately, then reclaims it asynchronously. */
  assert(hproxy_cache_clear_persistent("drive-test") == 1);
  assert(exists(root));
  DIR *d = opendir(root);
  assert(d);
  struct dirent *e;
  int children = 0;
  while ((e = readdir(d)))
    if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
      children++;
  closedir(d);
  assert(children == 0);
  char activeBytes[32] = { 0 };
  assert(read(activeFd, activeBytes, sizeof activeBytes) > 0);
  assert(strstr(activeBytes, "active range"));
  close(activeFd);
  hproxy_cache_test_reader_leave(active);
  for (int i = 0; i < 100 && has_clearing_dir(base); i++)
    usleep(20000);
  assert(has_clearing_dir(base) == 0);

  /* A symlink in place of the cache root is rejected; its target is not touched. */
  char outside[2048], marker[2300];
  snprintf(outside, sizeof outside, "%s/outside", testMount);
  mkdir_ok(outside);
  snprintf(marker, sizeof marker, "%s/keep.txt", outside);
  write_file(marker, "keep");
  assert(rmdir(root) == 0);
  assert(symlink(outside, root) == 0);
  assert(hproxy_cache_clear_persistent("drive-test") == 0);
  assert(exists(marker));

  printf("hproxy cache management tests passed\n");
  return 0;
}
