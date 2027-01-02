/* A title taken out of Continue Watching leaves WeTrakr's too, and no other account or device sends it back */
#include "core/wetrakr_places.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define OK(c, what)                            \
  do {                                         \
    checks++;                                  \
    if (!(c)) {                                \
      fails++;                                 \
      printf("FAIL %d: %s\n", __LINE__, what); \
    }                                          \
  } while (0)
#define T0 1798800000000.0 /* 2027-01-01T10:40:00Z */
#define MIN 60000.0

static cJSON *film(int tmdb, const char *at) {
  char t[300];
  snprintf(
      t, sizeof t,
      "{\"ids\":{\"tmdb\":%d,\"imdb\":\"tt%d\",\"slug\":\"x\"},\"playback\":{\"status\":\"paused\",\"tracked_at\":\"%s\"}}",
      tmdb, tmdb, at);
  return cJSON_Parse(t);
}
static cJSON *episode(int tmdb, int se, int ep, const char *at) {
  char t[300];
  snprintf(t, sizeof t,
           "{\"season_number\":%d,\"number\":%d,\"show\":{\"ids\":{\"tmdb\":%d}},\"playback\":{\"status\":\"paused\","
           "\"tracked_at\":\"%s\"}}",
           se, ep, tmdb, at);
  return cJSON_Parse(t);
}
static cJSON *list, *films, *eps, *none;
static void fresh(void) {
  cJSON_Delete(list);
  cJSON_Delete(films);
  cJSON_Delete(eps);
  list = cJSON_CreateArray();
  films = cJSON_CreateArray();
  eps = cJSON_CreateArray();
}
static const char AT[] = "2027-01-01T10:30:00.000Z"; /* T0 - 10 min */
#define AT_MS (T0 - 10 * MIN)

int main(void) {
  int again;
  cJSON *ids = cJSON_Parse("{\"tmdb\":5}"), *other = cJSON_Parse("{\"tmdb\":6}"), *show = cJSON_Parse("{\"tmdb\":50}");
  none = cJSON_CreateArray();

  /* taken out here */
  fresh();
  cJSON_AddItemToArray(films, film(5, AT));
  cJSON_AddItemToArray(eps, episode(50, 1, 3, AT));
  OK(wetrakr_places_read(list, films, eps, T0) && cJSON_GetArraySize(list) == 2, "both are known");
  OK(!wetrakr_places_read(list, films, eps, T0 + MIN), "nothing new: nothing to save");
  cJSON *p = wetrakr_places_of_row(list, films->child, 0), *q = wetrakr_places_of_row(list, eps->child, 1);
  OK(p && q && p != q, "each row has its own");
  OK(!wetrakr_places_leaves(p, 0, AT_MS, &again), "not taken out: it stays");
  OK(!wetrakr_places_leaves(p, AT_MS - 10 * MIN, AT_MS, &again) && !again, "played since, on another device: it stays");
  OK(wetrakr_places_leaves(p, T0, AT_MS, &again), "taken out after it was played");
  OK(wetrakr_places_leaves(p, AT_MS - MIN, AT_MS, &again), "the clocks differ a little");
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, AT_MS, T0) == WT_PLACE_SEND, "it is in the list: nothing is gone");
  wetrakr_places_cut(p, "tt5", T0);

  /* the request */
  cJSON *ask = cJSON_CreateObject();
  cJSON *e4 = episode(50, 1, 4, AT), *e5 = episode(50, 2, 1, AT);
  OK(wetrakr_places_ask(ask, films->child, 0) && wetrakr_places_ask(ask, eps->child, 1) &&
         wetrakr_places_ask(ask, e4, 1) && wetrakr_places_ask(ask, e5, 1),
     "asked");
  char *t = cJSON_PrintUnformatted(ask);
  OK(!strcmp(
         t,
         "{\"movies\":[{\"ids\":{\"imdb\":\"tt5\",\"tmdb\":5},\"status\":\"paused\"}],\"shows\":[{\"ids\":{\"tmdb\":50},"
         "\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":3,\"status\":\"paused\"},{\"number\":4,\"status\":"
         "\"paused\"}]},{\"number\":2,\"episodes\":[{\"number\":1,\"status\":\"paused\"}]}]}]}"),
     t);
  free(t);
  cJSON_Delete(ask);
  cJSON_Delete(e4);
  cJSON_Delete(e5);

  /* the other account of this device, which has the place too */
  OK(wetrakr_places_leaves(p, 0, AT_MS, &again), "the row is there still: it leaves there too");
  OK(!wetrakr_places_leaves(p, 0, T0 + MIN, &again), "not when it was played there since");
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, AT_MS, 0) == WT_PLACE_CUT, "it goes, without waiting for the marks");
  OK(wetrakr_places_here(list, "x:5", ids, 0, 0, AT_MS, 0) == WT_PLACE_CUT, "known by WeTrakr's ids");
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, T0 + MIN, 0) == WT_PLACE_SEND, "played since: sent");
  OK(wetrakr_places_here(list, "tt6", other, 0, 0, AT_MS, T0) == WT_PLACE_SEND, "another film is sent");
  cJSON_DeleteItemFromArray(films, 0);
  wetrakr_places_read(list, films, eps, T0 + MIN);
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, AT_MS, 0) == WT_PLACE_CUT, "and after it left the list");

  /* put back */
  OK(wetrakr_places_back(list, "tt5", T0 + 2 * MIN) && !wetrakr_places_back(list, "tt9", T0), "put back");
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, AT_MS, T0 + 3 * MIN) == WT_PLACE_SEND, "then it is sent again");
  wetrakr_places_read(list, films, eps, T0 + 3 * MIN);
  OK(wetrakr_places_here(list, "tt5", ids, 0, 0, AT_MS, T0 + 4 * MIN) == WT_PLACE_SEND, "also when that takes a while");
  cJSON_AddItemToArray(films, film(5, AT));
  wetrakr_places_read(list, films, eps, T0 + 5 * MIN);
  p = wetrakr_places_of_row(list, films->child, 0);
  OK(!wetrakr_places_leaves(p, T0 + MIN, AT_MS, &again) && again, "the other account puts it back as well");
  OK(wetrakr_places_leaves(p, T0 + 9 * MIN, AT_MS, &again), "taken out once more");

  /* gone at WeTrakr: taken out on another device, or finished */
  cJSON_DeleteItemFromArray(eps, 0);
  wetrakr_places_read(list, films, eps, T0 + 10 * MIN);
  OK(wetrakr_places_here(list, "tt50", show, 1, 3, AT_MS, T0) == WT_PLACE_KEEP, "not sent, and not taken out yet");
  OK(wetrakr_places_here(list, "tt50", show, 1, 3, AT_MS, T0 + 11 * MIN) == WT_PLACE_CUT,
     "the marks came and it is not finished: taken out");
  OK(wetrakr_places_here(list, "tt50", show, 1, 4, T0 + 20 * MIN, T0 + 30 * MIN) == WT_PLACE_SEND,
     "the next episode is sent");
  OK(wetrakr_places_here(list, "tt50", show, 1, 3, T0 + 20 * MIN, T0 + 30 * MIN) == WT_PLACE_SEND, "begun again: sent");

  /* played again elsewhere after it was taken out here */
  fresh();
  cJSON_AddItemToArray(films, film(5, AT));
  wetrakr_places_read(list, films, eps, T0);
  wetrakr_places_cut(list->child, "tt5", T0);
  cJSON_DeleteItemFromArray(films, 0);
  cJSON_AddItemToArray(films, film(5, "2027-01-01T12:00:00.000Z"));
  OK(wetrakr_places_read(list, films, eps, T0 + 90 * MIN), "a later place");
  OK(!wetrakr_places_leaves(list->child, T0, AT_MS, &again), "it stays");

  /* an answer with nothing in it */
  fresh();
  for (int i = 1; i <= 3; i++)
    cJSON_AddItemToArray(films, film(i, AT));
  wetrakr_places_read(list, films, eps, T0);
  OK(!wetrakr_places_read(list, none, none, T0 + MIN), "not believed");
  OK(wetrakr_places_here(list, "tt1", ids, 0, 0, AT_MS, T0 + 2 * MIN) == WT_PLACE_SEND, "nothing is gone");

  /* forgotten in the end */
  cJSON_DeleteItemFromArray(films, 0);
  wetrakr_places_read(list, films, eps, T0);
  wetrakr_places_read(list, films, eps, T0 + 200 * 86400000.0);
  OK(cJSON_GetArraySize(list) == 2, "after half a year");

  cJSON_Delete(list);
  cJSON_Delete(films);
  cJSON_Delete(eps);
  cJSON_Delete(none);
  cJSON_Delete(ids);
  cJSON_Delete(other);
  cJSON_Delete(show);
  printf("wetrakr places: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
  return fails != 0;
}
