/* the lists of subtitles for a video: an answer with many languages keeps every one of them */
#include "core/stremio.h"
#include "core/subs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void stub_body(const unsigned char *b, size_t n);
extern cJSON *stub_addons;

static SubEntry *got;
static int gotN, done;
static void on_list(SubEntry *l, int n, int ok, void *ud) {
  (void)ud;
  assert(ok);
  got = l, gotN = n, done = 1;
}
static void on_find(SubEntry *l, int n, int final, int ok, int preferredPending, const SubFindSource *sources, int nsrc,
                    void *ud) {
  (void)ok, (void)preferredPending, (void)sources, (void)nsrc, (void)ud;
  free(got);
  got = l, gotN = n, done = final;
}
/* an answer with `each` files for each of the first `langs` languages, one language after the other */
static void answer(int langs, int each) {
  size_t cap = (size_t)langs * (size_t)each * 80 + 64, at = 0;
  char *b = malloc(cap);
  const char *name;
  at += (size_t)snprintf(b, cap, "{\"subtitles\":[");
  for (int l = 0; l < langs; l++)
    for (int k = 0; k < each; k++)
      at += (size_t)snprintf(b + at, cap - at, "%s{\"lang\":\"%s\",\"url\":\"http://test.invalid/%d/%d.srt\"}",
                             l || k ? "," : "", subs_lang_option(l, &name), l, k);
  at += (size_t)snprintf(b + at, cap - at, "]}");
  stub_body((const unsigned char *)b, at);
  free(b);
}
static void wait_done(void) {
  for (int i = 0; i < 5000 && !done; i++) {
    subs_pump();
    usleep(1000);
  }
  assert(done);
}
/* how many of the first `langs` languages have at least `least` files, each file listed once, numbered 1, 2, 3... */
static int have(int langs, int least) {
  int ok = 0;
  for (int l = 0; l < langs; l++) {
    const char *name, *code = subs_lang_option(l, &name);
    int n = 0, sum = 0;
    for (int i = 0; i < gotN; i++)
      if (!strcmp(got[i].lang, code))
        n++, sum += got[i].n;
    assert(n <= 12 && sum == n * (n + 1) / 2);
    ok += n >= least;
  }
  return ok;
}
static void check(const char *what, int langs, int least, int total) {
  int ok = have(langs, least);
  if (ok != langs || gotN != total) {
    printf("FAILED: %s: %d of %d languages with %d files, %d files\n", what, ok, langs, least, gotN);
    exit(1);
  }
  free(got);
  got = NULL, gotN = done = 0;
}
int main(void) {
  /* the built-in list */
  answer(46, 10);
  subs_list("series", "tt1:1:1", on_list, NULL);
  wait_done();
  check("built-in, 46 languages", 46, 10, 460);
  answer(3, 20);
  subs_list("movie", "tt1", on_list, NULL);
  wait_done();
  check("built-in, 12 for each language", 3, 12, 36);

  /* the provider's own codes: both Spanish ones are Spanish, by their own names */
  static const char es[] = "{\"subtitles\":[{\"lang\":\"spn\",\"url\":\"http://test.invalid/1\"},"
                           "{\"lang\":\"spl\",\"url\":\"http://test.invalid/2\"}]}";
  stub_body((const unsigned char *)es, sizeof es - 1);
  subs_list("movie", "tt1", on_list, NULL);
  wait_done();
  assert(gotN == 2 && !strcmp(got[0].lang, "spa") && !strcmp(got[1].lang, "spa"));
  assert(!strcmp(got[0].name, "Spanish (EU)") && !strcmp(got[1].name, "Spanish (LA)"));
  free(got);
  got = NULL, gotN = done = 0;

  /* an add-on's */
  stub_addons = cJSON_CreateArray();
  cJSON_AddItemToArray(stub_addons, cJSON_CreateObject());
  const SubQuery q = { .type = "movie", .vid = "tt1" };
  answer(20, 14);
  subs_find(&q, NULL, 0, "", on_find, NULL);
  wait_done();
  check("add-on, 12 for each language", 20, 12, 240);
  answer(60, 12);
  subs_find(&q, NULL, 0, "", on_find, NULL);
  wait_done();
  check("add-on, 60 languages", 60, 6, 400);
  cJSON_Delete(stub_addons);
  puts("subtitle lists: ok");
  return 0;
}
