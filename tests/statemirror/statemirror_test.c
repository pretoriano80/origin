/* The state's second copy (store.c, SB_STATE_MIRROR): what is sent is the sign-in and the short settings, not the library
   or a long string; a start with no state.json takes it back and writes state.json again; a state.json that is there
   is not replaced by it; a sign-out empties what is kept. The platform's place is a string here. */
#include "core/store.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
/* Duplicate copies the key once, then AddItemToObject allocates its own copy. */
static const char testKey[] = "mirrorAllocationTestSetting";
static int keyCopies;
static void *fail_key_insert(size_t size) {
  if (size == sizeof testKey && ++keyCopies == 2)
    return NULL;
  return malloc(size);
}
static char *kept;
static int saves, failNext; /* failNext: the next saves do not reach the preferences */
void plat_thread_background(int nice) {
  (void)nice;
}
int plat_state_mirror_save(const char *json) {
  saves++;
  if (failNext)
    return 0;
  free(kept);
  kept = json ? strdup(json) : NULL;
  return 1;
}
char *plat_state_mirror_load(void) {
  return kept ? strdup(kept) : NULL;
}
static int fails;
#define CHECK(c, what)                               \
  do {                                               \
    if (!(c)) {                                      \
      fails++;                                       \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
    }                                                \
  } while (0)
static int has(const char *needle) {
  return kept && strstr(kept, needle) != NULL;
}
int main(int argc, char **argv) {
  const char *base = argc > 1 ? argv[1] : "/tmp";
  char a[1200], b[1200], c[1200], p[1300];
  snprintf(a, sizeof a, "%s/a", base);
  snprintf(b, sizeof b, "%s/b", base);
  snprintf(c, sizeof c, "%s/c", base);
  mkdir(a, 0755);
  mkdir(b, 0755);
  mkdir(c, 0755);
  store_init(a);
  CHECK(!kept, "nothing is kept before anything is saved");
  store_set("authKey", "KEY123");
  store_set("subsLang", "spa");
  char *big = malloc(6000);
  memset(big, 'x', 5999);
  big[5999] = 0;
  store_set("bigText", big);
  free(big);
  cJSON *lib = cJSON_CreateObject();
  cJSON_AddStringToObject(lib, "id", "tt1");
  store_set_node("lib", lib);
  cJSON *user = cJSON_CreateObject();
  cJSON_AddStringToObject(user, "email", "a@b.c");
  store_set_node("user", user);
  store_set_node("deviceKidsLock", cJSON_Parse("{\"pin\":\"0123456789abcdef\",\"kidsAge\":7}"));
  store_set_node("spProfiles", cJSON_Parse("[{\"id\":\"2\",\"name\":\"Bea\"}]"));
  store_set_node("savedCollections", cJSON_Parse("[{\"name\":\"Westerns\",\"items\":[{\"id\":\"tt7\"}]}]"));
  store_set_node("cwDismissed", cJSON_Parse("{\"tt8\":1}"));
  cJSON *many = cJSON_CreateArray(); /* over what one entry may take */
  for (int i = 0; i < 2000; i++)
    cJSON_AddItemToArray(many, cJSON_CreateString("tt00000"));
  store_set_node("recsDismissedTT", many);
  CHECK(store_flush(), "flush");
  CHECK(has("\"deviceKidsLock\""), "the Kids lock is kept");
  CHECK(has("\"Bea\"") && has("\"Westerns\"") && has("\"tt8\""), "what was made on this device is kept");
  CHECK(!has("recsDismissedTT"), "a list that is too long is not");
  CHECK(has("\"authKey\":\"KEY123\""), "the sign-in is kept");
  CHECK(has("\"subsLang\":\"spa\""), "a short setting is kept");
  CHECK(has("\"email\":\"a@b.c\""), "the account's user is kept");
  CHECK(!has("bigText") && !has("xxxx"), "a long string is not kept");
  CHECK(!has("\"lib\""), "the library is not kept");
  int n = saves;
  CHECK(store_flush(), "flush again");
  store_set("subsLang", "spa");
  CHECK(store_flush() && saves == n, "nothing new, nothing sent again");
  store_set("subsLang", "eng");
  CHECK(store_flush() && saves == n + 1 && has("\"subsLang\":\"eng\""), "a change is sent");

  /* the folder emptied by the system: a new start takes it back, and writes state.json again */
  store_init(b);
  CHECK(!strcmp(store_get("authKey", ""), "KEY123"), "the sign-in comes back");
  CHECK(!strcmp(store_get("subsLang", ""), "eng"), "a setting comes back");
  CHECK(store_node("user") != NULL, "the user comes back");
  CHECK(store_node("deviceKidsLock") != NULL, "the Kids lock comes back");
  CHECK(cJSON_GetArraySize(store_node("spProfiles")) == 1 && cJSON_GetArraySize(store_node("savedCollections")) == 1,
        "the profiles and the collections come back");
  CHECK(store_node("lib") == NULL, "the library does not");
  n = saves;
  CHECK(store_flush(), "flush after the restore");
  snprintf(p, sizeof p, "%s/state.json", b);
  CHECK(access(p, R_OK) == 0, "state.json is written back");
  CHECK(saves == n, "what came back is not sent again");

  /* a state.json that is there is the truth */
  store_init(b);
  CHECK(!strcmp(store_get("authKey", ""), "KEY123"), "state.json read as it is");
  store_set("authKey", "OTHER");
  CHECK(store_flush(), "flush");
  store_init(b);
  CHECK(!strcmp(store_get("authKey", ""), "OTHER"), "the kept copy does not replace state.json");

  /* a sign-out: nothing of the sign-in stays kept */
  store_set("authKey", NULL);
  CHECK(store_flush(), "flush after sign-out");
  CHECK(!has("authKey"), "the sign-in is not kept after a sign-out");

  /* a write that fails is tried again: a failed sign-out, then the retry, leaves no sign-in kept */
  store_set("authKey", "AGAIN");
  CHECK(store_flush() && has("AGAIN"), "signed in again");
  failNext = 1;
  store_set("authKey", NULL);
  CHECK(store_flush(), "flush with a failing write");
  CHECK(has("AGAIN"), "the failed write left the old copy");
  n = saves;
  CHECK(store_flush() && saves == n + 1, "a failed write is sent again on the next flush");
  failNext = 0;
  CHECK(store_flush() && saves == n + 2 && !has("authKey"), "the retry empties the kept sign-in");
  n = saves;
  CHECK(store_flush() && saves == n, "and once kept it is not sent again");

  store_set(testKey, "old");
  CHECK(store_flush() && has("old"), "initial setting saved");
  store_set(testKey, "new");
  n = saves;
  cJSON_Hooks hooks = { fail_key_insert, free };
  cJSON_InitHooks(&hooks);
  CHECK(store_flush(), "disk flush succeeds when mirror insertion fails");
  cJSON_InitHooks(NULL);
  CHECK(keyCopies == 2 && saves == n && has("old"), "failed insertion preserves the previous snapshot");
  CHECK(store_flush() && saves == n + 1 && has("new"), "retry includes the missing setting");

  /* nothing kept, an empty folder: an empty start */
  free(kept);
  kept = NULL;
  store_init(c);
  CHECK(!strcmp(store_get("authKey", "none"), "none"), "nothing kept, nothing restored");

  if (fails)
    return 1;
  printf("ALL PASSED\n");
  return 0;
}
