#include "core/wetrakr_progress.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *parse(const char *s) { cJSON *j = cJSON_Parse(s); assert(j); return j; }
static void test_optional_runtime(void) {
  cJSON *row = cJSON_Parse("{\"ids\":{\"imdb\":\"tt1234567\"},\"playback\":{\"status\":\"paused\",\"progress_percent\":25,\"tracked_at\":\"2026-12-25T10:00:00Z\"}}");
  WetrakrProgressPoint p;
  assert(row && wetrakr_progress_parse_movie(row, &p));
  assert(p.duration_ms == 0.0 && p.position_ms == 0.0);
  assert(wetrakr_progress_set_runtime_seconds(&p, 7200.0));
  assert(p.duration_ms == 7200000.0 && p.position_ms == 1800000.0);
  assert(!wetrakr_progress_set_runtime_seconds(&p, 30.0));
  cJSON_Delete(row);
  row = cJSON_Parse("{\"ids\":{\"imdb\":\"tt1234567\"},\"playback\":{\"status\":\"paused\",\"progress_percent\":25,\"runtime_seconds\":null,\"tracked_at\":\"2026-12-25T10:00:00Z\"}}");
  assert(row && wetrakr_progress_parse_movie(row, &p));
  assert(p.duration_ms == 0.0 && p.position_ms == 0.0);
  cJSON_Delete(row);
  row = cJSON_Parse("{\"ids\":{\"imdb\":\"tt1234567\"},\"playback\":{\"status\":\"paused\",\"progress_percent\":25,\"runtime_seconds\":0,\"tracked_at\":\"2026-12-25T10:00:00Z\"}}");
  assert(row && wetrakr_progress_parse_movie(row, &p));
  assert(p.duration_ms == 0.0 && p.position_ms == 0.0);
  cJSON_Delete(row);
}
int main(void) {
  WetrakrProgressPoint p;
  cJSON *movie = parse("{\"ids\":{\"imdb\":\"tt1234567\",\"tmdb\":12},\"playback\":{\"status\":\"paused\",\"progress_percent\":42.5,\"runtime_seconds\":7200,\"tracked_at\":\"2026-12-24T10:00:00.000Z\"}}");
  assert(wetrakr_progress_parse_movie(movie, &p));
  assert(!p.episode && p.position_ms == 3060000.0 && p.duration_ms == 7200000.0);
  assert(!strcmp(p.tracked_at, "2026-12-24T10:00:00.000Z"));
  cJSON_Delete(movie);

  cJSON *episode = parse("{\"ids\":{\"imdb\":\"tt2345678\"},\"show\":{\"ids\":{\"imdb\":\"tt7654321\"}},\"season_number\":2,\"number\":4,\"playback\":{\"status\":\"playing\",\"progress_percent\":25,\"runtime_seconds\":1800,\"tracked_at\":\"2026-12-24T10:00:00Z\"}}");
  assert(wetrakr_progress_parse_episode(episode, &p));
  assert(p.episode && p.season_number == 2 && p.episode_number == 4);
  assert(p.ids && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(p.ids, "imdb")), "tt7654321"));
  cJSON_Delete(episode);

  episode = parse("{\"ids\":{\"imdb\":\"tt2345678\"},\"show\":{\"ids\":{\"imdb\":\"tt7654321\"}},\"season_number\":2,\"number\":4,\"playback\":{\"status\":\"paused\",\"progress_percent\":99,\"runtime_seconds\":1800,\"tracked_at\":\"2026-12-24T10:00:00Z\"}}");
  assert(!wetrakr_progress_parse_episode(episode, &p));
  cJSON_Delete(episode);

  assert(wetrakr_progress_remote_is_newer("2026-12-24T10:00:02Z", "2026-12-24T10:00:00Z") == 1);
  assert(wetrakr_progress_remote_is_newer("2026-12-24T10:00:00Z", "2026-12-24T10:00:00Z") == 0);
  assert(wetrakr_progress_remote_is_newer("bad", "") == -1);

  cJSON *meta = parse("{\"videos\":[{\"id\":\"tt7654321:2:4\",\"season\":2,\"episode\":4}]}");
  char video_id[WETRAKR_PROGRESS_VIDEO_CAP];
  assert(wetrakr_progress_episode_video_id(meta, 2, 4, video_id, sizeof video_id));
  assert(!strcmp(video_id, "tt7654321:2:4"));
  assert(!wetrakr_progress_episode_video_id(meta, 2, 5, video_id, sizeof video_id));
  assert(!wetrakr_progress_episode_video_id(meta, 2, 4, video_id, 4));
  cJSON_Delete(meta);

  cJSON *ids = parse("{\"imdb\":\"tt1234567\",\"tmdb\":12}");
  cJSON *paused = wetrakr_progress_paused_item(ids, 37.25, "2026-12-24T10:00:00Z");
  assert(paused);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(paused, "status")), "paused"));
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(paused, "progress")) == 37.25);
  assert(!wetrakr_progress_paused_item(ids, 100, "2026-12-24T10:00:00Z"));
  cJSON *show = wetrakr_progress_paused_episode_show(ids, 2, 4, 51.5, "2026-12-24T10:00:00Z");
  assert(show);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(show, "status")), "watching"));
  cJSON *seasons = cJSON_GetObjectItemCaseSensitive(show, "seasons");
  cJSON *episodes = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(seasons, 0), "episodes");
  cJSON *paused_ep = cJSON_GetArrayItem(episodes, 0);
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(paused_ep, "number")) == 4);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(paused_ep, "status")), "paused"));
  assert(cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(paused_ep, "progress")) == 51.5);
  assert(!wetrakr_progress_paused_episode_show(ids, -1, 4, 51.5, "2026-12-24T10:00:00Z"));
  cJSON_Delete(show); cJSON_Delete(paused); cJSON_Delete(ids);
  test_optional_runtime();
  puts("WeTrakr progress model tests passed");
  return 0;
}
