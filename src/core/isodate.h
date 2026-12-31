/* the dates in the library and the addons' lists ("2024-05-01T20:00:00.000Z"), read by the thousand while the screens
   are made. Plain arithmetic: sscanf and timegm for each one were most of the work at the start with a large library
   (timegm asks for the time zone each time on some systems). No app in it: tests/reltime */
#pragma once
#include "cJSON.h"
#include <limits.h>
#include <stdio.h>
#include <time.h>

/* n digits at p, -1 when one of them is not */
static inline int iso_digits(const char *p, int n) {
  int v = 0;
  for (int i = 0; i < n; i++) {
    if (p[i] < '0' || p[i] > '9')
      return -1;
    v = v * 10 + (p[i] - '0');
  }
  return v;
}
/* seconds since 1970 of a UTC date and time. As timegm: a month 13 or a February 30 run on into the next ones */
static inline long long iso_utc(long long y, long long mon, long long d, long long h, long long min, long long s) {
  mon -= 1;
  y += mon / 12;
  mon %= 12;
  if (mon < 0) {
    mon += 12;
    y--;
  }
  /* the year counted from March: the leap day is its last one */
  mon = mon < 2 ? (y--, mon + 10) : mon - 2;
  long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
  long long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + (153 * mon + 2) / 5 + d - 1 - 719468;
  return days * 86400 + h * 3600 + min * 60 + s;
}
/* starts with "YYYY-MM-DD" and no further digit; 0 for anything else */
static inline int iso_day(const char *s, int *y, int *mon, int *d) {
  return (*y = iso_digits(s, 4)) >= 0 && s[4] == '-' && (*mon = iso_digits(s + 5, 2)) >= 0 && s[7] == '-' &&
         (*d = iso_digits(s + 8, 2)) >= 0 && !(s[10] >= '0' && s[10] <= '9');
}
/* a time in ms since 1970: a number as it is, or a text with date and time; 0 for anything else. The decimals are a
   part of a second, however many there are: Stremio's own apps write nine ("...:57.605123456Z") */
static inline double sb_iso_ms(const cJSON *v) {
  if (cJSON_IsNumber(v))
    return v->valuedouble;
  if (!cJSON_IsString(v) || !v->valuestring)
    return 0;
  const char *s = v->valuestring;
  int y, mon, d, h, min, sec, ms = 0;
  if (iso_day(s, &y, &mon, &d) && s[10] == 'T' && (h = iso_digits(s + 11, 2)) >= 0 && s[13] == ':' &&
      (min = iso_digits(s + 14, 2)) >= 0 && s[16] == ':' && (sec = iso_digits(s + 17, 2)) >= 0) {
    if (s[19] == 'Z' || !s[19])
      return (double)iso_utc(y, mon, d, h, min, sec) * 1000;
    if (s[19] == '.' && (ms = iso_digits(s + 20, 3)) >= 0)
      return (double)iso_utc(y, mon, d, h, min, sec) * 1000 + ms;
    ms = 0;
  }
  int used = 0;
  if (sscanf(s, "%d-%d-%dT%d:%d:%d%n", &y, &mon, &d, &h, &min, &sec, &used) < 6)
    return 0;
  if (s[used] == '.')
    for (int unit = 100, i = used + 1; unit && s[i] >= '0' && s[i] <= '9'; unit /= 10)
      ms += (s[i++] - '0') * unit;
  return (double)iso_utc(y, mon, d, h, min, sec) * 1000 + ms;
}
/* as a time_t; one too late for the system's (32 bits on some TVs, 2038) is its last one: still to come */
static inline time_t iso_time_t(long long at) {
  if (sizeof(time_t) < 8)
    at = at > INT_MAX ? INT_MAX : at < INT_MIN ? INT_MIN : at;
  return (time_t)at;
}
