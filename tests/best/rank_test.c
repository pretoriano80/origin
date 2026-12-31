/* The ranking order (Settings > Playback > Automatic pick): "picture" keeps the web app's score, "lang" and "custom"
   rank by criteria in the user's order, and the order setting is read the same way everywhere. tests/best/rank.sh
   builds and runs it. */
#include "core/best.h"
#include <stdio.h>
#include <string.h>

const char *T(const char *en) {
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

extern int sb_pure_truehd_off; /* best.c in the test build: Settings > Audio > TrueHD sound Off */
static int fails;
static const TvCaps TV4K = { 2160, 1, 1, 1, 1, 1, 0, 0 };
static const TvCaps TVNODV = { 2160, 1, 0, 1, 1, 1, 0, 0 };
static const TvCaps TVDVONLY = { 2160, 0, 1, 1, 1, 1, 0, 0 }; /* Dolby Vision but no HDR10 reported (Android reads
                                                                   them apart) */
static const TvCaps TVNOTHD = { 2160, 1, 1, 1, 1, 0, 0, 0 }; /* webOS: TrueHD never counted */
static const TvCaps TVNOAV1 = { 2160, 1, 1, 0, 1, 1, 0, 0 };
static const TvCaps *tvc = &TV4K; /* the TV and the line the next picks are made on */
static double lineMbps = 500;
static double durMin = 100; /* the running time the next picks use, in minutes */
static Stream mk(const char *name, const char *title, double sizeGb, int p2p) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.name, sizeof s.name, "%s", name);
  snprintf(s.title, sizeof s.title, "%s", title);
  snprintf(s.url, sizeof s.url, "https://x/%s", title);
  s.size = sizeGb * 1e9;
  s.p2p = p2p;
  return s;
}
/* the index the order picks among the streams (-1 nothing) */
static int pick(const char *rank, const char *list, const char *lang, Stream *st, int n) {
  const Stream *ptr[8];
  for (int i = 0; i < n; i++)
    ptr[i] = &st[i];
  BestOrder o;
  best_order_for(rank, list, &o);
  BestLangs L = { "", "", "" };
  if (lang)
    snprintf(L.pri, sizeof L.pri, "%s", lang);
  BestRate r;
  const Stream *b = best_pick_o(ptr, n, durMin, tvc, lineMbps, &r, &L, &o);
  return b ? (int)(b - st) : -1;
}
/* the same with the preferences: ceiling (p), ticked source types (BEST_Q_*, 0 all) and stream type (0 both, 1 debrid,
   2 p2p) */
static int pickp(const char *rank, const char *list, Stream *st, int n, int res, unsigned qmask, int stype) {
  const Stream *ptr[8];
  for (int i = 0; i < n; i++)
    ptr[i] = &st[i];
  BestOrder o;
  best_order_for(rank, list, &o);
  o.res = res;
  o.qmask = qmask;
  o.stype = stype;
  BestLangs L = { "", "", "" };
  BestRate r;
  const Stream *b = best_pick_o(ptr, n, durMin, tvc, lineMbps, &r, &L, &o);
  return b ? (int)(b - st) : -1;
}
static void want(const char *what, int got, int exp) {
  if (got != exp) {
    printf("FAIL %s: picked #%d, want #%d\n", what, got, exp);
    fails++;
  } else
    printf("ok   %s\n", what);
}
static void order(const char *list, const char *exp) {
  BestOrder o;
  best_order_parse(list, &o);
  char got[64] = "";
  best_order_format(&o, got, sizeof got);
  if (strcmp(got, exp) || o.n != 6) {
    printf("FAIL parse(\"%s\") = %s, want %s\n", list ? list : "(null)", got, exp);
    fails++;
  } else
    printf("ok   parse \"%s\"\n", list ? list : "(null)");
}
int main(void) {
  /* the language against the picture: a 2160p stream with no language named, a 1080p one in Portuguese */
  Stream lg[2] = { mk("A", "Movie 2160p WEB-DL HDR10 English", 20, 0),
                   mk("B", "Movie 1080p WEB-DL Dublado Portuguese", 8, 0) };
  want("picture: 4K English beats 1080p Portuguese (the web app's rule)", pick("picture", "", "pob", lg, 2), 0);
  want("picture: the same with the setting unknown", pick("", "", "pob", lg, 2), 0);
  want("lang: 1080p Portuguese beats 4K English", pick("lang", "", "pob", lg, 2), 1);
  want("custom lang first: 1080p Portuguese beats 4K English", pick("custom", "lang,res", "pob", lg, 2), 1);
  want("custom res first: 4K English wins", pick("custom", "res,lang", "pob", lg, 2), 0);
  want("lang with no wanted language: the resolution decides", pick("lang", "", NULL, lg, 2), 0);
  /* quality */
  Stream q[2] = { mk("A", "Movie 2160p WEB-DL", 15, 0), mk("B", "Movie 1080p BluRay REMUX", 25, 0) };
  want("custom quality first: the remux", pick("custom", "quality", NULL, q, 2), 1);
  want("custom default res first: 4K", pick("custom", "res", NULL, q, 2), 0);
  /* size: the bigger file (its bitrate) first */
  Stream sz[3] = { mk("A", "Movie 2160p WEB-DL", 6, 0), mk("B", "Movie 1080p WEB-DL", 12, 0),
                   mk("C", "Movie 1080p WEB-DL", 0, 0) };
  want("custom size first: the biggest file", pick("custom", "size", NULL, sz, 3), 1);
  Stream un[3] = { mk("A", "Movie 1080p WEB-DL", 0, 0), mk("B", "Movie 1080p WEB-DL", 0, 0),
                   mk("C", "Movie 1080p WEB-DL", 3, 0) };
  want("custom size first: sized before several unsized", pick("custom", "size", NULL, un, 3), 2);
  want("custom size first: only unsized ones keep the list order", pick("custom", "size", NULL, un, 2), 0);
  /* however the texts count a GB, the files are compared by their bytes */
  Stream gb[2] = { mk("A", "Movie 1080p WEB-DL 60.0 GB", 64.424509440, 0), mk("B", "Movie 1080p WEB-DL", 62.9, 0) };
  lineMbps = 5000;
  want("custom size first: the bigger file, though its text says 60", pick("custom", "size", NULL, gb, 2), 0);
  lineMbps = 500;
  /* direct against P2P: a P2P stream of unknown seeds, small enough for its cap */
  Stream d[2] = { mk("A", "Movie 1080p WEB-DL", 1, 1), mk("B", "Movie 720p WEB-DL", 2, 0) };
  want("custom res first: P2P 1080p", pick("custom", "res,direct", NULL, d, 2), 0);
  want("custom direct first: the direct 720p", pick("custom", "direct", NULL, d, 2), 1);
  d[0].p2p = 0;
  d[1].cache = STREAM_CACHE_READY;
  d[0].cache = STREAM_CACHE_UNKNOWN;
  d[0].size = d[1].size = 2e9;
  snprintf(d[0].title, sizeof d[0].title, "Movie 1080p WEB-DL");
  snprintf(d[1].title, sizeof d[1].title, "Movie 1080p WEB-DL");
  want("custom direct first: cached before unknown", pick("custom", "direct", NULL, d, 2), 1);
  d[1].cache = STREAM_CACHE_UNKNOWN;
  want("custom: level streams keep the list order", pick("custom", "addon", NULL, d, 2), 0);
  /* the muted sound comes right after the resolution, before the rest */
  Stream mu[2] = { mk("A", "Movie 1080p BluRay TrueHD", 15, 0), mk("B", "Movie 1080p WEB-DL AAC", 10, 0) };
  want("custom quality first: res, then sound that plays, then quality", pick("custom", "res,quality", NULL, mu, 2), 0);
  /* TrueHD sound: on a TV that doesn't count TrueHD its sound is muted (converted), and Off leaves it to the TV as
     any other sound */
  {
    tvc = &TVNOTHD;
    want("TrueHD converted: the TrueHD-only sound ranks below the AAC one", pick("custom", "res,quality", NULL, mu, 2),
         1);
    sb_pure_truehd_off = 1;
    want("TrueHD Off: the BluRay with TrueHD is no longer muted", pick("custom", "res,quality", NULL, mu, 2), 0);
    sb_pure_truehd_off = 0;
    tvc = &TV4K;
  }
  /* a 30 Mbps line, a 100 min film: 8 GB averages 10.7 Mbps (fits: 2.5 times that is 26.7), 40 GB 53 (does not) */
  lineMbps = 30;
  Stream fit[2] = { mk("A", "Movie 2160p WEB-DL HDR10 English", 8, 0),
                    mk("B", "Movie 1080p WEB-DL Dublado Portuguese", 40, 0) };
  want("30 Mbps, lang: Portuguese that does not fit beats English that fits", pick("lang", "", "pob", fit, 2), 1);
  want("30 Mbps, custom lang first: the same", pick("custom", "lang,quality", "pob", fit, 2), 1);
  want("30 Mbps, picture: the English 4K that fits", pick("picture", "", "pob", fit, 2), 0);
  want("30 Mbps, custom res first: fit locked, the English that fits", pick("custom", "res,lang", "pob", fit, 2), 0);
  want("30 Mbps, custom size first (lang not first): the English that fits", pick("custom", "size,lang", "pob", fit, 2),
       0);
  Stream pt[3] = { mk("A", "Movie 2160p WEB-DL Dublado Portuguese", 40, 0),
                   mk("B", "Movie 1080p WEB-DL Dublado Portuguese", 8, 0),
                   mk("C", "Movie 2160p WEB-DL English", 8, 0) };
  want("30 Mbps, lang: Portuguese that fits beats Portuguese that does not", pick("lang", "", "pob", pt, 3), 1);
  Stream pe[2] = { pt[0], pt[2] };
  want("30 Mbps, lang: ...and without it the heavy Portuguese, not the English", pick("lang", "", "pob", pe, 2), 0);
  /* ---- Dolby Vision: Auto ranks its streams first on a TV that has it, Prefer HDR10 the HDR10 ones ---- */
  {
    lineMbps = 500;
    durMin = 100;
    Stream dh[3] = { mk("A", "Movie 2160p WEB-DL DV EAC3 5.1", 20, 0),
                     mk("B", "Movie 2160p WEB-DL HDR10 EAC3 5.1", 20, 0),
                     mk("C", "Movie 2160p WEB-DL EAC3 5.1", 20, 0) };
    want("Dolby Vision TV, Auto: the Dolby Vision stream", pick("picture", "", NULL, dh, 3), 0);
    best_set_dv_prefer(1);
    want("Dolby Vision TV, Prefer HDR10: the HDR10 stream", pick("picture", "", NULL, dh, 3), 1);
    Stream dv2[2] = { dh[0], dh[2] };
    want("Dolby Vision TV, Prefer HDR10: Dolby Vision still beats a plain picture", pick("picture", "", NULL, dv2, 2),
         0);
    tvc = &TVNODV;
    want("TV without Dolby Vision: the HDR10 stream either way", pick("picture", "", NULL, dh, 3), 1);
    best_set_dv_prefer(0);
    want("TV without Dolby Vision, Auto: the HDR10 stream", pick("picture", "", NULL, dh, 3), 1);
    tvc = &TVDVONLY;
    want("Dolby Vision without HDR10 reported, Auto: the Dolby Vision stream", pick("picture", "", NULL, dh, 3), 0);
    best_set_dv_prefer(1);
    want("Dolby Vision without HDR10 reported, Prefer HDR10: the same ranking as Auto",
         pick("picture", "", NULL, dh, 3), 0);
    want("Dolby Vision without HDR10 reported, Prefer HDR10: Dolby Vision beats a plain picture",
         pick("picture", "", NULL, dv2, 2), 0);
    best_set_dv_prefer(0);
    tvc = &TV4K;
    /* the profile tags: a hybrid named HDR.DVP8 is Dolby Vision, so Prefer HDR10 does not take it for HDR10 */
    Stream hy[2] = { mk("A", "Movie 2160p WEB-DL HDR.DVP8 EAC3 5.1", 20, 0),
                     mk("B", "Movie 2160p WEB-DL HDR10 EAC3 5.1", 20, 0) };
    want("Dolby Vision TV, Auto: HDR.DVP8 is Dolby Vision, it comes first", pick("picture", "", NULL, hy, 2), 0);
    best_set_dv_prefer(1);
    want("Dolby Vision TV, Prefer HDR10: HDR.DVP8 is not HDR10, the HDR10 stream wins",
         pick("picture", "", NULL, hy, 2), 1);
    best_set_dv_prefer(0);
    char hl[32];
    best_hdr_of("Movie 2160p HDR.DVP8", hl, sizeof hl);
    want("dvp8 reads as DV", !strcmp(hl, "DV"), 1);
    best_hdr_of("Movie 2160p DVP7 HDR10", hl, sizeof hl);
    want("dvp7 with HDR10 reads as DV and HDR10", !strcmp(hl, "DV \xc2\xb7 HDR10"), 1);
    best_hdr_of("Movie 2160p DVP5", hl, sizeof hl);
    want("dvp5 reads as DV", !strcmp(hl, "DV"), 1);
    best_hdr_of("Movie 2160p HDR10 dvpn8 xdvp8 dvp80 dvp", hl, sizeof hl);
    want("dvp inside other words is not Dolby Vision", !strcmp(hl, "HDR10"), 1);
  }
  /* ---- the headroom: a sized direct file needs 2.5 times its average bitrate (P2P and unsized streams 1.3) ---- */
  {
    /* the report: 80-100 Mbps wifi buffered 50-60 GB films. A 150 min film on 90 Mbps, Hindi wanted: the 58 GB remux
       (51.6 Mbps, needs 129) is out, the 22 GB 4K Hindi WEB-DL (19.6, needs 49) plays: same picture, same language */
    durMin = 150;
    lineMbps = 90;
    Stream rep[4] = { mk("A", "Movie 2160p BluRay REMUX DV HDR10 TrueHD Atmos 7.1 Hindi", 58, 0),
                      mk("B", "Movie 2160p WEB-DL DV HDR10 EAC3 Atmos 5.1 Hindi", 22, 0),
                      mk("C", "Movie 2160p BluRay x265 HDR10 EAC3 5.1 English", 30, 0),
                      mk("D", "Movie 1080p BluRay REMUX TrueHD 7.1 Hindi", 35, 0) };
    want("90 Mbps, 150 min: not the 58 GB remux, the 4K Hindi WEB-DL (picture)", pick("picture", "", "hin", rep, 4), 1);
    want("90 Mbps, 150 min: the same (lang)", pick("lang", "", "hin", rep, 4), 1);
    want("90 Mbps, 150 min: the same (custom res,lang)", pick("custom", "res,lang", "hin", rep, 4), 1);
    lineMbps = 300;
    want("300 Mbps: the 58 GB remux carries (picture)", pick("picture", "", "hin", rep, 4), 0);
    want("300 Mbps: the 58 GB remux carries (lang)", pick("lang", "", "hin", rep, 4), 0);
    /* nothing at 4K fits: the lighter 1080p in the same language (the fit comes before the resolution) */
    lineMbps = 90;
    Stream only[2] = { rep[0], mk("E", "Movie 1080p WEB-DL EAC3 5.1 Hindi", 12, 0) };
    want("90 Mbps, only the heavy 4K: the 1080p that fits (picture)", pick("picture", "", "hin", only, 2), 1);
    want("90 Mbps, only the heavy 4K: the 1080p that fits (lang)", pick("lang", "", "hin", only, 2), 1);
    want("90 Mbps, the heavy 4K alone: still played (a stream that does not fit is not left out)",
         pick("picture", "", "hin", only, 1), 0);
    /* nothing fits on 60 Mbps (the 1080p remux, 31.1 Mbps, needs 78): the highest resolution, not the lighter 1080p */
    lineMbps = 60;
    Stream nofit[2] = { rep[3], rep[0] };
    want("60 Mbps, nothing fits: the 4K remux, the top resolution", pick("picture", "", "hin", nofit, 2), 1);
    /* 50 GB, 150 min (44.4 Mbps) on 100 Mbps: 2.0 would let it in (89), 2.5 does not (111); labelled only "BluRay" */
    lineMbps = 100;
    Stream bd[2] = { mk("A", "Movie 2160p UHD BluRay HDR10 TrueHD Atmos 7.1", 50, 0),
                     mk("B", "Movie 2160p WEB-DL HDR10 EAC3 Atmos 5.1", 20, 0) };
    want("100 Mbps, 150 min: a 50 GB BluRay is out, the 4K WEB-DL plays", pick("picture", "", NULL, bd, 2), 1);
    /* a 24 GB 4K WEB-DL, 120 min (26.7 Mbps) on 60 Mbps: 2.0 lets it in (53), 2.5 does not (67): the lighter 4K */
    durMin = 120;
    lineMbps = 60;
    Stream web[2] = { mk("A", "Movie 2160p WEB-DL HDR10 EAC3 Atmos 5.1", 24, 0),
                      mk("B", "Movie 2160p WEB-DL HDR10 EAC3 Atmos 5.1", 12, 0) };
    want("60 Mbps, 120 min: the 12 GB 4K WEB-DL, not the 24 GB one", pick("picture", "", NULL, web, 2), 1);
    lineMbps = 70;
    want("70 Mbps: the 24 GB one carries", pick("picture", "", NULL, web, 2), 0);
    /* a stream whose size is not named keeps 1.3 (its 22 Mbps for 4K is a guess): on 40 Mbps the unsized 4K fits
       (28.6), so it beats the sized 1080p; at 2.5 (55) it would not */
    lineMbps = 40;
    Stream uns[2] = { mk("A", "Movie 2160p WEB-DL HDR10 EAC3 5.1", 0, 0),
                      mk("B", "Movie 1080p WEB-DL EAC3 5.1", 8, 0) };
    want("40 Mbps: an unsized 4K keeps the old headroom", pick("picture", "", NULL, uns, 2), 0);
    /* P2P keeps 1.3: an 8 GB, 100 min swarm of 10 seeds (cap 17 Mbps) needs 13.9 there (26.7 at 2.5), so with P2P
       preferred it still beats the direct stream */
    durMin = 100;
    lineMbps = 500;
    Stream sw[2] = { mk("A", "Movie 1080p WEB-DL seeds: 10", 8, 1), mk("B", "Movie 1080p WEB-DL", 8, 0) };
    want("P2P preferred: a 10-seed swarm still fits with its own headroom", pickp("picture", "", sw, 2, 0, 0, 2), 0);
    /* ...and so does a p2p:// address an addon gave as its url (no P2P flag): 20 GB, 100 min (26.7 Mbps) on 60 Mbps
       needs 34.7 at 1.3 (66.7 at 2.5) */
    lineMbps = 60;
    Stream pu[2] = { mk("A", "Movie 1080p WEB-DL", 20, 0), mk("B", "Movie 1080p WEB-DL", 8, 0) };
    snprintf(pu[0].url, sizeof pu[0].url, "p2p://0123456789abcdef0123456789abcdef01234567/0?");
    want("P2P preferred: a p2p:// url keeps the swarm's headroom", pickp("picture", "", pu, 2, 0, 0, 2), 0);
    /* the early pick follows the same rule */
    tvc = &TV4K;
    BestRate r;
    BestLangs L = { "hin", "", "" };
    int ok = best_rate(&rep[0], tvc, 90, 150, &r);
    want("early: the 58 GB remux on 90 Mbps is no early pick", ok && best_pick_is_ideal(&r, tvc, 90, &L), 0);
    ok = best_rate(&rep[0], tvc, 300, 150, &r);
    want("early: ...on 300 Mbps it is", ok && best_pick_is_ideal(&r, tvc, 300, &L), 1);
    ok = best_rate(&rep[1], tvc, 90, 150, &r);
    want("early: the 22 GB 4K Hindi WEB-DL on 90 Mbps is", ok && best_pick_is_ideal(&r, tvc, 90, &L), 1);
    durMin = 100;
  }
  /* a picture that cannot play here (AV1 without the decoder) does not win on size or quality */
  tvc = &TVNOAV1;
  lineMbps = 500;
  Stream av[2] = { mk("A", "Movie 1080p BluRay REMUX AV1", 30, 0), mk("B", "Movie 1080p WEB-DL x264", 6, 0) };
  want("custom quality first: the stream that plays, not the AV1 remux", pick("custom", "quality,size", NULL, av, 2), 1);
  want("custom size first: the stream that plays", pick("custom", "size", NULL, av, 2), 1);
  want("lang: the stream that plays", pick("lang", "", NULL, av, 2), 1);
  BestRate ar;
  want("AV1 without the decoder is told as no picture", best_rate(&av[0], tvc, 500, 100, &ar) && ar.noPicture, 1);
  want("the other is not", best_rate(&av[1], tvc, 500, 100, &ar) && !ar.noPicture, 1);
  tvc = &TV4K;
  /* ---- the preferences ---- */
  {
    Stream rs[3] = { mk("A", "Movie 2160p WEB-DL", 20, 0), mk("B", "Movie 1080p WEB-DL", 8, 0),
                     mk("C", "Movie 720p WEB-DL", 4, 0) };
    want("pref res auto: 4K", pickp("picture", "", rs, 3, 0, 0, 0), 0);
    want("pref res 1080 on a 4K TV: the 1080p, never the 2160p", pickp("picture", "", rs, 3, 1080, 0, 0), 1);
    want("pref res 1080, custom order: the 1080p", pickp("custom", "res", rs, 3, 1080, 0, 0), 1);
    want("pref res 720: the 720p", pickp("lang", "", rs, 3, 720, 0, 0), 2);
    want("pref res 2160 on a 4K TV: 4K", pickp("picture", "", rs, 3, 2160, 0, 0), 0);
    int only4k = pickp("picture", "", rs, 1, 1080, 0, 0);
    want("pref res 1080: only a 2160p stream: nothing", only4k, -1);
    const TvCaps *keep = tvc;
    tvc = &TVNOAV1;
    TvCaps hd = *tvc;
    hd.maxRes = 1080;
    tvc = &hd;
    want("pref res 2160 on a 1080 panel: still 1080p (the panel is the limit)", pickp("picture", "", rs, 3, 2160, 0, 0),
         1);
    tvc = keep;
    /* the effective ceiling and the early pick */
    BestOrder so;
    best_order_for("picture", "", &so);
    so.res = 1080;
    best_set_order(&so);
    BestRate r;
    BestLangs L = { "", "", "" };
    const Stream *g1 = &rs[1], *g0 = &rs[0];
    (void)g0;
    int ok = best_rate(g1, tvc, lineMbps, 100, &r);
    want("early: the 1080p is ideal under a 1080 ceiling on a 4K TV", ok && best_pick_is_ideal(&r, tvc, lineMbps, &L), 1);
    best_set_order(NULL);
    want("early: ...and not without the ceiling (the panel is 2160)", ok && best_pick_is_ideal(&r, tvc, lineMbps, &L), 0);
    so.res = 0;
    so.stype = 2;
    best_set_order(&so);
    ok = best_rate(&rs[0], tvc, lineMbps, 100, &r);
    want("early: never with P2P preferred", ok && best_pick_is_ideal(&r, tvc, lineMbps, &L), 0);
    so.stype = 0;
    so.qmask = BEST_Q_BLURAY | BEST_Q_REMUX;
    best_set_order(&so);
    ok = best_rate(&rs[0], tvc, lineMbps, 100, &r);
    want("early: not for an unticked source (WEB)", ok && best_pick_is_ideal(&r, tvc, lineMbps, &L), 0);
    best_set_order(NULL);
    want("pref helpers (defaults): auto, all four, both", best_pref_res() == 0 && best_pref_quality_mask() == 15u &&
                                                           best_pref_stream_type() == 0, 1);
  }
  {
    /* source types: the unticked one goes to the bottom, even at a higher resolution; alone it is still picked */
    Stream qs[2] = { mk("A", "Movie 2160p BluRay", 20, 0), mk("B", "Movie 1080p WEB-DL", 8, 0) };
    unsigned noBluray = BEST_Q_REMUX | BEST_Q_WEB | BEST_Q_HDTV;
    want("quality all ticked: the 4K bluray", pickp("picture", "", qs, 2, 0, 0, 0), 0);
    want("quality bluray unticked: the web stream (picture)", pickp("picture", "", qs, 2, 0, noBluray, 0), 1);
    want("quality bluray unticked: the web stream (lang)", pickp("lang", "", qs, 2, 0, noBluray, 0), 1);
    want("quality bluray unticked: the web stream (custom res first)", pickp("custom", "res", qs, 2, 0, noBluray, 0), 1);
    want("quality bluray unticked, alone: still picked", pickp("picture", "", qs, 1, 0, noBluray, 0), 0);
    Stream un2[2] = { mk("A", "Movie 2160p", 20, 0), mk("B", "Movie 1080p WEB-DL", 8, 0) };
    want("quality: a stream naming no source is not pushed down", pickp("picture", "", un2, 2, 0, noBluray, 0), 0);
    want("source of a label", !strcmp(best_source_of("Movie.1080p.BluRay.REMUX"), "REMUX") &&
                                   !strcmp(best_source_of("x 1080p BDRip"), "Blu-ray") &&
                                   !strcmp(best_source_of("WEB-DL"), "WEB") && !strcmp(best_source_of("HDTV x264"), "HDTV") &&
                                   !strcmp(best_source_of("Movie 1080p"), ""), 1);
  }
  {
    /* stream type */
    Stream st[2] = { mk("A", "Movie 1080p WEB-DL seeds: 300", 8, 1), mk("B", "Movie 1080p WEB-DL", 8, 0) };
    st[1].cache = STREAM_CACHE_READY;
    want("both: the cached direct stream beats the swarm", pickp("picture", "", st, 2, 0, 0, 0), 1);
    want("debrid: the direct stream", pickp("picture", "", st, 2, 0, 0, 1), 1);
    want("debrid: only P2P: nothing", pickp("picture", "", st, 1, 0, 0, 1), -1);
    want("debrid: only P2P, custom: nothing", pickp("custom", "direct", st, 1, 0, 0, 1), -1);
    want("p2p preferred: the healthy swarm (picture)", pickp("picture", "", st, 2, 0, 0, 2), 0);
    want("p2p preferred: the healthy swarm (lang)", pickp("lang", "", st, 2, 0, 0, 2), 0);
    want("p2p preferred: custom direct first: the swarm", pickp("custom", "direct", st, 2, 0, 0, 2), 0);
    want("p2p preferred: custom res first, level: swarm kept as the list order", pickp("custom", "res,quality", st, 2, 0, 0, 2), 0);
    Stream thin[2] = { mk("A", "Movie 1080p WEB-DL seeds: 2", 8, 1), mk("B", "Movie 720p WEB-DL", 4, 0) };
    want("p2p preferred: a thin swarm is still left out", pickp("picture", "", thin, 2, 0, 0, 2), 1);
    Stream hi[2] = { mk("A", "Movie 720p WEB-DL seeds: 300", 3, 1), mk("B", "Movie 2160p WEB-DL", 20, 0) };
    hi[1].cache = STREAM_CACHE_READY;
    want("p2p preferred: after the line fit, P2P beats a higher direct picture", pickp("picture", "", hi, 2, 0, 0, 2), 0);
    want("both: the 2160p direct", pickp("picture", "", hi, 2, 0, 0, 0), 1);
    /* three kinds, in the user's order: debrid (cached), direct http(s), P2P; the same quality, so only the kind
     * decides */
    Stream k3[3] = { mk("A", "Movie 1080p WEB-DL seeds: 300", 8, 1), mk("B", "Movie 1080p WEB-DL", 8, 0),
                     mk("C", "Movie 1080p WEB-DL", 8, 0) };
    k3[1].cache = STREAM_CACHE_UNKNOWN; /* B: a plain direct link */
    k3[2].cache = STREAM_CACHE_READY; /* C: debrid */
    want("kind of a stream",
         best_stream_kind(&k3[0]) == BEST_K_P2P && best_stream_kind(&k3[1]) == BEST_K_DIRECT &&
             best_stream_kind(&k3[2]) == BEST_K_DEBRID,
         1);
    Stream vk = mk("D", "Movie 1080p WEB-DL", 8, 0);
    vk.debridVerified = 1;
    want("kind: the addon says it is debrid", best_stream_kind(&vk) == BEST_K_DEBRID, 1);
    want("stype parse",
         best_stype_parse("both") == 0 && best_stype_parse("debrid") == 1 && best_stype_parse("p2p") == 2 &&
             best_stype_parse("direct") == 3 && best_stype_parse("debridp2p") == 4 &&
             best_stype_parse("directp2p") == 5 && best_stype_parse("p2pdirect") == 6 &&
             best_stype_parse("nop2pdirect") == 7 && best_stype_parse("x") == 0 && best_stype_parse(NULL) == 0,
         1);
    /* the order, in the stream type criterion of an advanced order (BEST_C_DIRECT first) and in the picture ranking */
    static const struct {
      int stype, win;
      const char *what;
    } K[] = { { 0, 2, "Debrid, Direct, P2P" }, { 1, 2, "Debrid, Direct, no P2P" }, { 2, 0, "P2P, Debrid, Direct" },
              { 3, 1, "Direct, Debrid, P2P" }, { 4, 2, "Debrid, P2P, Direct" },    { 5, 1, "Direct, P2P, Debrid" },
              { 6, 0, "P2P, Direct, Debrid" }, { 7, 1, "Direct, Debrid, no P2P" } };
    for (int i = 0; i < 8; i++) {
      char w[96];
      snprintf(w, sizeof w, "type order %s (custom)", K[i].what);
      want(w, pickp("custom", "direct", k3, 3, 0, 0, K[i].stype), K[i].win);
    }
    for (int i = 2; i < 8; i++) {
      char w[96];
      snprintf(w, sizeof w, "type order %s (picture: before the resolution)", K[i].what);
      want(w, pickp("picture", "", k3, 3, 0, 0, K[i].stype), K[i].win);
    }
    want("type order: with a lower kind alone, it is still picked", pickp("custom", "direct", k3, 1, 0, 0, 3), 0);
    want("type order, never P2P: only P2P: nothing", pickp("custom", "direct", k3, 1, 0, 0, 7), -1);
    want("type order Direct first, picture: a higher picture still waits behind the kind (res after kind)",
         pickp("picture", "", (Stream[]){ mk("A", "Movie 2160p WEB-DL", 20, 0), mk("B", "Movie 1080p WEB-DL", 8, 0) },
               2, 0, 0, 3),
         0); /* (both direct: level on the kind, then the resolution) */
    /* the early pick: only a stream of the kind wanted first */
    {
      BestOrder so;
      best_order_for("picture", "", &so);
      so.stype = 3;
      best_set_order(&so);
      BestRate rr;
      BestLangs NL = { "", "", "" };
      Stream e1 = mk("E", "Movie 2160p WEB-DL", 20, 0), e2 = e1;
      e2.cache = STREAM_CACHE_READY;
      int ok1 = best_rate(&e1, tvc, lineMbps, 100, &rr);
      want("early: Direct first: a direct stream", ok1 && best_pick_is_ideal(&rr, tvc, lineMbps, &NL), 1);
      int ok2 = best_rate(&e2, tvc, lineMbps, 100, &rr);
      want("early: Direct first: a debrid one is not (a direct one may still come)",
           ok2 && best_pick_is_ideal(&rr, tvc, lineMbps, &NL), 0);
      best_set_order(NULL);
    }
    BestRate r;
    BestLangs L = { "pob", "", "" };
    Stream bd = mk("A", "Movie 1080p BluRay Dublado Portuguese", 8, 0);
    bd.cache = STREAM_CACHE_READY;
    best_rate(&bd, tvc, lineMbps, 100, &r);
    char badge[96];
    best_badge(&r, &L, badge, sizeof badge);
    want("badge text", !strcmp(badge, "pob \xc2\xb7 1080p \xc2\xb7 Blu-ray \xc2\xb7 Debrid"), 1);
    if (strcmp(badge, "pob \xc2\xb7 1080p \xc2\xb7 Blu-ray \xc2\xb7 Debrid"))
      printf("     badge = %s\n", badge);
    best_badge(&r, NULL, badge, sizeof badge);
    want("badge without languages", !strcmp(badge, "1080p \xc2\xb7 Blu-ray \xc2\xb7 Debrid"), 1);
    best_rate(&st[0], tvc, lineMbps, 100, &r);
    best_badge(&r, NULL, badge, sizeof badge);
    want("badge P2P", !strcmp(badge, "1080p \xc2\xb7 WEB \xc2\xb7 P2P"), 1);
  }
  /* the setting's parser */
  order("lang,res,quality,size,direct,addon", "lang,res,quality,size,direct,addon");
  order("", "res,lang,quality,size,direct,addon");
  order(NULL, "res,lang,quality,size,direct,addon");
  order("size,direct", "size,direct,res,lang,quality,addon");
  order("size,size,quality,size", "size,quality,res,lang,direct,addon");
  order("bogus,,;;,lang,nonsense", "lang,res,quality,size,direct,addon");
  order("DIRECT, Quality ,x", "direct,quality,res,lang,size,addon");
  order("\xff\xfe,,,,", "res,lang,quality,size,direct,addon");
  order("addon,direct,size,quality,res,lang", "addon,direct,size,quality,res,lang");
  BestOrder o;
  best_order_for("picture", "lang", &o);
  if (!o.picture) {
    puts("FAIL picture order");
    fails++;
  }
  best_order_for("lang", "size", &o);
  if (o.picture || o.c[0] != BEST_C_LANG || o.c[1] != BEST_C_RES) {
    puts("FAIL lang order");
    fails++;
  }
  best_order_for("what", "size", &o);
  if (!o.picture) {
    puts("FAIL an unknown rank is picture");
    fails++;
  }
  puts(fails ? "FAILED" : "all passed");
  return fails != 0;
}
