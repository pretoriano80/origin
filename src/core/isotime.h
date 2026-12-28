/* A library item's time (_mtime, lastWatched), as text or as a number, in ms since 1970. Stremio's own apps write as
   many as nine decimals ("...:57.605123456Z"): read as milliseconds they would be days ahead. 0: no time. Header only
 */
#ifndef SB_ISOTIME_H
#define SB_ISOTIME_H
#include "cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static inline double iso_time_ms(const cJSON *v) {
  if (cJSON_IsNumber(v))
    return v->valuedouble;
  if (!cJSON_IsString(v) || !v->valuestring)
    return 0;
  struct tm tm;
  int used = 0, ms = 0;
  memset(&tm, 0, sizeof tm);
  if (sscanf(v->valuestring, "%d-%d-%dT%d:%d:%d%n", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
             &tm.tm_sec, &used) < 6)
    return 0;
  const char *p = v->valuestring + used;
  if (*p++ == '.')
    for (int unit = 100; unit && isdigit((unsigned char)*p); unit /= 10)
      ms += (*p++ - '0') * unit;
  tm.tm_year -= 1900;
  tm.tm_mon -= 1;
  return (double)timegm(&tm) * 1000 + ms;
}
#endif
