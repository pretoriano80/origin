#ifndef SB_WETRAKR_PROGRESS_H
#define SB_WETRAKR_PROGRESS_H

#include <stdint.h>
#include <stddef.h>
#include "cJSON.h"

#define WETRAKR_PROGRESS_AT_CAP 48
#define WETRAKR_PROGRESS_VIDEO_CAP 80

typedef struct {
  const cJSON *ids;       /* borrowed: movie ids, or parent show's ids for episodes */
  int episode;
  int season_number;
  int episode_number;
  double progress_percent;
  double duration_ms;
  double position_ms;
  char tracked_at[WETRAKR_PROGRESS_AT_CAP];
} WetrakrProgressPoint;

/* Strictly normalize a Playing-list row. Invalid, completed, or too-short entries are skipped. */
int wetrakr_progress_parse_movie(const cJSON *row, WetrakrProgressPoint *out);
int wetrakr_progress_parse_episode(const cJSON *row, WetrakrProgressPoint *out);
/* Fill a missing runtime from trusted local metadata, then derive the position. */
int wetrakr_progress_set_runtime_seconds(WetrakrProgressPoint *point, double runtime_seconds);
/* Returns 1 when remote timestamp is strictly newer, 0 when local is as new/newer, -1 if invalid. */
int wetrakr_progress_remote_is_newer(const char *remote_at, const char *local_at);
/* Resolve an episode only from an actual metadata video ID; no synthetic IDs. */
int wetrakr_progress_episode_video_id(const cJSON *meta, int season, int episode,
                                      char *out, size_t out_cap);
/* Builds one documented paused item; caller owns the returned object. */
cJSON *wetrakr_progress_paused_item(const cJSON *ids, double progress_percent, const char *paused_at);
/* Builds a show-level paused episode update using the documented nested form. */
cJSON *wetrakr_progress_paused_episode_show(const cJSON *show_ids, int season, int episode,
                                            double progress_percent, const char *paused_at);

#endif
