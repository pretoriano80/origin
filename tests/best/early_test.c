/* When a pick is good enough to start before every addon has answered (best_pick_is_ideal): the panel's own
   resolution, a direct stream, the measured line carrying it, a sound that plays, the wanted audio language named.
   tests/best/early.sh builds and runs it. */
#include "core/best.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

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

static int fails;
static Stream mk(const char *title, int p2p) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.name, sizeof s.name, "%s", "Addon");
  snprintf(s.title, sizeof s.title, "%s", title);
  snprintf(s.url, sizeof s.url, "https://x/%s", title);
  s.p2p = p2p;
  return s;
}
/* the pick among the list, then whether it is ideal; want is the expected answer */
static void check(const char *what, const Stream *list, int n, const TvCaps *c, double mbps, const BestLangs *L,
                  int want) {
  const Stream *l[8];
  for (int i = 0; i < n; i++)
    l[i] = &list[i];
  BestRate r;
  const Stream *p = best_pick_l(l, n, 120, c, mbps, &r, L);
  int got = p ? best_pick_is_ideal(&r, c, mbps, L) : 0;
  if (got != want) {
    printf("FAIL %s: ideal %d, want %d (pick: %s)\n", what, got, want, p ? p->title : "none");
    fails++;
  }
}
int main(void) {
  TvCaps uhd = { 2160, 1, 1, 1, 0, 0, 0, 0 }, hd = { 1080, 0, 0, 0, 0, 0, 0, 0 };
  BestLangs none = { "", "", "" }, spa = { "spa", "", "" }, eng = { "eng", "", "" };
  Stream a;
  a = mk("Movie 2024 2160p WEB-DL DV HDR EAC3 Atmos 18 GB", 0);
  check("4K on a 4K TV, fast line", &a, 1, &uhd, 200, &none, 1);
  check("the same on a 1080p TV: above the panel, nothing to pick", &a, 1, &hd, 200, &none, 0);
  check("line never measured", &a, 1, &uhd, 0, &none, 0);
  check("line too slow for it: the lightest, not a fit", &a, 1, &uhd, 20, &none, 0);
  /* a 58 GB remux over 120 min averages 66 Mbps: it needs 2.5 times that (165) from the line */
  a = mk("Movie 2024 2160p BluRay REMUX HDR10 EAC3 58 GB", 0);
  check("a 58 GB remux on 200 Mbps", &a, 1, &uhd, 200, &none, 1);
  check("the same on 150 Mbps: not carried with room for its peaks", &a, 1, &uhd, 150, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  check("1080p on a 4K TV: a 4K one may still come", &a, 1, &uhd, 200, &none, 0);
  check("1080p on a 1080p TV", &a, 1, &hd, 200, &none, 1);
  a = mk("Movie 2024 WEB-DL EAC3 6 GB", 0);
  check("no resolution named", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 1);
  check("a P2P stream", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p BluRay DTS-HD MA 6 GB", 0);
  check("DTS only, this TV can't decode it", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p BluRay DTS-HD MA English AAC 6 GB", 0);
  check("DTS with another track named: a stand-in", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL AV1 EAC3 3 GB", 0);
  check("AV1 on a TV without it", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3", 0);
  check("no size named: its need is a guess from the resolution", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 2160p WEB-DL DV EAC3 18 GB", 0);
  check("Dolby Vision with no HDR fallback on a TV without it", &a, 1, &(TvCaps){ 2160, 1, 0, 1, 0, 0, 0, 0 }, 200,
        &none, 0);
  a = mk("Movie 2024 2160p WEB-DL DV HDR EAC3 18 GB", 0);
  check("Dolby Vision with an HDR fallback", &a, 1, &(TvCaps){ 2160, 1, 0, 1, 0, 0, 0, 0 }, 200, &none, 1);
  a = mk("Movie 2024 1080p WEB-DL EAC3", 0);
  a.size = 6e9;
  check("size only in Stream.size", &a, 1, &hd, 200, &none, 1);
  a = mk("Movie 2024 1080p WEB-DL EAC3 1 GB", 0);
  a.size = 100e9;
  check("Stream.size outweighs an understated label", &a, 1, &hd, 100, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3", 0);
  a.size = NAN;
  check("a non-finite Stream.size is no size", &a, 1, &hd, 200, &none, 0);
  {
    TvCaps nodv = { 2160, 1, 0, 1, 0, 0, 0, 0 };
    static const char *const dvOnly[] = { "Movie 2024 2160p WEB-DL DolbyVision EAC3 18 GB",
                                          "Movie 2024 2160p WEB-DL Dolby.Vision EAC3 18 GB",
                                          "Movie 2024 2160p WEB-DL Dolby_Vision EAC3 18 GB",
                                          "Movie 2024 2160p WEB-DL DoVi EAC3 18 GB",
                                          "Movie 2024 2160p HDRip DV EAC3 18 GB",
                                          "Movie 2024 2160p WEB-DL DV HDRip EAC3 18 GB" };
    for (size_t i = 0; i < sizeof dvOnly / sizeof dvOnly[0]; i++) {
      a = mk(dvOnly[i], 0);
      check(dvOnly[i], &a, 1, &nodv, 200, &none, 0);
    }
    static const char *const dvHdr[] = { "Movie 2024 2160p WEB-DL DolbyVision HDR EAC3 18 GB",
                                         "Movie 2024 2160p WEB-DL DV HDR10 EAC3 18 GB",
                                         "Movie 2024 2160p WEB-DL DV HDR10+ EAC3 18 GB",
                                         "Movie 2024 2160p WEB-DL DV HDR10Plus EAC3 18 GB",
                                         "Movie 2024 2160p WEB-DL DV.HDR10P EAC3 18 GB" };
    for (size_t i = 0; i < sizeof dvHdr / sizeof dvHdr[0]; i++) {
      a = mk(dvHdr[i], 0);
      check(dvHdr[i], &a, 1, &nodv, 200, &none, 1);
    }
    a = mk("Movie 2024 2160p HDRip EAC3 18 GB", 0);
    BestRate r;
    const Stream *l[1] = { &a };
    best_pick_l(l, 1, 120, &nodv, 200, &r, &none);
    char hdr[32];
    best_hdr_of(a.title, hdr, sizeof hdr);
    if (hdr[0] || r.weak) {
      printf("FAIL HDRip is a source, not an HDR picture: hdr \"%s\", weak %d\n", hdr, r.weak);
      fails++;
    }
  }
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  a.size = 1e70;
  check("a size no file has: the label's", &a, 1, &hd, 200, &none, 1);
  a = mk("Movie 2024 1080p WEB-DL EAC3", 0);
  a.size = 1e70;
  check("a size no file has, none in the label", &a, 1, &hd, 200, &none, 0);
  a.size = INFINITY;
  check("an infinite size", &a, 1, &hd, 200, &none, 0);
  a.size = -5;
  check("a negative size", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 99999999999999999999999999999999999999999999 GB", 0);
  check("a label size no file has", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  snprintf(a.url, sizeof a.url, "ytid:abc123");
  check("a YouTube entry", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  a.cache = STREAM_CACHE_PENDING;
  check("a debrid file still being prepared", &a, 1, &hd, 200, &none, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  a.cache = STREAM_CACHE_READY;
  check("a cached debrid file", &a, 1, &hd, 200, &none, 1);
  {
    const Stream *l[1] = { &a };
    BestRate r;
    best_pick_l(l, 1, 120, &hd, 200, &r, &none);
    if (best_pick_is_ideal(&r, &hd, NAN, &none) || best_pick_is_ideal(&r, &hd, INFINITY, &none) ||
        best_pick_is_ideal(&r, &hd, -1, &none) || !best_pick_is_ideal(&r, &hd, 200, &none)) {
      printf("FAIL measured line must be finite and positive\n");
      fails++;
    }
  }
  /* the audio language */
  a = mk("Movie 2024 1080p WEB-DL EAC3 6 GB", 0);
  check("wanted language not named", &a, 1, &hd, 200, &spa, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 Spanish 6 GB", 0);
  check("wanted language named", &a, 1, &hd, 200, &spa, 1);
  a = mk("Movie 2024 1080p WEB-DL EAC3 Spanish 6 GB", 0);
  check("only another language named", &a, 1, &hd, 200, &eng, 0);
  a = mk("Movie 2024 1080p WEB-DL EAC3 English 6 GB", 0);
  check("English named, English wanted", &a, 1, &hd, 200, &eng, 1);
  if (best_pick_is_ideal(NULL, &hd, 200, &none) || best_pick_is_ideal(&(BestRate){ 0 }, &hd, 200, &none)) {
    printf("FAIL empty rate\n");
    fails++;
  }
  printf(fails ? "%d failed\n" : "all passed\n", fails);
  return fails != 0;
}
