/* A short fuzz of the stream ranking (best.c): streams whose names, descriptions and sizes are random text and numbers
   (emoji, invisible joiners, bytes that are no UTF-8, NaN and infinite sizes, zero and negative running times) through
   the score, the pick, the badge and the tags must give some answer, never overrun a buffer (run under AddressSanitizer
   and UBSan by tests/fuzz/run.sh when SB_ASAN is set). Deterministic: the same seed, the same streams. */
#include "core/best.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
const char *T(const char *en) {
  return en;
}
const char *Tn(const char *en, long n) {
  (void)n;
  return en;
}
const char *T1(const char *en, const char *k, const char *v) {
  (void)k;
  (void)v;
  return en;
}
const TvCaps *best_caps(void) {
  return NULL;
}
double best_net_mbps(void) {
  return 0;
}
static unsigned long long rs = 7;
static unsigned rnd(void) {
  rs = rs * 6364136223846793005ULL + 1442695040888963407ULL;
  return (unsigned)(rs >> 33);
}
static const char *tok[] = {
  "2160p",        "4K",           "UHD",    "1080p",  "720p",    "480p",   "HDR",     "HDR10+",    "DV",
  "Dolby Vision", "H.265",        "x265",   "HEVC",   "AV1",     "x264",   "REMUX",   "BluRay",    "WEB-DL",
  "HDTV",         "CAM",          "TS",     "DTS-HD", "TrueHD",  "Atmos",  "DD5.1",   "EAC3",      "AAC",
  "MULTi",        "VOSTFR",       "PL",     "ITA",    "🇪🇸",      "🇫🇷",     "👤 12",   "💾 4.5 GB", "12.4 GB",
  "1.2 TB",       "999999 GB",    "S01E02", "[RD+]",  "[AD]",    "⚡",     "⏳",      "cached",    "download",
  "\xe2\x80\x8b", "\xef\xb8\x8f", "\n",     "  ",     "-",       "5.1",    "7.1",     "10bit",     "Seeds: 5",
  "👥",           "Size:",        "GB",     "MB",     "Español", "Latino", "English", "Hindi"
};
static void rstr(char *o, size_t cap) {
  size_t n = 0;
  int k = rnd() % 14;
  while (k-- && n + 1 < cap) {
    unsigned r = rnd() % 10;
    if (r < 7) {
      const char *t = tok[rnd() % (sizeof tok / sizeof *tok)];
      size_t l = strlen(t);
      if (n + l + 1 >= cap)
        break;
      memcpy(o + n, t, l);
      n += l;
      if (rnd() % 2)
        o[n++] = ' ';
    } else if (r < 9) {
      o[n++] = (char)(rnd() % 255 + 1);
    } else {
      o[n++] = "0123456789"[rnd() % 10];
    }
  }
  o[n < cap ? n : cap - 1] = 0;
}
static double rnum(void) {
  double v[] = { 0, -1, 1e3, 1e9, 4.5e9, 1e15, 1e300, -1e300, NAN, INFINITY, -INFINITY, 12345678901234.0 };
  unsigned r = rnd() % 14;
  return r < 12 ? v[r] : (rnd() % 100000) * 1e6;
}
int main(int argc, char **argv) {
  long it = argc > 1 ? atol(argv[1]) : 10000;
  rs = argc > 2 ? atol(argv[2]) : 7;
  TvCaps caps[] = { { 2160, 1, 1, 1, 1, 1, 0, 0 },
                    { 1080, 0, 0, 0, 0, 0, 1, 1 },
                    { 0, 0, 0, 0, 0, 0, 0, 0 },
                    { 720, 1, 0, 1, 0, 0, 0, 0 } };
  for (long i = 0; i < it; i++) {
    Stream st[6];
    const Stream *p[6];
    int n = 1 + rnd() % 6;
    for (int k = 0; k < n; k++) {
      memset(&st[k], 0, sizeof st[k]);
      rstr(st[k].name, sizeof st[k].name);
      rstr(st[k].title, sizeof st[k].title);
      rstr(st[k].filename, sizeof st[k].filename);
      rstr(st[k].addon, 16);
      snprintf(st[k].url, sizeof st[k].url, "https://x/%u", rnd());
      st[k].size = rnum();
      st[k].p2p = rnd() % 4 == 0;
      st[k].cache = rnd() % 3;
      st[k].debridVerified = rnd() % 2;
      st[k].notWeb = rnd() % 2;
      p[k] = &st[k];
    }
    BestRate r;
    BestLangs L = { "", "", "" };
    if (rnd() % 2) {
      const char *c[] = { "eng", "spa", "fre", "hin", "ita", "pol", "por", "xxx" };
      snprintf(L.pri, 4, "%s", c[rnd() % 8]);
      snprintf(L.fb, 4, "%s", c[rnd() % 8]);
      snprintf(L.subs, 4, "%s", c[rnd() % 8]);
    }
    const TvCaps *tc = &caps[rnd() % 4];
    double dur = rnum(), mb = rnd() % 3 == 0 ? -1 : rnum();
    BestOrder o;
    char list[64];
    rstr(list, sizeof list);
    best_order_parse(list, &o);
    o.picture = rnd() % 2;
    o.res = rnd() % 4 * 720;
    o.qmask = rnd() % 16;
    o.stype = rnd() % 3;
    o.maxGB = rnd() % 3 * 10;
    best_pick_l(p, n, dur, tc, mb, &r, &L);
    best_pick_o(p, n, dur, tc, mb, &r, &L, &o);
    for (int k = 0; k < n; k++) {
      best_rate(&st[k], tc, mb, dur, &r);
      char b[256];
      best_badge(&r, &L, b, rnd() % 2 ? sizeof b : 1 + rnd() % 12);
      StreamTags tg;
      best_stream_tags(&st[k], &L, rnd() % 2 ? st[k].title : NULL, &tg);
      char raw[300];
      best_raw_text(&st[k], raw, rnd() % 2 ? sizeof raw : 1 + rnd() % 20);
      best_stream_cache_label(st[k].name, st[k].title);
      best_source_of(st[k].title);
    }
    char f[64];
    best_order_format(&o, f, rnd() % 2 ? sizeof f : 1 + rnd() % 10);
  }
  puts("done");
  return 0;
}
