#ifndef SB_POSTCREDITS_H
#define SB_POSTCREDITS_H
/* Scenes during or after the credits (a mid-credits or post-credits scene) and where the player's "Skip credits"
   button goes. Only times a source states are used: a chapter the file names as such, or the post-credits segment of
   IntroDB. With none known the button is not offered and playback is never touched. */
#include <math.h>
#include <string.h>

#define PC_MAX 4
#define PC_LEAD 3 /* s: a scene that starts within this much of the playhead is already there */

typedef struct {
  double s, e; /* seconds into the file */
} PcScene;
typedef struct {
  int n;
  PcScene v[PC_MAX]; /* by start, none overlapping */
} PcScenes;

/* a chapter's lower-cased name says it is a scene during or after the credits (not the credits themselves, not a
   preview of the next episode) */
static inline int pc_chapter_is_scene(const char *name) {
  static const char *const W[] = { "post-credit",      "post credit",        "postcredit",
                                   "post-crédit",      "post crédit",        "poscrédit",
                                   "pos-crédit",       "mid-credit",         "mid credit",
                                   "midcredit",        "after-credit",       "after credit",
                                   "aftercredit",      "after the credit",   "stinger",
                                   "bonus scene",      "extra scene",        "credits scene",
                                   "credit scene",     "post-générique",     "post generique",
                                   "post-generique",   "après le générique", "apres le generique",
                                   "nach dem abspann", "post-abspann",       NULL };
  if (strstr(name, "preview") || strstr(name, "next episode") || strstr(name, "next time"))
    return 0;
  for (int i = 0; W[i]; i++)
    if (strstr(name, W[i]))
      return 1;
  return 0;
}

/* does a scene [s, e) belong in a file of d seconds (0: not known)? It starts in the second half and ends within the
   file (a little past it is a source's rounding) */
static inline int pc_fits(double d, double s, double e) {
  if (s < 0 || e <= s)
    return 0;
  return !d || (s >= d * 0.5 && s < d && e <= d + 30);
}

/* a title-level post-credits scene (IntroDB's, asked by IMDb id: the times are for one cut of the title) is the end of
   that cut, so it is this file's only if it ends within a minute of this file's end. With d not known: never */
static inline int pc_title_scene_fits(double d, double s, double e) {
  return d > 0 && s >= 0 && e > s && fabs(e - d) <= 60;
}

/* keeps the scenes by start, joining the ones that touch or overlap; a fifth is dropped */
static inline void pc_add(PcScenes *sc, double s, double e) {
  if (!sc || e <= s || s < 0)
    return;
  for (int i = 0; i < sc->n; i++)
    if (s <= sc->v[i].e && e >= sc->v[i].s) {
      if (s < sc->v[i].s)
        sc->v[i].s = s;
      if (e > sc->v[i].e)
        sc->v[i].e = e;
      return;
    }
  if (sc->n >= PC_MAX)
    return;
  int j = sc->n++;
  for (; j > 0 && sc->v[j - 1].s > s; j--)
    sc->v[j] = sc->v[j - 1];
  sc->v[j].s = s;
  sc->v[j].e = e;
}

/* does more of the episode come after the credits, seen from t in a file of d seconds: a scene not over yet, or the end
   of the credits a source marks (ce) more than PC_REST before the file's */
#define PC_REST 60
static inline int pc_more(const PcScenes *sc, int marked, double ce, double d, double t) {
  for (int i = 0; sc && i < sc->n; i++)
    if (sc->v[i].e > t)
      return 1;
  return marked && d - ce > PC_REST;
}

/* where "Skip credits" jumps to from t: the start of the next scene. cs is when the credits start (a source's, < 0:
   not known) and the button is not offered before it, nor with the playhead in a scene (or about to be) so none is
   cut short, nor when no scene is left ahead. -1: no button */
static inline double pc_target(const PcScenes *sc, double cs, double t) {
  if (!sc || sc->n <= 0 || cs < 0 || t < cs)
    return -1;
  for (int i = 0; i < sc->n; i++)
    if (t >= sc->v[i].s - PC_LEAD && t < sc->v[i].e)
      return -1;
  for (int i = 0; i < sc->n; i++)
    if (sc->v[i].s > t + PC_LEAD)
      return sc->v[i].s;
  return -1;
}

/* The card with the next episode, at t in a file of d seconds: 0 it is away, 1 it shows and waits for a choice, 2 it
   counts down and the next episode starts by itself. due: its usual time has come (creditprompt.h); late: the last
   seconds of the file, when it comes with nothing marked. The credits a source marks (cs to ce) may have more of the
   episode after them, and starting the next one there would take that away: with a scene still ahead, or the end of
   the credits more than PC_REST before the file's, nothing starts by itself; in a scene, and past such credits, the
   card is away until the last seconds. */
static inline int pc_card(const PcScenes *sc, int marked, double ce, double d, double t, int due, int late) {
  int ahead = 0;
  for (int i = 0; sc && i < sc->n; i++) {
    if (t >= sc->v[i].s - PC_LEAD && t < sc->v[i].e)
      return 0;
    ahead |= sc->v[i].s > t;
  }
  if (late && !ahead)
    return 2;
  if (!due)
    return 0;
  if (marked && d - ce > PC_REST && t >= ce)
    return ahead; /* (the story goes on; between two scenes the card can offer the choice again) */
  return pc_more(sc, marked, ce, d, t) ? 1 : 2;
}
#endif
