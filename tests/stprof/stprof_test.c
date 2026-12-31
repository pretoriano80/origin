/* A Stremio account's profiles on this device (core/stprof.c) over the real store: the list, each profile's own data
   swapped in and back byte for byte, the account's own profile kept, the PIN, removing, and signing out. */
#include "core/stprof.h"
#include "core/kids.h"
#include "core/kidslock.h"
#include "core/prof.h"
#include "core/store.h"
#include "core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
void plat_thread_background(int nice) {
  (void)nice;
}

/* the profile layer (core/prof.c) as the account kinds define it, without the Nuvio client behind it */
int prof_local(void) {
  return strcmp(store_get("acctKind", ""), "nuvio") != 0;
}
int prof_current(void) {
  return prof_local() ? sp_current() : atoi(store_get("nvProfile", "0"));
}
int prof_scope(char *out, size_t cap) {
  int cur = prof_current();
  out[0] = 0;
  if (!cur)
    return 0;
  if (prof_local())
    sp_scope(cur, out, cap);
  else
    snprintf(out, cap, "nv-%s-p%d", store_get("nvOwner", ""), cur);
  return 1;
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
static int has_file(const char *dir, const char *name) {
  char p[1300];
  struct stat st;
  snprintf(p, sizeof p, "%s/acct/%s.json", dir, name);
  return stat(p, &st) == 0;
}
static void put_lib(const char *id, const char *name) {
  char j[160];
  snprintf(j, sizeof j, "{\"%s\":{\"_id\":\"%s\",\"name\":\"%s\"}}", id, id, name);
  store_set_node("lib", cJSON_Parse(j));
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  const char *dir = argv[1];
  store_init(dir);
  if (argc > 2) {
    if (!strcmp(argv[2], "nv-lock")) {
      store_set("acctKind", "nuvio");
      store_set("nvOwner", "household");
      store_set("nvProfile", "2");
      store_set_node("nvProfiles", cJSON_Parse("[{\"i\":1,\"pin\":true},{\"i\":2,\"name\":\"Kids\",\"pin\":false}]"));
      CHECK(!device_kids_active() && device_kids_limit() < 0, "a name never activates the lock");
      CHECK(device_kids_start(1, 7, 0, "1234") == 0, "cannot lock a different profile");
      CHECK(device_kids_start(2, 7, 0, "12") == 0 && device_kids_start(2, 7, 0, "123a") == 0, "invalid PIN");
      CHECK(device_kids_start(2, 7, 0, "1234") == 1, "set Nuvio TV lock");
      CHECK(device_kids_start(2, 16, 1, "2222") == 0, "cannot overwrite the parent's lock");
      CHECK(!device_kids_pin_ok("0000") && device_kids_pin_ok("1234"), "TV PIN verified locally");
      CHECK(!js_bool(cJSON_GetArrayItem(store_node("nvProfiles"), 1), "pin", 1), "remote PIN untouched");
      /* (no store_flush here: the lock is on disk when start returns, which the next phase reads) */
    } else if (!strcmp(argv[2], "nv-unlock")) {
      CHECK(device_kids_active() && device_kids_limit() == 7 && !device_kids_live(), "Nuvio restart remains locked");
      store_set_node("nvProfiles", cJSON_CreateArray());
      store_remove("nvRefresh");
      CHECK(device_kids_limit() == 7, "profile refresh and expired session preserve lock");
      CHECK(device_kids_exit("0000") == 0 && device_kids_limit() == 7, "wrong exit PIN");
      CHECK(device_kids_exit("1234") == 1, "parent can exit offline");
      CHECK(!device_kids_active() && !device_kids_pin_ok("1234"), "clear lock after exit");
    } else if (!strcmp(argv[2], "lock")) {
      int id = sp_add("Child", "Parent");
      sp_select(id);
      CHECK(device_kids_start(id, 7, 0, "1234") == 0, "a profile with no PIN has no parent PIN");
      sp_pin_set(id, "1234");
      CHECK(device_kids_start(id, 7, 0, "1234") == 1, "persist lock");
    } else if (!strcmp(argv[2], "unlock")) {
      int id = sp_current();
      CHECK(device_kids_active() && device_kids_limit() == 7 && !device_kids_live(), "lock survives restart");
      sp_select(SP_MAIN);
      CHECK(sp_current() == id && device_kids_exit("1235") == 0, "still protected after restart");
      CHECK(device_kids_exit("1234") == 1, "persist parent exit");
    } else if (!strcmp(argv[2], "guess")) {
      /* the parent PIN cannot be tried without end: after 5 misses in a row, a wait, and the right PIN waits too */
      int id = sp_add("Child", "Parent");
      sp_select(id);
      sp_pin_set(id, "1234");
      CHECK(device_kids_start(id, 7, 0, "1234") == 1, "guess: lock");
      int free = 1;
      for (int i = 0; i < 4; i++)
        free &= device_kids_exit("0000") == 0 && device_kids_exit_wait() == 0;
      CHECK(free, "four misses: no wait yet");
      CHECK(device_kids_exit("0000") == 0 && device_kids_exit_wait() > 0 && device_kids_exit_wait() <= 30,
            "the fifth miss: a wait of 30 s");
      CHECK(device_kids_exit("1234") == -2 && device_kids_active(), "the right PIN is not tried while waiting");
    } else if (!strcmp(argv[2], "guess-restart")) {
      CHECK(device_kids_active() && device_kids_exit_wait() > 0, "the wait survives a restart");
      CHECK(device_kids_exit("1234") == -2 && device_kids_active(), "still waiting after a restart");
      cJSON *l = cJSON_Duplicate(store_node("deviceKidsLock"), 1);
      cJSON_ReplaceItemInObject(l, "waitUntil", cJSON_CreateNumber(1)); /* (the wait is over) */
      store_set_node("deviceKidsLock", l);
      CHECK(device_kids_exit_wait() == 0, "the wait ends");
      CHECK(device_kids_exit("0000") == 0 && device_kids_exit_wait() > 30, "the next miss waits longer (60 s)");
      cJSON *l2 = cJSON_Duplicate(store_node("deviceKidsLock"), 1);
      cJSON_ReplaceItemInObject(l2, "waitUntil", cJSON_CreateNumber(1));
      store_set_node("deviceKidsLock", l2);
      CHECK(device_kids_exit("1234") == -2, "the copy in memory holds the wait when the saved one is lost");
    } else if (!strcmp(argv[2], "guess-end")) {
      cJSON *l = cJSON_Duplicate(store_node("deviceKidsLock"), 1);
      cJSON_ReplaceItemInObject(l, "waitUntil", cJSON_CreateNumber(1));
      store_set_node("deviceKidsLock", l);
      CHECK(device_kids_exit("1234") == 1 && !device_kids_active(), "the right PIN after the wait exits");
    } else if (!strcmp(argv[2], "failed")) {
      /* a write that fails leaves the mode as it was, in both directions, and the next try goes through */
      if (geteuid() == 0) {
        puts("failed: skipped (root ignores a folder's permissions)");
        return 0;
      }
      int id = sp_add("Child", "Parent");
      sp_select(id);
      sp_pin_set(id, "1234");
      CHECK(store_flush(), "the profiles are saved first");
      CHECK(chmod(dir, 0555) == 0, "make the data folder read-only");
      CHECK(device_kids_start(id, 7, 0, "1234") == -1, "start: not saved");
      CHECK(!device_kids_active() && !store_node("deviceKidsLock"), "start: the mode did not change");
      chmod(dir, 0755);
      CHECK(device_kids_start(id, 7, 0, "1234") == 1 && device_kids_active(), "start: tried again");
      chmod(dir, 0555);
      CHECK(device_kids_exit("1234") == -1, "exit: not saved");
      CHECK(device_kids_active() && device_kids_limit() == 7 && device_kids_pin_ok("1234"), "exit: still locked");
      chmod(dir, 0755);
      CHECK(device_kids_exit("1234") == 1 && !device_kids_active(), "exit: tried again");
    } else {
      CHECK(!device_kids_active() && device_kids_limit() == -1 && !device_kids_live(), "exit survives restart");
    }
    printf("%s: %d checks, %d failed\n", argv[2], checks, fails);
    return !!fails;
  }
  store_set_node("user", cJSON_Parse("{\"_id\":\"u/1\",\"email\":\"a@b.c\"}"));

  /* no list: nothing changes for an account that never made a profile */
  CHECK(sp_count() == 0 && sp_current() == 0 && !sp_local_only() && !*sp_name(), "no profiles to begin with");
  sp_select(2);
  CHECK(sp_current() == 0, "nothing to select without a list");
  CHECK(!sp_add("", "Main") && sp_count() == 0, "no name: no profile");

  /* the first one added makes the account's own first, and stays on it, its data untouched */
  put_lib("tt1", "A's film");
  store_set_node("streams", cJSON_Parse("{\"tt1_x\":{\"addon\":\"a\"}}"));
  store_set_node("trackMem", cJSON_Parse("{\"tt1\":{\"a\":{\"lang\":\"en\"}}}"));
  int kid = sp_add("Kids", "Alice");
  CHECK(kid == 2 && sp_count() == 2 && sp_current() == SP_MAIN, "Kids is 2, the account's own is the one in use");
  NvProfile p;
  CHECK(sp_get(0, &p) && p.index == SP_MAIN && !strcmp(p.name, "Alice") && !p.pin, "the account's own, by its name");
  CHECK(sp_get(1, &p) && p.index == 2 && !strcmp(p.name, "Kids") && p.color != 0, "the new one, with a colour");
  CHECK(!strcmp(sp_name(), "Alice") && !sp_local_only(), "the account's own syncs");
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt1") != NULL, "its data stayed where it was");
  CHECK(sp_add("kids", "x") == 2 && sp_count() == 2, "the same name again: the same profile, not another");
  char *before = cJSON_PrintUnformatted(store_node("lib"));
  char *beforeStreams = cJSON_PrintUnformatted(store_node("streams"));

  store_set("adOn_sports", "off");

  /* switching: each its own list, progress and streams, and back exactly */
  sp_select(kid);
  CHECK(sp_current() == kid && sp_local_only() && !strcmp(sp_name(), "Kids"), "Kids in use, and local only");
  CHECK(!store_node("lib") && !store_node("streams"), "a new profile starts empty");
  CHECK(cJSON_IsArray(store_node("spProfiles")) && store_node("user"), "the list and the account stay");
  CHECK(!store_node("trackMem"), "Kids does not inherit the tracks the account's own remembered");
  put_lib("tt2", "Cartoon");
  store_set("recsLang1", "hi");
  CHECK(!strcmp(store_get("adOn_sports", ""), "off"), "a new profile starts with the addons as they are switched");
  store_remove("adOn_sports");
  store_set("adOn_films", "off");
  store_set_node("trackMem", cJSON_Parse("{\"tt2\":{\"a\":{\"lang\":\"hi\"}}}"));
  for (int i = 0; i < 20; i++) {
    sp_select(SP_MAIN);
    char *now = cJSON_PrintUnformatted(store_node("lib")), *ns = cJSON_PrintUnformatted(store_node("streams"));
    CHECK(now && !strcmp(now, before) && ns && !strcmp(ns, beforeStreams), "the account's own is back byte for byte");
    CHECK(!strcmp(store_get("recsLang1", ""), ""), "and Kids' language did not follow");
    CHECK(!strcmp(store_get("adOn_sports", ""), "off") && !store_get("adOn_films", NULL),
          "and the addon it switched off is off, not the one Kids did");
    CHECK(!cJSON_GetObjectItem(store_node("trackMem"), "tt2") && cJSON_GetObjectItem(store_node("trackMem"), "tt1"),
          "and Kids' remembered tracks did not follow, the account's own did");
    free(now);
    free(ns);
    sp_select(kid);
    CHECK(cJSON_GetObjectItem(store_node("lib"), "tt2") != NULL && !cJSON_GetObjectItem(store_node("lib"), "tt1"),
          "Kids has its own title only");
    CHECK(!strcmp(store_get("recsLang1", ""), "hi"), "and its language");
    CHECK(!strcmp(store_get("adOn_films", ""), "off") && !store_get("adOn_sports", NULL), "and its addons");
    CHECK(cJSON_GetObjectItem(store_node("trackMem"), "tt2") && !cJSON_GetObjectItem(store_node("trackMem"), "tt1"),
          "and its own remembered tracks only");
  }
  free(before);
  free(beforeStreams);
  CHECK(store_node("user") != NULL, "the account is not part of a profile");

  /* the PIN */
  CHECK(sp_pin_check(kid, "1234"), "no PIN: any is fine");
  CHECK(device_kids_limit() == -1 && device_kids_start(kid, 7, 0, "") == 0, "requires a parent PIN");
  sp_pin_set(kid, "1234");
  CHECK(device_kids_start(kid, 7, 0, "1235") == 0, "wrong PIN cannot change restrictions");
  CHECK(device_kids_start(kid, 7, 0, "1234") == 1 && device_kids_limit() == 7 && !device_kids_live(),
        "locked, Live TV off");
  sp_select(SP_MAIN);
  sp_pin_set(kid, "");
  CHECK(sp_current() == kid && !sp_pin_check(kid, ""), "no switch or removing the lock");
  CHECK(device_kids_exit("0") == 0 && device_kids_limit() == 7, "wrong exit PIN");
  CHECK(device_kids_exit("1234") == 1 && device_kids_limit() == -1, "the PIN it was locked with exits");
  sp_pin_set(kid, "");
  CHECK(device_kids_start(kid, 12, 1, "1234") == 0, "no profile PIN, no parent PIN: nothing starts");
  sp_pin_set(kid, "1234");
  CHECK(device_kids_start(kid, 12, 1, "1234") == 1 && device_kids_live(), "explicit Live TV permission");
  CHECK(device_kids_exit("1234") == 1 && !device_kids_live() && device_kids_limit() == -1, "parent exits");
  CHECK(!kids_allowed(NULL, 12) && !kids_allowed(&(Rating){.rating="G"}, 12), "unknown or other region");
  CHECK(kids_allowed(&(Rating){ .rating = "TV-Y7", .certified = 1, .certifiedAge = 7 }, 7), "boundary");
  CHECK(!kids_allowed(&(Rating){ .rating = "TV-14", .certified = 1, .certifiedAge = 14 }, 13), "over ceiling");
  CHECK(!kids_allowed(&(Rating){ .rating = "NR" }, 16), "unrated");
  CHECK(!kids_allowed(&(Rating){ .rating = "G", .certified = 0 }, 16),
        "a rating that was not certified in the country and kind");
  CHECK(kids_allowed(&(Rating){ .rating = "12+", .certified = 1, .certifiedAge = 12 }, 12), "regional age");
  Rating local = { .rating = "TV-Y7", .certified = 1, .certifiedAge = 7 };
  CHECK(kids_video_allowed("series", "tt1", &local, 7, 0, "series", "tt1", "tt1:2:3"), "resume episode");
  CHECK(!kids_video_allowed("series", "tt1", &local, 7, 0, "series", "tt1", "tt11:2:3"), "foreign episode");
  CHECK(!kids_video_allowed("series", "tt1", &local, 7, 0, "series", "tt1", "tt1:2:x"), "invalid episode");
  CHECK(!kids_video_allowed("movie", "tt1", &local, 7, 0, "movie", "tt2", "tt2"), "direct link");
  CHECK(!kids_video_allowed("movie", "tt1", &local, 6, 0, "movie", "tt1", "tt1"), "lowered limit");
  CHECK(!kids_video_allowed("tv", "ch", NULL, 7, 0, "tv", "ch", "ch"), "TV off");
  CHECK(kids_video_allowed("tv", "ch", NULL, 7, 1, "tv", "ch", "ch"), "TV on");
  CHECK(sp_get(1, &p) && p.pin, "the list says it is locked");
  CHECK(sp_pin_check(kid, "1234") && !sp_pin_check(kid, "1235") && !sp_pin_check(kid, ""), "only its PIN opens it");
  CHECK(sp_pin_check(SP_MAIN, "1234") && sp_get(0, &p) && !p.pin, "another profile is not locked by it");
  char *kept = cJSON_PrintUnformatted(store_node("spProfiles"));
  CHECK(kept && !strstr(kept, "1234"), "the PIN itself is not kept");
  free(kept);
  sp_pin_set(kid, "");
  CHECK(sp_pin_check(kid, "x") && sp_get(1, &p) && !p.pin, "no PIN again");

  /* a name and a colour of its own */
  CHECK(!sp_rename(kid, "") && !sp_rename(kid, "alice") && !sp_rename(kid, "ALICE"), "no name, or another's: refused");
  CHECK(sp_rename(kid, "Junior") && sp_get(1, &p) && !strcmp(p.name, "Junior"), "renamed");
  CHECK(sp_rename(kid, "junior") && sp_rename(kid, "Kids") && !strcmp(sp_name(), "Kids"), "its own name again is fine");
  sp_set_color(kid, 0x43A047);
  CHECK(sp_get(1, &p) && p.color == 0x43A047 && sp_get(0, &p) && p.color != 0x43A047, "its colour, not another's");
  sp_set_color(kid, 0xFFFFFFFFu);
  CHECK(sp_get(1, &p) && p.color == 0xFFFFFF, "a colour is kept to its three bytes");
  CHECK(!sp_rename(9, "Nine"), "one that is not there");

  /* adding up to the limit, removing */
  CHECK(sp_add("Three", "x") == 3 && sp_add("Four", "x") == 4 && sp_add("Five", "x") == 5 && sp_add("Six", "x") == 6,
        "up to six");
  CHECK(sp_add("Seven", "x") == 0 && sp_count() == SP_MAX, "no seventh");
  CHECK(!sp_remove(SP_MAIN), "the account's own cannot go");
  CHECK(!sp_remove(kid), "the one in use cannot go");
  CHECK(!sp_remove(9), "one that is not there cannot go");
  sp_select(3);
  put_lib("tt3", "Three's");
  sp_select(SP_MAIN);
  char s3[160], d[1300];
  sp_scope(3, s3, sizeof s3);
  CHECK(has_file(dir, s3), "Three's data waits in a file");
  CHECK(sp_remove(3) && sp_count() == SP_MAX - 1 && !has_file(dir, s3), "removed with its data");
  CHECK(sp_add("Again", "x") == 3, "its place is used again");
  sp_select(3);
  CHECK(!store_node("lib"), "and never with the old one's data");
  sp_select(SP_MAIN);
  for (int i = 2; i <= SP_MAX; i++)
    sp_remove(i);
  CHECK(sp_count() == 0 && sp_current() == 0 && !sp_local_only(), "only the account's own left: no list, as at first");
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt1") != NULL, "and its data is where it was");
  snprintf(d, sizeof d, "%s/acct", dir);

  /* the list goes with the account when it is set aside, and signing out leaves nothing */
  sp_add("Kids", "Alice");
  sp_select(2);
  put_lib("tt2", "Cartoon");
  sp_select(SP_MAIN);
  sp_forget();
  CHECK(sp_count() == 0 && sp_current() == 0, "signed out: no profiles");
  sp_scope(2, s3, sizeof s3);
  CHECK(!has_file(dir, s3), "and no file of theirs");

  /* profiles made while the account's details had not come: they keep their data and PINs once the details are here */
  store_remove("user");
  sp_add("Kids", "Main");
  sp_pin_set(2, "1234");
  sp_select(2);
  put_lib("tt2", "Cartoon");
  sp_select(SP_MAIN);
  for (int i = 0; i < 2; i++) { /* (and when they come once more) */
    cJSON *u = cJSON_Parse("{\"_id\":\"late\",\"email\":\"a@test\"}");
    sp_keep_scope(u);
    store_set_node("user", u);
  }
  CHECK(sp_pin_check(2, "1234") && !sp_pin_check(2, "1235"), "the account's name came late: the PIN still opens");
  sp_select(2);
  CHECK(cJSON_GetObjectItem(store_node("lib"), "tt2") != NULL, "and the profile has its own list");
  sp_select(SP_MAIN);
  sp_forget();
  store_set_node("user", cJSON_Parse("{\"_id\":\"next\"}"));
  cJSON *u = cJSON_Parse("{\"_id\":\"next\"}");
  sp_keep_scope(u);
  CHECK(!cJSON_GetObjectItem(u, "spOwner"), "no profiles made without a name: nothing is noted");
  cJSON_Delete(u);
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
