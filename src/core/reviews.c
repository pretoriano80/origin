#include "core/reviews.h"
#include "core/trakt.h"
#include "core/i18n.h"
#include "core/tmdb.h"
#include "core/net.h"
#include "core/stremio.h"
#include "core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>

#define KEEP 12
#define AGAIN_S 15 /* a source that failed is asked again after this, then twice as long each time */
#define AGAIN_MAX_S 240
enum { SRC_META, SRC_WIKI, SRC_TRATE, SRC_TCOMM, SRC_FIND, SRC_MVOTE, SRC_MREV };
enum {
  RK_TRAKT = 0,
  RK_TMDB,
  RK_IMDB,
  RK_RT,
  RK_MC
}; /* the sources' order in the tiles, and who gives the main score */
static Reviews kept[KEEP];
static int keptNext;
static unsigned gen, serials;
typedef struct {
  char key[sizeof((Reviews *)0)->key];
  unsigned serial;
  int src;
} Ask; /* a request on its way: which entry it is for (the entry may be gone by then) */
typedef struct {
  char type[16], id[64];
  int s, e;
} Who;

static Reviews *find(const char *key) {
  for (int i = 0; i < KEEP; i++)
    if (kept[i].key[0] && !strcmp(kept[i].key, key))
      return &kept[i];
  return NULL;
}
static Reviews *find_asked(const Ask *a) {
  Reviews *r = find(a->key);
  return r && r->serial == a->serial ? r : NULL;
}
static double mono_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
static void who_of(const Reviews *r, Who *w) {
  memset(w, 0, sizeof *w);
  sscanf(r->key, "%15[^|]|%63[^|]|%d|%d", w->type, w->id, &w->s, &w->e);
}
static void drop_comments(Reviews *r) {
  for (int i = 0; i < r->nc; i++)
    free(r->c[i].text);
  free(r->c);
  r->c = NULL;
  r->nc = 0;
}
static void touched(Reviews *r) {
  if (r->failed && !r->pending) /* all are in: when to ask those that failed again */
    r->again = mono_s() + (r->tries > 3 ? AGAIN_MAX_S : AGAIN_S << r->tries);
  r->ver++;
  gen++;
}
static Ask *ask_new(const Reviews *r, int src) {
  Ask *a = calloc(1, sizeof *a);
  snprintf(a->key, sizeof a->key, "%s", r->key);
  a->serial = r->serial;
  a->src = src;
  return a;
}
/* a request that was sent counts as pending until its answer lands; one that could not go (Trakt's minute without
   calls) though there is a key for it failed */
static void sent(Reviews *r, unsigned id, Ask *a, int key) {
  if (id)
    r->pending++;
  else {
    if (key)
      r->failed |= 1u << a->src;
    free(a);
  }
}
/* no answer at all, or one that says "not now"; a plain no (404, a key refused) is an answer */
static int no_answer(int st) {
  return st == 0 || st == 408 || st == 429 || st >= 500;
}

/* ---- what came ---- */
static void tile(Reviews *r, int rank, const char *src, const char *val) {
  for (int i = 0; i < r->ntiles; i++)
    if (r->tiles[i].rank == rank) {
      snprintf(r->tiles[i].val, sizeof r->tiles[i].val, "%s", val);
      return;
    }
  if (r->ntiles >= 6)
    return;
  int at = r->ntiles;
  while (at > 0 && r->tiles[at - 1].rank > rank) {
    r->tiles[at] = r->tiles[at - 1];
    at--;
  } /* in the sources' fixed order */
  RevTile *t = &r->tiles[at];
  t->rank = rank;
  snprintf(t->src, sizeof t->src, "%s", src);
  snprintf(t->val, sizeof t->val, "%s", val);
  r->ntiles++;
}
static void score(Reviews *r, int rank, float v, int votes, const char *src) {
  if (v <= 0)
    return;
  if (r->scoreSrc[0] && rank > r->rank)
    return;
  r->score = v;
  r->votes = votes;
  r->rank = rank;
  snprintf(r->scoreSrc, sizeof r->scoreSrc, "%s", src);
}
/* the comment's words: whitespace runs as one space, Trakt's [spoiler] marks dropped, cut whole at REV_TEXT */
static void words(const char *in, char *out, size_t cap) {
  size_t o = 0;
  int sp = 1;
  for (const char *s = in; *s;) {
    if (*s == '[' && (!strncasecmp(s, "[spoiler]", 9) || !strncasecmp(s, "[/spoiler]", 10))) {
      s += s[1] == '/' ? 10 : 9;
      continue;
    }
    unsigned char c = (unsigned char)*s;
    int n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
    int have = 1;
    while (have < n && ((unsigned char)s[have] & 0xc0) == 0x80)
      have++;
    if (n == 0 || have < n) { /* (a piece of a letter, as at the end of a text cut by its bytes) */
      s += have;
      continue;
    }
    if (n == 1 && (isspace(c) || c < 0x20)) {
      if (!sp && o + 1 < cap)
        out[o++] = ' ';
      sp = 1;
      s++;
      continue;
    }
    if (o + n + 4 >= cap) {
      memcpy(out + o, "\xe2\x80\xa6", 3);
      o += 3;
      break;
    }
    memcpy(out + o, s, n);
    o += n;
    s += n;
    sp = 0;
  }
  while (o > 0 && out[o - 1] == ' ')
    o--;
  out[o] = 0;
}
/* what a writer put between [spoiler] marks is one, also when the comment as a whole is not said to be */
static int spoiler_in(const char *s) {
  for (; s && (s = strchr(s, '[')); s++)
    if (!strncasecmp(s, "[spoiler]", 9))
      return 1;
  return 0;
}
/* the end of a link's address: its ")", past the ones the address opened itself and a title in quotes; NULL: no link */
static char *link_end(char *s) {
  int in = 0;
  for (; *s && !isspace((unsigned char)*s); s++) {
    if (*s == '(')
      in++;
    else if (*s == ')' && !in--)
      return s;
  }
  s += strspn(s, " ");
  char *q = (*s == '"' || *s == '\'') ? strchr(s + 1, *s) : NULL;
  return q && !memchr(s, '\n', (size_t)(q - s)) && q[1] == ')' ? q + 1 : NULL;
}
/* "<name ...>", "</name>": HTML, not a title between angle brackets */
static int html_tag(const char *s) {
  static const char *const TAG[] = { "a",   "b",   "i",    "u",   "s",          "em",    "strong", "br",
                                     "p",   "div", "span", "ul",  "ol",         "li",    "h1",     "h2",
                                     "h3",  "h4",  "h5",   "h6",  "blockquote", "hr",    "code",   "q",
                                     "sup", "sub", "del",  "img", "pre",        "small", "font",   "center" };
  s += 1 + (s[1] == '/');
  size_t n = strcspn(s, " \t\r\n/>");
  for (size_t i = 0; i < sizeof TAG / sizeof *TAG; i++)
    if (n == strlen(TAG[i]) && !strncasecmp(s, TAG[i], n))
      return 1;
  return 0;
}
static int inside_word(char before, char after) { /* "s**t", "2*3" */
  return isalnum((unsigned char)before) && isalnum((unsigned char)after);
}
/* TMDB's reviews come as they were typed, in Markdown with some HTML: the words without the marks (malloc'd). What
   only looks like a mark ("5 * 3", "snake_case", "<3") stays */
static char *unmarked(const char *text) {
  size_t n = strnlen(text, 2 * REV_TEXT), o = 0;
  char *in = strndup(text, n), *out = malloc(n + 1);
  if (!in || !out) {
    free(in);
    free(out);
    return NULL;
  }
  int line = 1; /* at the start of a line */
  for (char *s = in; *s;) {
    if (line && (*s == '#' || *s == '>')) {
      size_t k = strspn(s, *s == '#' ? "#" : "> ");
      if (s[k] == ' ' || (*s == '>' && (s[k - 1] == ' ' || isalnum((unsigned char)s[k])))) {
        s += k;
        continue;
      }
    }
    line = *s == '\n' || (line && *s == ' ');
    if (*s == '\\' && s[1] && strchr("\\`*_{}[]()#+-.!>~|", s[1])) {
      out[o++] = s[1];
      s += 2;
      continue;
    }
    if (*s == '\1') { /* (a mark's other end, found before) */
      s++;
      continue;
    }
    if (*s == '*' || *s == '_' || (*s == '~' && s[1] == '~')) {
      char c = *s, prev = o ? out[o - 1] : ' ';
      const char *set = c == '*' ? "*" : c == '_' ? "_" : "~";
      size_t k = strspn(s, set), run = 1;
      char *e = NULL;
      if (k <= 3 && s[k] && !isspace((unsigned char)s[k]) && !(c == '_' && isalnum((unsigned char)prev)) &&
          !inside_word(prev, s[k]))
        for (char *q = s + k; *q && q - s < 600 && !(q[0] == '\n' && q[1] == '\n'); q += run) {
          run = *q == c ? strspn(q, set) : 1;
          if (*q == c && run == k && !isspace((unsigned char)q[-1]) && !(c == '_' && isalnum((unsigned char)q[k])) &&
              !inside_word(q[-1], q[k])) {
            e = q;
            break;
          }
        }
      if (e)
        memset(e, 1, k);
      else {
        memcpy(out + o, s, k);
        o += k;
      }
      s += k;
      continue;
    }
    if (*s == '[' || (*s == '!' && s[1] == '[')) { /* [words](address): the words; a picture: nothing */
      int pic = *s == '!';
      char *w = s + pic + 1, *m = strpbrk(w, "[]\n"), *e = m && *m == ']' && m[1] == '(' ? link_end(m + 2) : NULL;
      if (e) {
        memset(m, 1, (size_t)(e + 1 - m));
        s = pic ? e + 1 : w;
        continue;
      }
    }
    if (*s == '<' && (isalpha((unsigned char)s[1]) || (s[1] == '/' && isalpha((unsigned char)s[2]))) && html_tag(s)) {
      char *e = strpbrk(s + 1, "<>");
      if (e && *e == '>') {
        out[o++] = ' '; /* (<br>, <p>; next to a word the spaces run as one) */
        if (strncasecmp(s, "<br", 3) && strncasecmp(s, "<p", 2) && strncasecmp(s, "</p", 3))
          o--;
        s = e + 1;
        continue;
      }
    }
    if (*s == '&') {
      static const char *const ENT[][2] = { { "&amp;", "&" }, { "&quot;", "\"" }, { "&#39;", "'" }, { "&apos;", "'" },
                                            { "&lt;", "<" },  { "&gt;", ">" },    { "&nbsp;", " " } };
      size_t i = 0;
      while (i < sizeof ENT / sizeof *ENT && strncmp(s, ENT[i][0], strlen(ENT[i][0])))
        i++;
      if (i < sizeof ENT / sizeof *ENT) {
        out[o++] = ENT[i][1][0];
        s += strlen(ENT[i][0]);
        continue;
      }
    }
    out[o++] = *s++;
  }
  out[o] = 0;
  free(in);
  return out;
}
static int days_ago(const char *iso) {
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  if (!iso ||
      sscanf(iso, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) < 3)
    return -1;
  tm.tm_year -= 1900;
  tm.tm_mon -= 1;
  time_t t = timegm(&tm), now = time(NULL);
  if (t <= 0 || now < t)
    return 0;
  return (int)((now - t) / 86400);
}
static void comment(Reviews *r, const char *from, const char *user, const char *text, int score, int likes, int replies,
                    int spoiler, const char *created) {
  if (!text || !*text || r->nc >= REV_MAXC)
    return;
  if (!r->c) {
    r->c = calloc(REV_MAXC, sizeof *r->c);
    if (!r->c)
      return;
  }
  RevComment *c = &r->c[r->nc];
  memset(c, 0, sizeof *c);
  size_t cap = strnlen(text, REV_TEXT - 8) + 8; /* (room for the cut's three dots) */
  c->text = malloc(cap);
  if (!c->text)
    return;
  words(text, c->text, cap);
  if (!c->text[0]) {
    free(c->text);
    return;
  }
  snprintf(c->from, sizeof c->from, "%s", from);
  snprintf(c->user, sizeof c->user, "%s", user && *user ? user : "\xe2\x80\x94");
  c->score = score < 0 ? 0 : score > 10 ? 10 : score;
  c->likes = likes;
  c->replies = replies;
  c->spoiler = spoiler;
  c->days = days_ago(created);
  r->nc++;
}
static void trakt_ratings(Reviews *r, const cJSON *j) {
  float v = (float)js_num(j, "rating", 0);
  int votes = (int)js_num(j, "votes", 0);
  if (v <= 0)
    return;
  const cJSON *d = js_obj(j, "distribution");
  int any = 0;
  if (d)
    for (int i = 0; i < 10; i++) {
      char k[4];
      snprintf(k, sizeof k, "%d", i + 1);
      r->dist[i] = (int)js_num(d, k, 0);
      any |= r->dist[i] > 0;
    }
  r->hasDist = any;
  char s[12];
  snprintf(s, sizeof s, "%d%%", (int)(v * 10 + 0.5f));
  tile(r, RK_TRAKT, "Trakt", s);
  score(r, RK_TRAKT, v, votes, "Trakt");
}
static void trakt_comments(Reviews *r, const cJSON *j) {
  const cJSON *c;
  cJSON_ArrayForEach(c, j) {
    const cJSON *u = js_obj(c, "user");
    const char *nm = js_str(u, "username", js_str(u, "name", ""));
    comment(r, "Trakt", nm, js_str(c, "comment", ""), (int)js_num(js_obj(c, "user_stats"), "rating", 0),
            (int)js_num(c, "likes", 0), (int)js_num(c, "replies", 0),
            js_bool(c, "spoiler", 0) || spoiler_in(js_str(c, "comment", "")), js_str(c, "created_at", NULL));
  }
}
static void tmdb_vote(Reviews *r, const cJSON *j) {
  {
    const char *ov = js_str(j, "overview", ""),
               *pp = js_str(j, "poster_path", ""); /* a season's own words and poster (its answer carries them) */
    if (*ov)
      snprintf(r->overview, sizeof r->overview, "%s", ov);
    if (*pp == '/' && strlen(pp) < 100)
      snprintf(r->poster, sizeof r->poster, "https://image.tmdb.org/t/p/w342%s", pp);
  }
  float v = (float)js_num(j, "vote_average", 0);
  if (v <= 0)
    return;
  char s[12];
  snprintf(s, sizeof s, "%.1f", v);
  tile(r, RK_TMDB, "TMDB", s);
  score(r, RK_TMDB, v, (int)js_num(j, "vote_count", 0), "TMDB");
}
static void tmdb_reviews(Reviews *r, const cJSON *j) {
  const cJSON *c;
  cJSON_ArrayForEach(c, js_arr(j, "results")) {
    const cJSON *d = js_obj(c, "author_details");
    const char *nm = js_str(d, "username", js_str(c, "author", ""));
    const char *in = js_str(c, "content", "");
    char *text = unmarked(in);
    comment(r, "TMDB", nm, text ? text : in, (int)(js_num(d, "rating", 0) + 0.5), 0, 0, spoiler_in(in),
            js_str(c, "created_at", NULL));
    free(text);
  }
}
/* Wikidata's review scores: Rotten Tomatoes' tomatometer ("85%"), Metacritic's ("78/100") */
static void wiki(Reviews *r, const cJSON *j) {
  const cJSON *b;
  cJSON_ArrayForEach(b, js_arr(js_obj(j, "results"), "bindings")) {
    const char *by = js_str(js_obj(b, "by"), "value", ""), *v = js_str(js_obj(b, "s"), "value", "");
    size_t n = strlen(v);
    const char *q = strrchr(by, '/');
    q = q ? q + 1 : by;
    if (!strcmp(q, "Q105584") && n && v[n - 1] == '%')
      tile(r, RK_RT, "Rotten Tomatoes", v);
    else if (!strcmp(q, "Q150248") && n > 4 && !strcmp(v + n - 4, "/100")) {
      char s[12];
      snprintf(s, sizeof s, "%.*s", (int)(n - 4), v);
      tile(r, RK_MC, "Metacritic", s);
    }
  }
}
/* ---- the sources, asked ---- */
static void on_net(int st, const unsigned char *body, size_t len, void *ud) {
  Ask *a = ud;
  Reviews *r = find_asked(a);
  (void)len;
  {
    static const char *SN[] = {
      "details", "wikidata", "trakt ratings", "trakt comments", "tmdb find", "tmdb vote", "tmdb reviews"
    }; /* (each source's answer in the log: one that never shows says why there) */
    fprintf(stderr, "[reviews] %s for %s: status %d, %u bytes\n", a->src >= 0 && a->src < 7 ? SN[a->src] : "?", a->key,
            st, (unsigned)len);
  }
  if (r && st != -1) {
    cJSON *j = st == 200 ? net_json(body) : NULL;
    if (j)
      switch (a->src) {
      case SRC_WIKI:
        wiki(r, j);
        break;
      case SRC_TRATE:
        trakt_ratings(r, j);
        break;
      case SRC_TCOMM:
        trakt_comments(r, j);
        break;
      case SRC_MVOTE:
        tmdb_vote(r, j);
        break;
      case SRC_MREV:
        tmdb_reviews(r, j);
        break;
      default:
        break;
      }
    else if (no_answer(st) || st == 200) /* (200: a page that is no answer of theirs) */
      r->failed |= 1u << a->src;
    net_json_free(j);
    r->pending--;
    touched(r);
  }
  free(a);
}
/* films and series share numbers: /movie/<n> of a series is another title. "anime", as some addons call both, is a film
   when its details have one video at most, and no season */
static int is_show(const Who *w) {
  if (strcmp(w->type, "anime"))
    return !strcmp(w->type, "series") || !strcmp(w->type, "tv");
  const cJSON *videos = js_arr(sb_meta_cached(w->type, w->id), "videos");
  int n = cJSON_GetArraySize(videos);
  return w->s || w->e || n > 1 || (n && js_num(cJSON_GetArrayItem(videos, 0), "season", 0) > 0);
}
static void ask_tmdb(Reviews *r, unsigned which) {
  Who w;
  int tid = r->tid;
  who_of(r, &w);
  char p[160];
  int tv = is_show(&w);
  Ask *a;
  if (w.e)
    snprintf(p, sizeof p, "/tv/%d/season/%d/episode/%d", tid, w.s, w.e);
  else if (w.s)
    snprintf(p, sizeof p, "/tv/%d/season/%d?language=%s", tid, w.s,
             i18n_lang()); /* (in the app's language: its words show) */
  else
    snprintf(p, sizeof p, "/%s/%d", tv ? "tv" : "movie", tid);
  if (which & 1u << SRC_MVOTE) {
    a = ask_new(r, SRC_MVOTE);
    sent(r, tmdb_request(p, on_net, a), a, tmdb_has_key());
  }
  if (!w.s && !w.e && which & 1u << SRC_MREV) { /* (a special is episode n of season 0) */
    snprintf(p, sizeof p, "/%s/%d/reviews", tv ? "tv" : "movie", tid);
    a = ask_new(r, SRC_MREV);
    sent(r, tmdb_request(p, on_net, a), a, tmdb_has_key()); /* TMDB reviews are the title's */
  }
}
static void on_find(int st, const unsigned char *body, size_t len, void *ud) {
  Ask *a = ud;
  Reviews *r = find_asked(a);
  (void)len;
  if (r && st != -1) {
    cJSON *j = st == 200 ? net_json(body) : NULL;
    r->pending--;
    if (!j && (no_answer(st) || st == 200))
      r->failed |= 1u << SRC_FIND;
    const cJSON *mv = cJSON_GetArrayItem(js_arr(j, "movie_results"), 0),
                *tv = cJSON_GetArrayItem(js_arr(j, "tv_results"), 0);
    int tid = (int)js_num(tv ? tv : mv, "id", 0);
    net_json_free(j);
    if (tid) {
      r->tid = tid;
      ask_tmdb(r, ~0u);
    }
    touched(r);
  }
  free(a);
}
static void ask_trakt(Reviews *r, unsigned which) {
  Who w;
  who_of(r, &w);
  char base[160], p[200];
  int tv = is_show(&w);
  Ask *a;
  if (w.e)
    snprintf(base, sizeof base, "/shows/%s/seasons/%d/episodes/%d", w.id, w.s, w.e);
  else if (w.s)
    snprintf(base, sizeof base, "/shows/%s/seasons/%d", w.id, w.s);
  else
    snprintf(base, sizeof base, "/%s/%s", tv ? "shows" : "movies", w.id);
  if (which & 1u << SRC_TRATE) {
    snprintf(p, sizeof p, "%s/ratings", base);
    a = ask_new(r, SRC_TRATE);
    sent(r, trakt_request(p, on_net, a), a, trakt_has_key());
  }
  if (which & 1u << SRC_TCOMM) {
    snprintf(p, sizeof p, "%s/comments/likes?limit=%d", base, REV_MAXC);
    a = ask_new(r, SRC_TCOMM);
    sent(r, trakt_request(p, on_net, a), a, trakt_has_key());
  }
}
static void ask_wiki(Reviews *r) {
  Who w;
  who_of(r, &w);
  char sp[400], enc[1300], url[1500];
  static const char *H = "0123456789ABCDEF";
  snprintf(sp, sizeof sp,
           "SELECT ?by ?s WHERE { ?f wdt:P345 \"%s\" . ?f p:P444 ?st . ?st ps:P444 ?s . ?st pq:P447 ?by . } LIMIT 12",
           w.id);
  size_t o = 0;
  for (const unsigned char *s = (const unsigned char *)sp; *s && o + 4 < sizeof enc; s++) {
    if (isalnum(*s) || *s == '-' || *s == '_' || *s == '.' || *s == '~')
      enc[o++] = (char)*s;
    else {
      enc[o++] = '%';
      enc[o++] = H[*s >> 4];
      enc[o++] = H[*s & 15];
    }
  }
  enc[o] = 0;
  snprintf(url, sizeof url, "https://query.wikidata.org/sparql?format=json&query=%s", enc);
  Ask *a = ask_new(r, SRC_WIKI);
  sent(r, net_get(url, on_net, a), a, 1);
}
static void ask_find(Reviews *r, const char *id) {
  char p[100];
  snprintf(p, sizeof p, "/find/%s?external_source=imdb_id", id);
  Ask *a = ask_new(r, SRC_FIND);
  sent(r, tmdb_request(p, on_find, a), a, tmdb_has_key());
}
/* the title's details: the IMDb rating (an episode's own when its entry carries one), TMDB's id for the TMDB calls */
static void meta_in(Reviews *r, const cJSON *m) {
  Who w;
  who_of(r, &w);
  float ir = 0;
  if (w.e) {
    char vid[80];
    snprintf(vid, sizeof vid, "%s:%d:%d", w.id, w.s, w.e);
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos"))
      if (!strcmp(js_str(v, "id", ""), vid)) {
        ir = (float)js_numstr(v, "rating", js_numstr(v, "imdbRating", 0));
        break;
      }
  } else if (!w.s)
    ir = (float)js_numstr(m, "imdbRating", 0);
  if (ir > 0) {
    char s[12];
    snprintf(s, sizeof s, "%.1f", ir);
    tile(r, RK_IMDB, "IMDb", s);
    score(r, RK_IMDB, ir, 0, "IMDb");
  }
  int tid = (int)js_num(m, "moviedb_id", 0);
  if (!tid && !strncmp(w.id, "tmdb:", 5))
    tid = atoi(w.id + 5);
  if (tid) {
    r->tid = tid;
    ask_tmdb(r, ~0u);
  } else if (tmdb_has_key() && sb_is_imdb(w.id))
    ask_find(r, w.id);
}
static void on_meta(cJSON *m, void *ud) {
  Ask *a = ud;
  Reviews *r = find_asked(a);
  if (r) {
    r->pending--;
    if (r->traktLater)
      ask_trakt(r, ~0u);
    r->traktLater = 0;
    if (m)
      meta_in(r, m);
    else
      r->failed |= 1u << SRC_META;
    touched(r);
  }
  free(a);
}
static void ask_meta(Reviews *r) {
  Who w;
  who_of(r, &w);
  cJSON *m = sb_meta_cached(w.type, w.id);
  if (m)
    meta_in(r, m);
  else {
    Ask *a = ask_new(r, SRC_META);
    r->pending++;
    sb_meta(w.type, w.id, on_meta, a);
  }
}
static void start(Reviews *r) {
  Who w;
  who_of(r, &w);
  r->asked = 1;
  if (sb_is_imdb(w.id)) {
    if (!w.s && !w.e)
      ask_wiki(r);
    r->traktLater = !strcmp(w.type, "anime") && !w.s && !w.e && !sb_meta_cached(w.type, w.id);
    if (!r->traktLater)
      ask_trakt(r, ~0u);
  }
  ask_meta(r);
  touched(r);
}
/* the sources that failed, and only those, once more */
static void ask_again(Reviews *r) {
  Who w;
  who_of(r, &w);
  unsigned f = r->failed;
  r->failed = 0;
  r->tries++;
  if (f & 1u << SRC_WIKI)
    ask_wiki(r);
  if (f & (1u << SRC_TRATE | 1u << SRC_TCOMM))
    ask_trakt(r, f);
  if (f & 1u << SRC_META)
    ask_meta(r);
  if (f & 1u << SRC_FIND)
    ask_find(r, w.id);
  if (f & (1u << SRC_MVOTE | 1u << SRC_MREV))
    ask_tmdb(r, f);
  touched(r);
}
int reviews_missing(const Reviews *r) {
  return !r->nc && !r->pending &&
         r->failed & (1u << SRC_TCOMM | 1u << SRC_FIND | 1u << SRC_MREV | (tmdb_has_key() ? 1u << SRC_META : 0));
}
static int imdb_id(const char *s, char *out, size_t cap) {
  size_t n = strncmp(s, "tt", 2) ? 0 : strspn(s + 2, "0123456789");
  if (!n || n + 3 > cap || (s[n + 2] && s[n + 2] != ':'))
    return 0;
  snprintf(out, cap, "%.*s", (int)(n + 2), s);
  return 1;
}
void reviews_who(const cJSON *m, const char *id, const char *vid, int season, int episode, RevWho *w) {
  memset(w, 0, sizeof *w);
  w->season = season;
  w->episode = episode;
  int own = imdb_id(id, w->id, sizeof w->id), other = !own && imdb_id(js_str(m, "imdb_id", ""), w->id, sizeof w->id);
  if (!own && !other)
    snprintf(w->id, sizeof w->id, "%s", id);
  const cJSON *v, *at = NULL;
  if (vid || season > 0)
    cJSON_ArrayForEach(v, js_arr(m, "videos"))
      if (vid ? !strcmp(js_str(v, "id", ""), vid) : (int)js_numstr(v, "season", 0) == season) {
        at = v;
        break;
      }
  if (at && vid && !sb_is_imdb(vid)) { /* (an IMDb episode's id has both numbers, another addon's need not) */
    int e = (int)js_numstr(at, "episode", js_numstr(at, "number", 0));
    if (e > 0) {
      w->season = (int)js_numstr(at, "season", 1);
      w->episode = e;
    }
  }
  w->s = w->season;
  w->e = w->episode;
  if (at && other && !(vid && sb_is_imdb(vid))) {
    int s = (int)js_numstr(at, "imdbSeason", -1), e = (int)js_numstr(at, "imdbEpisode", 0);
    if (s >= 0 && (!vid || e > 0)) {
      w->s = s;
      w->e = vid ? e : 0;
    }
  }
}
const Reviews *reviews_get(const char *type, const char *id, int season, int episode) {
  char key[sizeof((Reviews *)0)->key];
  /* (the language too: a season's description comes in it) */
  snprintf(key, sizeof key, "%.15s|%.63s|%d|%d|%s", type, id, season, episode, i18n_lang());
  {
    static unsigned tg, kg;
    static int seen;
    unsigned t2 = trakt_generation(), k2 = tmdb_generation(); /* a key came or went: all is asked again */
    if (seen && (t2 != tg || k2 != kg)) {
      for (int i = 0; i < KEEP; i++) {
        drop_comments(&kept[i]);
        memset(&kept[i], 0, sizeof kept[i]);
      }
      gen++;
    }
    seen = 1;
    tg = t2;
    kg = k2;
  }
  Reviews *r = find(key);
  if (!r) {
    r = &kept[keptNext];
    keptNext = (keptNext + 1) % KEEP;
    drop_comments(r);
    memset(r, 0, sizeof *r);
    snprintf(r->key, sizeof r->key, "%s", key);
    r->serial = ++serials;
    start(r);
  } else if (r->failed && !r->pending && mono_s() >= r->again)
    ask_again(r);
  return r;
}
