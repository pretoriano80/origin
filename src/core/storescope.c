/* An account's own keys set aside in the data folder's acct/ (profiles, the other account kind): the switch, the files
   kept in memory when they cannot be written, the observer, a key replaced in a profile that is set aside, the .live
   markers and the scrub of a removed key from every copy (store.h has the calls). Split from store.c, which keeps the
   state itself and the cache */
#include "platform/plat.h"
#include "core/jsonfast.h"
#include "core/store.h"
#include "core/storescope.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#else
#include <io.h>
#endif
#include <dirent.h>
#include <SDL2/SDL.h>

/* ---- an account's own data, set aside (profiles) ------------------------------------------- */
typedef struct {
  cJSON *o;
  char path[1300];
} ScopeJob;
static int scopeBusy, replaceBusy; /* threads setting a profile aside; threads replacing a key in one */
static pthread_mutex_t scopeMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t scopeCv = PTHREAD_COND_INITIALIZER;
/* a profile's data whose file could not be written (a full disk, a folder that takes no file): it is no longer in the
   state, so it is kept here, whole, until a later switch or save writes it, or a switch back takes it again */
#define HELD_MAX 16
static struct {
  char path[1300];
  cJSON *o;
} held[HELD_MAX];
static pthread_mutex_t heldMu = PTHREAD_MUTEX_INITIALIZER;
static cJSON *held_take(const char *path) {
  cJSON *o = NULL;
  pthread_mutex_lock(&heldMu);
  for (int i = 0; i < HELD_MAX && !o; i++)
    if (held[i].o && !strcmp(held[i].path, path)) {
      o = held[i].o;
      held[i].o = NULL;
    }
  pthread_mutex_unlock(&heldMu);
  return o;
}
static int held_put(cJSON *o, const char *path) { /* takes o when it answers 1 */
  int at = -1;
  pthread_mutex_lock(&heldMu);
  for (int i = 0; i < HELD_MAX && at < 0; i++)
    if (held[i].o && !strcmp(held[i].path, path)) {
      cJSON_Delete(held[i].o); /* (an older copy of the same profile: this one is newer) */
      held[i].o = NULL;
      at = i;
    }
  for (int i = 0; i < HELD_MAX && at < 0; i++)
    if (!held[i].o)
      at = i;
  if (at >= 0) {
    snprintf(held[at].path, sizeof held[at].path, "%s", path);
    held[at].o = o;
  }
  pthread_mutex_unlock(&heldMu);
  return at >= 0;
}
static int scope_write_to(cJSON *o, const char *path) { /* takes o; 1 when the file was written */
  char *t = json_print_fast(o, 0);
  int ok = t && store_write_atomic(path, t, strlen(t));
  free(t);
  if (ok) {
    cJSON_Delete(o);
    return 1;
  }
  if (held_put(o, path))
    fprintf(stderr, "[store] could not write %s: kept in memory until it can be\n", path);
  else {
    fprintf(stderr, "[store] could not write %s, and no room to keep it\n", path);
    cJSON_Delete(o);
  }
  return 0;
}
void storescope_held_retry(void) {
  int made = 0;
  for (int i = 0; i < HELD_MAX; i++) {
    char path[1300];
    pthread_mutex_lock(&heldMu);
    cJSON *o = held[i].o;
    held[i].o = NULL;
    snprintf(path, sizeof path, "%s", held[i].path);
    pthread_mutex_unlock(&heldMu);
    if (o && !made++) { /* (the folder itself may be what could not be made) */
      char d[1100];
      snprintf(d, sizeof d, "%s/acct", store_data_dir());
      mkdir(d, 0755);
    }
    if (o && scope_write_to(o, path)) {
      fprintf(stderr, "[store] %s written at last\n", path);
      store_root_touched(); /* (state.json is written again without it) */
    }
  }
}
/* the file's name of one that is kept, when it is in this data folder; NULL: not */
static const char *held_name(const char *path) {
  char d[1300];
  int n = snprintf(d, sizeof d, "%s/acct/", store_data_dir());
  return n > 0 && !strncmp(path, d, (size_t)n) ? path + n : NULL;
}
cJSON *storescope_held_refs(int *ok) {
  cJSON *all = NULL;
  *ok = 1;
  pthread_mutex_lock(&heldMu);
  for (int i = 0; i < HELD_MAX && *ok; i++) {
    const char *name = held[i].o ? held_name(held[i].path) : NULL;
    if (!name)
      continue;
    if (!all)
      all = cJSON_CreateObject();
    *ok = all && cJSON_AddItemReferenceToObject(all, name, held[i].o);
  }
  pthread_mutex_unlock(&heldMu);
  if (!*ok) {
    cJSON_Delete(all);
    all = NULL;
  }
  return all;
}
void storescope_held_from(cJSON *o) {
  while (o && o->child) {
    cJSON *it = cJSON_DetachItemViaPointer(o, o->child);
    const char *n = it->string ? it->string : "";
    size_t l = strlen(n);
    char path[1300];
    int k = snprintf(path, sizeof path, "%s/acct/%s", store_data_dir(), n);
    if (!cJSON_IsObject(it) || l < 6 || strcmp(n + l - 5, ".json") || strpbrk(n, "/\\") || k >= (int)sizeof path ||
        !held_put(it, path))
      cJSON_Delete(it);
  }
  cJSON_Delete(o);
}
/* a key removed for good goes from what is kept too */
static void held_scrub(const char *key, const cJSON *same) {
  pthread_mutex_lock(&heldMu);
  for (int i = 0; i < HELD_MAX; i++) {
    const cJSON *v = held[i].o ? cJSON_GetObjectItemCaseSensitive(held[i].o, key) : NULL;
    if (v && same && cJSON_Compare(v, same, 1))
      cJSON_Delete(cJSON_DetachItemFromObjectCaseSensitive(held[i].o, key));
  }
  pthread_mutex_unlock(&heldMu);
}
static void scope_write(ScopeJob *j) {
  scope_write_to(j->o, j->path);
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
  while (scopeBusy || replaceBusy)
    pthread_cond_wait(&scopeCv, &scopeMu);
  pthread_mutex_unlock(&scopeMu);
} /* (A, B and straight back to A: A's file is complete before it is read) */
static StoreScopeObserver scopeObserver;
void store_scope_observe(StoreScopeObserver fn) {
  scopeObserver = fn;
}

/* Compare before writing: an account may have been removed or reconnected since the request. The answer tells a grant
   that no longer matches (nothing to write) from a failure that a later try can settle. */
static pthread_mutex_t replaceMu = PTHREAD_MUTEX_INITIALIZER;
static int scope_replace_once(const char *scope, const char *key, const cJSON *expected, const cJSON *replacement) {
  char file[1300];
  snprintf(file, sizeof file, "%s/acct/%s.json", store_data_dir(), scope);
  pthread_mutex_lock(&replaceMu);
  char *data = store_read_file(file, NULL);
  int missing = !data && errno == ENOENT;
  cJSON *obj = data ? cJSON_Parse(data) : NULL;
  free(data);
  int result = !data && !missing ? STORE_SCOPE_RETRY : STORE_SCOPE_STALE;
  const cJSON *held = obj ? cJSON_GetObjectItemCaseSensitive(obj, key) : NULL;
  if (held && cJSON_Compare(held, replacement, 1))
    result = STORE_SCOPE_SAVED; /* (asked again after the file was written with it) */
  else if (obj && cJSON_Compare(held, expected, 1)) {
    cJSON *copy = cJSON_Duplicate(replacement, 1);
    char *json = NULL;
    result = STORE_SCOPE_RETRY;
    if (copy && cJSON_ReplaceItemInObjectCaseSensitive(obj, key, copy)) {
      json = json_print_fast(obj, 0);
      if (json && store_write_atomic(file, json, strlen(json)))
        result = STORE_SCOPE_SAVED;
    } else
      cJSON_Delete(copy);
    free(json);
  }
  cJSON_Delete(obj);
  pthread_mutex_unlock(&replaceMu);
  return result;
}
static int scope_replace_args(const char *scope, const cJSON *expected, const cJSON *replacement) {
  return scope && *scope && !strpbrk(scope, "/\\") && expected && replacement;
}
int store_scope_replace(const char *scope, const char *key, const cJSON *expected, const cJSON *replacement) {
  if (!scope_replace_args(scope, expected, replacement))
    return 0;
  scope_wait();
  return scope_replace_once(scope, key, expected, replacement) == STORE_SCOPE_SAVED;
}
/* The same write for the writer thread, answered on the main thread by store_pump(): a TV's flash can take a while to
   read, rewrite and sync a whole profile. */
typedef struct ScopeReplace {
  struct ScopeReplace *next;
  char scope[192], key[64];
  cJSON *expected, *replacement;
  StoreScopeDone done;
  void *ud;
  int result;
  Uint32 due;
} ScopeReplace;
static ScopeReplace *replaceWaiting; /* main thread: the ones to start at their time */
static ScopeReplace *replaceAnswers; /* under replaceDoneMu: finished, waiting to be told to the caller */
static pthread_mutex_t replaceDoneMu = PTHREAD_MUTEX_INITIALIZER;
static void replace_free(ScopeReplace *r) {
  cJSON_Delete(r->expected);
  cJSON_Delete(r->replacement);
  free(r);
}
static void replace_answer(ScopeReplace *r) {
  pthread_mutex_lock(&replaceDoneMu);
  r->next = replaceAnswers;
  replaceAnswers = r;
  pthread_mutex_unlock(&replaceDoneMu);
}
static void replace_work(ScopeReplace *r) {
  pthread_mutex_lock(&scopeMu); /* (a profile still being set aside is complete first) */
  while (scopeBusy)
    pthread_cond_wait(&scopeCv, &scopeMu);
  pthread_mutex_unlock(&scopeMu);
  r->result = scope_replace_once(r->scope, r->key, r->expected, r->replacement);
}
static void *replace_run(void *a) {
  plat_thread_background(15);
  replace_work(a);
  replace_answer(a);
  pthread_mutex_lock(&scopeMu);
  replaceBusy--;
  pthread_cond_broadcast(&scopeCv);
  pthread_mutex_unlock(&scopeMu);
  return NULL;
}
static void replace_start(ScopeReplace *r) {
  pthread_t t;
  pthread_mutex_lock(&scopeMu);
  replaceBusy++;
  pthread_mutex_unlock(&scopeMu);
  if (pthread_create(&t, NULL, replace_run, r) == 0) {
    pthread_detach(t);
    return;
  }
  pthread_mutex_lock(&scopeMu);
  replaceBusy--;
  pthread_mutex_unlock(&scopeMu);
  replace_work(r);
  replace_answer(r);
}
int store_scope_replace_later(const char *scope, const char *key, const cJSON *expected, const cJSON *replacement,
                              int delayMs, StoreScopeDone done, void *ud) {
  if (!scope_replace_args(scope, expected, replacement) || !key || strlen(key) >= sizeof((ScopeReplace *)0)->key ||
      strlen(scope) >= sizeof((ScopeReplace *)0)->scope || !done)
    return 0;
  ScopeReplace *r = calloc(1, sizeof *r);
  if (!r)
    return 0;
  r->expected = cJSON_Duplicate(expected, 1);
  r->replacement = cJSON_Duplicate(replacement, 1);
  if (!r->expected || !r->replacement) {
    replace_free(r);
    return 0;
  }
  strcpy(r->scope, scope);
  strcpy(r->key, key);
  r->done = done;
  r->ud = ud;
  if (delayMs > 0) {
    r->due = SDL_GetTicks() + (Uint32)delayMs;
    r->next = replaceWaiting;
    replaceWaiting = r;
  } else
    replace_start(r);
  return 1;
}
static void replace_pump(void) {
  Uint32 now = SDL_GetTicks();
  for (ScopeReplace **pp = &replaceWaiting; *pp;) {
    ScopeReplace *r = *pp;
    if ((Sint32)(now - r->due) >= 0) {
      *pp = r->next;
      replace_start(r);
    } else
      pp = &r->next;
  }
  pthread_mutex_lock(&replaceDoneMu);
  ScopeReplace *list = replaceAnswers;
  replaceAnswers = NULL;
  pthread_mutex_unlock(&replaceDoneMu);
  while (list) { /* (in the order the caller asked: the list was built newest first) */
    ScopeReplace *last = list, *prev = NULL;
    while (last->next) {
      prev = last;
      last = last->next;
    }
    if (prev)
      prev->next = NULL;
    else
      list = NULL;
    last->done(last->result, last->ud);
    replace_free(last);
  }
}
/* ---- a key taken out of every copy of an account's data ----------------------------------------- */
/* A profile put back keeps its file: it is the copy that start-up falls back on when state.json cannot be read. The
   file is marked ("<scope>.live") while it still holds what is in use, so a key removed from the state can be removed
   from that copy too, and a copy of another profile's own data is left as it is. */
static void live_marker(const char *scope, int on) {
  char m[1400];
  snprintf(m, sizeof m, "%s/acct/%s.live", store_data_dir(), scope);
  if (!on)
    remove(m);
  else {
    FILE *f = fopen(m, "wb");
    if (f)
      fclose(f);
  }
}
typedef struct {
  char path[1300], key[64];
} Scrub;
#define SCRUB_MAX 32
static Scrub scrubs[SCRUB_MAX]; /* main thread: files still to be cleaned */
static int scrubCount;
static Uint32 scrubAt;
static void scrub_drop(const char *scope) { /* the file was written afresh: what it holds is not the removed key */
  char file[1300];
  snprintf(file, sizeof file, "%s/acct/%s.json", store_data_dir(), scope);
  for (int i = 0; i < scrubCount; i++)
    if (!strcmp(scrubs[i].path, file))
      scrubs[i--] = scrubs[--scrubCount];
}
/* 1: the file no longer holds the key (or is gone); 0: it could not be read or written */
static int scrub_file(const char *file, const char *key, const cJSON *same, int marked) {
  char *data = store_read_file(file, NULL);
  if (!data)
    return errno == ENOENT;
  cJSON *obj = cJSON_Parse(data);
  free(data);
  const cJSON *v = obj ? cJSON_GetObjectItemCaseSensitive(obj, key) : NULL;
  int ok = 1;
  if (v && (marked || (same && cJSON_Compare(v, same, 1)))) {
    cJSON_Delete(cJSON_DetachItemFromObjectCaseSensitive(obj, key));
    char *json = json_print_fast(obj, 0);
    ok = json && store_write_atomic(file, json, strlen(json));
    free(json);
  }
  cJSON_Delete(obj);
  return ok;
}
static void scrub_later(const char *file, const char *key) {
  for (int i = 0; i < scrubCount; i++)
    if (!strcmp(scrubs[i].path, file) && !strcmp(scrubs[i].key, key))
      return;
  if (scrubCount == SCRUB_MAX || strlen(key) >= sizeof scrubs->key || strlen(file) >= sizeof scrubs->path) {
    fprintf(stderr, "[store] could not clean %s\n", file);
    return;
  }
  snprintf(scrubs[scrubCount].path, sizeof scrubs->path, "%s", file);
  snprintf(scrubs[scrubCount++].key, sizeof scrubs->key, "%s", key);
  scrubAt = SDL_GetTicks();
}
static void scrub_retry(void) {
  if (!scrubCount || SDL_GetTicks() - scrubAt < 5000)
    return;
  scrubAt = SDL_GetTicks();
  pthread_mutex_lock(&scopeMu);
  int busy = scopeBusy || replaceBusy;
  pthread_mutex_unlock(&scopeMu);
  if (busy)
    return;
  for (int i = 0; i < scrubCount; i++)
    if (scrub_file(scrubs[i].path, scrubs[i].key, NULL, 1))
      scrubs[i--] = scrubs[--scrubCount];
}
int store_disconnect_scoped_key(const char *key) {
  scope_wait();
  cJSON *same = store_node(key) ? cJSON_Duplicate(store_node(key), 1) : NULL;
  store_remove(key);
  held_scrub(key, same);
  int ok = 1;
  char d[1100];
  snprintf(d, sizeof d, "%s/acct", store_data_dir());
  DIR *h = opendir(d);
  struct dirent *e;
  while (h && (e = readdir(h))) {
    size_t n = strlen(e->d_name);
    if (n < 6 || strcmp(e->d_name + n - 5, ".json"))
      continue;
    char file[1400], m[1400];
    struct stat st;
    snprintf(file, sizeof file, "%s/%s", d, e->d_name);
    snprintf(m, sizeof m, "%s/%.*s.live", d, (int)(n - 5), e->d_name);
    if (!scrub_file(file, key, same, stat(m, &st) == 0)) {
      ok = 0;
      scrub_later(file, key);
    }
  }
  if (h)
    closedir(h);
  cJSON_Delete(same);
  return store_sign_out() && ok;
}
/* ---- what each profile sees --------------------------------------------------------------------- */
/* The switches that say what a profile's pages are made of (a name ending in * stands for every key that starts so):
   each profile keeps its own, together under SEEN in its file. A file without them (written before they were each
   profile's own, or a new profile's) leaves the ones in use, so nothing changes until the viewer changes it there.
   (Not autoAddonOrder: the addons' order is one for the device, as 3.3.14 says) */
#define SEEN "seen"
static const char *const SEEN_KEYS[] = { "adOn_*",     "hrow_*",      "heroSource",   "liveAddon", "showsTab",
                                         "moviesTab",  "animeTab",    "catalogueTab", "liveTab",   "homeCollections",
                                         "homeMyList", "recsNoAnime", "recsOn",       "seOn_*",    "sugLang",
                                         "addonMeta",  "videosTab",   "cwUpcoming",   "services",  "recsPauses",
                                         "cwNext",     "homeNext" };
/* These came to the list later: a file without them leaves the ones in use too. (But a paused history is the choice of
   who paused it: a profile opened for the first time learns from what is watched there, see store_scope_swap) */
static const char *const SEEN_LATER[] = { "recsPaused", "recsHideCinema" };
#define NLATER ((int)(sizeof SEEN_LATER / sizeof *SEEN_LATER))
static int seen_later(const char *k) {
  for (int i = 0; k && i < NLATER; i++)
    if (!strcmp(k, SEEN_LATER[i]))
      return 1;
  return 0;
}
static int seen_key(const char *k) {
  for (unsigned i = 0; k && i < sizeof SEEN_KEYS / sizeof *SEEN_KEYS; i++) {
    size_t l = strlen(SEEN_KEYS[i]) - 1;
    if (SEEN_KEYS[i][l] == '*' ? !strncmp(k, SEEN_KEYS[i], l) : !strcmp(k, SEEN_KEYS[i]))
      return 1;
  }
  return seen_later(k);
}
static cJSON *seen_copy(void) { /* NULL: no memory (the file is then as one from before) */
  cJSON *o = cJSON_CreateObject(), *it;
  cJSON_ArrayForEach(it, store_root_live()) {
    if (!o || !seen_key(it->string))
      continue;
    cJSON *c = cJSON_Duplicate(it, 1);
    if (!c || !cJSON_AddItemToObject(o, it->string, c)) {
      cJSON_Delete(c);
      cJSON_Delete(o);
      return NULL;
    }
  }
  for (int i = 0; o && i < NLATER; i++)
    if (!cJSON_GetObjectItemCaseSensitive(o, SEEN_LATER[i]))
      cJSON_AddStringToObject(o, SEEN_LATER[i], "false"); /* (said, so that "off" is not taken for an older file) */
  return o;
}
static void seen_put(cJSON *o) { /* o's in the place of the ones in use; takes o */
  cJSON *root = store_root_live(), *it = root->child;
  while (it) {
    cJSON *next = it->next;
    if (seen_key(it->string) && (!seen_later(it->string) || cJSON_GetObjectItemCaseSensitive(o, it->string)))
      cJSON_Delete(cJSON_DetachItemViaPointer(root, it));
    it = next;
  }
  while ((it = o->child)) {
    cJSON_DetachItemViaPointer(o, it);
    if (seen_key(it->string))
      cJSON_AddItemToObject(root, it->string, it);
    else
      cJSON_Delete(it);
  }
  cJSON_Delete(o);
}
static const char *was_key(const char *k, char o[64]) {
  snprintf(o, 64, "%sWas", k);
  return o;
}
void store_scope_note(const char *k) {
  char wk[64];
  if (seen_later(k) && !store_get(was_key(k, wk), NULL))
    store_set(wk, store_get(k, "false"));
}
void store_scope_swap(const char *from, const char *to, const char *const *keys, int n) {
  if (scopeObserver)
    scopeObserver(from, to);
  char d[1100];
  snprintf(d, sizeof d, "%s/acct", store_data_dir());
  mkdir(d, 0755);
  if (from) { /* (the file is written afresh below: no longer a copy of what is in use) */
    live_marker(from, 0);
    scrub_drop(from);
  }
  cJSON *o = cJSON_CreateObject();
  for (int i = 0; i < n; i++) {
    cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(store_root_live(), keys[i]);
    if (v)
      cJSON_AddItemToObject(o, keys[i], v);
  }
  cJSON *seen = from ? seen_copy() : NULL;
  if (seen)
    cJSON_AddItemToObject(o, SEEN, seen);
  store_root_touched();
  if (!from)
    cJSON_Delete(o);
  else {
    ScopeJob *j = malloc(sizeof *j);
    if (!j) { /* no memory for a job: an account's data is written here, never dropped */
      char path[1300];
      snprintf(path, sizeof path, "%s/%s.json", d, from);
      scope_write_to(o, path);
    } else {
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
  }
  scope_wait();
  storescope_held_retry();
  char p[1300];
  snprintf(p, sizeof p, "%s/%s.json", d, to);
  cJSON *in = held_take(p); /* (newer than its file, when there is one) */
  int present = 0;
  if (!in)
    in = store_load_json(p, &present);
  if (!in && present) { /* there and not readable: moved aside whole, so the next switch away does not replace it */
    char aside[1320];
    snprintf(aside, sizeof aside, "%s.%s", p, present < 0 ? "unreadable" : "corrupt");
    if (rename(p, aside) == 0)
      fprintf(stderr, "[store] %s could not be read: kept as %s\n", p, aside);
  }
  if (in)
    for (int i = 0; i < n; i++) {
      cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(in, keys[i]);
      if (v)
        cJSON_AddItemToObject(store_root_live(), keys[i], v);
    }
  seen = in ? cJSON_DetachItemFromObjectCaseSensitive(in, SEEN) : NULL;
  int said = 0; /* which of SEEN_LATER the file has */
  for (int i = 0; i < NLATER; i++)
    said |= (cJSON_GetObjectItemCaseSensitive(seen, SEEN_LATER[i]) != NULL) << i;
  if (cJSON_IsObject(seen))
    seen_put(seen);
  else
    cJSON_Delete(seen);
  /* from one profile to another whose file says nothing of these: one kept from when they were the device's has them as
     they were then (store_scope_note), not as another profile set them since; and a new profile's history is not paused
   */
  if (from && !strncmp(from, to, 3) && (!strncmp(to, "nv-", 3) || !strncmp(to, "sp-", 3)))
    for (int i = 0; i < NLATER; i++) {
      char wk[64];
      cJSON *root = store_root_live(), *was = cJSON_GetObjectItemCaseSensitive(root, was_key(SEEN_LATER[i], wk));
      int fresh = !in && !present && !strcmp(SEEN_LATER[i], "recsPaused");
      if (said >> i & 1 || (!fresh && !was))
        continue;
      cJSON_DeleteItemFromObjectCaseSensitive(root, SEEN_LATER[i]);
      if (!fresh)
        cJSON_AddItemToObject(root, SEEN_LATER[i], cJSON_Duplicate(was, 1));
    }
  if (in)
    live_marker(to, 1);
  cJSON_Delete(in);
  store_root_touched();
}
void store_scope_forget(const char *prefix) {
  scope_wait();
  char d[1100], held_prefix[1300];
  snprintf(d, sizeof d, "%s/acct", store_data_dir());
  int hl = snprintf(held_prefix, sizeof held_prefix, "%s/%s", d, prefix);
  int gone = 0;
  pthread_mutex_lock(&heldMu);
  for (int i = 0; i < HELD_MAX; i++)
    if (held[i].o && hl > 0 && !strncmp(held[i].path, held_prefix, (size_t)hl)) {
      cJSON_Delete(held[i].o);
      held[i].o = NULL;
      gone = 1;
    }
  pthread_mutex_unlock(&heldMu);
  if (gone)
    store_root_touched(); /* (state.json may hold it) */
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
void storescope_pump(void) {
  replace_pump();
  scrub_retry();
}
