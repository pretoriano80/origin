#include "core/wetrakr_progress.h"
#include "core/wetrakr_sync_state.h"
#include <string.h>
#include <math.h>

static const cJSON *field(const cJSON *o, const char *name) {
  return cJSON_GetObjectItemCaseSensitive((cJSON *)o, name);
}
static int number_int(const cJSON *o, const char *name, int min, int max, int *out) {
  const cJSON *v = field(o, name);
  if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || v->valuedouble < min ||
      v->valuedouble > max || v->valuedouble != (double)(int)v->valuedouble) return 0;
  *out = (int)v->valuedouble;
  return 1;
}
static int parse_point(const cJSON *row, int episode, WetrakrProgressPoint *out) {
  if (!cJSON_IsObject(row) || !out) return 0;
  const cJSON *playback = field(row, "playback");
  const cJSON *ids = episode ? field(field(row, "show"), "ids") : field(row, "ids");
  const cJSON *pct = field(playback, "progress_percent");
  const cJSON *runtime = field(playback, "runtime_seconds");
  const cJSON *at = field(playback, "tracked_at");
  const cJSON *status = field(playback, "status");
  if (!cJSON_IsString(status) || !status->valuestring ||
      (strcmp(status->valuestring, "playing") && strcmp(status->valuestring, "paused"))) return 0;
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !cJSON_IsNumber(pct) ||
      (runtime && !cJSON_IsNull(runtime) &&
       (!cJSON_IsNumber(runtime) || !isfinite(runtime->valuedouble) ||
        runtime->valuedouble < 0.0 || runtime->valuedouble > 86400.0 ||
        (runtime->valuedouble > 0.0 && runtime->valuedouble < 60.0))) ||
      !cJSON_IsString(at) || !at->valuestring ||
      !wetrakr_sync_valid_iso8601(at->valuestring) || !isfinite(pct->valuedouble) ||
      pct->valuedouble <= 0.0 || pct->valuedouble >= 96.0) return 0;
  memset(out, 0, sizeof *out);
  out->ids = ids;
  out->episode = episode;
  out->progress_percent = pct->valuedouble;
  out->duration_ms = cJSON_IsNumber(runtime) && runtime->valuedouble > 0.0
      ? runtime->valuedouble * 1000.0 : 0.0;
  out->position_ms = out->duration_ms > 0.0
      ? out->duration_ms * out->progress_percent / 100.0 : 0.0;
  if (out->duration_ms > 0.0 &&
      (!(out->position_ms > 0.0) || out->position_ms >= out->duration_ms * 0.96)) return 0;
  if (episode && (!number_int(row, "season_number", 0, 999, &out->season_number) ||
                  !number_int(row, "number", 1, 9999, &out->episode_number))) return 0;
  if (strlen(at->valuestring) >= sizeof out->tracked_at) return 0;
  memcpy(out->tracked_at, at->valuestring, strlen(at->valuestring) + 1);
  return 1;
}
int wetrakr_progress_parse_movie(const cJSON *row, WetrakrProgressPoint *out) {
  return parse_point(row, 0, out);
}
int wetrakr_progress_parse_episode(const cJSON *row, WetrakrProgressPoint *out) {
  return parse_point(row, 1, out);
}
int wetrakr_progress_set_runtime_seconds(WetrakrProgressPoint *point, double runtime_seconds) {
  if (!point || !isfinite(runtime_seconds) || runtime_seconds < 60.0 || runtime_seconds > 86400.0 ||
      !isfinite(point->progress_percent) || point->progress_percent <= 0.0 ||
      point->progress_percent >= 96.0) return 0;
  double duration = runtime_seconds * 1000.0;
  double position = duration * point->progress_percent / 100.0;
  if (!(position > 0.0) || position >= duration * 0.96) return 0;
  point->duration_ms = duration;
  point->position_ms = position;
  return 1;
}
int wetrakr_progress_episode_video_id(const cJSON *meta, int season, int episode,
                                      char *out, size_t out_cap) {
  if (!cJSON_IsObject(meta) || !out || !out_cap || season < 0 || season > 999 ||
      episode < 1 || episode > 9999) return 0;
  const cJSON *videos = field(meta, "videos"), *video;
  cJSON_ArrayForEach(video, videos) {
    int sn = -1, en = -1;
    if (!number_int(video, "season", 0, 999, &sn) ||
        !number_int(video, "episode", 1, 9999, &en) || sn != season || en != episode) continue;
    const cJSON *id = field(video, "id");
    if (!cJSON_IsString(id) || !id->valuestring || !id->valuestring[0] ||
        strlen(id->valuestring) >= out_cap) return 0;
    memcpy(out, id->valuestring, strlen(id->valuestring) + 1);
    return 1;
  }
  return 0;
}
int wetrakr_progress_remote_is_newer(const char *remote_at, const char *local_at) {
  int64_t remote_ms = 0, local_ms = 0;
  if (!wetrakr_sync_valid_iso8601(remote_at) || !wetrakr_sync_iso8601_to_ms(remote_at, &remote_ms)) return -1;
  if (!local_at || !*local_at) return 1;
  if (!wetrakr_sync_valid_iso8601(local_at) || !wetrakr_sync_iso8601_to_ms(local_at, &local_ms)) return -1;
  return remote_ms > local_ms + 1000;
}
cJSON *wetrakr_progress_paused_item(const cJSON *ids, double progress_percent, const char *paused_at) {
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !isfinite(progress_percent) ||
      progress_percent <= 0.0 || progress_percent >= 96.0 ||
      !wetrakr_sync_valid_iso8601(paused_at)) return NULL;
  cJSON *item = cJSON_CreateObject();
  cJSON *copy = cJSON_Duplicate(ids, 1);
  if (!item || !copy) { cJSON_Delete(item); cJSON_Delete(copy); return NULL; }
  if (!cJSON_AddItemToObject(item, "ids", copy)) { cJSON_Delete(item); cJSON_Delete(copy); return NULL; }
  if (!cJSON_AddStringToObject(item, "status", "paused") ||
      !cJSON_AddNumberToObject(item, "progress", progress_percent) ||
      !cJSON_AddStringToObject(item, "paused_at", paused_at)) { cJSON_Delete(item); return NULL; }
  return item;
}


cJSON *wetrakr_progress_paused_episode_show(const cJSON *show_ids, int season, int episode,
                                            double progress_percent, const char *paused_at) {
  if (!cJSON_IsObject(show_ids) || !cJSON_GetArraySize(show_ids) || season < 0 || season > 999 ||
      episode < 1 || episode > 9999 || !isfinite(progress_percent) || progress_percent <= 0.0 ||
      progress_percent >= 96.0 || !wetrakr_sync_valid_iso8601(paused_at)) return NULL;
  cJSON *show = cJSON_CreateObject();
  cJSON *ids = cJSON_Duplicate(show_ids, 1);
  cJSON *seasons = cJSON_CreateArray();
  cJSON *season_node = cJSON_CreateObject();
  cJSON *episodes = cJSON_CreateArray();
  cJSON *ep = cJSON_CreateObject();
  if (!show || !ids || !seasons || !season_node || !episodes || !ep) goto fail;
  if (!cJSON_AddItemToObject(show, "ids", ids)) goto fail;
  ids = NULL;
  if (!cJSON_AddStringToObject(show, "status", "watching") ||
      !cJSON_AddNumberToObject(season_node, "number", season) ||
      !cJSON_AddNumberToObject(ep, "number", episode) ||
      !cJSON_AddStringToObject(ep, "status", "paused") ||
      !cJSON_AddNumberToObject(ep, "progress", progress_percent) ||
      !cJSON_AddStringToObject(ep, "paused_at", paused_at) ||
      !cJSON_AddItemToArray(episodes, ep)) goto fail;
  ep = NULL;
  if (!cJSON_AddItemToObject(season_node, "episodes", episodes)) goto fail;
  episodes = NULL;
  if (!cJSON_AddItemToArray(seasons, season_node)) goto fail;
  season_node = NULL;
  if (!cJSON_AddItemToObject(show, "seasons", seasons)) goto fail;
  seasons = NULL;
  return show;
fail:
  cJSON_Delete(show); cJSON_Delete(ids); cJSON_Delete(seasons);
  cJSON_Delete(season_node); cJSON_Delete(episodes); cJSON_Delete(ep);
  return NULL;
}
