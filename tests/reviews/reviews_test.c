/* What the reviews are asked by: a title or an episode of an addon with ids of its own, and a special. */
#include "core/reviews.c"
#include <assert.h>

static char asked[4096]; /* every request that went out, a line each */
static cJSON *cached;
static int key = 1;
static struct {
  char what[200];
  NetCb cb;
  void *ud;
} way[64]; /* with hold on, what was sent and waits for answer() */
static int nway, hold;
static unsigned note(const char *s, NetCb cb, void *ud) {
  size_t l = strlen(asked);
  snprintf(asked + l, sizeof asked - l, "%s\n", s);
  if (!hold)
    return 0; /* (as if it could not be sent: nothing stays on its way) */
  snprintf(way[nway].what, sizeof way[nway].what, "%s", s);
  way[nway].cb = cb;
  way[nway].ud = ud;
  return (unsigned)++nway;
}
/* answers whatever was asked by an address with `what` in it; how many there were */
static int answer(const char *what, int st, const char *body) {
  int n = 0;
  for (int i = 0; i < nway; i++)
    if (way[i].cb && strstr(way[i].what, what)) {
      NetCb cb = way[i].cb;
      way[i].cb = NULL;
      cb(st, (const unsigned char *)body, strlen(body), way[i].ud);
      n++;
    }
  return n;
}
unsigned net_get(const char *url, NetCb cb, void *ud) {
  return note(strstr(url, "wikidata") ? "wikidata" : url, cb, ud);
}
cJSON *net_json(const unsigned char *body) {
  return cJSON_Parse((const char *)body);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
unsigned tmdb_request(const char *path, NetCb cb, void *ud) {
  return note(path, cb, ud);
}
int tmdb_has_key(void) {
  return key;
}
unsigned tmdb_generation(void) {
  return 0;
}
unsigned trakt_request(const char *path, NetCb cb, void *ud) {
  return note(path, cb, ud);
}
int trakt_has_key(void) {
  return 1;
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
static cJSON *comes; /* the details, when they are asked for */
cJSON *sb_meta_cached(const char *type, const char *id) {
  return cached;
}
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud) {
  cached = comes;
  comes = NULL;
  cb(cached, ud);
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
  /* TMDB's reviews are typed in Markdown: the words, without the marks; what only looks like one stays */
  static const char *md[][2] = {
    { "**Bold** _it_ *too*, ***all***, ~~no~~ and <em>x</em> &amp; [site](https://a.b/c \"t\")",
      "Bold it too, all, no and x & site" },
    { "# Title\r\n\r\n> said\n\nend<br>next<p>last</p>", "Title said end next last" },
    { "![poster](https://a.b/c.jpg) 5 * 3 = 15 * 1, snake_case_name, I <3 it, #1 film, [sic] a \\* b",
      "5 * 3 = 15 * 1, snake_case_name, I <3 it, #1 film, [sic] a * b" },
    { "**not closed, a * and a [b](c", "**not closed, a * and a [b](c" },
    { "*a **b** c* 4* film", "a b c 4* film" },
    { "says [sic](and I quote him in full) no [this](https://a.b/w/Film_(2010)) [x](y z)",
      "says [sic](and I quote him in full) no this [x](y z)" },
    { "I loved <The Matrix> and <Inception>, budget<gross and gross>costs, <B>yes</B>",
      "I loved <The Matrix> and <Inception>, budget<gross and gross>costs, yes" },
    { "What a s**t film, f**king awful, 2*3*4", "What a s**t film, f**king awful, 2*3*4" },
    { "", "" },
    { "\\", "\\" },
  };
  for (size_t i = 0; i < sizeof md / sizeof *md; i++) {
    char *in = strdup(md[i][0]), *p = unmarked(in), out[200];
    words(p, out, sizeof out);
    if (strcmp(out, md[i][1])) {
      printf("FAIL '%s'\n  is '%s'\n", md[i][0], out);
      exit(1);
    }
    free(p);
    free(in);
  }

  /* what a writer hid between marks is hidden, whatever the comment says of itself */
  hold = 1;
  cached = cJSON_Parse("{\"id\":\"tt0000111\",\"moviedb_id\":5}");
  const Reviews *f = reviews_get("movie", "tt0000111", 0, 0);
  answer(
      "/comments/", 200,
      "[{\"comment\":\"Great. [spoiler]The butler did it[/spoiler]\",\"spoiler\":false,\"user\":{\"username\":\"a\"}},"
      "{\"comment\":\"Fine [really]\",\"spoiler\":false,\"user\":{\"username\":\"b\"}}]");
  answer("/movie/5/reviews", 200, "{\"results\":[{\"author\":\"c\",\"content\":\"**Good**\"}]}");
  assert(f->nc == 3 && f->c[0].spoiler && !f->c[1].spoiler && !f->c[2].spoiler && !strcmp(f->c[2].text, "Good"));
  answer("", 200, "{}");
  hold = 0;
  cJSON_Delete(cached);

  /* a series of an addon that calls it "anime" is asked for as a series: a film can have the same number */
  cached = cJSON_Parse("{\"id\":\"tt0388629\",\"moviedb_id\":37854,\"videos\":[{\"season\":1},{\"season\":1}]}");
  asked[0] = 0;
  reviews_get("anime", "tt0388629", 0, 0);
  assert(strstr(asked, "/tv/37854\n") && strstr(asked, "/shows/tt0388629/") && !strstr(asked, "/movie"));
  cJSON_Delete(cached);
  /* and a film of such an addon as a film */
  cached = cJSON_Parse("{\"id\":\"tt0245429\",\"moviedb_id\":129,\"videos\":[]}");
  asked[0] = 0;
  reviews_get("anime", "tt0245429", 0, 0);
  assert(strstr(asked, "/movie/129\n") && strstr(asked, "/movies/tt0245429/") && !strstr(asked, "/tv/"));
  cJSON_Delete(cached);
  /* its details not here yet: Trakt waits for them */
  cached = NULL;
  comes = cJSON_Parse("{\"id\":\"tt0388630\",\"videos\":[{\"season\":1},{\"season\":1}]}");
  asked[0] = 0;
  reviews_get("anime", "tt0388630", 0, 0);
  assert(cached && strstr(asked, "/shows/tt0388630/") && !strstr(asked, "/movies/"));
  cJSON_Delete(cached);
  cached = NULL;
  asked[0] = 0;
  reviews_get("anime", "tt0388631", 0, 0); /* (they do not come) */
  assert(strstr(asked, "/movies/tt0388631/"));
  /* a source that failed is asked again, and only that one; what came is kept and comes once */
  hold = 1;
  cached = cJSON_Parse("{\"id\":\"tt0000007\",\"moviedb_id\":7}");
  Reviews *r = (Reviews *)reviews_get("movie", "tt0000007", 0, 0);
  assert(r->pending == 5 && !reviews_missing(r));
  static const char *TWO = "[{\"comment\":\"one\"},{\"comment\":\"two\"}]";
  answer("wikidata", 200, "{}");
  answer("/ratings", 200, "{\"rating\":7}");
  answer("/comments/", 502, "");
  answer("/movie/7/reviews", 0, "");
  answer("/movie/7", 404, "{}");
  assert(!r->pending && !r->nc && reviews_missing(r));
  asked[0] = 0;
  assert(reviews_get("movie", "tt0000007", 0, 0) == r && !asked[0]); /* not at once */
  assert(r->again > mono_s() + AGAIN_S - 2 && r->again < mono_s() + AGAIN_S + 2);
  r->again = 0;
  reviews_get("movie", "tt0000007", 0, 0);
  assert(!strcmp(asked, "/movies/tt0000007/comments/likes?limit=30\n/movie/7/reviews\n"));
  assert(r->pending == 2 && !reviews_missing(r));
  answer("/comments/", 200, TWO);
  assert(r->nc == 2);
  answer("/reviews", 429, "");
  assert(!reviews_missing(r) && r->failed); /* there is something to read; TMDB's still to come */
  assert(r->again > mono_s() + 2 * AGAIN_S - 2);
  r->again = 0;
  reviews_get("movie", "tt0000007", 0, 0);
  answer("/reviews", 200, "{\"results\":[{\"content\":\"three\"}]}");
  assert(r->nc == 3 && !r->failed && !r->pending);
  asked[0] = 0;
  r->again = 0;
  reviews_get("movie", "tt0000007", 0, 0);
  assert(!asked[0]);

  /* an entry dropped while its answers were on their way, and made again: each comment once */
  nway = 0;
  reviews_get("series", "tt0000008", 1, 0);
  for (int i = 2; i <= KEEP + 1; i++)
    reviews_get("series", "tt0000008", i, 0);
  r = (Reviews *)reviews_get("series", "tt0000008", 1, 0);
  assert(answer("/seasons/1/comments/", 200, TWO) == 2);
  assert(r->nc == 2);
  answer("", 404, "");
  assert(!r->pending && r->nc == 2);

  /* a long one is kept whole; one longer than anybody writes is cut on a character, with its three dots */
  nway = 0;
  r = (Reviews *)reviews_get("movie", "tt0000009", 0, 0);
  static char big[40000];
  strcpy(big, "[{\"comment\":\"");
  for (int i = 0; i < 900; i++)
    strcat(big, "\u00e9t\u00e9 ");
  strcat(big, "end\"},{\"comment\":\"");
  for (int i = 0; i < 2500; i++)
    strcat(big, "\u00e9\u00e9\u00e9");
  strcat(big, "\"},{\"comment\":\" [spoiler] \"}]");
  answer("/comments/", 200, big);
  assert(r->nc == 2 && strlen(r->c[0].text) == 900 * 6 + 3 && !strcmp(r->c[0].text + 900 * 6, "end"));
  size_t l = strlen(r->c[1].text);
  assert(l < REV_TEXT && l > REV_TEXT - 16 && !strcmp(r->c[1].text + l - 3, "\xe2\x80\xa6") && l % 2);
  cJSON_Delete(cached);
  puts("reviews: ok");
  return 0;
}
