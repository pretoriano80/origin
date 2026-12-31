/* The season and episode in a video's id, for when its metadata is not at hand. */
#ifndef SB_EPID_H
#define SB_EPID_H
#include <stdlib.h>
#include <string.h>
enum { EPID_NONE, EPID_SEASON, EPID_ANIME };
/* "tt123:2:5" -> 2, 5 (EPID_SEASON). An anime id has no season, its number is the title's: "kitsu:7442:5" -> 1, 5
   (EPID_ANIME: season 1, as the anime addons number their episodes). Anything else: EPID_NONE, nothing written */
static inline int epid_read(const char *vid, long *season, long *episode) {
  static const char *const ANIME[] = { "kitsu:", "mal:", "anilist:", "anidb:" };
  const char *b = vid ? strrchr(vid, ':') : NULL, *a = b;
  while (a && a > vid && a[-1] != ':')
    a--;
  if (!b || a == vid || a == b)
    return EPID_NONE;
  char *e1, *e2;
  long s = strtol(a, &e1, 10), e = strtol(b + 1, &e2, 10);
  if (e1 != b || e2 == b + 1 || *e2)
    return EPID_NONE;
  int anime = 0;
  for (size_t i = 0; i < sizeof ANIME / sizeof *ANIME; i++)
    anime |= !strncmp(vid, ANIME[i], strlen(ANIME[i])) && a == vid + strlen(ANIME[i]);
  *season = anime ? 1 : s;
  *episode = e;
  return anime ? EPID_ANIME : EPID_SEASON;
}
/* the season to look for in the names of a pack's files (core/epfile.h): an anime id's details say 1 for every title, a
   third season too, so none is known */
static inline int epid_pack_season(const char *vid, int season) {
  long s, e;
  return epid_read(vid, &s, &e) == EPID_ANIME ? -1 : season;
}
#endif
