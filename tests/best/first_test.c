/* BestFirst: "First in the addon's list" takes the first playable stream of the lowest addon, in the order the addon
   returned it, whatever its score (a cam, a huge file, an uncached link are all taken), and holds the pick back until
   every addon before it has answered or the wait runs out. Exits 1 on the first failure. */
#include "core/best.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what best.c needs from the rest of the app (as best_test.c) */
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
static void mk(Stream *s, const char *name, const char *url) {
  memset(s, 0, sizeof *s);
  snprintf(s->name, sizeof s->name, "%s", name);
  snprintf(s->url, sizeof s->url, "%s", url);
}
static void check(const char *what, int cond) {
  if (!cond) {
    printf("FAIL %s\n", what);
    fails++;
  } else
    printf("ok   %s\n", what);
}
static int not_limit(const Stream *s) {
  return strcmp(s->name, "limit") != 0;
}
static void expect(const char *what, const BestFirst *f, int waitedOut, const char *want, int wantAt) {
  int at = -9;
  const Stream *got = best_first_ready(f, waitedOut, &at);
  check(what, want ? got && !strcmp(got->name, want) && at == wantAt : got == NULL);
}

int main(void) {
  static BestFirst f;
  Stream s[4];

  best_first_reset(&f);
  mk(&s[0], "a second", "http://a/2");
  mk(&s[1], "a first", "http://a/1");
  best_first_offer(&f, s, 2, 0, NULL, NULL);
  expect("the addon's own order: the first of its list", &f, 0, "a second", 0);

  best_first_reset(&f);
  mk(&s[0], "b", "http://b/1");
  best_first_offer(&f, s, 1, 1, NULL, NULL);
  mk(&s[0], "a", "http://a/1");
  best_first_offer(&f, s, 1, 0, NULL, NULL);
  expect("the lower addon wins whatever the arrival order", &f, 0, "a", 0);

  best_first_reset(&f);
  mk(&s[0], "a", "http://a/1");
  best_first_offer(&f, s, 1, 2, NULL, NULL);
  mk(&s[0], "again", "http://a/2");
  best_first_offer(&f, s, 1, 2, NULL, NULL);
  expect("the same addon twice: the earlier one stays", &f, 1, "a", 2);

  best_first_reset(&f);
  mk(&s[0], "b 2160p REMUX HDR10", "http://b/4k");
  best_first_offer(&f, s, 1, 1, NULL, NULL);
  mk(&s[0], "a CAMRip 480p", "http://a/cam");
  best_first_offer(&f, s, 1, 0, NULL, NULL);
  expect("not ranked: a cam of an earlier addon is taken", &f, 0, "a CAMRip 480p", 0);

  best_first_reset(&f);
  mk(&s[0], "opens elsewhere", "");
  mk(&s[1], "plays", "http://a/2");
  best_first_offer(&f, s, 2, 0, NULL, NULL);
  expect("no address: the next of the same addon", &f, 0, "plays", 0);

  best_first_reset(&f);
  mk(&s[0], "limit", "http://a/limit");
  mk(&s[1], "plays", "http://a/2");
  best_first_offer(&f, s, 2, 0, not_limit, NULL);
  expect("ok() drops a stream that cannot work", &f, 0, "plays", 0);

  best_first_reset(&f);
  mk(&s[0], "opens elsewhere", "");
  mk(&s[1], "limit", "http://a/limit");
  best_first_offer(&f, s, 2, 0, not_limit, NULL);
  expect("nothing playable in a list", &f, 1, NULL, 0);
  best_first_offer(&f, s, 0, 1, NULL, NULL);
  expect("an empty list", &f, 1, NULL, 0);

  /* the wait: a later addon answers first, the earlier ones are still out */
  best_first_reset(&f);
  mk(&s[0], "c", "http://c/1");
  best_first_offer(&f, s, 1, 2, NULL, NULL);
  expect("a later addon first: held for the earlier ones", &f, 0, NULL, 0);
  best_first_answered(&f, 0);
  expect("one earlier addon answered, one still out: held", &f, 0, NULL, 0);
  best_first_answered(&f, 1);
  expect("every earlier addon answered: the later one's stream", &f, 0, "c", 2);

  /* an earlier addon answers with only unusable streams: it frees the later one */
  best_first_reset(&f);
  mk(&s[0], "c", "http://c/1");
  best_first_offer(&f, s, 1, 1, NULL, NULL);
  expect("held while addon 0 is out", &f, 0, NULL, 0);
  mk(&s[0], "limit", "http://a/limit");
  mk(&s[1], "opens elsewhere", "");
  best_first_offer(&f, s, 2, 0, not_limit, NULL);
  expect("addon 0 answered with nothing usable: the next addon's stream", &f, 0, "c", 1);

  /* an earlier addon answers empty (no part): answered() alone frees the pick */
  best_first_reset(&f);
  mk(&s[0], "c", "http://c/1");
  best_first_offer(&f, s, 1, 1, NULL, NULL);
  best_first_answered(&f, 0);
  expect("addon 0 answered empty: the next addon's stream", &f, 0, "c", 1);

  /* the 12 s wait ran out: the pick no longer waits */
  best_first_reset(&f);
  mk(&s[0], "c", "http://c/1");
  best_first_offer(&f, s, 1, 3, NULL, NULL);
  expect("before the wait runs out: held", &f, 0, NULL, 0);
  expect("the wait ran out: the first playable stream that came", &f, 1, "c", 3);

  /* an earlier addon arriving late still wins while the pick is open */
  best_first_reset(&f);
  mk(&s[0], "b", "http://b/1");
  best_first_offer(&f, s, 1, 1, NULL, NULL);
  mk(&s[0], "a", "http://a/1");
  best_first_offer(&f, s, 1, 0, NULL, NULL);
  expect("the earlier addon's stream replaces the later candidate", &f, 0, "a", 0);

  /* words to avoid: gone past while another stream may come, whatever the addon */
  best_first_reset(&f);
  mk(&s[0], "Film 1080p WEB x265-ABC", "http://a/1");
  mk(&s[1], "Film 1080p WEB x264", "http://a/2");
  best_first_offer(&f, s, 2, 0, NULL, "hdtv, x265");
  expect("a word to avoid: the next of the same addon", &f, 0, "Film 1080p WEB x264", 0);
  best_first_reset(&f);
  best_first_offer(&f, s, 1, 0, NULL, "x265");
  expect("only one with the word so far: every addon is waited for", &f, 0, NULL, 0);
  mk(&s[2], "Film 720p", "http://c/1");
  best_first_offer(&f, &s[2], 1, 2, NULL, "x265");
  expect("a later addon's without the word: held for the one between", &f, 0, NULL, 0);
  best_first_answered(&f, 1);
  expect("then it is taken before the first addon's", &f, 0, "Film 720p", 2);
  best_first_reset(&f);
  mk(&s[2], "Film x265 2160p", "http://c/1");
  best_first_offer(&f, &s[2], 1, 2, NULL, "x265");
  best_first_offer(&f, s, 1, 1, NULL, "x265");
  expect("nothing else came: the first of those with the word", &f, 1, "Film 1080p WEB x265-ABC", 1);
  best_first_reset(&f);
  best_first_offer(&f, s, 1, 0, NULL, "");
  expect("no words: the first stream", &f, 0, "Film 1080p WEB x265-ABC", 0);

  /* YouTube's own player plays few videos here: any other stream goes before it, wherever it is in the lists */
  best_first_reset(&f);
  mk(&s[0], "yt", "ytid:aqz-KE-bpKQ");
  mk(&s[1], "file", "http://a/2");
  best_first_offer(&f, s, 2, 0, NULL, NULL);
  expect("the same addon's file before YouTube's player", &f, 0, "file", 0);
  best_first_reset(&f);
  best_first_offer(&f, s, 1, 0, NULL, NULL);
  expect("only YouTube's player so far: the others are waited for", &f, 0, NULL, 0);
  expect("nobody had anything else: YouTube's player", &f, 1, "yt", 0);
  best_first_offer(&f, &s[1], 1, 1, NULL, NULL);
  expect("a later addon's file before YouTube's player", &f, 0, "file", 1);
  best_first_reset(&f);
  best_first_offer(&f, &s[1], 1, 1, NULL, NULL);
  best_first_offer(&f, s, 1, 0, NULL, NULL);
  expect("YouTube's player of an earlier addon does not take its place", &f, 0, "file", 1);

  best_first_answered(&f, -1);
  best_first_answered(&f, BEST_FIRST_ADDONS);
  check("an out-of-range addon place is ignored", 1);

  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
