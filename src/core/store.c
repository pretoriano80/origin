#include "platform/plat.h"
#include "core/store.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/statvfs.h>
#include <SDL2/SDL.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#ifndef SB_CACHE_FLOOR_MB
#define SB_CACHE_FLOOR_MB 150 /* the cache gives way before the data partition has less than this free */
#endif
static char dir[1024], path[1100];
static cJSON *root;
static int dirty;
static Uint32 dirtyAt;

static char *read_all(const char *p, size_t *len) {
  FILE *f = fopen(p, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  /* (ftell of a folder answers LONG_MAX on some systems; no state file is near 1 GB) */
  char *b = n < 0 || n > (1L << 30) ? NULL : malloc(n + 1);
  if (!b) {
    fclose(f);
    return NULL;
  }
  size_t got = fread(b, 1, n, f);
  int bad = ferror(f); /* (a folder, a failing disk: opened, but not read) */
  fclose(f);
  if (bad) {
    free(b);
    return NULL;
  }
  b[got] = 0;
  if (len)
    *len = got;
  return b;
}
static int write_all(const char *p, const void *data, size_t len) {
  static unsigned seq;
  char tmp[1240];
  snprintf(tmp, sizeof tmp, "%s.%u.tmp", p,
           __sync_add_and_fetch(&seq, 1)); /* the writer thread and the exit flush never share one */
  FILE *f = fopen(tmp, "wb");
  if (!f)
    return 0;
  size_t w = fwrite(data, 1, len, f);
  int ok = w == len && fflush(f) == 0;
#ifndef _WIN32
  /* the bytes are on the disk before the name is: a power cut leaves the old file or the new one */
  if (ok)
    ok = fsync(fileno(f)) == 0;
#endif
  int closed = fclose(f) == 0; /* the last buffered bytes are written here: a full disk can show only now */
  if (!ok || !closed) {
    remove(tmp);
    return 0;
  }
  return rename(tmp, p) == 0;
}
/* the file as an object; NULL when it is missing, cannot be read or is not valid JSON. *present: 0 there is no such
   file, 1 it was read, -1 it is there and could not be read (permissions, a folder in its place, a failing disk) */
static cJSON *load_json(const char *p, int *present) {
  char *t = read_all(p, NULL);
  if (present) {
    struct stat st;
    *present = t ? 1 : (stat(p, &st) != 0 && (errno == ENOENT || errno == ENOTDIR)) ? 0 : -1;
  }
  cJSON *r = t ? cJSON_Parse(t) : NULL;
  free(t);
  if (r && !cJSON_IsObject(r)) {
    cJSON_Delete(r);
    r = NULL;
  }
  return r;
}
static int ixStale = 1; /* the index below is stale */
static int noSave; /* state.json is there and could not be read or moved aside: nothing is written over it */
static char unreadable[1130];
/* the unreadable state.json moved out of the way, whole, so that it is kept and the next save does not replace it */
static int set_aside(void) {
  if (rename(path, unreadable) != 0)
    return 0;
  fprintf(stderr, "[store] state.json could not be read: kept as state.json.unreadable\n");
  return 1;
}
void store_init(const char *dataDir) {
  snprintf(dir, sizeof dir, "%s", dataDir);
  snprintf(path, sizeof path, "%s/state.json", dir);
  /* A damaged state.json (a cut write, a full disk) used to be replaced by an empty one and the next save wrote over
     the evidence: the account's sign-in and library were gone. Now it is kept as state.json.corrupt, the last good
     copy (state.json.bak, made from each start that read a good file) is used, and only without either does the app
     start empty. */
  char bak[1120], bad[1120];
  snprintf(bak, sizeof bak, "%s.bak", path);
  snprintf(bad, sizeof bad, "%s.corrupt", path);
  int present = 0;
  dirty = 0;
  ixStale = 1;
  noSave = 0;
  snprintf(unreadable, sizeof unreadable, "%s.unreadable", path);
  root = load_json(path, &present);
  if (!root && present == 1) {
    rename(path, bad);
    fprintf(stderr, "[store] state.json is damaged: kept as state.json.corrupt\n");
    root = load_json(bak, NULL);
    if (root) {
      fprintf(stderr, "[store] using the last good copy, state.json.bak\n");
      /* state.json is not in its place any more: unsaved, the next start would find none, never try the .bak and start
         signed out. Dirty with dirtyAt 0, so store_pump writes it back at once (its wait has already passed) */
      dirty = 1;
      dirtyAt = 0;
    }
  } else if (!root && present < 0) {
    /* It is there but could not be read (permissions, a folder in its place, a failing disk): that is not an empty
       account. The file is left as it is: moved aside whole when that works (then the last good copy, or nothing,
       runs and the next save makes a new state.json), and when even that fails nothing is saved this run (store_flush
       tries to move it again) so the unreadable state.json is never replaced. */
    if (!set_aside()) {
      noSave = 1;
      fprintf(stderr, "[store] state.json could not be read or moved: not saving over it\n");
    }
    root = load_json(bak, NULL);
    if (root) {
      fprintf(stderr, "[store] using the last good copy, state.json.bak\n");
      dirty = 1; /* (as above: written back as state.json; with noSave, store_flush first moves the file aside) */
      dirtyAt = 0;
    }
  } else if (root) {
    size_t n = 0;
    char *good = read_all(path, &n);
    if (good && !write_all(bak, good, n))
      fprintf(stderr, "[store] could not write %s\n", bak);
    free(good);
  }
  if (!root)
    root = cJSON_CreateObject();
  char c[1100];
  snprintf(c, sizeof c, "%s/cache", dir);
  mkdir(c, 0755);
}
const char *store_data_dir(void) {
  return dir;
}
/* settings are read while drawing (every frame, in places): a hash index over the root, rebuilt after any change of
   its keys (the root is a list walked with strcmp, and the library and progress entries make it long) */
static cJSON **ix;
static unsigned ixCap;
static unsigned hstr(const char *s) {
  unsigned h = 2166136261u;
  while (*s)
    h = (h ^ (unsigned char)*s++) * 16777619u;
  return h;
}
static cJSON *find(const char *k) {
  if (!root || !k)
    return NULL;
  if (ixStale) {
    ixStale = 0;
    unsigned n = (unsigned)cJSON_GetArraySize(root), cap = 64;
    while (cap < n * 2)
      cap <<= 1;
    if (cap != ixCap) {
      free(ix);
      ix = malloc(cap * sizeof *ix);
      ixCap = cap;
    }
    memset(ix, 0, ixCap * sizeof *ix);
    cJSON *it;
    cJSON_ArrayForEach(it, root)
      if (it->string) {
        unsigned i = hstr(it->string) & (ixCap - 1);
        while (ix[i] && strcmp(ix[i]->string, it->string))
          i = (i + 1) & (ixCap - 1);
        if (!ix[i])
          ix[i] = it;
      }
  }
  unsigned i = hstr(k) & (ixCap - 1);
  cJSON *v;
  while ((v = ix[i]) && strcmp(v->string, k))
    i = (i + 1) & (ixCap - 1);
  return v;
}
static unsigned serial = 1;
unsigned store_serial(void) {
  return serial;
}
static void touch(void) {
  dirty = 1;
  dirtyAt = SDL_GetTicks();
  ixStale = 1;
  serial++;
}
const char *store_get(const char *k, const char *def) {
  cJSON *v = find(k);
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : def;
}
void store_set(const char *k, const char *val) {
  const char *cur = store_get(k, NULL);
  if (cur && val && !strcmp(cur, val))
    return;
  cJSON_DeleteItemFromObjectCaseSensitive(root, k);
  if (val)
    cJSON_AddStringToObject(root, k, val);
  touch();
}
cJSON *store_node(const char *k) {
  return find(k);
}
int store_set_node(const char *k, cJSON *n) {
  if (n && find(k) == n) {
    touch();
    return 1;
  } /* the store's own node, changed in place */
  if (!n) {
    cJSON_DeleteItemFromObjectCaseSensitive(root, k);
    touch();
    return 1;
  }
  cJSON *old = find(k);
  if (!(old ? cJSON_ReplaceItemInObjectCaseSensitive(root, k, n) : cJSON_AddItemToObject(root, k, n))) {
    cJSON_Delete(n);
    return 0;
  } /* (what was kept stays when there is no memory for the new one) */
  touch();
  return 1;
}
cJSON *store_branch(const char *k, int array) {
  cJSON *n = find(k);
  if (array ? cJSON_IsArray(n) : cJSON_IsObject(n))
    return n;
  n = array ? cJSON_CreateArray() : cJSON_CreateObject();
  return n && store_set_node(k, n) ? n : NULL;
}
void store_remove(const char *k) {
  if (find(k)) {
    cJSON_DeleteItemFromObjectCaseSensitive(root, k);
    touch();
  }
}
/* ---- an index of the cache folder, in memory: the drawing thread asks "is there a copy?" a few times per card, and a
   stat() of a missing file waited 0.5 to 2.5 s behind the writer on the TV's flash. Key = the two hashes of the file's
   name, value = its mtime. Its own mutex, never held during any file I/O ---- */
typedef struct {
  unsigned long long h1;
  unsigned h2;
  long mt; /* 0: empty; -1: deleted */
} CIx;
static CIx *cix;
static unsigned cixCap, cixN, cixUsed; /* slots, live entries, live + deleted */
static pthread_mutex_t cixMu = PTHREAD_MUTEX_INITIALIZER;
static volatile int cixReady; /* the scan at start is done */
static int cacheLimitMode = CACHE_LIMIT_FIXED, cacheLimitValue = 80;
static void cache_hash(const char *key, unsigned long long *h1, unsigned *h2) {
  unsigned long long a = 1469598103934665603ULL;
  unsigned b = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)key; *p; p++) {
    a = (a ^ *p) * 1099511628211ULL;
    b = (b ^ *p) * 16777619u;
  }
  *h1 = a;
  *h2 = b;
}
static unsigned cix_slot(unsigned long long h1, unsigned h2) {
  return (unsigned)((h1 ^ (h1 >> 29) ^ ((unsigned long long)h2 << 7)) % cixCap);
}
static void cix_grow(void) { /* under cixMu */
  CIx *old = cix;
  unsigned oc = cixCap, nc = oc ? oc * 2 : 4096;
  CIx *n = calloc(nc, sizeof *n);
  if (!n)
    return;
  cix = n;
  cixCap = nc;
  cixN = cixUsed = 0;
  for (unsigned i = 0; i < oc; i++)
    if (old[i].mt > 0) {
      unsigned k = cix_slot(old[i].h1, old[i].h2);
      while (cix[k].mt)
        k = (k + 1) % cixCap;
      cix[k] = old[i];
      cixN++;
      cixUsed++;
    }
  free(old);
}
static void cix_put(unsigned long long h1, unsigned h2, long mt) { /* the newer mtime stays */
  pthread_mutex_lock(&cixMu);
  if (!cixCap || (cixUsed + 1) * 2 > cixCap)
    cix_grow();
  if (cixCap) {
    unsigned k = cix_slot(h1, h2);
    int fr = -1;
    for (;; k = (k + 1) % cixCap) {
      if (cix[k].mt == 0)
        break;
      if (cix[k].mt < 0) {
        if (fr < 0)
          fr = (int)k;
        continue;
      }
      if (cix[k].h1 == h1 && cix[k].h2 == h2) {
        if (mt > cix[k].mt)
          cix[k].mt = mt;
        pthread_mutex_unlock(&cixMu);
        return;
      }
    }
    if (fr >= 0)
      k = (unsigned)fr;
    else
      cixUsed++;
    cix[k].h1 = h1;
    cix[k].h2 = h2;
    cix[k].mt = mt;
    cixN++;
  }
  pthread_mutex_unlock(&cixMu);
}
static void cix_del(unsigned long long h1, unsigned h2) {
  pthread_mutex_lock(&cixMu);
  if (cixCap) {
    unsigned k = cix_slot(h1, h2);
    for (unsigned n = 0; n < cixCap && cix[k].mt; n++, k = (k + 1) % cixCap)
      if (cix[k].mt > 0 && cix[k].h1 == h1 && cix[k].h2 == h2) {
        cix[k].mt = -1;
        cixN--;
        break;
      }
  }
  pthread_mutex_unlock(&cixMu);
}
static long cix_get(unsigned long long h1, unsigned h2) {
  long r = 0;
  pthread_mutex_lock(&cixMu);
  if (cixCap) {
    unsigned k = cix_slot(h1, h2);
    for (unsigned n = 0; n < cixCap && cix[k].mt; n++, k = (k + 1) % cixCap)
      if (cix[k].mt > 0 && cix[k].h1 == h1 && cix[k].h2 == h2) {
        r = cix[k].mt;
        break;
      }
  }
  pthread_mutex_unlock(&cixMu);
  return r;
}
int cache_known(const char *key, long maxAge) {
  if (__atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) == CACHE_LIMIT_OFF)
    return 0;
  if (!cixReady)
    return 0;
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  long mt = cix_get(h1, h2);
  return mt > 0 && !(maxAge > 0 && (long)time(NULL) - mt > maxAge);
}
int cache_persistent_enabled(void) {
  return __atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) != CACHE_LIMIT_OFF;
}

/* cache files are written on a thread of their own: a disk write in the middle of a frame was a long frame on the TV
   (its flash can take tens of ms) */
#include <pthread.h>
typedef struct CW {
  int ix; /* a cache file: indexed (taken out again if the write fails) */
  unsigned long long h1;
  unsigned h2;
  char path[1200];
  unsigned char *data;
  size_t len;
  struct CW *next;
} CW;
static CW *cwHead, *cwTail;
static pthread_mutex_t cwMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cwCv = PTHREAD_COND_INITIALIZER;
static int cwThread;
static long long capBytes, keptBytes = -1;
static long long free_bytes(void);
static long long eff_cap(long long kept);
static long long eff_cap_with_free(long long kept, long long fr);
static long prune_dir(long long cap, int index);
/* the writer thread's view of the free space: looked at every 10 s at most (a statvfs each write would be a waste) */
static long long cwFree = -1, cwWritten, cwPendingBytes;
static time_t cwFreeAt;
static long long cw_free(int force) {
  time_t now = time(NULL);
  if (force || now - cwFreeAt >= 10 || cwWritten > 16L * 1024 * 1024) {
    cwFree = free_bytes();
    cwFreeAt = now;
    cwWritten = 0;
  }
  return cwFree;
}
#define FLOOR_BYTES ((long long)SB_CACHE_FLOOR_MB * 1024 * 1024)
/* a prune on the writer thread (so no cache write runs beside it), at most every 5 s: a folder that cannot get under
   its cap (files that will not go) is not scanned again on every write */
static time_t cwPruneAt;
static void cw_prune(void) {
  if (__atomic_load_n(&keptBytes, __ATOMIC_RELAXED) < 0)
    return; /* the prune at start has not finished: it does this */
  time_t now = time(NULL);
  if (now - cwPruneAt < 5)
    return;
  cwPruneAt = now;
  __atomic_store_n(&keptBytes, prune_dir(-1, 0), __ATOMIC_RELAXED);
  cw_free(1);
}
/* below the floor: the cache gives way first (it may be what filled the disk); still below: the copy is not written */
static int cw_full(size_t len) {
  if (__atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) == CACHE_LIMIT_OFF)
    return 1;
  long long fr = cw_free(0);
  if (fr < 0 || (long long)fr - (long long)len >= FLOOR_BYTES)
    return 0;
  cw_prune();
  fr = cw_free(0);
  if (fr < 0 || (long long)fr - (long long)len >= FLOOR_BYTES)
    return 0;
  static time_t logAt;
  time_t now = time(NULL);
  if (now - logAt >= 60) {
    logAt = now;
    fprintf(stderr, "[cache] disk nearly full (%lld MB free): not writing\n", fr / (1024 * 1024));
  }
  return 1;
}
/* a cache file was written: counted into the folder's size (a replaced file counts twice until the next prune, which
   counts again from the disk), and the folder pruned when it is over the cap in force */
static void cw_wrote(size_t len) {
  if (__atomic_load_n(&keptBytes, __ATOMIC_RELAXED) < 0)
    return; /* the prune at start has not finished: it will see this file */
  long long kept = __atomic_add_fetch(&keptBytes, (long long)len, __ATOMIC_RELAXED);
  cwWritten += (long long)len;
  long long fr = cw_free(0);
  if (fr >= 0 && cwWritten > 0) {
    fr -= (long long)len;
    cwFree = fr;
  }
  long long cap = eff_cap_with_free(kept, fr);
  __atomic_store_n(&capBytes, cap, __ATOMIC_RELAXED);
  if (kept > cap)
    cw_prune();
}
static volatile int roomDone;
static void *cw_run(void *a) {
  plat_thread_background(15);
  (void)a;
  for (;;) {
    pthread_mutex_lock(&cwMu);
    while (!cwHead)
      pthread_cond_wait(&cwCv, &cwMu);
    CW *w = cwHead;
    cwHead = w->next;
    if (!cwHead)
      cwTail = NULL;
    pthread_mutex_unlock(&cwMu);
    if (w->ix == -1) { /* cache_room_start: every cache file goes */
      long total = prune_dir(0, 0);
      __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
      long long fr = cw_free(1);
      fprintf(stderr, "[cache] emptied for an update: %lld MB free\n", fr < 0 ? -1LL : fr / (1024 * 1024));
      __atomic_store_n(&roomDone, 1, __ATOMIC_RELEASE);
    } else if (w->ix == -3) { /* Persistent Cache was switched Off */
      long total = prune_dir(0, 0);
      __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
      fprintf(stderr, "[cache] persistent cache disabled and cleared\n");
    } else if (w->ix == -2) { /* a changed Performance setting: apply the new limit */
      long total = prune_dir(-1, 0);
      __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
      cw_free(1);
    } else if (w->ix > 0 && cw_full(w->len)) {
      /* no room or cache disabled: don't persist this copy */
    } else if (!write_all(w->path, w->data, w->len)) {
      /* failed writes are not indexed */
    } else if (w->ix > 0) {
      cix_put(w->h1, w->h2, (long)time(NULL));
      cw_wrote(w->len);
    }
    pthread_mutex_lock(&cwMu);
    if (w->ix > 0 && cwPendingBytes >= (long long)w->len)
      cwPendingBytes -= (long long)w->len;
    pthread_mutex_unlock(&cwMu);
    free(w->data);
    free(w);
  }
  return NULL;
}
#define CW_CACHE_QUEUE_MAX (8LL * 1024 * 1024)
static void write_later_x(const char *path, unsigned char *own, size_t len, int ix, unsigned long long h1,
                          unsigned h2) {
  CW *w = malloc(sizeof *w);
  if (!w) {
    if (!ix)
      write_all(path, own, len); /* state files are more important than a cache copy */
    free(own);
    return;
  }
  w->ix = ix;
  w->h1 = h1;
  w->h2 = h2;
  snprintf(w->path, sizeof w->path, "%s", path);
  w->data = own;
  w->len = len;
  w->next = NULL;
  pthread_mutex_lock(&cwMu);
  if (ix > 0 && ((long long)len > CW_CACHE_QUEUE_MAX || cwPendingBytes > CW_CACHE_QUEUE_MAX - (long long)len)) {
    pthread_mutex_unlock(&cwMu);
    free(w->data);
    free(w); /* cache writes are optional; bound their queued RAM use */
    return;
  }
  if (!cwThread) {
    pthread_t t;
    if (pthread_create(&t, NULL, cw_run, NULL) == 0) {
      pthread_detach(t);
      cwThread = 1;
    }
  }
  if (!cwThread) {
    pthread_mutex_unlock(&cwMu);
    if (!write_all(w->path, w->data, w->len) && ix > 0)
      cix_del(h1, h2);
    else if (ix > 0) {
      cix_put(h1, h2, (long)time(NULL));
      cw_wrote(w->len);
    }
    free(w->data);
    free(w);
    return;
  }
  if (ix > 0)
    cwPendingBytes += (long long)len;
  if (cwTail)
    cwTail->next = w;
  else
    cwHead = w;
  cwTail = w;
  pthread_cond_signal(&cwCv);
  pthread_mutex_unlock(&cwMu);
}
static void write_later(const char *path, unsigned char *own, size_t len) {
  write_later_x(path, own, len, 0, 0, 0);
}
static void cache_path(const char *key, char *out, size_t cap);
void cache_write(const char *key, const unsigned char *data, size_t len) {
  if (__atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) == CACHE_LIMIT_OFF)
    return;
  char p[1200];
  cache_path(key, p, sizeof p);
  unsigned char *c = malloc(len ? len : 1);
  if (!c)
    return;
  memcpy(c, data, len);
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  write_later_x(p, c, len, 1, h1, h2);
}
void store_flush(void) {
  if (!dirty)
    return;
  if (noSave && set_aside())
    noSave = 0;
  if (noSave)
    return; /* (still dirty: the unreadable state.json stays as it is) */
  dirty = 0;
  char *t = cJSON_PrintUnformatted(root);
  if (!t) {
    dirty = 1; /* (still to save: the next flush tries again) */
    return;
  }
  int ok = write_all(path, t, strlen(t));
  if (!ok) {
    fprintf(stderr, "[store] could not write %s\n", path);
    dirty = 1; /* (still to save: the next flush tries again) */
  }
  free(t);
}
/* a sign-out: the old copies of state.json (.bak, .corrupt, .unreadable) still hold the account's sign-in key, so they
   go too. Called after the flush: state.json no longer has the key, and the .bak the next start makes from it has none */
void store_forget_copies(void) {
  static const char *const ext[] = { ".bak", ".corrupt", ".unreadable" };
  for (unsigned i = 0; i < sizeof ext / sizeof *ext; i++) {
    char p[1160];
    snprintf(p, sizeof p, "%s%s", path, ext[i]);
    remove(p);
  }
}
/* while running, the state is printed here and written by the writer thread (the file is a few hundred KB with a
   library); store_flush() at exit writes it at once */
void store_pump(void) {
  if (!dirty || noSave || SDL_GetTicks() - dirtyAt <= 1500)
    return;
  dirty = 0;
  char *t = cJSON_PrintUnformatted(root);
  if (t)
    write_later(path, (unsigned char *)t, strlen(t));
}

/* ---- an account's own data, set aside (profiles) ------------------------------------------- */
typedef struct {
  cJSON *o;
  char path[1300];
} ScopeJob;
static int scopeBusy;
static pthread_mutex_t scopeMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t scopeCv = PTHREAD_COND_INITIALIZER;
static void scope_write(ScopeJob *j) {
  char *t = cJSON_PrintUnformatted(j->o);
  if (t) {
    if (!write_all(j->path, t, strlen(t)))
      fprintf(stderr, "[store] could not write %s\n", j->path);
    free(t);
  }
  cJSON_Delete(j->o);
  free(j);
}
static void *scope_run(void *a) {
  plat_thread_background(15);
  scope_write(a);
  pthread_mutex_lock(&scopeMu);
  scopeBusy--;
  pthread_cond_broadcast(&scopeCv);
  pthread_mutex_unlock(&scopeMu);
  return NULL;
}
static void scope_wait(void) {
  pthread_mutex_lock(&scopeMu);
  while (scopeBusy)
    pthread_cond_wait(&scopeCv, &scopeMu);
  pthread_mutex_unlock(&scopeMu);
} /* (A, B and straight back to A: A's file is complete before it is read) */
void store_scope_swap(const char *from, const char *to, const char *const *keys, int n) {
  char d[1100];
  snprintf(d, sizeof d, "%s/acct", dir);
  mkdir(d, 0755);
  cJSON *o = cJSON_CreateObject();
  for (int i = 0; i < n; i++) {
    cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(root, keys[i]);
    if (v)
      cJSON_AddItemToObject(o, keys[i], v);
  }
  touch();
  if (!from)
    cJSON_Delete(o);
  else {
    ScopeJob *j = malloc(sizeof *j);
    j->o = o;
    snprintf(j->path, sizeof j->path, "%s/%s.json", d, from);
    pthread_t t;
    pthread_mutex_lock(&scopeMu);
    scopeBusy++;
    pthread_mutex_unlock(&scopeMu);
    if (pthread_create(&t, NULL, scope_run, j) == 0)
      pthread_detach(t);
    else {
      pthread_mutex_lock(&scopeMu);
      scopeBusy--;
      pthread_mutex_unlock(&scopeMu);
      scope_write(j);
    }
  }
  scope_wait();
  char p[1300];
  snprintf(p, sizeof p, "%s/%s.json", d, to);
  char *b = read_all(p, NULL);
  cJSON *in = b ? cJSON_Parse(b) : NULL;
  free(b);
  if (in)
    for (int i = 0; i < n; i++) {
      cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(in, keys[i]);
      if (v)
        cJSON_AddItemToObject(root, keys[i], v);
    }
  cJSON_Delete(in);
  touch();
}
void store_scope_forget(const char *prefix) {
  scope_wait();
  char d[1100];
  snprintf(d, sizeof d, "%s/acct", dir);
  DIR *h = opendir(d);
  if (!h)
    return;
  struct dirent *e;
  size_t pl = strlen(prefix);
  while ((e = readdir(h)))
    if (!strncmp(e->d_name, prefix, pl)) {
      char p[1400];
      snprintf(p, sizeof p, "%s/%s", d, e->d_name);
      remove(p);
    }
  closedir(h);
}

/* ---- file cache ---------------------------------------------------------------------------- */
static void cache_path(const char *key, char *out, size_t cap) {
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  snprintf(out, cap, "%s/cache/%016llx%08x", dir, h1, h2);
}
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  if (__atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) == CACHE_LIMIT_OFF)
    return NULL;
  char p[1200];
  cache_path(key, p, sizeof p);
  struct stat st;
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  if (cixReady && !cix_get(h1, h2))
    return NULL; /* (not in the index: no copy; a stat of a missing file can wait seconds behind the writer on the TV's
                    flash) */
  if (stat(p, &st)) {
    cix_del(h1, h2); /* (the index kept right: a miss) */
    return NULL;
  }
  if (maxAge > 0 && time(NULL) - st.st_mtime > maxAge)
    return NULL;
  unsigned char *b = (unsigned char *)read_all(p, len);
#if SB_WEBOS
  /* The app-data filesystem is mounted relatime on webOS. Let the kernel update atime
     coarsely instead of forcing an eMMC metadata write on every cache hit. */
#else
  if (b) {
    struct timespec ts[2] = { { 0, UTIME_NOW }, { 0, UTIME_OMIT } };
    utimensat(AT_FDCWD, p, ts, 0);
  }
#endif
  return b;
}
/* the cache folder is kept under a cap, the least recently used files going first (the TV's app partition has
   little room: a full one breaks installs). Run once at start, on a thread of its own */
typedef struct {
  char name[40];
  time_t at;
  long size; /* -1: removed */
  long mt;
} CEnt;
static int cent_cmp(const void *a, const void *b) {
  time_t x = ((const CEnt *)a)->at, y = ((const CEnt *)b)->at;
  return x < y ? -1 : x > y;
}
long long cache_cap_bytes(void) {
  return __atomic_load_n(&capBytes, __ATOMIC_RELAXED);
}
long long cache_kept_bytes(void) {
  return __atomic_load_n(&keptBytes, __ATOMIC_RELAXED);
}
static long long free_bytes(void) {
  struct statvfs sv;
  if (statvfs(dir, &sv))
    return -1;
  unsigned long long b = (unsigned long long)sv.f_bavail * (unsigned long long)sv.f_frsize;
  return b > 0x7fffffffffffffffULL ? 0x7fffffffffffffffLL : (long long)b;
}
static long long eff_cap_with_free(long long kept, long long fr) {
  int mode = __atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED);
  int value = __atomic_load_n(&cacheLimitValue, __ATOMIC_RELAXED);
  if (mode == CACHE_LIMIT_OFF)
    return 0;
  if (fr < 0)
    return __atomic_load_n(&capBytes, __ATOMIC_RELAXED);
  long long room = kept + fr - FLOOR_BYTES;
  if (room < 0)
    room = 0;
  if (mode == CACHE_LIMIT_FIXED) {
    long long cap = (long long)value * 1024 * 1024;
    return room < cap ? room : cap;
  }
  int pct;
  if (mode == CACHE_LIMIT_CUSTOM) {
    pct = value;
    if (pct < 20 || pct > 50 || pct % 10)
      pct = 30;
  } else { /* CACHE_LIMIT_AUTO */
    pct = 10;
  }
  return room * pct / 100;
}
static long long eff_cap(long long kept) {
  return eff_cap_with_free(kept, free_bytes());
}
static void cache_clear_aux_dir(const char *name) {
  char d[1200];
  snprintf(d, sizeof d, "%s/cache/%s", dir, name);
  DIR *dd = opendir(d);
  if (!dd)
    return;
  struct dirent *de;
  while ((de = readdir(dd))) {
    if (de->d_name[0] == '.')
      continue;
    char p[1400];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", d, de->d_name);
    if (!stat(p, &st) && S_ISREG(st.st_mode))
      remove(p);
  }
  closedir(dd);
}
static int cent_key(const char *name, unsigned long long *h1, unsigned *h2) {
  if (strlen(name) != 24 || strchr(name, '.'))
    return 0;
  char a[17], b[9];
  memcpy(a, name, 16);
  a[16] = 0;
  memcpy(b, name + 16, 8);
  b[8] = 0;
  *h1 = strtoull(a, NULL, 16);
  *h2 = (unsigned)strtoul(b, NULL, 16);
  return 1;
}
/* scans the cache folder (top level, files only); cap < 0: the cap in force; over cap: the least recently used go until
   3/4 of cap is left. index 1: fills the index with what is kept; 0: takes the removed files out of it. Returns the
   size kept. */
static long prune_dir(long long cap, int index) {
  char d[1100];
  snprintf(d, sizeof d, "%s/cache", dir);
  DIR *dd = opendir(d);
  if (!dd)
    return 0;
  int n = 0, ecap = 4096;
  CEnt *e = malloc(ecap * sizeof *e);
  long long total = 0; /* (64 bits: long is 32 on the TV and on Windows) */
  struct dirent *de;
  while ((de = readdir(dd))) {
    if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof e[0].name)
      continue;
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", d, de->d_name);
    struct stat st;
    if (stat(p, &st) || !S_ISREG(st.st_mode))
      continue;
    if (n == ecap) {
      ecap *= 2;
      e = realloc(e, ecap * sizeof *e);
    }
    snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
    e[n].at = st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime;
    e[n].size = st.st_size;
    e[n].mt = st.st_mtime;
    total += st.st_size;
    n++;
  }
  closedir(dd);
  if (cap < 0)
    cap = eff_cap(total); /* (the cap in force, from the size just found) */
  __atomic_store_n(&capBytes, cap, __ATOMIC_RELAXED);
  if (total > cap) {
    qsort(e, n, sizeof *e, cent_cmp);
    long long goal = (long long)cap * 3 / 4;
    int del = 0;
    for (int i = 0; i < n && total > goal; i++) {
      char p[1200];
      snprintf(p, sizeof p, "%s/%s", d, e[i].name);
      if (!remove(p)) {
        total -= e[i].size;
        e[i].size = -1;
        del++;
        unsigned long long h1;
        unsigned h2;
        if (!index && cent_key(e[i].name, &h1, &h2))
          cix_del(h1, h2);
      }
    }
    long long fr = free_bytes();
    fprintf(stderr, "[cache] %d files removed, %lld KB kept (cap %lld MB, %lld MB free)\n", del, total / 1024,
            cap / (1024 * 1024), fr < 0 ? -1LL : fr / (1024 * 1024));
  }
  if (cap == 0) {
    cache_clear_aux_dir("loc");
    cache_clear_aux_dir("pg");
  }
  if (index) {
    /* the index from what the scan found and kept (no file I/O here, the lock is short) */
    for (int i = 0; i < n; i++) {
      unsigned long long h1;
      unsigned h2;
      if (e[i].size < 0 || !cent_key(e[i].name, &h1, &h2))
        continue;
      cix_put(h1, h2, e[i].mt > 0 ? e[i].mt : 1);
    }
  }
  free(e);
  return total > 0x7fffffffLL ? 0x7fffffffL : (long)total;
}
static void *prune_run(void *a) {
  (void)a;
  plat_thread_background(15);
  long total = prune_dir(-1, 1);
  __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
  cixReady = 1;
  return NULL;
}
static void queue_cache_prune(int empty) {
  CW *w = calloc(1, sizeof *w);
  if (!w)
    return; /* the next normal prune will apply the new cap */
  w->ix = empty ? -3 : -2;
  pthread_mutex_lock(&cwMu);
  if (!cwThread) {
    pthread_t t;
    if (pthread_create(&t, NULL, cw_run, NULL) == 0) {
      pthread_detach(t);
      cwThread = 1;
    }
  }
  if (!cwThread) {
    pthread_mutex_unlock(&cwMu);
    free(w);
    long total = prune_dir(empty ? 0 : -1, 0);
    __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
    return;
  }
  if (cwTail)
    cwTail->next = w;
  else
    cwHead = w;
  cwTail = w;
  pthread_cond_signal(&cwCv);
  pthread_mutex_unlock(&cwMu);
}
void cache_prune_configure(int mode, int value) {
  if (mode < CACHE_LIMIT_FIXED || mode > CACHE_LIMIT_OFF)
    mode = CACHE_LIMIT_AUTO;
  if (mode == CACHE_LIMIT_CUSTOM && (value < 20 || value > 50 || value % 10))
    value = 30;
  __atomic_store_n(&cacheLimitValue, value, __ATOMIC_RELAXED);
  __atomic_store_n(&cacheLimitMode, mode, __ATOMIC_RELEASE);
  long long kept = __atomic_load_n(&keptBytes, __ATOMIC_RELAXED);
  if (kept < 0)
    kept = 0;
  __atomic_store_n(&capBytes, eff_cap(kept), __ATOMIC_RELAXED);
  queue_cache_prune(mode == CACHE_LIMIT_OFF);
}
void cache_prune_start(int mode, int value) {
  if (mode < CACHE_LIMIT_FIXED || mode > CACHE_LIMIT_OFF)
    mode = CACHE_LIMIT_AUTO;
  if (mode == CACHE_LIMIT_CUSTOM && (value < 20 || value > 50 || value % 10))
    value = 30;
  __atomic_store_n(&cacheLimitValue, value, __ATOMIC_RELAXED);
  __atomic_store_n(&cacheLimitMode, mode, __ATOMIC_RELEASE);
  __atomic_store_n(&capBytes, eff_cap(0), __ATOMIC_RELAXED);
  pthread_t t;
  if (!pthread_create(&t, NULL, prune_run, NULL))
    pthread_detach(t);
}
int cache_room_start(long needBytes) {
  long long fr = free_bytes();
  if (fr < 0 || fr >= needBytes)
    return 1;
  CW *w = calloc(1, sizeof *w);
  if (!w)
    return 1;
  w->ix = -1; /* the writer thread empties the cache after the writes queued before it */
  __atomic_store_n(&roomDone, 0, __ATOMIC_RELEASE);
  pthread_mutex_lock(&cwMu);
  if (!cwThread) {
    pthread_t t;
    if (pthread_create(&t, NULL, cw_run, NULL) == 0) {
      pthread_detach(t);
      cwThread = 1;
    }
  }
  if (!cwThread) {
    pthread_mutex_unlock(&cwMu);
    free(w);
    return 1; /* (no thread: go on, the install tells if it fails) */
  }
  if (cwTail)
    cwTail->next = w;
  else
    cwHead = w;
  cwTail = w;
  pthread_cond_signal(&cwCv);
  pthread_mutex_unlock(&cwMu);
  return 0;
}
int cache_room_done(void) {
  return __atomic_load_n(&roomDone, __ATOMIC_ACQUIRE);
}
int cache_file(const char *key, long maxAge, char *p, size_t cap) {
  if (__atomic_load_n(&cacheLimitMode, __ATOMIC_RELAXED) == CACHE_LIMIT_OFF)
    return 0;
  cache_path(key, p, cap);
  struct stat st;
  {
    unsigned long long h1;
    unsigned h2;
    cache_hash(key, &h1, &h2);
    if (cixReady) { /* the index knows both whether there is a copy and how old it is: the disk is not asked (a stat of
                       a file that exists waited 2.3 s on the TV's flash behind the writer, on the main thread) */
      long mt = cix_get(h1, h2);
      return mt > 0 && !(maxAge > 0 && (long)time(NULL) - mt > maxAge);
    }
  }
  static int slowLog = -1; /* SB_SLOWLOG: a lookup that waited on the disk is logged (development) */
  if (slowLog < 0)
    slowLog = getenv("SB_SLOWLOG") != NULL;
  Uint64 t0 = slowLog ? SDL_GetPerformanceCounter() : 0;
  int r = stat(p, &st);
  if (slowLog) {
    double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency();
    if (ms > 15)
      fprintf(stderr, "[slow] disk stat %.0f ms (%s)\n", ms, r ? "missing" : "found");
  }
  if (r) {
    unsigned long long h1;
    unsigned h2;
    cache_hash(key, &h1, &h2);
    cix_del(h1, h2);
    return 0;
  }
  return !(maxAge > 0 && time(NULL) - st.st_mtime > maxAge);
}
