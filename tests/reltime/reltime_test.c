/* tests/reltime: the episode release time parser (src/core/reltime.c), no app */
#include "core/reltime.h"
#include "core/isodate.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

static void ok(const char *in, long want) {
  time_t at = 0;
  int got = sb_parse_release(in, &at);
  int pass = got && (long)at == want;
  fails += !pass;
  printf("%s \"%s\" -> %ld\n", pass ? "ok  " : "FAIL", in, got ? (long)at : -1L);
}
static void bad(const char *in) {
  time_t at = 0;
  int got = sb_parse_release(in, &at);
  fails += got;
  printf("%s \"%s\" rejected\n", got ? "FAIL" : "ok  ", in ? in : "(null)");
}

/* the dates by hand (core/isodate.h) against the system's own functions */
static double by_system(const char *s) {
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  char part[4] = ""; /* (of a second: ".5" is half of one) */
  if (sscanf(s, "%d-%d-%dT%d:%d:%d.%3[0-9]", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec,
             part) < 6)
    return 0;
  for (size_t n = strlen(part); n < 3; n++)
    part[n] = '0';
  int ms = atoi(part);
  tm.tm_year -= 1900;
  tm.tm_mon -= 1;
  return (double)timegm(&tm) * 1000 + ms;
}
static int release_by_system(const char *r, time_t *out) {
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  if (strlen(r) < 10 || sscanf(r, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3 || tm.tm_year < 1900 ||
      tm.tm_mon < 1 || tm.tm_mon > 12 || tm.tm_mday < 1 || tm.tm_mday > 31)
    return 0;
  tm.tm_year -= 1900;
  tm.tm_mon -= 1;
  const char *p = r + 10;
  int used = 0;
  if ((*p == 'T' || *p == ' ') && sscanf(p + 1, "%d:%d%n", &tm.tm_hour, &tm.tm_min, &used) == 2 && p[1 + used] == ':')
    tm.tm_sec = atoi(p + 2 + used);
  *out = timegm(&tm);
  return 1;
}
static void same(const char *s) {
  cJSON v = { .type = cJSON_String, .valuestring = (char *)s };
  double a = sb_iso_ms(&v), b = by_system(s);
  time_t c = 0, d = 0;
  int zone = strlen(s) > 10 && strpbrk(s + 10, "+-") != NULL; /* (offsets: the cases above) */
  int gc = zone ? 0 : sb_parse_release(s, &c), gd = zone ? 0 : release_by_system(s, &d);
  if (b < 0 && b >= -1000)
    return; /* (timegm's "cannot say": macOS before December 1901) */
  if (a == b && gc == gd && c == d)
    return;
  printf("FAIL \"%s\": %.0f and %.0f, release %d %lld and %d %lld\n", s, a, b, gc, (long long)c, gd, (long long)d);
  fails++;
}
static void against_system(void) {
  static const char *const form[] = { "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                                      "%04d-%02d-%02dT%02d:%02d:%02dZ",
                                      "%d-%d-%dT%d:%d:%d.%d",
                                      "%04d-%02d-%02d",
                                      "%04d-%02d-%02d %02d:%02d",
                                      "%04d-%02d-%02dT%02d:%02d:%02d" };
  char s[80];
  srand(7);
  for (int y = 1890; y < 2110; y++) /* every day, the leap ones and those that are none */
    for (int m = 1; m <= 12; m++)
      for (int d = 1; d <= 31; d++) {
        snprintf(s, sizeof s, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", y, m, d, rand() % 24, rand() % 60, rand() % 60,
                 rand() % 1000);
        same(s);
      }
  for (int i = 0; i < 60000; i++) {
    snprintf(s, sizeof s, form[i % 6], 1900 + rand() % 200, 1 + rand() % 12, 1 + rand() % 31, rand() % 26, rand() % 62,
             rand() % 62, rand() % 1000);
    if (i % 3 == 0) /* one character changed, or the end missing */
      s[rand() % (int)strlen(s)] = "0159 :T.Zx"[rand() % 10];
    if (i % 5 == 0)
      s[rand() % ((int)strlen(s) + 1)] = 0;
    same(s);
  }
  cJSON nine = { .type = cJSON_String, .valuestring = "2024-05-01T00:00:00.123456789Z" }; /* (Stremio's own apps) */
  fails += sb_iso_ms(&nine) != 1714521600123.0;
  cJSON n = { .type = cJSON_Number, .valuedouble = 1714521600123.0 }, none = { .type = cJSON_NULL };
  fails += sb_iso_ms(&n) != 1714521600123.0 || sb_iso_ms(&none) != 0 || sb_iso_ms(NULL) != 0;
}

int main(void) {
  against_system();
  const long midnight = 1714521600; /* 2024-05-01T00:00:00Z */
  const long eight = midnight + 20 * 3600;
  ok("2024-05-01", midnight);
  ok("2024-05-01T20:00:00Z", eight);
  ok("2024-05-01T20:00:00", eight);
  ok("2024-05-01T20:00Z", eight);
  ok("2024-05-01 20:00:00", eight);
  ok("2024-05-01T20:00:00.000Z", eight);
  ok("2024-05-01T20:00:00.5+00:00", eight);
  ok("2024-05-01T20:00:00+02:00", eight - 7200);
  ok("2024-05-01T20:00:00+0200", eight - 7200);
  ok("2024-05-01T20:00:00+02", eight - 7200);
  ok("2024-05-01T20:00:00-0530", eight + 5 * 3600 + 1800);
  ok("2024-05-01T20:00:00-05:30", eight + 5 * 3600 + 1800);
  ok("2024-05-01T20:00:00.250+0530", eight - 5 * 3600 - 1800);
  ok("2024-05-01T20:00:00+14:00", eight - 14 * 3600);
  bad(NULL);
  bad("");
  bad("garbage");
  bad("2024-13-01");
  bad("2024-05-32");
  bad("2024-05-01T20:00:00+2");
  bad("2024-05-01T20:00:00+020");
  bad("2024-05-01T20:00:00+02:");
  bad("2024-05-01T20:00:00+02:0");
  bad("2024-05-01T20:00:00+0260");
  bad("2024-05-01T20:00:00+99");
  bad("2024-05-01T20:00:00+02000");
  bad("2024-05-01T20:00:00+");
  bad("2024-05-01T20:00:00-xx");
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
