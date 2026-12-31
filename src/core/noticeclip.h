/* Whether what plays is a notice clip ("link expired", "opened on a different connection") that a debrid service or a
   dead web link gives instead of the film or the episode. Pure arithmetic: the player passes what it knows.

   A file shorter than NC_SHORT_SEC is one when the title's own runtime is known and is NC_SHORT_MIN_RUNTIME_SEC or
   more. Some notices are longer (Real-Debrid's of a shared account is 2 minutes), so a file shorter than NC_LONG_SEC
   is one too, but only for a title known to be NC_LONG_MIN_RUNTIME_SEC or more, and never one that is half of it: a
   short film, a short episode or a long intro is believed. A file of a few MB where the addon told of a whole film is
   one as well when it is shorter than NC_TINY_SEC, unless it fits the known length: some addons give the size of the
   whole season, and a cartoon of 7 minutes is a few MB too. */
#ifndef SB_NOTICECLIP_H
#define SB_NOTICECLIP_H
#define NC_SHORT_SEC 90.0
#define NC_SHORT_MIN_RUNTIME_SEC 600.0
#define NC_TINY_SEC 180.0
#define NC_LONG_SEC 600.0
#define NC_LONG_MIN_RUNTIME_SEC 1200.0

/* len: the file's length; runtime: the film's or the episode's own (0 not known); kept: the length of this very video
   from an earlier play (0 none); tiny: a few MB where the addon told of a whole film */
static inline int nc_is(double len, double runtime, double kept, int tiny) {
  if (!(len > 0 && len < NC_LONG_SEC))
    return 0;
  if (len < NC_SHORT_SEC && (tiny || runtime >= NC_SHORT_MIN_RUNTIME_SEC))
    return 1;
  if (tiny && len < NC_TINY_SEC && !(runtime > 0 && len >= runtime / 2) && kept < NC_TINY_SEC)
    return 1;
  double known = runtime > kept ? runtime : kept;
  return known >= NC_LONG_MIN_RUNTIME_SEC && len < known / 2;
}
#endif
