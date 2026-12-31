/* The language trailers are wanted in (Settings > Playback > Trailer language) and the choice of a trailer in it among
   the videos TMDB lists for a title. Pure: no network, no store (the caller reads the settings), so it is unit-tested.
 */
#ifndef SB_TRAILERLOC_H
#define SB_TRAILERLOC_H
#include <stddef.h>
#include "cJSON.h"

/* the language to look trailers up in, as TMDB writes it: two letters in two[] and, for Portuguese, the region in
   region[]
   ("" when it makes no difference). pref is the setting: "auto" (or empty) follows the audio language (audioOn: "Auto
   audio track" is on, audio its 3-letter code) and, with that off, the app's language (ui, "es", "pt-BR"); a 3-letter
   code or a two-letter one names the language itself. Returns 0 when trailers stay as they are: English, the setting
   "off", or a language TMDB's trailers cannot be asked in (nothing is looked up then) */
int trailerloc_code(const char *pref, int audioOn, const char *audio, const char *ui, char two[3], char region[3]);
/* the videos of a TMDB /videos answer's "results" array in that language that are trailers, best first: YouTube's (a
   teaser after every trailer), those of the wanted region first, then the official ones. How many: one of them may be
   gone, or closed to the viewer's country, so the next ones are kept too */
#define TRAILERLOC_MAX 4
typedef struct {
  char key[20], name[64];
  int score;
} TrailerLoc;
int trailerloc_pick(const cJSON *results, const char *two, const char *region, TrailerLoc *out, int max);
/* the same among the trailers a title's own metadata lists ("trailers", "trailerStreams"): only those the addon marks
   with their language ("lang": "pt" or "pt-BR"), as AIOMetadata does */
int trailerloc_own(const cJSON *meta, const char *two, const char *region, TrailerLoc *out, int max);
/* the best of the metadata's trailers that are a plain video address ("trailerStreams" with a url), NULL when it has
   none; hls 0: no HLS one. two "" = no language is asked for. *fits: TRAILERLOC_IN, in that language; _UNSAID, the
   addon does not say; _OTHER, in another one */
enum { TRAILERLOC_OTHER, TRAILERLOC_UNSAID, TRAILERLOC_IN };
const cJSON *trailerloc_direct(const cJSON *meta, const char *two, const char *region, int hls, int *fits);
/* the TMDB path that lists a title's videos in a language: kind "movie" or "tv", lang two letters. The region (or "")
   is asked for beside the language: TMDB can take a bare language for its main country's */
void trailerloc_videos_path(const char *kind, int id, const char *lang, const char *region, char *out, size_t cap);
#endif
