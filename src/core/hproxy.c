#include "core/hproxy.h"
#include "core/localfiles.h"
#include "core/debuglog.h"
#include "core/hlsrw.h"
#include "core/convstat.h"
#include "core/dcache.h"
#include "core/net.h"
#include "core/rdpar.h"
#include "core/sbdts.h"
#include "core/sockgone.h"
#include "core/usenet.h"
#include "core/usb.h"
#include "core/store.h"
#include "sbcrypto.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <time.h>
#include <stdint.h>
#include <dirent.h>
#include <sys/stat.h>
#include <utime.h>
#ifdef __linux__
#include <sys/statvfs.h>
#endif
#include <sys/resource.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <unistd.h>
#include <math.h>
#include <zlib.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/time.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* the streams behind local addresses: a few at a time is plenty (the one playing, the next episode's) */
#define NENT 8
typedef struct {
  unsigned id;
  int cacheMode;
  uint32_t cacheGeneration;
  char url[4096], req[SB_HDRS_MAX], resp[256], cacheIdentity[512], cacheDir[1024];
  NetJar *jar; /* what the stream's servers set (a request holds a reference of its own); NULL until one is made */
  uint64_t minTotal; /* a file shorter than this is not the one the identity names: a notice clip in its place */
  uint64_t cap; /* the most the drive may hold for all titles */
} Ent;
static Ent ents[NENT];
static int entAt;
static unsigned nextId = 1;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int lsock = -1, port;
static char sessionDir[1024], sessionRoot[800], sessionDriveId[96];
static unsigned sessionSerial;
static dev_t sessionDev;
static ino_t sessionIno;
static int sessionSwept;
static pthread_mutex_t cacheMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t cacheExpireStateMu = PTHREAD_MUTEX_INITIALIZER;
static volatile int cacheClearing;
static uint32_t cacheGeneration;
static int cacheExpireBusy;
static int cacheExpireDays = -1;
static unsigned cacheExpireConfigSerial;
static time_t cacheExpireLastSweep;
static char cacheExpireDriveId[96];
#define CACHE_TEMP_MAX (8ull * 1024 * 1024 * 1024)
#ifndef HPROXY_GB
#define HPROXY_GB 30 /* (a test counts the size setting in smaller units) */
#endif
#define CACHE_FREE_FLOOR (2ull * 1024 * 1024 * 1024)

static int send_all(int fd, const void *p, size_t n) {
  const char *c = p;
  while (n) {
    ssize_t k = send(fd, c, n, MSG_NOSIGNAL);
    if (k <= 0)
      return 0;
    c += k;
    n -= (size_t)k;
  }
  return 1;
}
/* The USB parent is created by the webOS startup hook and owned by the app UID. The proxy never writes to the
   filesystem root and never follows links while cleaning its own temporary cache. */
static void cache_rm_tree(const char *path) {
  DIR *d = opendir(path);
  if (!d)
    return;
  struct dirent *e;
  char p[1200];
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
      continue;
    if (snprintf(p, sizeof p, "%s/%s", path, e->d_name) >= (int)sizeof p)
      continue;
    struct stat st;
    if (lstat(p, &st))
      continue;
    if (S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
      cache_rm_tree(p);
      rmdir(p);
    } else
      unlink(p);
  }
  closedir(d);
}
static int cache_mkdir(const char *p) {
  if (!mkdir(p, 0700) || errno == EEXIST) {
    struct stat st;
    return !lstat(p, &st) && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) && st.st_uid == geteuid() &&
           access(p, W_OK | X_OK) == 0;
  }
  return 0;
}
static int cache_dir_for_mode_locked(int mode, char *out, size_t cap) {
  UsbDrive d;
  char base[640], root[800];
  struct stat st;
  if ((mode != HPROXY_CACHE_TEMPORARY && mode != HPROXY_CACHE_PERSISTENT) || !usb_drive(&d))
    return 0;
  usb_cache_root(base, sizeof base, d.mnt);
  if (lstat(base, &st) || !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != geteuid() ||
      access(base, W_OK | X_OK))
    return 0;
  if (snprintf(root, sizeof root, "%s/debrid-session", base) >= (int)sizeof root || !cache_mkdir(root))
    return 0;
  if (sessionDir[0] && (strncmp(sessionDir, root, strlen(root)) || sessionDir[strlen(root)] != '/' ||
                        strcmp(sessionDriveId, d.id)))
    sessionDir[0] = 0; /* the selected USB drive or its mount path changed */
  if (!sessionSwept || strcmp(sessionRoot, root) || strcmp(sessionDriveId, d.id)) {
    DIR *dir = opendir(root);
    if (dir) {
      struct dirent *e;
      char old[1200];
      while ((e = readdir(dir))) {
        if (strncmp(e->d_name, "session-", 8))
          continue;
        if (snprintf(old, sizeof old, "%s/%s", root, e->d_name) >= (int)sizeof old)
          continue;
        if (!lstat(old, &st) && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
          cache_rm_tree(old);
          rmdir(old);
        }
      }
      closedir(dir);
    }
    sessionSwept = 1;
    snprintf(sessionRoot, sizeof sessionRoot, "%s", root);
    snprintf(sessionDriveId, sizeof sessionDriveId, "%s", d.id);
  }
  if (mode == HPROXY_CACHE_PERSISTENT) {
    if (snprintf(out, cap, "%s/debrid-persistent", base) >= (int)cap || !cache_mkdir(out))
      return 0;
    return 1;
  }
  if (!sessionDir[0]) {
    for (int tries = 0; tries < 8; tries++) {
      unsigned serial = ++sessionSerial;
      if (snprintf(sessionDir, sizeof sessionDir, "%s/session-%ld-%u", root, (long)time(NULL), serial) >=
          (int)sizeof sessionDir) {
        sessionDir[0] = 0;
        return 0;
      }
      if (!mkdir(sessionDir, 0700)) {
        if (stat(sessionDir, &st)) {
          rmdir(sessionDir);
          sessionDir[0] = 0;
          return 0;
        }
        sessionDev = st.st_dev;
        sessionIno = st.st_ino;
        break;
      }
      sessionDir[0] = 0;
      if (errno != EEXIST)
        return 0;
    }
    if (!sessionDir[0])
      return 0;
  }
  snprintf(out, cap, "%s", sessionDir);
  return 1;
}
typedef struct {
  char path[1200], driveId[96];
  dev_t dev;
  ino_t ino;
} CacheCleanup;
typedef struct CacheReadRef {
  char dir[1200];
  unsigned refs;
  struct CacheReadRef *next;
} CacheReadRef;
static CacheReadRef *cacheReaders;
static void cache_cleanup_now(const CacheCleanup *c) {
  UsbDrive d;
  struct stat st;
  /* A USB device can be removed and another one mounted at the same path. Never clean the replacement drive. */
  if (c->driveId[0] && usb_drive(&d) && !strcmp(d.id, c->driveId) && !lstat(c->path, &st) &&
      S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) && st.st_dev == c->dev && st.st_ino == c->ino &&
      st.st_uid == geteuid()) {
    cache_rm_tree(c->path);
    rmdir(c->path);
  }
}
static void *cache_cleanup_later(void *arg) {
  CacheCleanup *c = arg;
  sleep(2); /* let the media pipeline's last range request leave the proxy */
  cache_cleanup_now(c);
  free(c);
  return NULL;
}
static void *cache_cleanup_immediate_later(void *arg) {
  CacheCleanup *c = arg;
  cache_cleanup_now(c);
  free(c);
  return NULL;
}
static int cache_reader_enter(const char *dir) { /* a title's folder is in use: it is not removed meanwhile */
  pthread_mutex_lock(&cacheMu);
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE)) {
    pthread_mutex_unlock(&cacheMu);
    return 0;
  }
  for (CacheReadRef *r = cacheReaders; r; r = r->next)
    if (!strcmp(r->dir, dir)) {
      r->refs++;
      pthread_mutex_unlock(&cacheMu);
      return 1;
    }
  CacheReadRef *r = calloc(1, sizeof *r);
  if (!r) {
    pthread_mutex_unlock(&cacheMu);
    return 0;
  }
  snprintf(r->dir, sizeof r->dir, "%s", dir);
  r->refs = 1;
  r->next = cacheReaders;
  cacheReaders = r;
  pthread_mutex_unlock(&cacheMu);
  return 1;
}
static void cache_reader_leave(const char *dir) {
  pthread_mutex_lock(&cacheMu);
  CacheReadRef **p = &cacheReaders;
  while (*p) {
    CacheReadRef *r = *p;
    if (!strcmp(r->dir, dir)) {
      if (--r->refs == 0) {
        *p = r->next;
        free(r);
      }
      break;
    }
    p = &r->next;
  }
  pthread_mutex_unlock(&cacheMu);
}
static int cache_dir_active_locked(const char *dir) {
  for (CacheReadRef *r = cacheReaders; r; r = r->next)
    if (!strcmp(r->dir, dir))
      return 1;
  return 0;
}
#ifdef HPROXY_CACHE_TEST
int hproxy_cache_test_reader_enter(const char *dir) { return cache_reader_enter(dir); }
void hproxy_cache_test_reader_leave(const char *dir) { cache_reader_leave(dir); }
#endif
void hproxy_cache_playback_end(void) {
  char old[1024], gone[1100], driveId[96];
  struct stat st;
  dc_end();
  pthread_mutex_lock(&mu);
  for (int i = 0; i < NENT; i++)
    ents[i].cacheMode = HPROXY_CACHE_OFF; /* (a late request of the film just left does not start it again) */
  snprintf(old, sizeof old, "%s", sessionDir);
  snprintf(driveId, sizeof driveId, "%s", sessionDriveId);
  sessionDir[0] = 0;
  pthread_mutex_unlock(&mu);
  if (!old[0] || stat(old, &st) || st.st_dev != sessionDev || st.st_ino != sessionIno)
    return; /* never clean a replacement device mounted at the same path */
  SB_DEBUG_LOG("[usb-cache] playback over: its temporary parts go\n");
  snprintf(gone, sizeof gone, "%s.ending", old);
  const char *cleanup = !rename(old, gone) ? gone : old; /* detach it from the next playback's session path */
  CacheCleanup *c = calloc(1, sizeof *c);
  if (!c)
    return; /* a stale temporary folder is swept on the next app start */
  snprintf(c->path, sizeof c->path, "%s", cleanup);
  snprintf(c->driveId, sizeof c->driveId, "%s", driveId);
  c->dev = st.st_dev;
  c->ino = st.st_ino;
  pthread_t th;
  if (!pthread_create(&th, NULL, cache_cleanup_later, c))
    pthread_detach(th);
  else {
    cache_cleanup_now(c);
    free(c);
  }
}

typedef struct {
  char base[640], root[800], driveId[96];
  dev_t dev;
  ino_t ino;
  time_t cutoff;
  unsigned configSerial;
  int days; /* for the log */
} CacheExpire;
static unsigned cacheClearSerial;

/* Resolve only the app-owned directory on the currently mounted drive. A stale jail mount or a replacement drive
   at the same pathname must never be treated as the original cache. Returns 1 when present, 2 when absent. */
static int cache_persistent_root(const char *driveId, char *base, size_t baseCap, char *root, size_t rootCap,
                                 struct stat *rootStat) {
  UsbDrive d;
  struct stat mountStat, baseStat, rs;
  if (!driveId || !*driveId || !usb_drive(&d) || strcmp(d.id, driveId) || !d.mnt[0] ||
      stat(d.mnt, &mountStat))
    return 0;
  usb_cache_root(base, baseCap, d.mnt);
  if (!base[0] || lstat(base, &baseStat) || !S_ISDIR(baseStat.st_mode) || S_ISLNK(baseStat.st_mode) ||
      baseStat.st_uid != geteuid() || baseStat.st_dev != mountStat.st_dev || access(base, W_OK | X_OK))
    return 0;
  if (snprintf(root, rootCap, "%s/debrid-persistent", base) >= (int)rootCap)
    return 0;
  if (lstat(root, &rs))
    return errno == ENOENT ? 2 : 0;
  if (!S_ISDIR(rs.st_mode) || S_ISLNK(rs.st_mode) || rs.st_uid != geteuid() || rs.st_dev != baseStat.st_dev ||
      access(root, W_OK | X_OK))
    return 0;
  if (rootStat)
    *rootStat = rs;
  return 1;
}
static int cache_hash_dir(const char *name) {
  if (strlen(name) != 64)
    return 0;
  for (int i = 0; i < 64; i++)
    if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f')))
      return 0;
  return 1;
}
/* one title's kept parts, for the debug log: their size, and when they were last used */
static uint64_t cache_measure(const char *dir, time_t *used) {
  uint64_t bytes = 0;
  struct stat st;
  *used = lstat(dir, &st) ? 0 : st.st_mtime;
  DIR *d = opendir(dir);
  if (!d)
    return 0;
  struct dirent *e;
  while ((e = readdir(d))) {
    char p[1400];
    if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p || lstat(p, &st) ||
        !S_ISREG(st.st_mode))
      continue;
    bytes += (uint64_t)st.st_size;
    if (st.st_mtime > *used)
      *used = st.st_mtime;
  }
  closedir(d);
  return bytes;
}
#define MB(b) ((unsigned long long)((b) >> 20))
/* a title's own note (core/dcache.c): 0 not finished, 1 played to its end, 2 none, so an older version's or a broken one */
static int cache_title_done(const char *dir) {
  char p[1300];
  unsigned char h[16];
  uint32_t done = 0;
  FILE *f = snprintf(p, sizeof p, "%s/" DC_INFO, dir) < (int)sizeof p ? fopen(p, "rb") : NULL;
  int ok = f && fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "ORIGDC3", 8);
  if (f)
    fclose(f);
  memcpy(&done, h + 12, sizeof done);
  return !ok ? 2 : done != 0;
}
static double cache_hours(time_t since) {
  return difftime(time(NULL), since) / 3600;
}
static int cache_content_expired_locked(const char *dir, dev_t dev, time_t cutoff, time_t now) {
  struct stat ds;
  if (cache_dir_active_locked(dir) || lstat(dir, &ds) || !S_ISDIR(ds.st_mode) || S_ISLNK(ds.st_mode) ||
      ds.st_uid != geteuid() || ds.st_dev != dev)
    return 0;
  time_t latest = ds.st_mtime;
  int activeWrite = 0;
  DIR *contents = opendir(dir);
  if (!contents)
    return 0;
  struct dirent *file;
  while ((file = readdir(contents))) {
    if (!strcmp(file->d_name, ".") || !strcmp(file->d_name, ".."))
      continue;
    char path[1400];
    struct stat fs;
    if (snprintf(path, sizeof path, "%s/%s", dir, file->d_name) >= (int)sizeof path || lstat(path, &fs) ||
        !S_ISREG(fs.st_mode) || S_ISLNK(fs.st_mode) || fs.st_uid != geteuid() || fs.st_dev != dev)
      continue;
    if (fs.st_mtime > latest)
      latest = fs.st_mtime;
    if (file->d_name[0] == '.' && strstr(file->d_name, ".tmp") &&
        fs.st_mtime >= now - 300)
      activeWrite = 1;
  }
  closedir(contents);
  return !activeWrite && (latest <= cutoff || cache_title_done(dir) == 2);
}
static void cache_expire_now(const CacheExpire *c) {
  UsbDrive d;
  struct stat rs;
  if (__atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE) != c->configSerial ||
      !usb_drive(&d) || strcmp(d.id, c->driveId) || lstat(c->root, &rs) || !S_ISDIR(rs.st_mode) ||
      S_ISLNK(rs.st_mode) || rs.st_dev != c->dev || rs.st_ino != c->ino || rs.st_uid != geteuid())
    return;
  const int say = debug_logs_on();
  int titles = 0, removed = 0;
  uint64_t bytes = 0, freed = 0;
  double longest = 0;
  DIR *root = opendir(c->root);
  if (root) {
    struct dirent *entry;
    while ((entry = readdir(root))) {
      if (!cache_hash_dir(entry->d_name))
        continue;
      char dir[1200];
      struct stat before;
      if (snprintf(dir, sizeof dir, "%s/%s", c->root, entry->d_name) >= (int)sizeof dir || lstat(dir, &before) ||
          !S_ISDIR(before.st_mode) || S_ISLNK(before.st_mode) || before.st_uid != geteuid() || before.st_dev != c->dev)
        continue;
      time_t used = 0;
      uint64_t size = say ? cache_measure(dir, &used) : 0;
      double unused = say ? cache_hours(used) : 0;
      int gone = 0;
      titles++;
      /* Do the broad directory walk without holding cacheMu. Recheck one candidate under the lock before removal,
         so a large cache scan cannot stall a media range request. */
      pthread_mutex_lock(&cacheMu);
      if (__atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE) == c->configSerial &&
          usb_drive(&d) && !strcmp(d.id, c->driveId) && !lstat(c->root, &rs) && S_ISDIR(rs.st_mode) &&
          !S_ISLNK(rs.st_mode) && rs.st_dev == c->dev && rs.st_ino == c->ino && !lstat(dir, &rs) &&
          rs.st_dev == before.st_dev && rs.st_ino == before.st_ino &&
          cache_content_expired_locked(dir, c->dev, c->cutoff, time(NULL))) {
        cache_rm_tree(dir);
        gone = !rmdir(dir);
      }
      pthread_mutex_unlock(&cacheMu);
      if (gone) {
        removed++;
        freed += size;
        SB_DEBUG_LOG("[usb-cache] title %.8s removed: unused for %.1f h, %llu MB\n", entry->d_name, unused, MB(size));
      } else {
        bytes += size;
        longest = unused > longest ? unused : longest;
      }
    }
    closedir(root);
  }
  if (say && c->days)
    fprintf(stderr,
            "[usb-cache] expiry check, limit %d day(s): %d title(s) found, %d removed (%llu MB), %d kept (%llu MB, the "
            "longest unused for %.1f h)\n",
            c->days, titles, removed, MB(freed), titles - removed, MB(bytes), longest);
  else if (say)
    fprintf(stderr, "[usb-cache] expiry check, limit never: %d title(s) kept (%llu MB)\n", titles, MB(bytes));
  /* A process killed during a manual wipe can leave a detached directory. Reap only old, app-owned tombstones. */
  pthread_mutex_lock(&cacheMu);
  if (__atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE) == c->configSerial && usb_drive(&d) &&
      !strcmp(d.id, c->driveId)) {
    DIR *parent = opendir(c->base);
    if (parent) {
      struct dirent *entry;
      while ((entry = readdir(parent))) {
        if (strncmp(entry->d_name, "debrid-persistent.clearing-", 27))
          continue;
        char path[1200];
        struct stat st;
        if (snprintf(path, sizeof path, "%s/%s", c->base, entry->d_name) >= (int)sizeof path || lstat(path, &st) ||
            !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) || st.st_uid != geteuid() || st.st_dev != c->dev ||
            st.st_mtime > time(NULL) - 3600)
          continue;
        cache_rm_tree(path);
        rmdir(path);
      }
      closedir(parent);
    }
  }
  pthread_mutex_unlock(&cacheMu);
}
static void *cache_expire_later(void *arg) {
  CacheExpire *c = arg;
  cache_expire_now(c);
  pthread_mutex_lock(&cacheExpireStateMu);
  cacheExpireBusy = 0;
  pthread_mutex_unlock(&cacheExpireStateMu);
  free(c);
  return NULL;
}
void hproxy_cache_maintenance(void) {
  static time_t lastCheck;
  time_t now = time(NULL);
  if (now - lastCheck < 60)
    return;
  lastCheck = now;
  UsbDrive d;
  if (!usb_drive(&d))
    return;
  char key[128], base[640], root[800];
  snprintf(key, sizeof key, "debridCacheExpiry_%s", d.id);
  int days = atoi(store_get(key, "7"));
  if (days != 0 && days != 1 && days != 3 && days != 7 && days != 14 && days != 30)
    days = 7;
  pthread_mutex_lock(&cacheExpireStateMu);
  int changed = strcmp(cacheExpireDriveId, d.id) || cacheExpireDays != days;
  if (changed) {
    cacheExpireDays = days;
    cacheExpireLastSweep = 0;
    snprintf(cacheExpireDriveId, sizeof cacheExpireDriveId, "%s", d.id);
    __atomic_add_fetch(&cacheExpireConfigSerial, 1, __ATOMIC_ACQ_REL);
  }
  struct stat rs;
  int found = cache_persistent_root(d.id, base, sizeof base, root, sizeof root, &rs);
  if (found != 1 || cacheExpireBusy || (!changed && now - cacheExpireLastSweep < 6 * 60 * 60)) {
    pthread_mutex_unlock(&cacheExpireStateMu);
    return;
  }
  CacheExpire *c = calloc(1, sizeof *c);
  if (!c) {
    pthread_mutex_unlock(&cacheExpireStateMu);
    return;
  }
  snprintf(c->base, sizeof c->base, "%s", base);
  snprintf(c->root, sizeof c->root, "%s", root);
  snprintf(c->driveId, sizeof c->driveId, "%s", d.id);
  c->dev = rs.st_dev;
  c->ino = rs.st_ino;
  c->days = days;
  c->cutoff = days ? now - (time_t)days * 24 * 60 * 60 : 0;
  c->configSerial = __atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE);
  cacheExpireBusy = 1;
  cacheExpireLastSweep = now;
  pthread_mutex_unlock(&cacheExpireStateMu);
  pthread_t th;
  if (!pthread_create(&th, NULL, cache_expire_later, c))
    pthread_detach(th);
  else {
    pthread_mutex_lock(&cacheExpireStateMu);
    cacheExpireBusy = 0;
    cacheExpireLastSweep = 0;
    pthread_mutex_unlock(&cacheExpireStateMu);
    free(c);
  }
}
int hproxy_cache_clear_persistent(const char *driveId) {
  char base[640], root[800], gone[1200];
  struct stat oldStat, checkStat;
  int found = cache_persistent_root(driveId, base, sizeof base, root, sizeof root, &oldStat);
  if (found == 2)
    return 1; /* nothing to clear */
  if (found != 1 || __atomic_exchange_n(&cacheClearing, 1, __ATOMIC_ACQ_REL))
    return 0;
  __atomic_add_fetch(&cacheGeneration, 1, __ATOMIC_ACQ_REL);
  pthread_mutex_lock(&mu);
  pthread_mutex_lock(&cacheMu);
  found = cache_persistent_root(driveId, base, sizeof base, root, sizeof root, &checkStat);
  if (found == 2) {
    pthread_mutex_unlock(&cacheMu);
    pthread_mutex_unlock(&mu);
    __atomic_store_n(&cacheClearing, 0, __ATOMIC_RELEASE);
    return 1;
  }
  if (found != 1 || checkStat.st_dev != oldStat.st_dev || checkStat.st_ino != oldStat.st_ino ||
      snprintf(gone, sizeof gone, "%s.clearing-%ld-%u", root, (long)getpid(),
               __atomic_add_fetch(&cacheClearSerial, 1, __ATOMIC_RELAXED)) >= (int)sizeof gone ||
      rename(root, gone)) {
    pthread_mutex_unlock(&cacheMu);
    pthread_mutex_unlock(&mu);
    __atomic_store_n(&cacheClearing, 0, __ATOMIC_RELEASE);
    return 0;
  }
  if (mkdir(root, 0700) || lstat(root, &checkStat) || !S_ISDIR(checkStat.st_mode) || S_ISLNK(checkStat.st_mode) ||
      checkStat.st_uid != geteuid() || checkStat.st_dev != oldStat.st_dev) {
    rmdir(root);
    rename(gone, root); /* best-effort rollback; the detached directory is never recursively removed here */
    pthread_mutex_unlock(&cacheMu);
    pthread_mutex_unlock(&mu);
    __atomic_store_n(&cacheClearing, 0, __ATOMIC_RELEASE);
    return 0;
  }
  pthread_mutex_unlock(&cacheMu);
  pthread_mutex_unlock(&mu);
  __atomic_store_n(&cacheClearing, 0, __ATOMIC_RELEASE);
  SB_DEBUG_LOG("[usb-cache] emptied from Settings\n");
  CacheCleanup *c = calloc(1, sizeof *c);
  if (c) {
    snprintf(c->path, sizeof c->path, "%s", gone);
    snprintf(c->driveId, sizeof c->driveId, "%s", driveId);
    c->dev = oldStat.st_dev;
    c->ino = oldStat.st_ino;
    pthread_t th;
    if (!pthread_create(&th, NULL, cache_cleanup_immediate_later, c))
      pthread_detach(th);
    else {
      cache_cleanup_now(c);
      free(c);
    }
  } else {
    CacheCleanup sync = { "", "", oldStat.st_dev, oldStat.st_ino };
    snprintf(sync.path, sizeof sync.path, "%s", gone);
    snprintf(sync.driveId, sizeof sync.driveId, "%s", driveId);
    cache_cleanup_now(&sync);
  }
  return 1;
}
static void cache_base_key(const Ent *e, unsigned char digest[32]) {
  const char *identity = e->cacheIdentity[0] ? e->cacheIdentity : e->url;
  size_t a = strlen(identity), b = strlen(e->req), c = strlen(e->resp);
  unsigned char in[4096 + 512 + 256 + 3];
  size_t at = 0;
  memcpy(in + at, identity, a); at += a; in[at++] = 0;
  memcpy(in + at, e->req, b); at += b; in[at++] = 0;
  memcpy(in + at, e->resp, c); at += c;
  sbc_sha256(in, at, digest);
}
/* The bytes that can be written now for dir's title, under cap for all titles together. When that is below need, other
   titles go: those played to their end first, then the one not used for the longest. One that is in use stays */
static long long cache_room(const char *dir, uint64_t cap, uint64_t need) {
  char root[1200];
  const char *sl = strrchr(dir, '/');
  if (!sl || snprintf(root, sizeof root, "%.*s", (int)(sl - dir), dir) >= (int)sizeof root)
    return 0;
  for (;;) {
    uint64_t total = 0, vicSize = 0;
    char victim[1200] = "";
    int vicDone = 0;
    time_t vicUsed = 0;
    DIR *d = opendir(root);
    if (!d)
      return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
      char p[1200];
      struct stat st;
      time_t used;
      if (!cache_hash_dir(e->d_name) || snprintf(p, sizeof p, "%s/%s", root, e->d_name) >= (int)sizeof p ||
          lstat(p, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid())
        continue;
      uint64_t size = cache_measure(p, &used);
      total += size;
      if (!strcmp(p, dir))
        continue;
      int done = cache_title_done(p);
      if (!victim[0] || done > vicDone || (done == vicDone && used < vicUsed)) {
        pthread_mutex_lock(&cacheMu);
        int busy = cache_dir_active_locked(p);
        pthread_mutex_unlock(&cacheMu);
        if (busy)
          continue;
        snprintf(victim, sizeof victim, "%s", p);
        vicDone = done;
        vicUsed = used;
        vicSize = size;
      }
    }
    closedir(d);
    long long room = cap ? (long long)cap - (long long)total : (1ll << 50);
#ifdef __linux__
    struct statvfs v;
    if (!statvfs(root, &v)) {
      long long fr = (long long)((uint64_t)v.f_bavail * v.f_frsize) - (long long)CACHE_FREE_FLOOR;
      room = fr < room ? fr : room;
    }
#endif
    if (room >= (long long)need || !victim[0])
      return room > 0 ? room : 0;
    int gone = 0;
    pthread_mutex_lock(&cacheMu);
    if (!cache_dir_active_locked(victim)) {
      cache_rm_tree(victim);
      gone = !rmdir(victim);
    }
    pthread_mutex_unlock(&cacheMu);
    SB_DEBUG_LOG("[usb-cache] made room: title %.8s removed (%s, unused for %.1f h, %llu MB)\n",
                 strrchr(victim, '/') + 1,
                 vicDone == 2 ? "an older version's"
                 : vicDone    ? "played to its end"
                              : "not finished",
                 cache_hours(vicUsed), MB(vicSize));
    if (!gone)
      return room > 0 ? room : 0;
  }
}
/* one answer's head, kept until its end so it is sent once, for the last hop (redirects are followed here) */
typedef struct {
  int fd, head, sent, status, failed;
  char hdr[2048];
  size_t hl;
  const Ent *e;
  /* an HLS playlist: held whole (its head too) and sent with its addresses made local (core/hlsrw.h); base is the
     address it came from, after any redirect, for its relative ones */
  int plType, pl;
  char *body, held[3072], base[4096];
  size_t bn, heldN;
  unsigned id;
} Conn;
#define PL_MAX (2 << 20) /* a bigger "playlist" is passed on as it is */
static const char *const PASS[] = {
  "content-type:", "content-length:", "content-range:", "accept-ranges:", "last-modified:", "etag:", NULL
};
static int overridden(const Ent *e, const char *line) { /* the addon's response headers win over the server's */
  const char *c = strchr(line, ':');
  if (!c)
    return 0;
  size_t n = (size_t)(c - line);
  for (const char *p = e->resp; *p;) {
    const char *nl = strchr(p, '\n');
    const char *pc = strchr(p, ':');
    if (pc && (!nl || pc < nl) && (size_t)(pc - p) == n && !strncasecmp(p, line, n))
      return 1;
    if (!nl)
      break;
    p = nl + 1;
  }
  return 0;
}
static int head_make(const Conn *c, char *head, size_t cap, long long len) { /* len >= 0: a new Content-Length */
  int k = snprintf(head, cap, "HTTP/1.1 %d %s\r\n", c->status, c->status < 300 ? "OK" : "Error");
  for (const char *p = c->hdr, *end = c->hdr + c->hl; p < end && k < (int)cap - 4;) { /* (lines that keep their \r\n) */
    const char *nl = memchr(p, '\n', (size_t)(end - p));
    size_t l = nl ? (size_t)(nl - p) + 1 : (size_t)(end - p);
    if (len < 0 || (strncasecmp(p, "content-length:", 15) && strncasecmp(p, "content-range:", 14)))
      k += snprintf(head + k, cap - k, "%.*s", (int)l, p);
    p += l;
  }
  for (const char *p = c->e->resp; *p && k < (int)cap - 4;) {
    size_t l = strcspn(p, "\n");
    if (len < 0 || strncasecmp(p, "content-length:", 15))
      k += snprintf(head + k, cap - k, "%.*s\r\n", (int)l, p);
    p += l + (p[l] == '\n');
  }
  if (len >= 0 && k < (int)cap - 4)
    k += snprintf(head + k, cap - k, "Content-Length: %lld\r\n", len);
  if (k < (int)cap - 4)
    k += snprintf(head + k, cap - k, "Connection: close\r\n\r\n");
  return k < (int)cap ? k : (int)cap - 1;
}
/* a 206 that brings the whole of it: "Content-Range: bytes 0-<n-1>/<n>" (what "Range: bytes=0-" gets, which FFmpeg's
   HTTP reader, so mpv, sends on every first request) */
static int all_of_it(const Conn *c) {
  for (const char *p = c->hdr, *end = c->hdr + c->hl; p < end;) {
    const char *nl = memchr(p, '\n', (size_t)(end - p));
    long long last, total;
    if (!strncasecmp(p, "content-range:", 14))
      return sscanf(p + 14, " bytes 0-%lld/%lld", &last, &total) == 2 && total > 0 && last == total - 1;
    p = nl ? nl + 1 : end;
  }
  return 0;
}
static void on_hdr(const char *line, void *ud) {
  Conn *c = ud;
  if (c->sent || c->pl)
    return;
  int code;
  if (sscanf(line, "HTTP/%*s %d", &code) == 1) {
    c->status = code;
    c->hl = 0;
    c->plType = 0;
    return;
  } /* a new hop */
  if (c->status >= 300 && c->status < 400 && !strncasecmp(line, "location:", 9)) {
    char loc[4096], b[4096];
    const char *v = line + 9;
    while (*v == ' ')
      v++;
    snprintf(loc, sizeof loc, "%.*s", (int)strcspn(v, "\r\n"), v);
    hls_resolve(c->base, loc, b, sizeof b);
    snprintf(c->base, sizeof c->base, "%s", b);
    return;
  }
  if (!strncasecmp(line, "content-type:", 13) && strcasestr(line, "mpegurl"))
    c->plType = 1;
  if (line[0] == '\r' || line[0] == '\n') {
    if (c->status < 200 || (c->status >= 300 && c->status < 400))
      return; /* the end of a redirect's head */
    const char *q = c->base + strcspn(c->base, "?#");
    int named = q - c->base >= 5 && (!strncasecmp(q - 5, ".m3u8", 5) || !strncasecmp(q - 4, ".m3u", 4));
    if (!c->head && (c->status == 200 || (c->status == 206 && all_of_it(c))) && (c->plType || named)) {
      c->pl = 1; /* (said when the whole of it has come) */
      c->heldN = (size_t)head_make(c, c->held, sizeof c->held, -1);
      return;
    }
    char head[3072];
    int k = head_make(c, head, sizeof head, -1);
    c->sent = 1;
    if (!send_all(c->fd, head, (size_t)k))
      c->failed = 1;
    return;
  }
  for (int i = 0; PASS[i]; i++)
    if (!strncasecmp(line, PASS[i], strlen(PASS[i])) && !overridden(c->e, line)) {
      size_t l = strlen(line);
      if (c->hl + l < sizeof c->hdr) {
        memcpy(c->hdr + c->hl, line, l);
        c->hl += l;
      }
    }
}
/* a playlist packed with gzip though nobody asked: its bytes, NULL when it is not one (or a huge one) */
static int gz_magic(const Conn *c) {
  return c->bn >= 2 && !memcmp(c->body, "\x1f\x8b", 2);
}
static char *pl_gunzip(const char *b, size_t bn, size_t *n) {
  z_stream z;
  memset(&z, 0, sizeof z);
  if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK)
    return NULL;
  char *out = NULL;
  size_t cap = 0, got = 0;
  int rc = Z_OK;
  z.next_in = (Bytef *)b;
  z.avail_in = (uInt)bn;
  while (rc == Z_OK && got < PL_MAX) {
    if (got == cap) {
      char *g = realloc(out, cap = cap ? cap * 2 : 64 * 1024);
      if (!g)
        break;
      out = g;
    }
    z.next_out = (Bytef *)out + got;
    z.avail_out = (uInt)(cap - got);
    rc = inflate(&z, Z_NO_FLUSH);
    got = cap - z.avail_out;
  }
  inflateEnd(&z);
  if (rc != Z_STREAM_END || !hls_is_playlist(out, got)) {
    free(out);
    return NULL;
  }
  *n = got;
  return out;
}
static int pl_flush(Conn *c) { /* not a playlist after all: its head and what came of it, then on as it comes */
  c->pl = 0;
  c->sent = 1;
  if (!send_all(c->fd, c->held, c->heldN) || (c->bn && !send_all(c->fd, c->body, c->bn)))
    c->failed = 1;
  free(c->body);
  c->body = NULL;
  c->bn = 0;
  return !c->failed;
}
static int on_body(const unsigned char *p, size_t n, void *ud) {
  Conn *c = ud;
  if (c->failed)
    return 0;
  if (!p)
    return 1;
  if (c->pl) {
    char *b = c->bn + n <= PL_MAX ? realloc(c->body, c->bn + n + 1) : NULL;
    if (!b) {
      if (pl_flush(c) && send_all(c->fd, p, n))
        return 1;
      c->failed = 1;
      return 0;
    }
    memcpy(b + c->bn, p, n);
    c->body = b;
    c->bn += n;
    if (c->bn >= 16 && !hls_is_playlist(c->body, c->bn) && !gz_magic(c))
      return pl_flush(c);
    return 1;
  }
  if (!c->sent)
    return 1;
  if (!send_all(c->fd, p, n)) {
    c->failed = 1;
    return 0;
  }
  return 1;
}
static void pl_send(Conn *c) { /* the playlist, whole, its addresses local */
  size_t n = 0;
  char *plain = gz_magic(c) ? pl_gunzip(c->body, c->bn, &n) : NULL;
  if (plain) {
    free(c->body);
    c->body = plain;
    c->bn = n;
  }
  char *pl = hls_is_playlist(c->body, c->bn) ? hls_rewrite(c->body, c->bn, c->base, port, c->id, &n) : NULL;
  if (!pl) {
    pl_flush(c);
    return;
  }
  char head[3072];
  c->status = 200; /* (a 206 of the whole is said as the whole: its length changed, and so would its range) */
  int k = head_make(c, head, sizeof head, (long long)n);
  c->pl = 0;
  c->sent = 1;
  if (!send_all(c->fd, head, (size_t)k) || !send_all(c->fd, pl, n))
    c->failed = 1;
  free(pl);
  free(c->body);
  c->body = NULL;
}
#if SB_HAS_DTS
/* ---- a file's sound converted for the TV: a local HLS stream ----
   One conversion at a time (the film playing). Its reading goes through one kept-alive range connection with a ring of
   the last 4 MiB read (the demuxer steps back a little now and then); the library itself is loaded on the first
   conversion only. The playlist is the file's keyframes grouped into segments; each segment is made when the TV asks
   for it, on that request's own thread, and written through as it is made. A request arriving while another runs
   stops it (the TV moved on), then takes its place. */
#define RING (4 << 20)
#define RING_BIG (16 << 20)
#define RING_HUGE (48 << 20)
#define NPAR 2 /* the connections a file starts on; a heavy file may add more, up to RP_MAX (core/rdpar.h) */
#define WANT_MIN (2 << 20)
#define WANT_MAX (8 << 20)
/* a file at this rate or more (a UHD remux) is "heavy": it reads ahead on a thread of its own; every other file reads
   as before */
#define HEAVY_MBPS 45
static int start(void);
static double mono_s(void);
/* Reading on, a remux (50+ Mb/s) outruns one connection: NPAR ranges go out at once, each on its own kept-alive
   connection, into a 16 MiB ring (48 MiB from 2 GB). The addon's link is followed once; its final address (the debrid
   server's) is read directly after that, and asked of the addon again only when it stops answering: following the
   link on every read sent the addon several requests a second, and some of them failed (the "HTTP 302" reads).
   Requests grow from 2 MiB to 8 MiB while reading on, within half the ring. TVs under 1.5 GB keep one connection and
   the 4 MiB ring (Firestick rule) */
typedef struct {
  char url[4096];
  char cdn[4096]; /* the link's final address, once followed ("" until then, and after it stopped answering) */
  NetRange *net, *more[RP_MAX - 1];
  long long size;
  unsigned char *ring;
  long long start;
  int len, ringSz, par;
  volatile int *stop;
  int contig;
  long grow; /* the next request's size while reading on */
  double lastResolve; /* when the addon was last asked again */
  int resolves;
  /* for the log: rounds, bytes and seconds since the last line, connections opened before it */
  int sRounds;
  double sBytes, sTime;
  long sConns;
  /* a heavy file's read-ahead: one thread fills the ring while the demuxer and the segment's work run on the bytes
     already in it. lk guards start, len, ring, grow, contig, lastPos and the flags; the thread is the only one that
     fetches once pf is set (set by the reading thread, before it starts) */
  pthread_mutex_t lk;
  pthread_cond_t cv;
  int heavy, pf, pfFail, pfQuit;
  double needMbps; /* a heavy file's own rate (size over length): what its reading is measured against */
  long long lastPos; /* where the demuxer last read up to */
  volatile int *dead; /* the conversion was stopped: the thread ends */
  void (*pfRef)(void *), (*pfUnref)(void *); /* the thread holds the conversion while it runs */
  void *pfUd;
  unsigned csGen; /* the conversion's counters it belongs to (csEpoch when it was made): an older one adds nothing */
} Reader;
/* the conversion's speed in the log (convstat.h): one set of counters, for the one conversion there is. smu is taken
   after a reader's lk, never before it */
static pthread_mutex_t smu = PTHREAD_MUTEX_INITIALIZER;
static ConvStat CS;
static unsigned csEpoch; /* under smu: which conversion CS is counting; a new conversion takes a new number */
static void host_of(const char *u, char *o, size_t n);
static void cv_note(unsigned gen, double rd, double out, double wait, double blocked, int rounds) {
  CsWin w;
  char t[420];
  pthread_mutex_lock(&smu);
  if (gen != csEpoch) { /* a request of an earlier conversion: its measurements are not this one's */
    pthread_mutex_unlock(&smu);
    return;
  }
  int lg = cs_note(&CS, mono_s(), rd, out, wait, blocked, rounds, &w);
  if (lg)
    cs_window_text(&CS, &w, t, sizeof t);
  pthread_mutex_unlock(&smu);
  if (lg)
    fprintf(stderr, "[conv] %s\n", t);
}
static void cv_gauge(Reader *r) { /* the ring's fill and where it reads from; r->lk held */
  long long end = r->start + r->len, ahead = r->pf ? end - r->lastPos : r->len;
  char h[64] = "";
  if (r->cdn[0])
    host_of(r->cdn, h, sizeof h);
  pthread_mutex_lock(&smu);
  if (r->csGen != csEpoch) {
    pthread_mutex_unlock(&smu);
    return;
  }
  CS.ringAheadMiB = (ahead > 0 ? ahead : 0) / 1048576.0;
  CS.ringMiB = r->ringSz / 1048576.0;
  CS.par = r->par;
  snprintf(CS.host, sizeof CS.host, "%s", h);
  pthread_mutex_unlock(&smu);
}
static int ring_put(Reader *r, long long at, const unsigned char *b, int n) { /* appends at = start + len */
  int R = r->ringSz;
  pthread_mutex_lock(&r->lk);
  if (at != r->start + r->len) { /* a seek moved the window while this was on its way: not these bytes */
    pthread_mutex_unlock(&r->lk);
    return 0;
  }
  for (int i = 0; i < n;) {
    int o = (int)((at + i) % R), k = n - i < R - o ? n - i : R - o;
    memcpy(r->ring + o, b + i, k);
    i += k;
  }
  r->len += n;
  if (r->len > R) {
    r->start += r->len - R;
    r->len = R;
  }
  pthread_cond_broadcast(&r->cv);
  pthread_mutex_unlock(&r->lk);
  return n;
}
typedef struct {
  NetRange *net;
  const char *url;
  long long at;
  long want;
  unsigned char *b;
  long g;
  int e, timeoutMs;
} Part;
static void *part_get(void *a) {
  Part *p = a;
  long long total = -1;
  int st = 0;
  p->e = net_range_get(p->net, p->url, p->at, p->want, &p->b, &p->g, &total, &st, p->timeoutMs);
  if (p->e != NR_OK && p->g <= 0)
    p->g = 0;
  return NULL;
}
static void host_of(const char *u, char *o, size_t n) { /* for the log: a debrid address carries its token */
  const char *p = strstr(u, "://");
  p = p ? p + 3 : u;
  size_t k = strcspn(p, "/?#");
  snprintf(o, n, "%.*s", (int)(k < 120 ? k : 120), p);
}
static int rd_timeout(long want) { /* 15 s, and 2 s more for every MiB past the first */
  return 15000 + (int)((want >> 20) > 1 ? ((want >> 20) - 1) * 2000 : 0);
}
static void rd_follow(Reader *r) { /* every handle reads the final address once there is one, the link before that */
  int direct = r->cdn[0] != 0;
  net_range_follow(r->net, !direct);
  for (int k = 0; k < r->par - 1; k++)
    if (r->more[k])
      net_range_follow(r->more[k], !direct);
}
static void rd_resolved(Reader *r) { /* after a good read through the link: its final address, if it moved */
  if (r->cdn[0])
    return;
  const char *e = net_range_url(r->net);
  if (!e[0] || !strcmp(e, r->url) || strstr(e, "://127.0.0.1"))
    return;
  snprintf(r->cdn, sizeof r->cdn, "%s", e);
  char h[128];
  host_of(e, h, sizeof h);
  fprintf(stderr, "[dts] reading from %s directly (the link followed %s)\n", h, r->resolves ? "again" : "once");
}
static void rd_drop(Reader *r, const char *why) { /* the final address stopped answering: ask the addon again */
  char h[128];
  host_of(r->cdn, h, sizeof h);
  fprintf(stderr, "[dts] %s stopped answering (%s): following the link again\n", h, why);
  r->cdn[0] = 0;
  r->resolves++;
  double now = mono_s();
  if (now - r->lastResolve < 5)
    SDL_Delay(1000); /* not more than about one ask a few seconds, whatever fails */
  r->lastResolve = mono_s();
}
/* A round read ahead for a heavy file came in slower than the file plays while the demuxer was running short of film:
   one more connection for the next round (core/rdpar.h). The read-ahead thread's, with lk held */
static void rd_more_par(Reader *r, double bytes, double secs, double ahead) {
  /* ahead: what the demuxer had in hand when the round began, seen under lk just before it (not worked out afterwards:
     with an empty ring the demuxer cannot have read at the file's rate while the round ran) */
  if (ahead < 0)
    ahead = 0;
  int np = rp_next(r->par, bytes, secs, r->needMbps, ahead, (double)r->grow * r->par);
  if (np == r->par || !(r->more[np - 2] || (r->more[np - 2] = net_range_new())))
    return;
  fprintf(stderr,
          "[dts] reading at %.0f Mb/s, the file plays at %.0f and the demuxer had %.1f MiB in hand: %d connections\n",
          bytes * 8 / 1e6 / secs, r->needMbps, ahead / 1048576.0, np);
  r->par = np;
}
static void rd_stats(Reader *r, double bytes, double secs, double ahead) { /* every 40 rounds: speed and connections opened */
  if (r->pf && r->heavy)
    rd_more_par(r, bytes, secs, ahead);
  r->sRounds++;
  r->sBytes += bytes;
  r->sTime += secs;
  if (r->sRounds < 40)
    return;
  long conns = net_range_conns(r->net);
  for (int k = 0; k < r->par - 1; k++)
    if (r->more[k])
      conns += net_range_conns(r->more[k]);
  char h[128] = "the link";
  if (r->cdn[0])
    host_of(r->cdn, h, sizeof h);
  fprintf(stderr,
          "[dts] reading: %d rounds, %.0f MB in %.1f s (%.0f Mb/s), requests of %ld MiB x %d, %ld connections opened, "
          "from %s, link followed %d times\n",
          r->sRounds, r->sBytes / 1048576.0, r->sTime, r->sTime > 0 ? r->sBytes * 8 / 1e6 / r->sTime : 0.0,
          r->grow >> 20, r->par, conns - r->sConns, h, r->resolves + 1);
  r->sConns = conns;
  r->sRounds = 0;
  r->sBytes = r->sTime = 0;
}
/* One round of reading from `at`: the main request on the reader's own connection and, reading on, the next parts
   alongside, each on a connection of its own. What came back is put in the ring in order, up to the first part that
   came short. 1: the main part is in; 0: the end of the file; -1: it failed (or stop was raised). got: the bytes put */
static int rd_fetch(Reader *r, long long at, int want, int reading, volatile int *stop, double *gotOut) {
  int np = reading ? r->par - 1 : 0, started = 0, rv = 1, tmo = rd_timeout(want);
  pthread_t th[RP_MAX];
  Part pt[RP_MAX]; /* reading on: the next parts alongside */
  char pu[4096]; /* the parts' address for this round (the main read may drop r->cdn meanwhile) */
  if (r->size > 0)
    while (np > 0 && at + (long long)want * np >= r->size)
      np--; /* (none past the end) */
  rd_follow(r);
  snprintf(pu, sizeof pu, "%s", r->cdn[0] ? r->cdn : r->url);
  for (int k = 0; k < np; k++) {
    pt[k] = (Part){ r->more[k], pu, at + (long long)want * (k + 1), want, NULL, 0, 0, tmo };
    if (pthread_create(&th[k], NULL, part_get, &pt[k]))
      break;
    started++;
  }
  long gmain = 0;
  for (int tries = 0;; tries++) {
    if (stop && *stop) {
      rv = -1;
      break;
    }
    int direct = r->cdn[0] != 0;
    net_range_follow(r->net, !direct);
    unsigned char *b = NULL;
    long g = 0;
    long long total = -1;
    int st = 0;
    int e = net_range_get(r->net, direct ? r->cdn : r->url, at, want, &b, &g, &total, &st, tmo);
    if (direct && g > 0 && total > 0 && r->size > 0 && total != r->size) {
      free(b); /* the address now serves another file: not this one's bytes */
      rd_drop(r, "another file size");
      continue;
    }
    if (total > 0 && g > 0) {
      pthread_mutex_lock(&r->lk); /* (the demuxer reads it on a 32-bit CPU too: not torn) */
      r->size = total;
      pthread_mutex_unlock(&r->lk);
    } /* only a read that returned range data tells the size: an expired link's redirect
                          answers with a re-auth page whose length is not the file's, and trusting it shrank
                          r->size so every later segment read past it as a false end of file (empty segments
                          to the playlist's end -> the player stops) */
    if (g > 0) {
      if (!direct)
        rd_resolved(r);
      ring_put(r, at, b, (int)g);
      gmain = g;
      free(b);
      break;
    }
    free(b);
    if (e == NR_OK || (r->size > 0 && at >= r->size)) {
      rv = 0;
      break;
    }
    if (direct && e != NR_BUSY && tries < 4) {
      rd_drop(r, net_range_why(r->net)); /* moved, refused or gone: the addon's link again, now, not a wait */
      continue;
    }
    if ((e != NR_NET && e != NR_TIMEOUT && e != NR_BUSY) || tries >= 3) {
      fprintf(stderr, "[dts] read at %lld failed (%d, HTTP %d): %s\n", at, e, st, net_range_why(r->net));
      rv = -1;
      break;
    }
    fprintf(stderr, "[dts] read at %lld, try %d: %s\n", at, tries + 1, net_range_why(r->net));
    SDL_Delay(500u << tries);
  }
  for (int k = 0; k < started; k++)
    pthread_join(th[k], NULL); /* (always: the parts live on this stack) */
  double got = (double)gmain;
  for (int k = 0, gap = rv != 1; k < started; k++) { /* kept in order, up to the first part that came back short */
    if (pt[k].e != NR_OK && pt[k].g <= 0)
      fprintf(stderr, "[dts] part read at %lld failed (%d): %s\n", pt[k].at, pt[k].e, net_range_why(pt[k].net));
    if (!gap && pt[k].g > 0 && ring_put(r, pt[k].at, pt[k].b, (int)pt[k].g)) {
      got += (double)pt[k].g;
      if (pt[k].g < want)
        gap = 1;
    } else
      gap = 1;
    free(pt[k].b);
  }
  *gotOut = got;
  return rv;
}
/* what the next request asks for: it grows from 2 MiB while reading on, within half the ring; a seek starts small
   again */
static void rd_grow(Reader *r) {
  long cap = r->ringSz / (2L * r->par), w = WANT_MIN;
  while (w * 2 <= cap && w * 2 <= WANT_MAX)
    w *= 2;
  r->grow = r->grow * 2 <= w ? r->grow * 2 : w;
}
static int rd_copy(Reader *r, long long pos, unsigned char *buf, int n) { /* from the ring; under lk */
  int k = (int)(r->start + r->len - pos);
  if (k > n)
    k = n;
  for (int i = 0; i < k;) {
    int o = (int)((pos + i) % r->ringSz), m = k - i < r->ringSz - o ? k - i : r->ringSz - o;
    memcpy(buf + i, r->ring + o, m);
    i += m;
  }
  return k;
}
/* a heavy file's thread: fetches the next round whenever the ring has room for it ahead of the demuxer, keeping a
   quarter of the ring behind it for the steps back, and goes on while the demuxer works on what came */
static void *pf_main(void *a) {
  Reader *r = a;
  plat_thread_background(5);
  pthread_mutex_lock(&r->lk);
  while (!r->pfQuit && !*r->dead) {
    long long end = r->start + r->len;
    long want = r->grow;
    long round = want * r->par;
    if (r->pfFail || (r->size > 0 && end >= r->size) ||
        end - r->lastPos + round > r->ringSz - r->ringSz / 4) { /* nothing to do until the demuxer has moved on */
      struct timespec t;
      clock_gettime(CLOCK_REALTIME, &t);
      t.tv_nsec += 200 * 1000000;
      if (t.tv_nsec >= 1000000000) {
        t.tv_sec++;
        t.tv_nsec -= 1000000000;
      }
      pthread_cond_timedwait(&r->cv, &r->lk, &t);
      cv_gauge(r);
      cv_note(r->csGen, 0, 0, 0, 0, 0); /* (a window closes on a quiet ring too) */
      continue;
    }
    double ahead0 = (double)(end - r->lastPos); /* what the demuxer has in hand as the round starts */
    pthread_mutex_unlock(&r->lk);
    double t0 = mono_s(), got = 0;
    int rv = rd_fetch(r, end, (int)want, 1, r->dead, &got);
    pthread_mutex_lock(&r->lk);
    if (rv < 0 && !*r->dead && r->start + r->len == end)
      r->pfFail = 1;
    else if (rv == 0)
      r->pfFail = 0;
    if (rv > 0) {
      rd_stats(r, got, mono_s() - t0, ahead0);
      rd_grow(r);
    }
    cv_gauge(r);
    cv_note(r->csGen, got, 0, 0, 0, rv > 0);
    pthread_cond_broadcast(&r->cv);
  }
  pthread_cond_broadcast(&r->cv);
  pthread_mutex_unlock(&r->lk);
  if (r->pfUnref)
    r->pfUnref(r->pfUd); /* (the last holder of the conversion frees it, this reader with it) */
  return NULL;
}
static void pf_start(Reader *r, long long pos) { /* from the demuxer's thread, between two reads */
  pthread_t t;
  if (r->pfRef)
    r->pfRef(r->pfUd);
  pthread_mutex_lock(&r->lk);
  r->pf = 1;
  r->lastPos = pos;
  pthread_mutex_unlock(&r->lk);
  if (pthread_create(&t, NULL, pf_main, r)) {
    pthread_mutex_lock(&r->lk);
    r->pf = 0;
    r->heavy = 0; /* (no thread: reads as any other file) */
    pthread_mutex_unlock(&r->lk);
    if (r->pfUnref)
      r->pfUnref(r->pfUd);
    return;
  }
  pthread_detach(t);
}
/* the demuxer's side of a heavy file's reading: what is in the ring is copied; what is not is waited for from the
   thread; a position the thread is not heading for is a seek, which moves the window there */
static int rd_read_ahead(Reader *r, long long pos, unsigned char *buf, int n) {
  pthread_mutex_lock(&r->lk);
  int rv = 0;
  for (;;) {
    if (r->size > 0 && pos >= r->size) {
      rv = 0;
      break;
    }
    if (pos >= r->start && pos < r->start + r->len) {
      rv = rd_copy(r, pos, buf, n);
      r->lastPos = pos + rv;
      pthread_cond_broadcast(&r->cv);
      break;
    }
    long long end = r->start + r->len;
    if (!(pos >= end && pos - end < (long long)r->ringSz / 2)) { /* a seek (or a step back out of the ring) */
      r->start = pos;
      r->len = 0;
      r->grow = WANT_MIN;
      r->pfFail = 0;
    }
    r->lastPos = pos;
    if (r->pfFail || (r->stop && *r->stop)) {
      rv = -1;
      r->pfFail = 0; /* (the next read asks again) */
      break;
    }
    pthread_cond_broadcast(&r->cv);
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += 100 * 1000000;
    if (t.tv_nsec >= 1000000000) {
      t.tv_sec++;
      t.tv_nsec -= 1000000000;
    }
    double w0 = mono_s();
    pthread_cond_timedwait(&r->cv, &r->lk, &t);
    cv_note(r->csGen, 0, 0, mono_s() - w0, 0, 0); /* the demuxer is waiting for the source */
  }
  pthread_mutex_unlock(&r->lk);
  return rv;
}
static int rd_read(void *ud, long long pos, unsigned char *buf, int n) {
  Reader *r = ud;
  if (r->pf)
    return rd_read_ahead(r, pos, buf, n);
  if (r->size > 0 && pos >= r->size)
    return 0;
  if (!(pos >= r->start && pos < r->start + r->len)) {
    long long end = r->start + r->len, at = pos;
    if (r->len && pos >= end && pos - end < (1 << 20))
      at = end;
    else {
      r->start = pos;
      r->len = 0;
    } /* a short hop forward reads through */
    int reading = r->contig > 2;
    int want = reading ? (int)r->grow : (512 << 10); /* reading on: larger requests; a seek's first look: a small one */
    double t0 = mono_s(), got = 0;
    int rv = rd_fetch(r, at, want, reading, r->stop, &got);
    if (reading) {
      pthread_mutex_lock(&r->lk);
      cv_gauge(r);
      cv_note(r->csGen, got, 0, mono_s() - t0, 0, rv > 0); /* (the demuxer waited for all of it) */
      pthread_mutex_unlock(&r->lk);
    }
    if (rv != 1)
      return rv;
    r->contig = at == end ? r->contig + 1 : 0;
    if (reading)
      rd_stats(r, got, mono_s() - t0, 0); /* (no read-ahead thread here: ahead is not used) */
    if (!r->contig)
      r->grow = WANT_MIN; /* a seek: small again, then growing */
    else if (reading)
      rd_grow(r);
    if (!(pos >= r->start && pos < r->start + r->len))
      return -1;
    if (r->heavy && r->contig > 2) { /* reading on at a heavy rate: from here a thread reads ahead */
      pf_start(r, pos);
      if (r->pf)
        return rd_read_ahead(r, pos, buf, n);
    }
  }
  pthread_mutex_lock(&r->lk);
  int k = rd_copy(r, pos, buf, n);
  pthread_mutex_unlock(&r->lk);
  return k;
}
static const sbd_api *D;
static int dTried;
static int dts_load(void) { /* the converter library, beside the app */
  if (D)
    return 1;
  if (dTried)
    return 0;
  dTried = 1;
  char *base = SDL_GetBasePath(), p[1200];
  snprintf(p, sizeof p, "%slibsbdts" SB_DL_SUFFIX, base ? base : "");
  SDL_free(base);
  void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
  if (!h) {
    fprintf(stderr, "[dts] no converter library: %s\n", dlerror());
    return 0;
  }
  const sbd_api *(*get)(void) = (const sbd_api *(*)(void))dlsym(h, "sbd_get");
  if (!get || !get() || get()->api() != SBD_API_VERSION) {
    fprintf(stderr, "[dts] the converter library does not match\n");
    return 0;
  }
  D = get();
  fprintf(stderr, "[dts] converter %s\n", D->version());
  return 1;
}
int hls_conv_available(void) {
  if (D)
    return 1;
  char *base = SDL_GetBasePath(), p[1200];
  snprintf(p, sizeof p, "%slibsbdts" SB_DL_SUFFIX, base ? base : "");
  SDL_free(base);
  return access(p, R_OK) == 0;
}
static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
static int rss_mb(void) {
#ifdef __APPLE__
  struct rusage u;
  getrusage(RUSAGE_SELF, &u);
  return (int)(u.ru_maxrss >> 20); /* (the peak, on the Mac) */
#else
  FILE *f = fopen("/proc/self/statm", "r");
  long a = 0, b = 0;
  if (f) {
    if (fscanf(f, "%ld %ld", &a, &b) != 2)
      b = 0;
    fclose(f);
  }
  return (int)(b * (sysconf(_SC_PAGESIZE) / 1024) / 1024);
#endif
}
typedef struct Conv {
  unsigned id;
  int ord, flags, state, refs, running, continuous;
  volatile int stop, dead;
  char err[160];
  Reader rd;
  SbdSrc *src;
  sbd_info info;
  pthread_mutex_t runMu;
  double t0;
} Conv;
static Conv *conv;
static unsigned convN; /* the current one, under mu */
static void
conv_unref(Conv *c) { /* the last holder frees it (the run in progress, the opening thread, the current slot) */
  pthread_mutex_lock(&mu);
  int last = --c->refs == 0;
  pthread_mutex_unlock(&mu);
  if (!last)
    return;
  if (c->src)
    D->close(c->src);
  net_range_free(c->rd.net);
  for (int k = 0; k < RP_MAX - 1; k++)
    if (c->rd.more[k])
      net_range_free(c->rd.more[k]);
  free(c->rd.ring);
  pthread_mutex_destroy(&c->runMu);
  pthread_mutex_destroy(&c->rd.lk);
  pthread_cond_destroy(&c->rd.cv);
  free(c);
}
static void conv_ref_cb(void *c) {
  pthread_mutex_lock(&mu);
  ((Conv *)c)->refs++;
  pthread_mutex_unlock(&mu);
}
static void conv_unref_cb(void *c) {
  conv_unref(c);
}
static Conv *conv_get(unsigned id) {
  pthread_mutex_lock(&mu);
  Conv *c = conv && conv->id == id ? conv : NULL;
  if (c)
    c->refs++;
  pthread_mutex_unlock(&mu);
  return c;
}
/* A heavy file (a UHD remux: HEAVY_MBPS or more) gets what a remux needs, and every other file is left as it was: a
   ring of 16 MiB (48 from 2 GB) and two connections whatever the TV's memory (a TV under 1.5 GB had one connection
   and 4 MiB, which a remux outruns: every segment late), and a thread that reads ahead (rd_read_ahead). The file's
   rate is known once it is opened (its size over its length); the ring is replaced before any segment is read */
static void conv_tune(Conv *c, const SbdSrc *s, int mb) {
  const sbd_info *i = D->info((SbdSrc *)s);
  double mbps = c->rd.size > 0 && i->dur > 0 ? (double)c->rd.size * 8 / 1e6 / i->dur : 0;
  if (mbps < HEAVY_MBPS)
    return;
  int ring = mb >= 2000 ? RING_HUGE : RING_BIG;
  unsigned char *nr = c->rd.ringSz == ring ? NULL : malloc(ring);
  if (c->rd.ringSz != ring && !nr)
    return;
  NetRange *more[NPAR - 1] = { 0 };
  for (int k = 0; k < NPAR - 1; k++)
    if (!(more[k] = c->rd.more[k] ? c->rd.more[k] : net_range_new())) {
      free(nr);
      return; /* (what was made stays with the reader, and is freed with it) */
    }
  pthread_mutex_lock(&c->rd.lk);
  if (nr) {
    free(c->rd.ring);
    c->rd.ring = nr;
    c->rd.ringSz = ring;
  }
  for (int k = 0; k < NPAR - 1; k++)
    c->rd.more[k] = more[k];
  c->rd.par = NPAR;
  c->rd.start = 0;
  c->rd.len = 0;
  c->rd.contig = 0;
  c->rd.grow = WANT_MIN;
  c->rd.heavy = 1;
  c->rd.needMbps = mbps;
  pthread_mutex_unlock(&c->rd.lk);
  fprintf(stderr, "[dts] a heavy file (%.0f Mb/s): reads ahead, %d connections, a ring of %d MiB\n", mbps, c->rd.par,
          c->rd.ringSz >> 20);
}
static void *conv_open(void *a) {
  plat_thread_background(5);
  Conv *c = a;
  char err[160] = "";
  SbdSrc *s = NULL;
  int mb = plat_mem_total_mb(), big = mb >= 1500;
  c->rd.ringSz = mb >= 2000 ? RING_HUGE : big ? RING_BIG : RING;
  c->rd.grow = WANT_MIN;
  c->rd.par = 1;
  net_range_info();
  c->rd.net = net_range_new();
  c->rd.ring = malloc(c->rd.ringSz);
  c->rd.stop = &c->dead;
  if (big) {
    c->rd.par = NPAR;
    for (int k = 0; k < NPAR - 1; k++)
      if (!(c->rd.more[k] = net_range_new()))
        c->rd.par = 1;
  }
  if (!c->rd.net || !c->rd.ring)
    snprintf(err, sizeof err, "out of memory");
  else if (!dts_load())
    snprintf(err, sizeof err, "no converter library");
  else {
    unsigned char b1;
    if (rd_read(&c->rd, 0, &b1, 1) < 1)
      snprintf(err, sizeof err, "the file can't be read"); /* (its first bytes, and its size with them) */
    else
      s = D->open(rd_read, &c->rd, c->rd.size, c->ord, c->flags, 2.0, &c->dead, err, sizeof err);
  }
  if (s)
    conv_tune(c, s, mb);
  if (s) {
    const sbd_info *si = D->info(s);
    pthread_mutex_lock(&smu);
    if (c->rd.csGen == csEpoch)
      CS.needMbps = c->rd.size > 0 && si->dur > 0 ? (double)c->rd.size * 8 / 1e6 / si->dur : 0;
    pthread_mutex_unlock(&smu);
  }
  pthread_mutex_lock(&mu);
  if (s) {
    c->src = s;
    c->info = *D->info(s);
    c->state = 1;
  } else {
    c->state = -1;
    snprintf(c->err, sizeof c->err, "%s", err[0] ? err : "failed");
  }
  pthread_mutex_unlock(&mu);
  if (s)
    fprintf(
        stderr,
        "[dts] path: converted, %s (%s %dx%d, %d %s), %d segments of %.0f s, opened in %.1f s, %d MB; the TV has %d MB, "
        "reading on %d connection(s) into %d MiB%s\n",
        c->info.path, c->info.vcodec, c->info.width, c->info.height, c->info.inCh, c->info.acodec, c->info.nseg,
        c->info.dur, mono_s() - c->t0, rss_mb(), mb, c->rd.par, c->rd.ringSz >> 20,
        c->rd.heavy ? ", ahead of the demuxer" : "");
  else
    fprintf(stderr, "[dts] the converter can't take this file: %s\n", c->err);
  conv_unref(c);
  return NULL;
}
void hls_conv_start(const char *url, int audioOrd, int flags) {
  hls_conv_stop();
  Conv *c = calloc(1, sizeof *c);
  if (!c)
    return;
  snprintf(c->rd.url, sizeof c->rd.url, "%s", url);
  c->rd.size = -1;
  c->running = -100;
  c->ord = audioOrd;
  c->continuous = (flags & HC_CONTINUOUS) != 0;
  c->flags = (flags & HC_NOINDEX ? SBD_NOINDEX : 0) | (flags & HC_DV81 ? SBD_DV81 : 0) |
             (flags & HC_COPYAUDIO ? SBD_COPYAUDIO : 0);
  c->refs = 2;
  c->t0 = mono_s();
  pthread_mutex_init(&c->runMu, NULL);
  pthread_mutex_init(&c->rd.lk, NULL);
  pthread_cond_init(&c->rd.cv, NULL);
  c->rd.dead = &c->dead;
  pthread_mutex_lock(&smu);
  cs_reset(&CS);
  c->rd.csGen = ++csEpoch; /* (before any thread of this conversion runs) */
  pthread_mutex_unlock(&smu);
  c->rd.pfRef = conv_ref_cb;
  c->rd.pfUnref = conv_unref_cb;
  c->rd.pfUd = c;
  if (!start()) {
    c->state = -1;
    snprintf(c->err, sizeof c->err, "no local server");
  }
  pthread_mutex_lock(&mu);
  c->id = ++convN;
  conv = c;
  pthread_mutex_unlock(&mu);
  if (c->state < 0) {
    conv_unref(c);
    return;
  }
  pthread_t t;
  if (pthread_create(&t, NULL, conv_open, c)) {
    c->state = -1;
    snprintf(c->err, sizeof c->err, "thread");
    conv_unref(c);
    return;
  }
  pthread_detach(t);
}
int hls_conv_poll(char *url, size_t cap, char *why, size_t whyCap, HlsConvInfo *info) {
  pthread_mutex_lock(&mu);
  Conv *c = conv;
  int st = c ? c->state : -1;
  if (c && st > 0) {
    if (c->info.indexed && !c->continuous)
      snprintf(url, cap, "http://127.0.0.1:%d/h/%u/index.m3u8", port, c->id);
    else
      snprintf(url, cap, "http://127.0.0.1:%d/h/%u/all.ts", port, c->id);
    if (info) {
      memset(info, 0, sizeof *info);
      info->indexed = c->info.indexed;
      info->continuous = !c->info.indexed || c->continuous;
      info->dur = c->info.dur;
      info->outCh = c->info.outCh;
      info->dvIn = c->info.dvIn;
      info->dvOut = c->info.dvOut;
      snprintf(info->vcodec, sizeof info->vcodec, "%s", c->info.vcodec);
      snprintf(info->path, sizeof info->path, "%s", c->info.path);
    }
  }
  if (st < 0 && why)
    snprintf(why, whyCap, "%s", c ? c->err : "none");
  pthread_mutex_unlock(&mu);
  return st;
}
void hls_conv_stop(void) {
  pthread_mutex_lock(&mu);
  Conv *c = conv;
  conv = NULL;
  if (c) {
    c->dead = 1;
    c->stop = 1;
  }
  pthread_mutex_unlock(&mu);
  if (c) {
    char sm[420];
    pthread_mutex_lock(&smu);
    if (c->rd.csGen == csEpoch)
      cs_summary(&CS, mono_s(), sm, sizeof sm);
    else
      snprintf(sm, sizeof sm, "(the counters belong to a newer conversion)");
    pthread_mutex_unlock(&smu);
    fprintf(stderr, "[dts] conversion ended (%d MB)\n[conv] over the whole conversion: %s\n", rss_mb(), sm);
    conv_unref(c);
  }
}
int hls_conv_state(char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  int on = conv && conv->state > 0;
  unsigned gen = on ? conv->rd.csGen : 0;
  pthread_mutex_unlock(&mu);
  if (!on)
    return 0;
  pthread_mutex_lock(&smu);
  if (gen != csEpoch) { /* a newer conversion has already started: nothing of this one to say */
    pthread_mutex_unlock(&smu);
    return 0;
  }
  cs_state(&CS, mono_s(), out, cap);
  pthread_mutex_unlock(&smu);
  return 1;
}
/* send_all that gives up once *stop is set: a run whose TV connection is full (a player that opened the next request
   and stopped reading this one) would otherwise wait in send() for ever, holding runMu, and the seek that asked it to
   stop would wait behind it. A paused player still only waits: nothing ends a write but the stop or a closed socket */
static int send_stoppable(int fd, const void *p, size_t n, volatile int *stop) {
  int fl = fcntl(fd, F_GETFL);
  if (fl >= 0 && !(fl & O_NONBLOCK))
    fcntl(fd, F_SETFL, fl | O_NONBLOCK); /* (the connection is this run's alone from here to its close) */
  const char *c = p;
  while (n) {
    if (stop && *stop)
      return 0;
    ssize_t k = send(fd, c, n, MSG_NOSIGNAL);
    if (k > 0) {
      c += k;
      n -= (size_t)k;
      continue;
    }
    if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
      return 0;
    struct pollfd pf = { fd, POLLOUT, 0 };
    if (poll(&pf, 1, 250) < 0 && errno != EINTR)
      return 0;
  }
  return 1;
}
static int chunk_out(int fd, const unsigned char *p, int n, volatile int *stop) {
  char h[16];
  int hl = snprintf(h, sizeof h, "%x\r\n", n);
  return !n || (send_stoppable(fd, h, (size_t)hl, stop) && send_stoppable(fd, p, (size_t)n, stop) &&
                send_stoppable(fd, "\r\n", 2, stop));
}
/* Dolby Vision profile 8 sent as HDR10 (the maintainer's choice for converted streams: the HDR10 base layer, no Dolby
   Vision switch on the TV's side). The converter labels the stream in each PMT (a "DOVI" registration and the 0xB0
   configuration in the HEVC entry); those two tags become private ones the TV ignores, lengths kept, the CRC again. The
   packets go out whole (a 188-byte tail is held) */
typedef struct {
  int fd, strip;
  unsigned char carry[188];
  int cl;
  double blocked; /* seconds the writes to the TV took (its connection full), for this run */
  unsigned csGen; /* the conversion's counters this run adds to */
  volatile int *stop; /* the run's stop: a write blocked on a full connection ends when it is set */
} Wr;
static uint32_t crc32_ts(const unsigned char *p, int n) {
  uint32_t c = 0xFFFFFFFFu;
  while (n--) {
    c ^= (uint32_t)*p++ << 24;
    for (int i = 0; i < 8; i++)
      c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7u : c << 1;
  }
  return c;
}
static void pmt_undv(unsigned char *t) {
  if (t[0] != 0x47 || !(t[1] & 0x40) || (((t[1] & 0x1f) << 8) | t[2]) != 0x1000 || (t[3] & 0x30) != 0x10)
    return;
  unsigned char *sec = t + 5 + t[4];
  if (sec + 12 > t + 188 || sec[0] != 0x02)
    return;
  int sl = ((sec[1] & 0x0f) << 8) | sec[2], end = 3 + sl, hit = 0;
  if (sec + end > t + 188 || sl < 13)
    return;
  int pil = ((sec[10] & 0x0f) << 8) | sec[11], at = 12 + pil;
  while (at + 5 <= end - 4) {
    int eil = ((sec[at + 3] & 0x0f) << 8) | sec[at + 4], de = at + 5 + eil;
    if (de > end - 4)
      return;
    if (sec[at] == 0x24)
      for (int i = at + 5; i + 1 < de && i + 2 + sec[i + 1] <= de; i += 2 + sec[i + 1]) {
        if (sec[i] == 0xB0) {
          sec[i] = 0xF0;
          hit = 1;
        } else if (sec[i] == 0x05 && sec[i + 1] >= 4 && !memcmp(sec + i + 2, "DOVI", 4)) {
          sec[i] = 0xF1;
          hit = 1;
        }
      }
    at = de;
  }
  if (hit) {
    uint32_t c = crc32_ts(sec, end - 4);
    sec[end - 4] = (unsigned char)(c >> 24);
    sec[end - 3] = (unsigned char)(c >> 16);
    sec[end - 2] = (unsigned char)(c >> 8);
    sec[end - 1] = (unsigned char)c;
  }
}
static int fd_write_raw(Wr *w, const unsigned char *p, int n) {
  if (!w->strip)
    return chunk_out(w->fd, p, n, w->stop) ? n : -1;
  unsigned char *b = malloc((size_t)n + 188);
  if (!b)
    return -1;
  memcpy(b, w->carry, (size_t)w->cl);
  memcpy(b + w->cl, p, (size_t)n);
  int all = w->cl + n, whole = all - all % 188;
  for (int o = 0; o < whole; o += 188)
    pmt_undv(b + o);
  int ok = chunk_out(w->fd, b, whole, w->stop);
  w->cl = all - whole;
  memcpy(w->carry, b + whole, (size_t)w->cl);
  free(b);
  return ok ? n : -1;
}
static int fd_write(void *ud, const unsigned char *p, int n) { /* (timed: a full TV connection is a wait in the log) */
  Wr *w = ud;
  double t0 = mono_s();
  int r = fd_write_raw(w, p, n);
  double dt = mono_s() - t0;
  w->blocked += dt;
  cv_note(w->csGen, 0, r > 0 ? r : 0, 0, dt, 0);
  return r;
}
static void conv_serve(int fd, unsigned id, const char *path, int head) {
  Conv *c = conv_get(id);
  int seg = -1;
  double from = 0;
  const char *nm = strchr(path + 3, '/');
  if (!c || c->state <= 0 || !nm) {
    const char *b = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send_all(fd, b, strlen(b));
    if (c)
      conv_unref(c);
    return;
  }
  nm++;
  if (!strncmp(nm, "index.m3u8", 10)) { /* the keyframe index as a VOD playlist */
    int n = c->info.nseg;
    size_t cap = 256 + (size_t)n * 40;
    char *pl = malloc(cap);
    size_t k = 0;
    double mx = 1;
    for (int i = 0; i < n; i++) {
      double d = D->seg_dur(c->src, i);
      if (d > mx)
        mx = d;
    }
    k += snprintf(
        pl + k, cap - k,
        "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:%d\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n",
        (int)ceil(mx));
    for (int i = 0; i < n && k < cap; i++)
      k += snprintf(pl + k, cap - k, "#EXTINF:%.3f,\n%d.ts\n", D->seg_dur(c->src, i), i);
    if (k < cap)
      k += snprintf(pl + k, cap - k, "#EXT-X-ENDLIST\n");
    char h[200];
    int hl = snprintf(
        h, sizeof h,
        "HTTP/1.1 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
        k);
    send_all(fd, h, (size_t)hl);
    if (!head)
      send_all(fd, pl, k);
    free(pl);
    conv_unref(c);
    return;
  }
  if (sscanf(nm, "%d.ts", &seg) != 1) {
    seg = -1;
    const char *t = strstr(nm, "t=");
    from = t ? atof(t + 2) : 0;
    if (strncmp(nm, "all.ts", 6)) {
      conv_unref(c);
      return;
    }
  }
  if (seg >= c->info.nseg || (seg >= 0 && !c->info.indexed)) {
    const char *b = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send_all(fd, b, strlen(b));
    conv_unref(c);
    return;
  }
  /* the length is not known before the segment is made: sent in chunks, the last one saying it is complete */
  const char *h =
      "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nCache-Control: no-cache\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n";
  if (head) {
    send_all(fd, h, strlen(h));
    conv_unref(c);
    return;
  }
  /* the segment after the one being made waits for it (players fetch the next one ahead) and then continues it; any
     other stops the run in progress (a seek, or the same segment asked again) */
  /* (the head goes out at once: a player opening the next segment while still reading this one waits for it, and this
     one's run would wait for that player) */
  if (!send_all(fd, h, strlen(h))) {
    conv_unref(c);
    return;
  }
  pthread_mutex_lock(&mu);
  int follows = seg >= 0 && c->running >= 0 && seg == c->running + 1;
  if (!follows)
    c->stop = 1;
  pthread_mutex_unlock(&mu);
  pthread_mutex_lock(&c->runMu);
  pthread_mutex_lock(&mu); /* (with hls_conv_stop's: a stop after this is seen by the run, one before it ends here) */
  int ended = c->dead;
  c->stop = ended;
  if (!ended)
    c->running = seg;
  pthread_mutex_unlock(&mu);
  if (ended) { /* the conversion was stopped (the film went back to the original stream): no run */
    pthread_mutex_unlock(&c->runMu);
    conv_unref(c);
    return;
  }
  {
    sbd_stats st;
    char err[160] = "";
    c->rd.stop = &c->stop;
    /* (profile 8 in and out: sent as HDR10) */
    Wr w = { fd, c->info.dvIn == 8 && c->info.dvOut == 8, { 0 }, 0, 0, c->rd.csGen, &c->stop };
    double ask = mono_s(), gap = -1; /* the TV's request came gap s after the last segment ended (-1: none before) */
    pthread_mutex_lock(&smu);
    if (c->rd.csGen == csEpoch) {
      if (CS.lastEnd > 0)
        gap = ask - CS.lastEnd;
      CS.runSeg = seg;
      CS.runT0 = ask;
    }
    pthread_mutex_unlock(&smu);
    int r = D->run(c->src, seg, from, fd_write, &w, &c->stop, &st, err, sizeof err);
    double segDur = seg >= 0 ? D->seg_dur(c->src, seg) : 0;
    double rt = 0;
    int segs = 0; /* what CS said about this conversion, read in the same lock that changed it */
    char sm[400] = "";
    pthread_mutex_lock(&smu);
    if (c->rd.csGen == csEpoch) {
      rt = r == 0 ? cs_seg_done(&CS, mono_s(), segDur, st.wall, st.cpu, st.readWait, w.blocked) : 0;
      if (r != 0)
        CS.runSeg = -1;
      segs = CS.segs;
      if (segs % 30 == 0 && r == 0 && seg >= 0)
        cs_summary(&CS, mono_s(), sm, sizeof sm);
    }
    pthread_mutex_unlock(&smu);
    if (r == 0) {
      chunk_out(fd, w.carry, w.cl, NULL);
      send_stoppable(fd, "0\r\n\r\n", 5, NULL);
    } /* (a run cut short ends without it: the player sees it incomplete) */
    c->rd.stop = &c->dead;
    if (seg < 0)
      fprintf(stderr, "[dts] stream from %.0f s: %s, %.1f MB, cpu %.1f s over %.0f s\n", from,
              r == 0    ? "to the end"
              : r == -2 ? "stopped"
                        : err,
              st.bytes / 1048576.0, st.cpu, st.wall);
    else if (r != 0 || st.fresh || segs <= 12 || (rt > 0 && rt < CS_SLOW_RT) || segs % 30 == 0) {
      /* (the first dozen, every seek, every failure, every slow one and one in thirty: the log's last 400 lines are
         what Share logs keeps) */
      fprintf(
          stderr,
          "[dts] segment %d%s: %.1f-%.1f s, %s, %.0f KB, %.1fx real time%s: wall %.0f ms = cpu %.0f + source %.0f + "
          "TV connection %.0f + other %.0f, queue %.1f MB, %d MB; the TV asked %s%.1f s after the last ended\n",
          seg, st.fresh ? " (seek)" : "", D->seg_start(c->src, seg), D->seg_start(c->src, seg) + segDur,
          r == 0    ? "done"
          : r == -2 ? "stopped"
                    : err,
          st.bytes / 1024.0, rt, rt > 0 && rt < CS_SLOW_RT ? " (TOO SLOW)" : "", st.wall * 1000, st.cpu * 1000,
          st.readWait * 1000, w.blocked * 1000, cs_other(st.wall, st.cpu, st.readWait, w.blocked) * 1000,
          st.peakQueue / 1048576.0, rss_mb(), gap < 0 ? "(first) " : "", gap < 0 ? 0.0 : gap);
      if (sm[0])
        fprintf(stderr, "[conv] so far: %s\n", sm);
    }
    if (st.rpuBad || (seg <= 0 && st.rpuOk))
      fprintf(stderr, "[dv] segment %d: %ld RPUs converted, %ld left out, %ld enhancement-layer units dropped\n", seg,
              st.rpuOk, st.rpuBad, st.elDropped);
  }
  pthread_mutex_lock(&mu);
  c->running = -100;
  pthread_mutex_unlock(&mu);
  pthread_mutex_unlock(&c->runMu);
  conv_unref(c);
}
#endif

static int send_fd(void *ctx, const void *p, size_t n) {
  return send_all(*(int *)ctx, p, n);
}
/* a Debrid / TorBox film: answered from what is read ahead of it (core/dcache.c). 0: passed on as any other */
static int read_ahead(int fd, const Ent *e, const char *range, int head) {
  if (!e->cacheMode || (e->cacheMode == HPROXY_CACHE_PERSISTENT &&
                        e->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE)))
    return 0;
  DcOpen o;
  memset(&o, 0, sizeof o);
  o.url = e->url;
  o.req = e->req;
  o.resp = e->resp;
  cache_base_key(e, o.key);
  if (e->cacheMode != HPROXY_CACHE_MEMORY) {
    char hex[65];
    for (int i = 0; i < 32; i++)
      snprintf(hex + i * 2, 3, "%02x", o.key[i]);
    if (snprintf(o.dir, sizeof o.dir, "%s/%s", e->cacheDir, hex) >= (int)sizeof o.dir)
      o.dir[0] = 0;
  }
  o.minTotal = e->minTotal;
  o.cap = e->cap;
  o.room = cache_room;
  o.opened = cache_reader_enter;
  o.closed = cache_reader_leave;
  return dc_serve(fd, &o, range, head);
}
/* what a stream is asked with: the addon's headers, and the player's Range. A coding the addon's headers accept is left
   out: the player is given the bytes as they come, and is not told that they are packed */
static void req_headers(const char *own, const char *req, char *out, size_t cap) {
  size_t n = 0;
  out[0] = 0;
  for (const char *p = own; *p;) {
    size_t l = strcspn(p, "\n");
    int enc = !strncasecmp(p, "accept-encoding:", 16);
    n += (size_t)snprintf(out + n, cap - n, "%.*s\n", enc ? 25 : (int)l, enc ? "Accept-Encoding: identity" : p);
    p += l + (p[l] == '\n');
    if (n >= cap)
      return;
  }
  const char *rg = strcasestr(req, "\r\nrange:");
  if (rg) {
    rg += 8;
    while (*rg == ' ')
      rg++;
    size_t l = strcspn(rg, "\r\n");
    snprintf(out + n, cap - n, "Range: %.*s\n", (int)(l < 200 ? l : 200), rg);
  }
}
static void *serve(void *a) {
  plat_thread_background(5);
  int fd = (int)(intptr_t)a;
  char req[8192];
  size_t got = 0;
  while (got < sizeof req - 1) {
    ssize_t k = recv(fd, req + got, sizeof req - 1 - got, 0);
    if (k <= 0)
      break;
    got += (size_t)k;
    req[got] = 0;
    if (strstr(req, "\r\n\r\n"))
      break;
  }
  req[got] = 0;
  char method[8] = "", path[4400] = "", sub[4096] = "";
  unsigned id = 0;
#if SB_HAS_DTS
  if (sscanf(req, "%7s %4399s", method, path) == 2 && sscanf(path, "/h/%u/", &id) == 1) {
    conv_serve(fd, id, path, !strcmp(method, "HEAD"));
    close(fd);
    return NULL;
  }
#else
  (void)sscanf(req, "%7s %4399s", method, path);
#endif
  if (!strncmp(path, "/n/", 3)) { /* a Usenet stream (core/usenet.c) */
    usenet_serve(req, send_fd, &fd);
    close(fd);
    return NULL;
  }
#if SB_HAS_FILES
  if (!strncmp(path, "/f/", 3)) { /* a file on this device (core/localfiles.c) */
    lf_serve(req, send_fd, &fd);
    close(fd);
    return NULL;
  }
#endif
  /* /s/<id>/: the stream itself; /u/<id>/<hex>/: an address in its playlist, asked with its request headers */
  if (sscanf(path, "/s/%u", &id) == 1 || hls_local_parse(path, &id, sub, sizeof sub)) {
    Ent e;
    int found = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < NENT; i++)
      if (ents[i].id == id) {
        if (!ents[i].jar)
          ents[i].jar = net_jar_new(ents[i].url, ents[i].req);
        e = ents[i];
        net_jar_ref(e.jar);
        found = 1;
      }
    pthread_mutex_unlock(&mu);
    if (found && sub[0]) {
      if (!hls_same_origin(e.url, sub))
        hls_strip_creds(e.req); /* (another server than the stream's: not the addon's login for this one) */
      snprintf(e.url, sizeof e.url, "%s", sub);
      e.resp[0] = 0; /* (the addon's response headers are the stream's own) */
      e.cacheMode = HPROXY_CACHE_OFF; /* (the cache's identity is the stream's: its segments would all share one entry) */
    }
    if (found) {
      char hdrs[SB_HDRS_MAX + 256], range[256] = "";
      req_headers(e.req, req, hdrs, sizeof hdrs);
      const char *rg = strcasestr(req, "\r\nrange:");
      if (rg) {
        rg += 8;
        rg += strspn(rg, " \t");
        snprintf(range, sizeof range, "%.*s", (int)strcspn(rg, "\r\n"), rg);
      }
      int head = !strcmp(method, "HEAD");
      if (read_ahead(fd, &e, range, head)) {
        net_jar_unref(e.jar);
        close(fd);
        return NULL;
      }
      Conn c;
      memset(&c, 0, sizeof c);
      c.fd = fd;
      c.e = &e;
      c.head = head;
      c.id = id;
      snprintf(c.base, sizeof c.base, "%s", e.url);
      int st = net_pipe_jar(e.url, hdrs, c.head, on_hdr, on_body, &c, 60, e.jar);
      net_jar_unref(e.jar);
      if (c.pl && !c.failed && (st == 200 || st == 206))
        pl_send(&c); /* (one cut short is not sent: the player asks again) */
      free(c.body);
      if (!c.sent) {
        char b[128];
        int k = snprintf(b, sizeof b, "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        send_all(fd, b, (size_t)k);
        fprintf(stderr, "[hproxy] the source failed (HTTP %d)\n", st);
      }
    } else {
      const char *b = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      send_all(fd, b, strlen(b));
    }
  }
  close(fd);
  return NULL;
}
/* listening on this device only, on port p (0: any free one); port: the one it got */
static int listen_local(int p) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0)
    return -1;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons((unsigned short)p);
#ifndef _WIN32 /* (there it would let another program take the port) */
  /* its last connections may still be closing when it is opened again, and Linux wants this on the first one too */
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
  socklen_t al = sizeof a;
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 16) || getsockname(s, (struct sockaddr *)&a, &al)) {
    close(s);
    return -1;
  }
  port = ntohs(a.sin_port);
  return s;
}
static void *accept_loop(void *a) {
  (void)a;
  plat_thread_background(5);
  for (int ls = lsock, bad = 0;;) {
    int fd = accept(ls, NULL, NULL);
    if (fd < 0) {
      int e = errno;
      if (e != EINTR)
        SDL_Delay(50); /* (out of descriptors: the error repeats at once, and this loop would take a whole core) */
      if (!sock_gone(ls, e, &bad))
        continue;
      if (ls >= 0)
        close(ls);
      ls = listen_local(port);
      if (ls < 0)
        ls = listen_local(0); /* (taken meanwhile: what plays now is lost, the next film is not) */
      if (ls >= 0) { /* (else again in a moment; lsock stays set: this thread is the server) */
        lsock = ls;
        fprintf(stderr, "[hproxy] the system had closed it: on 127.0.0.1:%d again\n", port);
      }
      continue;
    }
    bad = 0;
    { /* the request itself must come soon: a connection that never sends one would keep a thread and its socket */
      struct timeval tv = { 10, 0 };
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    pthread_t t;
    if (pthread_create(&t, NULL, serve, (void *)(intptr_t)fd))
      close(fd);
    else
      pthread_detach(t);
  }
  return NULL;
}
static int start_locked(void);
static int start(void) { /* (the main thread and the Usenet and conversion threads may each be first) */
  static pthread_mutex_t startMu = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&startMu);
  int r = start_locked();
  pthread_mutex_unlock(&startMu);
  return r;
}
static int start_locked(void) {
  if (lsock >= 0)
    return 1;
  int s = listen_local(0);
  if (s < 0)
    return 0;
  unsigned char k[16];
  if (plat_random(k, sizeof k)) /* (without it a playlist is passed on as it came) */
    hls_set_key(k);
  lsock = s;
  pthread_t t;
  if (pthread_create(&t, NULL, accept_loop, NULL)) {
    close(s);
    lsock = -1;
    return 0;
  }
  pthread_detach(t);
  fprintf(stderr, "[hproxy] on 127.0.0.1:%d\n", port);
  return 1;
}
int hproxy_base(char *out, size_t cap) {
  if (!start())
    return 0;
  snprintf(out, cap, "http://127.0.0.1:%d", port);
  return 1;
}
void hproxy_player_closed(void) {
  pthread_mutex_lock(&mu);
  for (int i = 0; i < NENT; i++) {
    net_jar_unref(ents[i].jar);
    ents[i].jar = NULL;
  }
  pthread_mutex_unlock(&mu);
}
int hproxy_url_ex(const char *url, const char *req, const char *resp, int cacheMode, const char *cacheIdentity,
                  double size, char *out, size_t cap) {
  if (!url || !out || !cap)
    return 0;
  if (cacheMode < HPROXY_CACHE_OFF || cacheMode > HPROXY_CACHE_MEMORY)
    cacheMode = HPROXY_CACHE_OFF;
  if (!start()) {
    snprintf(out, cap, "%s", url);
    return 0;
  }
  char cacheDir[1024] = "";
  pthread_mutex_lock(&mu);
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE))
    cacheMode = HPROXY_CACHE_OFF;
  if (cacheMode && cacheMode != HPROXY_CACHE_MEMORY && !cache_dir_for_mode_locked(cacheMode, cacheDir, sizeof cacheDir))
    cacheMode = HPROXY_CACHE_MEMORY; /* (the drive can't be written: the film is still read ahead) */
  uint64_t capB = CACHE_TEMP_MAX;
  if (cacheMode == HPROXY_CACHE_PERSISTENT) {
    char k[128];
    snprintf(k, sizeof k, "debridCacheMax_%s", sessionDriveId);
    int gb = atoi(store_get(k, "20"));
    capB = gb > 0 ? (uint64_t)gb << HPROXY_GB : 0;
  }
  Ent *e = NULL;
  for (int i = 0; i < NENT; i++)
    if (ents[i].id && ents[i].cacheMode == cacheMode && !strcmp(ents[i].url, url) &&
        !strcmp(ents[i].req, req ? req : "") && !strcmp(ents[i].resp, resp ? resp : "") &&
        !strcmp(ents[i].cacheIdentity, cacheIdentity ? cacheIdentity : ""))
      e = &ents[i];
  if (!e) {
    e = &ents[entAt];
    entAt = (entAt + 1) % NENT;
    net_jar_unref(e->jar); /* (the stream it had is the one before eight others) */
    memset(e, 0, sizeof *e);
    e->id = nextId++;
    snprintf(e->url, sizeof e->url, "%s", url);
    snprintf(e->req, sizeof e->req, "%s", req ? req : "");
    snprintf(e->resp, sizeof e->resp, "%s", resp ? resp : "");
    snprintf(e->cacheIdentity, sizeof e->cacheIdentity, "%s", cacheIdentity ? cacheIdentity : "");
  }
  e->minTotal = size > 0 && size < 1e15 ? (uint64_t)(size / 2) : 0; /* (half: an addon may round it) */
  e->cacheMode = cacheMode;
  e->cap = capB;
  e->cacheGeneration = cacheMode == HPROXY_CACHE_PERSISTENT
                           ? __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE)
                           : 0;
  snprintf(e->cacheDir, sizeof e->cacheDir, "%s", cacheDir);
  if (cacheMode && debug_logs_on()) { /* (the name its parts are kept under: the same one the expiry check says) */
    unsigned char k[32];
    cache_base_key(e, k);
    fprintf(stderr, "[usb-cache] this stream is title %02x%02x%02x%02x, %s, known by %s\n", k[0], k[1], k[2], k[3],
            cacheMode == HPROXY_CACHE_PERSISTENT ? "persistent" : cacheMode == HPROXY_CACHE_MEMORY ? "memory only" : "temporary",
            e->cacheIdentity[0] ? "its file" : "its link");
  }
  /* the file's name stays at the end: players and the subtitle reader guess the container from it */
  const char *q = strchr(url, '?'), *sl = url;
  for (const char *p = url; *p && (!q || p < q); p++)
    if (*p == '/')
      sl = p + 1;
  size_t nl = q ? (size_t)(q - sl) : strlen(sl);
  if (nl > 120)
    nl = 0;
  snprintf(out, cap, "http://127.0.0.1:%d/s/%u/%.*s", port, e->id, (int)nl, sl);
  pthread_mutex_unlock(&mu);
  return 1;
}
int hproxy_url(const char *url, const char *req, const char *resp, char *out, size_t cap) {
  return hproxy_url_ex(url, req, resp, HPROXY_CACHE_OFF, NULL, 0, out, cap);
}
