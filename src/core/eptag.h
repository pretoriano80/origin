/* The episode a Continue Watching card will play, read from its video id: "tt1234567:3:16" is season 3, episode 16, and
   "kitsu:42:17" is episode 17 of an anime (the number before it is the title's, not a season). Header only: the cards'
   code (ui/widgets.c) and its test (tests/eptag) share it. */
#ifndef SB_EPTAG_H
#define SB_EPTAG_H
#include <stdlib.h>
#include <string.h>

/* 1 with the season and episode, 0 when the card has no episode: a film, a series whose video id is its own id, a
   video id without an episode number. up: an "Up next" card, which carries its numbers (upEp > 0) */
static inline int ep_parse(const char *videoId, int up, int upSe, int upEp, int *se, int *ep) {
  const char *c = strrchr(videoId, ':');
  *se = *ep = 0;
  if (up && upEp > 0) {
    *ep = upEp;
    *se = upSe;
    return 1;
  }
  if (!c)
    return 0;
  *ep = atoi(c + 1);
  const char *p = c - 1;
  while (p > videoId && *p != ':')
    p--;
  if (*p == ':')
    *se = atoi(p + 1);
  return 1;
}

/* the same for a title: id is the title's own, and a video id equal to it is the whole title (a film, or a series with
   no episode known), whatever stands after its colon: "tmdb:603" is no episode 603 */
static inline int ep_of(const char *type, const char *id, const char *videoId, int up, int upSe, int upEp, int *se,
                        int *ep) {
  *se = *ep = 0;
  return strcmp(type, "movie") && strcmp(videoId, id) && ep_parse(videoId, up, upSe, upEp, se, ep);
}

/* the badge's numbers, for "S3 E16", or "E17" for anime (numbered without seasons: *se is -1); 0 when there is no
   episode to name */
static inline int ep_tag(const char *type, const char *id, const char *videoId, int up, int upSe, int upEp, int anime,
                         int *se, int *ep) {
  if (!ep_of(type, id, videoId, up, upSe, upEp, se, ep) || *ep <= 0)
    return 0;
  if (anime)
    *se = -1;
  return anime || *se >= 0;
}
#endif
