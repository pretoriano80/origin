#include "core/wetrakr_history_model.h"
#include "core/wetrakr_sync_state.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>

#define SEEN_MIN_CAP 64u
#define INDEX_MIN_CAP 64u
#define HISTORY_SCHEMA 1

typedef struct { char *key; cJSON *value; unsigned char state; } IndexSlot;
typedef struct { IndexSlot *slots; size_t cap, used, tombstones; } ObjIndex;
typedef struct { char *key; unsigned char state; } SeenSlot;
struct WetrakrHistorySeen { SeenSlot *slots; size_t cap, used, tombstones; };
struct WetrakrHistoryModel {
  cJSON *root;
  ObjIndex movies, episodes, shows, seasons, play_ledger;
};

static const cJSON *get(const cJSON *o, const char *k) {
  return cJSON_GetObjectItemCaseSensitive(o, k);
}
static uint64_t hash_string(const char *s) {
  uint64_t h = UINT64_C(1469598103934665603);
  while (*s) { h ^= (unsigned char)*s++; h *= UINT64_C(1099511628211); }
  return h;
}
static int positive_id(const cJSON *o, const char *k, int64_t *out) {
  const cJSON *v = get(o, k);
  if (cJSON_IsNumber(v)) {
    if (v->valuedouble < 1 || v->valuedouble > 9007199254740991.0 ||
        v->valuedouble != (double)(int64_t)v->valuedouble) return 0;
    if (out) *out = (int64_t)v->valuedouble;
    return 1;
  }
  if (cJSON_IsString(v) && v->valuestring && *v->valuestring) {
    long long value = 0;
    for (const unsigned char *p = (const unsigned char *)v->valuestring; *p; p++) {
      if (*p < '0' || *p > '9' || value > (9007199254740991LL - (*p - '0')) / 10) return 0;
      value = value * 10 + (*p - '0');
    }
    if (value <= 0) return 0;
    if (out) *out = (int64_t)value;
    return 1;
  }
  return 0;
}
static int nonnegative_int(const cJSON *o, const char *k, int *out) {
  const cJSON *v = get(o, k);
  if (!cJSON_IsNumber(v) || v->valuedouble < 0 || v->valuedouble > INT_MAX ||
      v->valuedouble != (double)(int)v->valuedouble) return 0;
  if (out) *out = (int)v->valuedouble;
  return 1;
}
static int valid_play_id(const char *s) {
  if (!s || !*s || strlen(s) >= 128) return 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if (*p < 0x21 || *p == 0x7f) return 0;
  return 1;
}

/* ---- exact temporary play-id set ------------------------------------------------------------ */
static int seen_resize(WetrakrHistorySeen *s, size_t cap) {
  SeenSlot *old = s->slots; size_t oldcap = s->cap;
  SeenSlot *next = calloc(cap, sizeof *next);
  if (!next) return 0;
  s->slots = next; s->cap = cap; s->used = 0; s->tombstones = 0;
  for (size_t i = 0; i < oldcap; i++) if (old[i].state == 1) {
    size_t at = (size_t)hash_string(old[i].key) & (cap - 1);
    while (next[at].state == 1) at = (at + 1) & (cap - 1);
    next[at] = old[i]; s->used++;
  }
  free(old); return 1;
}
WetrakrHistorySeen *wetrakr_history_seen_new(size_t expected) {
  if (expected > SIZE_MAX / 2) return NULL;
  WetrakrHistorySeen *s = calloc(1, sizeof *s);
  if (!s) return NULL;
  size_t cap = SEEN_MIN_CAP, want = expected * 2;
  while (cap < want && cap <= SIZE_MAX / 2) cap <<= 1;
  if (!seen_resize(s, cap)) { free(s); return NULL; }
  return s;
}
void wetrakr_history_seen_free(WetrakrHistorySeen *s) {
  if (!s) return;
  for (size_t i = 0; i < s->cap; i++) if (s->slots[i].state == 1) free(s->slots[i].key);
  free(s->slots); free(s);
}
static size_t seen_find(const WetrakrHistorySeen *s, const char *id, int *found) {
  size_t at = (size_t)hash_string(id) & (s->cap - 1), tomb = SIZE_MAX;
  for (;;) {
    const SeenSlot *slot = &s->slots[at];
    if (!slot->state) { *found = 0; return tomb != SIZE_MAX ? tomb : at; }
    if (slot->state == 2) { if (tomb == SIZE_MAX) tomb = at; }
    else if (!strcmp(slot->key, id)) { *found = 1; return at; }
    at = (at + 1) & (s->cap - 1);
  }
}
int wetrakr_history_seen_add(WetrakrHistorySeen *s, const char *id) {
  if (!s || !valid_play_id(id)) return -1;
  if ((s->used + s->tombstones + 1) * 10 >= s->cap * 7) {
    if (s->cap > SIZE_MAX / 2 || !seen_resize(s, s->cap * 2)) return -1;
  }
  int found = 0; size_t at = seen_find(s, id, &found);
  if (found) return 0;
  char *copy = strdup(id);
  if (!copy) return -1;
  if (s->slots[at].state == 2) s->tombstones--;
  s->slots[at].key = copy; s->slots[at].state = 1; s->used++;
  return 1;
}
int wetrakr_history_seen_remove(WetrakrHistorySeen *s, const char *id) {
  if (!s || !valid_play_id(id)) return -1;
  int found = 0; size_t at = seen_find(s, id, &found);
  if (!found) return 0;
  free(s->slots[at].key); s->slots[at].key = NULL;
  s->slots[at].state = 2; s->used--; s->tombstones++;
  if (s->cap > SEEN_MIN_CAP && s->used * 8 < s->cap) (void)seen_resize(s, s->cap / 2);
  return 1;
}
size_t wetrakr_history_seen_count(const WetrakrHistorySeen *s) {
  return s ? s->used : 0;
}
cJSON *wetrakr_history_seen_to_json(const WetrakrHistorySeen *s) {
  if (!s) return NULL;
  cJSON *a = cJSON_CreateArray();
  if (!a) return NULL;
  for (size_t i = 0; i < s->cap; i++) if (s->slots[i].state == 1) {
    cJSON *v = cJSON_CreateString(s->slots[i].key);
    if (!v || !cJSON_AddItemToArray(a, v)) { cJSON_Delete(v); cJSON_Delete(a); return NULL; }
  }
  return a;
}
WetrakrHistorySeen *wetrakr_history_seen_from_json(const cJSON *json) {
  if (!cJSON_IsArray(json)) return NULL;
  int n = cJSON_GetArraySize(json);
  if (n < 0 || (size_t)n > SIZE_MAX / 2) return NULL;
  WetrakrHistorySeen *s = wetrakr_history_seen_new((size_t)n);
  if (!s) return NULL;
  const cJSON *v;
  cJSON_ArrayForEach(v, json) {
    if (!cJSON_IsString(v) || !valid_play_id(v->valuestring) ||
        wetrakr_history_seen_add(s, v->valuestring) != 1) {
      wetrakr_history_seen_free(s);
      return NULL;
    }
  }
  return s;
}

/* ---- per-map hash indexes ------------------------------------------------------------------- */
static void index_free(ObjIndex *idx) {
  if (!idx) return;
  for (size_t i = 0; i < idx->cap; i++)
    if (idx->slots[i].state == 1) free(idx->slots[i].key);
  free(idx->slots);
  memset(idx, 0, sizeof *idx);
}
static int index_init(ObjIndex *idx, size_t expected) {
  size_t cap = INDEX_MIN_CAP;
  if (expected > SIZE_MAX / 2) return 0;
  size_t want = expected * 2;
  while (cap < want && cap <= SIZE_MAX / 2) cap <<= 1;
  idx->slots = calloc(cap, sizeof *idx->slots);
  if (!idx->slots) return 0;
  idx->cap = cap; idx->used = 0; return 1;
}
static cJSON *index_get(const ObjIndex *idx, const char *key) {
  if (!idx || !idx->cap || !key) return NULL;
  size_t at = (size_t)hash_string(key) & (idx->cap - 1);
  for (;;) {
    const IndexSlot *slot = &idx->slots[at];
    if (!slot->state) return NULL;
    if (slot->state == 1 && slot->key && !strcmp(slot->key, key)) return slot->value;
    at = (at + 1) & (idx->cap - 1);
  }
}
static int index_rehash(ObjIndex *idx, size_t cap) {
  IndexSlot *old = idx->slots; size_t oldcap = idx->cap;
  IndexSlot *next = calloc(cap, sizeof *next);
  if (!next) return 0;
  idx->slots = next; idx->cap = cap; idx->used = 0; idx->tombstones = 0;
  for (size_t i = 0; i < oldcap; i++) if (old[i].state == 1 && old[i].key) {
    size_t at = (size_t)hash_string(old[i].key) & (cap - 1);
    while (next[at].state == 1) at = (at + 1) & (cap - 1);
    next[at] = old[i]; idx->used++;
  }
  free(old); return 1;
}
static int index_put(ObjIndex *idx, const char *key, cJSON *value) {
  if (!idx || !idx->cap || !key || !value) return 0;
  if ((idx->used + idx->tombstones + 1) * 10 >= idx->cap * 7) {
    if (idx->cap > SIZE_MAX / 2 || !index_rehash(idx, idx->cap * 2)) return 0;
  }
  size_t at = (size_t)hash_string(key) & (idx->cap - 1), tomb = SIZE_MAX;
  for (;;) {
    IndexSlot *slot = &idx->slots[at];
    if (!slot->state) {
      if (tomb != SIZE_MAX) { at = tomb; slot = &idx->slots[at]; idx->tombstones--; }
      char *copy = strdup(key);
      if (!copy) return 0;
      slot->key = copy; slot->value = value; slot->state = 1; idx->used++; return 1;
    }
    if (slot->state == 2) { if (tomb == SIZE_MAX) tomb = at; }
    else if (slot->key && !strcmp(slot->key, key)) { slot->value = value; return 1; }
    at = (at + 1) & (idx->cap - 1);
  }
}
static int index_remove(ObjIndex *idx, const char *key) {
  if (!idx || !idx->cap || !key) return 0;
  size_t at = (size_t)hash_string(key) & (idx->cap - 1);
  for (;;) {
    IndexSlot *slot = &idx->slots[at];
    if (!slot->state) return 0;
    if (slot->state == 1 && slot->key && !strcmp(slot->key, key)) {
      free(slot->key); slot->key = NULL; slot->value = NULL; slot->state = 2;
      idx->used--; idx->tombstones++;
      if (idx->tombstones > idx->used && idx->cap > INDEX_MIN_CAP)
        (void)index_rehash(idx, idx->cap);
      return 1;
    }
    at = (at + 1) & (idx->cap - 1);
  }
}
static int index_build(ObjIndex *idx, const cJSON *map) {
  size_t count = (size_t)cJSON_GetArraySize(map);
  if (!index_init(idx, count)) return 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, map)
    if (!r->string || !index_put(idx, r->string, (cJSON *)r)) return 0;
  return 1;
}

/* ---- model validation and lifecycle --------------------------------------------------------- */
static int valid_play_map(const cJSON *map, int episode) {
  if (!cJSON_IsObject(map)) return 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, map) {
    const cJSON *count = get(r, "play_count"), *latest = get(r, "latest_at"),
                *unknown = get(r, "latest_unknown"), *refresh = get(r, "needs_refresh");
    if (!r->string || !*r->string || !cJSON_IsObject(r) ||
        !cJSON_IsNumber(count) || count->valuedouble < 0 || count->valuedouble > INT_MAX ||
        count->valuedouble != (double)(int)count->valuedouble ||
        !cJSON_IsString(latest) || !latest->valuestring ||
        (latest->valuestring[0] && !wetrakr_sync_valid_iso8601(latest->valuestring)) ||
        !cJSON_IsBool(unknown) || !cJSON_IsBool(refresh) ||
        (get(r, "ids") && !cJSON_IsObject(get(r, "ids"))) ||
        (get(r, "show_ids") && !cJSON_IsObject(get(r, "show_ids"))) ||
        (get(r, "title") && !cJSON_IsString(get(r, "title")))) return 0;
    if (episode) {
      long long show = 0; int season, number; char tail = 0;
      if (sscanf(r->string, "%lld:%d:%d%c", &show, &season, &number, &tail) != 3 ||
          show < 1 || season < 0 || number < 1) return 0;
    } else {
      char *end = NULL; long long id = strtoll(r->string, &end, 10);
      if (end == r->string || *end || id < 1) return 0;
    }
  }
  return 1;
}
static int valid_membership_map(const cJSON *map, int season) {
  if (!cJSON_IsObject(map)) return 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, map) {
    if (!r->string || !*r->string || !cJSON_IsObject(r) || !cJSON_IsBool(get(r, "watched")) ||
        (get(r, "ids") && !cJSON_IsObject(get(r, "ids"))) ||
        (get(r, "title") && !cJSON_IsString(get(r, "title")))) return 0;
    if (season) {
      long long show = 0; int number = -1; char tail = 0;
      if (sscanf(r->string, "%lld:%d%c", &show, &number, &tail) != 2 || show < 1 || number < 0)
        return 0;
    } else {
      char *end = NULL; long long id = strtoll(r->string, &end, 10);
      if (end == r->string || *end || id < 1) return 0;
    }
  }
  return 1;
}
static int valid_play_ledger(const cJSON *ledger) {
  if (!cJSON_IsObject(ledger)) return 0;
  const cJSON *entry;
  cJSON_ArrayForEach(entry, ledger) {
    const char *kind = cJSON_GetStringValue(get(entry, "kind"));
    const char *target = cJSON_GetStringValue(get(entry, "target"));
    const cJSON *watched = get(entry, "watched_at"), *unknown = get(entry, "unknown");
    if (!entry->string || !valid_play_id(entry->string) || !cJSON_IsObject(entry) ||
        !kind || (strcmp(kind, "movie") && strcmp(kind, "episode")) || !target || !*target ||
        !cJSON_IsString(watched) || !watched->valuestring ||
        (watched->valuestring[0] && !wetrakr_sync_valid_iso8601(watched->valuestring)) ||
        !cJSON_IsBool(unknown)) return 0;
    if (!strcmp(kind, "movie")) {
      char *end = NULL; long long id = strtoll(target, &end, 10);
      if (end == target || *end || id < 1) return 0;
    } else {
      long long show = 0; int season = -1, episode = 0; char tail = 0;
      if (sscanf(target, "%lld:%d:%d%c", &show, &season, &episode, &tail) != 3 ||
          show < 1 || season < 0 || episode < 1) return 0;
    }
  }
  return 1;
}
int wetrakr_history_model_validate_json(const cJSON *json) {
  const cJSON *schema = get(json, "schema");
  return cJSON_IsObject(json) && cJSON_IsNumber(schema) && schema->valuedouble == HISTORY_SCHEMA &&
         valid_play_map(get(json, "movies"), 0) && valid_play_map(get(json, "episodes"), 1) &&
         valid_membership_map(get(json, "shows"), 0) && valid_membership_map(get(json, "seasons"), 1) &&
         (!get(json, "play_ledger") || valid_play_ledger(get(json, "play_ledger")));
}
WetrakrHistoryModel *wetrakr_history_model_from_json(cJSON *json) {
  if (!wetrakr_history_model_validate_json(json)) return NULL;
  WetrakrHistoryModel *m = calloc(1, sizeof *m);
  if (!m) return NULL;
  if (!get(json, "play_ledger")) {
    cJSON *ledger = cJSON_CreateObject();
    if (!ledger || !cJSON_AddItemToObject(json, "play_ledger", ledger)) {
      cJSON_Delete(ledger); free(m); return NULL;
    }
  }
  if (!index_build(&m->movies, get(json, "movies")) ||
      !index_build(&m->episodes, get(json, "episodes")) ||
      !index_build(&m->shows, get(json, "shows")) ||
      !index_build(&m->seasons, get(json, "seasons")) ||
      !index_build(&m->play_ledger, get(json, "play_ledger"))) {
    index_free(&m->movies); index_free(&m->episodes); index_free(&m->shows);
    index_free(&m->seasons); index_free(&m->play_ledger); free(m); return NULL;
  }
  m->root = json; return m;
}
WetrakrHistoryModel *wetrakr_history_model_new(void) {
  cJSON *json = cJSON_CreateObject();
  if (!json) return NULL;
  cJSON_AddNumberToObject(json, "schema", HISTORY_SCHEMA);
  cJSON_AddItemToObject(json, "movies", cJSON_CreateObject());
  cJSON_AddItemToObject(json, "episodes", cJSON_CreateObject());
  cJSON_AddItemToObject(json, "shows", cJSON_CreateObject());
  cJSON_AddItemToObject(json, "seasons", cJSON_CreateObject());
  cJSON_AddItemToObject(json, "play_ledger", cJSON_CreateObject());
  WetrakrHistoryModel *m = wetrakr_history_model_from_json(json);
  if (!m) cJSON_Delete(json);
  return m;
}
cJSON *wetrakr_history_model_to_json(const WetrakrHistoryModel *m) {
  return m ? cJSON_Duplicate(m->root, 1) : NULL;
}
void wetrakr_history_model_free(WetrakrHistoryModel *m) {
  if (!m) return;
  cJSON_Delete(m->root);
  index_free(&m->movies); index_free(&m->episodes); index_free(&m->shows); index_free(&m->seasons);
  index_free(&m->play_ledger);
  free(m);
}

/* ---- summary updates ------------------------------------------------------------------------ */
static int set_string(cJSON *o, const char *key, const char *value) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, key);
  return cJSON_AddStringToObject(o, key, value ? value : "") != NULL;
}
static int set_number(cJSON *o, const char *key, double value) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, key);
  return cJSON_AddNumberToObject(o, key, value) != NULL;
}
static int set_bool(cJSON *o, const char *key, int value) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, key);
  return cJSON_AddBoolToObject(o, key, value != 0) != NULL;
}
static int copy_ids_if_better(cJSON *record, const cJSON *ids, const char *field) {
  if (!cJSON_IsObject(ids) || cJSON_IsObject(get(record, field))) return 1;
  cJSON *copy = cJSON_Duplicate(ids, 1);
  if (!copy) return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(record, field);
  if (!cJSON_AddItemToObject(record, field, copy)) { cJSON_Delete(copy); return 0; }
  return 1;
}
static int stamp_later(const char *a, const char *b) {
  int64_t am, bm;
  if (!a || !*a) return 0;
  if (!b || !*b) return 1;
  return wetrakr_sync_iso8601_to_ms(a, &am) && wetrakr_sync_iso8601_to_ms(b, &bm) && am > bm;
}
static int stamp_equal(const char *a, const char *b) {
  int64_t am, bm;
  return a && b && *a && *b && wetrakr_sync_iso8601_to_ms(a, &am) &&
         wetrakr_sync_iso8601_to_ms(b, &bm) && am == bm;
}
static cJSON *index_get_or_add(WetrakrHistoryModel *m, ObjIndex *idx,
                               const char *map_name, const char *key) {
  cJSON *r = index_get(idx, key);
  if (r) return r;
  cJSON *map = (cJSON *)get(m->root, map_name);
  if (!map) return NULL;
  r = cJSON_CreateObject();
  if (!r || !cJSON_AddItemToObject(map, key, r)) { cJSON_Delete(r); return NULL; }
  if (!index_put(idx, r->string, r)) { cJSON_DeleteItemFromObjectCaseSensitive(map, key); return NULL; }
  return r;
}
static cJSON *play_record(WetrakrHistoryModel *m, int episode, int64_t id,
                          int64_t show_id, int season, int number,
                          const cJSON *ids, const cJSON *show_ids,
                          const char *title, char *key, size_t keycap) {
  int n = episode ? snprintf(key, keycap, "%lld:%d:%d", (long long)show_id, season, number)
                  : snprintf(key, keycap, "%lld", (long long)id);
  if (n <= 0 || (size_t)n >= keycap) return NULL;
  ObjIndex *idx = episode ? &m->episodes : &m->movies;
  cJSON *r = index_get_or_add(m, idx, episode ? "episodes" : "movies", key);
  if (!r) return NULL;
  if (!get(r, "play_count")) {
    if (!cJSON_AddNumberToObject(r, "play_count", 0) ||
        !cJSON_AddStringToObject(r, "latest_at", "") ||
        !cJSON_AddBoolToObject(r, "latest_unknown", 0) ||
        !cJSON_AddBoolToObject(r, "needs_refresh", 0)) return NULL;
  }
  if (!copy_ids_if_better(r, ids, "ids") || !copy_ids_if_better(r, show_ids, "show_ids")) return NULL;
  if (title && *title && !cJSON_IsString(get(r, "title")) && !cJSON_AddStringToObject(r, "title", title)) return NULL;
  return r;
}
static int play_apply(cJSON *record, const char *status, const char *watched_at, int unknown) {
  const cJSON *countv = get(record, "play_count");
  int64_t count = cJSON_IsNumber(countv) && countv->valuedouble >= 0 && countv->valuedouble <= INT_MAX
                      ? (int64_t)countv->valuedouble : 0;
  const char *latest_value = cJSON_GetStringValue(get(record, "latest_at"));
  char latest_copy[WETRAKR_SYNC_STAMP_CAP] = "";
  if (latest_value && strlen(latest_value) < sizeof latest_copy)
    memcpy(latest_copy, latest_value, strlen(latest_value) + 1);
  const char *latest = latest_copy;
  int latest_unknown = cJSON_IsTrue(get(record, "latest_unknown"));
  int needs = cJSON_IsTrue(get(record, "needs_refresh"));
  if (!strcmp(status, "added")) {
    if (count < INT_MAX) count++;
    if (!unknown && watched_at && stamp_later(watched_at, latest)) { latest = watched_at; latest_unknown = 0; }
    else if ((!latest[0] || latest_unknown) && unknown) latest_unknown = 1;
  } else if (!strcmp(status, "updated")) {
    if (!unknown && watched_at) {
      if (stamp_later(watched_at, latest)) { latest = watched_at; latest_unknown = 0; }
      else needs = 1;
    } else needs = 1;
  } else if (!strcmp(status, "removed")) {
    if (count > 0) count--; else needs = 1;
    if (!watched_at || unknown || stamp_equal(watched_at, latest)) needs = 1;
    if (!count) { latest = ""; latest_unknown = 0; needs = 0; }
  } else return 0;
  return set_number(record, "play_count", (double)count) && set_string(record, "latest_at", latest) &&
         set_bool(record, "latest_unknown", latest_unknown) && set_bool(record, "needs_refresh", needs);
}

/* Durable per-play ledger. Summary counts alone cannot identify which exact
 * play a later Journal update/removal refers to. The ledger is persisted with
 * the model and keyed by WeTrakr play_id. */
static cJSON *ledger_root(WetrakrHistoryModel *m) {
  cJSON *ledger = (cJSON *)get(m->root, "play_ledger");
  if (!ledger) {
    ledger = cJSON_CreateObject();
    if (!ledger || !cJSON_AddItemToObject(m->root, "play_ledger", ledger)) {
      cJSON_Delete(ledger); return NULL;
    }
  }
  return ledger;
}
static cJSON *ledger_find(WetrakrHistoryModel *m, const char *play_id) {
  return m ? index_get(&m->play_ledger, play_id) : NULL;
}
static int ledger_store(WetrakrHistoryModel *m, const char *play_id, int episode,
                        const char *key, const char *watched_at, int unknown) {
  cJSON *ledger = ledger_root(m), *entry = cJSON_CreateObject();
  if (!ledger || !entry || !cJSON_AddStringToObject(entry, "kind", episode ? "episode" : "movie") ||
      !cJSON_AddStringToObject(entry, "target", key) ||
      !cJSON_AddStringToObject(entry, "watched_at", watched_at ? watched_at : "") ||
      !cJSON_AddBoolToObject(entry, "unknown", unknown)) {
    cJSON_Delete(entry); return 0;
  }
  /* Build the replacement completely before touching the old entry. A failed
   * allocation must not erase the only durable mapping for this play. */
  cJSON *old = ledger_find(m, play_id);
  int ok = 0;
  if (old) {
    /* Replace by pointer: cJSON_ReplaceItemInObject performs another linear
     * key scan and would restore quadratic bootstrap behaviour. The index owns
     * its key copy, so the JSON member key can safely be replaced as well. */
    entry->string = strdup(play_id);
    if (!entry->string) { cJSON_Delete(entry); return 0; }
    ok = cJSON_ReplaceItemViaPointer(ledger, old, entry);
  } else {
    ok = cJSON_AddItemToObject(ledger, play_id, entry);
  }
  if (!ok) { cJSON_Delete(entry); return 0; }
  cJSON *stored = entry;
  if (!stored || !index_put(&m->play_ledger, play_id, stored)) {
    /* The JSON write is valid but the accelerator could not be updated. Rebuild
     * it before returning; if allocation still fails, report failure and let
     * the caller discard/reload the model rather than use a stale pointer. */
    index_free(&m->play_ledger);
    if (!index_build(&m->play_ledger, ledger)) return 0;
  }
  return 1;
}
static int ledger_remove(WetrakrHistoryModel *m, const char *play_id) {
  cJSON *ledger = ledger_root(m);
  cJSON *entry = ledger ? ledger_find(m, play_id) : NULL;
  if (!entry || !index_remove(&m->play_ledger, play_id)) return 0;
  cJSON *detached = cJSON_DetachItemViaPointer(ledger, entry);
  if (!detached) {
    /* Restore the index if the JSON container unexpectedly rejected detach. */
    (void)index_put(&m->play_ledger, play_id, entry);
    return 0;
  }
  cJSON_Delete(detached);
  return 1;
}
static int ledger_apply_bootstrap(WetrakrHistoryModel *m, const char *play_id,
                                  int episode, const char *key,
                                  const char *watched_at, int unknown) {
  if (ledger_find(m, play_id)) return 0;
  return ledger_store(m, play_id, episode, key, watched_at, unknown);
}

/* Count exact ledger rows for one target. The aggregate can be reconciled
 * exactly from the ledger only when every summarized play has a ledger row.
 * This guard preserves compatibility with older snapshots that predate the
 * durable per-play ledger. */
static int ledger_target_count(const WetrakrHistoryModel *m, const char *kind,
                               const char *target, int *out) {
  const cJSON *ledger = m ? get(m->root, "play_ledger") : NULL;
  if (!cJSON_IsObject(ledger) || !kind || !target || !out) return 0;
  int count = 0;
  const cJSON *entry;
  cJSON_ArrayForEach(entry, ledger) {
    const char *entry_kind = cJSON_GetStringValue(get(entry, "kind"));
    const char *entry_target = cJSON_GetStringValue(get(entry, "target"));
    if (entry_kind && entry_target && !strcmp(entry_kind, kind) &&
        !strcmp(entry_target, target)) {
      if (count == INT_MAX) return 0;
      count++;
    }
  }
  *out = count;
  return 1;
}

/* Rebuild one aggregate from its exact play ledger after a play date changes
 * or a play is removed. This avoids exporting a stale latest_at after the
 * latest play was edited/deleted. It is only called when ledger count equals
 * the prior aggregate count, so legacy/unmapped plays are never discarded. */
static int ledger_recompute_record(WetrakrHistoryModel *m, const char *kind,
                                   const char *target, cJSON *record) {
  const cJSON *ledger = get(m->root, "play_ledger");
  if (!cJSON_IsObject(ledger) || !record) return 0;
  int count = 0, has_unknown = 0;
  const char *latest = "";
  const cJSON *entry;
  cJSON_ArrayForEach(entry, ledger) {
    const char *entry_kind = cJSON_GetStringValue(get(entry, "kind"));
    const char *entry_target = cJSON_GetStringValue(get(entry, "target"));
    if (!entry_kind || !entry_target || strcmp(entry_kind, kind) ||
        strcmp(entry_target, target)) continue;
    if (count == INT_MAX) return 0;
    count++;
    if (cJSON_IsTrue(get(entry, "unknown"))) {
      has_unknown = 1;
      continue;
    }
    const char *at = cJSON_GetStringValue(get(entry, "watched_at"));
    if (at && *at && stamp_later(at, latest)) latest = at;
  }
  return set_number(record, "play_count", count) &&
         set_string(record, "latest_at", latest) &&
         set_bool(record, "latest_unknown", !latest[0] && has_unknown) &&
         set_bool(record, "needs_refresh", 0);
}

static int ledger_target_is_complete(const WetrakrHistoryModel *m,
                                     const char *kind, const char *target,
                                     const cJSON *record) {
  const cJSON *count = get(record, "play_count");
  int ledger_count = 0;
  return cJSON_IsNumber(count) && count->valuedouble >= 0 &&
         count->valuedouble <= INT_MAX &&
         count->valuedouble == (double)(int)count->valuedouble &&
         ledger_target_count(m, kind, target, &ledger_count) &&
         ledger_count == (int)count->valuedouble;
}

WetrakrHistoryResult wetrakr_history_model_bootstrap_play(
    WetrakrHistoryModel *model, WetrakrHistorySeen *seen, const cJSON *row) {
  if (!model || !seen || !cJSON_IsObject(row)) return WETRAKR_HISTORY_INVALID;
  const cJSON *type = get(row, "type"), *watched = get(row, "watched_at"), *unknown = get(row, "watched_at_unknown");
  const char *play_id = cJSON_GetStringValue(get(row, "play_id"));
  int64_t id = 0, show_id = 0;
  if (!cJSON_IsString(type) || !type->valuestring || !valid_play_id(play_id) || !positive_id(row, "id", &id) ||
      (watched && (!cJSON_IsString(watched) || !wetrakr_sync_valid_iso8601(watched->valuestring))) ||
      (unknown && !cJSON_IsBool(unknown))) return WETRAKR_HISTORY_INVALID;
  int is_unknown = cJSON_IsTrue(unknown);
  if (!watched && !is_unknown) return WETRAKR_HISTORY_INVALID;
  int added = wetrakr_history_seen_add(seen, play_id);
  if (added < 0) return WETRAKR_HISTORY_INVALID;
  if (!added) return WETRAKR_HISTORY_DUPLICATE;
  char key[96]; cJSON *record = NULL;
  if (!strcmp(type->valuestring, "movie")) {
    record = play_record(model, 0, id, 0, 0, 0, get(row, "ids"), NULL,
                         cJSON_GetStringValue(get(row, "title")), key, sizeof key);
  } else if (!strcmp(type->valuestring, "episode")) {
    int season, number;
    if (positive_id(row, "show_id", &show_id) && nonnegative_int(row, "season_number", &season) &&
        nonnegative_int(row, "number", &number) && number > 0)
      record = play_record(model, 1, id, show_id, season, number, get(row, "ids"), get(row, "show_ids"),
                           cJSON_GetStringValue(get(row, "title")), key, sizeof key);
  } else {
    (void)wetrakr_history_seen_remove(seen, play_id);
    return WETRAKR_HISTORY_UNSUPPORTED;
  }
  if (!record) return WETRAKR_HISTORY_INVALID;
  if (!play_apply(record, "added", cJSON_GetStringValue(watched), is_unknown) ||
      !ledger_apply_bootstrap(model, play_id, !strcmp(type->valuestring, "episode"),
                              key, cJSON_GetStringValue(watched), is_unknown))
    return WETRAKR_HISTORY_INVALID;
  return WETRAKR_HISTORY_APPLIED;
}

static int membership_copy_show_ids(WetrakrHistoryModel *m, int64_t show_id,
                                    cJSON *season_record) {
  char show_key[32];
  snprintf(show_key, sizeof show_key, "%lld", (long long)show_id);
  const cJSON *show = index_get(&m->shows, show_key);
  const cJSON *ids = show ? get(show, "ids") : NULL;
  return !ids || copy_ids_if_better(season_record, ids, "show_ids");
}

static int membership_propagate_show_ids(WetrakrHistoryModel *m, int64_t show_id,
                                         const cJSON *ids) {
  if (!ids || !cJSON_IsObject(ids)) return 1;
  char prefix[40];
  int n = snprintf(prefix, sizeof prefix, "%lld:", (long long)show_id);
  if (n <= 0 || (size_t)n >= sizeof prefix) return 0;
  cJSON *seasons = (cJSON *)get(m->root, "seasons");
  cJSON *record;
  cJSON_ArrayForEach(record, seasons) {
    if (record->string && !strncmp(record->string, prefix, (size_t)n) &&
        !copy_ids_if_better(record, ids, "show_ids")) return 0;
  }
  return 1;
}

static int membership_apply(WetrakrHistoryModel *m, int season, int64_t id,
                            int64_t show_id, int season_number,
                            const cJSON *ids, const char *title, const char *status) {
  char key[80];
  int n = season ? snprintf(key, sizeof key, "%lld:%d", (long long)show_id, season_number)
                 : snprintf(key, sizeof key, "%lld", (long long)id);
  if (n <= 0 || (size_t)n >= sizeof key) return 0;
  ObjIndex *idx = season ? &m->seasons : &m->shows;
  cJSON *record = index_get_or_add(m, idx, season ? "seasons" : "shows", key);
  if (!record || !copy_ids_if_better(record, ids, "ids")) return 0;
  if (season && !membership_copy_show_ids(m, show_id, record)) return 0;
  if (title && *title && !cJSON_IsString(get(record, "title")) && !cJSON_AddStringToObject(record, "title", title)) return 0;
  if (!set_bool(record, "watched", !strcmp(status, "added"))) return 0;
  return season || !ids || membership_propagate_show_ids(m, id, ids);
}
WetrakrHistoryResult wetrakr_history_model_bootstrap_show(
    WetrakrHistoryModel *model, const cJSON *row) {
  int64_t id = 0;
  const cJSON *type = get(row, "type"), *ids = get(row, "ids");
  if (!model || !cJSON_IsObject(row) || !cJSON_IsString(type) ||
      strcmp(type->valuestring, "show") || !positive_id(row, "id", &id) ||
      (ids && !cJSON_IsObject(ids))) return WETRAKR_HISTORY_INVALID;
  return membership_apply(model, 0, id, 0, 0, ids,
                          cJSON_GetStringValue(get(row, "title")), "added")
             ? WETRAKR_HISTORY_APPLIED : WETRAKR_HISTORY_INVALID;
}

WetrakrHistoryResult wetrakr_history_model_apply_journal(
    WetrakrHistoryModel *model, WetrakrHistorySeen *seen,
    const WetrakrWatchedJournalEntry *event) {
  if (!model || !event || !event->entry_id || !event->status || !event->id) return WETRAKR_HISTORY_INVALID;
  if (event->kind == WETRAKR_WATCHED_SHOW_MEMBERSHIP)
    return membership_apply(model, 0, event->id, 0, 0, event->ids, event->title, event->status)
               ? WETRAKR_HISTORY_APPLIED : WETRAKR_HISTORY_INVALID;
  if (event->kind == WETRAKR_WATCHED_SEASON_MEMBERSHIP)
    return membership_apply(model, 1, 0, event->show_id, event->season_number,
                            event->ids, event->title, event->status)
               ? WETRAKR_HISTORY_APPLIED : WETRAKR_HISTORY_INVALID;
  if (event->kind != WETRAKR_WATCHED_MOVIE_PLAY && event->kind != WETRAKR_WATCHED_EPISODE_PLAY)
    return WETRAKR_HISTORY_UNSUPPORTED;
  int episode = event->kind == WETRAKR_WATCHED_EPISODE_PLAY;
  if (!event->play_id || !valid_play_id(event->play_id)) return WETRAKR_HISTORY_INVALID;
  cJSON *ledger_entry = ledger_find(model, event->play_id);
  const char *status = event->status;
  int seenResult = -1;
  if (seen) {
    if (!strcmp(status, "added")) {
      seenResult = wetrakr_history_seen_add(seen, event->play_id);
      if (seenResult == 0) return WETRAKR_HISTORY_DUPLICATE;
    } else if (!strcmp(status, "updated")) {
      seenResult = wetrakr_history_seen_add(seen, event->play_id);
    } else if (!strcmp(status, "removed")) {
      seenResult = wetrakr_history_seen_remove(seen, event->play_id);
    }
    if (seenResult < 0) return WETRAKR_HISTORY_INVALID;
  }
  if (!strcmp(status, "added") && ledger_entry) return WETRAKR_HISTORY_DUPLICATE;
  if (!strcmp(status, "updated") && !ledger_entry) {
    /* An update may be the first observed event for a play only when the
     * compact bootstrap did not contain it. Treat it as an addition. */
    status = "added";
  } else if (!strcmp(status, "updated") && ledger_entry) {
    /* A play's identity is immutable. Never apply an update to a different
     * title/episode just because the Journal row carries changed identifiers. */
    const char *old_kind = cJSON_GetStringValue(get(ledger_entry, "kind"));
    const char *old_target = cJSON_GetStringValue(get(ledger_entry, "target"));
    char expected[96];
    int n = episode ? snprintf(expected, sizeof expected, "%lld:%d:%d",
                               (long long)event->show_id, event->season_number,
                               event->episode_number)
                    : snprintf(expected, sizeof expected, "%lld", (long long)event->id);
    if (!old_kind || !old_target || n <= 0 || (size_t)n >= sizeof expected ||
        strcmp(old_kind, episode ? "episode" : "movie") || strcmp(old_target, expected))
      return WETRAKR_HISTORY_INVALID;
  }
  if (!strcmp(status, "removed")) {
    if (!ledger_entry) return WETRAKR_HISTORY_DUPLICATE;
    const char *kind_value = cJSON_GetStringValue(get(ledger_entry, "kind"));
    const char *target_value = cJSON_GetStringValue(get(ledger_entry, "target"));
    char kind[16], target[96];
    if (!kind_value || !target_value || strlen(kind_value) >= sizeof kind ||
        strlen(target_value) >= sizeof target) return WETRAKR_HISTORY_INVALID;
    snprintf(kind, sizeof kind, "%s", kind_value);
    snprintf(target, sizeof target, "%s", target_value);
    int is_episode = !strcmp(kind, "episode");
    char expected[96];
    int n = episode ? snprintf(expected, sizeof expected, "%lld:%d:%d",
                               (long long)event->show_id, event->season_number,
                               event->episode_number)
                    : snprintf(expected, sizeof expected, "%lld", (long long)event->id);
    if (n <= 0 || (size_t)n >= sizeof expected ||
        is_episode != episode || strcmp(target, expected))
      return WETRAKR_HISTORY_INVALID;
    ObjIndex *idx = is_episode ? &model->episodes : &model->movies;
    cJSON *record = index_get(idx, target);
    if (!record) return WETRAKR_HISTORY_INVALID;
    int ledger_complete = ledger_target_is_complete(model, kind, target, record);
    if (!ledger_remove(model, event->play_id)) return WETRAKR_HISTORY_INVALID;
    if (ledger_complete) {
      if (!ledger_recompute_record(model, kind, target, record)) return WETRAKR_HISTORY_INVALID;
    } else if (!play_apply(record, "removed", event->watched_at,
                           event->watched_at_unknown)) {
      return WETRAKR_HISTORY_INVALID;
    }
    return WETRAKR_HISTORY_APPLIED;
  }
  char key[96];
  int n = episode ? snprintf(key, sizeof key, "%lld:%d:%d", (long long)event->show_id,
                             event->season_number, event->episode_number)
                  : snprintf(key, sizeof key, "%lld", (long long)event->id);
  if (n <= 0 || (size_t)n >= sizeof key) return WETRAKR_HISTORY_INVALID;
  char show_key[32];
  snprintf(show_key, sizeof show_key, "%lld", (long long)event->show_id);
  const cJSON *show_record = episode ? index_get(&model->shows, show_key) : NULL;
  const cJSON *show_ids = show_record ? get(show_record, "ids") : NULL;
  cJSON *record = play_record(model, episode, event->id, event->show_id,
                              event->season_number, event->episode_number,
                              event->ids, show_ids, event->title, key, sizeof key);
  if (!record) return WETRAKR_HISTORY_INVALID;
  if (!strcmp(status, "updated") && !ledger_entry) status = "added";
  if (!strcmp(status, "updated") && ledger_entry &&
      ledger_target_is_complete(model, episode ? "episode" : "movie", key, record)) {
    if (!ledger_store(model, event->play_id, episode, key, event->watched_at,
                      event->watched_at_unknown) ||
        !ledger_recompute_record(model, episode ? "episode" : "movie", key, record))
      return WETRAKR_HISTORY_INVALID;
    return WETRAKR_HISTORY_APPLIED;
  }
  if (!play_apply(record, status, event->watched_at, event->watched_at_unknown))
    return WETRAKR_HISTORY_INVALID;
  return ledger_store(model, event->play_id, episode, key, event->watched_at,
                      event->watched_at_unknown) ? WETRAKR_HISTORY_APPLIED : WETRAKR_HISTORY_INVALID;
}

static const cJSON *known_show_ids(const WetrakrHistoryModel *m, const cJSON *episodes, const char *show_id) {
  const cJSON *ids = get(index_get(&m->shows, show_id), "ids"), *r;
  if (cJSON_IsObject(ids)) return ids;
  size_t n = strlen(show_id);
  cJSON_ArrayForEach(r, episodes)
    if (r->string && !strncmp(r->string, show_id, n) && r->string[n] == ':' && cJSON_IsObject(get(r, "show_ids")))
      return get(r, "show_ids");
  return NULL;
}
size_t wetrakr_history_model_fill_show_ids(WetrakrHistoryModel *m, size_t *filled) {
  size_t missing = 0, got = 0;
  cJSON *episodes = m ? (cJSON *)get(m->root, "episodes") : NULL, *r;
  char last[32] = "";
  const cJSON *ids = NULL;
  cJSON_ArrayForEach(r, episodes) {
    if (!r->string || cJSON_IsObject(get(r, "show_ids"))) continue;
    char show_id[32];
    size_t n = strcspn(r->string, ":");
    if (!n || n >= sizeof show_id) continue;
    memcpy(show_id, r->string, n);
    show_id[n] = 0;
    if (strcmp(show_id, last)) {
      ids = known_show_ids(m, episodes, show_id);
      memcpy(last, show_id, n + 1);
    }
    int watched = cJSON_GetNumberValue(get(r, "play_count")) > 0;
    if (ids && copy_ids_if_better(r, ids, "show_ids")) got += (size_t)watched;
    else missing += (size_t)watched;
  }
  if (filled) *filled = got;
  return missing;
}
int wetrakr_history_model_show_ids_row(WetrakrHistoryModel *m, const cJSON *row) {
  int64_t show_id = 0;
  int season, number;
  char key[96];
  const cJSON *ids = get(row, "show_ids");
  if (!m || !cJSON_IsObject(ids) || !ids->child || !positive_id(row, "show_id", &show_id) ||
      !nonnegative_int(row, "season_number", &season) || !nonnegative_int(row, "number", &number)) return 0;
  snprintf(key, sizeof key, "%lld:%d:%d", (long long)show_id, season, number);
  cJSON *record = index_get(&m->episodes, key);
  return record && !cJSON_IsObject(get(record, "show_ids")) && copy_ids_if_better(record, ids, "show_ids");
}

static const cJSON *lookup(const WetrakrHistoryModel *m, const ObjIndex *idx, const char *key) {
  return m ? index_get(idx, key) : NULL;
}
const cJSON *wetrakr_history_model_movie(const WetrakrHistoryModel *m, int64_t id) {
  char key[32]; snprintf(key, sizeof key, "%lld", (long long)id);
  return lookup(m, m ? &m->movies : NULL, key);
}
const cJSON *wetrakr_history_model_episode(const WetrakrHistoryModel *m, int64_t show_id, int season, int episode) {
  char key[80]; snprintf(key, sizeof key, "%lld:%d:%d", (long long)show_id, season, episode);
  return lookup(m, m ? &m->episodes : NULL, key);
}
const cJSON *wetrakr_history_model_show(const WetrakrHistoryModel *m, int64_t id) {
  char key[32]; snprintf(key, sizeof key, "%lld", (long long)id);
  return lookup(m, m ? &m->shows : NULL, key);
}
const cJSON *wetrakr_history_model_season(const WetrakrHistoryModel *m, int64_t show_id, int season) {
  char key[80]; snprintf(key, sizeof key, "%lld:%d", (long long)show_id, season);
  return lookup(m, m ? &m->seasons : NULL, key);
}
