#pragma once
#include <stdio.h>
#include <string.h>
/* A name that ends in its number ("English 12": the subtitles of one language) and does not fit: the words are cut and
   the number stays, for it alone tells such rows apart. */
#define NAMECUT_MAX 200
/* where the number starts, its space included; 0: no number at the end, or nothing before it */
static inline int name_number(const char *s) {
  int n = (int)strlen(s), i = n;
  while (i && s[i - 1] >= '0' && s[i - 1] <= '9')
    i--;
  return i < n && i > 1 && s[i - 1] == ' ' ? i - 1 : 0;
}
/* the first keep bytes of the name, an ellipsis and its number */
static inline void name_cut_text(const char *s, int keep, char *out, size_t cap) {
  while (keep && s[keep - 1] == ' ')
    keep--;
  snprintf(out, cap, "%.*s\xe2\x80\xa6%s", keep, s, s + name_number(s));
}
/* how many bytes of the name to keep before its number so that it fits in room, by width(). 0: nothing to do (it
   fits, or has no number), or not even one letter would fit: the usual cut at the end does then */
static inline int name_cut(const char *s, float room, float (*width)(const char *)) {
  int end = name_number(s), at[NAMECUT_MAX], n = 0;
  if (!end || width(s) <= room)
    return 0;
  for (int i = 1; i < end && n < NAMECUT_MAX; i++)
    if (((unsigned char)s[i] & 0xc0) != 0x80)
      at[n++] = i; /* where a letter ends */
  int lo = 0, hi = n - 1, best = 0;
  while (lo <= hi) { /* (the width grows with the letters: found by halving, each try is shaped once) */
    int mid = (lo + hi) / 2;
    char t[NAMECUT_MAX + 8];
    name_cut_text(s, at[mid], t, sizeof t);
    if (width(t) <= room) {
      best = at[mid];
      lo = mid + 1;
    } else
      hi = mid - 1;
  }
  return best;
}
