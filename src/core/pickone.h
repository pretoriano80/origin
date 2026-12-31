/* One of many at random, for My List's "Pick for me": not one of the last ones given, so that asking again always shows
   something else. Pure (tests/pickone) */
#ifndef SB_PICKONE_H
#define SB_PICKONE_H

#define PICKS_KEPT 24
typedef struct {
  unsigned last[PICKS_KEPT]; /* the keys given, the newest at at - 1 */
  int n, at;
} Picks;
/* key: what each of the n is known by, the same from one call to the next; r: a random number. The place of the one
   given, -1 when there are none. Of a few, only the last half is left out */
static inline int pick_one(Picks *p, const unsigned *key, int n, unsigned r) {
  int skip = n / 2 < p->n ? n / 2 : p->n, left = 0, i, k;
  for (int turn = 0; turn < 2; turn++) { /* counted, then taken */
    int want = turn && left ? (int)(r % (unsigned)left) : -1;
    if (turn && !left)
      break;
    for (i = 0; i < n; i++) {
      for (k = 1; k <= skip; k++)
        if (p->last[(p->at - k + PICKS_KEPT) % PICKS_KEPT] == key[i])
          break;
      if (k <= skip)
        continue;
      if (!turn)
        left++;
      else if (!want--) {
        p->last[p->at] = key[i];
        p->at = (p->at + 1) % PICKS_KEPT;
        p->n += p->n < PICKS_KEPT;
        return i;
      }
    }
  }
  return -1;
}
#endif
