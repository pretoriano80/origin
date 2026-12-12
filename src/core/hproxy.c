#include "core/hproxy.h"
#include "core/net.h"
#include "core/sbdts.h"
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
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* the streams behind local addresses: a few at a time is plenty (the one playing, the next episode's) */
#define NENT 8
typedef struct {
  unsigned id;
  int cacheMode;
  uint32_t cacheGeneration;
  char url[4096], req[512], resp[256], cacheIdentity[512], cacheDir[1024];
} Ent;
static Ent ents[NENT];
static int entAt;
static unsigned nextId = 1;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int lsock = -1, port;
static char sessionDir[1024], sessionRoot[800], sessionDriveId[96];
static unsigned sessionSerial, cachePartSerial;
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
#define CACHE_ENTRY_MAX (8ull * 1024 * 1024 * 1024)
#define CACHE_TEMP_MAX (8ull * 1024 * 1024 * 1024)
#define CACHE_PERSIST_MAX (20ull * 1024 * 1024 * 1024)
#define CACHE_FREE_FLOOR (2ull * 1024 * 1024 * 1024)

typedef struct {
  char magic[8];
  uint32_t version, status, flags;
  uint64_t bodyLen, rangeStart, rangeEnd, totalLen;
  unsigned char baseKey[32];
  char headers[2048];
} CacheMeta;
#define CACHE_HAS_RANGE 1u
#define CACHE_FULL_OBJECT 2u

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
static int cache_reader_path(const char *data, char *dir, size_t cap) {
  if (!data || !*data || snprintf(dir, cap, "%s", data) >= (int)cap)
    return 0;
  char *slash = strrchr(dir, '/');
  if (!slash || slash == dir)
    return 0;
  *slash = 0;
  return 1;
}
static int cache_reader_enter(const char *data) {
  char dir[1200];
  if (!cache_reader_path(data, dir, sizeof dir))
    return 0;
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
static void cache_reader_leave(const char *data) {
  char dir[1200];
  if (!cache_reader_path(data, dir, sizeof dir))
    return;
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
int hproxy_cache_test_reader_enter(const char *data) { return cache_reader_enter(data); }
void hproxy_cache_test_reader_leave(const char *data) { cache_reader_leave(data); }
#endif
void hproxy_cache_playback_end(void) {
  char old[1024], gone[1100], driveId[96];
  struct stat st;
  pthread_mutex_lock(&mu);
  snprintf(old, sizeof old, "%s", sessionDir);
  snprintf(driveId, sizeof driveId, "%s", sessionDriveId);
  sessionDir[0] = 0;
  pthread_mutex_unlock(&mu);
  if (!old[0] || stat(old, &st) || st.st_dev != sessionDev || st.st_ino != sessionIno)
    return; /* never clean a replacement device mounted at the same path */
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
    if (file->d_name[0] == '.' && (strstr(file->d_name, ".part-") || strstr(file->d_name, ".meta-")) &&
        fs.st_mtime >= now - 300)
      activeWrite = 1;
  }
  closedir(contents);
  return !activeWrite && latest <= cutoff;
}
static void cache_expire_now(const CacheExpire *c) {
  UsbDrive d;
  struct stat rs;
  if (__atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE) != c->configSerial ||
      !usb_drive(&d) || strcmp(d.id, c->driveId) || lstat(c->root, &rs) || !S_ISDIR(rs.st_mode) ||
      S_ISLNK(rs.st_mode) || rs.st_dev != c->dev || rs.st_ino != c->ino || rs.st_uid != geteuid())
    return;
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
      /* Do the broad directory walk without holding cacheMu. Recheck one candidate under the lock before removal,
         so a large cache scan cannot stall a media range request. */
      pthread_mutex_lock(&cacheMu);
      if (__atomic_load_n(&cacheExpireConfigSerial, __ATOMIC_ACQUIRE) == c->configSerial &&
          usb_drive(&d) && !strcmp(d.id, c->driveId) && !lstat(c->root, &rs) && S_ISDIR(rs.st_mode) &&
          !S_ISLNK(rs.st_mode) && rs.st_dev == c->dev && rs.st_ino == c->ino && !lstat(dir, &rs) &&
          rs.st_dev == before.st_dev && rs.st_ino == before.st_ino &&
          cache_content_expired_locked(dir, c->dev, c->cutoff, time(NULL))) {
        cache_rm_tree(dir);
        rmdir(dir);
      }
      pthread_mutex_unlock(&cacheMu);
    }
    closedir(root);
  }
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
static void cache_key(const Ent *e, const char *range, char hex[65]) {
  unsigned char base[32], digest[32], in[32 + 256];
  cache_base_key(e, base);
  size_t r = strlen(range ? range : "");
  if (r > sizeof in - sizeof base) {
    hex[0] = 0;
    return;
  }
  memcpy(in, base, sizeof base);
  memcpy(in + sizeof base, range ? range : "", r);
  sbc_sha256(in, sizeof base + r, digest);
  for (int i = 0; i < 32; i++)
    snprintf(hex + i * 2, 3, "%02x", digest[i]);
  hex[64] = 0;
}
static int cache_paths(const Ent *e, const char *range, char *data, size_t dc, char *meta, size_t mc,
                       char *part, size_t pc, char *mpart, size_t mpc) {
  unsigned char base[32];
  char baseHex[65], key[65], baseDir[1200];
  cache_base_key(e, base);
  for (int i = 0; i < 32; i++)
    snprintf(baseHex + i * 2, 3, "%02x", base[i]);
  baseHex[64] = 0;
  cache_key(e, range, key);
  if (!key[0] || snprintf(baseDir, sizeof baseDir, "%s/%s", e->cacheDir, baseHex) >= (int)sizeof baseDir ||
      !cache_mkdir(baseDir))
    return 0;
  unsigned serial = __atomic_add_fetch(&cachePartSerial, 1, __ATOMIC_RELAXED);
  if (snprintf(data, dc, "%s/%s.dat", baseDir, key) >= (int)dc ||
      snprintf(meta, mc, "%s/%s.meta", baseDir, key) >= (int)mc ||
      snprintf(part, pc, "%s/.%s.part-%ld-%u", baseDir, key, (long)getpid(), serial) >= (int)pc ||
      snprintf(mpart, mpc, "%s/.%s.meta-%ld-%u", baseDir, key, (long)getpid(), serial) >= (int)mpc)
    return 0;
  return 1;
}
static int cache_parse_range(const char *range, uint64_t total, uint64_t *start, uint64_t *end) {
  if (!range || strncmp(range, "bytes=", 6) || strchr(range + 6, ','))
    return 0;
  const char *p = range + 6;
  if (*p == '-') {
    char *tail = NULL;
    unsigned long long suffix = strtoull(p + 1, &tail, 10);
    if (!tail || tail == p + 1 || *tail || !suffix || !total)
      return 0;
    *start = suffix >= total ? 0 : total - suffix;
    *end = total - 1;
  } else {
    char *tail = NULL;
    unsigned long long first = strtoull(p, &tail, 10);
    if (!tail || tail == p || *tail != '-' || !total || first >= total)
      return 0;
    p = tail + 1;
    *start = first;
    if (!*p)
      *end = total - 1;
    else {
      unsigned long long last = strtoull(p, &tail, 10);
      if (!tail || tail == p || *tail || last < first)
        return 0;
      *end = last >= total ? total - 1 : last;
    }
  }
  return *end >= *start;
}
static int cache_send_file(int fd, const char *data, const CacheMeta *m, int partial, uint64_t start,
                           uint64_t end, int trackRead) {
  if (trackRead && !cache_reader_enter(data))
    return 0;
  FILE *f = fopen(data, "rb");
  if (!f) {
    if (trackRead)
      cache_reader_leave(data);
    return 0;
  }
  uint64_t offset = partial ? start - m->rangeStart : 0;
  uint64_t length = partial ? end - start + 1 : m->bodyLen;
  if (fseeko(f, (off_t)offset, SEEK_SET)) {
    fclose(f);
    if (trackRead)
      cache_reader_leave(data);
    return 0;
  }
  char headBuf[4096];
  int status = partial ? 206 : 200;
  int n = snprintf(headBuf, sizeof headBuf, "HTTP/1.1 %d %s\r\n", status, partial ? "Partial Content" : "OK");
  for (const char *p = m->headers; *p && n < (int)sizeof headBuf - 96;) {
    const char *nl = strstr(p, "\r\n");
    size_t l = nl ? (size_t)(nl - p) : strlen(p);
    if (l && strncasecmp(p, "content-length:", 15) && strncasecmp(p, "content-range:", 14))
      n += snprintf(headBuf + n, sizeof headBuf - (size_t)n, "%.*s\r\n", (int)l, p);
    if (!nl)
      break;
    p = nl + 2;
  }
  if (partial)
    n += snprintf(headBuf + n, sizeof headBuf - (size_t)n, "Content-Range: bytes %llu-%llu/%llu\r\n",
                  (unsigned long long)start, (unsigned long long)end, (unsigned long long)m->totalLen);
  n += snprintf(headBuf + n, sizeof headBuf - (size_t)n,
                "Content-Length: %llu\r\nConnection: close\r\n\r\n", (unsigned long long)length);
  if (n <= 0 || n >= (int)sizeof headBuf) {
    fclose(f);
    if (trackRead)
      cache_reader_leave(data);
    return 0;
  }
  if (!send_all(fd, headBuf, (size_t)n)) {
    fclose(f);
    if (trackRead)
      cache_reader_leave(data);
    return 1;
  }
  unsigned char buf[128 * 1024];
  uint64_t left = length;
  int ok = 1;
  while (left) {
    size_t want = left < sizeof buf ? (size_t)left : sizeof buf;
    size_t k = fread(buf, 1, want, f);
    if (!k || !send_all(fd, buf, k)) {
      ok = 0;
      break;
    }
    left -= k;
  }
  if (ferror(f))
    ok = 0;
  fclose(f);
  if (ok) {
    struct utimbuf t = { time(NULL), time(NULL) };
    utime(data, &t); /* last use for LRU and content-level idle expiration */
  }
  if (trackRead)
    cache_reader_leave(data);
  fprintf(stderr, "[hproxy] debrid cache hit (%s)\n", m->status == 200 ? "full object" : "cached range");
  return 1;
}
static int cache_pair_valid(const char *metaPath, const char *dataPath) {
  struct stat mst, dst;
  if (lstat(metaPath, &mst) || !S_ISREG(mst.st_mode) || S_ISLNK(mst.st_mode) || mst.st_uid != geteuid() ||
      lstat(dataPath, &dst) || !S_ISREG(dst.st_mode) || S_ISLNK(dst.st_mode) || dst.st_uid != geteuid() ||
      dst.st_dev != mst.st_dev)
    return 0;
  CacheMeta m;
  FILE *f = fopen(metaPath, "rb");
  if (!f)
    return 0;
  size_t got = fread(&m, 1, sizeof m, f);
  fclose(f);
  return got == sizeof m && !memcmp(m.magic, "ORIGDC1", 7) && m.version == 2 &&
         (m.status == 200 || m.status == 206) && memchr(m.headers, 0, sizeof m.headers) &&
         (m.flags & CACHE_HAS_RANGE) && m.totalLen && m.rangeEnd >= m.rangeStart && m.rangeEnd < m.totalLen &&
         m.bodyLen == m.rangeEnd - m.rangeStart + 1 && m.bodyLen <= CACHE_ENTRY_MAX &&
         (uint64_t)dst.st_size == m.bodyLen;
}
static int cache_recover_entry(const char *dataPath, const char *metaPath) {
  char oldData[1280], oldMeta[1280];
  struct stat ds, ms;
  if (snprintf(oldData, sizeof oldData, "%s.old", dataPath) >= (int)sizeof oldData ||
      snprintf(oldMeta, sizeof oldMeta, "%s.old", metaPath) >= (int)sizeof oldMeta)
    return 0;
  int hasOldData = !lstat(oldData, &ds), hasOldMeta = !lstat(oldMeta, &ms);
  if (!hasOldData && !hasOldMeta)
    return 0;
  if (cache_pair_valid(metaPath, dataPath)) {
    unlink(oldData);
    unlink(oldMeta);
    return 1;
  }
  /* A crash can happen between either pair of renames. Try every combination that can still form a valid pair. */
  if (hasOldData && hasOldMeta && cache_pair_valid(oldMeta, oldData)) {
    unlink(dataPath);
    unlink(metaPath);
    if (!rename(oldData, dataPath) && !rename(oldMeta, metaPath))
      return cache_pair_valid(metaPath, dataPath);
  }
  if (hasOldData && cache_pair_valid(metaPath, oldData)) {
    unlink(dataPath);
    if (!rename(oldData, dataPath))
      return cache_pair_valid(metaPath, dataPath);
  }
  if (hasOldMeta && cache_pair_valid(oldMeta, dataPath)) {
    unlink(metaPath);
    if (!rename(oldMeta, metaPath))
      return cache_pair_valid(metaPath, dataPath);
  }
  unlink(oldData);
  unlink(oldMeta);
  return 0;
}
#ifdef HPROXY_CACHE_TEST
int hproxy_cache_test_recover(const char *data, const char *meta) {
  pthread_mutex_lock(&cacheMu);
  int ok = cache_recover_entry(data, meta);
  pthread_mutex_unlock(&cacheMu);
  return ok;
}
#endif
static int cache_entry_covers_range(const CacheMeta *m, const char *range) {
  if (!range || !*range)
    return (m->flags & CACHE_FULL_OBJECT) != 0;
  uint64_t reqStart, reqEnd;
  return cache_parse_range(range, m->totalLen, &reqStart, &reqEnd) && reqStart >= m->rangeStart &&
         reqEnd <= m->rangeEnd;
}
#ifdef HPROXY_CACHE_TEST
int hproxy_cache_test_entry_covers(uint64_t entryStart, uint64_t entryEnd, uint64_t total, const char *range) {
  CacheMeta m;
  memset(&m, 0, sizeof m);
  m.flags = CACHE_HAS_RANGE;
  m.rangeStart = entryStart;
  m.rangeEnd = entryEnd;
  m.totalLen = total;
  return cache_entry_covers_range(&m, range);
}
#endif
static int cache_try_entry(int fd, const char *metaPath, const char *dataPath, const char *range,
                           const unsigned char baseKey[32], int trackRead) {
  char oldData[1280], oldMeta[1280];
  struct stat backup;
  if (snprintf(oldData, sizeof oldData, "%s.old", dataPath) < (int)sizeof oldData &&
      snprintf(oldMeta, sizeof oldMeta, "%s.old", metaPath) < (int)sizeof oldMeta &&
      (!lstat(oldData, &backup) || !lstat(oldMeta, &backup))) {
    pthread_mutex_lock(&cacheMu);
    cache_recover_entry(dataPath, metaPath);
    pthread_mutex_unlock(&cacheMu);
  }
  struct stat mst, st;
  if (lstat(metaPath, &mst) || !S_ISREG(mst.st_mode) || S_ISLNK(mst.st_mode))
    return 0;
  CacheMeta m;
  FILE *mf = fopen(metaPath, "rb");
  if (!mf)
    return 0;
  size_t got = fread(&m, 1, sizeof m, mf);
  fclose(mf);
  if (got != sizeof m || memcmp(m.magic, "ORIGDC1", 7) || m.version != 2 ||
      (m.status != 200 && m.status != 206) || !memchr(m.headers, 0, sizeof m.headers) ||
      memcmp(m.baseKey, baseKey, 32) || !(m.flags & CACHE_HAS_RANGE) || !m.totalLen ||
      m.rangeEnd < m.rangeStart || m.rangeEnd >= m.totalLen ||
      m.bodyLen != m.rangeEnd - m.rangeStart + 1 || m.bodyLen > CACHE_ENTRY_MAX ||
      lstat(dataPath, &st) || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode) || (uint64_t)st.st_size != m.bodyLen)
    return 0;
  if (!cache_entry_covers_range(&m, range))
    return 0; /* one entry must cover the entire request; overlapping files are never stitched together */
  if (!range || !*range)
    return cache_send_file(fd, dataPath, &m, 0, 0, 0, trackRead);
  uint64_t reqStart, reqEnd;
  if (!cache_parse_range(range, m.totalLen, &reqStart, &reqEnd))
    return 0;
  return cache_send_file(fd, dataPath, &m, 1, reqStart, reqEnd, trackRead);
}
static int cache_read_hit(int fd, const Ent *e, const char *range, int head) {
  if (!e->cacheMode || head || __atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE) ||
      (e->cacheMode == HPROXY_CACHE_PERSISTENT &&
       e->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE)))
    return 0;
  unsigned char baseKey[32];
  char baseHex[65], baseDir[1200], exactKey[65], exactMeta[1200], exactData[1200];
  cache_base_key(e, baseKey);
  for (int i = 0; i < 32; i++)
    snprintf(baseHex + i * 2, 3, "%02x", baseKey[i]);
  baseHex[64] = 0;
  if (snprintf(baseDir, sizeof baseDir, "%s/%s", e->cacheDir, baseHex) >= (int)sizeof baseDir)
    return 0;
  struct stat baseStat;
  if (lstat(baseDir, &baseStat) || !S_ISDIR(baseStat.st_mode) || S_ISLNK(baseStat.st_mode) ||
      baseStat.st_uid != geteuid())
    return 0;
  char fullKey[65];
  cache_key(e, "", fullKey);
  cache_key(e, range, exactKey);
  if (range && *range && fullKey[0] &&
      snprintf(exactMeta, sizeof exactMeta, "%s/%s.meta", baseDir, fullKey) < (int)sizeof exactMeta &&
      snprintf(exactData, sizeof exactData, "%s/%s.dat", baseDir, fullKey) < (int)sizeof exactData &&
      cache_try_entry(fd, exactMeta, exactData, range, baseKey, e->cacheMode == HPROXY_CACHE_PERSISTENT))
    return 1;
  if (exactKey[0] && snprintf(exactMeta, sizeof exactMeta, "%s/%s.meta", baseDir, exactKey) < (int)sizeof exactMeta &&
      snprintf(exactData, sizeof exactData, "%s/%s.dat", baseDir, exactKey) < (int)sizeof exactData &&
      cache_try_entry(fd, exactMeta, exactData, range, baseKey, e->cacheMode == HPROXY_CACHE_PERSISTENT))
    return 1;
  DIR *d = opendir(baseDir);
  if (!d)
    return 0;
  struct dirent *entry;
  int hit = 0, checked = 0;
  while (!hit && checked < 512 && (entry = readdir(d))) {
    size_t nl = strlen(entry->d_name);
    if (nl < 6 || strcmp(entry->d_name + nl - 5, ".meta") || !strcmp(entry->d_name, exactKey))
      continue;
    checked++;
    char metaPath[1200], dataPath[1200];
    if (snprintf(metaPath, sizeof metaPath, "%s/%s", baseDir, entry->d_name) >= (int)sizeof metaPath)
      continue;
    size_t z = strlen(metaPath);
    memcpy(dataPath, metaPath, z - 5);
    strcpy(dataPath + z - 5, ".dat");
    hit = cache_try_entry(fd, metaPath, dataPath, range, baseKey, e->cacheMode == HPROXY_CACHE_PERSISTENT);
  }
  closedir(d);
  return hit;
}
static void cache_prune(const char *dir, int mode, const char *keep) {
  uint64_t cap = mode == HPROXY_CACHE_PERSISTENT ? CACHE_PERSIST_MAX : CACHE_TEMP_MAX;
  for (;;) {
    DIR *d = opendir(dir);
    if (!d)
      return;
    struct dirent *e;
    char oldest[1200] = "", oldestMeta[1200] = "", oldestDir[1200] = "";
    time_t oldTime = 0;
    int haveOld = 0;
    uint64_t total = 0;
    while ((e = readdir(d))) {
      if (e->d_name[0] == '.')
        continue;
      char sub[1200];
      if (snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name) >= (int)sizeof sub)
        continue;
      struct stat ds;
      if (lstat(sub, &ds) || !S_ISDIR(ds.st_mode) || S_ISLNK(ds.st_mode))
        continue;
      DIR *sd = opendir(sub);
      if (!sd)
        continue;
      struct dirent *se;
      while ((se = readdir(sd))) {
        size_t l = strlen(se->d_name);
        if (l < 5 || strcmp(se->d_name + l - 4, ".dat"))
          continue;
        char p[1200], mp[1200];
        if (snprintf(p, sizeof p, "%s/%s", sub, se->d_name) >= (int)sizeof p)
          continue;
        struct stat st;
        if (lstat(p, &st) || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode))
          continue;
        total += (uint64_t)st.st_size;
        if (keep && !strcmp(p, keep))
          continue;
        if (!haveOld || st.st_mtime < oldTime) {
          haveOld = 1;
          oldTime = st.st_mtime;
          snprintf(oldest, sizeof oldest, "%s", p);
          snprintf(oldestDir, sizeof oldestDir, "%s", sub);
          size_t z = strlen(p);
          if (z + 1 < sizeof mp) {
            memcpy(mp, p, z - 4);
            strcpy(mp + z - 4, ".meta");
            snprintf(oldestMeta, sizeof oldestMeta, "%s", mp);
          } else
            oldestMeta[0] = 0;
        }
      }
      closedir(sd);
    }
    closedir(d);
    int lowFree = 0;
#ifdef __linux__
    struct statvfs v;
    if (!statvfs(dir, &v))
      lowFree = (uint64_t)v.f_bavail * v.f_frsize < CACHE_FREE_FLOOR;
#endif
    if (total <= cap && !lowFree)
      return;
    if (!oldest[0])
      return;
    unlink(oldest);
    if (oldestMeta[0])
      unlink(oldestMeta);
    if (oldestDir[0])
      rmdir(oldestDir);
  }
}
static void cache_abort(FILE **f, const char *part, const char *mpart) {
  if (*f) {
    fclose(*f);
    *f = NULL;
  }
  if (part && *part)
    unlink(part);
  if (mpart && *mpart)
    unlink(mpart);
}

/* one answer's head, kept until its end so it is sent once, for the last hop (redirects are followed here) */
typedef struct {
  int fd, head, sent, status, failed, cacheMode;
  uint32_t cacheGeneration;
  char hdr[2048], range[256];
  size_t hl;
  const Ent *e;
  FILE *cacheFile;
  uint64_t cacheBytes;
  char cacheData[1200], cacheMeta[1200], cachePart[1200], cacheMetaPart[1200];
  CacheMeta cache;
} Conn;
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
static int header_value(const char *headers, const char *name, char *out, size_t cap) {
  size_t nl = strlen(name);
  out[0] = 0;
  for (const char *p = headers; *p;) {
    const char *end = strstr(p, "\r\n");
    size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len > nl && !strncasecmp(p, name, nl) && p[nl] == ':') {
      const char *v = p + nl + 1;
      while (v < p + len && (*v == ' ' || *v == '\t'))
        v++;
      size_t n = (size_t)(p + len - v);
      if (n >= cap)
        n = cap - 1;
      memcpy(out, v, n);
      out[n] = 0;
      return 1;
    }
    if (!end)
      break;
    p = end + 2;
  }
  return 0;
}
static int cache_response_ok(Conn *c) {
  if (!c->cacheMode || c->head)
    return 0;
  if (!c->range[0])
    return c->status == 200;
  if (c->status != 206)
    return 0;
  uint64_t reqStart = 0, reqEnd = 0;
  unsigned long long crStart = 0, crEnd = 0, total = 0;
  char cr[160];
  if (!header_value(c->hdr, "content-range", cr, sizeof cr) ||
      sscanf(cr, "bytes %llu-%llu/%llu", &crStart, &crEnd, &total) != 3 || crEnd < crStart || total <= crEnd ||
      !cache_parse_range(c->range, total, &reqStart, &reqEnd))
    return 0;
  return reqStart == crStart && reqEnd == crEnd;
}
static int cache_header_allowed(const char *line, size_t len) {
  static const char *const names[] = { "content-type", "content-range", "accept-ranges", "last-modified", "etag" };
  const char *colon = memchr(line, ':', len);
  if (!colon)
    return 0;
  size_t n = (size_t)(colon - line);
  for (size_t i = 0; i < sizeof names / sizeof *names; i++)
    if (strlen(names[i]) == n && !strncasecmp(line, names[i], n))
      return 1;
  return 0;
}
static void cache_begin(Conn *c) {
  if (!cache_response_ok(c) || !c->cachePart[0] || __atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE) ||
      (c->cacheMode == HPROXY_CACHE_PERSISTENT &&
       c->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE)))
    return;
  memset(&c->cache, 0, sizeof c->cache);
  memcpy(c->cache.magic, "ORIGDC1", 7);
  c->cache.version = 2;
  c->cache.status = (uint32_t)c->status;
  cache_base_key(c->e, c->cache.baseKey);
  size_t n = strlen(c->hdr);
  if (n >= sizeof c->cache.headers)
    return;
  memcpy(c->cache.headers, c->hdr, n + 1);
  for (const char *p = c->e->resp; *p;) {
    const char *nl = strchr(p, '\n');
    size_t l = nl ? (size_t)(nl - p) : strlen(p);
    if (l && p[l - 1] == '\r')
      l--;
    if (l && cache_header_allowed(p, l) && n + l + 3 < sizeof c->cache.headers) {
      memcpy(c->cache.headers + n, p, l);
      n += l;
      c->cache.headers[n++] = '\r';
      c->cache.headers[n++] = '\n';
      c->cache.headers[n] = 0;
    }
    if (!nl)
      break;
    p = nl + 1;
  }
  c->cacheFile = fopen(c->cachePart, "wb");
}
static void cache_write_body(Conn *c, const unsigned char *p, size_t n) {
  if (!c->cacheFile)
    return;
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE) ||
      (c->cacheMode == HPROXY_CACHE_PERSISTENT &&
       c->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE))) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }
  if (c->cacheBytes + n > CACHE_ENTRY_MAX) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }
#ifdef __linux__
  if ((c->cacheBytes >> 20) != ((c->cacheBytes + n) >> 20)) {
    struct statvfs v;
    if (!statvfs(c->e->cacheDir, &v) && (uint64_t)v.f_bavail * v.f_frsize < CACHE_FREE_FLOOR + n) {
      cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
      return;
    }
  }
#endif
  if (fwrite(p, 1, n, c->cacheFile) != n) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }
  c->cacheBytes += n;
}
static int cache_existing_covers_partial(const Conn *c) {
  CacheMeta old;
  struct stat st;
  FILE *f = fopen(c->cacheMeta, "rb");
  if (!f)
    return 0;
  size_t n = fread(&old, 1, sizeof old, f);
  fclose(f);
  return n == sizeof old && !memcmp(old.magic, "ORIGDC1", 7) && old.version == 2 && old.status == 206 &&
         (old.flags & CACHE_HAS_RANGE) && memchr(old.headers, 0, sizeof old.headers) &&
         !memcmp(old.baseKey, c->cache.baseKey, sizeof old.baseKey) && old.totalLen == c->cache.totalLen &&
         old.rangeStart == c->cache.rangeStart && old.rangeEnd >= c->cache.rangeEnd &&
         old.rangeEnd < old.totalLen && old.bodyLen == old.rangeEnd - old.rangeStart + 1 &&
         !lstat(c->cacheData, &st) && S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode) &&
         (uint64_t)st.st_size == old.bodyLen;
}

#ifdef HPROXY_CACHE_TEST
int hproxy_cache_test_existing_covers_partial(const char *data, const char *meta, const unsigned char baseKey[32],
                                               uint64_t total, uint64_t start, uint64_t end) {
  Conn c;
  memset(&c, 0, sizeof c);
  snprintf(c.cacheData, sizeof c.cacheData, "%s", data);
  snprintf(c.cacheMeta, sizeof c.cacheMeta, "%s", meta);
  memcpy(c.cache.baseKey, baseKey, sizeof c.cache.baseKey);
  c.cache.totalLen = total;
  c.cache.rangeStart = start;
  c.cache.rangeEnd = end;
  return cache_existing_covers_partial(&c);
}
#endif
static int cache_commit_entry(Conn *c, int partial) {
  FILE *mf = fopen(c->cacheMetaPart, "wb");
  if (!mf || fwrite(&c->cache, 1, sizeof c->cache, mf) != sizeof c->cache || fflush(mf)
#ifdef __linux__
      || fsync(fileno(mf))
#endif
  ) {
    if (mf)
      fclose(mf);
    unlink(c->cachePart);
    unlink(c->cacheMetaPart);
    return 0;
  }
  if (fclose(mf)) {
    unlink(c->cachePart);
    unlink(c->cacheMetaPart);
    return 0;
  }
  int ok;
  pthread_mutex_lock(&cacheMu);
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE) ||
      (c->cacheMode == HPROXY_CACHE_PERSISTENT &&
       c->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE))) {
    pthread_mutex_unlock(&cacheMu);
    unlink(c->cachePart);
    unlink(c->cacheMetaPart);
    return 0;
  }
  cache_recover_entry(c->cacheData, c->cacheMeta);
  if (partial && cache_existing_covers_partial(c)) {
    pthread_mutex_unlock(&cacheMu);
    unlink(c->cachePart);
    unlink(c->cacheMetaPart);
    return 1; /* never replace a longer, already verified prefix with a shorter one */
  }
  char oldData[1280], oldMeta[1280];
  struct stat dataStat, metaStat;
  int hadData = 0, hadMeta = 0, movedData = 0, movedMeta = 0, newData = 0, newMeta = 0;
  ok = 1;
  if (snprintf(oldData, sizeof oldData, "%s.old", c->cacheData) >= (int)sizeof oldData ||
      snprintf(oldMeta, sizeof oldMeta, "%s.old", c->cacheMeta) >= (int)sizeof oldMeta) {
    ok = 0;
  } else if ((unlink(oldData) && errno != ENOENT) || (unlink(oldMeta) && errno != ENOENT)) {
    ok = 0;
  } else {
    if (!lstat(c->cacheData, &dataStat))
      hadData = 1;
    else if (errno != ENOENT)
      ok = 0;
    if (!lstat(c->cacheMeta, &metaStat))
      hadMeta = 1;
    else if (errno != ENOENT)
      ok = 0;
    if ((hadData && (!S_ISREG(dataStat.st_mode) || S_ISLNK(dataStat.st_mode) || dataStat.st_uid != geteuid())) ||
        (hadMeta && (!S_ISREG(metaStat.st_mode) || S_ISLNK(metaStat.st_mode) || metaStat.st_uid != geteuid())))
      ok = 0;
    if (ok && hadData) {
      movedData = !rename(c->cacheData, oldData);
      ok = movedData;
    }
    if (ok && hadMeta) {
      movedMeta = !rename(c->cacheMeta, oldMeta);
      ok = movedMeta;
    }
    if (ok) {
      newData = !rename(c->cachePart, c->cacheData);
      ok = newData;
    }
    if (ok) {
      newMeta = !rename(c->cacheMetaPart, c->cacheMeta);
      ok = newMeta;
    }
  }
  if (!ok) {
    if (newData)
      unlink(c->cacheData);
    if (newMeta)
      unlink(c->cacheMeta);
    if (movedData)
      rename(oldData, c->cacheData);
    if (movedMeta)
      rename(oldMeta, c->cacheMeta);
  } else {
    unlink(oldData);
    unlink(oldMeta);
    cache_prune(c->e->cacheDir, c->cacheMode, c->cacheData);
  }
  pthread_mutex_unlock(&cacheMu);
  if (!ok) {
    unlink(c->cachePart);
    unlink(c->cacheMetaPart);
    return 0;
  }
  if (partial)
    fprintf(stderr, "[hproxy] debrid cache partial range saved (%llu-%llu/%llu, %llu bytes)\n",
            (unsigned long long)c->cache.rangeStart, (unsigned long long)c->cache.rangeEnd,
            (unsigned long long)c->cache.totalLen, (unsigned long long)c->cacheBytes);
  return 1;
}

static void cache_finish(Conn *c, int httpStatus) {
  if (!c->cacheFile)
    return;
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE) ||
      (c->cacheMode == HPROXY_CACHE_PERSISTENT &&
       c->cacheGeneration != __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE))) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }

  int ioOk = fflush(c->cacheFile) == 0;
#ifdef __linux__
  if (ioOk && fsync(fileno(c->cacheFile)))
    ioOk = 0;
#endif
  if (fclose(c->cacheFile))
    ioOk = 0;
  c->cacheFile = NULL;
  if (!ioOk) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }

  int complete = !c->failed && c->sent && c->cacheBytes &&
                 (httpStatus == 200 || httpStatus == 206) && (uint32_t)httpStatus == c->cache.status;
  int partial = 0;
  char cl[64], cr[160];
  unsigned long long expected = 0;
  int hasLength = header_value(c->cache.headers, "content-length", cl, sizeof cl);
  if (hasLength) {
    char *tail = NULL;
    expected = strtoull(cl, &tail, 10);
    if (!tail || tail == cl || *tail || !expected)
      hasLength = 0;
  }

  if (complete && hasLength && expected != c->cacheBytes)
    complete = 0;

  if (complete && c->cache.status == 200) {
    c->cache.flags = CACHE_HAS_RANGE | CACHE_FULL_OBJECT;
    c->cache.rangeStart = 0;
    c->cache.rangeEnd = c->cacheBytes - 1;
    c->cache.totalLen = c->cacheBytes;
    c->cache.bodyLen = c->cacheBytes;
  } else if (complete && c->cache.status == 206) {
    unsigned long long start = 0, end = 0, total = 0;
    if (!header_value(c->cache.headers, "content-range", cr, sizeof cr) ||
        sscanf(cr, "bytes %llu-%llu/%llu", &start, &end, &total) != 3 || end < start || total <= end ||
        c->cacheBytes != end - start + 1) {
      complete = 0;
    } else {
      c->cache.flags = CACHE_HAS_RANGE;
      c->cache.rangeStart = start;
      c->cache.rangeEnd = end;
      c->cache.totalLen = total;
      c->cache.bodyLen = c->cacheBytes;
    }
  }

  /* A disconnected player or interrupted upstream transfer may still leave a safe, contiguous prefix of a
     validated 206 response. Keep it only when Content-Length agrees with the complete Content-Range. */
  if (!complete && c->sent && c->cacheBytes && c->cache.status == 206 && httpStatus <= 0 && hasLength &&
      header_value(c->cache.headers, "content-range", cr, sizeof cr)) {
    unsigned long long start = 0, end = 0, total = 0;
    char extra;
    if (sscanf(cr, "bytes %llu-%llu/%llu%c", &start, &end, &total, &extra) == 3 && end >= start && total > end &&
        expected == end - start + 1 && c->cacheBytes < expected && c->cacheBytes <= total - start) {
      c->cache.flags = CACHE_HAS_RANGE;
      c->cache.rangeStart = start;
      c->cache.rangeEnd = start + c->cacheBytes - 1;
      c->cache.totalLen = total;
      c->cache.bodyLen = c->cacheBytes;
      partial = 1;
    }
  }

  if (!complete && !partial) {
    cache_abort(&c->cacheFile, c->cachePart, c->cacheMetaPart);
    return;
  }
  cache_commit_entry(c, partial);
}

static void on_hdr(const char *line, void *ud) {
  Conn *c = ud;
  if (c->sent)
    return;
  int code;
  if (sscanf(line, "HTTP/%*s %d", &code) == 1) {
    c->status = code;
    c->hl = 0;
    return;
  } /* a new hop */
  if (line[0] == '\r' || line[0] == '\n') {
    if (c->status < 200 || (c->status >= 300 && c->status < 400))
      return; /* the end of a redirect's head */
    cache_begin(c); /* only a complete 200 or a matching single-range 206 can be cached */
    char head[3072];
    int k = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\n%.*s", c->status, c->status < 300 ? "OK" : "Error",
                     (int)c->hl, c->hdr);
    for (const char *p = c->e->resp; *p && k < (int)sizeof head - 4;) {
      const char *nl = strchr(p, '\n');
      size_t l = nl ? (size_t)(nl - p) : strlen(p);
      k += snprintf(head + k, sizeof head - k, "%.*s\r\n", (int)l, p);
      if (!nl)
        break;
      p = nl + 1;
    }
    k += snprintf(head + k, sizeof head - k, "Connection: close\r\n\r\n");
    c->sent = 1;
    if (!send_all(c->fd, head, (size_t)(k < (int)sizeof head ? k : (int)sizeof head - 1)))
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
static int on_body(const unsigned char *p, size_t n, void *ud) {
  Conn *c = ud;
  if (c->failed)
    return 0;
  if (!p)
    return 1;
  if (!c->sent)
    return 1;
  if (!send_all(c->fd, p, n)) {
    c->failed = 1;
    return 0;
  }
  cache_write_body(c, p, n); /* a cache write failure never interrupts playback */
  return 1;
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
#define NPAR 2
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
  NetRange *net, *more[NPAR - 1];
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
  long long lastPos; /* where the demuxer last read up to */
  volatile int *dead; /* the conversion was stopped: the thread ends */
  void (*pfRef)(void *), (*pfUnref)(void *); /* the thread holds the conversion while it runs */
  void *pfUd;
} Reader;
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
static void rd_stats(Reader *r, double bytes, double secs) { /* every 40 rounds: speed and connections opened */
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
  pthread_t th[NPAR];
  Part pt[NPAR]; /* reading on: the next parts alongside */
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
      continue;
    }
    pthread_mutex_unlock(&r->lk);
    double t0 = mono_s(), got = 0;
    int rv = rd_fetch(r, end, (int)want, 1, r->dead, &got);
    pthread_mutex_lock(&r->lk);
    if (rv < 0 && !*r->dead && r->start + r->len == end)
      r->pfFail = 1;
    else if (rv == 0)
      r->pfFail = 0;
    if (rv > 0) {
      rd_stats(r, got, mono_s() - t0);
      rd_grow(r);
    }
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
    pthread_cond_timedwait(&r->cv, &r->lk, &t);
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
    if (rv != 1)
      return rv;
    r->contig = at == end ? r->contig + 1 : 0;
    if (reading)
      rd_stats(r, got, mono_s() - t0);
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
  for (int k = 0; k < NPAR - 1; k++)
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
    fprintf(stderr, "[dts] conversion ended (%d MB)\n", rss_mb());
    conv_unref(c);
  }
}
static int chunk_out(int fd, const unsigned char *p, int n) {
  char h[16];
  int hl = snprintf(h, sizeof h, "%x\r\n", n);
  return !n || (send_all(fd, h, (size_t)hl) && send_all(fd, p, (size_t)n) && send_all(fd, "\r\n", 2));
}
/* Dolby Vision profile 8 sent as HDR10 (the maintainer's choice for converted streams: the HDR10 base layer, no Dolby
   Vision switch on the TV's side). The converter labels the stream in each PMT (a "DOVI" registration and the 0xB0
   configuration in the HEVC entry); those two tags become private ones the TV ignores, lengths kept, the CRC again. The
   packets go out whole (a 188-byte tail is held) */
typedef struct {
  int fd, strip;
  unsigned char carry[188];
  int cl;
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
static int fd_write(void *ud, const unsigned char *p, int n) { /* one HTTP chunk per write (the muxer's 32 KB) */
  Wr *w = ud;
  if (!w->strip)
    return chunk_out(w->fd, p, n) ? n : -1;
  unsigned char *b = malloc((size_t)n + 188);
  if (!b)
    return -1;
  memcpy(b, w->carry, (size_t)w->cl);
  memcpy(b + w->cl, p, (size_t)n);
  int all = w->cl + n, whole = all - all % 188;
  for (int o = 0; o < whole; o += 188)
    pmt_undv(b + o);
  int ok = chunk_out(w->fd, b, whole);
  w->cl = all - whole;
  memcpy(w->carry, b + whole, (size_t)w->cl);
  free(b);
  return ok ? n : -1;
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
    Wr w = { fd, c->info.dvIn == 8 && c->info.dvOut == 8, { 0 }, 0 }; /* (profile 8 in and out: sent as HDR10) */
    int r = D->run(c->src, seg, from, fd_write, &w, &c->stop, &st, err, sizeof err);
    if (r == 0) {
      chunk_out(fd, w.carry, w.cl);
      send_all(fd, "0\r\n\r\n", 5);
    } /* (a run cut short ends without it: the player sees it incomplete) */
    c->rd.stop = &c->dead;
    if (seg < 0)
      fprintf(stderr, "[dts] stream from %.0f s: %s, %.1f MB, cpu %.1f s over %.0f s\n", from,
              r == 0    ? "to the end"
              : r == -2 ? "stopped"
                        : err,
              st.bytes / 1048576.0, st.cpu, st.wall);
    else
      fprintf(
          stderr,
          "[dts] segment %d%s: %.1f-%.1f s, %s, %.0f KB, cpu %.0f ms, wall %.0f ms (reading %.0f), queue %.1f MB, %d MB\n",
          seg, st.fresh ? " (seek)" : "", D->seg_start(c->src, seg),
          D->seg_start(c->src, seg) + D->seg_dur(c->src, seg),
          r == 0    ? "done"
          : r == -2 ? "stopped"
                    : err,
          st.bytes / 1024.0, st.cpu * 1000, st.wall * 1000, st.readWait * 1000, st.peakQueue / 1048576.0, rss_mb());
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
  char method[8] = "", path[256] = "";
  unsigned id = 0;
#if SB_HAS_DTS
  if (sscanf(req, "%7s %255s", method, path) == 2 && sscanf(path, "/h/%u/", &id) == 1) {
    conv_serve(fd, id, path, !strcmp(method, "HEAD"));
    close(fd);
    return NULL;
  }
#else
  (void)sscanf(req, "%7s %255s", method, path);
#endif
  if (sscanf(path, "/s/%u", &id) == 1) {
    Ent e;
    int found = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < NENT; i++)
      if (ents[i].id == id) {
        e = ents[i];
        found = 1;
      }
    pthread_mutex_unlock(&mu);
    if (found) {
      char hdrs[1024];
      snprintf(hdrs, sizeof hdrs, "%s", e.req);
      const char *rg = strcasestr(req, "\r\nrange:");
      char range[256] = "";
      if (rg) {
        rg += 8;
        while (*rg == ' ' || *rg == '\t')
          rg++;
        size_t l = strcspn(rg, "\r\n");
        if (l > sizeof range - 1)
          l = sizeof range - 1;
        memcpy(range, rg, l);
        range[l] = 0;
        size_t hl = strlen(hdrs);
        snprintf(hdrs + hl, sizeof hdrs - hl, "Range: %s\n", range);
      }
      int head = !strcmp(method, "HEAD");
      if (cache_read_hit(fd, &e, range, head)) {
        close(fd);
        return NULL;
      }
      Conn c;
      memset(&c, 0, sizeof c);
      c.fd = fd;
      c.e = &e;
      c.head = head;
      c.cacheMode = e.cacheMode;
      c.cacheGeneration = e.cacheGeneration;
      snprintf(c.range, sizeof c.range, "%s", range);
      if (c.cacheMode && !cache_paths(&e, range, c.cacheData, sizeof c.cacheData, c.cacheMeta,
                                      sizeof c.cacheMeta, c.cachePart, sizeof c.cachePart,
                                      c.cacheMetaPart, sizeof c.cacheMetaPart))
        c.cacheMode = 0;
      int st = net_pipe_sync(e.url, hdrs, c.head, on_hdr, on_body, &c, 60);
      cache_finish(&c, st);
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
static void *accept_loop(void *a) {
  (void)a;
  plat_thread_background(5);
  for (;;) {
    int fd = accept(lsock, NULL, NULL);
    if (fd < 0)
      continue;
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
static int start(void) {
  if (lsock >= 0)
    return 1;
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0)
    return 0;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = 0; /* this device only, any free port */
  socklen_t al = sizeof a;
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 16) || getsockname(s, (struct sockaddr *)&a, &al)) {
    close(s);
    return 0;
  }
  port = ntohs(a.sin_port);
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
int hproxy_url_ex(const char *url, const char *req, const char *resp, int cacheMode, const char *cacheIdentity,
                  char *out, size_t cap) {
  if (!url || !out || !cap) return 0;
  if (cacheMode < HPROXY_CACHE_OFF || cacheMode > HPROXY_CACHE_PERSISTENT)
    cacheMode = HPROXY_CACHE_OFF;
  if (!start()) {
    snprintf(out, cap, "%s", url);
    return 0;
  }
  char cacheDir[1024] = "";
  pthread_mutex_lock(&mu);
  if (__atomic_load_n(&cacheClearing, __ATOMIC_ACQUIRE))
    cacheMode = HPROXY_CACHE_OFF;
  if (cacheMode && !cache_dir_for_mode_locked(cacheMode, cacheDir, sizeof cacheDir))
    cacheMode = HPROXY_CACHE_OFF;
  Ent *e = NULL;
  for (int i = 0; i < NENT; i++)
    if (ents[i].id && ents[i].cacheMode == cacheMode && !strcmp(ents[i].url, url) &&
        !strcmp(ents[i].req, req ? req : "") && !strcmp(ents[i].resp, resp ? resp : "") &&
        !strcmp(ents[i].cacheIdentity, cacheIdentity ? cacheIdentity : ""))
      e = &ents[i];
  if (!e) {
    e = &ents[entAt];
    entAt = (entAt + 1) % NENT;
    memset(e, 0, sizeof *e);
    e->id = nextId++;
    snprintf(e->url, sizeof e->url, "%s", url);
    snprintf(e->req, sizeof e->req, "%s", req ? req : "");
    snprintf(e->resp, sizeof e->resp, "%s", resp ? resp : "");
    snprintf(e->cacheIdentity, sizeof e->cacheIdentity, "%s", cacheIdentity ? cacheIdentity : "");
  }
  e->cacheMode = cacheMode;
  e->cacheGeneration = cacheMode == HPROXY_CACHE_PERSISTENT
                           ? __atomic_load_n(&cacheGeneration, __ATOMIC_ACQUIRE)
                           : 0;
  snprintf(e->cacheDir, sizeof e->cacheDir, "%s", cacheDir);
  /* the file's name stays at the end: players and the subtitle reader guess the container from it */
  const char *q = strchr(url, '?'), *sl = url;
  for (const char *p = url; *p && (!q || p < q); p++)
    if (*p == '/') sl = p + 1;
  size_t nl = q ? (size_t)(q - sl) : strlen(sl);
  if (nl > 120) nl = 0;
  snprintf(out, cap, "http://127.0.0.1:%d/s/%u/%.*s", port, e->id, (int)nl, sl);
  pthread_mutex_unlock(&mu);
  return 1;
}
int hproxy_url(const char *url, const char *req, const char *resp, char *out, size_t cap) {
  return hproxy_url_ex(url, req, resp, HPROXY_CACHE_OFF, NULL, out, cap);
}
