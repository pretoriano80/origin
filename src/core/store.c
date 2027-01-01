#include "platform/plat.h"
#include "core/jsonfast.h"
#include "core/stall.h"
#include "core/store.h"
#include "core/storescope.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifndef _WIN32
#include <unistd.h>
#else
#include <io.h>
#endif
#include <dirent.h>
#include <sys/statvfs.h>
#include <SDL2/SDL.h>

#ifndef SB_CACHE_FLOOR_MB
#define SB_CACHE_FLOOR_MB 150 /* the cache gives way before the data partition has less than this free */
#endif
static char dir[1024], path[1100];
static cJSON *root;
static int dirty;
/* a sign-out's copies still to remove: 1 once state.json no longer has the key (a flush that failed leaves them, as the
   .bak the next start would make from state.json would have the key anyway), tried every 5 s, 12 times at most */
static int cleanupPending, cleanupTries;
static Uint32 cleanupAt;
static Uint32 dirtyAt;
static pthread_mutex_t stateMu = PTHREAD_MUTEX_INITIALIZER;
static unsigned long long stateGeneration; /* main thread: most recent submitted snapshot */
static unsigned long long statePersisted; /* most recent durable snapshot; changed under stateMu, read by persisted() */
/* without stateMu: the writer holds that through the whole write, seconds on a TV's flash, and the main thread asks */
static unsigned long long persisted(void) {
  return __atomic_load_n(&statePersisted, __ATOMIC_ACQUIRE);
}
#define SAVE_WAIT_MS 1500u
#define SAVE_RETRY_MAX_MS 60000u
static Uint32 saveWait = SAVE_WAIT_MS;
#define HELD_KEY "profilesKept" /* in state.json only (state_print) */
/* the only changes since the last save can wait this long: a film's place, kept every 10 s while it plays, would print
   the whole state (the library, the addons: megabytes) on the drawing thread each time. A pause, the close, the end and
   the app going to the back save it at once */
#define SAVE_LAZY_MS 60000u
static int dirtyLazy;
static int dirtySoon; /* wanted at once (store_soon): store_busy does not hold it back */
static unsigned long long stateReport; /* atomic: generation and a low bit indicating failure */
static unsigned long long handledReport; /* main thread only */

static void report_state(unsigned long long generation, int ok) {
  unsigned long long report = (generation << 1) | (unsigned)!ok;
  unsigned long long prior = __atomic_load_n(&stateReport, __ATOMIC_RELAXED);
  while (report > prior &&
         !__atomic_compare_exchange_n(&stateReport, &prior, report, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
  }
}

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
static int write_file(const char *p, const void *data, size_t len, int durable) {
  static unsigned seq;
  char tmp[1400];
  int count = snprintf(tmp, sizeof tmp, "%s.%u.tmp", p,
           __sync_add_and_fetch(&seq, 1)); /* the writer thread and the exit flush never share one */
  if (count < 0 || (size_t)count >= sizeof tmp)
    return 0;
  FILE *f = fopen(tmp, "wb");
  if (!f)
    return 0;
  size_t w = fwrite(data, 1, len, f);
  int ok = w == len && fflush(f) == 0;
#ifndef _WIN32
  (void)durable;
  if (ok)
#ifdef __linux__
    ok = fdatasync(fileno(f)) == 0; /* the bytes and the size, not the times: one metadata write less on a TV's flash */
#else
    ok = fsync(fileno(f)) == 0;
#endif
#else
  /* Windows flushes saved user data without making each cache write wait for the disk. */
  if (ok && durable)
    ok = _commit(_fileno(f)) == 0;
#endif
  int closed = fclose(f) == 0; /* the last buffered bytes are written here: a full disk can show only now */
  if (!ok || !closed) {
    remove(tmp);
    return 0;
  }
  if (rename(tmp, p) == 0)
    return 1;
  remove(tmp);
  return 0;
}
int store_write_atomic(const char *p, const void *data, size_t len) {
  return write_file(p, data, len, 1);
}
/* A title added again before 3.3.16 could be saved with freed memory for its year, its name or a picture. Bytes that
   are not UTF-8 make Nuvio refuse the whole library they are sent with, every time. They go; and a short text that has
   control characters too was never one, and is left empty. Only a file with such bytes is gone through */
static int utf8_run(const unsigned char *s) { /* the bytes of the character at s, 0: not one */
  int n = *s < 0x80 ? 1 : *s >= 0xc2 && *s < 0xe0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : *s >= 0xf0 && *s < 0xf5 ? 4 : 0;
  for (int i = 1; i < n; i++)
    if ((s[i] & 0xc0) != 0x80)
      return 0;
  if ((*s == 0xe0 && s[1] < 0xa0) || (*s == 0xed && s[1] > 0x9f) || (*s == 0xf0 && s[1] < 0x90) ||
      (*s == 0xf4 && s[1] > 0x8f))
    return 0; /* (longer than it needs to be, half of a pair, past the last one) */
  return n;
}
static int utf8_ok(const char *t) {
  for (int n; *t; t += n)
    if (!(n = utf8_run((const unsigned char *)t)))
      return 0;
  return 1;
}
static int mend_text(char *s, int empty) { /* empty: it may be left with nothing. 1: it had such bytes */
  if (!s || utf8_ok(s))
    return 0;
  int ctl = 0;
  char *w = s;
  for (const char *p = s; *p;) {
    int k = utf8_run((const unsigned char *)p);
    ctl |= (unsigned char)*p < 0x20 && !strchr("\n\r\t", *p);
    if (!k)
      p++;
    while (k-- > 0)
      *w++ = *p++;
  }
  *w = 0;
  if (ctl && empty && w - s < 1024)
    *s = 0;
  return 1;
}
static int mend(cJSON *n) {
  int done = 0;
  for (; n; n = n->next) {
    if (n->child)
      done += mend(n->child);
    done += mend_text(n->string, 0); /* (a title is kept under its id: the two stay alike) */
    const char *v = n->valuestring;
    if (cJSON_IsString(n) && v) /* (a list or an object kept as text is never emptied) */
      done += mend_text(n->valuestring, *v != '{' && *v != '[' && !(n->string && !strcmp(n->string, "_id")));
  }
  return done;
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
  int torn = r && !utf8_ok(t);
  free(t);
  if (torn)
    fprintf(stderr, "[store] %d damaged texts mended\n", mend(r));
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
#if SB_STATE_MIRROR
/* The data folder may be emptied by the system (tvOS: Library/Caches), and with it the sign-in. The part that is small
   enough for the app's preferences (the sign-in, and every setting that is a short string) is kept there too, sent when
   it changes; a start that finds no state.json takes it back. */
#define MIRROR_MAX (96 * 1024)
#define MIRROR_STR_MAX 4096
static char *mirrorLast;
static int mirrorFail; /* the last copy was not kept: the next flush, or a few seconds on, sends it again */
static unsigned mirrorFailAt;
/* what is kept beside the short strings, with the most bytes of each: the account's name and e-mail; the Kids lock, so
   that a folder the system empties does not end Kids mode; Home's rows and the Catalogue's, picked one by one; and what
   the viewer made on this device alone, which no account gives back */
static const struct {
  const char *key;
  size_t most;
} MIRROR_NODES[] = { { "user", 8192 },          { "deviceKidsLock", 8192 },  { "homeRows", 8192 },
                     { "catalogueRows", 8192 }, { "spProfiles", 8192 },      { "cwDismissed", 8192 },
                     { "recsDismissed", 8192 }, { "recsDismissedTT", 8192 }, { "savedCollections", 32768 } };
static size_t mirror_most(const cJSON *it) { /* 0: not kept */
  if (!it->string)
    return 0;
  if (cJSON_IsString(it))
    return it->valuestring && strlen(it->valuestring) <= MIRROR_STR_MAX ? MIRROR_MAX : 0;
  for (size_t i = 0; i < sizeof MIRROR_NODES / sizeof *MIRROR_NODES; i++)
    if (!strcmp(it->string, MIRROR_NODES[i].key))
      return cJSON_IsObject(it) || cJSON_IsArray(it) ? MIRROR_NODES[i].most : 0;
  return 0;
}
/* the same for files of the data folder that no account gives back: the viewer's own playlists, imported collections
   and keys, as {"<name>": its text}. A file over its most bytes is left out; of the playlists their names, addresses
   and locks go all the same */
#define MIRROR_FILES "files"
static struct {
  const char *name;
  size_t most;
  long long at, size; /* the file's, when it was read */
  char *text; /* NULL: not there, or too long */
} mirrorFiles[] = { { "iptv-lists.json", 65536, 0, -1, NULL },
                    { "collections.json", 32768, 0, -1, NULL },
                    { "tmdb.key", 1024, 0, -1, NULL },
                    { "tmdb.key.src", 1024, 0, -1, NULL },
                    { "trakt.key", 1024, 0, -1, NULL } };
#define NMIRRORFILES ((int)(sizeof mirrorFiles / sizeof *mirrorFiles))
static char *lists_short(const char *text) { /* without what a fetch of the playlist or the viewer can make again */
  cJSON *a = cJSON_Parse(text), *o;
  cJSON_ArrayForEach(o, a) {
    cJSON *prefs = cJSON_DetachItemFromObjectCaseSensitive(o, "prefs"),
          *pin = cJSON_DetachItemFromObjectCaseSensitive(prefs, "pin");
    cJSON_Delete(prefs);
    cJSON_DeleteItemFromObjectCaseSensitive(o, "order");
    cJSON_DeleteItemFromObjectCaseSensitive(o, "ids");
    if (pin && (prefs = cJSON_AddObjectToObject(o, "prefs")))
      cJSON_AddItemToObject(prefs, "pin", pin);
    else
      cJSON_Delete(pin);
  }
  char *t = cJSON_IsArray(a) ? cJSON_PrintUnformatted(a) : NULL;
  cJSON_Delete(a);
  return t;
}
static void mirror_file_read(int i) {
  char p[1200];
  struct stat st;
  snprintf(p, sizeof p, "%s/%s", dir, mirrorFiles[i].name);
  int there = stat(p, &st) == 0;
  long long at = there ? (long long)st.st_mtime : 0, size = there ? (long long)st.st_size : -1;
  if (at == mirrorFiles[i].at && size == mirrorFiles[i].size && time(NULL) - at > 2)
    return; /* (one written a moment ago may be written again within the same second) */
  mirrorFiles[i].at = at;
  mirrorFiles[i].size = size;
  free(mirrorFiles[i].text);
  char *t = mirrorFiles[i].text = there ? read_all(p, NULL) : NULL;
  if (t && !i && strlen(t) > mirrorFiles[i].most) {
    mirrorFiles[i].text = lists_short(t);
    free(t);
  }
  if (mirrorFiles[i].text && strlen(mirrorFiles[i].text) > mirrorFiles[i].most) {
    free(mirrorFiles[i].text);
    mirrorFiles[i].text = NULL;
  }
}
static int mirror_files_add(cJSON *o) { /* 0: no memory */
  cJSON *files = NULL;
  for (int i = 0; i < NMIRRORFILES; i++) {
    mirror_file_read(i);
    if (!mirrorFiles[i].text || !*mirrorFiles[i].text)
      continue;
    if ((!files && !(files = cJSON_AddObjectToObject(o, MIRROR_FILES))) ||
        !cJSON_AddStringToObject(files, mirrorFiles[i].name, mirrorFiles[i].text))
      return 0;
  }
  return 1;
}
static void mirror_files_back(const cJSON *files) { /* the emptied folder has them again */
  for (int i = 0; i < NMIRRORFILES; i++) {
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(files, mirrorFiles[i].name);
    char p[1200];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", dir, mirrorFiles[i].name);
    if (cJSON_IsString(t) && t->valuestring && stat(p, &st) != 0)
      store_write_atomic(p, t->valuestring, strlen(t->valuestring));
  }
}
static void mirror_failed(void) { /* the snapshot could not be made or kept: the copy kept so far stays, the next flush tries again */
  mirrorFail = 1;
  mirrorFailAt = SDL_GetTicks();
  free(mirrorLast);
  mirrorLast = NULL;
}
static void mirror_sync(void) {
  if (!root)
    return;
  cJSON *o = cJSON_CreateObject();
  if (!o) {
    mirror_failed();
    return;
  }
  size_t total = 0;
  cJSON *it;
  cJSON_ArrayForEach(it, root) {
    size_t most = mirror_most(it);
    if (!most)
      continue;
    size_t n = cJSON_IsString(it) ? strlen(it->valuestring) + strlen(it->string) + 8 : 0;
    cJSON *c = cJSON_Duplicate(it, 1);
    if (!c) { /* no memory: a snapshot without this one would replace a good copy (a sign-out, a sign-in left out) */
      cJSON_Delete(o);
      mirror_failed();
      return;
    }
    if (!n) {
      char *t = cJSON_PrintUnformatted(c);
      if (!t) {
        cJSON_Delete(c);
        cJSON_Delete(o);
        mirror_failed();
        return;
      }
      n = strlen(t) + strlen(it->string) + 4;
      free(t);
      if (n > most) {
        cJSON_Delete(c);
        continue;
      }
    }
    if (total + n > MIRROR_MAX) {
      cJSON_Delete(c);
      continue;
    }
    total += n;
    if (!cJSON_AddItemToObject(o, it->string, c)) {
      cJSON_Delete(c);
      cJSON_Delete(o);
      mirror_failed();
      return;
    }
  }
  char *t = mirror_files_add(o) ? cJSON_PrintUnformatted(o) : NULL;
  cJSON_Delete(o);
  if (!t) {
    mirror_failed();
    return;
  }
  if (mirrorLast && !strcmp(mirrorLast, t)) {
    free(t);
    return;
  }
  int ok = plat_state_mirror_save(t);
  if (ok) {
    mirrorFail = 0;
    free(mirrorLast);
    mirrorLast = t;
  } else { /* not kept: nothing is remembered as sent, so the next flush writes it again */
    free(t);
    mirror_failed();
  }
}
static cJSON *mirror_restore(void) {
  char *t = plat_state_mirror_load();
  if (!t)
    return NULL;
  cJSON *r = cJSON_Parse(t);
  if (r && !cJSON_IsObject(r)) {
    cJSON_Delete(r);
    r = NULL;
  }
  if (r) {
    cJSON *files = cJSON_DetachItemFromObjectCaseSensitive(r, MIRROR_FILES);
    mirror_files_back(files);
    cJSON_Delete(files);
    free(mirrorLast);
    mirrorLast = t; /* (what the preferences hold: not sent again until it changes) */
  } else
    free(t);
  return r;
}
#endif
/* what write_file() left when the app ended in the middle of a save ("state.json.7.tmp", "state.json.bak.3.tmp"): each
   can hold a sign-in, and nobody else removes them. Not one of the last minute, which another copy of the app may be
   writing */
static void temps_clear(const char *folder) {
  DIR *h = opendir(folder);
  struct dirent *e;
  time_t now = time(NULL);
  while (h && (e = readdir(h))) {
    size_t n = strlen(e->d_name), k = n > 4 ? n - 4 : 0; /* k: where ".tmp" begins, then its number */
    char p[1400];
    struct stat st;
    if (!k || strcmp(e->d_name + k, ".tmp") || !strstr(e->d_name, ".json"))
      continue;
    while (k > 1 && e->d_name[k - 1] >= '0' && e->d_name[k - 1] <= '9')
      k--;
    if (k == n - 4 || e->d_name[k - 1] != '.' || snprintf(p, sizeof p, "%s/%s", folder, e->d_name) >= (int)sizeof p)
      continue;
    if (stat(p, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mtime < now - 60 || st.st_mtime > now + 60))
      remove(p);
  }
  if (h)
    closedir(h);
}
void store_init(const char *dataDir) {
  pthread_mutex_lock(&stateMu);
  cleanupPending = cleanupTries = 0;
  __atomic_store_n(&statePersisted, ++stateGeneration,
                   __ATOMIC_RELEASE); /* retire snapshots belonging to the previous store */
  report_state(stateGeneration, 1);
  saveWait = SAVE_WAIT_MS;
  snprintf(dir, sizeof dir, "%s", dataDir);
  snprintf(path, sizeof path, "%s/state.json", dir);
  pthread_mutex_unlock(&stateMu);
  /* A damaged state.json (a cut write, a full disk) used to be replaced by an empty one and the next save wrote over
     the evidence: the account's sign-in and library were gone. Now it is kept as state.json.corrupt, the last good
     copy (state.json.bak, made from each start that read a good file) is used, and only without either does the app
     start empty. */
  char bak[1120], bad[1120];
  snprintf(bak, sizeof bak, "%s.bak", path);
  snprintf(bad, sizeof bad, "%s.corrupt", path);
  int present = 0;
  dirty = dirtyLazy = dirtySoon = 0;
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
    if (good && !store_write_atomic(bak, good, n))
      fprintf(stderr, "[store] could not write %s\n", bak);
    free(good);
  } else if ((root = load_json(bak, NULL))) {
    /* None there, but the last good copy is: a damaged state.json was set aside and the copy that ran in its place was
       never written back (a full disk, a crash before the first save). A sign-out removes the copy, so this is not one
     */
    fprintf(stderr, "[store] there is no state.json: using the last good copy, state.json.bak\n");
    dirty = 1;
    dirtyAt = 0;
  }
#if SB_STATE_MIRROR
  if (!root && present == 0) { /* no state.json and no last good copy: the system emptied the folder, or this is a first start */
    root = mirror_restore();
    if (root) {
      fprintf(stderr, "[store] state.json was gone: the sign-in and settings come back from the app's preferences\n");
      dirty = 1; /* (written back at once, as the .bak's are above) */
      dirtyAt = 0;
    }
  }
#endif
  if (!root)
    root = cJSON_CreateObject();
  cJSON *held = cJSON_DetachItemFromObjectCaseSensitive(root, HELD_KEY);
  if (held) {
    storescope_held_from(held);
    dirty = 1; /* (their files are tried at once) */
    dirtyAt = 0;
  }
  char c[1100];
  snprintf(c, sizeof c, "%s/cache", dir);
  mkdir(c, 0755);
  temps_clear(dir);
  /* the profiles' own files: whoever writes one counts on the folder (an Apple TV can empty the data folder, and the
     session comes back without it) */
  snprintf(c, sizeof c, "%s/acct", dir);
  mkdir(c, 0755);
  temps_clear(c);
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
      ixCap = ix ? cap : 0;
    }
    if (!ix) { /* no memory for the index: the root is walked, as it was before the index */
      for (cJSON *it = root->child; it; it = it->next)
        if (it->string && !strcmp(it->string, k))
          return it;
      ixStale = 1;
      return NULL;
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
  if (!ix) {
    for (cJSON *it = root->child; it; it = it->next)
      if (it->string && !strcmp(it->string, k))
        return it;
    return NULL;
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
  dirtyLazy = 0;
  dirtyAt = SDL_GetTicks();
  ixStale = 1;
  serial++;
}
void store_soon(void) {
  dirtyLazy = 0;
  dirtySoon = 1;
  dirtyAt = SDL_GetTicks() - (Uint32)saveWait - 1;
}
void store_touch_lazy(void) {
  if (!dirty) { /* (a change already waiting keeps its wait; a second one here does not push the save back) */
    dirty = dirtyLazy = 1;
    dirtyAt = SDL_GetTicks();
  }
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
static int cixIncomplete; /* a missed insertion makes negative lookups unreliable (until a rescan, cix_rescan_tick) */
static unsigned cixMisses; /* insertions missed so far (under cixMu) */
static int cixReady; /* the scan at start is done */
static int index_ready(void) {
  return __atomic_load_n(&cixReady, __ATOMIC_ACQUIRE) && !__atomic_load_n(&cixIncomplete, __ATOMIC_ACQUIRE);
}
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
    unsigned probes = 0;
    for (; probes < cixCap; probes++, k = (k + 1) % cixCap) {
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
    else if (probes == cixCap) {
      cixMisses++;
      __atomic_store_n(&cixIncomplete, 1, __ATOMIC_RELEASE);
      pthread_mutex_unlock(&cixMu);
      return;
    }
    else
      cixUsed++;
    cix[k].h1 = h1;
    cix[k].h2 = h2;
    cix[k].mt = mt;
    cixN++;
  } else {
    cixMisses++;
    __atomic_store_n(&cixIncomplete, 1, __ATOMIC_RELEASE);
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
  if (!index_ready() || !cache_persistent_enabled())
    return 0;
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  long mt = cix_get(h1, h2);
  return mt > 0 && !(maxAge > 0 && (long)time(NULL) - mt > maxAge);
}

/* cache files are written on a thread of their own: a disk write in the middle of a frame was a long frame on the TV
   (its flash can take tens of ms) */
#include <pthread.h>
typedef struct CW {
  int ix; /* a cache file: indexed (taken out again if the write fails); CW_TOUCH: a read one, its access time set */
  unsigned long long generation; /* zero for cache jobs */
  unsigned long long h1;
  unsigned h2;
  char path[1200];
  unsigned char *data;
  size_t len;
  struct CW *next;
} CW;
static CW *cwHead, *cwTail, *cwNow; /* cwNow: the one being written */
static pthread_mutex_t cwMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cwCv = PTHREAD_COND_INITIALIZER;
static int cwThread;
#define CW_TOUCH 2
static int cwTouches; /* (under cwMu) access times waiting: past 256 a read's is not kept, the order is near enough */
static int cacheLimitMode, cacheLimitValue; /* atomic: Settings > Performance > Persistent Cache (CACHE_LIMIT_*) */
static long long cwPending; /* (under cwMu) bytes of cache copies waiting to be written */
#define CW_PENDING_MAX (8LL * 1024 * 1024)
#define CW_LIMIT (-2) /* a changed limit: prune to it (Off: every cache file goes) */
static long long capBytes, keptBytes = -1; /* atomic (64 bits: a share of a large disk) */
static long long free_bytes(void);
static long long eff_cap_with_free(long long kept, long long fr);
static long long prune_dir(long long cap, int index);
int cache_persistent_enabled(void) {
  return __atomic_load_n(&cacheLimitMode, __ATOMIC_ACQUIRE) != CACHE_LIMIT_OFF;
}
/* the writer thread's view of the free space: looked at every 10 s at most (a statvfs each write would be a waste) */
static long long cwFree = -1, cwWritten;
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
  if (!cache_persistent_enabled())
    return 1;
  long long fr = cw_free(0);
  if (fr < 0 || fr - (long long)len >= FLOOR_BYTES)
    return 0;
  cw_prune();
  fr = cw_free(0);
  if (fr < 0 || fr - (long long)len >= FLOOR_BYTES)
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
    fr -= (long long)len; /* (a number from before this file; a fresh one, cwWritten 0, already has it) */
    cwFree = fr;
  }
  if (kept > eff_cap_with_free(kept, fr))
    cw_prune();
}
static volatile int roomDone;
/* waited: when the write itself began (the writer thread may be in the middle of one) */
static int write_state(const char *p, const void *data, size_t len, unsigned long long generation, double *waited) {
  pthread_mutex_lock(&stateMu);
  if (waited)
    *waited = stall_now();
  int ok = 1;
  if (generation > statePersisted) {
    ok = store_write_atomic(p, data, len);
#ifndef _WIN32
    if (ok) { /* persist the newly renamed entry as well as the file bytes */
      int dfd = open(dir, O_RDONLY | O_DIRECTORY);
      ok = dfd >= 0 && fsync(dfd) == 0;
      if (dfd >= 0)
        close(dfd);
    }
#endif
    if (ok)
      __atomic_store_n(&statePersisted, generation, __ATOMIC_RELEASE);
    report_state(generation, ok);
  }
  pthread_mutex_unlock(&stateMu);
  return ok;
}
static int write_job(const CW *w) {
  if (w->generation)
    return write_state(w->path, w->data, w->len, w->generation, NULL);
  return write_file(w->path, w->data, w->len, 0);
}
static void *cw_run(void *a) {
  plat_thread_background(15);
  (void)a;
  for (;;) {
    pthread_mutex_lock(&cwMu);
    while (!cwHead)
      pthread_cond_wait(&cwCv, &cwMu);
    CW *w = cwNow = cwHead;
    cwHead = w->next;
    if (!cwHead)
      cwTail = NULL;
    cwTouches -= w->ix == CW_TOUCH;
    if (w->ix == 1)
      cwPending -= (long long)w->len;
    pthread_mutex_unlock(&cwMu);
    if (w->ix == CW_TOUCH) { /* last used: the access time (the change time says how fresh it is) */
      struct timespec ts[2] = { { 0, UTIME_NOW }, { 0, UTIME_OMIT } };
      utimensat(AT_FDCWD, w->path, ts, 0);
    } else if (w->ix == CW_LIMIT) {
      if (__atomic_load_n(&keptBytes, __ATOMIC_RELAXED) >= 0) /* (else the scan at start applies the limit) */
        __atomic_store_n(&keptBytes, prune_dir(-1, 0), __ATOMIC_RELAXED);
      cw_free(1);
    } else if (w->ix < 0) { /* cache_room_start: every cache file goes (here, so that no write runs beside it) */
      long long total = prune_dir(0, 0);
      __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
      long long fr = cw_free(1);
      fprintf(stderr, "[cache] emptied for an update: %lld MB free\n", fr < 0 ? -1LL : fr / (1024 * 1024));
      __atomic_store_n(&roomDone, 1, __ATOMIC_RELEASE);
    } else if (w->ix && cw_full(w->len)) { /* no room: the copy is not written */
      cix_del(w->h1, w->h2);
    } else if (!write_job(w)) {
      if (w->ix)
        cix_del(w->h1, w->h2);
    } else if (w->ix) {
      cw_wrote(w->len);
    }
    pthread_mutex_lock(&cwMu);
    cwNow = NULL;
    pthread_mutex_unlock(&cwMu);
    free(w->data);
    free(w);
  }
  return NULL;
}
static int cw_started(void) { /* under cwMu */
  if (!cwThread) {
    pthread_t t;
    if (pthread_create(&t, NULL, cw_run, NULL) == 0) {
      pthread_detach(t);
      cwThread = 1;
    }
  }
  return cwThread;
}
static void write_later_x(const char *path, unsigned char *own, size_t len, int ix, unsigned long long h1,
                          unsigned h2, unsigned long long generation) {
  CW *w = malloc(sizeof *w); /* (own: malloc'd, taken) */
  if (!w) {
    if (ix)
      cix_del(h1, h2);
    if (generation)
      report_state(generation, 0);
    free(own);
    return;
  }
  w->ix = ix;
  w->generation = generation;
  w->h1 = h1;
  w->h2 = h2;
  snprintf(w->path, sizeof w->path, "%s", path);
  w->data = own;
  w->len = len;
  w->next = NULL;
  pthread_mutex_lock(&cwMu);
  if (ix && (long long)len > CW_PENDING_MAX - cwPending) { /* cache copies are optional: the memory they wait in is bounded */
    pthread_mutex_unlock(&cwMu);
    cix_del(h1, h2);
    free(w->data);
    free(w);
    return;
  }
  if (!cw_started()) {
    pthread_mutex_unlock(&cwMu);
    if (!write_job(w) && ix)
      cix_del(h1, h2);
    free(w->data);
    free(w);
    return;
  }
  if (ix)
    cwPending += (long long)len;
  if (generation) {
    /* The state is a few hundred KB the sign-in and settings live in: it goes ahead of the pictures waiting to be
       written (each with its own fsync, a long queue on a TV's flash), and only the newest copy is kept waiting */
    for (CW **pp = &cwHead, *q = NULL; *pp; q = *pp, pp = &(*pp)->next) {
      if ((*pp)->generation) {
        CW *old = *pp;
        *pp = old->next;
        if (cwTail == old)
          cwTail = q;
        free(old->data);
        free(old);
        break;
      }
    }
    w->next = cwHead;
    cwHead = w;
    if (!cwTail)
      cwTail = w;
  } else if (cwTail) {
    cwTail->next = w;
    cwTail = w;
  } else {
    cwHead = cwTail = w;
  }
  pthread_cond_signal(&cwCv);
  pthread_mutex_unlock(&cwMu);
}
static void cache_path(const char *key, char *out, size_t cap);
void cache_write(const char *key, const unsigned char *data, size_t len) {
  if (!cache_persistent_enabled())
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
  cix_put(h1, h2, (long)time(NULL)); /* (the file will be there: asked about at once) */
  write_later_x(p, c, len, 1, h1, h2, 0);
}
/* The state as it is saved: with it, the profiles whose own files could not be written, which are nowhere else. NULL:
   no memory */
static char *state_print(void) {
  int ok;
  cJSON *held = storescope_held_refs(&ok);
  if (!ok || (held && !cJSON_AddItemToObject(root, HELD_KEY, held))) {
    cJSON_Delete(held);
    return NULL;
  }
  static size_t was;
  char *t = json_print_fast(root, was ? was + was / 16 : 0);
  was = t ? strlen(t) : 0;
  if (held)
    cJSON_Delete(cJSON_DetachItemViaPointer(root, held));
  return t;
}
int store_failing(void) {
  return saveWait >= 4 * SAVE_WAIT_MS;
}
/* the state printed here, and written by the writer thread. Its generation; 0: no memory */
static unsigned long long save_later(void) {
  storescope_held_retry();
  unsigned long long generation = ++stateGeneration;
#if SB_STATE_MIRROR
  mirror_sync();
#endif
  char *t = state_print();
  if (!t) {
    report_state(generation, 0);
    return 0;
  }
  dirty = dirtyLazy = dirtySoon = 0;
  write_later_x(path, (unsigned char *)t, strlen(t), 0, 0, 0, generation);
  return generation;
}
int store_flush(void) {
  storescope_held_retry(); /* (a profile's data that could not be written at a switch) */
#if SB_STATE_MIRROR
  int mirrorPending = mirrorFail;
#else
  int mirrorPending = 0;
#endif
  if (!dirty && !mirrorPending) {
    if (persisted() == stateGeneration) {
      if (cleanupPending)
        store_forget_copies();
      return 1;
    }
  }
  if (noSave && set_aside())
    noSave = 0;
  if (noSave)
    return 0; /* (still dirty: the unreadable state.json stays as it is) */
  double stall0 = stall_begin(), textAt = 0, writeAt = 0;
  dirty = dirtyLazy = dirtySoon = 0;
#if SB_STATE_MIRROR
  mirror_sync();
#endif
  char *t = state_print();
  if (!t) {
    dirty = 1; /* (still to save: the next flush tries again) */
    return 0;
  }
  size_t len = strlen(t);
  if (stall0 > 0)
    textAt = stall_now();
  int ok = write_state(path, t, len, ++stateGeneration, &writeAt);
  double held = stall_over(stall0);
  if (held > 0 && textAt > 0)
    fprintf(
        stderr,
        "[stall] %.0f ms: saving state.json, %zu KB (made ready %.0f, waited for another save %.0f, written %.0f)\n",
        held, len / 1024, textAt - stall0, writeAt - textAt, stall0 + held - writeAt);
  if (!ok) {
    fprintf(stderr, "[store] could not write %s\n", path);
    dirty = 1; /* (still to save: the next flush tries again) */
  } else
    saveWait = SAVE_WAIT_MS;
  free(t);
  if (ok && cleanupPending)
    store_forget_copies(); /* (a sign-out's copies, owed since state.json had the key) */
  return ok;
}
/* The latest state on its way to the disk, written by the writer thread: the caller asks store_save_state() until it
   is there, and nothing waits for the flash. 0: it could not be started */
unsigned long long store_save_begin(void) {
  if (noSave)
    return store_flush() ? stateGeneration : 0; /* (the file nothing may be written over is moved aside first) */
  unsigned long long generation = stateGeneration;
  if (!dirty &&
      (persisted() == generation || !(__atomic_load_n(&stateReport, __ATOMIC_RELAXED) == ((generation << 1) | 1))))
    return generation; /* there already, or on its way */
  return save_later();
}
int store_save_state(unsigned long long generation) {
  if (persisted() >= generation)
    return 1;
  unsigned long long report = __atomic_load_n(&stateReport, __ATOMIC_RELAXED);
  return (report >> 1) >= generation && (report & 1) ? -1 : 0;
}
/* Changes one top-level branch and returns only when state.json holds it (written, synced). The live state keeps the
   change only if the write succeeded: on failure the branch is put back as it was, so what the app shows and what a
   restart reads cannot differ. For a record that gates behaviour (the Kids lock), unlike store_set_node, which is saved
   a moment later. Takes n (NULL removes the branch). 1: saved; 0: not saved, nothing changed */
int store_commit_node(const char *k, cJSON *n) {
  const cJSON *was = find(k);
  cJSON *keep = was ? cJSON_Duplicate(was, 1) : NULL;
  if (was && !keep) {
    cJSON_Delete(n);
    return 0;
  }
  if (!store_set_node(k, n)) {
    cJSON_Delete(keep);
    return 0;
  }
  if (store_flush()) {
    cJSON_Delete(keep);
    return 1;
  }
  if (keep)
    store_set_node(k, keep); /* (it frees keep itself when there is no memory) */
  else
    store_remove(k);
  return 0;
}
/* a sign-out: the old copies of state.json (.bak, .corrupt, .unreadable) still hold the account's sign-in key, so they
   go too. Retry removal while running if a file was temporarily unavailable. */
int store_forget_copies(void) {
  cleanupPending = 0;
  cleanupAt = SDL_GetTicks();
  cleanupTries++;
  static const char *const ext[] = { ".bak", ".corrupt", ".unreadable" };
  for (unsigned i = 0; i < sizeof ext / sizeof *ext; i++) {
    char p[1160];
    snprintf(p, sizeof p, "%s%s", path, ext[i]);
    if (remove(p) && errno != ENOENT)
      cleanupPending = 1;
  }
  if (cleanupPending && cleanupTries >= 12) {
    cleanupPending = 0;
    fprintf(stderr, "[store] an old copy of the state could not be removed; left as it is\n");
  }
  return !cleanupPending;
}
static int state_current(void) {
  return !dirty && persisted() == stateGeneration;
}
int store_sign_out(void) {
  cleanupTries = 0;
  if (store_flush())
    return store_forget_copies();
  cleanupPending = 1; /* (removed once a later write has state.json without the key) */
  cleanupAt = SDL_GetTicks();
  return 0;
}
/* while running, the state is printed here and written by the writer thread (the file is a few hundred KB with a
   library); store_flush() at exit writes it at once */
static void prune_retry(void);
static void cix_rescan_tick(void);
#define HOLD_MS 6000u
static int busyNow;
void store_busy(int on) {
  busyNow = on;
}
void store_pump(void) {
  prune_retry();
  storescope_pump(); /* (a grant replaced in a profile set aside, a removed key still in a copy) */
  cix_rescan_tick();
  if (cleanupPending && cleanupTries < 12 && SDL_GetTicks() - cleanupAt >= 5000) {
    if (state_current())
      store_forget_copies();
    else { /* (after the 12th, only a flush that writes state.json removes them: the exit's) */
      cleanupTries++;
      cleanupAt = SDL_GetTicks();
    }
  }
  unsigned long long report = __atomic_load_n(&stateReport, __ATOMIC_RELAXED);
  if (report != handledReport) {
    handledReport = report;
    if ((report >> 1) == stateGeneration) {
      if (report & 1) {
        dirty = 1;
        dirtyAt = SDL_GetTicks();
        saveWait = saveWait >= SAVE_RETRY_MAX_MS / 2 ? SAVE_RETRY_MAX_MS : saveWait * 2;
      } else {
        saveWait = SAVE_WAIT_MS;
      }
    }
  }
#if SB_STATE_MIRROR
  if (mirrorFail && !dirty && SDL_GetTicks() - mirrorFailAt > 5000) { /* the second copy is tried again */
    dirty = 1;
    dirtyAt = SDL_GetTicks() - saveWait - 1;
  }
#endif
  if (!dirty || noSave || SDL_GetTicks() - dirtyAt <= (dirtyLazy && saveWait < SAVE_LAZY_MS ? SAVE_LAZY_MS : saveWait))
    return;
  if (busyNow && !dirtySoon && SDL_GetTicks() - dirtyAt <= saveWait + HOLD_MS)
    return;
  save_later();
}

/* ---- an account's own data, set aside (profiles): core/storescope.c ---- */
cJSON *store_root_live(void) {
  return root;
}
void store_root_touched(void) {
  touch();
}
char *store_read_file(const char *p, size_t *len) {
  return read_all(p, len);
}
cJSON *store_load_json(const char *p, int *present) {
  return load_json(p, present);
}

/* ---- file cache ---------------------------------------------------------------------------- */
static void cache_path(const char *key, char *out, size_t cap) {
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  snprintf(out, cap, "%s/cache/%016llx%08x", dir, h1, h2);
}
/* a read copy's access time is set on the writer thread, behind its writes: on the main thread that metadata write
   waited behind them on the TV's flash */
static void touch_later(const char *p) {
#if SB_WEBOS
  (void)p; /* the app's data is mounted relatime: the kernel keeps a coarse access time, with no flash write per read */
  return;
#endif
  pthread_mutex_lock(&cwMu);
  CW *w = cwTouches < 256 && cw_started() ? calloc(1, sizeof *w) : NULL;
  if (w) {
    w->ix = CW_TOUCH;
    snprintf(w->path, sizeof w->path, "%s", p);
    if (cwTail)
      cwTail->next = w;
    else
      cwHead = w;
    cwTail = w;
    cwTouches++;
    pthread_cond_signal(&cwCv);
  }
  pthread_mutex_unlock(&cwMu);
}
/* a copy still on its way to the disk (its newest, malloc'd): the index knows it already, the folder does not */
static unsigned char *cw_waiting(const char *p, size_t *len) {
  unsigned char *b = NULL;
  pthread_mutex_lock(&cwMu);
  const CW *at = cwNow && cwNow->ix == 1 && !strcmp(cwNow->path, p) ? cwNow : NULL;
  for (const CW *w = cwPending ? cwHead : NULL; w; w = w->next)
    if (w->ix == 1 && !strcmp(w->path, p))
      at = w;
  if (at && (b = malloc(at->len + 1))) {
    memcpy(b, at->data, at->len);
    b[at->len] = 0; /* (as a read file's) */
    if (len)
      *len = at->len;
  }
  pthread_mutex_unlock(&cwMu);
  return b;
}
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  if (!cache_persistent_enabled())
    return NULL;
  char p[1200];
  cache_path(key, p, sizeof p);
  unsigned long long h1;
  unsigned h2;
  cache_hash(key, &h1, &h2);
  if (index_ready()) { /* the index knows whether there is a copy and how old it is: no stat (one of a missing file, or
                          of one that exists, can wait seconds behind the writer on the TV's flash) */
    long mt = cix_get(h1, h2);
    if (mt <= 0 || (maxAge > 0 && (long)time(NULL) - mt > maxAge))
      return NULL;
  } else {
    struct stat st;
    if (stat(p, &st)) {
      cix_del(h1, h2); /* (the index kept right: a miss) */
      return NULL;
    }
    if (maxAge > 0 && time(NULL) - st.st_mtime > maxAge)
      return NULL;
  }
  unsigned char *b = cw_waiting(p, len);
  if (b)
    return b;
  errno = 0;
  b = (unsigned char *)read_all(p, len);
  if (b)
    touch_later(p);
  else if (errno == ENOENT)
    cix_del(h1, h2); /* (the index kept right: a miss) */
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
  return (long long)((unsigned long long)sv.f_bavail * sv.f_frsize);
}
/* the cap in force: a fixed size, or a share of the room there is (what the cache holds and the free space above the
   floor); the free space stays above the floor either way. fr < 0: not known, the cap as last worked out */
static long long eff_cap_with_free(long long kept, long long fr) {
  int mode = __atomic_load_n(&cacheLimitMode, __ATOMIC_ACQUIRE);
  int value = __atomic_load_n(&cacheLimitValue, __ATOMIC_RELAXED);
  if (mode == CACHE_LIMIT_OFF)
    return 0;
  long long fixed = (long long)value * 1024 * 1024;
  if (fr < 0)
    return mode == CACHE_LIMIT_FIXED ? fixed : __atomic_load_n(&capBytes, __ATOMIC_RELAXED);
  long long room = kept + fr - FLOOR_BYTES;
  if (room < 0)
    room = 0;
  if (mode == CACHE_LIMIT_FIXED)
    return room < fixed ? room : fixed;
  return room * (mode == CACHE_LIMIT_CUSTOM ? value : 10) / 100;
}
/* Persistent Cache was switched off: the folders of other modules' small files go too (tmdb.c, parental.c) */
static void clear_aux_dir(const char *name) {
  char d[1200];
  snprintf(d, sizeof d, "%s/cache/%s", dir, name);
  DIR *dd = opendir(d);
  if (!dd)
    return;
  struct dirent *de;
  while ((de = readdir(dd))) {
    char p[1500];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", d, de->d_name);
    if (de->d_name[0] != '.' && !stat(p, &st) && S_ISREG(st.st_mode))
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
static long long prune_dir(long long cap, int index) {
  char d[1100];
  snprintf(d, sizeof d, "%s/cache", dir);
  DIR *dd = opendir(d);
  if (!dd)
    return 0;
  int n = 0, ecap = 4096;
  CEnt *e = malloc(ecap * sizeof *e);
  if (!e) {
    closedir(dd);
    return 0;
  }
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
      CEnt *grown = realloc(e, (size_t)ecap * 2 * sizeof *e);
      if (!grown)
        break; /* no memory: the files seen so far are the ones looked at */
      e = grown;
      ecap *= 2;
    }
    snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
    e[n].at = st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime;
    e[n].size = st.st_size;
    e[n].mt = st.st_mtime;
    total += st.st_size;
    n++;
  }
  closedir(dd);
  if (cap < 0) {
    cap = eff_cap_with_free(total, free_bytes()); /* (the cap in force, from the size just found) */
    __atomic_store_n(&capBytes, cap, __ATOMIC_RELAXED);
  }
  if (!cache_persistent_enabled()) {
    clear_aux_dir("loc");
    clear_aux_dir("pg");
  }
  if (total > cap) {
    qsort(e, n, sizeof *e, cent_cmp);
    long long goal = cap * 3 / 4;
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
  return total;
}
static void *prune_run(void *a) {
  (void)a;
  plat_thread_background(15);
  long long total = prune_dir(-1, 1);
  __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
  __atomic_store_n(&cixReady, 1, __ATOMIC_RELEASE);
  return NULL;
}
/* An index that missed an insertion (no memory to grow) is built again from the disk a minute later, off the drawing
   thread, three times a run at most: lookups ask the disk meanwhile, and trust the index again once a whole scan went
   in with no miss */
static int cixRescans, cixRescanning;
static Uint32 cixRescanAt;
static void *cix_rescan(void *a) {
  (void)a;
  plat_thread_background(15);
  pthread_mutex_lock(&cixMu);
  unsigned misses = cixMisses;
  free(cix); /* (a new table: the scan puts every file back) */
  cix = NULL;
  cixCap = cixN = cixUsed = 0;
  pthread_mutex_unlock(&cixMu);
  prune_dir(-1, 1);
  pthread_mutex_lock(&cixMu);
  int whole = cixMisses == misses;
  if (whole)
    __atomic_store_n(&cixIncomplete, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&cixMu);
  fprintf(stderr, "[cache] index built again: %s\n", whole ? "complete" : "still missing entries");
  __atomic_store_n(&cixRescanning, 0, __ATOMIC_RELEASE);
  return NULL;
}
static void cix_rescan_tick(void) { /* store_pump */
  if (!__atomic_load_n(&cixIncomplete, __ATOMIC_ACQUIRE) || !__atomic_load_n(&cixReady, __ATOMIC_ACQUIRE) ||
      __atomic_load_n(&cixRescanning, __ATOMIC_ACQUIRE) || cixRescans >= 3)
    return;
  if (!cixRescanAt) {
    cixRescanAt = SDL_GetTicks() | 1;
    return;
  }
  if (SDL_GetTicks() - cixRescanAt < 60000)
    return;
  cixRescanAt = 0;
  cixRescans++;
  __atomic_store_n(&cixRescanning, 1, __ATOMIC_RELEASE);
  pthread_t t;
  if (pthread_create(&t, NULL, cix_rescan, NULL))
    __atomic_store_n(&cixRescanning, 0, __ATOMIC_RELEASE);
  else
    pthread_detach(t);
}
/* the scan's thread could not be made: store_pump tries again every 5 s, a few times (the scan walks the whole cache,
   too long for the drawing thread on a TV's flash); until it runs the cache has no index and lookups ask the disk */
static int pruneTries;
static Uint32 pruneAt;
static int prune_try(void) {
  pthread_t t;
  if (pthread_create(&t, NULL, prune_run, NULL))
    return 0;
  pthread_detach(t);
  return 1;
}
static void limit_set(int mode, int value) {
  if (mode < CACHE_LIMIT_FIXED || mode > CACHE_LIMIT_OFF)
    mode = CACHE_LIMIT_AUTO;
  if (mode == CACHE_LIMIT_CUSTOM && (value < 20 || value > 50 || value % 10))
    value = 30;
  __atomic_store_n(&cacheLimitValue, value, __ATOMIC_RELAXED);
  __atomic_store_n(&cacheLimitMode, mode, __ATOMIC_RELEASE);
  long long kept = cache_kept_bytes();
  __atomic_store_n(&capBytes, eff_cap_with_free(kept < 0 ? 0 : kept, free_bytes()), __ATOMIC_RELAXED);
}
void cache_prune_configure(int mode, int value) {
  limit_set(mode, value);
  CW *w = calloc(1, sizeof *w);
  if (!w)
    return; /* (the next prune applies the new limit) */
  w->ix = CW_LIMIT;
  pthread_mutex_lock(&cwMu);
  if (!cw_started()) {
    pthread_mutex_unlock(&cwMu);
    free(w);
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
void cache_prune_start(int mode, int value) {
  limit_set(mode, value);
  if (prune_try())
    return;
  pruneTries = 1;
  pruneAt = SDL_GetTicks();
  fprintf(stderr, "[cache] the scan could not start; trying again in a moment\n");
}
static void prune_retry(void) { /* store_pump */
  if (!pruneTries || pruneTries > 5 || SDL_GetTicks() - pruneAt < 5000)
    return;
  pruneAt = SDL_GetTicks();
  if (prune_try()) {
    fprintf(stderr, "[cache] the scan started on try %d\n", pruneTries + 1);
    pruneTries = 0;
  } else if (++pruneTries > 5)
    fprintf(stderr, "[cache] the scan could not start: no cache index this run\n");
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
  cache_path(key, p, cap);
  if (!cache_persistent_enabled())
    return 0;
  struct stat st;
  {
    unsigned long long h1;
    unsigned h2;
    cache_hash(key, &h1, &h2);
    if (index_ready()) { /* the index knows both whether there is a copy and how old it is: the disk is not asked (a stat of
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
