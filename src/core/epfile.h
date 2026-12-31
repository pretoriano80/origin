#ifndef SB_EPFILE_H
#define SB_EPFILE_H
/* Whether a file of a season's pack is the episode asked for, by its name alone (tests/usenet) */
#include <ctype.h>
#include <string.h>
#include <strings.h>

static inline int epfile_an(const char *s, const char *p) { /* a letter or a digit at p */
  return p >= s && isalnum((unsigned char)*p);
}
static inline const char *epfile_num(const char *p, int most, int *n) { /* a number of so many digits, then its end */
  size_t d = strspn(p, "0123456789");
  if (!d || d > (size_t)most)
    return NULL;
  *n = 0;
  for (size_t i = 0; i < d; i++)
    *n = *n * 10 + (p[i] - '0');
  return p + d;
}
/* one of the words (longest first), then a number, perhaps apart: "E05", "Ep. 05", "Episode 5" */
static inline const char *epfile_word(const char *p, const char *const *w, int most, int *n) {
  for (; *w; w++)
    if (!strncasecmp(p, *w, strlen(*w))) {
      const char *q = p + strlen(*w);
      return epfile_num(q + strspn(q, " ._-"), most, n);
    }
  return NULL;
}
static const char *const EPFILE_E[] = { "episodio", "episode", "folge", "eps", "ep", "e", NULL },
                         *const EPFILE_S[] = { "temporada", "stagione", "staffel", "season", "saison", "s", NULL },
                         *const EPFILE_T[] = { "t", NULL }; /* ("T1E05") */
/* "S01E02", "S01 Ep 02", "Season 1 Episode 2", "1x02": its end */
static inline const char *epfile_both(const char *p, int *season, int *ep) {
  const char *q = epfile_word(p, EPFILE_S, 4, season);
  if (q || (q = epfile_word(p, EPFILE_T, 2, season)))
    return epfile_word(q + strspn(q, " ._-,"), EPFILE_E, 4, ep);
  q = epfile_num(p, 2, season);
  return q && (*q == 'x' || *q == 'X') && isdigit((unsigned char)q[1]) && isdigit((unsigned char)q[2])
             ? epfile_num(q + 1, 3, ep)
             : NULL;
}
/* where an episode's number ends for good: no letter after it ("v2" and "END" may be), not the sound's channels (5.1),
   a recap's (13.5)
   nor the picture's bits (10-bit) */
static inline int epfile_ends(const char *p) {
  if ((*p == 'v' || *p == 'V') && isdigit((unsigned char)p[1]))
    p += 2;
  else if (!strncasecmp(p, "end", 3))
    p += 3;
  if (isalnum((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]) &&
                                     (p[1] <= '2' ? !isdigit((unsigned char)p[2]) : !isalnum((unsigned char)p[2]))))
    return 0;
  return !(*p && strchr(" ._-", *p) && !strncasecmp(p + 1, "bit", 3));
}
/* the season named last before end, in a folder or in the name ("Season 2/05", "Show S2 - 05", "2nd Season"), or -1.
   season itself when several are named at once and it is one of them ("S01-S03") */
static inline int epfile_season(const char *name, const char *end, int season) {
  int sn = -1, n, m;
  for (const char *p = name; p < end; p++) {
    if (epfile_an(name, p - 1))
      continue;
    const char *q = epfile_word(p, EPFILE_S, 4, &n), *e;
    if (!q && (e = epfile_num(p, 2, &n)) && isalpha((unsigned char)*e) && isalpha((unsigned char)e[1]) &&
        strchr(" ._-", e[2]) && !strncasecmp(e + 3, "season", 6))
      q = e + 9;
    if (!q || isalnum((unsigned char)*q))
      continue;
    sn = n;
    const char *r = q + strspn(q, " -~");
    if (r > q && (e = epfile_word(r, EPFILE_S, 4, &m)) && !isalnum((unsigned char)*e)) {
      sn = season >= n && season <= m ? season : m;
      q = e;
    }
    p = q - 1;
  }
  return sn;
}
/* 2: it is (S01E05, S01E04-E06, "Episode 5", " - 05"); 1: it may be, the number stands alone in it; 0: nothing says so.
   season < 0: none is known (anime). A name without an "S01E05" is of the season named before the number, else of
   the first. A sample is none, nor an archive of subtitles */
static inline int epfile_rank(const char *name, int season, int ep) {
  const char *s = strrchr(name, '/') ? strrchr(name, '/') + 1 : name;
  int named = 0, may = 0, sn, n;
  if (ep <= 0)
    return 0;
  for (const char *p = s; *p; p++)
    if (!epfile_an(s, p - 1) && ((!strncasecmp(p, "sample", 6) && !isalnum((unsigned char)p[6])) ||
                                 !strncasecmp(p, "subs.rar", 8) || !strncasecmp(p, "subs.part", 9)))
      return 0;
  for (const char *p = s; *p; p++) {
    const char *q;
    if (epfile_an(s, p - 1) || !(q = epfile_both(p, &sn, &n)))
      continue;
    named = 1;
    int ok = season < 0 || sn == season, last = n;
    if (ok && n == ep)
      return 2;
    while (ok) { /* what it holds besides: E01E02, E01-E03, E01-03, E01+02, E01.E02, S01E01-S01E03; " - 10 Things" is a
                    title */
      const char *r = q + strspn(q, " ._,&+~-"), *e;
      int range = 0, plus = 0, s2 = sn, n2;
      if (r > q && !strncasecmp(r, "and ", 4))
        r += 4;
      for (const char *c = q; c < r; c++) {
        range |= *c == '-' || *c == '~';
        plus |= *c == '+' || *c == '&';
      }
      if (!(e = epfile_both(r, &s2, &n2)))
        s2 = sn;
      if (!e && !(e = epfile_word(r, EPFILE_E, 4, &n2)) &&
          (!(range || plus) || !(e = epfile_num(r, 3, &n2)) || !epfile_ends(e) || n2 <= last ||
           (r != q + 1 && (r != q + 3 || n2 != last + 1 || (*e && !strchr(".[(", e[*e == ' ']))))))
        break;
      if (s2 != sn)
        break;
      if (n2 == ep || (range && ep > last && ep < n2))
        return 2;
      last = n2;
      q = e;
    }
    p = q - 1;
  }
  if (named)
    return 0;
  for (const char *p = s; *p; p++) {
    const char *q;
    if (epfile_an(s, p - 1))
      continue;
    int own = season < 0 ? -1 : epfile_season(name, p, season);
    if (season >= 0 && season != (own < 0 ? 1 : own))
      continue;
    if ((q = epfile_word(p, EPFILE_E, 4, &n)) && n == ep && epfile_ends(q))
      return 2;
    if (!(q = epfile_num(p, 5, &n)) || n != ep || (p > s && p[-1] == '.') || !epfile_ends(q))
      continue;
    if (p - s >= 3 && p[-2] == '-' && strchr(" ._", p[-1]) && strchr(" ._", p[-3]))
      return 2;
    const char *b = p; /* ("Season 1" is no episode) */
    while (b > s && strchr(" ._-", b[-1]))
      b--;
    may |= b - s < 6 || strncasecmp(b - 6, "season", 6);
  }
  return may;
}
#endif
