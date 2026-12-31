#include "core/wetrakr_history_ownership.h"

#include <limits.h>
#include <string.h>

static const cJSON *get(const cJSON *o, const char *key) {
  return cJSON_GetObjectItemCaseSensitive((cJSON *)o, key);
}

int wetrakr_history_ownership_validate_ids(const cJSON *ids) {
  if (!cJSON_IsArray(ids)) return 0;
  const cJSON *id;
  cJSON_ArrayForEach(id, ids) {
    if (!cJSON_IsString(id) || !id->valuestring || !id->valuestring[0] ||
        strlen(id->valuestring) > 128) return 0;
    for (const cJSON *prior = ids->child; prior != id; prior = prior->next)
      if (cJSON_IsString(prior) && !strcmp(prior->valuestring, id->valuestring)) return 0;
  }
  return 1;
}

static cJSON *new_entry(const cJSON *ids, int unmapped, int local_base,
                        int known, int is_episode, int local_watched,
                        int suppress_remote) {
  cJSON *o = cJSON_CreateObject();
  cJSON *copy = cJSON_Duplicate(ids, 1);
  if (!o || !copy || !cJSON_AddItemToObject(o, "play_ids", copy)) {
    cJSON_Delete(copy); cJSON_Delete(o); return NULL;
  }
  if (!cJSON_AddNumberToObject(o, "unmapped", unmapped) ||
      !cJSON_AddNumberToObject(o, "local_base", local_base) ||
      !cJSON_AddBoolToObject(o, "known", known) ||
      !cJSON_AddBoolToObject(o, "episode", is_episode) ||
      !cJSON_AddBoolToObject(o, "local_watched", local_watched) ||
      !cJSON_AddBoolToObject(o, "suppress_remote", suppress_remote)) {
    cJSON_Delete(o); return NULL;
  }
  return o;
}

static int remote_count(const cJSON *ids, int unmapped, int *out) {
  int n = cJSON_GetArraySize(ids);
  if (!wetrakr_history_ownership_validate_ids(ids) || n < 0 || unmapped < 0 ||
      n > INT_MAX - unmapped) return 0;
  *out = n + unmapped;
  return 1;
}

/* The plays that were taken back are gone, and what is there now came after them: it counts */
static int only_newer(const cJSON *old_ids, const cJSON *ids) {
  const cJSON *a, *b;
  if (!cJSON_GetArraySize(old_ids) || !cJSON_GetArraySize(ids)) return 0;
  cJSON_ArrayForEach(a, old_ids) cJSON_ArrayForEach(b, ids) if (cJSON_Compare(a, b, 1)) return 0;
  return 1;
}

cJSON *wetrakr_history_ownership_movie_prepare(const cJSON *old_entry,
                                                int local_count,
                                                const cJSON *remote_play_ids,
                                                int remote_unmapped,
                                                int *merged_count,
                                                int *ownership_known) {
  int remote = 0;
  if (local_count < 0 || local_count > 1000000 || !merged_count || !ownership_known ||
      !remote_count(remote_play_ids, remote_unmapped, &remote) || remote > 1000000) return NULL;
  int base = 0, known = 0;
  if (old_entry) {
    const cJSON *old_ids = get(old_entry, "play_ids");
    const cJSON *old_base = get(old_entry, "local_base");
    const cJSON *old_known = get(old_entry, "known");
    const cJSON *old_unmapped = get(old_entry, "unmapped");
    if (!cJSON_IsObject(old_entry) || !wetrakr_history_ownership_validate_ids(old_ids) ||
        !cJSON_IsNumber(old_base) || !cJSON_IsBool(old_known) || !cJSON_IsNumber(old_unmapped) ||
        old_unmapped->valuedouble < 0 || old_unmapped->valuedouble > 1000000 ||
        old_unmapped->valuedouble != (double)(int)old_unmapped->valuedouble) return NULL;
    base = (int)old_base->valuedouble;
    known = cJSON_IsTrue(old_known);
    if (base < 0 || base > 1000000 || (double)base != old_base->valuedouble) return NULL;
  } else {
    /* On first import, overlapping local and remote aggregates have unknown
     * provenance. Use max() and refuse destructive reductions until an explicit
     * local action or a later unambiguous baseline resolves ownership. */
    int merged = local_count > remote ? local_count : remote;
    base = merged - remote;
    known = (local_count == 0 || remote == 0);
  }
  int suppress_remote = cJSON_IsTrue(get(old_entry, "suppress_remote")) &&
                        !only_newer(get(old_entry, "play_ids"), remote_play_ids);
  /* A positive local baseline and positive remote ledger may overlap (for
   * example, this device's own scrobble returned by WeTrakr). Without an exact
   * local-play correlation ID, retain max() and mark provenance ambiguous. */
  if (base > 0 && remote > 0) known = 0;
  if (suppress_remote) {
    *merged_count = base;
    if (!remote) suppress_remote = 0;
  } else if (!known) {
    int safe = local_count > remote ? local_count : remote;
    base = safe - remote;
    *merged_count = safe;
  } else {
    if (base > 1000000 - remote) return NULL;
    *merged_count = base + remote;
  }
  *ownership_known = known;
  return new_entry(remote_play_ids, remote_unmapped, base, known, 0, 0, suppress_remote);
}

cJSON *wetrakr_history_ownership_episode_prepare(const cJSON *old_entry,
                                                  int local_watched,
                                                  const cJSON *remote_play_ids,
                                                  int remote_unmapped,
                                                  int *merged_watched,
                                                  int *ownership_known) {
  if ((local_watched != 0 && local_watched != 1) || remote_unmapped < 0 ||
      !merged_watched || !ownership_known ||
      !wetrakr_history_ownership_validate_ids(remote_play_ids)) return NULL;
  int remote = cJSON_GetArraySize(remote_play_ids) > 0 || remote_unmapped > 0;
  int local_base = 0, known = 0;
  int suppress_remote = cJSON_IsTrue(get(old_entry, "suppress_remote")) &&
                        !only_newer(get(old_entry, "play_ids"), remote_play_ids);
  if (old_entry) {
    if (!cJSON_IsObject(old_entry) || !cJSON_IsBool(get(old_entry, "local_watched")) ||
        !cJSON_IsBool(get(old_entry, "known")) || !cJSON_IsBool(get(old_entry, "suppress_remote")) ||
        !wetrakr_history_ownership_validate_ids(get(old_entry, "play_ids"))) return NULL;
    local_base = cJSON_IsTrue(get(old_entry, "local_watched"));
    known = cJSON_IsTrue(get(old_entry, "known"));
  } else {
    local_base = local_watched;
    known = !(local_watched && remote);
  }
  if (suppress_remote) {
    *merged_watched = local_base;
    if (!remote) suppress_remote = 0; /* server has caught up with local unwatch */
  } else if (!known) {
    *merged_watched = local_watched || remote;
    /* Preserve uncertainty: never clear a potentially local-only watch. */
    local_base = *merged_watched && !remote;
  } else {
    *merged_watched = local_base || remote;
  }
  *ownership_known = known;
  return new_entry(remote_play_ids, remote_unmapped, local_base, known, 1, local_base,
                   suppress_remote);
}

cJSON *wetrakr_history_ownership_movie_local(const cJSON *old_entry, int local_count) {
  if (local_count < 0 || local_count > 1000000) return NULL;
  const cJSON *ids = get(old_entry, "play_ids");
  const cJSON *unmapped = get(old_entry, "unmapped");
  const cJSON *old_known = get(old_entry, "known");
  int u = cJSON_IsNumber(unmapped) ? (int)unmapped->valuedouble : 0;
  if (!cJSON_IsArray(ids) || !wetrakr_history_ownership_validate_ids(ids) || u < 0) return NULL;
  int remote = cJSON_GetArraySize(ids) + u;
  int known = local_count == 0 || remote == 0;
  if (cJSON_IsBool(old_known) && !cJSON_IsTrue(old_known) && local_count > 0 && remote > 0)
    known = 0;
  int base = local_count > remote ? local_count - remote : 0;
  return new_entry(ids, u, base, known, 0, 0, local_count == 0);
}

cJSON *wetrakr_history_ownership_episode_local(const cJSON *old_entry, int local_watched) {
  if (local_watched != 0 && local_watched != 1) return NULL;
  const cJSON *ids = get(old_entry, "play_ids");
  const cJSON *unmapped = get(old_entry, "unmapped");
  int remote_unmapped = cJSON_IsNumber(unmapped) ? (int)unmapped->valuedouble : 0;
  if (!cJSON_IsArray(ids) || !wetrakr_history_ownership_validate_ids(ids) ||
      remote_unmapped < 0 || remote_unmapped > 1000000) return NULL;
  return new_entry(ids, remote_unmapped, local_watched, 1, 1, local_watched, !local_watched);
}
