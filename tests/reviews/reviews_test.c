/* What the reviews are asked by: a title or an episode of an addon with ids of its own, and a special. */
#include "core/reviews.c"
#include <assert.h>

static char asked[4096]; /* every request that went out, a line each */
static cJSON *cached;
static int key = 1;
static unsigned note(const char *s) {
  size_t l = strlen(asked);
  snprintf(asked + l, sizeof asked - l, "%s\n", s);
  return 0; /* (as if it could not be sent: nothing stays on its way) */
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  return note(strstr(url, "wikidata") ? "wikidata" : url);
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
unsigned tmdb_request(const char *path, NetCb cb, void *ud) {
  return note(path);
}
int tmdb_has_key(void) {
  return key;
}
unsigned tmdb_generation(void) {
  return 0;
}
unsigned trakt_request(const char *path, NetCb cb, void *ud) {
  return note(path);
}
unsigned trakt_generation(void) {
  return 0;
}
static const char *lang = "en";
const char *i18n_lang(void) {
  return lang;
}
int sb_is_imdb(const char *id) {
  return id && id[0] == 't' && id[1] == 't';
}
cJSON *sb_meta_cached(const char *type, const char *id) {
  return cached;
}
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud) {
  cb(NULL, ud);
}

static void who(const cJSON *m, const char *id, const char *vid, int s, int e, const char *wid, int ws, int we, int is,
                int ie) {
  RevWho w;
  reviews_who(m, id, vid, s, e, &w);
  if (strcmp(w.id, wid) || w.season != ws || w.episode != we || w.s != is || w.e != ie) {
    printf("FAIL %s %s: %s, shown S%dE%d, asked S%dE%d\n", id, vid ? vid : "-", w.id, w.season, w.episode, w.s, w.e);
    exit(1);
  }
}

int main(void) {
  /* an anime addon's second season: a title of its own, season 1 there, season 2 for IMDb */
  cJSON *anime =
      cJSON_Parse("{\"id\":\"kitsu:8671\",\"imdb_id\":\"tt2560140\",\"videos\":["
                  "{\"id\":\"kitsu:8671:1\",\"season\":1,\"episode\":1,\"imdbSeason\":2,\"imdbEpisode\":1},"
                  "{\"id\":\"kitsu:8671:5\",\"season\":1,\"episode\":5,\"imdbSeason\":2,\"imdbEpisode\":5}]}");
  who(anime, "kitsu:8671", NULL, 0, 0, "tt2560140", 0, 0, 0, 0);
  who(anime, "kitsu:8671", NULL, 1, 0, "tt2560140", 1, 0, 2, 0);
  who(anime, "kitsu:8671", "kitsu:8671:5", 0, 0, "tt2560140", 1, 5, 2, 5);
  who(anime, "kitsu:8671", "kitsu:8671:5", 8671, 5, "tt2560140", 1, 5, 2, 5);
  /* a TMDB addon: IMDb's ids on the episodes, or its own */
  cJSON *tm = cJSON_Parse("{\"id\":\"tmdb:1396\",\"imdb_id\":\"tt0903747\",\"videos\":["
                          "{\"id\":\"tt0903747:2:3\",\"season\":2,\"episode\":3},"
                          "{\"id\":\"tmdb:1396:2:4\",\"season\":2,\"number\":4}]}");
  who(tm, "tmdb:1396", "tt0903747:2:3", 2, 3, "tt0903747", 2, 3, 2, 3);
  who(tm, "tmdb:1396", "tmdb:1396:2:4", 2, 4, "tt0903747", 2, 4, 2, 4);
  who(tm, "tmdb:1396", NULL, 2, 0, "tt0903747", 2, 0, 2, 0);
  /* IMDb's own, as before, and a title with no IMDb id anywhere */
  who(NULL, "tt0903747", NULL, 0, 0, "tt0903747", 0, 0, 0, 0);
  who(NULL, "tt0903747", "tt0903747:1:2", 1, 2, "tt0903747", 1, 2, 1, 2);
  who(NULL, "mine:42", NULL, 0, 0, "mine:42", 0, 0, 0, 0);
  cJSON *bad = cJSON_Parse("{\"id\":\"mine:42\",\"imdb_id\":\"tt12 34\"}");
  who(bad, "mine:42", NULL, 0, 0, "mine:42", 0, 0, 0, 0);

  /* a special: its own rating only, never the series' reviews and critics' scores */
  cached = cJSON_Parse("{\"id\":\"tt0903747\",\"moviedb_id\":1396,\"videos\":[]}");
  reviews_get("series", "tt0903747", 0, 3);
  assert(strstr(asked, "/tv/1396/season/0/episode/3\n") && strstr(asked, "/shows/tt0903747/seasons/0/episodes/3/"));
  assert(!strstr(asked, "wikidata") && !strstr(asked, "/tv/1396/reviews"));
  asked[0] = 0;
  reviews_get("series", "tt0903747", 0, 0);
  assert(strstr(asked, "wikidata") && strstr(asked, "/tv/1396/reviews"));
  cJSON_Delete(cached);

  /* TMDB's own id is used as it is; an id no source knows is not looked for */
  cached = cJSON_Parse("{\"id\":\"tmdb:550\"}");
  asked[0] = 0;
  reviews_get("movie", "tmdb:550", 0, 0);
  assert(strstr(asked, "/movie/550\n") && !strstr(asked, "/find/") && !strstr(asked, "wikidata"));
  asked[0] = 0;
  reviews_get("movie", "an.addon.with.a.long.id:123456789", 0, 0);
  assert(!asked[0]);
  cJSON_Delete(cached);
  cJSON_Delete(anime);
  cJSON_Delete(tm);
  cJSON_Delete(bad);

  /* the app's language changed: a season's description is asked for in the new one */
  cached = cJSON_Parse("{\"id\":\"tt0903747\",\"moviedb_id\":1396,\"videos\":[]}");
  const Reviews *en = reviews_get("series", "tt0903747", 2, 0);
  lang = "es";
  asked[0] = 0;
  assert(reviews_get("series", "tt0903747", 2, 0) != en && strstr(asked, "/tv/1396/season/2"));
  lang = "en";
  asked[0] = 0;
  assert(reviews_get("series", "tt0903747", 2, 0) == en && !asked[0]);
  cJSON_Delete(cached);

  /* a comment that ends in a piece of a letter, or has one inside, is read to its end and no further */
  static const char *cut[][2] = { { "Good \xf0", "Good" },
                                  { "Good\xe2\x80", "Good" },
                                  { "a\xc3 b", "a b" },
                                  { "a\x80\xff"
                                    "b",
                                    "ab" },
                                  { "Se\xc3\xb1or \xf0\x9f\x98\x80", "Se\xc3\xb1or \xf0\x9f\x98\x80" } };
  for (size_t i = 0; i < sizeof cut / sizeof *cut; i++) {
    char *in = strdup(cut[i][0]), out[64]; /* (exactly as long as it is, for AddressSanitizer) */
    words(in, out, sizeof out);
    assert(!strcmp(out, cut[i][1]));
    free(in);
  }
  puts("reviews: ok");
  return 0;
}
