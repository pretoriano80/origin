#pragma once
#include "cJSON.h"
#include <time.h>

/* Up next's reading of an episode list: the watched mapping and the search for the next episode, done in steps a frame
   can afford. Work is counted in units (a video visited, a string compared) taken from a budget the caller owns. No
   app state: tests/upnext runs it on made-up lists. */

typedef struct {
  char next[80]; /* the video id of the episode to open; empty: none */
  int se, ep;
  /* with no such episode: the first one not seen yet, when it has a name and a date still to come. Not to be played
     before airs; empty (airs 0) otherwise */
  char soon[80];
  int soonSe, soonEp;
  time_t airs;
} UpNextPick;

/* how long until an episode airs, in the viewer's own days (*n: hours or days). A time of midnight UTC is a date
   alone: its day is the one written, and it is never counted in hours. AIRS_NOT: out, or more than AIRS_DAYS_MAX
   days away */
enum { AIRS_NOT, AIRS_HOURS, AIRS_TODAY, AIRS_TOMORROW, AIRS_DAYS };
#define AIRS_DAYS_MAX 14
int sb_airs_in(time_t now, time_t at, int *n);
time_t sb_airs_change(time_t now, time_t at); /* when that answer changes next; 0: it is out */

/* an episode's number, to show or to compare: addons give it as "episode" or as "number"; none when it has neither.
   (The watched marks go by "episode" alone, as stremio-core's do: see sb_video_order) */
double sb_video_number(const cJSON *v, double none);
int sb_video_is_tba(const cJSON *v);
/* the latest valid released or firstAired of an episode, a date alone being midnight UTC */
int sb_video_release_at(const cJSON *v, time_t *out);

/* each video's place in the order the watched bitfield counts in, which is stremio-core's: by season and episode, the
   specials (season 0) after the last season, then those without both numbers by release date. An id listed twice has
   one place. *count: how many places. The caller frees it; NULL: no memory */
int *sb_video_order(const cJSON *videos, int *count);
/* the bitfield string for videos[i] watched as flags[i]; the caller frees it. NULL: no memory */
char *sb_watched_bits(const cJSON *videos, const int *flags);
/* flags[i] (zeroed here) for videos[i]: watched per the library item's bitfield, "nvEps" and "watchedEpisodes" */
void sb_watched_map(const cJSON *lit, const cJSON *videos, int *flags);
/* the bitfield string has at least one episode marked (an all-clear one, as unmarking leaves, has none) */
int sb_watched_bits_any(const char *str);
int sb_watched_bits_count(const char *str); /* how many episodes it has as watched */
/* when a series was last watched by WeTrakr's own dates (ms), from a library item's state: the newest of its episodes',
   the day it aired for one WeTrakr has no date of. 0: none. *all: WeTrakr has every episode watched here, with a date
 */
double sb_wt_watched_ms(const cJSON *state, int *all);

/* One step of finding the episode after the finished one of library item l, from its episode list. 1: done, pick is
   filled (an empty next when there is none); 0: the budget ran out, the cursors are kept and the next call carries on;
   -1: no memory, nothing kept. A title not started yet waits until the budget holds its first
   piece (nothing is kept for it meanwhile). A step never spends more than *work (it stops before a piece that no longer
   fits and waits for a bigger budget); the piece that cannot be split is at most 100000 units. The cursors live
   per title and are used only while lv (the library's version), mrev (the list's) and the list itself are the ones they
   were made for; otherwise the scan starts again. */
int sb_next_scan_step(const cJSON *l, const cJSON *videos, unsigned lv, unsigned mrev, long *work, time_t now,
                      UpNextPick *pick);
void sb_next_scan_forget(const char *id); /* the title's cursors, if any, are dropped */
void sb_next_scan_reset(void); /* all of them */
int sb_next_scans_open(void); /* how many are kept */
