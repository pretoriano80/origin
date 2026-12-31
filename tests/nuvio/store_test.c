/* The per-profile swap of the store: A's data set aside, B's in its place, and back again to exactly what A had. */
#include "core/store.h"
#include "core/storescope.h"
#include "core/json.h"
#include "core/storescope.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <utime.h>
#include <SDL2/SDL.h>
#include <unistd.h>
void plat_thread_background(int nice) {
  (void)nice;
}

static int fails, checks;
#define CHECK(c, what)                               \
  do {                                               \
    checks++;                                        \
    if (!(c)) {                                      \
      fails++;                                       \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
    }                                                \
  } while (0)
static long live;
static __thread int failAlloc;
static void *count_alloc(size_t n) {
  if (failAlloc)
    return NULL;
  size_t *p = malloc(n + sizeof(size_t));
  if (!p)
    return NULL;
  *p = n;
  __atomic_add_fetch(&live, 1, __ATOMIC_SEQ_CST);
  return p + 1;
}
static void count_free(void *q) {
  if (!q)
    return;
  __atomic_sub_fetch(&live, 1, __ATOMIC_SEQ_CST);
  free((size_t *)q - 1);
}
static void failed_sets(void) {
  cJSON_Hooks hooks = { count_alloc, count_free };
  cJSON_InitHooks(&hooks);
  store_set_node("failedKept", cJSON_Parse("[{\"transportUrl\":\"kept\"}]"));
  long base = __atomic_load_n(&live, __ATOMIC_SEQ_CST);
  cJSON *fresh = cJSON_Parse("{\"a\":1}");
  failAlloc = 1;
  int r = store_set_node("failedFresh", fresh);
  failAlloc = 0;
  CHECK(r == 0 && !store_node("failedFresh"), "no memory for a new key: refused, nothing stored");
  CHECK(__atomic_load_n(&live, __ATOMIC_SEQ_CST) == base, "the refused node was freed by the store");
  cJSON *next = cJSON_Parse("[{\"transportUrl\":\"next\"}]");
  failAlloc = 1;
  r = store_set_node("failedKept", next);
  failAlloc = 0;
  CHECK(r == 0 && !strcmp(js_str(cJSON_GetArrayItem(store_node("failedKept"), 0), "transportUrl", ""), "kept"),
        "no memory to replace: what was kept stays");
  CHECK(__atomic_load_n(&live, __ATOMIC_SEQ_CST) == base, "the node that did not replace it was freed");
  cJSON *mine = store_node("failedKept");
  CHECK(store_set_node("failedKept", mine) == 1 && store_node("failedKept") == mine,
        "the store's own node: no allocation");
  failAlloc = 1;
  CHECK(store_set_node("failedKept", mine) == 1 && store_node("failedKept") == mine,
        "the store's own node needs no memory");
  failAlloc = 0;
  store_remove("branchO");
  store_remove("branchA");
  failAlloc = 1;
  CHECK(store_branch("branchO", 0) == NULL && store_branch("branchA", 1) == NULL, "a branch with no memory: NULL");
  failAlloc = 0;
  CHECK(__atomic_load_n(&live, __ATOMIC_SEQ_CST) == base && !store_node("branchO") && !store_node("branchA"),
        "and nothing left behind");
  cJSON *o = store_branch("branchO", 0), *a = store_branch("branchA", 1);
  CHECK(cJSON_IsObject(o) && o == store_node("branchO") && cJSON_IsArray(a) && a == store_node("branchA"),
        "a missing branch is made and is the store's");
  CHECK(store_branch("branchO", 0) == o && store_branch("branchA", 1) == a, "an existing one is returned as it is");
  cJSON_AddNumberToObject(o, "x", 1);
  CHECK(cJSON_IsArray(store_branch("branchO", 1)) && !cJSON_IsObject(store_node("branchO")),
        "one of the other kind is replaced");
  store_remove("branchO");
  store_remove("branchA");
  store_remove("failedKept");
  cJSON_InitHooks(NULL);
}
static void put(const char *dir, const char *name, const char *text) {
  char p[1300];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "wb");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}
static int has(const char *dir, const char *name, const char *text) {
  char p[1300], b[256] = "";
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "rb");
  if (!f)
    return 0;
  size_t n = fread(b, 1, sizeof b - 1, f);
  fclose(f);
  b[n] = 0;
  return !strcmp(b, text);
}
static int exists(const char *dir, const char *name) {
  char p[1300];
  struct stat st;
  snprintf(p, sizeof p, "%s/%s", dir, name);
  return stat(p, &st) == 0;
}
static void fresh_dir(const char *base, const char *name, char *out, size_t cap) {
  snprintf(out, cap, "%s/%s", base, name);
  mkdir(out, 0755);
}
/* A state.json that exists but cannot be read is not an empty account: it is kept and never written over. */
static void unreadable_state(const char *base) {
  const char *good = "{\"uiLang\":\"fr\",\"user\":\"signed in\"}";
  char d[1200], p[1300], q[1300];
  if (geteuid() == 0)
    printf("(running as root: the chmod 000 cases are skipped)\n");
  /* no state.json at all: a new start, nothing set aside */
  fresh_dir(base, "u-none", d, sizeof d);
  store_init(d);
  CHECK(!store_get("uiLang", NULL) && !exists(d, "state.json.unreadable") && !exists(d, "state.json.corrupt"),
        "a missing state.json is a new start, nothing kept aside");
  store_set("uiLang", "es");
  store_flush();
  CHECK(has(d, "state.json", "{\"uiLang\":\"es\"}"), "and it is saved");
  /* chmod 000, with the last good copy next to it */
  if (geteuid() != 0) {
    fresh_dir(base, "u-bak", d, sizeof d);
    put(d, "state.json", good);
    put(d, "state.json.bak", "{\"uiLang\":\"de\"}");
    snprintf(p, sizeof p, "%s/state.json", d);
    chmod(p, 0);
    store_init(d);
    CHECK(!strcmp(store_get("uiLang", ""), "de") && !store_get("user", NULL), "unreadable: the last good copy runs");
    snprintf(q, sizeof q, "%s/state.json.unreadable", d);
    chmod(q, 0600);
    CHECK(!exists(d, "state.json") && has(d, "state.json.unreadable", good),
          "unreadable: the file is kept whole, moved aside");
    store_set("uiLang", "it");
    store_flush();
    CHECK(has(d, "state.json", "{\"uiLang\":\"it\"}") && has(d, "state.json.unreadable", good) &&
              has(d, "state.json.bak", "{\"uiLang\":\"de\"}"),
          "the new state.json is saved, the kept file and the good copy are not touched");
    /* chmod 000, no copy */
    fresh_dir(base, "u-nobak", d, sizeof d);
    put(d, "state.json", good);
    snprintf(p, sizeof p, "%s/state.json", d);
    chmod(p, 0);
    store_init(d);
    CHECK(!store_get("uiLang", NULL) && !store_get("user", NULL), "unreadable, no copy: starts empty");
    snprintf(q, sizeof q, "%s/state.json.unreadable", d);
    chmod(q, 0600);
    CHECK(has(d, "state.json.unreadable", good) && !exists(d, "state.json"), "and what was there is kept");
    /* chmod 000 and the place to keep it is taken (a full folder): it is not moved, so nothing is saved over it */
    fresh_dir(base, "u-stuck", d, sizeof d);
    put(d, "state.json", good);
    snprintf(p, sizeof p, "%s/state.json", d);
    chmod(p, 0);
    snprintf(q, sizeof q, "%s/state.json.unreadable", d);
    mkdir(q, 0755);
    put(d, "state.json.unreadable/x", "x");
    store_init(d);
    store_set("uiLang", "pt");
    store_flush();
    store_pump();
    chmod(p, 0600);
    CHECK(has(d, "state.json", good), "unreadable and not movable: no save replaces it (flush or pump)");
    chmod(p, 0);
    store_set("uiLang", "nl");
    store_flush();
    chmod(p, 0600);
    CHECK(has(d, "state.json", good), "and a later flush still leaves it");
    snprintf(q, sizeof q, "%s/state.json.unreadable/x", d);
    remove(q);
    snprintf(q, sizeof q, "%s/state.json.unreadable", d);
    rmdir(q);
    chmod(p, 0);
    store_flush();
    snprintf(q, sizeof q, "%s/state.json.unreadable", d);
    chmod(q, 0600);
    CHECK(has(d, "state.json", "{\"uiLang\":\"nl\"}") && has(d, "state.json.unreadable", good),
          "once the place is free the file is moved aside and the state is saved");
  }
  /* a folder where state.json should be: opened, never read */
  fresh_dir(base, "u-dir", d, sizeof d);
  snprintf(p, sizeof p, "%s/state.json", d);
  mkdir(p, 0755);
  put(d, "state.json/inside", "keep");
  put(d, "state.json.bak", "{\"uiLang\":\"sv\"}");
  store_init(d);
  CHECK(!strcmp(store_get("uiLang", ""), "sv"), "a folder in place of state.json: not an empty account");
  CHECK(has(d, "state.json.unreadable/inside", "keep"), "and the folder is kept aside as it was");
  store_set("uiLang", "da");
  store_flush();
  CHECK(has(d, "state.json", "{\"uiLang\":\"da\"}") && has(d, "state.json.unreadable/inside", "keep"),
        "then a state.json is saved beside it");
  /* a state.json that reads but is damaged is still moved to .corrupt */
  fresh_dir(base, "u-bad", d, sizeof d);
  put(d, "state.json", "{\"uiLang\":");
  store_init(d);
  CHECK(has(d, "state.json.corrupt", "{\"uiLang\":") && !exists(d, "state.json.unreadable"),
        "a damaged one still goes to .corrupt");
}
/* the start makes the folder of the profiles' files, and removes what a save cut short left behind */
static void folder_ready(const char *base) {
  static const char *const LEFT[] = { "state.json.7.tmp", "state.json.bak.12.tmp", "acct/A.json.3.tmp" },
                           *const STAY[] = { "state.json.tmp", "notes.7.tmp", "acct/A.json", "state.json.x7.tmp",
                                             "acct/B.json.4.tmp" };
  char d[1200], p[1300];
  struct utimbuf old = { time(NULL) - 3600, time(NULL) - 3600 };
  fresh_dir(base, "f-tmp", d, sizeof d);
  store_init(d);
  CHECK(exists(d, "acct") && exists(d, "cache"), "a new start makes the profiles' folder");
  for (int i = 0; i < 3 + 5; i++) {
    const char *n = i < 3 ? LEFT[i] : STAY[i - 3];
    put(d, n, "{}");
    snprintf(p, sizeof p, "%s/%s", d, n);
    if (i < 7)
      utime(p, &old); /* (the last one was written just now) */
  }
  store_init(d);
  for (int i = 0; i < 3 + 5; i++)
    CHECK(exists(d, i < 3 ? LEFT[i] : STAY[i - 3]) == (i >= 3), i < 3 ? LEFT[i] : STAY[i - 3]);
}
/* a state taken from state.json.bak is dirty: a flush writes it back as state.json, so the next start finds it; and a
   sign-out removes the three side files, which hold the sign-in key */
static void restored_and_forgotten(const char *base) {
  const char *keep = "{\"uiLang\":\"de\",\"authKey\":\"secret\"}";
  char d[1200], p[1300];
  /* damaged state.json, good copy: restored, and written back with nothing else changed in the session */
  fresh_dir(base, "r-bak", d, sizeof d);
  put(d, "state.json", "{\"uiLang\":");
  put(d, "state.json.bak", keep);
  store_init(d);
  CHECK(!strcmp(store_get("authKey", ""), "secret"), "damaged: the last good copy runs");
  CHECK(!exists(d, "state.json"), "(state.json is not in its place until it is saved)");
  store_flush();
  CHECK(has(d, "state.json", keep), "the restored state is dirty: a flush writes it back as state.json");
  CHECK(has(d, "state.json.bak", keep) && has(d, "state.json.corrupt", "{\"uiLang\":"),
        "and the good copy and the damaged file stay");
  store_init(d);
  CHECK(!strcmp(store_get("authKey", ""), "secret"), "the next start finds the signed-in state");
  /* the write-back never happened (the disk was full, the app was closed): the start after that finds no state.json and
     still runs the copy */
  fresh_dir(base, "r-twice", d, sizeof d);
  put(d, "state.json", "{\"uiLang\":");
  put(d, "state.json.bak", keep);
  store_init(d);
  store_init(d);
  CHECK(!strcmp(store_get("authKey", ""), "secret"), "the copy runs again when it was never written back");
  store_flush();
  CHECK(has(d, "state.json", keep) && has(d, "state.json.bak", keep), "and is written back then");
  /* the same for an unreadable state.json moved aside */
  if (geteuid() != 0) {
    fresh_dir(base, "r-unr", d, sizeof d);
    put(d, "state.json", "{\"uiLang\":\"fr\"}");
    put(d, "state.json.bak", keep);
    snprintf(p, sizeof p, "%s/state.json", d);
    chmod(p, 0);
    store_init(d);
    snprintf(p, sizeof p, "%s/state.json.unreadable", d);
    chmod(p, 0600);
    store_flush();
    CHECK(has(d, "state.json", keep), "unreadable, copy used: it is dirty and written back as state.json too");
  }
  /* a copy that cannot be read is not dirty: nothing to write */
  fresh_dir(base, "r-none", d, sizeof d);
  put(d, "state.json", "{\"uiLang\":");
  store_init(d);
  store_flush();
  CHECK(!exists(d, "state.json"), "damaged, no copy: starts empty and writes nothing by itself");
  /* sign-out: state.json without the key, and no side file keeps it */
  fresh_dir(base, "r-out", d, sizeof d);
  put(d, "state.json", keep);
  put(d, "state.json.bak", keep);
  put(d, "state.json.corrupt", keep);
  put(d, "state.json.unreadable", keep);
  store_init(d);
  store_remove("authKey");
  snprintf(p, sizeof p, "%s/state.json", d);
  remove(p);
  mkdir(p, 0700);
  CHECK(!store_sign_out(), "sign-out reports a failed replacement");
  CHECK(exists(d, "state.json.bak") && exists(d, "state.json.unreadable"),
        "a failed sign-out write keeps the copies until state.json is written without the key");
  rmdir(p);
  CHECK(store_flush(), "the signed-out state stays pending");
  CHECK(!exists(d, "state.json.bak") && !exists(d, "state.json.corrupt") && !exists(d, "state.json.unreadable"),
        "a sign-out removes state.json.bak, .corrupt and .unreadable");
  CHECK(has(d, "state.json", "{\"uiLang\":\"de\"}"), "state.json stays, without the key");
  store_forget_copies(); /* (none there: nothing to do, nothing breaks) */
  store_init(d);
  CHECK(!store_get("authKey", NULL) && has(d, "state.json.bak", "{\"uiLang\":\"de\"}"),
        "the next start makes the .bak from the signed-out state: no key in it");
}
/* a state that cannot be printed (no memory) stays dirty: the next flush saves it */
static void failed_print(const char *base) {
  char d[1200];
  fresh_dir(base, "u-print", d, sizeof d);
  store_init(d);
  store_set("uiLang", "ja");
  cJSON_Hooks hooks = { count_alloc, count_free };
  cJSON_InitHooks(&hooks);
  failAlloc = 1;
  store_flush();
  failAlloc = 0;
  cJSON_InitHooks(NULL);
  CHECK(!exists(d, "state.json"), "no memory to print: nothing written");
  store_flush();
  CHECK(has(d, "state.json", "{\"uiLang\":\"ja\"}"), "the failed print left it dirty: the next flush saves it");
}
/* a profile's file that cannot be written at a switch: its data is kept, comes back on a switch back, and is written
   by a later save; one that cannot be read is moved aside, not written over by the next switch away */
static int contains(const char *dir, const char *name, const char *needle) {
  char p[1300], b[1024] = "";
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "rb");
  if (!f)
    return 0;
  size_t n = fread(b, 1, sizeof b - 1, f);
  fclose(f);
  b[n] = 0;
  return strstr(b, needle) != NULL;
}
static void failed_scope_write(const char *base) {
  static const char *const L[] = { "lib" };
  char d[1200], a[1300];
  fresh_dir(base, "s-held", d, sizeof d);
  snprintf(a, sizeof a, "%s/acct", d);
  mkdir(a, 0755);
  store_init(d);
  store_set_node("lib", cJSON_Parse("{\"tt1\":{\"_id\":\"tt1\",\"name\":\"A's film\"}}"));
  if (geteuid() != 0) { /* (root writes in a folder whatever its mode) */
    chmod(a, 0555);
    store_scope_swap("p1", "p2", L, 1);
    CHECK(!exists(a, "p1.json") && !store_node("lib"), "A's file could not be written; B starts empty");
    store_set_node("lib", cJSON_Parse("{\"tt2\":{\"_id\":\"tt2\",\"name\":\"B's film\"}}"));
    store_scope_swap("p2", "p1", L, 1);
    CHECK(cJSON_GetObjectItem(store_node("lib"), "tt1") != NULL, "A's data was kept and comes back");
    chmod(a, 0755);
    store_flush();
    CHECK(contains(a, "p2.json", "B's film"), "B's, not written at the switch, is written by the next save");
    store_scope_swap("p1", "p2", L, 1);
    CHECK(cJSON_GetObjectItem(store_node("lib"), "tt2") != NULL && contains(a, "p1.json", "A's film"),
          "B comes back from its file, A is written");
    /* a profile whose data is kept in memory and is then removed: nothing of it is written later */
    chmod(a, 0555);
    store_scope_swap("p2", "p4", L, 1);
    chmod(a, 0755);
    store_scope_forget("p2");
    store_flush();
    CHECK(!exists(a, "p2.json"), "a removed profile's kept data is dropped, not written");
    store_scope_swap("p4", "p1", L, 1);
  }
  put(a, "p3.json", "{\"lib\":");
  store_scope_swap("p1", "p3", L, 1);
  CHECK(!store_node("lib") && !exists(a, "p3.json") && has(a, "p3.json.corrupt", "{\"lib\":"),
        "an unreadable profile file is moved aside whole");
  store_set_node("lib", cJSON_Parse("{\"tt3\":{\"_id\":\"tt3\",\"name\":\"C's film\"}}"));
  store_scope_swap("p3", "p1", L, 1);
  CHECK(contains(a, "p3.json", "C's film") && has(a, "p3.json.corrupt", "{\"lib\":"),
        "the next switch away writes a new file beside it");
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt1") != NULL, "and A is back");
}
/* The disk is full for a profile's file but not for state.json: the app ends, and the next start has the profile */
static void held_over_a_start(const char *base) {
  static const char *const L[] = { "lib" };
  char d[1200], a[1300], next[1200], na[1300], p[1300];
  if (geteuid() == 0)
    return;
  fresh_dir(base, "h-one", d, sizeof d);
  fresh_dir(base, "h-two", next, sizeof next);
  snprintf(a, sizeof a, "%s/acct", d);
  snprintf(na, sizeof na, "%s/acct", next);
  mkdir(a, 0755);
  store_init(d);
  store_set_node("lib", cJSON_Parse("{\"tt1\":{\"_id\":\"tt1\",\"name\":\"A's film\"}}"));
  chmod(a, 0555);
  store_scope_swap("p1", "p2", L, 1);
  CHECK(store_flush() && contains(d, "state.json", "A's film"), "state.json has what could not be written");
  CHECK(!store_node("profilesKept") && !store_node("lib"), "and the running state has none of it");
  snprintf(p, sizeof p, "%s/state.json", d);
  size_t n;
  char *was = store_read_file(p, &n);
  put(next, "state.json", was); /* (another folder: what this run still has in memory is not of it) */
  store_init(next);
  CHECK(!store_node("profilesKept") && !store_node("lib"), "the next start does not mix it with the one in use");
  CHECK(store_flush() && contains(na, "p1.json", "A's film"), "its file is written then, its folder too");
  CHECK(!contains(next, "state.json", "A's film"), "and state.json is written without it");
  store_scope_swap("p2", "p1", L, 1);
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt1") != NULL, "the profile is whole");
  /* still full at that start: kept on */
  fresh_dir(base, "h-three", next, sizeof next);
  snprintf(na, sizeof na, "%s/acct", next);
  mkdir(na, 0555);
  put(next, "state.json", was);
  store_init(next);
  CHECK(store_flush() && contains(next, "state.json", "A's film"), "still full: it stays in state.json");
  /* the profile is removed, or its key is: not in state.json either */
  store_set_node("lib", cJSON_Parse("{\"tt1\":{\"_id\":\"tt1\",\"name\":\"A's film\"}}"));
  store_disconnect_scoped_key("lib");
  CHECK(!contains(next, "state.json", "A's film"), "a key removed for good is not kept");
  store_init(next);
  put(next, "state.json", was);
  store_init(next);
  store_scope_forget("p1");
  store_flush();
  CHECK(!contains(next, "state.json", "A's film"), "a removed profile is not kept");
  chmod(na, 0755);
  put(next, "state.json", "{\"profilesKept\":{\"../out.json\":{\"a\":1},\"x.txt\":{\"a\":1},\"y.json\":3}}");
  store_init(next);
  store_flush();
  CHECK(!exists(next, "out.json") && !exists(na, "x.txt") && !exists(na, "y.json"),
        "only a profile's own file is written");
  CHECK(!store_failing(), "nothing fails now");
  free(was);
  chmod(a, 0755);
}
/* No save can be written: said after the second time in a row, and no more once one is */
static void full_disk(const char *base) {
  char d[1200];
  if (geteuid() == 0)
    return;
  fresh_dir(base, "full", d, sizeof d);
  store_init(d);
  chmod(d, 0555);
  store_set("a", "1");
  int quiet = 1;
  Uint32 t0 = SDL_GetTicks();
  while (!store_failing() && SDL_GetTicks() - t0 < 12000) {
    store_pump();
    SDL_Delay(20);
    quiet &= SDL_GetTicks() - t0 > 1500 || !store_failing();
  }
  CHECK(quiet && store_failing(), "saves that fail one after the other are known");
  chmod(d, 0755);
  t0 = SDL_GetTicks();
  while (store_failing() && SDL_GetTicks() - t0 < 12000) {
    store_pump();
    SDL_Delay(20);
  }
  CHECK(!store_failing() && contains(d, "state.json", "\"a\":\"1\""), "and one that is written ends it");
}
static cJSON *acct_file(const char *d, const char *name) {
  char p[1300];
  snprintf(p, sizeof p, "%s/acct/%s", d, name);
  FILE *f = fopen(p, "rb");
  char b[2048] = "";
  size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0;
  if (f)
    fclose(f);
  b[n] = 0;
  return cJSON_Parse(b);
}
static int acct_grant(const char *d, const char *name, const char *token) {
  cJSON *o = acct_file(d, name);
  int r = o && !strcmp(js_str(cJSON_GetObjectItem(o, "g"), "token", ""), token);
  cJSON_Delete(o);
  return r;
}
static int acct_lib(const char *d, const char *name, const char *title) {
  cJSON *o = acct_file(d, name);
  int r = o && !strcmp(js_str(cJSON_GetObjectItem(o, "lib"), "name", ""), title);
  cJSON_Delete(o);
  return r;
}
static const char *const KG[] = { "lib", "g" };
static void set_grant(const char *title, const char *token) {
  char b[200];
  snprintf(b, sizeof b, "{\"name\":\"%s\"}", title);
  store_set_node("lib", cJSON_Parse(b));
  snprintf(b, sizeof b, "{\"service\":\"trakt\",\"token\":\"%s\"}", token);
  store_set_node("g", cJSON_Parse(b));
}
/* Stremio, then Nuvio, then Stremio again: the copy of Stremio's data in acct/ still holds its grant. Disconnect
   removes it from the state and from that copy, so the restore after an unreadable state.json does not bring it back.
 */
static void disconnected_everywhere(const char *base) {
  char d[1200], p[1300];
  fresh_dir(base, "grant", d, sizeof d);
  store_init(d);
  set_grant("Stremio film", "stremio-token");
  store_scope_swap("stremio", "nv-x-p1", KG, 2);
  set_grant("Nuvio film", "nuvio-token");
  store_scope_swap("nv-x-p1", "stremio", KG, 2);
  CHECK(acct_grant(d, "stremio.json", "stremio-token") &&
            !strcmp(js_str(store_node("g"), "token", ""), "stremio-token"),
        "back on Stremio: its copy in acct/ still holds the grant");
  /* the token was renewed since: the live grant and the copy differ */
  store_set_node("g", cJSON_Parse("{\"service\":\"trakt\",\"token\":\"renewed\"}"));
  CHECK(store_disconnect_scoped_key("g") && !store_node("g"), "disconnect: removed from the state");
  CHECK(!exists(d, "acct/stremio.json") || !acct_grant(d, "stremio.json", "stremio-token"), "and from the parked copy");
  CHECK(acct_lib(d, "stremio.json", "Stremio film"), "the rest of that copy stays as it was");
  CHECK(acct_grant(d, "nv-x-p1.json", "nuvio-token") && acct_lib(d, "nv-x-p1.json", "Nuvio film"),
        "the other account's own grant and data stay");
  /* the state is lost, with no good copy: start-up puts the parked account back */
  store_init(d);
  snprintf(p, sizeof p, "%s/state.json", d);
  remove(p);
  snprintf(p, sizeof p, "%s/state.json.bak", d);
  remove(p);
  store_init(d);
  store_scope_swap(NULL, "stremio", KG, 2);
  CHECK(!store_node("g") && !strcmp(js_str(store_node("lib"), "name", ""), "Stremio film"),
        "the restored account has its data and stays disconnected");
  /* Nuvio's own grant still opens when its profile is restored */
  store_scope_swap(NULL, "nv-x-p1", KG, 2);
  CHECK(!strcmp(js_str(store_node("g"), "token", ""), "nuvio-token"), "the other account keeps its opt-in");
  /* a copy made before the markers, with the same grant */
  put(d, "acct/old.json", "{\"g\":{\"service\":\"trakt\",\"token\":\"nuvio-token\"},\"lib\":{\"name\":\"Old\"}}");
  CHECK(store_disconnect_scoped_key("g") && !acct_grant(d, "old.json", "nuvio-token") && acct_lib(d, "old.json", "Old"),
        "a copy with the same grant and no marker goes too");
  /* a copy that cannot be written is cleaned when it can */
  if (geteuid() == 0)
    return;
  store_set_node("g", cJSON_Parse("{\"service\":\"trakt\",\"token\":\"again\"}"));
  store_scope_swap("nv-x-p1", "stremio", KG, 2);
  store_scope_swap("stremio", "nv-x-p1", KG, 2);
  snprintf(p, sizeof p, "%s/acct", d);
  chmod(p, 0500);
  CHECK(!store_disconnect_scoped_key("g") && !store_node("g"), "a folder that cannot be written: not all done yet");
  chmod(p, 0755);
  CHECK(acct_grant(d, "nv-x-p1.json", "again"), "(the copy still has it)");
  SDL_Delay(5100);
  store_pump();
  CHECK(!acct_grant(d, "nv-x-p1.json", "again") && acct_lib(d, "nv-x-p1.json", "Nuvio film"),
        "the next try from the pump removes it, keeping the rest");
}
static int replaced = -100, answered;
static void replace_done(int result, void *ud) {
  replaced = result;
  answered++;
}
static void wait_answer(int n) {
  for (int i = 0; i < 300 && answered < n; i++) {
    store_pump();
    SDL_Delay(10);
  }
}
/* A write to a profile that is set aside: stale and failed are different answers, and the second can be asked again. */
static void replaced_later(const char *base) {
  char d[1200], p[1300];
  fresh_dir(base, "later", d, sizeof d);
  store_init(d);
  set_grant("A film", "old");
  store_scope_swap("nv-x-p1", "nv-x-p2", KG, 2);
  cJSON *old = cJSON_Parse("{\"service\":\"trakt\",\"token\":\"old\"}");
  cJSON *fresh = cJSON_Parse("{\"service\":\"trakt\",\"token\":\"fresh\"}");
  cJSON *other = cJSON_Parse("{\"service\":\"trakt\",\"token\":\"other\"}");
  CHECK(store_scope_replace_later("nv-x-p1", "g", other, fresh, 0, replace_done, NULL), "queued (stale owner)");
  wait_answer(1);
  CHECK(replaced == STORE_SCOPE_STALE && acct_grant(d, "nv-x-p1.json", "old"),
        "a grant that changed: stale, not written");
  CHECK(store_scope_replace_later("nv-x-p9", "g", old, fresh, 0, replace_done, NULL), "queued (no such profile)");
  wait_answer(2);
  CHECK(replaced == STORE_SCOPE_STALE, "a profile that is gone: stale");
  if (geteuid() != 0) {
    snprintf(p, sizeof p, "%s/acct", d);
    chmod(p, 0500);
    CHECK(store_scope_replace_later("nv-x-p1", "g", old, fresh, 0, replace_done, NULL), "queued (write fails)");
    wait_answer(3);
    chmod(p, 0755);
    CHECK(replaced == STORE_SCOPE_RETRY && acct_grant(d, "nv-x-p1.json", "old"),
          "a failed write: retry, file untouched");
  }
  CHECK(store_scope_replace_later("nv-x-p1", "g", old, fresh, 0, replace_done, NULL), "queued again");
  wait_answer(geteuid() != 0 ? 4 : 3);
  CHECK(replaced == STORE_SCOPE_SAVED && acct_grant(d, "nv-x-p1.json", "fresh") &&
            acct_lib(d, "nv-x-p1.json", "A film"),
        "the same grant written when asked again, the rest of the file as it was");
  CHECK(store_scope_replace_later("nv-x-p1", "g", old, fresh, 0, replace_done, NULL), "queued (already written)");
  wait_answer(geteuid() != 0 ? 5 : 4);
  CHECK(replaced == STORE_SCOPE_SAVED && acct_grant(d, "nv-x-p1.json", "fresh"),
        "a file that already holds the new grant: saved");
  cJSON_Delete(old);
  cJSON_Delete(fresh);
  cJSON_Delete(other);
}
/* what a profile sees (the addons switched off, Home's rows): each profile's own, and one that never chose keeps the
   ones in use */
static void seen_per_profile(const char *base) {
  char d[1200];
  fresh_dir(base, "s-seen", d, sizeof d);
  store_init(d);
  store_set("uiLang", "fr");
  store_set("adOn_sports", "off");
  store_set("hrow_1", "off");
  store_set("heroSource", "films");
  store_set("showsTab", "false");
  store_set("liveTab", "true");
  store_scope_swap("nv-x-p1", "nv-x-p2", KG, 2);
  CHECK(!strcmp(store_get("adOn_sports", ""), "off") && !strcmp(store_get("heroSource", ""), "films"),
        "a profile new here starts with the choices in use");
  CHECK(!strcmp(store_get("showsTab", ""), "false") && !strcmp(store_get("liveTab", ""), "true"),
        "and the tabs in use");
  store_set("showsTab", "true");
  store_set("liveTab", "false");
  store_set("animeTab", "true");
  store_remove("adOn_sports");
  store_remove("hrow_1");
  store_set("adOn_films", "off");
  store_set("adOnly", "x"); /* (not one of them: only the start of the name is alike) */
  store_set("uiLang", "de");
  for (int i = 0; i < 3; i++) {
    store_scope_swap("nv-x-p2", "nv-x-p1", KG, 2);
    CHECK(!strcmp(store_get("adOn_sports", ""), "off") && !strcmp(store_get("hrow_1", ""), "off"),
          "the first profile's choices are back");
    CHECK(!store_get("adOn_films", NULL), "and the second's did not follow");
    CHECK(!strcmp(store_get("showsTab", ""), "false") && !strcmp(store_get("liveTab", ""), "true") &&
              !store_get("animeTab", NULL),
          "the first profile's tabs are back");
    CHECK(!strcmp(store_get("uiLang", ""), "de") && !strcmp(store_get("adOnly", ""), "x"), "the device's own stay");
    CHECK(!store_node("seen"), "their place in the file is no key of the state");
    store_scope_swap("nv-x-p1", "nv-x-p2", KG, 2);
    CHECK(!strcmp(store_get("adOn_films", ""), "off") && !store_get("adOn_sports", NULL) && !store_get("hrow_1", NULL),
          "the second profile's choices are back");
    CHECK(!strcmp(store_get("showsTab", ""), "true") && !strcmp(store_get("liveTab", ""), "false") &&
              !strcmp(store_get("animeTab", ""), "true"),
          "and its tabs");
  }
  /* a profile set aside before the choices were each profile's own */
  put(d, "acct/nv-x-p3.json", "{\"lib\":{\"tt3\":{\"_id\":\"tt3\"}}}");
  store_scope_swap("nv-x-p2", "nv-x-p3", KG, 2);
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt3") && !strcmp(store_get("adOn_films", ""), "off"),
        "an older file: the ones in use stay");
  /* with everything on: that is a choice too */
  store_remove("adOn_films");
  store_remove("heroSource");
  store_scope_swap("nv-x-p3", "nv-x-p1", KG, 2);
  store_scope_swap("nv-x-p1", "nv-x-p3", KG, 2);
  CHECK(!store_get("adOn_films", NULL) && !store_get("adOn_sports", NULL) && !store_get("heroSource", NULL),
        "a profile with every addon on stays so");
  /* a choice that became each profile's own after the others: a file without it leaves the one in use */
  put(d, "acct/nv-x-p4.json", "{\"lib\":{},\"seen\":{\"showsTab\":\"true\"}}");
  store_set("recsPaused", "true");
  store_scope_swap("nv-x-p3", "nv-x-p4", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "true"), "the history stays paused");
  store_remove("recsPaused");
  store_scope_swap("nv-x-p4", "nv-x-p3", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "true"), "paused where it was");
  store_scope_swap("nv-x-p3", "nv-x-p4", KG, 2);
  CHECK(strcmp(store_get("recsPaused", "false"), "true"), "and not in the profile that switched it off");
  /* paused in one profile since the switch is each one's own: an older file keeps what the device had before */
  store_set("recsPaused", "false");
  store_scope_note("recsPaused");
  store_set("recsPaused", "true");
  store_scope_note("recsPaused"); /* (only the first time counts) */
  put(d, "acct/nv-x-p6.json", "{\"lib\":{},\"seen\":{\"showsTab\":\"true\"}}");
  store_scope_swap("nv-x-p4", "nv-x-p6", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "false"), "another profile's pause does not reach an older file");
  store_scope_swap("nv-x-p6", "nv-x-p4", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "true"), "and stays where it was set");
  store_set("recsPaused", "false");
  store_remove("recsPausedWas");
  /* paused in one profile, then another one opened here for the first time */
  store_scope_swap("nv-x-p4", "nv-x-p3", KG, 2);
  store_set("adOn_films", "off");
  store_scope_swap("nv-x-p3", "nv-x-p5", KG, 2);
  CHECK(!store_get("recsPaused", NULL) && !strcmp(store_get("adOn_films", ""), "off"),
        "a new profile's history is not paused; the addons' switches are the ones in use");
  store_scope_swap("nv-x-p5", "nv-x-p3", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "true"), "still paused where it was");
  store_scope_swap("nv-x-p3", "stremio", KG, 2);
  CHECK(!strcmp(store_get("recsPaused", ""), "true"), "and it stays paused from one account to another");
}
static const char *const K[] = { "lib", "addons", "nvLastSync" };
/* what an earlier version left in the file: freed memory for a year (tests/nuvio/merge sends the library whole, and
   Nuvio refuses all of it for one such byte) */
static void damaged_text(const char *dir) {
  char p[1200];
  snprintf(p, sizeof p, "%s/damaged.json", dir);
  FILE *f = fopen(p, "wb");
  fputs("{\"lib\":{\"tt1\":{\"year\":\"P\\u000f\x95\\u0012^tz\xc0\\u0012\",\"name\":\"Ni\xc3\xb1"
        "a \xf0\x9f\x8e\xac\","
        "\"logo\":\"cut \xc3\"}},\"kept\":\"{\\\"a\\\":\\\"x\xff\\u0001y\\\"}\",\"line\":\"a\\nb\xe2\x82\","
        "\"caf\xe9:1\":{\"_id\":\"caf\xe9:1\"}}",
        f);
  fclose(f);
  int present;
  cJSON *r = store_load_json(p, &present), *it = cJSON_GetObjectItem(cJSON_GetObjectItem(r, "lib"), "tt1");
  CHECK(present == 1 && it, "a file with damaged text is still read");
  CHECK(!strcmp(js_str(it, "year", "?"), ""), "freed memory is left empty");
  CHECK(!strcmp(js_str(it, "name", ""), "Ni\xc3\xb1"
                                        "a \xf0\x9f\x8e\xac"),
        "good text beside it stays as it is");
  CHECK(!strcmp(js_str(it, "logo", ""), "cut "), "a character cut short goes, the rest stays");
  CHECK(!strcmp(js_str(r, "kept", ""), "{\"a\":\"x\001y\"}"), "an object kept as text is not emptied");
  CHECK(!strcmp(js_str(r, "line", ""), "a\nb"), "a new line is no damage");
  CHECK(!strcmp(js_str(cJSON_GetObjectItem(r, "caf:1"), "_id", ""), "caf:1"), "a title stays under its own id");
  cJSON_Delete(r);
  remove(p);
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  store_init(argv[1]);
  damaged_text(argv[1]);
  failed_sets();
  store_set("uiLang", "fr");
  store_set_node("lib", cJSON_Parse("{\"tt1\":{\"_id\":\"tt1\",\"name\":\"A's film\"}}"));
  store_set_node("addons", cJSON_Parse("[{\"transportUrl\":\"a\"}]"));
  store_set("nvLastSync", "111");
  CHECK(store_set_node("addons", cJSON_Parse("[{\"transportUrl\":\"b\"}]")) &&
            !strcmp(js_str(cJSON_GetArrayItem(store_node("addons"), 0), "transportUrl", ""), "b"),
        "a node is replaced by the new one");
  store_set_node("addons", cJSON_Parse("[{\"transportUrl\":\"a\"}]"));
  char *before = cJSON_PrintUnformatted(store_node("lib"));
  store_scope_swap("nv-x-p1", "nv-x-p2", K, 3);
  cJSON *expected = cJSON_CreateString("111"), *replacement = cJSON_CreateString("333");
  cJSON *other = cJSON_CreateString("444");
  CHECK(store_scope_replace("nv-x-p1", "nvLastSync", expected, replacement), "update the inactive profile");
  CHECK(!store_scope_replace("nv-x-p1", "nvLastSync", expected, other), "reject stale replies");
  CHECK(store_scope_replace("nv-x-p1", "nvLastSync", expected, replacement), "the same reply again: already saved");
  CHECK(store_scope_replace("nv-x-p1", "nvLastSync", replacement, expected), "restore the original value");
  cJSON_Delete(expected);
  cJSON_Delete(replacement);
  cJSON_Delete(other);
  CHECK(!store_node("lib") && !store_node("addons") && !store_get("nvLastSync", NULL),
        "a profile new here starts empty");
  CHECK(!strcmp(store_get("uiLang", ""), "fr"), "settings stay with the device");
  store_set_node("lib", cJSON_Parse("{\"tt2\":{\"_id\":\"tt2\",\"name\":\"B's film\"}}"));
  store_set("nvLastSync", "222");
  for (int i = 0; i < 20; i++) {
    store_scope_swap("nv-x-p2", "nv-x-p1", K, 3);
    char *now = cJSON_PrintUnformatted(store_node("lib"));
    CHECK(now && !strcmp(now, before), "A comes back byte for byte (at once after B)");
    free(now);
    CHECK(!strcmp(store_get("nvLastSync", ""), "111"), "with its last sync");
    store_scope_swap("nv-x-p1", "nv-x-p2", K, 3);
    CHECK(!strcmp(store_get("nvLastSync", ""), "222"), "B too");
    CHECK(cJSON_GetObjectItem(store_node("lib"), "tt2") != NULL, "B's title");
  }
  free(before);
  store_scope_forget("nv-");
  char p[1200];
  struct stat st;
  snprintf(p, sizeof p, "%s/acct/nv-x-p1.json", argv[1]);
  CHECK(stat(p, &st) != 0, "sign-out leaves no file behind");
  folder_ready(argv[1]);
  unreadable_state(argv[1]);
  restored_and_forgotten(argv[1]);
  failed_print(argv[1]);
  failed_scope_write(argv[1]);
  held_over_a_start(argv[1]);
  full_disk(argv[1]);
  disconnected_everywhere(argv[1]);
  replaced_later(argv[1]);
  seen_per_profile(argv[1]);
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
