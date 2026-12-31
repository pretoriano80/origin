/* tests/trailerloc: which trailer a title gets (src/core/trailer.c) with a language wanted: the one its addon marks,
   the one TMDB lists, IMDb's; with a clock of its own, no network and no store */
#include <time.h>
static double now = 100;
static int test_clock(struct timespec *t) {
  t->tv_sec = (time_t)now;
  t->tv_nsec = (long)((now - (double)t->tv_sec) * 1e9);
  return 0;
}
#define clock_gettime(id, t) test_clock(t)
#include "../../src/core/trailer.c"

static int fails, tmdbKey, tmdbAsks, imdbAsks;
static const char *wanted = "pob", *dead = "";
const char *store_get(const char *key, const char *def) {
  return !strcmp(key, "trailerLang") ? wanted : def;
}
int audiolang_auto(void) {
  return 1;
}
const char *i18n_lang(void) {
  return "en";
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
int subs_parse_any(const char *txt, Cue **out) {
  return 0;
}
/* the requests out, answered by the test in order */
static struct {
  NetCb cb;
  void *ud;
  char body[900];
} Q[64];
static int nq;
static unsigned ask(NetCb cb, void *ud, const char *body) {
  Q[nq].cb = cb;
  Q[nq].ud = ud;
  snprintf(Q[nq++].body, sizeof Q[0].body, "%s", body);
  return (unsigned)nq;
}
static void answer_all(void) {
  for (int i = 0; i < nq; i++)
    Q[i].cb(*Q[i].body ? 200 : 0, (const unsigned char *)Q[i].body, strlen(Q[i].body), Q[i].ud);
  nq = 0;
}
unsigned net_get_hdr(const char *url, const char *h, NetCb cb, void *ud) {
  return ask(cb, ud, "{}");
}
unsigned net_get_timeout(const char *url, int ms, NetCb cb, void *ud) {
  return ask(cb, ud, "{}");
}
unsigned net_post_bg(const char *url, const char *b, const char *ct, const char *h, int ms, NetCb cb, void *ud) {
  return ask(cb, ud, "{}");
}
unsigned net_post_hdr_t(const char *url, const char *b, const char *ct, const char *h, int ms, NetCb cb, void *ud) {
  char out[900], id[12] = "";
  if (strstr(url, "imdb")) {
    imdbAsks++;
    return ask(cb, ud,
               "{\"data\":{\"title\":{\"primaryVideos\":{\"edges\":[{\"node\":{\"contentType\":{\"id\":\"trailer\"},"
               "\"playbackURLs\":[{\"url\":\"http://imdb/en\",\"mimeType\":\"video/mp4\",\"videoDefinition\":"
               "\"DEF_480p\"}]}}]}}}}");
  }
  sscanf(b, "{\"videoId\":\"%11s", id);
  snprintf(out, sizeof out,
           "{\"streamingData\":{\"formats\":[{\"itag\":18,\"mimeType\":\"video/mp4\",\"url\":\"http://yt/%s\"}]}}", id);
  return ask(cb, ud, *id && strstr(dead, id) ? "{}" : out);
}
void net_cancel(unsigned id) {}
int tmdb_has_key(void) {
  return tmdbKey;
}
unsigned tmdb_request(const char *path, NetCb cb, void *ud) {
  tmdbAsks++;
  return ask(cb, ud, "{}");
}
TmdbTitleRef tmdb_find_result(const cJSON *find, const char *type) {
  return (TmdbTitleRef){ "movie", 1 };
}
unsigned tmdb_title_videos(TmdbTitleRef title, const char *lang, const char *region, NetCb cb, void *ud) {
  return ask(
      cb, ud,
      !strcmp(lang, "pt") && !strcmp(region, "BR")
          ? "{\"results\":[{\"site\":\"YouTube\",\"type\":\"Trailer\",\"iso_639_1\":\"pt\",\"iso_3166_1\":\"BR\","
            "\"key\":\"tmdbtmdbtm1\"},{\"site\":\"YouTube\",\"type\":\"Teaser\",\"iso_639_1\":\"pt\",\"key\":"
            "\"tmdbtmdbtm2\"},{\"site\":\"YouTube\",\"type\":\"Trailer\",\"iso_639_1\":\"pt\",\"key\":\"tmdbtmdbtm3\"}]}"
          : "{\"results\":[]}");
}

static char got[128];
static int answers;
static void on_trailer(const Trailer *t, const char *err, void *ud) {
  answers++;
  snprintf(got, sizeof got, "%s", t ? t->url : err);
}
static void run(double secs, int answering) {
  for (double t = 0; t < secs; t += 0.1) {
    now += 0.1;
    if (answering)
      answer_all();
    trailer_tick();
  }
}
static void check(const char *what, const char *want) {
  int pass = answers == 1 && !strcmp(got, want) && !jobs;
  fails += !pass;
  printf("%s %s: %s (%d)\n", pass ? "ok  " : "FAIL", what, got, answers);
}
static void fresh(void) {
  answers = nq = tmdbAsks = imdbAsks = 0;
  got[0] = 0;
}
static void find(const char *json, const char *id) {
  cJSON *m = cJSON_Parse(json);
  fresh();
  trailer_find_meta(m, id, 1, on_trailer, NULL);
  cJSON_Delete(m); /* (nothing of the title's metadata is kept past the call) */
}
#define MARKED(a, l) \
  "{\"type\":\"movie\",\"trailers\":[{\"source\":\"" a "\",\"type\":\"Trailer\",\"lang\":\"" l "\"}]}"
int main(void) {
  find(MARKED("addonaddon1", "pt"), "tt1000001");
  run(1, 1);
  check("no TMDB key: the addon's trailer in the language", "http://yt/addonaddon1");
  find(MARKED("addonaddon1", "en"), "tt1000002");
  run(1, 1);
  check("no TMDB key, the addon's is English: IMDb's", "http://imdb/en");
  find("{\"trailers\":[{\"source\":\"addonaddon1\",\"type\":\"Trailer\"}]}", "tt1000003");
  run(1, 1);
  check("no TMDB key, the addon does not say: IMDb's", "http://imdb/en");
  tmdbKey = 1;
  find("{\"type\":\"movie\"}", "tt1000004");
  run(1, 1);
  check("TMDB's, from Brazil", "http://yt/tmdbtmdbtm1");
  dead = "deaddeaddd1";
  find(MARKED("deaddeaddd1", "pt"), "tt1000005");
  run(1, 1);
  check("the addon's does not play: TMDB's", "http://yt/tmdbtmdbtm1");
  wanted = "eng";
  find(MARKED("addonaddon1", "pt"), "tt1000001");
  run(1, 1);
  check("English again: IMDb's, not the one kept", "http://imdb/en");
  wanted = "pob";

  /* a preview: IMDb's is known already, so it does not wait for a slow answer, but the answer is kept */
  fresh();
  trailer_find_loc(NULL, "tt1000006", "movie", 1, on_trailer, NULL);
  run(3, 0);
  int early = answers == 1 && !strcmp(got, "timeout");
  run(1, 1);
  check("a preview gives up in 2.5 s", early ? "timeout" : "-");
  fresh();
  trailer_find_loc(NULL, "tt1000006", "movie", 1, on_trailer, NULL);
  run(0.1, 0);
  check("the next time it is there at once", "http://yt/tmdbtmdbtm1");
  tmdbKey = 0;
  fresh();
  trailer_find_loc(NULL, "tt1000007", "movie", 1, on_trailer, NULL);
  run(0.1, 0);
  check("a preview with nobody to ask does not wait", "unavailable");

  /* the language's first trailer is gone: its others, before the English one */
  tmdbKey = 1;
  now += 8000; /* (an address is kept for two hours) */
  dead = "tmdbtmdbtm1 tmdbtmdbtm3";
  find("{\"type\":\"movie\"}", "tt1000010");
  run(3, 1);
  check("TMDB's first two are gone: the teaser in the language", "http://yt/tmdbtmdbtm2");
  now += 8000;
  dead = "tmdbtmdbtm1 tmdbtmdbtm2 tmdbtmdbtm3";
  find("{\"type\":\"movie\"}", "tt1000012");
  run(3, 1);
  check("all of them are gone: IMDb's", "http://imdb/en");
  fresh();
  now += 300; /* (one that failed is left alone for three minutes) */
  dead = "tmdbtmdbtm1";
  trailer_find_loc(NULL, "tt1000013", "movie", 1, on_trailer, NULL);
  run(1, 1);
  check("a preview tries the next one too", "http://yt/tmdbtmdbtm3");
  dead = "";

  /* the addon's own video addresses */
#define DIRECT(rest) "{\"type\":\"movie\",\"trailerStreams\":[{\"url\":\"http://a/en.mp4\",\"lang\":\"en\"}" rest "]}"
  find(DIRECT(",{\"url\":\"http://a/br.mp4\",\"lang\":\"pt-BR\"}"), "tt1000015");
  run(1, 1);
  check("an address in the language, though not the first", "http://a/br.mp4");
  now += 8000;
  find(DIRECT(""), "tt1000016");
  run(1, 1);
  check("only an English address: TMDB's in the language", "http://yt/tmdbtmdbtm1");
  find(DIRECT(""), "kitsu:1");
  run(1, 1);
  check("nothing to look up: the English address", "http://a/en.mp4");
  find("{\"trailerStreams\":[{\"url\":\"http://a/some.mp4\"}]}", "tt1000017");
  run(1, 1);
  check("an address that does not say: as it is", "http://a/some.mp4");
  cJSON *m = cJSON_Parse(
      DIRECT(",{\"url\":\"http://a/br.m3u8\",\"lang\":\"pt\"},{\"url\":\"http://a/br.mp4\",\"lang\":\"pt\"}"));
  fresh();
  trailer_find_loc(m, "tt1000018", "movie", 1, on_trailer, NULL);
  run(1, 1);
  check("a preview takes the address in the language, an MP4", "http://a/br.mp4");
  cJSON_Delete(m);
  tmdbKey = 0;
  wanted = "eng";
  find(DIRECT(",{\"url\":\"http://a/br.mp4\",\"lang\":\"pt-BR\"}"), "tt1000019");
  run(1, 1);
  check("English wanted: the English address", "http://a/en.mp4");

  /* IMDb has none: YouTube's, and when the first is gone the ones after it */
  noImdb = 1;
  wanted = "eng";
#define THREE "{\"trailers\":[{\"source\":\"goneagonea1\"},{\"source\":\"gonebgoneb1\"},{\"source\":\"goodgoodgo1\"}]}"
  dead = "goneagonea1 gonebgoneb1";
  find(THREE, "tt1000008");
  run(3, 1);
  check("two trailers taken down: the third", "http://yt/goodgoodgo1");
  dead = "goneagonea1 gonecgonec1";
  find("{\"trailers\":[{\"source\":\"goneagonea1\"},{\"source\":\"gonecgonec1\"}]}", "tt1000009");
  run(3, 1);
  check("all of them: it says so", "unavailable");
  wanted = "pob";
  find(DIRECT(""), "tt1000020");
  run(3, 1);
  check("nothing found anywhere: the addon's English address", "http://a/en.mp4");
  dead = "goneagonea1";
  for (int i = 0; i < 2; i++) { /* (the second time it is known at once that the other one is gone) */
    find(
        "{\"trailers\":[{\"source\":\"goneagonea1\"}],\"trailerStreams\":[{\"url\":\"http://a/en.mp4\",\"lang\":\"en\"}]}",
        "kitsu:2");
    run(3, 1);
    check("YouTube's is gone: the addon's English address", "http://a/en.mp4");
  }
  printf(fails ? "FAILED: %d\n" : "all passed\n", fails);
  return fails != 0;
}
