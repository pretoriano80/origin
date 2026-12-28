#include "core/wetrakr_history_resolver.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RESOLVER_MIN_CAP 128u
#define RESOLVER_MAX_ID 192u

typedef struct {
  char *key;
  char *origin_id;
  unsigned char ambiguous;
  unsigned char is_series;
  unsigned char hidden; /* not in My List: gives way to a title that is */
} ResolverSlot;

struct WetrakrHistoryResolver {
  ResolverSlot *slots;
  size_t cap;
  size_t used;
  size_t items;
  size_t max_items;
};

static uint64_t hash_key(const char *s) {
  uint64_t h = UINT64_C(1469598103934665603);
  while (*s) { h ^= (unsigned char)*s++; h *= UINT64_C(1099511628211); }
  return h;
}

static int valid_component(const char *s) {
  if (!s || !*s || strlen(s) >= RESOLVER_MAX_ID) return 0;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++)
    if (*p <= 0x20 || *p == 0x7f || *p == '/' || *p == '\\') return 0;
  return 1;
}

static int normalize_id(const char *kind, const cJSON *value, char *out, size_t cap) {
  const char *raw = cJSON_GetStringValue(value);
  char number[32];
  if (!raw && cJSON_IsNumber(value)) {
    double d = value->valuedouble;
    if (d < 0 || d > 9007199254740991.0 || d != (double)(uint64_t)d) return 0;
    snprintf(number, sizeof number, "%.0f", d);
    raw = number;
  }
  if (!valid_component(raw)) return 0;
  if (!strcmp(kind, "imdb")) {
    if (strncmp(raw, "tt", 2) || strlen(raw) < 3) return 0;
    for (const char *p = raw + 2; *p; p++) if (*p < '0' || *p > '9') return 0;
    return snprintf(out, cap, "%s", raw) > 0 && strlen(raw) < cap;
  }
  if (!strcmp(kind, "tmdb") || !strcmp(kind, "tvdb") || !strcmp(kind, "trakt") ||
      !strcmp(kind, "simkl") || !strcmp(kind, "mal") || !strcmp(kind, "myanimelist") ||
      !strcmp(kind, "anilist") || !strcmp(kind, "kitsu") || !strcmp(kind, "anidb") ||
      !strcmp(kind, "tvrage")) {
    const char *prefix = !strcmp(kind, "myanimelist") ? "mal" : kind;
    const char *digits = raw;
    size_t plen = strlen(prefix);
    if (!strncmp(raw, prefix, plen) && raw[plen] == ':') digits = raw + plen + 1;
    if (!*digits) return 0;
    for (const char *p = digits; *p; p++) if (*p < '0' || *p > '9') return 0;
    int n = snprintf(out, cap, "%s:%s", prefix, digits);
    return n > 0 && (size_t)n < cap;
  }
  if (!strcmp(kind, "letterboxd")) {
    int n = snprintf(out, cap, "letterboxd:%s", raw);
    return n > 0 && (size_t)n < cap;
  }
  return 0;
}

static int resolver_rehash(WetrakrHistoryResolver *r, size_t cap) {
  ResolverSlot *next = calloc(cap, sizeof *next);
  if (!next) return 0;
  ResolverSlot *old = r->slots;
  size_t old_cap = r->cap;
  r->slots = next;
  r->cap = cap;
  r->used = 0;
  for (size_t i = 0; i < old_cap; i++) if (old[i].key) {
    size_t at = (size_t)hash_key(old[i].key) & (cap - 1);
    while (next[at].key) at = (at + 1) & (cap - 1);
    next[at] = old[i];
    r->used++;
  }
  free(old);
  return 1;
}

static int slot_insert(WetrakrHistoryResolver *r, const char *key, const char *origin_id, int is_series, int hidden) {
  char typed_key[RESOLVER_MAX_ID + 4];
  int typed_len = snprintf(typed_key, sizeof typed_key, "%c:%s", is_series ? 's' : 'm', key);
  if (typed_len <= 0 || (size_t)typed_len >= sizeof typed_key) return 0;
  if ((r->used + 1) * 10 >= r->cap * 7) {
    if (r->cap > SIZE_MAX / 2 || !resolver_rehash(r, r->cap * 2)) return 0;
  }
  size_t at = (size_t)hash_key(typed_key) & (r->cap - 1);
  while (r->slots[at].key) {
    if (!strcmp(r->slots[at].key, typed_key)) {
      ResolverSlot *slot = &r->slots[at];
      if (!strcmp(slot->origin_id, origin_id)) {
        if (!hidden) slot->hidden = 0;
      } else if (!hidden && slot->hidden) {
        char *id = strdup(origin_id);
        if (!id) return 0;
        free(slot->origin_id);
        slot->origin_id = id;
        slot->hidden = 0;
      } else if (!hidden) slot->ambiguous = 1;
      return 1;
    }
    at = (at + 1) & (r->cap - 1);
  }
  char *k = strdup(typed_key), *id = strdup(origin_id);
  if (!k || !id) { free(k); free(id); return 0; }
  r->slots[at].key = k;
  r->slots[at].origin_id = id;
  r->slots[at].is_series = (unsigned char)is_series;
  r->slots[at].hidden = (unsigned char)hidden;
  r->used++;
  return 1;
}

static int add_library_id(WetrakrHistoryResolver *r, const char *origin_id, int is_series, int hidden) {
  if (!valid_component(origin_id)) return 1;
  if (!slot_insert(r, origin_id, origin_id, is_series, hidden)) return 0;
  /* Stremio catalogue IDs commonly use these prefixes. Index the canonical
   * external spelling as well as the literal key. */
  if (!strncmp(origin_id, "tmdb:", 5) && !slot_insert(r, origin_id + 5, origin_id, is_series, hidden)) return 0;
  if (!strncmp(origin_id, "tvdb:", 5) && !slot_insert(r, origin_id + 5, origin_id, is_series, hidden)) return 0;
  if (!strncmp(origin_id, "trakt:", 6) && !slot_insert(r, origin_id + 6, origin_id, is_series, hidden)) return 0;
  if (!strncmp(origin_id, "kitsu:", 6) && !slot_insert(r, origin_id + 6, origin_id, is_series, hidden)) return 0;
  return 1;
}

WetrakrHistoryResolver *wetrakr_history_resolver_new_empty(size_t max_items) {
  if (!max_items || max_items > 100000u) return NULL;
  WetrakrHistoryResolver *r = calloc(1, sizeof *r);
  if (!r) return NULL;
  r->slots = calloc(RESOLVER_MIN_CAP, sizeof *r->slots);
  if (!r->slots) { free(r); return NULL; }
  r->cap = RESOLVER_MIN_CAP;
  r->max_items = max_items;
  return r;
}

int wetrakr_history_resolver_add_library_item(WetrakrHistoryResolver *r,
                                               const char *origin_id,
                                               const char *origin_type,
                                               const cJSON *ids, int hidden) {
  if (!r || !origin_type || (strcmp(origin_type, "movie") && strcmp(origin_type, "series")))
    return 0;
  if (!valid_component(origin_id))
    return 1; /* no history names such an id: left out, the others are matched */
  int is_series = !strcmp(origin_type, "series");
  if (r->items >= r->max_items) return 0;
  if (!add_library_id(r, origin_id, is_series, hidden)) return 0;
  const cJSON *id_value;
  cJSON_ArrayForEach(id_value, ids) {
    char normalized[RESOLVER_MAX_ID];
    if (id_value->string && normalize_id(id_value->string, id_value, normalized, sizeof normalized) &&
        !slot_insert(r, normalized, origin_id, is_series, hidden)) return 0;
  }
  r->items++;
  return 1;
}

WetrakrHistoryResolver *wetrakr_history_resolver_new(const cJSON *library, size_t max_items) {
  if (!cJSON_IsObject(library)) return NULL;
  WetrakrHistoryResolver *r = wetrakr_history_resolver_new_empty(max_items);
  if (!r) return NULL;
  const cJSON *item;
  cJSON_ArrayForEach(item, library) {
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "type"));
    if (!type || (strcmp(type, "movie") && strcmp(type, "series"))) continue;
    if (!item->string || !wetrakr_history_resolver_add_library_item(
          r, item->string, type, cJSON_GetObjectItemCaseSensitive(item, "ids"),
          cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "removed")))) goto fail;
  }
  return r;
fail:
  wetrakr_history_resolver_free(r);
  return NULL;
}

void wetrakr_history_resolver_free(WetrakrHistoryResolver *r) {
  if (!r) return;
  for (size_t i = 0; i < r->cap; i++) {
    free(r->slots[i].key);
    free(r->slots[i].origin_id);
  }
  free(r->slots);
  free(r);
}

size_t wetrakr_history_resolver_items(const WetrakrHistoryResolver *r) { return r ? r->items : 0; }

int wetrakr_history_resolver_add_alias(WetrakrHistoryResolver *r, const char *remote_type,
                                        const char *kind, const cJSON *value,
                                        const char *origin_id, int hidden) {
  if (!r || !remote_type || !kind || !origin_id) return 0;
  int is_series = !strcmp(remote_type, "show") || !strcmp(remote_type, "series");
  if (!is_series && strcmp(remote_type, "movie")) return 0;
  char normalized[RESOLVER_MAX_ID];
  if (!valid_component(origin_id) || !normalize_id(kind, value, normalized, sizeof normalized))
    return 1; /* ("tt123:1:2", an addon's own "tt...") not an id of that kind: nothing to match it by */
  return slot_insert(r, normalized, origin_id, is_series, hidden);
}

static const ResolverSlot *slot_find(const WetrakrHistoryResolver *r, const char *key, int is_series) {
  if (!r || !key || !*key) return NULL;
  char typed_key[RESOLVER_MAX_ID + 4];
  int typed_len = snprintf(typed_key, sizeof typed_key, "%c:%s", is_series ? 's' : 'm', key);
  if (typed_len <= 0 || (size_t)typed_len >= sizeof typed_key) return NULL;
  size_t at = (size_t)hash_key(typed_key) & (r->cap - 1);
  while (r->slots[at].key) {
    if (!strcmp(r->slots[at].key, typed_key)) return &r->slots[at];
    at = (at + 1) & (r->cap - 1);
  }
  return NULL;
}

int wetrakr_history_resolver_resolve(const WetrakrHistoryResolver *r,
                                     const char *remote_type, const cJSON *remote_ids,
                                     char *origin_id, size_t origin_id_cap) {
  if (!r || !remote_type || !origin_id || !origin_id_cap || !cJSON_IsObject(remote_ids))
    return WETRAKR_RESOLVE_INVALID;
  int want_movie = !strcmp(remote_type, "movie");
  if (!want_movie && strcmp(remote_type, "show") && strcmp(remote_type, "series"))
    return WETRAKR_RESOLVE_INVALID;
  const char *chosen = NULL;
  int usable = 0, chosen_hidden = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, remote_ids) {
    if (!v->string) continue;
    char normalized[RESOLVER_MAX_ID];
    if (!normalize_id(v->string, v, normalized, sizeof normalized)) continue;
    usable++;
    const ResolverSlot *slot = slot_find(r, normalized, !want_movie);
    if (!slot) continue;
    if (slot->is_series != (unsigned char)!want_movie) continue;
    if (slot->ambiguous) return WETRAKR_RESOLVE_AMBIGUOUS;
    if (chosen && strcmp(chosen, slot->origin_id)) {
      if (slot->hidden) continue;
      if (!chosen_hidden) return WETRAKR_RESOLVE_AMBIGUOUS;
    }
    chosen = slot->origin_id;
    chosen_hidden = slot->hidden;
  }
  if (!usable || !chosen) return WETRAKR_RESOLVE_MISSING;
  const ResolverSlot *direct = slot_find(r, chosen, !want_movie);
  (void)direct;
  if (strlen(chosen) >= origin_id_cap) return WETRAKR_RESOLVE_INVALID;
  strcpy(origin_id, chosen);
  return WETRAKR_RESOLVE_FOUND;
}
