#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The subtitles' background and edge.
   "subsBgStyle" holds how dark the box behind the lines is, as a fraction written as text: "0" (none, the default),
   ".1" ... ".9", "1". It was only "0", "1" and ".6" once; those read as before (none, 100 %, 60 %). The player draws
   the box at a tenth of 255 per step, so 100 % is what "Solid" was. A value that is not a tenth of 0..1 reads as the
   nearest step; one that is not a number reads as none.
   "subsEdge" holds what is drawn around the letters, in the Outline colour: "outline" (the default, as it always was),
   "shadow", "both" or "none". Anything else reads as "outline". */
#define SUBBG_N 11
static inline int subbg_id(const char *v) {
  if (!v || !*v)
    return 0;
  char *e;
  double d = strtod(v, &e);
  if (e == v || *e || d != d || d <= 0)
    return 0;
  return d >= 1 ? SUBBG_N - 1 : (int)(d * 10 + 0.5);
}
static inline void subbg_value(int id, char *s, size_t n) { /* the stored text of a step: "0", ".1" ... ".9", "1" */
  if (id <= 0)
    snprintf(s, n, "0");
  else if (id >= SUBBG_N - 1)
    snprintf(s, n, "1");
  else
    snprintf(s, n, ".%d", id);
}
static inline float subbg_alpha(int id) {
  return id <= 0 ? 0.0f : id >= SUBBG_N - 1 ? 1.0f : id / 10.0f;
}
#define SUBEDGE_OUTLINE 1
#define SUBEDGE_SHADOW 2
static inline int subedge_flags(const char *v) { /* a mix of SUBEDGE_OUTLINE and SUBEDGE_SHADOW; 0 is bare letters */
  if (!v)
    return SUBEDGE_OUTLINE;
  if (!strcmp(v, "shadow"))
    return SUBEDGE_SHADOW;
  if (!strcmp(v, "both"))
    return SUBEDGE_OUTLINE | SUBEDGE_SHADOW;
  if (!strcmp(v, "none"))
    return 0;
  return SUBEDGE_OUTLINE;
}
/* the drop shadow: three copies of the line, slid down and to the right by a share of the letter height (at least one
   pixel), the farther the fainter, in the Outline colour. Fills the offset in pixels and the opacity of each copy. */
static inline void subedge_shadow(int px, float off[3][2], float alpha[3]) {
  static const float k[3] = { 0.05f, 0.085f, 0.12f }, a[3] = { 0.7f, 0.5f, 0.3f };
  for (int i = 0; i < 3; i++) {
    off[i][0] = off[i][1] = px * k[i] < 1.0f ? 1.0f : px * k[i];
    alpha[i] = a[i];
  }
}