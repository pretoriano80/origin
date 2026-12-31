/* tests/previews: when a focused card's preview starts, stops and is looked up (src/core/bgtrailer.c), with a clock of
   its own and no app, network or player */
#include <time.h>
static double now = 100;
static int test_clock(struct timespec *t) {
  t->tv_sec = (time_t)now;
  t->tv_nsec = (long)((now - (double)t->tv_sec) * 1e9);
  return 0;
}
#define clock_gettime(id, t) test_clock(t)
#include "../../src/core/bgtrailer.c"

static int fails, saving, loads, hides, cutNow, clipsWanted, searches;
static const char *mode = "", *lang; /* lang: the Trailer language setting, NULL while never set */
static char loaded[256];
unsigned anim_moves;

int plat_power_saving(void) {
  return saving;
}
int plat_mem_free_mb(void) {
  return 900;
}
int plat_mem_total_mb(void) {
  return 8000;
}
const char *store_get(const char *key, const char *def) {
  return !strcmp(key, "trailerLang") && lang ? lang : !strcmp(key, "bgPreview") && mode[0] ? mode : def;
}
void store_set(const char *key, const char *value) {}
const char *T(const char *s) {
  return s;
}
void toast(const char *msg, int ms, const char *key) {}
int anilist_facts(int id, AlFacts *out) {
  return 0;
}
int lib_cw_info(const Item *it, CwInfo *out) {
  return 0;
}
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *meta, void *ud), void *ud) {}
int sb_stream_is_limit(const Stream *s) {
  return 0;
}
const char *best_res_of(const char *label) {
  return strstr(label, "720p") ? "720p" : "";
}
void best_hdr_of(const char *label, char *out, size_t cap) {
  out[0] = 0;
}
unsigned trailer_find(const char *imdbId, const char *ytIds, int low, TrailerCb cb, void *ud) {
  return 0;
}
static TrailerCb locCb;
static void *locUd;
unsigned trailer_find_loc(const cJSON *meta, const char *imdbId, const char *type, int low, TrailerCb cb, void *ud) {
  locCb = cb;
  locUd = ud;
  return 1;
}
cJSON *sb_meta_cached(const char *type, const char *id) {
  return NULL;
}
unsigned trailer_find_meta(const cJSON *meta, const char *id, int low, TrailerCb cb, void *ud) {
  return 0;
}
void trailer_cancel(unsigned t) {}
int trailer_lang(char two[3], char region[3]) {
  return lang != NULL;
}
const char *trailer_imdb_id(const cJSON *meta, const char *id, char *out, size_t cap) {
  out[0] = 0;
  return out;
}
const char *trailer_yt_ids(const cJSON *meta, char *out, size_t cap) {
  out[0] = 0;
  return out;
}
void trailer_clips_want(const char *imdb) {
  clipsWanted++;
}
int trailer_clip_ready(const char *imdb, int hd, char *url, size_t cap, int *isClip, char *name, size_t ncap) {
  snprintf(url, cap, "http://clip/%s", imdb);
  snprintf(name, ncap, "Clip");
  *isClip = 1;
  return 1;
}
/* the addons' searches and the links being resolved: answered by the test, when it says so */
static struct {
  char vid[96];
  StreamPartCb part;
  StreamDoneCb done;
  void *ud;
} asked[8];
static struct {
  char url[256];
  NetCb cb;
  void *ud;
} resolving[8];
static int nresolving;
unsigned sb_streams_bg(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud) {
  int k = searches++ % 8;
  snprintf(asked[k].vid, sizeof asked[k].vid, "%s", vid);
  asked[k].part = part;
  asked[k].done = done;
  asked[k].ud = ud;
  return (unsigned)searches;
}
void sb_streams_cancel(unsigned t) {}
unsigned net_resolve(const char *url, NetCb cb, void *ud) {
  int k = nresolving++ % 8;
  snprintf(resolving[k].url, sizeof resolving[k].url, "%s", url);
  resolving[k].cb = cb;
  resolving[k].ud = ud;
  return 1;
}
static void answer(const char *vid) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.name, sizeof s.name, "720p");
  snprintf(s.url, sizeof s.url, "http://addon/%s", vid);
  StreamGroup g = { "Addon", &s, 1 };
  for (int k = 0; k < 8; k++)
    if (!strcmp(asked[k].vid, vid)) {
      asked[k].part(&g, 0, asked[k].ud);
      asked[k].done(1, asked[k].ud);
    }
}
static void resolved(const char *vid) {
  char from[256], to[256];
  snprintf(from, sizeof from, "http://addon/%s", vid);
  int n = snprintf(to, sizeof to, "http://debrid/%s", vid);
  for (int k = 0; k < 8; k++)
    if (!strcmp(resolving[k].url, from))
      resolving[k].cb(200, (const unsigned char *)to, (size_t)n, resolving[k].ud);
}

static void on_load(const char *url, const char *mime, const char *id, void *ud) {
  loads++;
  snprintf(loaded, sizeof loaded, "%s", url);
}
static void on_hide(int at_once, void *ud) {
  hides++;
  cutNow = at_once;
}
static void on_unload(void *ud) {}
static void check(const char *what, int pass) {
  fails += !pass;
  printf("%s %s\n", pass ? "ok  " : "FAIL", what);
}
static Item A = { .id = "tt1", .type = "movie" }, B = { .id = "tt2", .type = "movie" };
/* at rest on a card for this long, 20 frames a second, from the idle time given */
static void rest(const Item *it, const Item *next, float from, float to) {
  BgtView v = { .browsing = 1, .focused = it, .next = next };
  for (float i = from; i < to; i += 0.05f) {
    v.idle = i;
    now += 0.05;
    bgt_tick(&v);
  }
}
static void fresh(const char *m, int power) {
  bgt_key();
  bgt_release_now();
  mode = m;
  saving = power;
  loads = hides = clipsWanted = searches = nresolving = 0;
  loaded[0] = qFocus[0] = 0;
  memset(SL, 0, sizeof SL);
  memset(CC, 0, sizeof CC);
  memset(asked, 0, sizeof asked);
  memset(resolving, 0, sizeof resolving);
  now += 10;
}

int main(void) {
  static const BgtHooks h = { on_load, on_hide, on_unload, NULL };
  bgt_init(&h);

  fresh("", 0);
  rest(&A, NULL, 0, 5);
  check("plugged in: the card's clip plays", loads == 1 && clipsWanted == 1 && !hides);
  saving = 2;
  rest(&A, NULL, 5, 7);
  check("power saving comes on: it stops", hides == 1 && bgt_state() == BGT_OFF);
  rest(&A, NULL, 7, 20);
  check("and does not start again", loads == 1);

  fresh("", 1);
  rest(&A, NULL, 0, 5);
  check("on battery: it plays", loads == 1 && !hides);

  fresh("", 2);
  rest(&A, NULL, 0, 6);
  bgt_key();
  rest(&B, NULL, 0, 6);
  check("power saving: no short clip loads", loads == 0);
  check("power saving: none is looked up", clipsWanted == 0);

  fresh("title", 2);
  rest(&A, &B, 0, 6);
  check("power saving: no addon is asked for one", searches == 0 && loads == 0);

  /* the title itself, the card to the right made ready ahead */
  fresh("title", 0);
  rest(&A, &B, 0, 0.5f);
  answer("tt1");
  rest(&A, &B, 0.5f, 0.6f);
  resolved("tt1");
  rest(&A, &B, 0.6f, 0.9f);
  check("the next card's link is looked for ahead", searches == 2 && !strcmp(asked[1].vid, "tt2"));
  bgt_key();
  rest(&B, NULL, 0, 0.5f); /* moved there before its addons answered */
  answer("tt2");
  rest(&B, NULL, 0.5f, 0.6f);
  resolved("tt2");
  rest(&B, NULL, 0.6f, 3);
  check("moved to it meanwhile: its answer still counts", !strcmp(loaded, "http://debrid/tt2"));

  /* another language wanted for trailers: the card's own clip is English */
  fresh("", 0);
  lang = "pob";
  locCb = NULL;
  rest(&A, NULL, 0, 3);
  check("a language named: the trailer in it is looked for first", locCb && !loads);
  Trailer t = { .url = "http://yt/pt" };
  if (locCb)
    locCb(&t, NULL, locUd);
  rest(&A, NULL, 3, 4);
  check("and it plays, past its opening card", !strcmp(loaded, "http://yt/pt") && bgt_trailer_skip() > 0);
  fresh("", 0);
  rest(&A, NULL, 0, 3);
  if (locCb)
    locCb(NULL, "unavailable", locUd);
  rest(&A, NULL, 3, 4);
  check("none in it: the clip", !strcmp(loaded, "http://clip/tt1") && bgt_trailer_skip() == 0);
  fresh("", 0);
  lang = "auto";
  rest(&A, NULL, 0, 3);
  check("following the audio's language: the clip, at once", !strcmp(loaded, "http://clip/tt1"));

  /* the focus goes to another title by itself, as Home's rows are made again, with no key pressed */
  fresh("", 0);
  rest(&A, NULL, 0, 3);
  bgt_playing();
  rest(&A, NULL, 3, 6);
  int still = !hides && bgt_state() == BGT_SHOW;
  rest(&B, NULL, 6, 6.05f);
  check("the focus moved without a key: the last title's is cut at once", still && hides == 1 && cutNow);
  rest(&B, NULL, 6.1f, 9);
  check("and the title there gets its own", !strcmp(loaded, "http://clip/tt2") && bgt_state() == BGT_LOAD);

  /* a billboard that turns by itself, with nobody there */
  fresh("", 0);
  for (int i = 0; i < 40; i++) { /* a new title every 20 seconds */
    rest(i % 2 ? &B : &A, NULL, (float)i * 20, (float)i * 20 + 20);
    bgt_release_now();
  }
  check("nobody there for five minutes: no more previews", loads >= 14 && loads <= 16);
  int before = loads;
  bgt_key();
  rest(&A, NULL, 0, 5);
  check("a key: they are back", loads == before + 1);

  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
