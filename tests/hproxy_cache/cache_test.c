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
int hproxy_cache_test_try(int fd, const char *meta, const char *data, const unsigned char key[32], uint64_t minTotal);
int hproxy_cache_test_entry_covers(uint64_t entryStart, uint64_t entryEnd, uint64_t total, const char *range);
int hproxy_cache_test_recover(const char *data, const char *meta);
int hproxy_cache_test_existing_covers_partial(const char *data, const char *meta, const unsigned char baseKey[32],
                                               uint64_t total, uint64_t start, uint64_t end);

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
typedef struct {
  char magic[8];
  uint32_t version, status, flags;
  uint64_t bodyLen, rangeStart, rangeEnd, totalLen;
  unsigned char baseKey[32];
  char headers[2048];
} TestCacheMeta;
static void write_meta_range(const char *p, uint64_t len, uint64_t start, uint64_t total,
                             const unsigned char baseKey[32]) {
  TestCacheMeta m;
  memset(&m, 0, sizeof m);
  memcpy(m.magic, "ORIGDC1", 7);
  m.version = 2;
  m.status = 206;
  m.flags = 1;
  m.bodyLen = len;
  m.rangeStart = start;
  m.rangeEnd = start + len - 1;
  m.totalLen = total;
  if (baseKey)
    memcpy(m.baseKey, baseKey, sizeof m.baseKey);
  FILE *f = fopen(p, "wb");
  assert(f);
  assert(fwrite(&m, 1, sizeof m, f) == sizeof m);
  assert(fclose(f) == 0);
}
static void write_meta(const char *p, uint64_t len) { write_meta_range(p, len, 0, 100, NULL); }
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
  /* A single entry can satisfy a contained range. Two overlapping entries are not stitched to cover a wider one. */
  assert(hproxy_cache_test_entry_covers(100, 200, 1000, "bytes=120-180"));
  assert(hproxy_cache_test_entry_covers(190, 300, 1000, "bytes=250-280"));
  assert(!hproxy_cache_test_entry_covers(100, 200, 1000, "bytes=150-250"));
  assert(!hproxy_cache_test_entry_covers(190, 300, 1000, "bytes=150-250"));
  assert(!hproxy_cache_test_entry_covers(100, 999, 1000, "bytes=0-999"));

  int never = argc > 1 && !strcmp(argv[1], "never");
  if (never)
    testExpiry = "0";
  char temp[] = "/tmp/origin-hproxy-cache-test.XXXXXX";
  assert(mkdtemp(temp));
  snprintf(testMount, sizeof testMount, "%s", temp);

  char base[2048], root[2304], expired[2500], recent[2500], active[2500], data[2600];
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
    set_age(expired, 90 * 24 * 60 * 60);
    hproxy_cache_maintenance();
    usleep(100000);
    assert(exists(expired));
    printf("hproxy cache Never-expiration test passed\n");
    return 0;
  }

  /* Patch #0004 must preserve an existing longer partial prefix for the same key. */
  char prefixData[2600], prefixMeta[2600];
  unsigned char prefixKey[32];
  memset(prefixKey, 0x5a, sizeof prefixKey);
  snprintf(prefixData, sizeof prefixData, "%s/prefix.dat", recent);
  snprintf(prefixMeta, sizeof prefixMeta, "%s/prefix.meta", recent);
  write_file(prefixData, "0123456789");
  write_meta_range(prefixMeta, 10, 100, 1000, prefixKey);
  assert(hproxy_cache_test_existing_covers_partial(prefixData, prefixMeta, prefixKey, 1000, 100, 104));
  assert(!hproxy_cache_test_existing_covers_partial(prefixData, prefixMeta, prefixKey, 1000, 100, 119));

  /* a file far shorter than the addon says is a notice clip kept in the film's place: not played from the cache */
  int pair[2];
  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
  assert(!hproxy_cache_test_try(pair[0], prefixMeta, prefixData, prefixKey, 1001));
  assert(hproxy_cache_test_try(pair[0], prefixMeta, prefixData, prefixKey, 1000));
  assert(hproxy_cache_test_try(pair[0], prefixMeta, prefixData, prefixKey, 0));
  close(pair[0]);
  close(pair[1]);

  /* A whole content directory expires when every cached range has been idle for more than seven days. */
  snprintf(expired, sizeof expired, "%s/%064d", root, 1);
  mkdir_ok(expired);
  snprintf(data, sizeof data, "%s/old.dat", expired);
  write_file(data, "old range");
  set_age(data, 8 * 24 * 60 * 60);
  set_age(expired, 8 * 24 * 60 * 60);

  /* Recently used content remains available. */
  snprintf(recent, sizeof recent, "%s/%064d", root, 2);
  mkdir_ok(recent);
  snprintf(data, sizeof data, "%s/recent.dat", recent);
  write_file(data, "recent range");

  /* Recover a previous entry if power failed between the two final renames. */
  char recoverData[2600], recoverMeta[2600], backupData[2700], backupMeta[2700];
  snprintf(recoverData, sizeof recoverData, "%s/recover.dat", recent);
  snprintf(recoverMeta, sizeof recoverMeta, "%s/recover.meta", recent);
  snprintf(backupData, sizeof backupData, "%s.old", recoverData);
  snprintf(backupMeta, sizeof backupMeta, "%s.old", recoverMeta);
  write_file(backupData, "old");
  write_meta(recoverMeta, 3);
  assert(hproxy_cache_test_recover(recoverData, recoverMeta));
  char recovered[16] = { 0 };
  FILE *rf = fopen(recoverData, "rb");
  assert(rf && fread(recovered, 1, sizeof recovered - 1, rf) == 3);
  fclose(rf);
  assert(!strcmp(recovered, "old"));
  assert(!exists(backupData));

  /* A complete new pair wins over leftover backups from a completed commit. */
  write_file(recoverData, "new");
  write_meta(recoverMeta, 3);
  write_file(backupData, "old");
  write_meta(backupMeta, 3);
  assert(hproxy_cache_test_recover(recoverData, recoverMeta));
  assert(!exists(backupData) && !exists(backupMeta));

  /* If both old files were moved before a crash, restore the complete old pair. */
  char recover2Data[2600], recover2Meta[2600], backup2Data[2700], backup2Meta[2700];
  snprintf(recover2Data, sizeof recover2Data, "%s/recover2.dat", recent);
  snprintf(recover2Meta, sizeof recover2Meta, "%s/recover2.meta", recent);
  snprintf(backup2Data, sizeof backup2Data, "%s.old", recover2Data);
  snprintf(backup2Meta, sizeof backup2Meta, "%s.old", recover2Meta);
  write_file(backup2Data, "old2");
  write_meta(backup2Meta, 4);
  assert(hproxy_cache_test_recover(recover2Data, recover2Meta));
  assert(exists(recover2Data) && exists(recover2Meta));

  /* An old content directory with an active cached reader is protected from expiration. */
  snprintf(active, sizeof active, "%s/%064d", root, 3);
  mkdir_ok(active);
  snprintf(data, sizeof data, "%s/active.dat", active);
  write_file(data, "active range");
  set_age(data, 8 * 24 * 60 * 60);
  set_age(active, 8 * 24 * 60 * 60);
  assert(hproxy_cache_test_reader_enter(data));

  hproxy_cache_maintenance();
  wait_for_gone(expired);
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
  hproxy_cache_test_reader_leave(data);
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
