#include "core/wetrakr_places.h"
#include "core/wetrakr_sync_state.h"
#include <stdio.h>
#include <string.h>

#define MAX_N 600
#define KEPT (180 * 86400000.0) /* what left the list is known this long: an account not used for months still has it \
                                 */
#define SKEW \
  120000.0 /* this device's clock and WeTrakr's, and the last save of a place after the last word to WeTrakr */
#define EMPTY_N 3 /* a list that had this many and has none at all now: not believed */

static const cJSON *get(const cJSON *o, const char *k) {
  return cJSON_GetObjectItemCaseSensitive(o, k);
}
static double num(const cJSON *o, const char *k) {
  const cJSON *v = get(o, k);
  return cJSON_IsNumber(v) ? v->valuedouble : 0;
}
static const char *str(const cJSON *o, const char *k) {
  const cJSON *v = get(o, k);
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
static void put(cJSON *o, const char *k, double v) {
  cJSON *old = (cJSON *)get(o, k);
  if (old)
    cJSON_SetNumberValue(old, v);
  else if (v)
    cJSON_AddNumberToObject(o, k, v);
}
static int same_ids(const cJSON *a, const cJSON *b) {
  static const char *const K[] = { "tmdb", "tvdb" };
  if (str(a, "imdb")[0] && !strcmp(str(a, "imdb"), str(b, "imdb")))
    return 1;
  for (int i = 0; i < 2; i++)
    if (num(a, K[i]) > 0 && num(a, K[i]) == num(b, K[i]))
      return 1;
  return 0;
}
static const cJSON *row_ids(const cJSON *row, int episode) {
  return get(episode ? get(row, "show") : row, "ids");
}
static cJSON *ids_copy(const cJSON *ids) {
  static const char *const K[] = { "tmdb", "tvdb" };
  cJSON *o = cJSON_CreateObject();
  if (o && str(ids, "imdb")[0])
    cJSON_AddStringToObject(o, "imdb", str(ids, "imdb"));
  for (int i = 0; o && i < 2; i++)
    if (num(ids, K[i]) > 0)
      cJSON_AddNumberToObject(o, K[i], num(ids, K[i]));
  if (o && !o->child) {
    cJSON_Delete(o);
    o = NULL;
  }
  return o;
}
cJSON *wetrakr_places_of_row(const cJSON *list, const cJSON *row, int episode) {
  const cJSON *e, *ids = row_ids(row, episode);
  int se = episode ? (int)num(row, "season_number") : 0, ep = episode ? (int)num(row, "number") : 0;
  cJSON_ArrayForEach(e, list)
    if ((int)num(e, "se") == se && (int)num(e, "ep") == ep && same_ids(get(e, "ids"), ids))
      return (cJSON *)e;
  return NULL;
}
static double row_at(const cJSON *row) {
  int64_t ms = 0;
  const char *at = str(get(row, "playback"), "tracked_at");
  return wetrakr_sync_valid_iso8601(at) && wetrakr_sync_iso8601_to_ms(at, &ms) ? (double)ms : 0;
}
static int read_rows(cJSON *list, const cJSON *rows, int episode) {
  const cJSON *row;
  int changed = 0;
  cJSON_ArrayForEach(row, rows) {
    double at = row_at(row);
    if (!at || (episode && num(row, "number") < 1))
      continue;
    cJSON *e = wetrakr_places_of_row(list, row, episode);
    if (!e) {
      cJSON *ids = ids_copy(row_ids(row, episode));
      e = ids ? cJSON_CreateObject() : NULL;
      if (!e || !cJSON_AddItemToObject(e, "ids", ids)) {
        cJSON_Delete(ids);
        cJSON_Delete(e);
        continue;
      }
      if (episode) {
        put(e, "se", num(row, "season_number"));
        put(e, "ep", num(row, "number"));
      }
      cJSON_AddItemToArray(list, e);
      changed = 1;
    } else if (at > num(e, "at") + 1000) { /* played again since */
      changed = 1;
      put(e, "cut", 0);
    }
    if (num(e, "here") != 1 && !num(e, "cut"))
      changed = 1;
    if (at > num(e, "at"))
      put(e, "at", at);
    put(e, "here", 2); /* (2: in this reading) */
    if (!num(e, "cut"))
      put(e, "gone", 0);
  }
  return changed;
}
int wetrakr_places_read(cJSON *list, const cJSON *movies, const cJSON *episodes, double now) {
  int had = 0, changed;
  cJSON *e, *next;
  cJSON_ArrayForEach(e, list)
    had += num(e, "here") != 0;
  if (had >= EMPTY_N && !cJSON_GetArraySize(movies) && !cJSON_GetArraySize(episodes))
    return 0;
  changed = read_rows(list, movies, 0) | read_rows(list, episodes, 1);
  for (e = list->child; e; e = next) {
    next = e->next;
    double here = num(e, "here"), gone = num(e, "gone");
    if (here == 1) { /* it was there the last time */
      changed = 1;
      put(e, "here", 0);
      if (!gone)
        put(e, "gone", now);
    } else if (here == 2)
      put(e, "here", 1);
    else if ((gone ? gone : num(e, "back")) < now - KEPT) {
      changed = 1;
      cJSON_Delete(cJSON_DetachItemViaPointer(list, e));
    }
  }
  for (int n = cJSON_GetArraySize(list); n > MAX_N; n--)
    cJSON_DeleteItemFromArray(list, 0);
  return changed;
}
int wetrakr_places_leaves(const cJSON *e, double dismissed, double last, int *again) {
  double at = num(e, "at");
  *again = 0;
  if (num(e, "cut") && last <= num(e, "gone"))
    return 1;
  if (!e || !dismissed || at > dismissed + SKEW)
    return 0;
  *again = num(e, "back") > dismissed;
  return !*again;
}
void wetrakr_places_cut(cJSON *e, const char *id, double now) {
  if (!e)
    return;
  if (id[0] && !get(e, "id"))
    cJSON_AddStringToObject(e, "id", id);
  if (!num(e, "cut"))
    put(e, "gone", now);
  put(e, "cut", 1);
  put(e, "back", 0);
}
int wetrakr_places_back(cJSON *list, const char *id, double now) {
  cJSON *e;
  int n = 0;
  cJSON_ArrayForEach(e, list)
    if (!strcmp(str(e, "id"), id) || !strcmp(str(get(e, "ids"), "imdb"), id)) {
      put(e, "cut", 0);
      put(e, "gone", 0);
      put(e, "here", 0);
      put(e, "back", now);
      n = 1;
    }
  return n;
}
int wetrakr_places_here(const cJSON *list, const char *id, const cJSON *ids, int season, int episode, double last,
                        double history) {
  const cJSON *e;
  int r = WT_PLACE_SEND;
  cJSON_ArrayForEach(e, list) {
    double gone = num(e, "gone");
    if (!gone || (!num(e, "ep") != !episode) ||
        (strcmp(str(e, "id"), id) && strcmp(str(get(e, "ids"), "imdb"), id) && !same_ids(get(e, "ids"), ids)))
      continue;
    if (num(e, "cut") && last <= gone) /* (the whole title was taken out, whichever its episode) */
      return WT_PLACE_CUT;
    if ((int)num(e, "se") != season || (int)num(e, "ep") != episode || last > num(e, "at") + SKEW)
      continue;
    /* It left the list elsewhere. Finished: the watched mark says so, once it is here, and there is no place any more.
       So one that is still here after the marks came was taken out */
    r = history > gone ? WT_PLACE_CUT : WT_PLACE_KEEP;
  }
  return r;
}
static cJSON *arr_of(cJSON *o, const char *k) {
  cJSON *a = (cJSON *)get(o, k);
  return a ? a : cJSON_AddArrayToObject(o, k);
}
static cJSON *add_new(cJSON *a) {
  cJSON *o = a ? cJSON_CreateObject() : NULL;
  if (o && !cJSON_AddItemToArray(a, o)) {
    cJSON_Delete(o);
    return NULL;
  }
  return o;
}
int wetrakr_places_ask(cJSON *body, const cJSON *row, int episode) {
  const cJSON *ids = row_ids(row, episode);
  cJSON *e, *t = NULL, *s = NULL, *a = arr_of(body, episode ? "shows" : "movies");
  if (episode)
    cJSON_ArrayForEach(e, a)
      if (same_ids(get(e, "ids"), ids))
        t = e;
  if (!t) {
    cJSON *c = ids_copy(ids);
    t = c ? add_new(a) : NULL;
    if (!t || !cJSON_AddItemToObject(t, "ids", c)) {
      cJSON_Delete(c);
      return 0;
    }
  }
  if (!episode)
    return cJSON_AddStringToObject(t, "status", "paused") != NULL;
  /* the status goes on the episode only: on the series it would be the list of the series put on hold */
  a = arr_of(t, "seasons");
  cJSON_ArrayForEach(e, a)
    if (num(e, "number") == num(row, "season_number"))
      s = e;
  if (!s && (!(s = add_new(a)) || !cJSON_AddNumberToObject(s, "number", num(row, "season_number"))))
    return 0;
  t = add_new(arr_of(s, "episodes"));
  return t && cJSON_AddNumberToObject(t, "number", num(row, "number")) &&
         cJSON_AddStringToObject(t, "status", "paused");
}
