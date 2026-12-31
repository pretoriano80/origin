/* What a list row shows of a stream (best_stream_tags): the tags, the size, the seeds, the languages and the tidied
   release name, read from the three kinds of text addons send. tests/best/tags.sh builds and runs it. */
#include "core/best.h"
#include <stdio.h>
#include <stdlib.h>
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

static int fails;
static void eq(const char *what, const char *got, const char *want) {
  if (strcmp(got, want)) {
    printf("FAIL %s: \"%s\", wanted \"%s\"\n", what, got, want);
    fails++;
  }
}
static void num(const char *what, double got, double want) {
  if (got < want - 0.5 || got > want + 0.5) {
    printf("FAIL %s: %.1f, wanted %.1f\n", what, got, want);
    fails++;
  }
}
static Stream mk(const char *name, const char *title, const char *file, double bytes) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.addon, sizeof s.addon, "A");
  snprintf(s.name, sizeof s.name, "%s", name);
  snprintf(s.title, sizeof s.title, "%s", title);
  snprintf(s.filename, sizeof s.filename, "%s", file);
  s.size = bytes;
  return s;
}

int main(void) {
  StreamTags t;
  /* Torrentio: the quality in the name, the size and seeds in the second line, flags last */
  Stream a =
      mk("[AD+] Torrentio\n4k DV | HDR10+",
         "Clayface.2026.2160p.WEB-DL.DV.HDR10+.DDP.Atmos.5.1.H265-BTM\n\xf0\x9f\x91\xa4 5 \xf0\x9f\x92\xbe 22.1 GB "
         "\xe2\x9a\x99\xef\xb8\x8f EXT\n\xf0\x9f\x87\xac\xf0\x9f\x87\xa7 / \xf0\x9f\x87\xaa\xf0\x9f\x87\xb8",
         "Clayface.2026.2160p.WEB-DL.DV.HDR10+.DDP.Atmos.5.1.H265-BTM.mkv", 0);
  BestLangs es = { "spa", "eng", "" };
  best_stream_tags(&a, &es, "Clayface", &t);
  eq("res", t.res, "4K");
  eq("hdr", t.hdr, "DV \xc2\xb7 HDR10+");
  eq("audio", t.audio, "EAC3 Atmos 5.1");
  eq("source", t.source, "WEB");
  eq("codec", t.codec, "HEVC");
  eq("langs", t.langs, "ES \xc2\xb7 EN");
  eq("release", t.release, "2026 2160p WEB-DL DV HDR10+ DDP Atmos 5.1 H265-BTM");
  num("size", t.sizeMB, 22630);
  num("seeds", t.seeds, 5);
  /* SELection: symbols before each line, the size in bytes, the languages as capitals */
  Stream b =
      mk("   4K \xe2\x9a\xa1\n  \xe3\x80\x88"
         "Web-dl\xe3\x80\x89 ",
         "\xe2\x9c\x8e  Clayface (2026) \n\xe2\x96\xa3  HEVC \xe2\x9c\xa6 HDR10  \xe2\x99\xac  DD+  \xe2\x99\xaf 5.1\n"
         "\xe2\x97\x88 12.5 GB \xc2\xb7 15.3 Mbps\n\xe2\x9c\x93 EN \xc2\xb7 SUB (ES)",
         "Clayface.2026.2160p.AMZN.WEB-DL.DDP5.1.HDR.H.265-CHORTLE.mkv", 12458756441.0);
  best_stream_tags(&b, NULL, "Clayface", &t);
  eq("b res", t.res, "4K");
  eq("b hdr", t.hdr, "HDR10");
  eq("b langs", t.langs, "EN");
  eq("b release", t.release, "2026 2160p AMZN WEB-DL DDP5.1 HDR H 265-CHORTLE");
  num("b size", t.sizeMB, 12800); /* (12.5 GB, as its text says) */
  /* MediaFusion: the tags written as words, no file extension, a name with a symbol in the middle */
  Stream c = mk(
      "MediaFusion | ElfHosted \xf0\x9f\xa7\xb2 AD \xe2\x9a\xa1\xef\xb8\x8f 1080p",
      "\xf0\x9f\x93\xba BluRay \n\xf0\x9f\x93\xa6 9.01 GB \n\xf0\x9f\x8c\x90 Spanish\n\xf0\x9f\x94\x97 RSS Feed: BFTW",
      "Clayface (2026) [Bluray 1080p][Esp]", 9670665360.0);
  best_stream_tags(&c, &es, "Clayface", &t);
  eq("c res", t.res, "1080p");
  eq("c source", t.source, "Blu-ray");
  eq("c langs", t.langs, "ES");
  eq("c release", t.release, "2026 [Bluray 1080p][Esp]");
  num("c size", t.sizeMB, 9226.2); /* (9.01 GB) */
  c.title[0] = 0; /* no size in the text: the bytes in thousands */
  best_stream_tags(&c, &es, "Clayface", &t);
  num("c size alone", t.sizeMB, 9902.8);
  strcpy(c.title, "Season pack 80 GB"); /* another file's */
  best_stream_tags(&c, &es, "Clayface", &t);
  num("c size in a pack", t.sizeMB, 9902.8);
  num("700 MB", best_size_mb(&c, 700e6), 700);
  /* nothing to read: the empty tags, the release from the name */
  Stream d = mk("Some stream", "", "", 0);
  best_stream_tags(&d, NULL, NULL, &t);
  eq("d res", t.res, "");
  eq("d release", t.release, "Some stream");
  num("d size", t.sizeMB, 0);
  num("d seeds", t.seeds, -1);
  /* a field cut inside an emoji (1, 2, 3 bytes of 4; 1, 2 of the 3-byte ones): the tidied name stops at the terminator
     and never reads what follows it */
  static const char *const CUT[] = { "\xf0", "\xf0\x9f", "\xf0\x9f\x8e", "\xe2", "\xe2\x9a", "\xef", "\xef\xb8" };
  for (size_t i = 0; i < sizeof CUT / sizeof CUT[0]; i++) {
    Stream e = mk("", "", "", 0);
    size_t n = strlen(CUT[i]);
    memcpy(e.filename, CUT[i], n); /* then the terminator, then what would follow it */
    memcpy(e.filename + n + 1, "LLEAKED", 8);
    best_stream_tags(&e, NULL, NULL, &t);
    if (strstr(t.release, "LEAK") || strstr(t.res, "LEAK")) {
      printf("FAIL cut %zu: read past the terminator: \"%s\"\n", i, t.release);
      fails++;
    }
  }
  /* the raw text for the details: a thousand bytes of one-letter lines (a 6-byte separator for every letter) fits any cap */
  {
    Stream r = mk("", "", "", 0);
    for (int i = 0; i < 255; i++)
      strcat(r.title, "a\n");
    for (int i = 0; i < 127; i++)
      strcat(r.name, "b\n");
    for (size_t cap = 1; cap <= 1400; cap += cap < 40 ? 1 : 97) {
      char *buf = malloc(cap); /* exact size: ASan catches a byte past it */
      memset(buf, 'X', cap);
      best_raw_text(&r, buf, cap);
      if (memchr(buf, 0, cap) == NULL) {
        printf("FAIL raw cap %zu: no terminator\n", cap);
        fails++;
      }
      free(buf);
    }
    char big[1400];
    best_raw_text(&r, big, sizeof big);
    if (strncmp(big, "b  \xc2\xb7  b", 8) || strlen(big) >= sizeof big) {
      printf("FAIL raw: \"%.20s\" (%zu)\n", big, strlen(big));
      fails++;
    }
    Stream w = mk("A\xe2\x80\x8b" "B", "one two\nthree", "f", 0);
    best_raw_text(&w, big, sizeof big);
    eq("raw joiners and lines", big, "AB  \xc2\xb7  one two  \xc2\xb7  three  \xc2\xb7  f");
  }
  /* the marks addons put before the seeds; the first kind before the others ("👤 5 👥 12": seeds and peers) */
  static const struct {
    const char *text;
    int want;
  } SEEDS[] = { { "\xf0\x9f\x93\xa6 2.1 GB \xf0\x9f\x91\xa5 145 \xf0\x9f\x94\x8d 1337x", 145 },
                { "\xf0\x9f\x92\xbe 9.1 GB \xf0\x9f\x91\xa5 12 1337x", 12 },
                { "\xf0\x9f\x8c\xb1 45", 45 },
                { "\xe2\x87\x84 45\xe2\x9d\xa6", 45 },
                { "\xf0\x9f\x91\xa5 12 \xf0\x9f\x91\xa4 5", 5 },
                { "\xf0\x9f\x8c\xb1 150 \xf0\x9f\x91\xa5 2", 150 },
                { "Seeders: 150 \xf0\x9f\x91\xa5 2", 150 },
                { "\xf0\x9f\x8c\xb1 Bio", -1 } };
  for (size_t i = 0; i < sizeof SEEDS / sizeof *SEEDS; i++) {
    Stream sd = mk("A", SEEDS[i].text, "", 0);
    best_stream_tags(&sd, NULL, "Film", &t);
    num(SEEDS[i].text, t.seeds, SEEDS[i].want);
  }
  /* a size written out, as yt-dlp's addons name their sources; a word with an x in it is none */
  eq("size 1080", best_res_of("YT-DLP Player 1920x1080\n96 - 1920x1080"), "1080p");
  eq("size 720", best_res_of("SB Player 1280x720"), "720p");
  eq("size upright", best_res_of("Player 1080x1920"), "1080p");
  eq("size 360", best_res_of("YT-DLP Player 640x360 18 - 640x360 (360p)"), "SD");
  eq("size 4K", best_res_of("Player 3840x2160"), "4K");
  eq("size named with p first", best_res_of("Film 720p 1920x1080"), "720p");
  eq("no size", best_res_of("Film x264 5x20 S01x02 maxx1080"), "");
  printf(fails ? "%d FAILED\n" : "tags: all passed\n", fails);
  return fails != 0;
}
