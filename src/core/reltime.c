#include "core/reltime.h"
#include "core/isodate.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int two_digits(const char *p) {
  return isdigit((unsigned char)p[0]) && isdigit((unsigned char)p[1]) ? (p[0] - '0') * 10 + (p[1] - '0') : -1;
}
static int parse_offset(const char *p, long *off) {
  int sign = *p++ == '-' ? -1 : 1;
  int hh = two_digits(p), mm = 0;
  if (hh < 0 || hh > 14)
    return 0;
  p += 2;
  int colon = *p == ':';
  p += colon;
  if (colon || isdigit((unsigned char)*p)) {
    mm = two_digits(p);
    if (mm < 0 || mm > 59)
      return 0;
    p += 2;
  }
  if (isdigit((unsigned char)*p))
    return 0;
  *off = sign * (hh * 3600L + mm * 60L);
  return 1;
}
int sb_parse_release(const char *r, time_t *out) {
  int y, mon, d, h = 0, min = 0, sec = 0;
  if (!r || strlen(r) < 10 || (!iso_day(r, &y, &mon, &d) && sscanf(r, "%d-%d-%d", &y, &mon, &d) != 3) || y < 1900 ||
      mon < 1 || mon > 12 || d < 1 || d > 31)
    return 0;
  long off = 0;
  const char *p = r + 10;
  if (*p == 'T' || *p == ' ') {
    int used = 0;
    if ((h = two_digits(p + 1)) >= 0 && p[3] == ':' && (min = two_digits(p + 4)) >= 0 && !isdigit((unsigned char)p[6]))
      used = 5;
    else {
      int got = sscanf(p + 1, "%d:%d%n", &h, &min, &used);
      if (got != 2)
        used = min = 0;
      if (got < 1) /* no time in it: the date alone */
        h = 0;
    }
    if (used) {
      p += 1 + used;
      if (*p == ':') {
        sec = atoi(++p);
        while (isdigit((unsigned char)*p))
          p++;
      }
      if (*p == '.')
        while (isdigit((unsigned char)*++p))
          ;
      if ((*p == '+' || *p == '-') && !parse_offset(p, &off))
        return 0;
    }
  }
  *out = iso_time_t(iso_utc(y, mon, d, h, min, sec) - off);
  return 1;
}
