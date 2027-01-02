#include "core/cwother.h"
#include "core/app.h"
#include "core/isodate.h"
#include "core/json.h"
#include "core/kidslock.h"
#include "core/net.h"
#include "core/nuvio.h"
#include "core/stprof.h"
#include "core/store.h"
#include "core/storescope.h"
#include "core/stremio.h"
#include "core/wetrakr.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NODE "cwOther"
#define MAX_N 200
#define KEPT (180 * 86400000.0)
#define LOT 40 /* titles in one request */
#define SOON 3 /* s: a few removed one after the other go together */
#define TRIES 5 /* then only when that account is used */

static double due; /* when something is to be sent (s, time()); 0: nothing */
static int busy, tries, gen;
static char busyTo[160];
static int busyProfile; /* Nuvio's, that the requests under way are for */

static double now_ms(void) {
  return (double)time(NULL) * 1000;
}
static void scope(int other, char *out, size_t cap) { /* whose the account in use is, or the other one */
  if (acct_is_nuvio() != (other != 0))
    nv_scope(nv_profile_current(), out, cap);
  else
    snprintf(out, cap, "stremio");
}
static void num(cJSON *o, const char *k, double v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddNumberToObject(o, k, v);
}
static int is(const cJSON *e, const char *id) {
  return id && *id && (!strcmp(js_str(e, "id", ""), id) || !strcmp(js_str(e, "other", ""), id));
}
static void iso_now(char *out, size_t cap, double after) { /* later than after, whatever this clock says */
  double ms = now_ms();
  time_t t = (time_t)((after >= ms && after < 32503680000000.0 /* the year 3000 */ ? after + 1000 : ms) / 1000);
  strftime(out, cap, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t));
}
static int linked(void) {
  return wetrakr_connected() && acct_other_kept() && !device_kids_active();
}
static void note(const char *type, const char *id, int back) {
  char to[160];
  cJSON *list = linked() && *id ? store_branch(NODE, 1) : NULL, *e, *next, *was = NULL;
  if (!list)
    return;
  scope(1, to, sizeof to);
  for (e = list->child; e; e = next) {
    next = e->next;
    if (is(e, id) && !strcmp(js_str(e, "to", ""), to))
      was = e;
    else if (js_num(e, "at", 0) < now_ms() - KEPT)
      cJSON_Delete(cJSON_DetachItemViaPointer(list, e));
  }
  if (back && !was)
    return;
  if (back && !js_num(was, "sent", 0) && !(busy && !strcmp(busyTo, to))) { /* (that account never heard of it) */
    cJSON_Delete(cJSON_DetachItemViaPointer(list, was));
    store_set_node(NODE, list);
    return;
  }
  if (!was) {
    const char *other = lib_id_alias(type, id);
    was = cJSON_CreateObject();
    cJSON_AddStringToObject(was, "id", id);
    if (other && strcmp(other, id))
      cJSON_AddStringToObject(was, "other", other);
    cJSON_AddStringToObject(was, "to", to);
    cJSON_AddItemToArray(list, was);
  }
  if (!back)
    num(was, "at", now_ms());
  num(was, "back", back);
  num(was, "sent", 0);
  num(was, "n", js_num(was, "n", 0) + 1); /* (an answer on its way is to what it was before) */
  while (cJSON_GetArraySize(list) > MAX_N)
    cJSON_DeleteItemFromArray(list, 0);
  store_set_node(NODE, list);
  tries = 0;
  due = (double)time(NULL) + SOON;
}
void cwother_removed(const char *type, const char *id) {
  note(type, id, 0);
}
void cwother_put_back(const char *id) {
  note("", id, 1);
}
void cwother_settle(void) {
  cJSON *list = store_node(NODE), *e, *next;
  char me[160];
  int n = 0, went = 0;
  if (!list || !list->child)
    return;
  scope(0, me, sizeof me);
  for (e = list->child; e; e = next) {
    next = e->next;
    if (strcmp(js_str(e, "to", ""), me))
      continue;
    const char *id = js_str(e, "id", "");
    const cJSON *l = lib_get(id);
    if (!l)
      l = lib_get(id = js_str(e, "other", ""));
    const cJSON *s = js_obj(l, "state");
    if (s && !js_num(e, "back", 0) &&
        sb_iso_ms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched")) <= js_num(e, "at", 0) && !lib_cw_dismissed(l))
      went += lib_cw_remove(id);
    cJSON_Delete(cJSON_DetachItemViaPointer(list, e));
    n++;
  }
  if (!n)
    return;
  store_set_node(NODE, list);
  if (went) {
    fprintf(stderr, "[cw-other] removed in the other account before: %d title(s) leave Continue Watching here\n", went);
    app_cw_stale();
  }
}

/* ---- what is sent ------------------------------------------------------------------------------------------------ */
static cJSON *lot; /* copies of the entries the requests under way are about */
static void finish(int ok, const char *why, int st) {
  cJSON *list = store_node(NODE), *e, *c, *next;
  int off = 0, back = 0;
  if (ok)
    for (e = list ? list->child : NULL; e; e = next) {
      next = e->next;
      cJSON_ArrayForEach(c, lot) {
        if (strcmp(js_str(c, "id", ""), js_str(e, "id", "")) || strcmp(js_str(c, "to", ""), js_str(e, "to", "")))
          continue;
        cJSON *place = cJSON_DetachItemFromObjectCaseSensitive(c, "place");
        if (place) { /* (also when it was put back meanwhile: that needs it) */
          cJSON_DeleteItemFromObjectCaseSensitive(e, "place");
          cJSON_AddItemToObject(e, "place", place);
        }
        if (js_num(c, "n", 0) != js_num(e, "n", 0))
          break;
        if (js_num(e, "back", 0)) {
          back++;
          cJSON_Delete(cJSON_DetachItemViaPointer(list, e));
        } else {
          off++;
          num(e, "sent", 1);
        }
        break;
      }
    }
  if (ok && list)
    store_set_node(NODE, list);
  const char *who = !strcmp(busyTo, "stremio") ? "Stremio" : "Nuvio";
  if (ok)
    fprintf(stderr, "[cw-other] told %s, not in use now: %d removed from Continue Watching, %d put back\n", who, off,
            back);
  else
    fprintf(stderr, "[cw-other] %s was not told: %s (HTTP %d)\n", who, why, st);
  cJSON_Delete(lot);
  lot = NULL;
  busy = 0;
  if (ok) {
    tries = 0;
    due = (double)time(NULL) + SOON; /* (looked at once more: there may be others) */
  } else
    due = ++tries < TRIES ? (double)time(NULL) + (15 << tries) : 0;
}
/* Nuvio: a row for each video with a place */
static double row_ms(const cJSON *r) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(r, "last_watched");
  if (cJSON_IsNumber(v))
    return v->valuedouble > 1e12 ? v->valuedouble : v->valuedouble * 1000;
  return sb_iso_ms(v);
}
static char *nuvio_body(const char *key, cJSON *rows) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "p_profile_id", busyProfile);
  cJSON_AddItemToObject(o, key, rows);
  cJSON_AddStringToObject(o, "p_origin_client_id", store_get("nvClient", ""));
  char *t = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return t;
}
static cJSON *nuvioDel; /* (after the places put back) */
static void nuvio_done(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b;
  (void)n;
  if ((int)(intptr_t)ud != gen)
    return;
  int ok = st >= 200 && st < 300;
  if (ok && nuvioDel) {
    char *t = nuvio_body("p_keys", nuvioDel);
    nuvioDel = NULL;
    nv_rpc_raw("sync_delete_watch_progress", t, nuvio_done, ud);
    free(t);
    return;
  }
  cJSON_Delete(nuvioDel);
  nuvioDel = NULL;
  finish(ok, "the places were not taken", st);
}
static void nuvio_rows(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  if ((int)(intptr_t)ud != gen)
    return;
  cJSON *j = st == 200 ? net_json(b) : NULL, *c;
  if (!cJSON_IsArray(j)) {
    net_json_free(j);
    finish(0, "its places could not be read", st);
    return;
  }
  cJSON *up = cJSON_CreateArray();
  const cJSON *r;
  nuvioDel = cJSON_CreateArray();
  cJSON_ArrayForEach(c, lot) {
    const cJSON *kept = NULL, *there = NULL;
    cJSON_ArrayForEach(r, j) {
      if (!is(c, js_str(r, "content_id", "")))
        continue;
      if (!there || row_ms(r) > row_ms(there))
        there = r;
    }
    if (js_num(c, "back", 0)) {
      cJSON *p = cJSON_DetachItemFromObjectCaseSensitive(c, "place");
      if (p && !there && js_str(p, "progress_key", "")[0]) {
        num(p, "last_watched", now_ms());
        cJSON_AddItemToArray(up, p);
      } else
        cJSON_Delete(p);
      continue;
    }
    if (there && row_ms(there) > js_num(c, "at", 0))
      continue; /* (played since: it stays) */
    cJSON_ArrayForEach(r, j) {
      const char *key = js_str(r, "progress_key", "");
      if (!*key || !is(c, js_str(r, "content_id", "")))
        continue;
      cJSON_AddItemToArray(nuvioDel, cJSON_CreateString(key));
      if (!kept || row_ms(r) > row_ms(kept))
        kept = r;
    }
    if (kept) { /* as it goes up again: Nuvio's own fields only */
      static const char *const K[] = { "content_id", "content_type", "video_id", "season", "episode", "progress_key" };
      cJSON *p = cJSON_CreateObject();
      for (unsigned i = 0; i < sizeof K / sizeof *K; i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(kept, K[i]);
        cJSON_AddItemToObject(p, K[i], v ? cJSON_Duplicate(v, 1) : cJSON_CreateNull());
      }
      cJSON_AddNumberToObject(p, "position", js_num(kept, "position_ms", js_num(kept, "position", 0)));
      cJSON_AddNumberToObject(p, "duration", js_num(kept, "duration_ms", js_num(kept, "duration", 0)));
      cJSON_DeleteItemFromObjectCaseSensitive(c, "place");
      cJSON_AddItemToObject(c, "place", p);
    }
  }
  net_json_free(j);
  if (!nuvioDel->child) {
    cJSON_Delete(nuvioDel);
    nuvioDel = NULL;
  }
  if (up->child) {
    char *t = nuvio_body("p_entries", up);
    nv_rpc_raw("sync_push_watch_progress", t, nuvio_done, ud);
    free(t);
    return;
  }
  cJSON_Delete(up);
  nuvio_done(200, NULL, 0, ud); /* (what is to go, or nothing) */
}
static void nuvio_send(void) {
  char t[64];
  snprintf(t, sizeof t, "{\"p_profile_id\":%d}", busyProfile);
  nv_rpc_raw("sync_pull_watch_progress", t, nuvio_rows, (void *)(intptr_t)gen);
}
/* Stremio: the key waits with the rest of that account's data in a file, which has the whole library: read on a thread
 */
static struct {
  char path[1400], key[256];
  int local, done; /* local: a profile that is this device's own, nothing of which is sent */
} file;
static void *file_thread(void *ud) {
  (void)ud;
  int present = 0;
  cJSON *o = store_load_json(file.path, &present);
  snprintf(file.key, sizeof file.key, "%s", js_str(o, "authKey", ""));
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(o, "spProfile");
  int cur = cJSON_IsNumber(p) ? p->valueint : atoi(js_str(o, "spProfile", "0"));
  file.local = cur && cur != SP_MAIN && cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(o, "spProfiles")) > 0;
  cJSON_Delete(o);
  __atomic_store_n(&file.done, 1, __ATOMIC_RELEASE);
  return NULL;
}
static int stremio_ok(int st, const cJSON *j) { /* (an error comes as HTTP 200 too) */
  return st == 200 && cJSON_GetObjectItemCaseSensitive(j, "result") && !js_obj(j, "error");
}
static unsigned stremio_post(const char *fn, cJSON *o, NetCb cb, void *ud) { /* takes o */
  char url[120];
  cJSON_AddStringToObject(o, "authKey", file.key);
  cJSON_AddStringToObject(o, "collection", "libraryItem");
  char *t = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  snprintf(url, sizeof url, STREMIO_API "/api/%s", fn);
  unsigned r = net_post_json(url, t, cb, ud);
  free(t);
  return r;
}
static void stremio_done(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  if ((int)(intptr_t)ud != gen)
    return;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  int ok = stremio_ok(st, j);
  net_json_free(j);
  finish(ok, "the titles were not taken", st);
}
static int stremio_change(cJSON *c, cJSON *it) { /* 1: the title is another one now */
  cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
  double at = js_num(c, "at", 0), to = js_num(s, "timeOffset", 0);
  if (!s)
    return 0;
  if (js_num(c, "back", 0)) {
    const cJSON *p = js_obj(c, "place");
    if (!cJSON_GetObjectItemCaseSensitive(s, "cwOff") || to > 0)
      return 0; /* (played since) */
    cJSON_DeleteItemFromObjectCaseSensitive(s, "cwOff");
    if (js_num(p, "timeOffset", 0) > 0 && !strcmp(js_str(p, "video_id", ""), js_str(s, "video_id", ""))) {
      char iso[40];
      num(s, "timeOffset", js_num(p, "timeOffset", 0));
      iso_now(iso, sizeof iso, at);
      cJSON_DeleteItemFromObjectCaseSensitive(s, "lastWatched");
      cJSON_AddStringToObject(s, "lastWatched", iso);
    }
  } else {
    if (sb_iso_ms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched")) > at ||
        (to <= 0 && strcmp(js_str(it, "type", ""), "series")))
      return 0;
    cJSON *p = cJSON_CreateObject();
    cJSON_AddNumberToObject(p, "timeOffset", to);
    cJSON_AddStringToObject(p, "video_id", js_str(s, "video_id", ""));
    cJSON_DeleteItemFromObjectCaseSensitive(c, "place");
    cJSON_AddItemToObject(c, "place", p);
    num(s, "timeOffset", 0);
    num(s, "cwOff", at);
  }
  char iso[40];
  iso_now(iso, sizeof iso, sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime")));
  cJSON_DeleteItemFromObjectCaseSensitive(it, "_mtime");
  cJSON_AddStringToObject(it, "_mtime", iso);
  return 1;
}
static void stremio_items(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  if ((int)(intptr_t)ud != gen)
    return;
  cJSON *j = st == 200 ? net_json(b) : NULL, *c;
  if (!stremio_ok(st, j)) {
    net_json_free(j);
    finish(0, "its titles could not be read", st);
    return;
  }
  cJSON *changes = cJSON_CreateArray();
  const cJSON *it;
  cJSON_ArrayForEach(it, js_arr(j, "result"))
    cJSON_ArrayForEach(c, lot)
      if (is(c, js_str(it, "_id", ""))) {
        cJSON *copy = cJSON_Duplicate(it, 1);
        if (copy && stremio_change(c, copy))
          cJSON_AddItemToArray(changes, copy);
        else
          cJSON_Delete(copy);
        break;
      }
  net_json_free(j);
  if (!changes->child) {
    cJSON_Delete(changes);
    finish(1, "", st);
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "changes", changes);
  if (!stremio_post("datastorePut", o, stremio_done, ud))
    finish(0, "no request could be made", 0);
}
static void stremio_send(void) {
  if (file.local) { /* (when that profile is used next) */
    tries = TRIES;
    finish(0, "a profile of this device's own is chosen there", 0);
    return;
  }
  if (!file.key[0]) {
    finish(0, "its sign-in could not be read", 0);
    return;
  }
  cJSON *o = cJSON_CreateObject(), *ids = cJSON_AddArrayToObject(o, "ids"), *c;
  cJSON_ArrayForEach(c, lot) {
    cJSON_AddItemToArray(ids, cJSON_CreateString(js_str(c, "id", "")));
    if (js_str(c, "other", "")[0])
      cJSON_AddItemToArray(ids, cJSON_CreateString(js_str(c, "other", "")));
  }
  cJSON_AddBoolToObject(o, "all", 0);
  if (!stremio_post("datastoreGet", o, stremio_items, (void *)(intptr_t)gen))
    finish(0, "no request could be made", 0);
}
enum { B_NO, B_FILE, B_SENT };
void cwother_tick(void) {
  static int begun;
  if (!begun) { /* (left from the last time the app was open) */
    begun = 1;
    if (cJSON_GetArraySize(store_node(NODE)))
      due = (double)time(NULL) + 20;
  }
  char to[160];
  if (busy == B_FILE && __atomic_load_n(&file.done, __ATOMIC_ACQUIRE)) {
    scope(1, to, sizeof to);
    busy = B_SENT;
    if (strcmp(to, busyTo)) /* (the accounts were switched meanwhile) */
      finish(0, "it is in use now", 0);
    else
      stremio_send();
    return;
  }
  if (busy || !due || (double)time(NULL) < due)
    return;
  due = 0;
  const cJSON *list = store_node(NODE), *e;
  if (!cJSON_GetArraySize(list) || !linked())
    return;
  scope(1, to, sizeof to);
  lot = cJSON_CreateArray();
  cJSON_ArrayForEach(e, list)
    if (!strcmp(js_str(e, "to", ""), to) && !js_num(e, "sent", 0) && cJSON_GetArraySize(lot) < LOT)
      cJSON_AddItemToArray(lot, cJSON_Duplicate(e, 1));
  if (!cJSON_GetArraySize(lot)) {
    cJSON_Delete(lot);
    lot = NULL;
    return;
  }
  gen++;
  snprintf(busyTo, sizeof busyTo, "%s", to);
  busy = B_SENT;
  busyProfile = nv_profile_current();
  if (!acct_is_nuvio()) {
    nuvio_send();
    return;
  }
  snprintf(file.path, sizeof file.path, "%s/acct/stremio.json", store_data_dir());
  file.done = 0;
  busy = B_FILE;
  pthread_t t;
  if (pthread_create(&t, NULL, file_thread, NULL)) {
    busy = B_SENT;
    finish(0, "no thread", 0);
  } else
    pthread_detach(t);
}
