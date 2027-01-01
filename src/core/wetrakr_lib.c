/* The library's side of WeTrakr (core/wetrakr.c): what is changed here noted for it (LibHooks), and what it knows
   applied to the library: watched films and episodes, places in what is being watched, a title's status. The marks kept
   on an item: "_wetrakrPlanningPending" (saved here, not yet in WeTrakr's Planning; never sent to an account) and
   its state's "wetrakrOwnership" (which plays came from WeTrakr and which were made here, so neither is counted
   twice). And for the import at the end of this file: "_wetrakrImported" (it put the title in My List),
   "_wetrakrTakenOut" (the viewer removed it: no import brings it back) and "_wetrakrUndone" (an import was taken back:
   it is to leave Nuvio's list too). "_wetrakrTell": watched or saved on another device, see "marks from the account". Main
   thread only */
#include "core/stremio.h"
#include "core/app.h"
#include "core/debuglog.h"
#include "core/json.h"
#include "core/nuvio.h"
#include "core/store.h"
#include "core/upnext.h"
#include "core/wetrakr.h"
#include "core/wetrakr_history_ownership.h"
#include "core/wetrakr_history_reconcile.h"
#include "core/wetrakr_history_resolver.h"
#include "core/wetrakr_progress.h"
#include "core/wetrakr_sync_state.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define PENDING "_wetrakrPlanningPending"

static void now_iso(char *out, size_t cap) {
  time_t t = time(NULL);
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(out, cap, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
}
static int ep_encode(cJSON *s, const cJSON *videos, const int *flags) {
  char *bits = sb_watched_bits(videos, flags);
  if (!bits)
    return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(s, "watched");
  cJSON_AddStringToObject(s, "watched", bits);
  cJSON_DeleteItemFromObjectCaseSensitive(s, "watchedEpisodes");
  free(bits);
  return 1;
}
static const char *meta_imdb_id(const cJSON *meta) {
  const char *id = js_str(meta, "id", "");
  if (!sb_is_imdb(id))
    id = js_str(meta, "imdb_id", "");
  return sb_is_imdb(id) ? id : NULL;
}

/* ---- whose plays they are ---- */
static int history_ownership_set(cJSON *root, const char *key, cJSON *entry) {
  if (!cJSON_IsObject(root) || !key || !*key || !entry) { cJSON_Delete(entry); return 0; }
  cJSON *old = cJSON_GetObjectItemCaseSensitive(root, key);
  if (old) {
    entry->string = strdup(key);
    if (!entry->string || !cJSON_ReplaceItemViaPointer(root, old, entry)) {
      cJSON_Delete(entry);
      return 0;
    }
    return 1;
  }
  if (!cJSON_AddItemToObject(root, key, entry)) { cJSON_Delete(entry); return 0; }
  return 1;
}

static cJSON *history_ownership_root(cJSON *state) {
  const cJSON *old = cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership");
  return cJSON_IsObject(old) ? cJSON_Duplicate(old, 1) : cJSON_CreateObject();
}

/* "gone", on a film's or an episode's entry: it is not watched any more, and until when it was played before that. A
   copy of the old mark that an account still brings is known by it (tell_*) */
static int history_gone_note(cJSON *root, const char *key, const cJSON *before, int was, int is, const char *last) {
  cJSON *entry = cJSON_GetObjectItemCaseSensitive(root, key);
  if (!entry || is) return 1;
  int64_t ms = 0;
  double gone = js_num(cJSON_GetObjectItemCaseSensitive(before, key), "gone", 0);
  if (was) gone = wetrakr_sync_iso8601_to_ms(last, &ms) && ms > 0 ? (double)ms : 1;
  return gone <= 0 || cJSON_AddNumberToObject(entry, "gone", gone) != NULL;
}
/* The plays taken back from this device, by any of its accounts ({play id: when}): another account whose mark is of such
   a play loses it with the play. Without that a mark an account had by itself is kept, as it may be of another play */
#define BACK_NODE "wetrakrTakenBack"
#define BACK_MAX 500
static void back_note(const cJSON *entry) {
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(entry, "play_ids"), *id;
  if (cJSON_GetArraySize(ids) != 1 || js_num(entry, "unmapped", 0) > 0) return; /* (which one goes is not known) */
  const cJSON *kept = store_node(BACK_NODE);
  cJSON *next = kept ? cJSON_Duplicate(kept, 1) : cJSON_CreateObject();
  if (!next) return;
  cJSON_ArrayForEach(id, ids) if (cJSON_IsString(id)) {
    cJSON_DeleteItemFromObjectCaseSensitive(next, id->valuestring);
    cJSON_AddNumberToObject(next, id->valuestring, (double)time(NULL) * 1000);
  }
  while (cJSON_GetArraySize(next) > BACK_MAX) cJSON_DeleteItemFromArray(next, 0);
  store_set_node(BACK_NODE, next);
}
static int id_in(const cJSON *ids, const char *id) {
  const cJSON *e;
  cJSON_ArrayForEach(e, ids) if (cJSON_IsString(e) && !strcmp(e->valuestring, id)) return 1;
  return 0;
}
/* an entry of which such a play is gone at WeTrakr: as one whose marks are all accounted for. NULL: none is */
static cJSON *back_entry(const cJSON *old, const cJSON *remote, int count, int episode) {
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(old, "play_ids"), *back = store_node(BACK_NODE), *id;
  int gone = 0;
  if (!back || js_bool(old, "suppress_remote", 0)) return NULL;
  cJSON_ArrayForEach(id, ids)
    gone |= cJSON_IsString(id) && !id_in(remote, id->valuestring) && cJSON_GetObjectItemCaseSensitive(back, id->valuestring);
  cJSON *e = gone ? cJSON_Duplicate(old, 1) : NULL;
  if (!e) return NULL;
  int plays = cJSON_GetArraySize(ids) + (int)js_num(old, "unmapped", 0);
  cJSON_ReplaceItemInObjectCaseSensitive(e, "local_base", cJSON_CreateNumber(!episode && count > plays ? count - plays : 0));
  cJSON_ReplaceItemInObjectCaseSensitive(e, "known", cJSON_CreateTrue());
  cJSON_ReplaceItemInObjectCaseSensitive(e, "local_watched", cJSON_CreateFalse());
  return e;
}
static void back_forget(const cJSON *entry) { /* marked again here: its play, if it is still there, is wanted */
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(entry, "play_ids"), *kept = store_node(BACK_NODE), *id;
  cJSON *next = NULL;
  cJSON_ArrayForEach(id, ids)
    if (kept && cJSON_IsString(id) && cJSON_GetObjectItemCaseSensitive(kept, id->valuestring) &&
        (next || (next = cJSON_Duplicate(kept, 1))))
      cJSON_DeleteItemFromObjectCaseSensitive(next, id->valuestring);
  if (next) store_set_node(BACK_NODE, next);
}
/* the plays made here, noted under a film's or an episode's key: once WeTrakr knows the title, or can come to */
static void ownership_note(cJSON *state, const char *key, int count, int episode) {
  if (count > 0)
    back_forget(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"), key));
  cJSON *root = history_ownership_root(state);
  const cJSON *old = cJSON_GetObjectItemCaseSensitive(root, key);
  if (!old && !wetrakr_connected()) {
    cJSON_Delete(root);
    return;
  }
  cJSON *none = cJSON_CreateObject();
  cJSON_AddArrayToObject(none, "play_ids");
  const cJSON *from = old ? old : none;
  cJSON *entry = episode ? wetrakr_history_ownership_episode_local(from, count)
                         : wetrakr_history_ownership_movie_local(from, count);
  int ok = root && entry && history_ownership_set(root, key, entry);
  if (ok)
    history_gone_note(root, key, NULL, 1, count > 0, js_str(state, "lastWatched", ""));
  cJSON_Delete(none);
  if (ok) {
    cJSON_DeleteItemFromObjectCaseSensitive(state, "wetrakrOwnership");
    ok = cJSON_AddItemToObject(state, "wetrakrOwnership", root);
  } else if (!root)
    cJSON_Delete(entry);
  if (!ok) {
    cJSON_Delete(root);
    SB_DEBUG_LOG("[wetrakr-history] could not note a play made here\n");
  }
}
/* Tracking status lives at the wetrakrOwnership root (one status per title,
 * separate from per-movie/per-episode play ownership entries). Values:
 * "planning", "watching", "watched", "dropped", "paused", or NULL/absent. */
static void history_ownership_root_status(cJSON *root, const char *status) {
  cJSON *old = cJSON_GetObjectItemCaseSensitive(root, "tracking_status");
  if (old) {
    if (!status || !*status) cJSON_DeleteItemFromObjectCaseSensitive(root, "tracking_status");
    else cJSON_SetValuestring(old, status);
  } else if (status && *status) {
    cJSON_AddStringToObject(root, "tracking_status", status);
  }
}
static void history_ownership_set_tracking_status(cJSON *state, const char *status) {
  if (!state) return;
  cJSON *root = cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership");
  if (!root) {
    if (!status || !*status) return; /* nothing to clear */
    root = cJSON_CreateObject();
    if (!root || !cJSON_AddItemToObjectCS(state, "wetrakrOwnership", root)) {
      cJSON_Delete(root);
      return;
    }
  }
  history_ownership_root_status(root, status);
}

static const char *history_ownership_get_tracking_status(const cJSON *state) {
  if (!state) return NULL;
  const cJSON *root = cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership");
  if (!root || !cJSON_IsObject(root)) return NULL;
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "tracking_status");
  if (!cJSON_IsString(v) || !v->valuestring || !*v->valuestring) return NULL;
  return v->valuestring;
}


/* ---- the ids a title goes by ---- */
static const char *id_alias_get(const char *type, const char *id) {
  return sb_is_imdb(id) ? id : lib_id_alias(type, id);
}
static void history_add_id_string(cJSON *ids, const cJSON *meta, const char *target, const char *source) {
  const char *value = js_str(meta, source, "");
  if (value[0] && strlen(value) < 128) cJSON_AddStringToObject(ids, target, value);
}
static void history_add_id_number(cJSON *ids, const cJSON *meta, const char *target, const char *source) {
  double value = js_num(meta, source, 0);
  if (value > 0 && value <= 2147483647.0 && value == (double)(long long)value)
    cJSON_AddNumberToObject(ids, target, value);
}
static cJSON *history_wetrakr_ids(const char *type, const char *id) {
  const cJSON *meta = sb_meta_cached(type, id);
  const cJSON *nested = cJSON_GetObjectItemCaseSensitive((cJSON *)meta, "ids");
  cJSON *ids = cJSON_CreateObject();
  if (!ids) return NULL;
  const char *imdb = meta_imdb_id(meta);
  if (!imdb) {
    const char *nested_imdb = js_str(nested, "imdb", "");
    if (sb_is_imdb(nested_imdb)) imdb = nested_imdb;
  }
  if (!imdb && sb_is_imdb(id)) imdb = id;
  if (!imdb && (imdb = id_alias_get(type, id)) && !sb_is_imdb(imdb)) imdb = NULL; /* (its details are not in memory) */
  if (imdb) cJSON_AddStringToObject(ids, "imdb", imdb);
#define ADD_STR(dst, src) do { history_add_id_string(ids, meta, dst, src); if (!cJSON_GetObjectItemCaseSensitive(ids, dst)) history_add_id_string(ids, nested, dst, dst); } while (0)
#define ADD_NUM(dst, src) do { history_add_id_number(ids, meta, dst, src); if (!cJSON_GetObjectItemCaseSensitive(ids, dst)) history_add_id_number(ids, nested, dst, dst); } while (0)
  ADD_NUM("tmdb", "tmdb_id"); ADD_NUM("tvdb", "tvdb_id"); ADD_NUM("trakt", "trakt_id");
  ADD_NUM("simkl", "simkl_id"); ADD_NUM("myanimelist", "myanimelist_id");
  ADD_NUM("anilist", "anilist_id"); ADD_NUM("kitsu", "kitsu_id");
  ADD_NUM("anidb", "anidb_id"); ADD_NUM("tvrage", "tvrage_id");
  ADD_STR("letterboxd", "letterboxd_id");
#undef ADD_STR
#undef ADD_NUM
  if (!cJSON_GetArraySize(ids) && id && !strncmp(id, "tmdb:", 5)) {
    char *end = NULL; long v = strtol(id + 5, &end, 10);
    if (end && !*end && v > 0) cJSON_AddNumberToObject(ids, "tmdb", v);
  }
  if (!cJSON_GetArraySize(ids)) { cJSON_Delete(ids); return NULL; }
  return ids;
}

/* ---- what changes here ---- */
#define IMPORTED "_wetrakrImported" /* in My List by the import alone */
#define TAKEN_OUT "_wetrakrTakenOut" /* removed by the viewer: an import leaves it out, whatever is played since */
#define TELL "_wetrakrTell" /* watched or saved on another device since: to be told to WeTrakr, when it does not have it */
#define UNDONE "_wetrakrUndone" /* an import of it was taken back (nuvio_merge.c: many at once are meant) */
static void mark_set(cJSON *l, const char *key, int on) {
  cJSON_DeleteItemFromObjectCaseSensitive(l, key);
  if (on)
    cJSON_AddBoolToObject(l, key, 1);
}
static void pending_set(cJSON *l, int on) {
  cJSON_DeleteItemFromObjectCaseSensitive(l, PENDING);
  if (on)
    cJSON_AddBoolToObject(l, PENDING, 1);
}
/* Planning is for what is not begun: WeTrakr keeps a title in one list, so writing a series there takes it out of
   Watching or Waiting. Begun: an episode is marked here, or was played at WeTrakr */
static int plays_at_wetrakr(const cJSON *state);
static int series_begun(const cJSON *l) {
  const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  return js_num(s, "timesWatched", 0) > 0 || cJSON_GetArraySize(js_arr(s, "watchedEpisodes")) > 0 ||
         cJSON_GetArraySize(js_arr(s, "nvEps")) > 0 || sb_watched_bits_any(js_str(s, "watched", "")) ||
         plays_at_wetrakr(s);
}
int lib_wetrakr_planning_wanted(const cJSON *l) {
  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(l, PENDING)) &&
         (strcmp(js_str(l, "type", ""), "series") || !series_begun(l));
}
static const cJSON *own_of(const cJSON *l, const char *key);
static int drop_known(const char *type, const char *id);
static void out_note(const cJSON *l);
static void out_forget(const char *type, const char *id);
static void drop_note(const char *type, const char *id);
static void on_added(const Item *it, cJSON *l) { /* saved by the viewer, not by an import */
  if (strcmp(it->type, "movie") && strcmp(it->type, "series"))
    return;
  mark_set(l, IMPORTED, 0);
  mark_set(l, TAKEN_OUT, 0);
  mark_set(l, UNDONE, 0);
  pending_set(l, 1);
  out_forget(it->type, it->id);
  if (lib_wetrakr_drop_waiting(it->type, it->id)) drop_note(it->type, it->id); /* (saved after that drop) */
  /* Planning takes it out of Dropped there; one already begun or watched does not go to Planning, so it is taken out by
     itself */
  if (wetrakr_connected() && (lib_item_watched(it) || !lib_wetrakr_planning_wanted(l)) && drop_known(it->type, it->id)) {
    cJSON *ids = history_wetrakr_ids(it->type, js_str(l, "_id", ""));
    if (ids && !strcmp(it->type, "movie"))
      wetrakr_local_remove_dropped_movie(ids);
    else if (ids)
      wetrakr_local_remove_dropped_show(ids);
    cJSON_Delete(ids);
  }
  wetrakr_library_changed();
}
/* Removing an unwatched title takes it out of WeTrakr's Planning too. One watched, dropped or being watched keeps its
   place there */
static void on_removed(const Item *it, cJSON *l) {
  pending_set(l, 0);
  mark_set(l, IMPORTED, 0);
  mark_set(l, TAKEN_OUT, 1);
  if (!wetrakr_connected() || lib_item_watched(it))
    return;
  out_note(l);
  cJSON *ids = history_wetrakr_ids(it->type, js_str(l, "_id", ""));
  if (!ids)
    return;
  if (!strcmp(it->type, "movie"))
    wetrakr_local_remove_planning_movie(ids);
  else
    wetrakr_local_remove_planning_show(ids);
  cJSON_Delete(ids);
}
/* A film marked watched or not. Connected, "not watched" takes back the last play and leaves the older ones, as
   WeTrakr's own does */
static int twinQuiet; /* unmarked because WeTrakr has no play of it any more (twins_unmark) */
static void on_movie(cJSON *l, int on, int plays, int flagged) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  if (!on && wetrakr_connected() && plays > 1) {
    cJSON_DeleteItemFromObjectCaseSensitive(s, "timesWatched");
    cJSON_AddNumberToObject(s, "timesWatched", plays - 1);
    if (flagged) {
      cJSON_DeleteItemFromObjectCaseSensitive(s, "flaggedWatched");
      cJSON_AddNumberToObject(s, "flaggedWatched", flagged);
    }
  }
  if (!on && !twinQuiet) back_note(own_of(l, "movie"));
  ownership_note(s, "movie", (int)js_num(s, "timesWatched", 0), 0);
  pending_set(l, !on && !twinQuiet);
  if (twinQuiet) return;
  if (!wetrakr_connected() || (!on && plays <= 0 && !flagged))
    return;
  cJSON *ids = history_wetrakr_ids("movie", js_str(l, "_id", ""));
  if (!ids || !wetrakr_local_watch_movie(ids, on, on ? js_str(s, "lastWatched", NULL) : NULL))
    SB_DEBUG_LOG("[wetrakr-history] a film's change was not queued (%s)\n", ids ? "outbox" : "no ids known");
  cJSON_Delete(ids);
}
/* Episodes marked watched or not: before and after, a flag per video. Only the ones that changed are sent */
static void on_episodes(cJSON *l, const cJSON *videos, const int *before, const int *after, int on) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state"), *changed = cJSON_CreateArray();
  const cJSON *v;
  int k = 0;
  cJSON_ArrayForEach(v, videos) {
    int se = (int)js_num(v, "season", -1), ep = (int)js_num(v, "episode", js_num(v, "number", 0));
    if (before[k] != after[k] && se >= 0 && ep > 0) {
      char key[48];
      snprintf(key, sizeof key, "episode:%d:%d", se, ep);
      if (!on) back_note(own_of(l, key));
      ownership_note(s, key, on, 1);
      cJSON *at = cJSON_CreateObject();
      cJSON_AddNumberToObject(at, "season", se);
      cJSON_AddNumberToObject(at, "episode", ep);
      if (!cJSON_AddItemToArray(changed, at))
        cJSON_Delete(at);
    }
    k++;
  }
  pending_set(l, !on && !series_begun(l)); /* (all of it taken back: planned again) */
  if (wetrakr_connected() && cJSON_GetArraySize(changed)) {
    cJSON *ids = history_wetrakr_ids("series", js_str(l, "_id", ""));
    if (!ids || !wetrakr_local_watch_episodes(ids, changed, on, on ? js_str(s, "lastWatched", NULL) : NULL))
      SB_DEBUG_LOG("[wetrakr-history] an episode's change was not queued (%s)\n", ids ? "outbox" : "no ids known");
    cJSON_Delete(ids);
  }
  cJSON_Delete(changed);
}
static void tell_arrived(const cJSON *was, cJSON *now);
static void tell_saved_arrived(const cJSON *was, cJSON *now);
static void tell_undone_arrived(const cJSON *was, cJSON *now);
static void on_sending(cJSON *copy) { /* what goes to the account */
  cJSON_DeleteItemFromObjectCaseSensitive(copy, TELL);
  pending_set(copy, 0);
  mark_set(copy, IMPORTED, 0);
  mark_set(copy, TAKEN_OUT, 0);
  mark_set(copy, UNDONE, 0);
}
static void on_pulled(const cJSON *was, cJSON *now) { /* a newer copy of a title from the account */
  tell_arrived(was, now);
  tell_saved_arrived(was, now);
  tell_undone_arrived(was, now);
  if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(was, PENDING)))
    pending_set(now, 1);
  int out = js_bool(now, "removed", 0);
  if (!out && js_bool(was, IMPORTED, 0))
    mark_set(now, IMPORTED, 1);
  if (out && js_bool(was, TAKEN_OUT, 0))
    mark_set(now, TAKEN_OUT, 1);
}
static const LibHooks HOOKS = { on_added,   on_removed, on_movie, on_episodes, wetrakr_progress_changed,
                                on_sending, on_pulled,  wetrakr_sync_request, wetrakr_connected, wetrakr_marks_arrived };
void wetrakr_lib_init(void) {
  if (wetrakr_configured())
    libHooks = &HOOKS;
}

/* ---- what WeTrakr confirms and what it knows ---- */
/* Clear explicit Planning outbox markers only after WeTrakr confirms the whole
 * submitted batch. Prepare datastore copies first, then mutate the local Library
 * in one operation. The writer thread saves it: a marker that comes back after a
 * power cut only sends a title WeTrakr already has. */
int lib_wetrakr_planning_pending_clear(const cJSON *entries) {
  if (!cJSON_IsArray(entries)) return 0;
  int n = cJSON_GetArraySize(entries);
  if (n <= 0 || n > 128) return n == 0;
  cJSON **items = calloc((size_t)n, sizeof *items);
  cJSON *changed = acct_is_nuvio() ? NULL : cJSON_CreateArray();
  if (!items || (!acct_is_nuvio() && !changed)) { free(items); cJSON_Delete(changed); return 0; }
  int ok = 1;
  for (int i = 0; i < n && ok; i++) {
    const cJSON *entry = cJSON_GetArrayItem(entries, i);
    const char *id = js_str(entry, "id", "");
    const char *type = js_str(entry, "type", "");
    cJSON *item = id[0] ? lib_get(id) : NULL;
    cJSON *marker = item ? cJSON_GetObjectItemCaseSensitive(item, PENDING) : NULL;
    if (!item || js_bool(item, "removed", 0) ||
        (strcmp(type, "movie") && strcmp(type, "series")) ||
        strcmp(js_str(item, "type", ""), type) || !cJSON_IsTrue(marker)) { ok = 0; break; }
    items[i] = item;
    if (changed) {
      cJSON *copy = cJSON_Duplicate(item, 1);
      cJSON *copy_marker = copy ? cJSON_GetObjectItemCaseSensitive(copy, PENDING) : NULL;
      if (!copy || !cJSON_IsBool(copy_marker)) { cJSON_Delete(copy); ok = 0; break; }
      cJSON_DeleteItemFromObjectCaseSensitive(copy, PENDING);
      if (!cJSON_AddItemToArray(changed, copy)) { cJSON_Delete(copy); ok = 0; break; }
    }
  }
  if (!ok) { free(items); cJSON_Delete(changed); return 0; }
  for (int i = 0; i < n; i++)
    cJSON_SetBoolValue(cJSON_GetObjectItemCaseSensitive(items[i], PENDING), 0);
  lib_state_changed();
  if (!store_set_node("lib", store_node("lib"))) {
    for (int i = 0; i < n; i++)
      cJSON_SetBoolValue(cJSON_GetObjectItemCaseSensitive(items[i], PENDING), 1);
    free(items); cJSON_Delete(changed); return 0;
  }
  if (acct_is_nuvio()) nv_push_soon();
  else lib_push(changed);
  free(items); cJSON_Delete(changed);
  return n;
}

typedef struct {
  cJSON *item;
  cJSON *state;
  cJSON *ownership_root;
  int *flags, *before, *codes;
  const cJSON *videos;
  int is_series, same;
  int place_done; /* what it stands at has been watched since: no longer half watched */
  double movie_count;
  char last_watched[WETRAKR_SYNC_STAMP_CAP];
  cJSON *dates; /* a Nuvio account: "episode:S:E" -> when WeTrakr has it watched (ms), where that is new here */
} HistoryApplyPrepared;

static WetrakrHistoryResolver *historyResolver;
static WetrakrHistoryResolver *historyResolverBuilding;
static const cJSON *historyResolverWalk;
static unsigned historyResolverVersion;
static unsigned historyResolverAccountGeneration;
static unsigned historyResolverBuildVersion;
static unsigned historyResolverBuildAccountGeneration;
static unsigned historyResolverFailureVersion;
static unsigned historyResolverFailureAccountGeneration;
static int historyResolverBuildFailed, historyResolverFailed; /* Failed: the Failure pair above is set (0, 0 is a real pair) */

static int history_resolver_build_start(void) {
  WetrakrHistoryResolver *next = wetrakr_history_resolver_new_empty(100000u);
  if (!next) return 0;
  wetrakr_history_resolver_free(historyResolverBuilding);
  historyResolverBuilding = next;
  historyResolverWalk = lib_all() ? lib_all()->child : NULL;
  historyResolverBuildVersion = lib_identity_version();
  historyResolverBuildAccountGeneration = sb_account_generation();
  historyResolverBuildFailed = 0;
  return 1;
}

/* Build the identity index incrementally: at most 32 Library records per frame.
 * If Library identity or account scope changes during construction, discard the
 * partial index and restart on a later tick. Metadata-cache churn is independent. */
void lib_history_resolver_tick(void) {
  if (!historyResolverBuilding) return;
  /* Metadata cache churn is not an identity change: id_alias_record persists
   * new IMDb aliases and moves lib_identity_version() when the resolver must rebuild. */
  if (historyResolverBuildVersion != lib_identity_version() ||
      historyResolverBuildAccountGeneration != sb_account_generation()) {
    if (!history_resolver_build_start()) historyResolverBuildFailed = 1;
    return;
  }
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  unsigned long long deadline = (unsigned long long)ts.tv_sec * 1000ULL +
                                (unsigned long long)ts.tv_nsec / 1000000ULL +
                                WETRAKR_TICK_BUDGET_MS;
  for (int budget = 0; budget < 32 && historyResolverWalk; budget++) {
    clock_gettime(CLOCK_MONOTONIC, &ts);
    unsigned long long now_ms = (unsigned long long)ts.tv_sec * 1000ULL +
                                (unsigned long long)ts.tv_nsec / 1000000ULL;
    if (now_ms >= deadline) return;
    const cJSON *item = historyResolverWalk;
    historyResolverWalk = historyResolverWalk->next;
    const char *type = js_str(item, "type", "");
    const char *id = item->string;
    if (!id || (strcmp(type, "movie") && strcmp(type, "series"))) continue;
    int hidden = js_bool(item, "removed", 0);
    if (!wetrakr_history_resolver_add_library_item(
          historyResolverBuilding, id, type, cJSON_GetObjectItemCaseSensitive(item, "ids"), hidden)) {
      historyResolverBuildFailed = 1;
      break;
    }
    const char *alias = id_alias_get(type, id);
    if (alias) {
      cJSON *value = cJSON_CreateString(alias);
      int added = value && wetrakr_history_resolver_add_alias(
          historyResolverBuilding, type, "imdb", value, id, hidden);
      cJSON_Delete(value);
      if (!added) { historyResolverBuildFailed = 1; break; }
    }
    const char *imdb = sb_is_imdb(id) ? NULL : meta_imdb_id(sb_meta_cached(type, id));
    if (imdb) {
      cJSON *value = cJSON_CreateString(imdb);
      int added = value && wetrakr_history_resolver_add_alias(
          historyResolverBuilding, type, "imdb", value, id, hidden);
      cJSON_Delete(value);
      if (!added) { historyResolverBuildFailed = 1; break; }
    }
  }
  if (historyResolverBuildFailed) {
    SB_DEBUG_LOG("[wetrakr-history] Library identity resolver could not be built, after %zu titles\n",
                 wetrakr_history_resolver_items(historyResolverBuilding));
    historyResolverFailed = 1;
    historyResolverFailureVersion = historyResolverBuildVersion;
    historyResolverFailureAccountGeneration = historyResolverBuildAccountGeneration;
    wetrakr_history_resolver_free(historyResolverBuilding);
    historyResolverBuilding = NULL;
    historyResolverWalk = NULL;
    return;
  }
  if (!historyResolverWalk) {
    WetrakrHistoryResolver *old = historyResolver;
    historyResolver = historyResolverBuilding;
    historyResolverBuilding = NULL;
    historyResolverVersion = historyResolverBuildVersion;
    historyResolverAccountGeneration = historyResolverBuildAccountGeneration;
    SB_DEBUG_LOG("[wetrakr-history] Library identity resolver ready items=%zu\n",
                 wetrakr_history_resolver_items(historyResolver));
    wetrakr_history_resolver_free(old);
  }
}

int lib_history_resolve_id(const char *remote_type, const cJSON *remote_ids,
                           char *origin_id, size_t origin_id_cap) {
  if (!remote_type || !remote_ids || !origin_id || !origin_id_cap) return WETRAKR_RESOLVE_INVALID;
  if (!historyResolver || historyResolverVersion != lib_identity_version() ||
      historyResolverAccountGeneration != sb_account_generation()) {
    if (!historyResolverBuilding && historyResolverFailed &&
        historyResolverFailureVersion == lib_identity_version() &&
        historyResolverFailureAccountGeneration == sb_account_generation())
      return WETRAKR_RESOLVE_INVALID;
    if (!historyResolverBuilding && !history_resolver_build_start()) return WETRAKR_RESOLVE_INVALID;
    return WETRAKR_RESOLVE_PENDING;
  }
  return wetrakr_history_resolver_resolve(historyResolver, remote_type, remote_ids,
                                          origin_id, origin_id_cap);
}

/* ---- titles that are not in My List ----
   Kept as the app keeps what was played without being saved (lib_new_item: removed + temp): in no list of saved titles,
   but with its marks and its place wherever the title is shown, and sent to the account like the others. */
static struct {
  int at, waiting, unsaved, filled, wanted, fast;
  unsigned walks; /* gone through to the end so many times */
  unsigned gen;
  time_t asked, next, saved;
  char type[16], id[128];
} names;
#define PUSH_MANY 64
#define PUSH_WAIT_S 30
static cJSON *pushIds; /* titles changed by the history, not yet sent: many change in a row, and go together */
static int pushDue, datesNew; /* (datesNew: dates came that the Next episodes row goes by) */
static unsigned pushGen;
static time_t pushSince;

void lib_history_push_flush(void) {
  cJSON *ids = pushIds;
  int due = pushDue && pushGen == sb_account_generation();
  pushIds = NULL;
  pushDue = 0;
  if (datesNew) { datesNew = 0; app_cw_stale(); }
  if (due && acct_is_nuvio()) nv_push_soon();
  else if (due) {
    cJSON *items = cJSON_CreateArray();
    const cJSON *id;
    cJSON_ArrayForEach(id, ids) {
      const cJSON *item = lib_get(id->string);
      if (item && items) cJSON_AddItemReferenceToArray(items, (cJSON *)item);
    }
    if (cJSON_GetArraySize(items)) lib_push(items);
    cJSON_Delete(items);
  }
  cJSON_Delete(ids);
}
/* (one that cannot be noted goes with the next sync: its time of change is newer than the account's) */
static void history_push_note(const char *id) {
  if (pushDue && pushGen != sb_account_generation()) lib_history_push_flush();
  if (!pushDue) { pushDue = 1; pushGen = sb_account_generation(); pushSince = time(NULL); }
  if (acct_is_nuvio()) return;
  if (!pushIds) pushIds = cJSON_CreateObject();
  if (pushIds && !cJSON_GetObjectItemCaseSensitive(pushIds, id)) cJSON_AddNullToObject(pushIds, id);
}
static void history_push_tick(time_t now) {
  if (pushDue && (now - pushSince >= PUSH_WAIT_S || now < pushSince || cJSON_GetArraySize(pushIds) >= PUSH_MANY))
    lib_history_push_flush();
}

int lib_history_title_details(const char *id, const cJSON *meta) {
  static const char *const k[] = { "name", "poster", "background", "logo" };
  cJSON *l = lib_get(id);
  int changed = 0;
  if (!l || !cJSON_IsObject(meta) || js_str(l, "name", "")[0]) return 0;
  for (int i = 0; i < 4; i++) {
    const char *v = js_str(meta, k[i], "");
    if (!v[0] || js_str(l, k[i], "")[0]) continue;
    cJSON *s = cJSON_CreateString(v);
    if (!s) continue;
    cJSON_DeleteItemFromObjectCaseSensitive(l, k[i]);
    if (cJSON_AddItemToObject(l, k[i], s)) changed = 1;
    else cJSON_Delete(s);
  }
  if (!changed) return 0;
  if (!acct_is_nuvio()) { /* (Nuvio has its own names: nothing to send) */
    char iso[40];
    now_iso(iso, sizeof iso);
    cJSON_DeleteItemFromObjectCaseSensitive(l, "_mtime");
    cJSON_AddStringToObject(l, "_mtime", iso);
    history_push_note(l->string);
  }
  return 1;
}

int lib_history_title_new(const char *type, const char *id, const cJSON *ids, const Item *details,
                          char *origin_id, size_t cap) {
  if (!type || (strcmp(type, "movie") && strcmp(type, "series")) || !id || !*id || !origin_id || !cap) return 0;
  Item it;
  if (details) it = *details;
  else memset(&it, 0, sizeof it);
  if (!sb_is_imdb(it.id)) snprintf(it.id, sizeof it.id, "%s", id);
  snprintf(it.type, sizeof it.type, "%s", type);
  if (strlen(it.id) >= cap) return 0;
  int current = historyResolver && historyResolverVersion == lib_identity_version() &&
                historyResolverAccountGeneration == sb_account_generation();
  cJSON *l = lib_get(it.id);
  if (l && strcmp(js_str(l, "type", ""), type)) return 0;
  int made = !l;
  if (made) {
    l = lib_new_item(&it);
    if (lib_get(it.id) != l) return 0;
    /* when it was watched comes with its history: never "now" */
    cJSON *state = cJSON_GetObjectItemCaseSensitive(l, "state");
    cJSON_DeleteItemFromObjectCaseSensitive(state, "lastWatched");
    cJSON_AddStringToObject(state, "lastWatched", "1970-01-01T00:00:00.000Z");
    if (!it.name[0]) names.wanted = 1;
  }
  /* the index at hand learns it: made again for each title, a long history would take as many walks of the library */
  if (current && wetrakr_history_resolver_add_library_item(historyResolver, it.id, type, ids,
                                                           js_bool(l, "removed", 0)))
    historyResolverVersion = lib_identity_version();
  snprintf(origin_id, cap, "%s", it.id);
  return made ? 1 : 2;
}

/* Names and pictures of the titles that came by their ids alone: one asked for at a time, in the background, in a walk
   of the library; one without an answer waits for the next walk */
#define NAMES_GAP_S 1
#define NAMES_WAIT_S 25
#define NAMES_WAIT_FAST_S 8 /* an import waits for them: one after another */
#define NAMES_SAVE_S 60
#define NAMES_AGAIN_S 21600
static void names_save(time_t now) {
  if (!names.unsaved) return;
  names.unsaved = 0;
  names.saved = now;
  store_touch_lazy(); /* (no lib_state_changed: the lists need not be made again for each name) */
}
void lib_history_names_tick(time_t now, int busy) {
  if (names.gen != sb_account_generation()) {
    memset(&names, 0, sizeof names);
    names.gen = sb_account_generation();
  }
  names.fast = lib_wetrakr_import_state(NULL) == WETRAKR_IMPORT_ADDING;
  history_push_tick(now);
  if (names.waiting) {
    const cJSON *meta = sb_meta_cached(names.type, names.id);
    if (!meta && now - names.asked < (names.fast ? NAMES_WAIT_FAST_S : NAMES_WAIT_S) && now >= names.asked) return;
    names.waiting = 0;
    names.next = now + (names.fast ? 0 : NAMES_GAP_S);
    if (meta && lib_history_title_details(names.id, meta)) names.unsaved = names.filled = 1;
    if (now - names.saved >= NAMES_SAVE_S) names_save(now);
    return;
  }
  if (busy) return;
  if (names.wanted) { names.wanted = 0; names.next = 0; }
  if (now < names.next) return;
  const cJSON *item;
  int i = 0;
  cJSON_ArrayForEach(item, lib_all()) {
    if (i++ < names.at) continue;
    const char *type = js_str(item, "type", "");
    if (js_str(item, "name", "")[0] || !item->string || strlen(item->string) >= sizeof names.id ||
        (strcmp(type, "movie") && strcmp(type, "series"))) continue;
    snprintf(names.type, sizeof names.type, "%s", type);
    snprintf(names.id, sizeof names.id, "%s", item->string);
    names.at = i;
    names.waiting = 1;
    names.asked = now;
    sb_meta_warm(names.type, names.id); /* (may answer at once: seen at the next tick) */
    return;
  }
  names.at = 0;
  names.walks++;
  names.next = now + NAMES_AGAIN_S;
  names_save(now);
  if (names.filled) { names.filled = 0; lib_state_changed(); }
}

/* season * 10000 + episode of each video, read once: a show's rows are looked for among all of its episodes */
static int *episode_codes(const cJSON *videos, int n) {
  int *codes = malloc((size_t)(n > 0 ? n : 1) * sizeof *codes), k = 0;
  const cJSON *v;
  if (!codes) return NULL;
  cJSON_ArrayForEach(v, videos) {
    const cJSON *sn = cJSON_GetObjectItemCaseSensitive(v, "season"), *en = cJSON_GetObjectItemCaseSensitive(v, "episode");
    int ok = cJSON_IsNumber(sn) && cJSON_IsNumber(en) && sn->valuedouble >= 0 && sn->valuedouble < 100000 &&
             en->valuedouble >= 0 && en->valuedouble < 10000;
    if (k < n) codes[k++] = ok ? (int)sn->valuedouble * 10000 + (int)en->valuedouble : -1;
  }
  return codes;
}
/* Two days are kept beside whose play an episode is, for its row at Nuvio and the Next episodes row: when WeTrakr has it watched ("at"), and
 * where WeTrakr does not know when, the day it first aired ("aired"). Those kept are carried over to the new record, so
 * that a date alone never makes the title a changed one; new ones wait in dates. */
static int history_date_note(cJSON **dates, cJSON *root, const cJSON *before, const char *key, const char *field,
                             double ms) {
  cJSON *entry = cJSON_GetObjectItemCaseSensitive(root, key), *d;
  double kept = js_num(cJSON_GetObjectItemCaseSensitive(before, key), field, 0);
  if (!entry) return 0;
  if (kept > 0 && !cJSON_GetObjectItemCaseSensitive(entry, field) && !cJSON_AddNumberToObject(entry, field, kept)) return 0;
  if (ms <= 0 || ms == kept) return 1;
  if (!*dates && !(*dates = cJSON_CreateObject())) return 0;
  d = cJSON_GetObjectItemCaseSensitive(*dates, key);
  if (!d && !(d = cJSON_AddObjectToObject(*dates, key))) return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(d, field);
  return cJSON_AddNumberToObject(d, field, ms) != NULL;
}
static int history_dates_note(cJSON **dates, cJSON *root, const cJSON *before, const char *key, const char *iso,
                              int watched, const cJSON *video) {
  int64_t ms = 0;
  time_t aired = 0;
  if (!watched || !iso[0] || !wetrakr_sync_iso8601_to_ms(iso, &ms) || ms <= 0) ms = 0;
  if (!watched || ms || !sb_video_release_at(video, &aired) || aired <= 0 || aired > time(NULL)) aired = 0;
  return history_date_note(dates, root, before, key, "at", (double)ms) &&
         history_date_note(dates, root, before, key, "aired", (double)aired * 1000);
}
static int history_dates_keep(cJSON *state, cJSON *dates) {
  cJSON *root = cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"), *d, *v;
  int n = 0;
  cJSON_ArrayForEach(d, dates) {
    cJSON *entry = cJSON_GetObjectItemCaseSensitive(root, d->string);
    if (!entry) continue;
    cJSON_ArrayForEach(v, d) {
      cJSON_DeleteItemFromObjectCaseSensitive(entry, v->string);
      n += cJSON_AddNumberToObject(entry, v->string, v->valuedouble) != NULL;
    }
  }
  cJSON_Delete(dates);
  return n;
}
static void undo_settle(cJSON *l, const cJSON *videos);
/* The place a title stands at is done with once WeTrakr has a play of that very video as late as the place, or later: it
 * was finished on the other account or in another app. The same date counts too: the title took it from that play, in a
 * build that left the place. A place later than the play is a second viewing and stays. */
static int history_place_done(const cJSON *state, const char *play) {
  int64_t at = 0, here = 0;
  if (js_num(state, "timeOffset", 0) <= 0 || !play[0] || !wetrakr_sync_iso8601_to_ms(play, &at) || at <= 0) return 0;
  if (!wetrakr_sync_iso8601_to_ms(js_str(state, "lastWatched", ""), &here)) here = 0;
  return at >= here;
}
/* the episode the title stands at: by its id, or by its numbers where the two accounts name the title differently */
static int history_place_at(const cJSON *state, const cJSON *video, int season, int episode) {
  const char *vid = js_str(state, "video_id", "");
  if (!vid[0]) return 0;
  if (!strcmp(vid, js_str(video, "id", ""))) return 1;
  char tail[32];
  size_t n = (size_t)snprintf(tail, sizeof tail, ":%d:%d", season, episode), len = strlen(vid);
  return len > n && !strcmp(vid + len - n, tail);
}
int lib_history_apply_batch(const cJSON *updates) {
  int n = cJSON_GetArraySize(updates);
  if (!cJSON_IsArray(updates) || n <= 0 || n > 128)
    return -1;
  HistoryApplyPrepared *prepared = calloc((size_t)n, sizeof *prepared);
  if (!prepared) return -1;

  for (int i = 0; i < n; i++) { /* (what an account took back is not put back before WeTrakr was told) */
    const cJSON *u = cJSON_GetArrayItem(updates, i);
    undo_settle(lib_get(js_str(u, "_id", "")), js_arr(u, "videos"));
  }
  /* Resolve and validate every target before mutating any Library record. */
  int ok = 1, series_items = 0;
  for (int i = 0; i < n && ok; i++) {
    const cJSON *u = cJSON_GetArrayItem(updates, i);
    if (!cJSON_IsObject(u)) { ok = 0; break; }
    const char *id = js_str(u, "_id", "");
    const char *type = js_str(u, "type", "");
    if (!id[0]) { ok = 0; break; }
    for (int j = 0; j < i; j++)
      if (!strcmp(id, js_str(cJSON_GetArrayItem(updates, j), "_id", ""))) { ok = 0; break; }
    if (!ok) break;
    cJSON *item = id[0] ? lib_get(id) : NULL;
    cJSON *state = item ? cJSON_GetObjectItemCaseSensitive(item, "state") : NULL;
    if (!item || !state || (strcmp(type, "movie") && strcmp(type, "series")) ||
        strcmp(js_str(item, "type", ""), type)) { ok = 0; break; }
    prepared[i].item = item;
    prepared[i].state = state;
    prepared[i].ownership_root = history_ownership_root(state);
    if (!prepared[i].ownership_root) { ok = 0; break; }
    if (cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership") &&
        !prepared[i].ownership_root->string) {
      prepared[i].ownership_root->string = strdup("wetrakrOwnership");
      if (!prepared[i].ownership_root->string) { ok = 0; break; }
    }
    prepared[i].is_series = !strcmp(type, "series");
    /* Reconcile remote tracking status (planning/dropped/watching/...) with local
     * labels on the ownership root that will replace wetrakrOwnership at commit. */
    {
      const char *row_status = js_str(u, "status", "");
      if (row_status[0])
        history_ownership_root_status(prepared[i].ownership_root, row_status);
    }
    const char *remote_last_watched = js_str(u, "lastWatched", "");
    const char *local_last_watched = js_str(state, "lastWatched", "");
    int local_has_activity = js_num(state, "timesWatched", 0) > 0 ||
                             js_num(state, "flaggedWatched", 0) > 0 ||
                             (js_num(state, "timeOffset", 0) > 0 &&
                              js_num(state, "duration", 0) > 0 &&
                              js_str(state, "video_id", "")[0]);
    if (!prepared[i].is_series) {
      const cJSON *count = cJSON_GetObjectItemCaseSensitive(u, "timesWatched");
      if (!cJSON_IsNumber(count) || count->valuedouble < 0 || count->valuedouble > 1000000 ||
          count->valuedouble != (double)(int)count->valuedouble) { ok = 0; break; }
      double local_count = js_num(state, "timesWatched", 0);
      if (local_count > 0) local_has_activity = 1;
      const cJSON *play_ids = cJSON_GetObjectItemCaseSensitive(u, "play_ids");
      const cJSON *unmapped = cJSON_GetObjectItemCaseSensitive(u, "unmappedPlays");
      if (local_count < 0 || local_count > 1000000 || local_count != (double)(int)local_count ||
          !cJSON_IsArray(play_ids) || !cJSON_IsNumber(unmapped) || unmapped->valuedouble < 0 ||
          unmapped->valuedouble > 1000000 || unmapped->valuedouble != (double)(int)unmapped->valuedouble) {
        ok = 0; break;
      }
      const cJSON *old_ownership = cJSON_GetObjectItemCaseSensitive(prepared[i].ownership_root, "movie");
      int merged_count = 0, ownership_known = 0;
      cJSON *back = back_entry(old_ownership, play_ids, (int)local_count, 0);
      cJSON *entry = wetrakr_history_ownership_movie_prepare(back ? back : old_ownership, (int)local_count,
          play_ids, (int)unmapped->valuedouble, &merged_count, &ownership_known);
      cJSON_Delete(back);
      if (!entry || !history_ownership_set(prepared[i].ownership_root, "movie", entry)) {
        ok = 0; break;
      }
      if (!history_gone_note(prepared[i].ownership_root, "movie", cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"),
                             local_count > 0, merged_count > 0, local_last_watched)) { ok = 0; break; }
      prepared[i].movie_count = merged_count;
      prepared[i].place_done = merged_count > 0 && cJSON_GetArraySize(play_ids) + (int)unmapped->valuedouble > 0 &&
                               history_place_done(state, remote_last_watched);
    } else {
      const cJSON *videos = cJSON_GetObjectItemCaseSensitive(u, "videos");
      const cJSON *episodes = cJSON_GetObjectItemCaseSensitive(u, "episodes");
      int vn = cJSON_GetArraySize(videos);
      /* ep_encode() and Origin's Stremio watched bitfield are bounded to
       * 1,024 ordered videos. Reject larger metadata sets rather than silently
       * applying a partial episode state. */
      if (++series_items > 1 || !cJSON_IsArray(videos) || !cJSON_IsArray(episodes) ||
          vn <= 0 || vn > 1024 || cJSON_GetArraySize(episodes) > 256) { ok = 0; break; }
      prepared[i].videos = videos;
      prepared[i].flags = calloc((size_t)vn, sizeof *prepared[i].flags);
      if (!prepared[i].flags) { ok = 0; break; }
      lib_ep_watched_map(item, videos, prepared[i].flags);
      for (int k = 0; k < vn; k++)
        if (prepared[i].flags[k]) { local_has_activity = 1; break; }
      prepared[i].before = malloc((size_t)vn * sizeof *prepared[i].before);
      if (!prepared[i].before) { ok = 0; break; }
      memcpy(prepared[i].before, prepared[i].flags, (size_t)vn * sizeof *prepared[i].before);
      prepared[i].codes = episode_codes(videos, vn);
      if (!prepared[i].codes) { ok = 0; break; }
      const cJSON *ep;
      cJSON_ArrayForEach(ep, episodes) {
        const cJSON *sn = cJSON_GetObjectItemCaseSensitive(ep, "season");
        const cJSON *en = cJSON_GetObjectItemCaseSensitive(ep, "episode");
        const cJSON *watched = cJSON_GetObjectItemCaseSensitive(ep, "watched");
        if (!cJSON_IsNumber(sn) || !cJSON_IsNumber(en) || !cJSON_IsBool(watched) ||
            sn->valuedouble < 0 || en->valuedouble <= 0 ||
            sn->valuedouble > 1000 || en->valuedouble > 1000 ||
            sn->valuedouble != (double)(int)sn->valuedouble ||
            en->valuedouble != (double)(int)en->valuedouble) { ok = 0; break; }
        const cJSON *play_ids = cJSON_GetObjectItemCaseSensitive(ep, "play_ids");
        const cJSON *unmapped = cJSON_GetObjectItemCaseSensitive(ep, "unmappedPlays");
        if (!cJSON_IsArray(play_ids) || !cJSON_IsNumber(unmapped) || unmapped->valuedouble < 0 ||
            unmapped->valuedouble > 1000000 || unmapped->valuedouble != (double)(int)unmapped->valuedouble) {
          ok = 0; break;
        }
        int code = (int)sn->valuedouble * 10000 + (int)en->valuedouble;
        for (int k = 0; k < vn; k++) {
          if (prepared[i].codes[k] == code) {
            char ownership_key[48];
            snprintf(ownership_key, sizeof ownership_key, "episode:%d:%d",
                     (int)sn->valuedouble, (int)en->valuedouble);
            const cJSON *old_ownership = cJSON_GetObjectItemCaseSensitive(
                prepared[i].ownership_root, ownership_key);
            int merged_watched = 0, ownership_known = 0;
            cJSON *back = back_entry(old_ownership, play_ids, prepared[i].flags[k], 1);
            cJSON *entry = wetrakr_history_ownership_episode_prepare(back ? back : old_ownership,
                prepared[i].flags[k], play_ids, (int)unmapped->valuedouble,
                &merged_watched, &ownership_known);
            cJSON_Delete(back);
            if (!entry || !history_ownership_set(prepared[i].ownership_root, ownership_key, entry)) {
              ok = 0; break;
            }
            if (!history_gone_note(prepared[i].ownership_root, ownership_key,
                    cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"), prepared[i].flags[k], merged_watched,
                    local_last_watched)) { ok = 0; break; }
            prepared[i].flags[k] = merged_watched;
            if (merged_watched && cJSON_IsTrue(watched) &&
                history_place_at(state, cJSON_GetArrayItem(videos, k), (int)sn->valuedouble, (int)en->valuedouble) &&
                history_place_done(state, js_str(ep, "lastWatched", "")))
              prepared[i].place_done = 1;
            if (!history_dates_note(&prepared[i].dates, prepared[i].ownership_root,
                    cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"), ownership_key,
                    js_str(ep, "lastWatched", ""), cJSON_IsTrue(watched), cJSON_GetArrayItem(videos, k))) { ok = 0; break; }
          }
        }
        /* An episode the addon does not list has no mark here: the others are not kept waiting for it. */
        if (!ok) break;
      }
    }
    const char *effective_local_last_watched =
        wetrakr_history_local_timestamp_is_real(local_last_watched,
            js_str(item, "_ctime", ""), local_has_activity) ? local_last_watched : "";
    if (wetrakr_history_merge_latest(effective_local_last_watched, remote_last_watched,
                                     prepared[i].last_watched,
                                     sizeof prepared[i].last_watched) < 0) { ok = 0; break; }
    /* The whole history is gone through again now and then: what the title has already is not written, nor sent */
    prepared[i].same = !prepared[i].place_done &&
        (!prepared[i].last_watched[0] || !strcmp(prepared[i].last_watched, local_last_watched)) &&
        cJSON_Compare(cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership"), prepared[i].ownership_root, 1) &&
        (prepared[i].is_series ? !memcmp(prepared[i].before, prepared[i].flags,
                                         (size_t)cJSON_GetArraySize(prepared[i].videos) * sizeof *prepared[i].flags)
                               : js_num(state, "timesWatched", -1) == prepared[i].movie_count);
    if (prepared[i].is_series && acct_is_nuvio() && !cJSON_GetObjectItemCaseSensitive(state, "nvEps"))
      prepared[i].same = 0; /* (Nuvio's own list of them is still to be made) */
  }
  if (!ok) {
    for (int i = 0; i < n; i++) {
      free(prepared[i].flags);
      free(prepared[i].before);
      free(prepared[i].codes);
      cJSON_Delete(prepared[i].ownership_root);
      cJSON_Delete(prepared[i].dates);
    }
    free(prepared); return LIB_HISTORY_REFUSED;
  }

  /* All targets are now known. The resume position is left alone, unless what it is in has been watched since. */
  int incomplete = 0, written = 0, dated = 0, places = 0;
  for (int i = 0; i < n; i++) {
    HistoryApplyPrepared *p = &prepared[i];
    if (p->same) {
      if (history_dates_keep(p->state, p->dates)) { /* (no change to the title: its _mtime stays) */
        lib_note_change(p->item);
        dated++;
      }
      free(p->flags);
      free(p->before);
      free(p->codes);
      cJSON_Delete(p->ownership_root);
      continue;
    }
    written++;
    cJSON *old_ownership = cJSON_GetObjectItemCaseSensitive(p->state, "wetrakrOwnership");
    if (old_ownership) {
      if (!p->ownership_root->string || !cJSON_ReplaceItemViaPointer(p->state, old_ownership, p->ownership_root)) {
        incomplete = 1;
        cJSON_Delete(p->ownership_root);
        p->ownership_root = NULL;
      } else p->ownership_root = NULL;
    } else if (cJSON_AddItemToObjectCS(p->state, "wetrakrOwnership", p->ownership_root)) {
      p->ownership_root = NULL;
    } else {
      incomplete = 1;
      cJSON_Delete(p->ownership_root);
      p->ownership_root = NULL;
    }
    if (!p->is_series) {
      if ((js_num(p->state, "timesWatched", 0) > 0) != (p->movie_count > 0))
        lib_note_mark(p->state, "film", p->movie_count > 0);
      cJSON_DeleteItemFromObjectCaseSensitive(p->state, "timesWatched");
      cJSON_AddNumberToObject(p->state, "timesWatched", p->movie_count);
      cJSON_DeleteItemFromObjectCaseSensitive(p->state, "watchedEpisodes");
    } else {
      ep_encode(p->state, p->videos, p->flags);
      if (acct_is_nuvio()) {
        cJSON *nv = cJSON_GetObjectItemCaseSensitive(p->state, "nvEps");
        if (!cJSON_IsArray(nv)) {
          cJSON_DeleteItemFromObjectCaseSensitive(p->state, "nvEps");
          nv = cJSON_AddArrayToObject(p->state, "nvEps");
        }
        /* The marks there, in the same numbers: one per episode, looked for among all of them */
        int vn = cJSON_GetArraySize(p->videos), *has = calloc((size_t)vn + 1, sizeof *has);
        for (cJSON *mark = nv ? nv->child : NULL, *next; has && mark; mark = next) {
          int s = -1, e = -1, code, on = -1;
          next = mark->next;
          if (!cJSON_IsString(mark) || sscanf(mark->valuestring, "%d:%d", &s, &e) != 2 || s < 0 || e < 0 ||
              s >= 100000 || e >= 10000) continue;
          code = s * 10000 + e;
          for (int k = 0; k < vn; k++)
            if (p->codes[k] == code) { has[k] = 1; if (on != 1) on = p->flags[k]; }
          if (on == 0 && s > 0) {
            lib_note_mark(p->state, mark->valuestring, 0);
            cJSON_Delete(cJSON_DetachItemViaPointer(nv, mark));
          }
        }
        for (int k = 0; has && k < vn; k++) {
          if (!p->flags[k] || has[k] || p->codes[k] < 10000) continue; /* (specials have no mark there) */
          char key[24];
          snprintf(key, sizeof key, "%d:%d", p->codes[k] / 10000, p->codes[k] % 10000);
          cJSON_AddItemToArray(nv, cJSON_CreateString(key));
          lib_note_mark(p->state, key, 1);
          for (int m = k + 1; m < vn; m++)
            if (p->codes[m] == p->codes[k]) has[m] = 1;
        }
        if (!has) incomplete = 1;
        free(has);
      }
    }
    if (p->last_watched[0]) {
      cJSON_DeleteItemFromObjectCaseSensitive(p->state, "lastWatched");
      cJSON_AddStringToObject(p->state, "lastWatched", p->last_watched);
    }
    if (p->place_done) {
      cJSON_DeleteItemFromObjectCaseSensitive(p->state, "timeOffset");
      cJSON_AddNumberToObject(p->state, "timeOffset", 0);
      if (acct_is_nuvio()) { /* (its place at Nuvio goes with the next sync: nuvio_merge.c) */
        cJSON_DeleteItemFromObjectCaseSensitive(p->state, "nvPlayed");
        cJSON_AddNumberToObject(p->state, "nvPlayed", lib_change_ms());
      }
      places++;
    }
    char iso[40]; now_iso(iso, sizeof iso);
    cJSON_DeleteItemFromObjectCaseSensitive(p->item, "_mtime");
    cJSON_AddStringToObject(p->item, "_mtime", iso);
    lib_note_change(p->item);
    history_push_note(p->item->string);
    free(p->flags);
    free(p->before);
    free(p->codes);
    cJSON_Delete(p->ownership_root);
    p->ownership_root = NULL;
    history_dates_keep(p->state, p->dates);
  }
  free(prepared);
  datesNew |= written || dated;
  if (!written) {
    if (dated) store_touch_lazy();
    return n;
  }
  if (places)
    fprintf(stderr, "[wetrakr-history] %d title(s) watched since at WeTrakr: no longer half watched here\n", places);
  lib_state_changed();
  /* On the disk within a minute (writing the whole state for each page would hold the main thread every time), and
   * before the history is acknowledged. A crash before that just means the same batch again. */
  store_touch_lazy();
  /* Not acknowledged when a title's record of whose plays they are was not kept:
   * the writes are idempotent, so the same batch is applied again. */
  return incomplete ? -1 : n;
}

typedef struct {
  cJSON *item;
  cJSON *old_state;
  cJSON *old_state_backup;
  cJSON *new_state;
  cJSON *old_mtime;
  cJSON *old_mtime_backup;
  cJSON *new_mtime;
  cJSON *push_copy;
} HistoryProgressPrepared;

int lib_history_apply_progress_batch(const cJSON *updates) {
  if (!cJSON_IsArray(updates)) return -1;
  int n = cJSON_GetArraySize(updates);
  if (n <= 0) return 0;
  if (n > 16) return -1;
  HistoryProgressPrepared *prepared = calloc((size_t)n, sizeof *prepared);
  int nuvio = acct_is_nuvio();
  cJSON *changed = nuvio ? NULL : cJSON_CreateArray();
  if (!prepared || (!nuvio && !changed)) { free(prepared); cJSON_Delete(changed); return -1; }
  cJSON *library = lib_all();
  int count = 0, ok = 1, series_items = 0;
  for (int i = 0; i < n && ok; i++) {
    const cJSON *u = cJSON_GetArrayItem(updates, i);
    const char *id = js_str(u, "_id", ""), *type = js_str(u, "type", "");
    const char *video_id = js_str(u, "video_id", ""), *last = js_str(u, "lastWatched", "");
    double pos = js_num(u, "position_ms", -1), dur = js_num(u, "duration_ms", -1);
    if (!cJSON_IsObject(u) || !id[0] || !video_id[0] || strlen(video_id) >= WETRAKR_PROGRESS_VIDEO_CAP ||
        (strcmp(type, "movie") && strcmp(type, "series")) || !wetrakr_sync_valid_iso8601(last) ||
        !isfinite(pos) || !isfinite(dur) ||
        dur < 60000.0 || dur > 86400000.0 || pos <= 0.0 || pos >= dur * 0.96) { ok = 0; break; }
    for (int j = 0; j < i; j++)
      if (!strcmp(id, js_str(cJSON_GetArrayItem(updates, j), "_id", ""))) { ok = 0; break; }
    if (!ok) break;
    int is_series = !strcmp(type, "series");
    cJSON *item = cJSON_GetObjectItemCaseSensitive(library, id);
    cJSON *state = cJSON_GetObjectItemCaseSensitive(item, "state");
    if (!item || strcmp(js_str(item, "type", ""), type) || !state) { ok = 0; break; }
    const char *local_last = js_str(state, "lastWatched", "");
    int local_has_activity = js_num(state, "timesWatched", 0) > 0 ||
                             js_num(state, "flaggedWatched", 0) > 0 ||
                             (js_num(state, "timeOffset", 0) > 0 &&
                              js_num(state, "duration", 0) > 0 &&
                              js_str(state, "video_id", "")[0]);
    if (!wetrakr_history_local_timestamp_is_real(local_last, js_str(item, "_ctime", ""),
                                                  local_has_activity))
      local_last = "";
    int newer = wetrakr_progress_remote_is_newer(last, local_last);
    if (newer < 0) { ok = 0; break; }
    if (!newer) {
      /* the very place WeTrakr has, taken over by a build that did not send it on to Nuvio */
      if (nuvio && local_last[0] && !strcmp(last, local_last) && js_num(state, "timeOffset", 0) > 0 &&
          !cJSON_GetObjectItemCaseSensitive(state, "nvPlayed") &&
          cJSON_AddNumberToObject(state, "nvPlayed", lib_change_ms())) {
        lib_note_change(item);
        store_touch_lazy();
        nv_push_soon();
      }
      continue;
    }
    if (js_bool(item, "removed", 0) && !js_bool(item, "temp", 0)) {
      /* the viewer took it out of the library: back in Continue Watching only when played since, as here */
      if (wetrakr_progress_remote_is_newer(last, js_str(item, "_mtime", "")) != 1) continue;
      cJSON_DeleteItemFromObjectCaseSensitive(item, "temp");
      if (!cJSON_AddBoolToObject(item, "temp", 1)) { ok = 0; break; }
    }
    if (is_series && ++series_items > 1) { ok = 0; break; }
    HistoryProgressPrepared *p = &prepared[count];
    p->item = item;
    p->old_state = state;
    p->old_state_backup = cJSON_Duplicate(state, 1);
    p->new_state = cJSON_Duplicate(state, 1);
    p->old_mtime = cJSON_GetObjectItemCaseSensitive(item, "_mtime");
    p->old_mtime_backup = p->old_mtime ? cJSON_Duplicate(p->old_mtime, 1) : NULL;
    p->new_mtime = p->old_mtime ? cJSON_CreateString("") : NULL;
    if (p->new_mtime) p->new_mtime->string = strdup("_mtime");
    if (!p->old_state_backup || !p->new_state || !p->old_mtime || !p->old_mtime_backup ||
        !p->new_mtime || !p->new_mtime->string) { ok = 0; break; }
    cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "timeOffset");
    cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "duration");
    cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "video_id");
    cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "lastWatched");
    if (!cJSON_AddNumberToObject(p->new_state, "timeOffset", pos) ||
        !cJSON_AddNumberToObject(p->new_state, "duration", dur) ||
        !cJSON_AddStringToObject(p->new_state, "video_id", video_id) ||
        !cJSON_AddStringToObject(p->new_state, "lastWatched", last)) { ok = 0; break; }
    if (nuvio) { /* it goes to Nuvio with the next sync, however old it is (nuvio_merge.c) */
      cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "nvPlaceAt"); /* (an older version's name for it) */
      cJSON_DeleteItemFromObjectCaseSensitive(p->new_state, "nvPlayed");
      if (!cJSON_AddNumberToObject(p->new_state, "nvPlayed", lib_change_ms())) { ok = 0; break; }
    }
    char iso[40]; now_iso(iso, sizeof iso);
    if (!cJSON_SetValuestring(p->new_mtime, iso)) { ok = 0; break; }
    if (!nuvio) {
      p->push_copy = cJSON_Duplicate(item, 1);
      cJSON *copy_state = p->push_copy ? cJSON_Duplicate(p->new_state, 1) : NULL;
      cJSON *copy_mtime = p->push_copy ? cJSON_Duplicate(p->new_mtime, 1) : NULL;
      cJSON *old_copy_state = p->push_copy ? cJSON_GetObjectItemCaseSensitive(p->push_copy, "state") : NULL;
      cJSON *old_copy_mtime = p->push_copy ? cJSON_GetObjectItemCaseSensitive(p->push_copy, "_mtime") : NULL;
      int copy_ok = p->push_copy && copy_state && copy_mtime && old_copy_state && old_copy_mtime;
      if (copy_ok) {
        copy_ok = cJSON_ReplaceItemViaPointer(p->push_copy, old_copy_state, copy_state);
        if (copy_ok) copy_state = NULL; /* replacement already deletes old_copy_state */
      }
      if (copy_ok) {
        copy_ok = cJSON_ReplaceItemViaPointer(p->push_copy, old_copy_mtime, copy_mtime);
        if (copy_ok) copy_mtime = NULL; /* replacement already deletes old_copy_mtime */
      }
      if (copy_ok) {
        copy_ok = cJSON_AddItemToArray(changed, p->push_copy);
        if (copy_ok) p->push_copy = NULL; /* now owned by changed */
      }
      cJSON_Delete(copy_state); cJSON_Delete(copy_mtime); cJSON_Delete(p->push_copy);
      p->push_copy = NULL;
      if (!copy_ok) { ok = 0; break; }
    }
    count++;
  }
  if (!ok) {
    for (int i = 0; i < n; i++) {
      cJSON_Delete(prepared[i].old_state_backup);
      cJSON_Delete(prepared[i].old_mtime_backup);
      cJSON_Delete(prepared[i].new_state);
      cJSON_Delete(prepared[i].new_mtime);
      cJSON_Delete(prepared[i].push_copy);
    }
    free(prepared); cJSON_Delete(changed); return -1;
  }
  if (!count) { free(prepared); cJSON_Delete(changed); return 0; }
  /* All allocations and provider push copies are complete. These pointer swaps
   * cannot allocate, so the batch cannot stop halfway due to memory pressure. */
  for (int i = 0; i < count; i++) {
    HistoryProgressPrepared *p = &prepared[i];
    if (!cJSON_ReplaceItemViaPointer(p->item, p->old_state, p->new_state)) { ok = 0; break; }
    p->new_state = NULL;
    if (!cJSON_ReplaceItemViaPointer(p->item, p->old_mtime, p->new_mtime)) { ok = 0; break; }
    p->new_mtime = NULL;
  }
  if (!ok) {
    /* Pointer replacement is allocation-free, but keep the rollback path for
     * defensive completeness if a future cJSON implementation can fail here. */
    for (int i = count - 1; i >= 0; i--) {
      HistoryProgressPrepared *p = &prepared[i];
      cJSON *current_state = cJSON_GetObjectItemCaseSensitive(p->item, "state");
      if (current_state && p->old_state_backup &&
          cJSON_ReplaceItemViaPointer(p->item, current_state, p->old_state_backup))
        p->old_state_backup = NULL;
      cJSON *current_mtime = cJSON_GetObjectItemCaseSensitive(p->item, "_mtime");
      if (current_mtime && p->old_mtime_backup &&
          cJSON_ReplaceItemViaPointer(p->item, current_mtime, p->old_mtime_backup))
        p->old_mtime_backup = NULL;
    }
    for (int i = 0; i < count; i++) {
      cJSON_Delete(prepared[i].old_state_backup);
      cJSON_Delete(prepared[i].old_mtime_backup);
      cJSON_Delete(prepared[i].new_state);
      cJSON_Delete(prepared[i].new_mtime);
    }
    free(prepared); cJSON_Delete(changed); return -1;
  }
  for (int i = 0; i < count; i++) lib_note_change(prepared[i].item);
  lib_state_changed();
  /* Mark dirty without blocking on eMMC: store_pump() writes asynchronously
   * after a short delay, on its writer thread. On failure, roll back the in-memory state so the remote row
   * remains newer and is eligible for retry. */
  if (!store_set_node("lib", store_node("lib"))) {
    for (int i = count - 1; i >= 0; i--) {
      HistoryProgressPrepared *p = &prepared[i];
      cJSON *current_state = cJSON_GetObjectItemCaseSensitive(p->item, "state");
      if (current_state && p->old_state_backup &&
          cJSON_ReplaceItemViaPointer(p->item, current_state, p->old_state_backup))
        p->old_state_backup = NULL;
      cJSON *current_mtime = cJSON_GetObjectItemCaseSensitive(p->item, "_mtime");
      if (current_mtime && p->old_mtime_backup &&
          cJSON_ReplaceItemViaPointer(p->item, current_mtime, p->old_mtime_backup))
        p->old_mtime_backup = NULL;
    }
    lib_state_changed();
    (void)store_set_node("lib", store_node("lib"));
    for (int i = 0; i < count; i++) {
      cJSON_Delete(prepared[i].old_state_backup);
      cJSON_Delete(prepared[i].old_mtime_backup);
    }
    free(prepared); cJSON_Delete(changed);
    return -1;
  }
  for (int i = 0; i < count; i++) {
    cJSON_Delete(prepared[i].old_state_backup);
    cJSON_Delete(prepared[i].old_mtime_backup);
  }
  free(prepared);
  if (nuvio) nv_push_soon();
  else lib_push(changed);
  cJSON_Delete(changed);
  return count;
}

int lib_history_set_tracking_status(const char *origin_id, const char *status) {
  if (!origin_id || !*origin_id) return 0;
  cJSON *lit = lib_get(origin_id);
  if (!lit) return 0;
  cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  if (!s) return 0;
  const char *was = history_ownership_get_tracking_status(s);
  if (!strcmp(was ? was : "", status ? status : "")) return 1; /* (nothing to save or send) */
  history_ownership_set_tracking_status(s, status);
  lib_note_change(lit); /* (or a sync under way would put back the copy it took) */
  lib_state_changed();
  if (!store_set_node("lib", store_node("lib"))) { /* (the writer thread saves it) */
    lib_state_changed();
    (void)store_set_node("lib", store_node("lib"));
    return 0;
  }
  if (acct_is_nuvio()) nv_push_soon();
  return 1;
}

const char *lib_history_get_tracking_status(const char *origin_id) {
  if (!origin_id || !*origin_id) return NULL;
  cJSON *lit = lib_get(origin_id);
  if (!lit) return NULL;
  cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  if (!s) return NULL;
  return history_ownership_get_tracking_status(s);
}



/* the time of a change made here: now, but after the title's last one. The account keeps the newest, so one dated ahead
   of this clock would come back as it was (stremio.c, next_mtime; Nuvio's sync goes by lib_note_saved's) */
static void changed_now(cJSON *l, int saved) { /* saved: put in My List, or taken out of it */
  char now[WETRAKR_SYNC_STAMP_CAP];
  const cJSON *had = cJSON_GetObjectItemCaseSensitive(l, "_mtime");
  int64_t was = cJSON_IsNumber(had) ? (int64_t)had->valuedouble : 0;
  time_t t = time(NULL);
  if (cJSON_IsString(had) && !wetrakr_sync_iso8601_to_ms(had->valuestring, &was)) was = 0;
  if (!acct_is_nuvio() && was / 1000 >= t && was / 1000 < 32503680000ll /* the year 3000 */) t = (time_t)(was / 1000) + 1;
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(now, sizeof now, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
  cJSON_DeleteItemFromObjectCaseSensitive(l, "_mtime");
  cJSON_AddStringToObject(l, "_mtime", now);
  lib_note_saved(l, saved);
}

/* ---- Import from WeTrakr ----
   The titles are here already, kept for their history (above): importing one makes it a saved title. What is left of an
   import is seen on the titles themselves, so a restart only has to know that one was going on: the store's
   "wetrakrImport", by account and profile: { mode, done, kept } */
#define IMPORT_NODE "wetrakrImport"
#define IMPORT_NUVIO_MAX 5800 /* past 6,000 titles Nuvio's list cannot be read whole, and is not kept in step any more */
#define IMPORT_TELL_S 5       /* My List is made again at most so often while titles come in */
#define IMPORT_STEP 24        /* titles looked at in a frame while the remote is in use */
#define IMPORT_STEP_IDLE 96
#define IDS_CAP 32768u
typedef struct {
  unsigned long long *id; /* hashes of the ids My List has, and of the other ones they go by; 0: free */
  unsigned n;
} IdSet;
typedef struct {
  IdSet saved, dropped;
  int phase, at, savedCount, added, unnamed; /* added, unnamed: in this walk */
} ImportWalk;
static struct {
  char scope[320];
  unsigned gen, namesFrom;
  int mode, done, kept, untold, namesAsked;
  int automatic; /* started by a sync, not by the viewer: neither shown nor kept, the next sync begins another */
  time_t told, next;
  ImportWalk w;
} imp;

static unsigned long long id_hash(const char *type, const char *id) {
  unsigned long long h = 1469598103934665603ull ^ (unsigned char)type[0];
  for (h *= 1099511628211ull; *id; id++) h = (h ^ (unsigned char)*id) * 1099511628211ull;
  return h ? h : 1;
}
static int hash_has(const IdSet *s, unsigned long long h) {
  if (!s->id || !h) return 0;
  for (unsigned i = (unsigned)h & (IDS_CAP - 1); s->id[i]; i = (i + 1) & (IDS_CAP - 1))
    if (s->id[i] == h) return 1;
  return 0;
}
static int ids_has(const IdSet *s, const char *type, const char *id) {
  return id && *id && hash_has(s, id_hash(type, id));
}
static void hash_put(IdSet *s, unsigned long long h) {
  if (!s->id || !h || s->n >= IDS_CAP / 2 || hash_has(s, h)) return;
  unsigned i = (unsigned)h & (IDS_CAP - 1);
  while (s->id[i]) i = (i + 1) & (IDS_CAP - 1);
  s->id[i] = h;
  s->n++;
}
static void ids_put(IdSet *s, const char *type, const char *id) {
  if (id && *id) hash_put(s, id_hash(type, id));
}
static int row_ids(const cJSON *row, char out[3][40]) { /* the ids a title of WeTrakr's may have here */
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(row, "ids");
  const char *imdb = js_str(ids, "imdb", "");
  double tmdb = js_num(ids, "tmdb", 0), tvdb = js_num(ids, "tvdb", 0);
  int n = 0;
  if (*imdb && strlen(imdb) < 40) snprintf(out[n++], 40, "%s", imdb);
  if (tmdb > 0) snprintf(out[n++], 40, "tmdb:%.0f", tmdb);
  if (tvdb > 0) snprintf(out[n++], 40, "tvdb:%.0f", tvdb);
  return n;
}
static void walk_end(ImportWalk *w) {
  free(w->saved.id);
  free(w->dropped.id);
  memset(w, 0, sizeof *w);
}
static int walk_begin(ImportWalk *w) {
  const cJSON *list = wetrakr_tracking_list(), *e;
  walk_end(w);
  if (!list) return 0;
  w->saved.id = calloc(IDS_CAP, sizeof *w->saved.id);
  w->dropped.id = calloc(IDS_CAP, sizeof *w->dropped.id);
  if (!w->saved.id || !w->dropped.id) { walk_end(w); return 0; }
  cJSON_ArrayForEach(e, list) {
    if (strcmp(js_str(e, "status", ""), "dropped")) continue;
    const char *type = !strcmp(js_str(e, "type", ""), "movie") ? "movie" : "series";
    char id[3][40];
    int n = row_ids(e, id);
    for (int i = 0; i < n; i++) ids_put(&w->dropped, type, id[i]);
  }
  return 1;
}
static int plays_at_wetrakr(const cJSON *state) {
  const cJSON *e;
  cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(state, "wetrakrOwnership")) {
    if (!cJSON_IsObject(e) || js_bool(e, "suppress_remote", 0)) continue; /* (unwatched here since) */
    if (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(e, "play_ids")) > 0 || js_num(e, "unmapped", 0) > 0) return 1;
  }
  return 0;
}
static int import_wants(const cJSON *l, const char *type) {
  if (!js_bool(l, "removed", 0) || !js_bool(l, "temp", 0) || js_bool(l, TAKEN_OUT, 0) ||
      (strcmp(type, "movie") && strcmp(type, "series"))) return 0;
  const cJSON *state = cJSON_GetObjectItemCaseSensitive(l, "state");
  return plays_at_wetrakr(state) || (js_num(state, "timeOffset", 0) > 0 && !lib_cw_dismissed(l));
}
/* Some titles further. 1: at the end. save: made part of My List, else only counted */
static int walk_step(ImportWalk *w, int most, int save) {
  const cJSON *lib = lib_all();
  cJSON *l = lib ? lib->child : NULL;
  for (int i = 0; l && i < w->at; i++) l = l->next;
  for (; l && most > 0; l = l->next, w->at++, most--) {
    const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
    if (!*id) continue;
    if (!w->phase) {
      if (js_bool(l, "removed", 1)) continue;
      w->savedCount++;
      ids_put(&w->saved, type, id);
      ids_put(&w->saved, type, id_alias_get(type, id));
      continue;
    }
    if (!import_wants(l, type)) continue;
    const char *other = id_alias_get(type, id);
    if (ids_has(&w->saved, type, id) || ids_has(&w->saved, type, other) || ids_has(&w->dropped, type, id) ||
        ids_has(&w->dropped, type, other)) continue;
    int named = js_str(l, "name", "")[0] != 0;
    if (save && !named) { w->unnamed++; continue; }
    if (save && acct_is_nuvio() && w->savedCount >= IMPORT_NUVIO_MAX) return -1;
    ids_put(&w->saved, type, id);
    ids_put(&w->saved, type, other);
    w->savedCount++;
    w->added++;
    if (!save) continue;
    /* "Recently added" goes by when it was watched: hundreds at once would stand before what was saved by hand */
    int64_t ms = 0;
    char at[WETRAKR_SYNC_STAMP_CAP];
    snprintf(at, sizeof at, "%s", js_str(cJSON_GetObjectItemCaseSensitive(l, "state"), "lastWatched", ""));
    if (!wetrakr_sync_iso8601_to_ms(at, &ms) || ms < 31536000000ll) snprintf(at, sizeof at, "2000-01-01T00:00:00.000Z");
    cJSON_DeleteItemFromObjectCaseSensitive(l, "_ctime");
    cJSON_AddStringToObject(l, "_ctime", at);
    changed_now(l, 1);
    mark_set(l, "removed", 0);
    cJSON_AddBoolToObject(l, "removed", 0);
    mark_set(l, "temp", 0);
    cJSON_AddBoolToObject(l, "temp", 0);
    mark_set(l, UNDONE, 0);
    mark_set(l, IMPORTED, 1);
    history_push_note(id);
  }
  if (l) return 0;
  w->at = 0;
  return ++w->phase > 1;
}
static int undo_step(ImportWalk *w, int most) {
  const cJSON *lib = lib_all();
  cJSON *l = lib ? lib->child : NULL;
  for (int i = 0; l && i < w->at; i++) l = l->next;
  for (; l && most > 0; l = l->next, w->at++, most--) {
    if (!js_bool(l, IMPORTED, 0)) continue;
    mark_set(l, IMPORTED, 0);
    if (js_bool(l, "removed", 0)) continue;
    changed_now(l, 0);
    mark_set(l, "removed", 1);
    mark_set(l, "temp", 1);
    mark_set(l, UNDONE, 1);
    w->added++;
    history_push_note(js_str(l, "_id", ""));
  }
  return !l;
}
static void import_load(void) { /* this account's and profile's */
  char scope[sizeof imp.scope] = "";
  if (imp.gen == sb_account_generation() && imp.scope[0]) return;
  if (!wetrakr_origin_scope(scope, sizeof scope)) scope[0] = 0;
  walk_end(&imp.w);
  memset(&imp, 0, sizeof imp);
  imp.gen = sb_account_generation();
  snprintf(imp.scope, sizeof imp.scope, "%s", scope);
  const cJSON *kept = scope[0] ? cJSON_GetObjectItemCaseSensitive(store_node(IMPORT_NODE), scope) : NULL;
  imp.mode = (int)js_num(kept, "mode", 0);
  imp.done = (int)js_num(kept, "done", 0);
  imp.kept = (int)js_num(kept, "kept", 0);
}
static void import_keep(void) {
  cJSON *all = store_branch(IMPORT_NODE, 0), *mine = cJSON_CreateObject();
  if (!all || !mine || !imp.scope[0]) { cJSON_Delete(mine); return; }
  cJSON_AddNumberToObject(mine, "mode", imp.automatic ? WETRAKR_IMPORT_NONE : imp.mode);
  cJSON_AddNumberToObject(mine, "done", imp.done);
  cJSON_AddNumberToObject(mine, "kept", imp.kept);
  cJSON_DeleteItemFromObjectCaseSensitive(all, imp.scope);
  if (!cJSON_AddItemToObject(all, imp.scope, mine)) cJSON_Delete(mine);
  store_touch_lazy();
}
static void import_tell(time_t now) {
  if (!imp.untold) return;
  imp.untold = 0;
  imp.told = now;
  import_keep();
  lib_commit_lazy();
}

int lib_wetrakr_import_count(void) {
  ImportWalk w = { 0 };
  if (!walk_begin(&w)) return -1;
  while (!walk_step(&w, 1 << 30, 0)) {}
  int n = w.added;
  walk_end(&w);
  return n;
}
int lib_wetrakr_imported(void) {
  import_load();
  return imp.kept;
}
int lib_wetrakr_import_state(int *done) {
  import_load();
  if (done) *done = imp.done;
  return imp.automatic ? WETRAKR_IMPORT_NONE : imp.mode;
}
void lib_wetrakr_import_start(int mode) {
  import_load();
  if (!imp.scope[0]) return;
  import_tell(time(NULL));
  walk_end(&imp.w);
  imp.mode = mode;
  imp.automatic = 0;
  if (mode) imp.done = 0;
  else lib_history_push_flush();
  imp.namesAsked = 0;
  imp.next = 0;
  import_keep();
}
void lib_wetrakr_import_auto(void) {
  import_load();
  if (!imp.scope[0] || imp.mode) return;
  walk_end(&imp.w);
  imp.mode = WETRAKR_IMPORT_ADDING;
  imp.automatic = 1;
  imp.done = 0;
  imp.namesAsked = 1; /* (names still missing are looked up in their own time: a later sync takes those titles in) */
  imp.namesFrom = names.walks - 1;
  imp.next = 0;
}
int lib_wetrakr_import_automatic(void) {
  import_load();
  return imp.mode && imp.automatic;
}
int lib_wetrakr_import_tick(time_t now, int busy, int *done, int *unnamed, int *full) {
  import_load();
  *done = *unnamed = *full = 0;
  if (!imp.mode || busy || now < imp.next) return 0;
  int end, before = imp.w.added, most = app_idle() < 3 ? IMPORT_STEP : IMPORT_STEP_IDLE;
  if (imp.mode == WETRAKR_IMPORT_UNDOING) {
    end = undo_step(&imp.w, most);
    imp.kept -= imp.w.added - before;
  } else {
    if (!imp.w.saved.id && !walk_begin(&imp.w)) { imp.next = now + 2; return 0; }
    before = imp.w.added;
    end = walk_step(&imp.w, most, 1);
    imp.kept += imp.w.added - before;
  }
  imp.done += imp.w.added - before;
  imp.untold |= imp.w.added != before;
  if (now - imp.told >= IMPORT_TELL_S || now < imp.told || end) import_tell(now);
  if (!end) return 0;
  if (imp.mode == WETRAKR_IMPORT_ADDING && end > 0) {
    int left = imp.w.unnamed, added = imp.w.added;
    walk_end(&imp.w);
    /* Those without a name wait for it: the library is gone through once for the names, and what has none then is
       left as it was, for another time */
    if (left && !imp.namesAsked) {
      imp.namesAsked = 1;
      names.at = 0;
      names.next = 0;
      imp.namesFrom = names.walks;
      imp.next = now + 2;
      return 0;
    }
    if (added || (left && names.walks == imp.namesFrom)) {
      imp.next = now + 2;
      return 0;
    }
    *unnamed = left;
  }
  walk_end(&imp.w);
  *done = imp.done;
  *full = end < 0;
  if (imp.kept < 0 || imp.mode == WETRAKR_IMPORT_UNDOING) imp.kept = 0;
  int nothing = imp.automatic && !imp.done; /* (as after most syncs: nothing to write or to send) */
  imp.mode = WETRAKR_IMPORT_NONE;
  imp.automatic = 0;
  if (nothing) return 1;
  import_keep();
  lib_history_push_flush();
  return 1;
}

/* ---- the debug log: where the lists of two accounts differ ----
   What an account has is noted after its sync, in memory. After the sync of another one the two are held against each
   other, and each title only one of them has saved, or has played, is named with what the other knows of it */
#define LISTS_NAMED 40
enum { FILM_NEW, FILM_OFF, FILM_BEGUN, FILM_WATCHED }; /* as My List counts them; FILM_OFF: begun, and taken off
                                                          Continue Watching, which is Not watched there */
static const char *const FILM_IS[] = { "not watched", "not watched (taken off Continue Watching)", "in progress",
                                       "watched" };
typedef struct {
  unsigned long long id, other; /* id_hash; other: of its IMDb id, when it goes by another here (0: none) */
  unsigned char movie, saved, seen;
  unsigned char film; /* a film: FILM_... */
  const char *why; /* not saved: why */
  int at, length;  /* its place, seconds */
  char ids[40], video[40], name[60];
} ListTitle;
typedef struct {
  char scope[320];
  ListTitle *t;
  int n, movies, shows;
} List;
static List listLast, listOther;
static unsigned long long listsTold;
static const char *list_who(const List *l) { return !strncmp(l->scope, "nuvio", 5) ? "Nuvio" : "Stremio"; }
static int list_read(List *out, const char *scope) {
  const cJSON *lib = lib_all(), *l;
  int cap = cJSON_GetArraySize(lib);
  memset(out, 0, sizeof *out);
  if (cap <= 0 || !(out->t = calloc((size_t)cap, sizeof *out->t))) return 0;
  snprintf(out->scope, sizeof out->scope, "%s", scope);
  cJSON_ArrayForEach(l, lib) {
    const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
    if (!*id || (strcmp(type, "movie") && strcmp(type, "series"))) continue;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
    const char *other = id_alias_get(type, id);
    ListTitle *t = &out->t[out->n++];
    t->id = id_hash(type, id);
    t->other = other && *other ? id_hash(type, other) : 0;
    t->movie = !strcmp(type, "movie");
    t->saved = !js_bool(l, "removed", 0);
    t->seen = lib_seen(l) != 0;
    double to = js_num(s, "timeOffset", 0), len = js_num(s, "duration", 0);
    if (t->movie)
      t->film = lib_movie_watched(l)                 ? FILM_WATCHED
                : to <= 0 || (len > 0 && to > len * 0.96) ? FILM_NEW
                : lib_cw_dismissed(l)                ? FILM_OFF
                                                     : FILM_BEGUN;
    t->at = (int)(js_num(s, "timeOffset", 0) / 1000);
    t->length = (int)(js_num(s, "duration", 0) / 1000);
    t->why = js_bool(l, TAKEN_OUT, 0)    ? "taken out by hand"
             : !js_bool(l, "temp", 0)    ? "removed from the account's list"
             : !js_str(l, "name", "")[0] ? "its name is not known yet"
             : import_wants(l, type)     ? "played, for an import to take in unless it was dropped"
                                         : "opened, not played at WeTrakr";
    snprintf(t->ids, sizeof t->ids, "%s", id);
    snprintf(t->video, sizeof t->video, "%s", js_str(s, "video_id", ""));
    snprintf(t->name, sizeof t->name, "%s", js_str(l, "name", ""));
    if (t->saved && t->movie) out->movies++;
    else if (t->saved) out->shows++;
  }
  return 1;
}
static void list_index(const List *l, IdSet *saved) {
  for (int i = 0; i < l->n; i++)
    for (int k = 0; k < 2 && l->t[i].saved; k++) hash_put(saved, k ? l->t[i].other : l->t[i].id);
}
/* what a film counts as, whichever of its copies says the most: a set of the ids with each answer above FILM_NEW */
static unsigned long long film_key(unsigned long long id, int is) { return id ? id * 31 + (unsigned)is : 0; }
static void films_index(const List *l, IdSet *films) {
  for (int i = 0; i < l->n; i++)
    for (int k = 0; k < 2 && l->t[i].film; k++) hash_put(films, film_key(k ? l->t[i].other : l->t[i].id, l->t[i].film));
}
static int film_is(const IdSet *films, const ListTitle *t) {
  for (int is = FILM_WATCHED; is > FILM_NEW; is--)
    if (hash_has(films, film_key(t->id, is)) || hash_has(films, film_key(t->other, is))) return is;
  return FILM_NEW;
}
/* the films both have saved and count differently */
static int films_differ(const List *a, const List *b, const IdSet *inA, const IdSet *inB, const IdSet *savedB, int say,
                        unsigned long long *sum) {
  int n = 0;
  for (int i = 0; i < a->n; i++) {
    const ListTitle *t = &a->t[i];
    if (!t->movie || !t->saved || (!hash_has(savedB, t->id) && !hash_has(savedB, t->other))) continue;
    int x = film_is(inA, t), y = film_is(inB, t);
    if (x == y) continue;
    *sum = (*sum ^ t->id ^ (unsigned)(x * 8 + y)) * 1099511628211ull;
    if (++n <= LISTS_NAMED && say)
      fprintf(stderr, "[wetrakr-lists]   %s (%s, film): %s on %s, %s on %s\n", t->name, t->ids, FILM_IS[x], list_who(a),
              FILM_IS[y], list_who(b));
  }
  return n;
}
/* the one saved, else any copy. seen: any copy of it was begun (saved under two ids, only one of them has the marks) */
static const ListTitle *list_find(const List *l, const ListTitle *t, int *seen) {
  const ListTitle *any = NULL;
  *seen = 0;
  for (int i = 0; i < l->n; i++) {
    const ListTitle *o = &l->t[i];
    if (o->id != t->id && (!t->other || (o->id != t->other && o->other != t->other)) && o->other != t->id) continue;
    *seen |= o->seen;
    if (!any || (o->saved && !any->saved)) any = o;
  }
  return any;
}
/* what a has and b does not. say: written too */
static int lists_differ(const List *a, const List *b, const IdSet *inB, int say, unsigned long long *sum) {
  int n = 0;
  for (int i = 0; i < a->n; i++) {
    const ListTitle *t = &a->t[i], *o;
    int saved = t->saved && !hash_has(inB, t->id) && !hash_has(inB, t->other), played = 0, seen;
    if (!saved && !(t->saved && t->seen && !t->movie)) continue; /* (films: films_differ) */
    o = list_find(b, t, &seen);
    if (!saved) played = !seen;
    if (!saved && !played) continue;
    *sum = (*sum ^ t->id ^ (unsigned)(a == &listLast) ^ (unsigned)played << 1) * 1099511628211ull;
    if (++n > LISTS_NAMED || !say) continue;
    if (saved)
      fprintf(stderr, "[wetrakr-lists]   %s (%s, %s): saved on %s, not on %s: %s\n", t->name, t->ids,
              t->movie ? "film" : "series", list_who(a), list_who(b), o ? o->why : "not known there");
    else
      fprintf(stderr, "[wetrakr-lists]   %s (%s): begun on %s, not on %s: its place is %d of %d s in \"%s\"\n", t->name,
              t->ids, list_who(a), list_who(b), t->at, t->length, t->video);
  }
  return n;
}
int lib_wetrakr_lists_log(void) {
  char scope[320];
  List now;
  if (!wetrakr_origin_scope(scope, sizeof scope) || !list_read(&now, scope)) return 0;
  if (listLast.t && strcmp(listLast.scope, scope)) {
    free(listOther.t);
    listOther = listLast;
  } else
    free(listLast.t);
  listLast = now;
  if (!listOther.t || !strcmp(listOther.scope, scope)) return 0;
  IdSet here = { calloc(IDS_CAP, sizeof *here.id), 0 }, there = { calloc(IDS_CAP, sizeof *there.id), 0 };
  IdSet filmsHere = { calloc(IDS_CAP, sizeof *here.id), 0 }, filmsThere = { calloc(IDS_CAP, sizeof *there.id), 0 };
  unsigned long long sum = 1469598103934665603ull;
  int n = 0;
  if (here.id && there.id && filmsHere.id && filmsThere.id) {
    list_index(&listLast, &here);
    list_index(&listOther, &there);
    films_index(&listLast, &filmsHere);
    films_index(&listOther, &filmsThere);
    n = lists_differ(&listLast, &listOther, &there, 0, &sum) + lists_differ(&listOther, &listLast, &here, 0, &sum) +
        films_differ(&listLast, &listOther, &filmsHere, &filmsThere, &there, 0, &sum);
    if (sum != listsTold) { /* (once, until it is another difference) */
      listsTold = sum;
      fprintf(stderr, "[wetrakr-lists] %s: %d films and %d series saved. %s, when it was last in use: %d and %d. %d differ\n",
              list_who(&listLast), listLast.movies, listLast.shows, list_who(&listOther), listOther.movies,
              listOther.shows, n);
      lists_differ(&listLast, &listOther, &there, 1, &sum);
      lists_differ(&listOther, &listLast, &here, 1, &sum);
      films_differ(&listLast, &listOther, &filmsHere, &filmsThere, &there, 1, &sum);
    }
  }
  free(here.id);
  free(there.id);
  free(filmsHere.id);
  free(filmsThere.id);
  return n;
}

/* ---- Dropped at WeTrakr ----
   A title dropped there goes out of My List, once per drop: saved again later it stays. So the drops already seen are
   kept, in the store's "wetrakrDropsSeen" by account and profile: ["movie tt1", "series tmdb:2", ...], every id of each */
#define DROPS_NODE "wetrakrDropsSeen"
static const cJSON *drops_seen(char *scope, size_t cap) { /* NULL: none were ever read */
  if (!wetrakr_origin_scope(scope, cap)) scope[0] = 0;
  return scope[0] ? cJSON_GetObjectItemCaseSensitive(store_node(DROPS_NODE), scope) : NULL;
}
static int drop_known(const char *type, const char *id) {
  char scope[320], a[160], b[160];
  const cJSON *e, *seen = drops_seen(scope, sizeof scope);
  const char *other = id_alias_get(type, id);
  snprintf(a, sizeof a, "%s %s", type, id);
  snprintf(b, sizeof b, "%s %s", type, other ? other : id);
  cJSON_ArrayForEach(e, seen)
    if (cJSON_IsString(e) && (!strcmp(e->valuestring, a) || !strcmp(e->valuestring, b))) return 1;
  return 0;
}
int lib_wetrakr_drop_waiting(const char *type, const char *id) {
  const cJSON *list = wetrakr_tracking_list(), *e;
  if (!list || drop_known(type, id)) return 0;
  const char *remote = !strcmp(type, "movie") ? "movie" : "show", *other = id_alias_get(type, id);
  cJSON_ArrayForEach(e, list) {
    if (strcmp(js_str(e, "status", ""), "dropped") || strcmp(js_str(e, "type", ""), remote)) continue;
    char ids[3][40];
    for (int i = row_ids(e, ids) - 1; i >= 0; i--)
      if (!strcmp(ids[i], id) || (other && !strcmp(ids[i], other))) return 1;
  }
  return 0;
}
static void drop_note(const char *type, const char *id) { /* this drop is dealt with */
  char scope[320], t[160];
  if (!drops_seen(scope, sizeof scope) && scope[0]) {
    cJSON *all = store_branch(DROPS_NODE, 0), *mine = cJSON_CreateArray();
    if (!all || !mine || !cJSON_AddItemToObject(all, scope, mine)) cJSON_Delete(mine);
  }
  cJSON *seen = (cJSON *)drops_seen(scope, sizeof scope);
  snprintf(t, sizeof t, "%s %s", type, id);
  if (seen) cJSON_AddItemToArray(seen, cJSON_CreateString(t));
  store_touch_lazy();
}
static int drop_apply(const IdSet *fresh, IdSet *found) {
  cJSON *l;
  int n = 0;
  cJSON_ArrayForEach(l, lib_all()) {
    const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
    if (!*id || (strcmp(type, "movie") && strcmp(type, "series"))) continue;
    const char *other = id_alias_get(type, id);
    if (!ids_has(fresh, type, id) && !ids_has(fresh, type, other)) continue;
    ids_put(found, type, id);
    ids_put(found, type, other);
    if (js_bool(l, "removed", 0)) { /* only here for its history, which stays: no longer to be continued */
      const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
      SB_DEBUG_LOG("[wetrakr-tracking] dropped: %s is not in My List\n", id);
      if (js_bool(l, "temp", 0) && (js_num(s, "timeOffset", 0) > 0 || !strcmp(type, "series")) && !lib_cw_dismissed(l))
        lib_cw_remove(id);
      continue;
    }
    changed_now(l, 0);
    mark_set(l, "removed", 1);
    pending_set(l, 0);
    mark_set(l, IMPORTED, 0);
    mark_set(l, UNDONE, 1);
    history_push_note(id);
    fprintf(stderr, "[wetrakr-tracking] dropped: %s goes out of My List\n", id);
    n++;
  }
  return n;
}
int lib_wetrakr_drops_apply(int whole) {
  char scope[320];
  const cJSON *list = wetrakr_tracking_list(), *e, *seen = drops_seen(scope, sizeof scope);
  if (!list || !scope[0]) return 0;
  IdSet was = { calloc(IDS_CAP, sizeof *was.id), 0 }, fresh = { calloc(IDS_CAP, sizeof *fresh.id), 0 },
        found = { calloc(IDS_CAP, sizeof *found.id), 0 };
  cJSON *keep = cJSON_CreateArray(), *all = store_branch(DROPS_NODE, 0);
  int n = 0, first = !seen, before = cJSON_GetArraySize(seen);
  cJSON_ArrayForEach(e, seen) {
    const char *t = cJSON_IsString(e) ? e->valuestring : "", *id = strchr(t, ' ');
    if (id) ids_put(&was, t[0] == 'm' ? "movie" : "series", id + 1);
  }
  if (!was.id || !fresh.id || !found.id || !keep || !all || was.n >= IDS_CAP / 2) {
    cJSON_Delete(keep);
    free(was.id);
    free(fresh.id);
    free(found.id);
    return 0;
  }
  cJSON_ArrayForEach(e, list) {
    if (strcmp(js_str(e, "status", ""), "dropped")) continue;
    const char *type = !strcmp(js_str(e, "type", ""), "movie") ? "movie" : "series";
    char ids[3][40];
    int k = row_ids(e, ids), old = 0;
    for (int i = 0; i < k; i++) old |= ids_has(&was, type, ids[i]);
    for (int i = 0; i < k && !old; i++) ids_put(&fresh, type, ids[i]);
  }
  if (fresh.n) n = drop_apply(&fresh, &found);
  int later = 0;
  cJSON_ArrayForEach(e, list) {
    if (strcmp(js_str(e, "status", ""), "dropped")) continue;
    const char *type = !strcmp(js_str(e, "type", ""), "movie") ? "movie" : "series";
    char ids[3][40], t[64];
    int k = row_ids(e, ids), done = whole;
    for (int i = 0; i < k; i++) done |= ids_has(&was, type, ids[i]) || ids_has(&found, type, ids[i]);
    if (!done) later++; /* not here: the account's own list may still bring it */
    for (int i = 0; i < k && done; i++) {
      snprintf(t, sizeof t, "%s %s", type, ids[i]);
      cJSON_AddItemToArray(keep, cJSON_CreateString(t));
    }
  }
  fprintf(stderr, "[wetrakr-tracking] dropped: ids listed=%d seen before=%d new=%u, titles taken out=%d, not here yet=%d (the account's list %s)\n",
          cJSON_GetArraySize(keep), before, fresh.n, n, later, whole ? "read" : "not read");
  if (first || fresh.n || cJSON_GetArraySize(keep) != before) {
    cJSON_DeleteItemFromObjectCaseSensitive(all, scope);
    if (cJSON_AddItemToObject(all, scope, keep)) keep = NULL;
    store_touch_lazy();
  }
  cJSON_Delete(keep);
  free(was.id);
  free(fresh.id);
  free(found.id);
  if (n) {
    lib_commit_lazy();
    lib_history_push_flush();
  }
  return n;
}

/* ---- marks from the account ----
   What is watched in Stremio's or Nuvio's own app comes here with the account, and WeTrakr is told of it from here: it
   is what the other account learns it from. The title keeps a note until then (TELL):
     at     when it came
     film   when the film was watched, had: how many plays of it WeTrakr had, gone: see history_gone_note
     eps    Nuvio: {"season:episode": when it was watched}
     bits   Stremio: the marks before, when: when an episode of it was last watched
     saved  it was put in My List there: it goes to Planning, when it is not begun
     undo   what was marked not watched there: {"movie" or "episode:season:episode": [its plays at WeTrakr, then]}
            upto: when that was, at the latest known; many: it is one of too many
     undoBits  Stremio: a series' marks before, until its episodes are known (undo_settle)
     taken  it was taken out of My List there: it leaves Planning
   Another device may have told WeTrakr already, so WeTrakr's history is read again first (lib_wetrakr_tell_ready), and
   only what is still not in it goes. What was watched before this device knew the account is in the debug log alone. */
#define TELL_SINCE "wetrakrTellSince"
#define TELL_GROUPS 8 /* days of episodes sent in one step */
#define TELL_META_S 45
static double tell_now(void) { return (double)time(NULL) * 1000; }
static double iso_ms(const cJSON *state) {
  int64_t ms = 0;
  return wetrakr_sync_iso8601_to_ms(js_str(state, "lastWatched", ""), &ms) && ms > 0 ? (double)ms : 0;
}
static void ms_iso(double ms, char *out, size_t cap) {
  time_t t = (time_t)(ms / 1000);
  struct tm tm;
  char day[32];
  gmtime_r(&t, &tm);
  strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &tm);
  snprintf(out, cap, "%s.%03dZ", day, (int)(ms - (double)t * 1000));
}
static void num_set(cJSON *o, const char *k, double v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddNumberToObject(o, k, v);
}
static const cJSON *own_of(const cJSON *l, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(
      cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(l, "state"), "wetrakrOwnership"), key);
}
static int plays_there(const cJSON *l, const char *key) { /* the plays WeTrakr has of a film ("movie") or an episode */
  const cJSON *e = own_of(l, key);
  return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(e, "play_ids")) + (int)js_num(e, "unmapped", 0);
}
static double tell_since(void) { /* since when this account is looked at; 0: not yet */
  char scope[320];
  return wetrakr_origin_scope(scope, sizeof scope) ? js_num(store_node(TELL_SINCE), scope, 0) : 0;
}
/* A newer copy from a Stremio account. An app that does not know whose plays they are leaves that out of it */
static void tell_arrived(const cJSON *was, cJSON *now) {
  const char *type = js_str(now, "type", "");
  cJSON *s = cJSON_GetObjectItemCaseSensitive(now, "state");
  const cJSON *old = cJSON_GetObjectItemCaseSensitive(was, "state");
  int movie = !strcmp(type, "movie");
  if (!cJSON_IsObject(s) || (!movie && strcmp(type, "series"))) return;
  int plays = (int)js_num(s, "timesWatched", 0), before = (int)js_num(old, "timesWatched", 0);
  double had = plays_there(was, "movie"), gone = js_num(own_of(was, "movie"), "gone", 0);
  const cJSON *own = cJSON_GetObjectItemCaseSensitive(old, "wetrakrOwnership"),
              *note = cJSON_GetObjectItemCaseSensitive(was, TELL);
  if (cJSON_IsObject(own) && !cJSON_GetObjectItemCaseSensitive(s, "wetrakrOwnership") && !(movie && plays < before))
    cJSON_AddItemToObject(s, "wetrakrOwnership", cJSON_Duplicate(own, 1));
  cJSON_DeleteItemFromObjectCaseSensitive(now, TELL);
  if (note) cJSON_AddItemToObject(now, TELL, cJSON_Duplicate(note, 1));
  const char *bits = js_str(old, "watched", "");
  if (movie ? plays <= before : !strcmp(js_str(s, "watched", ""), bits) || !sb_watched_bits_any(js_str(s, "watched", "")))
    return;
  if (movie && own_of(now, "movie")) ownership_note(s, "movie", plays, 0); /* (or its count would be put back) */
  double t = tell_now(), when = iso_ms(s), since = was ? 0 : tell_since();
  if (when <= 0 || when > t) when = t;
  if (!wetrakr_connected() || (!was && (since <= 0 || when < since))) return;
  cJSON *n = cJSON_GetObjectItemCaseSensitive(now, TELL);
  if (!n && !(n = cJSON_AddObjectToObject(now, TELL))) return;
  num_set(n, "at", t);
  if (movie) {
    num_set(n, "film", when);
    if (!cJSON_GetObjectItemCaseSensitive(n, "had")) num_set(n, "had", had);
    num_set(n, "gone", gone);
  } else {
    if (!cJSON_GetObjectItemCaseSensitive(n, "bits")) cJSON_AddStringToObject(n, "bits", bits);
    num_set(n, "when", when);
  }
  wetrakr_marks_arrived();
}
/* Saved in Stremio's own app: it was not in My List here, and is. What only stays saved is not told: it may have been
   taken out of Planning at WeTrakr. (_ctime: a title not here before, from before this account was looked at) */
static void tell_saved_arrived(const cJSON *was, cJSON *now) {
  const char *type = js_str(now, "type", "");
  double since = tell_since();
  int64_t made = 0;
  if (strcmp(type, "movie") && strcmp(type, "series")) return;
  if (js_bool(now, "removed", 0) || (was && !js_bool(was, "removed", 0)) || !wetrakr_connected() || since <= 0) return;
  if (!was && (!wetrakr_sync_iso8601_to_ms(js_str(now, "_ctime", ""), &made) || (double)made < since)) return;
  cJSON *n = cJSON_GetObjectItemCaseSensitive(now, TELL);
  if (!n && !(n = cJSON_AddObjectToObject(now, TELL))) return;
  num_set(n, "at", tell_now());
  num_set(n, "saved", tell_now());
  wetrakr_marks_arrived();
}

/* Marked not watched, or taken out of My List, in Stremio's own app. An app that wrote over the title with an older copy
   of it, without the mark, has another day in it: that is no choice of the viewer, and WeTrakr's play stays */
static void tell_undone_arrived(const cJSON *was, cJSON *now) {
  const char *type = js_str(now, "type", "");
  cJSON *s = cJSON_GetObjectItemCaseSensitive(now, "state");
  const cJSON *old = cJSON_GetObjectItemCaseSensitive(was, "state"), *own = own_of(was, "movie");
  int movie = !strcmp(type, "movie");
  if (!was || !s || !wetrakr_connected() || (!movie && strcmp(type, "series"))) return;
  const char *bits = js_str(old, "watched", "");
  int less = movie ? js_num(old, "timesWatched", 0) > 0 && js_num(s, "timesWatched", 0) <= 0
                   : sb_watched_bits_count(js_str(s, "watched", "")) < sb_watched_bits_count(bits);
  int taken = !js_bool(was, "removed", 0) && js_bool(now, "removed", 0) && !js_bool(now, "temp", 0);
  if (less && fabs(iso_ms(s) - iso_ms(old)) >= 1000) {
    SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s): fewer marks in the account, with another day: not taken for a choice\n",
                 js_str(now, "name", "-"), js_str(now, "_id", ""));
    less = 0;
  }
  if (!less && !taken) return;
  cJSON *n = cJSON_GetObjectItemCaseSensitive(now, TELL);
  if (!n && !(n = cJSON_AddObjectToObject(now, TELL))) return;
  num_set(n, "at", tell_now());
  if (taken) num_set(n, "taken", 1);
  if (less && !movie && !cJSON_GetObjectItemCaseSensitive(n, "undoBits")) cJSON_AddStringToObject(n, "undoBits", bits);
  if (less && movie) {
    cJSON *undo = cJSON_GetObjectItemCaseSensitive(n, "undo");
    if (!undo) undo = cJSON_AddObjectToObject(n, "undo");
    cJSON_DeleteItemFromObjectCaseSensitive(undo, "movie");
    const cJSON *plays = cJSON_GetObjectItemCaseSensitive(own, "play_ids");
    cJSON_AddItemToObject(undo, "movie", plays ? cJSON_Duplicate(plays, 1) : cJSON_CreateArray());
    int64_t changed = 0;
    num_set(n, "upto", wetrakr_sync_iso8601_to_ms(js_str(now, "_mtime", ""), &changed) && changed > 0 ? (double)changed : tell_now());
    if (own && !own_of(now, "movie")) { /* (tell_arrived leaves it out where there are fewer plays) */
      cJSON *root = cJSON_GetObjectItemCaseSensitive(s, "wetrakrOwnership");
      if (!root) root = cJSON_AddObjectToObject(s, "wetrakrOwnership");
      cJSON_AddItemToObject(root, "movie", cJSON_Duplicate(own, 1));
    }
    cJSON_DeleteItemFromObjectCaseSensitive(n, "film"); /* (watched, and taken back before that was told) */
  }
  cJSON_DeleteItemFromObjectCaseSensitive(n, "settled");
  wetrakr_marks_arrived();
}
/* what is in the library as unmarked; an episode of a Stremio account: by its place in the list */
static int undo_marked(const cJSON *l, const char *key) {
  const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state"), *e;
  if (!strcmp(key, "movie")) return js_num(s, "timesWatched", 0) > 0;
  cJSON_ArrayForEach(e, js_arr(s, "nvEps")) if (cJSON_IsString(e) && !strcmp(e->valuestring, key + 8)) return 1;
  return 0;
}
/* From here on WeTrakr's plays of it do not mark it again, until they are gone there */
static void undo_settle(cJSON *l, const cJSON *videos) {
  cJSON *n = cJSON_GetObjectItemCaseSensitive(l, TELL), *s = cJSON_GetObjectItemCaseSensitive(l, "state"), *e;
  const char *bits = js_str(n, "undoBits", NULL);
  if (!n || cJSON_GetObjectItemCaseSensitive(n, "settled")) return;
  cJSON *undo = cJSON_GetObjectItemCaseSensitive(n, "undo");
  if (bits) {
    int nv = cJSON_GetArraySize(videos), k = 0;
    int *was = nv ? calloc((size_t)nv * 2, sizeof *was) : NULL, *is = was ? was + nv : NULL;
    const cJSON *v;
    if (!was) return;
    cJSON *before = cJSON_CreateObject(), *bs = cJSON_AddObjectToObject(before, "state");
    cJSON_AddStringToObject(before, "_id", js_str(l, "_id", ""));
    cJSON_AddStringToObject(bs, "watched", bits);
    lib_ep_watched_map(before, videos, was);
    lib_ep_watched_map(l, videos, is);
    if (!undo) undo = cJSON_AddObjectToObject(n, "undo");
    cJSON_ArrayForEach(v, videos) {
      char key[48];
      snprintf(key, sizeof key, "episode:%d:%d", (int)js_num(v, "season", -1),
               (int)js_num(v, "episode", js_num(v, "number", 0)));
      const cJSON *ids = cJSON_GetObjectItemCaseSensitive(own_of(l, key), "play_ids");
      if (was[k] && !is[k] && cJSON_GetArraySize(ids) > 0 && !cJSON_GetObjectItemCaseSensitive(undo, key))
        cJSON_AddItemToObject(undo, key, cJSON_Duplicate(ids, 1));
      k++;
    }
    free(was);
    cJSON_Delete(before);
    cJSON_DeleteItemFromObjectCaseSensitive(n, "undoBits");
  }
  cJSON_ArrayForEach(e, undo) if (cJSON_GetArraySize(e) && !undo_marked(l, e->string)) ownership_note(s, e->string, 0, strcmp(e->string, "movie") != 0);
  cJSON_AddBoolToObject(n, "settled", 1);
}
/* It is not passed on: WeTrakr's plays mark it again, at the next reading of the whole history */
static void undo_cancel(cJSON *l, const char *key) {
  cJSON *e = (cJSON *)own_of(l, key);
  if (!js_bool(e, "suppress_remote", 0)) return;
  cJSON_ReplaceItemInObjectCaseSensitive(e, "suppress_remote", cJSON_CreateFalse());
  wetrakr_history_again();
}

static struct {
  unsigned gen;
  int on, at, sent;
  double ready; /* the notes made before this can be looked at */
  char warm[128]; /* the series whose episodes are waited for */
  int begun; /* what is done once a round was */
  time_t warmAt, waited; /* waited: looked at in this second already, and not ready */
} tell;
void lib_wetrakr_tell_ready(double started) {
  char scope[320];
  if (tell.on && tell.gen == sb_account_generation() && tell.at) tell.at = 0;
  tell.begun = 0;
  tell.on = 1;
  tell.gen = sb_account_generation();
  tell.ready = started;
  if (tell_since() > 0 || !wetrakr_origin_scope(scope, sizeof scope)) return;
  cJSON *kept = store_node(TELL_SINCE), *next = kept ? cJSON_Duplicate(kept, 1) : cJSON_CreateObject();
  if (!next) return;
  num_set(next, scope, started);
  store_set_node(TELL_SINCE, next);
}
static int resolver_ready(void) { /* 0: the index of ids is being made */
  char id[128];
  cJSON *any = cJSON_Parse("{\"imdb\":\"tt0\"}");
  int r = any ? lib_history_resolve_id("movie", any, id, sizeof id) : WETRAKR_RESOLVE_INVALID;
  cJSON_Delete(any);
  return r != WETRAKR_RESOLVE_PENDING;
}
/* the title WeTrakr's history of this one is kept on (one saved under two ids has one); NULL: not known yet */
static cJSON *tell_target(cJSON *l, const cJSON *ids) {
  char id[128] = "";
  int r = lib_history_resolve_id(strcmp(js_str(l, "type", ""), "movie") ? "show" : "movie", ids, id, sizeof id);
  cJSON *t = r == WETRAKR_RESOLVE_FOUND ? lib_get(id) : NULL;
  return r == WETRAKR_RESOLVE_PENDING ? NULL : t ? t : l;
}
static int tell_film(cJSON *l, const cJSON *target, const cJSON *ids, const cJSON *n) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  double when = js_num(n, "film", 0);
  char iso[48];
  const char *why = !lib_movie_watched(l)                                 ? "not watched any more"
                    : plays_there(target, "movie") > js_num(n, "had", 0) ? "WeTrakr has it"
                    : when <= js_num(n, "gone", 0)                       ? "its play was taken back before"
                                                                         : NULL;
  ms_iso(when, iso, sizeof iso);
  if (!why && !wetrakr_local_watch_movie(ids, 1, iso)) return 0;
  SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), watched on another device %s: %s\n", js_str(l, "name", "-"),
               js_str(l, "_id", ""), iso, why ? why : "sent");
  if (!why) {
    ownership_note(s, "movie", (int)js_num(s, "timesWatched", 0), 0);
    pending_set(l, 0);
    tell.sent++;
  }
  return 1;
}
/* one episode of a note: 1 to be sent, 0 not */
static int tell_wanted(const cJSON *target, int se, int ep, double when, int fromBits) {
  char key[48];
  snprintf(key, sizeof key, "episode:%d:%d", se, ep);
  if (se < 0 || ep < 1 || plays_there(target, key) > 0) return 0;
  double gone = js_num(own_of(target, key), "gone", 0);
  return gone <= 0 || (!fromBits && when > gone); /* (Stremio has one day for all of a series: an old mark is not told
                                                     from a new one, and is not brought back) */
}
/* Stremio's note, as Nuvio's: the episodes marked since, each with the series' day. 0: its episodes are not known yet */
static int tell_bits(cJSON *l, cJSON *n, time_t now) {
  const char *id = js_str(l, "_id", ""), *bits = js_str(n, "bits", NULL);
  if (!bits) return 1;
  const cJSON *videos = js_arr(sb_meta_cached("series", id), "videos"), *v;
  int nv = cJSON_GetArraySize(videos), k = 0;
  if (!nv) {
    if (strcmp(tell.warm, id)) {
      snprintf(tell.warm, sizeof tell.warm, "%s", id);
      tell.warmAt = now;
      sb_meta_warm("series", id);
    }
    return now - tell.warmAt >= TELL_META_S || now < tell.warmAt ? -1 : 0;
  }
  cJSON *before = cJSON_CreateObject(), *bs = cJSON_AddObjectToObject(before, "state"),
        *eps = cJSON_GetObjectItemCaseSensitive(n, "eps");
  int *was = calloc((size_t)nv * 2, sizeof *was), *is = was ? was + nv : NULL;
  if (!eps) eps = cJSON_AddObjectToObject(n, "eps");
  if (!bs || !was || !eps) {
    free(was);
    cJSON_Delete(before);
    return -1;
  }
  cJSON_AddStringToObject(before, "_id", id);
  cJSON_AddStringToObject(bs, "watched", bits);
  lib_ep_watched_map(before, videos, was);
  lib_ep_watched_map(l, videos, is);
  cJSON_ArrayForEach(v, videos) {
    if (is[k] && !was[k]) {
      char key[32];
      snprintf(key, sizeof key, "%d:%d", (int)js_num(v, "season", -1),
               (int)js_num(v, "episode", js_num(v, "number", 0)));
      num_set(eps, key, js_num(n, "when", 0));
    }
    k++;
  }
  free(was);
  cJSON_Delete(before);
  cJSON_DeleteItemFromObjectCaseSensitive(n, "bits");
  cJSON_AddBoolToObject(n, "fromBits", 1);
  return 1;
}
/* 1: all of the note is done with; 0: more of it next time; -1: it stays for another day */
static int tell_series(cJSON *l, const cJSON *target, const cJSON *ids, cJSON *n, time_t now) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state"), *e, *next, *eps;
  int ready = tell_bits(l, n, now);
  if (ready < 1) return ready;
  eps = cJSON_GetObjectItemCaseSensitive(n, "eps");
  for (int g = 0; g < TELL_GROUPS && eps && eps->child; g++) {
    double when = eps->child->valuedouble;
    cJSON *list = cJSON_CreateArray();
    int most = 0, count = 0;
    if (!list) return -1;
    for (e = eps->child; e && most < 1024; e = e->next, most++) {
      int se = -1, ep = 0, still = 0;
      if (e->valuedouble != when || sscanf(e->string, "%d:%d", &se, &ep) != 2) continue;
      const cJSON *mark, *marks = js_arr(s, "nvEps");
      cJSON_ArrayForEach(mark, marks) still |= cJSON_IsString(mark) && !strcmp(mark->valuestring, e->string);
      if ((marks && !still) || !tell_wanted(target, se, ep, when, js_bool(n, "fromBits", 0))) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "season", se);
      cJSON_AddNumberToObject(o, "episode", ep);
      cJSON_AddItemToArray(list, o);
      count++;
    }
    char iso[48];
    ms_iso(when, iso, sizeof iso);
    if (count && !wetrakr_local_watch_episodes(ids, list, 1, iso)) {
      cJSON_Delete(list);
      return -1;
    }
    cJSON_ArrayForEach(e, list) {
      char key[48];
      snprintf(key, sizeof key, "episode:%d:%d", (int)js_num(e, "season", 0), (int)js_num(e, "episode", 0));
      ownership_note(s, key, 1, 1);
    }
    cJSON_Delete(list);
    int seen = 0;
    for (e = eps->child; e && most-- > 0; e = next) {
      next = e->next;
      if (e->valuedouble != when) continue;
      seen++;
      cJSON_Delete(cJSON_DetachItemViaPointer(eps, e));
    }
    if (count) pending_set(l, 0);
    tell.sent += count;
    SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), watched on another device %s: %d episode(s), %d sent, the others WeTrakr "
                 "has or were taken back\n", js_str(l, "name", "-"), js_str(l, "_id", ""), iso, seen, count);
  }
  return !eps || !eps->child;
}
/* One saved there: marked as one saved here is, and the next pass over the lists sends it. (That pass reads them first,
   and leaves out what was dropped since) */
static void tell_saved(cJSON *l, const cJSON *target, const cJSON *ids) {
  const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", ""), *why = NULL;
  const char *at = ids ? wetrakr_tracking_status(type, ids) : NULL;
  int movie = !strcmp(type, "movie");
  if (!js_bool(l, "removed", 0)) out_forget(type, id);
  int begun = plays_at_wetrakr(cJSON_GetObjectItemCaseSensitive(target, "state")) ||
              (movie ? lib_movie_watched(l) : series_begun(l));
  if (js_bool(l, "removed", 0)) why = "not saved any more";
  else if (lib_wetrakr_drop_waiting(type, id)) why = "dropped at WeTrakr";
  else if (at && !strcmp(at, "planning")) why = "WeTrakr has it in Planning";
  else if (begun && at && !strcmp(at, "dropped")) {
    if (movie) wetrakr_local_remove_dropped_movie(ids);
    else wetrakr_local_remove_dropped_show(ids);
    why = "begun already: taken out of Dropped";
  } else if (begun) why = "begun or watched already";
  SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), saved on another device: %s\n", js_str(l, "name", "-"), id,
               why ? why : "to Planning");
  if (why) return;
  pending_set(l, 1);
  wetrakr_library_changed();
}
/* 1: done with; 0: its episodes are still waited for; -1: another day */
static int tell_undone(cJSON *l, cJSON *target, const cJSON *ids, cJSON *n, time_t now) {
  const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
  int many = js_num(n, "many", 0) > 0;
  if (cJSON_GetObjectItemCaseSensitive(n, "undoBits")) {
    int nv = cJSON_GetArraySize(js_arr(sb_meta_cached("series", id), "videos"));
    if (!nv && !many && strcmp(tell.warm, id)) {
      snprintf(tell.warm, sizeof tell.warm, "%s", id);
      tell.warmAt = now;
      sb_meta_warm("series", id);
    }
    if (!nv && !many) return now - tell.warmAt >= TELL_META_S || now < tell.warmAt ? -1 : 0;
    if (!nv) wetrakr_history_again();
  }
  if (target != l && !strcmp(type, "movie") && !undo_marked(l, "movie")) {
    /* WeTrakr's plays are kept with the same film under another id: it is unmarked too, and that tells WeTrakr */
    cJSON *ts = cJSON_GetObjectItemCaseSensitive(target, "state");
    const char *why = !plays_there(target, "movie")            ? "WeTrakr has no play of it any more"
                      : !lib_movie_watched(target)             ? "unmarked already"
                      : many                                   ? "too many at once, left as it is at WeTrakr"
                      : iso_ms(ts) > js_num(n, "upto", 0)      ? "watched again since, by WeTrakr"
                                                               : NULL;
    SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), marked not watched on another device, also saved as %s: %s\n",
                 js_str(l, "name", "-"), id, js_str(target, "_id", ""), why ? why : "both unmarked, sent");
    if (!why) lib_set_movie_watched(target, 0);
    return 1;
  }
  undo_settle(l, js_arr(sb_meta_cached("series", id), "videos"));
  cJSON *undo = cJSON_GetObjectItemCaseSensitive(n, "undo"), *list = cJSON_CreateArray(), *e, *next;
  int told = 0, left = 0, ok = 1;
  for (int pass = 0; pass < 2; pass++) /* the episodes together, then what each is now */
    for (e = undo ? undo->child : NULL; e; e = next) {
      next = e->next;
      const cJSON *entry = own_of(l, e->string), *plays = cJSON_GetObjectItemCaseSensitive(entry, "play_ids"), *p;
      int count = cJSON_GetArraySize(plays) + (int)js_num(entry, "unmapped", 0), newer = 0, se = 0, ep = 0;
      cJSON_ArrayForEach(p, plays) newer |= cJSON_IsString(p) && !id_in(e, p->valuestring);
      const char *why = undo_marked(l, e->string) ? "watched again here"
                        : !count                  ? "WeTrakr has no play of it any more"
                        : many                    ? "too many at once, left as it is at WeTrakr"
                        : target != l             ? "kept under another id, left as it is at WeTrakr"
                        : newer                   ? "watched again since, by WeTrakr"
                                                  : NULL;
      int film = !strcmp(e->string, "movie");
      if (!pass) {
        if (!why && !film && sscanf(e->string, "episode:%d:%d", &se, &ep) == 2) {
          cJSON *o = cJSON_CreateObject();
          cJSON_AddNumberToObject(o, "season", se);
          cJSON_AddNumberToObject(o, "episode", ep);
          cJSON_AddItemToArray(list, o);
        }
        if (!why && film) ok = wetrakr_local_watch_movie(ids, 0, NULL);
        if (!next && cJSON_GetArraySize(list)) ok = wetrakr_local_watch_episodes(ids, list, 0, NULL);
        if (!next && !ok) {
          cJSON_Delete(list);
          return -1;
        }
        continue;
      }
      if (film || why)
        SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s) %s, marked not watched on another device: %s\n", js_str(l, "name", "-"),
                     id, e->string, why ? why : count > 1 ? "its last play is taken back, older ones stay" : "sent");
      if (!why) {
        told++;
        if (count > 1) left++;
        else back_note(entry);
      }
      if (count > 0 && (why || count > 1)) undo_cancel(l, e->string);
    }
  if (told && strcmp(type, "movie"))
    SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s): %d episode(s) marked not watched on another device, sent; %d with older plays\n",
                 js_str(l, "name", "-"), id, told, left);
  if (told && !left && (!strcmp(type, "movie") || !series_begun(l))) pending_set(l, 1); /* (as one unmarked here) */
  cJSON_Delete(list);
  return 1;
}
static void tell_taken(cJSON *l, const cJSON *ids) {
  const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", ""), *at = wetrakr_tracking_status(type, ids);
  int movie = !strcmp(type, "movie");
  const char *why = !js_bool(l, "removed", 0)                         ? "saved again"
                    : js_num(cJSON_GetObjectItemCaseSensitive(l, TELL), "many", 0) > 0 ? "too many at once, left as it is at WeTrakr"
                    : movie ? (lib_movie_watched(l) ? "watched" : NULL) : series_begun(l) ? "begun" : NULL;
  if (!why && (at ? strcmp(at, "planning") != 0 : wetrakr_tracking_list() != NULL)) why = "not in Planning";
  SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), taken out of My List on another device: %s\n", js_str(l, "name", "-"), id,
               why ? why : "out of Planning");
  if (js_bool(l, "removed", 0)) pending_set(l, 0);
  if (!why || !strcmp(why, "not in Planning")) out_note(l);
  if (why) return;
  if (movie) wetrakr_local_remove_planning_movie(ids);
  else wetrakr_local_remove_planning_show(ids);
}
int lib_wetrakr_taken_out(const cJSON *l) {
  return js_bool(l, "removed", 0) && cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(l, TELL), "taken");
}
/* ---- Taken out of My List, for the other account ----
   A title not begun that the viewer took out of one account's My List, here or in that account's own app, goes out of the
   other's when that one is in use next. Planning alone cannot say so: WeTrakr takes titles out of it by itself. In the
   store's "wetrakrRemoved", oldest first: {"movie tt1": {at, by: the account, ids: what else it goes by, done: [the
   accounts it was dealt with in]}} */
#define OUT_NODE "wetrakrRemoved"
#define OUT_MAX 300
#define OUT_KEEP_MS (90 * 86400000.0)
#define OUT_PLANNED_MS 86400000.0 /* in Planning still, this long after: it was planned again */
static int begun_here(const cJSON *l) {
  if (strcmp(js_str(l, "type", ""), "movie")) return series_begun(l);
  const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  return lib_movie_watched(l) || js_num(s, "timeOffset", 0) > 0 || plays_at_wetrakr(s);
}
static void out_note(const cJSON *l) {
  char scope[320], key[160];
  const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", ""), *other = id_alias_get(type, id);
  if (!*id || (strcmp(type, "movie") && strcmp(type, "series")) || begun_here(l) ||
      !wetrakr_origin_scope(scope, sizeof scope) || !scope[0])
    return;
  cJSON *all = store_branch(OUT_NODE, 0), *e = cJSON_CreateObject(), *ids = cJSON_AddArrayToObject(e, "ids"),
        *done = cJSON_AddArrayToObject(e, "done");
  snprintf(key, sizeof key, "%s %s", type, id);
  if (!all || !ids || !done) {
    cJSON_Delete(e);
    return;
  }
  cJSON_AddNumberToObject(e, "at", tell_now());
  cJSON_AddStringToObject(e, "by", scope);
  cJSON_AddItemToArray(ids, cJSON_CreateString(id));
  if (other) cJSON_AddItemToArray(ids, cJSON_CreateString(other));
  cJSON_DeleteItemFromObjectCaseSensitive(all, key);
  if (!cJSON_AddItemToObject(all, key, e)) cJSON_Delete(e);
  while (cJSON_GetArraySize(all) > OUT_MAX) cJSON_DeleteItemFromArray(all, 0);
  store_touch_lazy();
}
static int out_names(const cJSON *e, const char *key, const char *type, const char *id) { /* is this record of that title */
  const char *other = id_alias_get(type, id);
  size_t n = strlen(type);
  if (strncmp(key, type, n) || key[n] != ' ') return 0;
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(e, "ids");
  return id_in(ids, id) || (other && id_in(ids, other));
}
static void out_forget(const char *type, const char *id) { /* saved again */
  cJSON *all = store_node(OUT_NODE) ? store_branch(OUT_NODE, 0) : NULL, *e, *next;
  for (e = all ? all->child : NULL; e; e = next) {
    next = e->next;
    if (!out_names(e, e->string, type, id)) continue;
    cJSON_Delete(cJSON_DetachItemViaPointer(all, e));
    store_touch_lazy();
  }
}
static int out_planned(const cJSON *e, const char *key) {
  const cJSON *row;
  int movie = !strncmp(key, "movie ", 6);
  cJSON_ArrayForEach(row, wetrakr_tracking_list()) {
    char ids[3][40];
    if (strcmp(js_str(row, "status", ""), "planning") || movie != !strcmp(js_str(row, "type", ""), "movie")) continue;
    for (int i = row_ids(row, ids) - 1; i >= 0; i--)
      if (id_in(cJSON_GetObjectItemCaseSensitive(e, "ids"), ids[i])) return 1;
  }
  return 0;
}
int lib_wetrakr_removed_apply(void) {
  char scope[320];
  cJSON *all = store_node(OUT_NODE) ? store_branch(OUT_NODE, 0) : NULL, *e, *next, *l;
  int n = 0;
  if (!all || !wetrakr_tracking_list() || !wetrakr_origin_scope(scope, sizeof scope) || !scope[0]) return 0;
  for (e = all->child; e; e = next) {
    next = e->next;
    cJSON *done = cJSON_GetObjectItemCaseSensitive(e, "done");
    double age = tell_now() - js_num(e, "at", 0);
    int planned = 0, again = 0;
    if (age < OUT_KEEP_MS && (!strcmp(js_str(e, "by", ""), scope) || id_in(done, scope))) continue;
    if (age < OUT_KEEP_MS) planned = out_planned(e, e->string);
    if (planned && age < OUT_PLANNED_MS) continue; /* (WeTrakr is not told yet: it would be brought back from there) */
    if (!planned && age < OUT_KEEP_MS) cJSON_ArrayForEach(l, lib_all()) {
      const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
      if (js_bool(l, "removed", 0) || !out_names(e, e->string, type, id)) continue;
      if (cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(l, TELL), "saved")) {
        again = 1; /* (saved in this account's own app since) */
        break;
      }
      int begun = begun_here(l);
      SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s), taken out of My List on the other account: %s\n", js_str(l, "name", "-"), id,
                   begun ? "begun here, stays" : "here too");
      if (begun) continue;
      changed_now(l, 0);
      mark_set(l, "removed", 1);
      pending_set(l, 0);
      mark_set(l, IMPORTED, 0);
      mark_set(l, UNDONE, 1);
      history_push_note(id);
      n++;
    }
    if (planned || again || age >= OUT_KEEP_MS) cJSON_Delete(cJSON_DetachItemViaPointer(all, e));
    else cJSON_AddItemToArray(done, cJSON_CreateString(scope));
    store_touch_lazy();
  }
  if (n) {
    lib_commit_lazy();
    lib_history_push_flush();
  }
  return n;
}
/* A few are the viewer's choices. Many at once are a list that was emptied or came short: nothing is taken back then */
#define TELL_UNDO_MAX 5
static void undo_many(void) { /* (noted with each: what is left of them for another round is still of that many) */
  cJSON *l;
  int n = 0;
  for (int say = 0; say < 2; say++)
    cJSON_ArrayForEach(l, lib_all()) {
      cJSON *t = cJSON_GetObjectItemCaseSensitive(l, TELL);
      if (!t || (!cJSON_GetObjectItemCaseSensitive(t, "undo") && !cJSON_GetObjectItemCaseSensitive(t, "undoBits") &&
                 !cJSON_GetObjectItemCaseSensitive(t, "taken")))
        continue;
      if (!say) n++;
      else if (n > TELL_UNDO_MAX) num_set(t, "many", 1);
    }
  if (n > TELL_UNDO_MAX)
    SB_DEBUG_LOG("[wetrakr-tell] %d titles unmarked or taken out on another device at once: not passed on\n", n);
}
/* A film saved under two ids: WeTrakr's plays are kept with one. When that one is not watched any more, its play being
   gone, the other's mark was of the same play unless its day is a later one */
static void twins_unmark(void) {
  cJSON *l, *found[TELL_UNDO_MAX];
  int n = 0;
  cJSON_ArrayForEach(l, lib_all()) {
    const char *id = js_str(l, "_id", "");
    if (strcmp(js_str(l, "type", ""), "movie") || !lib_movie_watched(l) || plays_there(l, "movie") ||
        cJSON_GetObjectItemCaseSensitive(l, TELL))
      continue;
    cJSON *ids = history_wetrakr_ids("movie", id), *t = ids ? tell_target(l, ids) : NULL;
    cJSON_Delete(ids);
    double gone = t && t != l ? js_num(own_of(t, "movie"), "gone", 0) : 0;
    if (gone <= 1 || lib_movie_watched(t) || plays_there(t, "movie") ||
        iso_ms(cJSON_GetObjectItemCaseSensitive(l, "state")) > gone + 86400000.0)
      continue;
    if (n < TELL_UNDO_MAX) found[n] = l;
    n++;
  }
  if (n > TELL_UNDO_MAX) {
    SB_DEBUG_LOG("[wetrakr-tell] %d films watched under one id and not under another: left as they are\n", n);
    return;
  }
  twinQuiet = 1;
  for (int i = 0; i < n; i++) {
    SB_DEBUG_LOG("[wetrakr-tell] %.60s (%s): not watched any more under its other id, nor here\n",
                 js_str(found[i], "name", "-"), js_str(found[i], "_id", ""));
    lib_set_movie_watched(found[i], 0);
  }
  twinQuiet = 0;
}
void lib_wetrakr_tell_tick(time_t now, int busy) {
  if (!tell.on || busy) return;
  if (tell.gen != sb_account_generation()) {
    tell.on = tell.at = 0;
    return;
  }
  if (tell.waited == now) return;
  if (!tell.begun) {
    if (!resolver_ready()) {
      tell.waited = now;
      return;
    }
    tell.begun = 1;
    twins_unmark();
    undo_many();
  }
  cJSON *l;
  int i = 0;
  cJSON_ArrayForEach(l, lib_all()) {
    if (i++ < tell.at) continue;
    if (i > tell.at + 400) { /* (the rest at the next frame) */
      tell.at = i - 1;
      return;
    }
    cJSON *n = cJSON_GetObjectItemCaseSensitive(l, TELL);
    if (!n || js_num(n, "at", 0) >= tell.ready) continue;
    const char *type = js_str(l, "type", "");
    cJSON *ids = history_wetrakr_ids(type, js_str(l, "_id", "")), *target = ids ? tell_target(l, ids) : l;
    tell.at = i - 1;
    int saved = cJSON_GetObjectItemCaseSensitive(n, "saved") != NULL;
    int film = cJSON_GetObjectItemCaseSensitive(n, "film") != NULL;
    int marks = film || cJSON_GetObjectItemCaseSensitive(n, "eps") || cJSON_GetObjectItemCaseSensitive(n, "bits");
    int undo = cJSON_GetObjectItemCaseSensitive(n, "undo") || cJSON_GetObjectItemCaseSensitive(n, "undoBits");
    int taken = cJSON_GetObjectItemCaseSensitive(n, "taken") != NULL;
    int done = !target ? 0 : !ids && (marks || undo || taken) ? -1 : 1;
    if (done > 0 && undo && (done = tell_undone(l, target, ids, n, now)) > 0)
      cJSON_DeleteItemFromObjectCaseSensitive(n, "undo");
    if (done > 0 && taken) {
      tell_taken(l, ids);
      cJSON_DeleteItemFromObjectCaseSensitive(n, "taken");
    }
    if (done > 0 && film) done = tell_film(l, target, ids, n) ? 1 : -1;
    else if (done > 0 && marks) done = tell_series(l, target, ids, n, now);
    if (done > 0 && saved) tell_saved(l, target, ids);
    cJSON_Delete(ids);
    if (done > 0) cJSON_DeleteItemFromObjectCaseSensitive(l, TELL);
    if (!done) tell.waited = now;
    else {
      tell.at = i;
      tell.warm[0] = 0;
      store_touch_lazy();
    }
    return;
  }
  if (tell.sent) SB_DEBUG_LOG("[wetrakr-tell] sent to WeTrakr: %d film(s) and episode(s)\n", tell.sent);
  tell.on = tell.at = tell.sent = 0;
}
#define UNTOLD_MAX 60
/* The same for My List: saved here, not begun, and not in Planning (from before, or taken out of it there) */
static void unplanned_log(void) {
  static unsigned long long told;
  unsigned long long sum = 1469598103934665603ull;
  if (!wetrakr_tracking_list()) return;
  for (int say = 0; say < 2; say++) {
    cJSON *l;
    int n = 0;
    cJSON_ArrayForEach(l, lib_all()) {
      const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
      const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
      int movie = !strcmp(type, "movie");
      if ((!movie && strcmp(type, "series")) || js_bool(l, "removed", 1) || js_num(s, "timeOffset", 0) > 0 ||
          cJSON_GetObjectItemCaseSensitive(l, TELL) || lib_wetrakr_planning_wanted(l) || plays_at_wetrakr(s) ||
          (movie ? lib_movie_watched(l) : series_begun(l))) continue;
      cJSON *ids = history_wetrakr_ids(type, id);
      const char *at = ids ? wetrakr_tracking_status(type, ids) : NULL;
      cJSON_Delete(ids);
      if (!at || strcmp(at, "none")) continue;
      n++;
      if (!say) sum = (sum ^ id_hash(type, id)) * 1099511628211ull;
      else if (n <= UNTOLD_MAX)
        fprintf(stderr, "[wetrakr-untold]   %.80s (%s, %s), saved %.10s\n", js_str(l, "name", "-"), id,
                movie ? "film" : "series", js_str(l, "_ctime", "-"));
    }
    if (say || sum == told) break;
    told = sum;
    fprintf(stderr, "[wetrakr-untold] saved here, not begun, and not in Planning when it was last read: %d title(s)\n", n);
  }
}
/* The debug log: what is watched here and not at WeTrakr, from before its marks were passed on. Nothing is sent */
int lib_wetrakr_untold_log(void) {
  static unsigned long long told;
  unsigned long long sum = 1469598103934665603ull;
  int films = 0, series = 0;
  if (tell_since() <= 0) return 0;
  if (!resolver_ready()) return -1; /* (titles saved under two ids would be named) */
  unplanned_log();
  for (int say = 0; say < 2; say++) {
    cJSON *l;
    films = series = 0;
    cJSON_ArrayForEach(l, lib_all()) {
      const char *type = js_str(l, "type", ""), *id = js_str(l, "_id", "");
      const cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state"), *e;
      int movie = !strcmp(type, "movie"), here = 0, there = 0;
      if ((!movie && strcmp(type, "series")) || cJSON_GetObjectItemCaseSensitive(l, TELL)) continue;
      if (movie) here = lib_movie_watched(l), there = plays_there(l, "movie");
      else {
        const cJSON *nv = acct_is_nuvio() ? js_arr(s, "nvEps") : NULL;
        here = nv ? cJSON_GetArraySize(nv) : sb_watched_bits_count(js_str(s, "watched", ""));
        cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(s, "wetrakrOwnership"))
          there += cJSON_IsObject(e) && !strncmp(e->string, "episode:", 8) && (!nv || strncmp(e->string, "episode:0:", 10)) &&
                   (cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(e, "play_ids")) > 0 || js_num(e, "unmapped", 0) > 0);
      }
      if (here <= there) continue;
      if (movie ? there > 0 : 0) continue;
      cJSON *ids = there ? NULL : history_wetrakr_ids(type, id);
      cJSON *target = ids ? tell_target(l, ids) : NULL;
      cJSON_Delete(ids);
      if (target && target != l && plays_at_wetrakr(cJSON_GetObjectItemCaseSensitive(target, "state"))) continue;
      if (movie) films++;
      else series++;
      if (!say) sum = (sum ^ id_hash(type, id) ^ (unsigned)(here - there)) * 1099511628211ull;
      else if (films + series <= UNTOLD_MAX && movie)
        fprintf(stderr, "[wetrakr-untold]   %.80s (%s, film), watched %.10s\n", js_str(l, "name", "-"), id,
                js_str(s, "lastWatched", "-"));
      else if (films + series <= UNTOLD_MAX)
        fprintf(stderr, "[wetrakr-untold]   %.80s (%s, series): %d episode(s) here, %d there\n", js_str(l, "name", "-"), id,
                here, there);
    }
    if (say || sum == told) break; /* (once, until it is another list) */
    told = sum;
    fprintf(stderr, "[wetrakr-untold] watched here and not at WeTrakr when it was last read: %d film(s), %d series\n", films, series);
  }
  return films + series;
}
