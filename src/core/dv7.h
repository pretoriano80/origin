/* Dolby Vision profile 7 played as it is: does the TV show it in Dolby Vision? Pure, for tests/dv7. */
#ifndef SB_DV7_H
#define SB_DV7_H
enum { DV7_WAIT, DV7_KEEP, DV7_CONVERT };
#define DV7_SURE_S 3.0 /* shown as something else for this long: that is what the TV makes of it */
#define DV7_SILENT_S 15.0 /* the TV says nothing for this long: taken as a no */
/* playing: the original picture is moving; shown: 1 Dolby Vision, 0 something else, -1 not said; since: kept by the
   caller, 0 at the film's start */
static inline int dv7_judge(int playing, int shown, double now, double *since) {
  if (!playing) {
    *since = 0;
    return DV7_WAIT;
  }
  if (shown == 1)
    return DV7_KEEP;
  if (*since <= 0)
    *since = now;
  return now - *since >= (shown == 0 ? DV7_SURE_S : DV7_SILENT_S) ? DV7_CONVERT : DV7_WAIT;
}
#endif
