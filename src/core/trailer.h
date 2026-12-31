/* Trailers: IMDb's own trailer videos found by IMDb id (its GraphQL API), YouTube as the fallback,
   captions from IMDb or from the YouTube cut of the same length. One resolver feeds the title page's
   Trailer button, the card menu and the background trailer behind the boards. Answers come back on
   the main thread; trailer_tick() runs the deadlines and must be called once a frame. */
#ifndef SB_TRAILER_H
#define SB_TRAILER_H
#include <stddef.h>
#include "cJSON.h"
#include "core/subs.h"

#define TRAILER_MAX_SUBS 12
typedef struct {
  char url[1536], lang[8], name[64], kind[12];
} TrailerSub; /* kind: "srt" (IMDb) or "timedtext" (YouTube) */
typedef struct {
  char url[2048]; /* what to load: the best HLS variant, or an MP4 (low quality: the 480p MP4) */
  char alt[2048]; /* the MP4 to try when the HLS stream fails ("" = none) */
  char mime[32]; /* "application/x-mpegurl" or "video/mp4" */
  char name[128]; /* the clip's own name ("Official Trailer"); "Trailer" when unknown */
  int runtime; /* seconds, 0 = unknown */
  char source[8]; /* "imdb" or "youtube" */
  TrailerSub subs[TRAILER_MAX_SUBS];
  int nsubs;
} Trailer;
/* t is NULL on failure (err: "timeout", "unavailable", ...); it lives only for the call */
typedef void (*TrailerCb)(const Trailer *t, const char *err, void *ud);

/* imdbId: "tt…" or NULL; ytIds: YouTube ids, comma separated, or NULL (then Cinemeta is asked for them).
   lowQuality: the background trailer (480p MP4, no caption matching). Returns a token for trailer_cancel. */
unsigned trailer_find(const char *imdbId, const char *ytIds, int lowQuality, TrailerCb cb, void *ud);
/* the language trailers are wanted in, when it is not English: two letters in two[] ("es"), the region for
   Portuguese in region[] ("BR", else ""). 0: trailers stay as IMDb has them. Settings > Playback > Trailer language
   ("trailerLang": auto = the audio language, else the app's) */
int trailer_lang(char two[3], char region[3]);
/* only a trailer in that language (one its metadata marks, else TMDB's), for the previews: the error "unavailable" when
   the title has none, there is nobody to ask (no TMDB key) or trailer_lang says none; never IMDb's. meta: the title's,
   or NULL; type: the title's own ("movie", "series"; NULL when not known). lowQuality as trailer_find. Answers within
   2.5 s: the caller plays IMDb's then */
unsigned trailer_find_loc(const cJSON *meta, const char *imdbId, const char *type, int lowQuality, TrailerCb cb,
                          void *ud);
/* the same from a title's metadata (meta may be NULL: then the id alone) */
unsigned trailer_find_meta(const cJSON *meta, const char *id, int lowQuality, TrailerCb cb, void *ud);
void trailer_cancel(unsigned tok); /* its callback never runs */
/* previews: these titles' clips looked up ahead, many at a time (imdb: "tt..."; asking again costs nothing) */
void trailer_clips_want(const char *imdb);
/* 1: its short clip or trailer is known (hd: 720p, else 480p; an MP4 to play from its start); 0: not yet; -1: IMDb has
 * none */
int trailer_clip_ready(const char *imdb, int hd, char *url, size_t cap, int *isClip, char *name, size_t ncap);
void trailer_tick(void); /* once a frame: deadlines and retries */

/* a Trailer button / menu entry is offered: an IMDb id or YouTube ids exist */
int trailer_available(const cJSON *meta, const char *id);
/* the title's IMDb id ("" when none) and its YouTube ids (up to 5, comma separated) */
const char *trailer_imdb_id(const cJSON *meta, const char *id, char *out, size_t cap);
const char *trailer_yt_ids(const cJSON *meta, char *out, size_t cap);

/* a caption track fetched (YouTube's URLs want its app's user agent) and parsed; cues belong to the
   callback (subs_free); n = 0 on failure */
unsigned trailer_sub_load(const TrailerSub *s, void (*cb)(Cue *cues, int n, void *ud), void *ud);
/* the video at this address (of an answer above) did not play: it is not given again. 1: the title has another one */
int trailer_refused(const char *url);
#endif
