/* Exercise the real autoplay callbacks with a controlled clock and speed measurement. */
#include "../../src/core/best.c"
#include <assert.h>

static double now;
static char speed[32];
static int calls;
static unsigned frame;

double app_now(void) {
  return now;
}
unsigned app_frame(void) {
  return frame;
}
static void tick(void) {
  frame++;
  best_tick();
}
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
static const char *storedRank, *storedOrder; /* autoBestRank, autoBestOrder */
const char *store_get(const char *key, const char *fallback) {
  if (storedRank && !strcmp(key, "autoBestRank"))
    return storedRank;
  if (storedOrder && !strcmp(key, "autoBestOrder"))
    return storedOrder;
  return strcmp(key, "netMbps") ? fallback : speed;
}
void store_set(const char *key, const char *value) {
  if (!strcmp(key, "netMbps"))
    snprintf(speed, sizeof speed, "%s", value);
}
cJSON *store_node(const char *key) {
  (void)key;
  return NULL;
}
int store_set_node(const char *key, cJSON *value) {
  (void)key;
  cJSON_Delete(value);
  return 1;
}
void sb_stream_info(const Stream *s, char *out, size_t cap) {
  snprintf(out, cap, "%s %s", s->name, s->title);
}
int sb_stream_is_limit(const Stream *s) {
  (void)s;
  return 0;
}
const char *subs_lang_name(const char *code) {
  return code;
}
const char *i18n_lang_said(const char *name) {
  return name;
}
/* the addons asked for the title, by the index their answers come with, and the viewer's order of the installed ones */
static unsigned long long asked[4], prioKeys[8];
static int nAsked, nPrioKeys;
int sb_stream_addons(const char *type, const char *vid, StreamAddon *out, int max) {
  (void)type;
  (void)vid;
  for (int i = 0; i < nAsked && i < max; i++)
    out[i].key = asked[i];
  return nAsked;
}
int sb_addon_prio_keys(unsigned long long *keys, int max) {
  for (int i = 0; i < nPrioKeys && i < max; i++)
    keys[i] = prioKeys[i];
  return nPrioKeys;
}
unsigned sb_streams_ex(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, StreamAnsCb ans,
                       void *ud) {
  (void)type;
  (void)vid;
  (void)part;
  (void)done;
  (void)ans;
  (void)ud;
  return 1;
}
static int p2pOk;
int p2p_available(void) {
  return p2pOk;
}
static char lastTitle[160], lastSum[192];
static int nothing; /* done(NULL, NULL): nothing suits */
static int listed; /* done(NULL, line): "Show the list" */
static void picked(const Stream *s, const BestRate *r, void *ud) {
  (void)ud;
  if (!s && !r) {
    nothing++;
    return;
  }
  if (!s) {
    assert(r && r->sum[0]);
    snprintf(lastSum, sizeof lastSum, "%s", r->sum);
    listed++;
    return;
  }
  assert(r && r->s == s);
  snprintf(lastTitle, sizeof lastTitle, "%s", s->title);
  calls++;
}
static void start(const char *mbps) {
  flow_end();
  memset(&F, 0, sizeof F);
  snprintf(speed, sizeof speed, "%s", mbps);
  now = calls = listed = nothing = 0;
  lastTitle[0] = lastSum[0] = 0;
  caps = (TvCaps){ .maxRes = 1080 };
  capsKnown = capsTrusted = 1;
  F.on = 1;
  F.tok = 1;
  F.dur = 100;
  F.durKnown = 1;
  F.cb = picked;
}
static void offer_as(const char *title, int gi) {
  StreamGroup g = { 0 };
  g.items = calloc(1, sizeof *g.items);
  assert(g.items);
  g.n = 1;
  snprintf(g.items->url, sizeof g.items->url, "https://example.test/stream%d", gi);
  snprintf(g.items->title, sizeof g.items->title, "%s", title);
  on_part(&g, gi, (void *)(uintptr_t)1);
}
static void offer_p2p(const char *title, int gi) {
  StreamGroup g = { 0 };
  g.items = calloc(1, sizeof *g.items);
  assert(g.items);
  g.n = 1;
  g.items->p2p = 1;
  snprintf(g.items->url, sizeof g.items->url, "p2p://abcdef/%d", gi);
  snprintf(g.items->title, sizeof g.items->title, "%s", title);
  on_part(&g, gi, (void *)(uintptr_t)1);
}
static void offer(void) {
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
}
static void want_lang(const char *pri, int list) {
  snprintf(F.langs.pri, sizeof F.langs.pri, "%s", pri);
  F.noLangList = list;
}
static void want_order(const char *rank, const char *l) {
  best_order_for(rank, l, &F.ord);
}
static int prefer_episode(const Stream *s) {
  if (strstr(s->title, "Season pack"))
    return 2;
  return strstr(s->title, "Same release") != NULL;
}

static void next_episode_flow(void) {
  start("100");
  F.prefer = prefer_episode;
  offer_as("Other 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 0);

  offer_as("Same release 720p WEB-DL 2 GB", 1);
  assert(calls == 0);
  offer_as("Season pack 720p WEB-DL 2 GB", 2);
  assert(calls == 1 && strstr(lastTitle, "Season pack"));

  start("100");
  F.prefer = prefer_episode;
  offer_as("Other 1080p WEB-DL 4 GB", 0);
  offer_as("Same release 720p WEB-DL 2 GB", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Same release"));

  /* a likely match that names the wanted language worse than another stream is not kept: the pick Play would make */
  start("100");
  F.prefer = prefer_episode;
  want_lang("por", 0);
  offer_as("Same release 1080p WEB-DL 4 GB Russian", 0);
  offer_as("Other 1080p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Other") && !F.on);
  /* ...one that names no language loses to one that names it */
  start("100");
  F.prefer = prefer_episode;
  want_lang("por", 0);
  offer_as("Same release 1080p WEB-DL 4 GB", 0);
  offer_as("Other 1080p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Other"));
  /* ...one that names it too is kept, even when another one in it is better */
  start("100");
  F.prefer = prefer_episode;
  want_lang("por", 0);
  offer_as("Same release 720p WEB-DL 2 GB Dublado Portuguese", 0);
  offer_as("Other 1080p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Same release"));
  /* ...and when no stream names it better, or no language is wanted, the match stays */
  start("100");
  F.prefer = prefer_episode;
  want_lang("por", 0);
  offer_as("Same release 720p WEB-DL 2 GB Russian", 0);
  offer_as("Other 1080p WEB-DL 4 GB Russian", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Same release"));
  start("100");
  F.prefer = prefer_episode;
  offer_as("Same release 720p WEB-DL 2 GB Russian", 0);
  offer_as("Other 1080p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "Same release"));
  /* the very same torrent (a season pack) is kept whatever its language */
  start("100");
  F.prefer = prefer_episode;
  want_lang("por", 0);
  offer_as("Season pack 1080p WEB-DL 4 GB Russian", 0);
  offer_as("Other 1080p WEB-DL 4 GB Dublado Portuguese", 1);
  assert(calls == 1 && strstr(lastTitle, "Season pack"));

  start("100");
  F.prefer = prefer_episode;
  F.first = 1;
  offer_as("Other 1080p WEB-DL 4 GB", 1);
  offer_as("First addon 720p WEB-DL 2 GB", 0);
  assert(calls == 0);
  now = 13;
  tick();
  assert(calls == 1 && strstr(lastTitle, "First addon"));
}

/* Next source (#501): a stream passed over stays out of that video's choices only, by its address and by its file (an
   addon that seals its links anew), is not taken for failed, and best_pass_clear() lets it back */
static void next_source_flow(void) {
  Stream a = { 0 }, b, c = { 0 };
  snprintf(a.url, sizeof a.url, "https://example.test/stream0");
  snprintf(a.filename, sizeof a.filename, "Movie.2024.1080p.WEB-DL.mkv");
  a.size = 4e9;
  b = a; /* the same file under a new address */
  snprintf(b.url, sizeof b.url, "https://example.test/sealed/stream0");
  snprintf(c.url, sizeof c.url, "https://example.test/stream1");
  start("100");
  snprintf(F.vid, sizeof F.vid, "tt1");
  best_pass("tt1", &a);
  assert(!first_usable_and_fresh(&a) && !first_usable_and_fresh(&b) && first_usable_and_fresh(&c));
  assert(!was_skipped(&a)); /* (not a failure: kept for no other choice) */
  offer_as("Movie 2160p WEB-DL 8 GB", 0); /* stream0: passed */
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "720p"));
  start("100");
  snprintf(F.vid, sizeof F.vid, "tt2"); /* another video: nothing passed there */
  assert(first_usable_and_fresh(&a));
  start("100");
  snprintf(F.vid, sizeof F.vid, "tt1");
  best_pass("tt1", &c); /* both passed: nothing left */
  offer_as("Movie 2160p WEB-DL 8 GB", 0);
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 0 && nothing == 1);
  best_pass("tt2", &c); /* passing on another video forgets the last one's */
  start("100");
  snprintf(F.vid, sizeof F.vid, "tt1");
  assert(first_usable_and_fresh(&a));
  best_pass("tt1", &a);
  best_pass_clear();
  assert(first_usable_and_fresh(&a));
}

/* Settings > Autoplay > Addon priority: the account asks Torrentio (10), Comet (20), DebridSearch (30); the viewer wants
   DebridSearch, X (not serving this title), Torrentio, Comet. Then the order changes while they answer: this choice
   keeps the one it began with */
static void prio_start(int first) {
  static const unsigned long long A[] = { 10, 20, 30 }, P[] = { 30, 99, 10, 20 };
  start("100");
  F.first = first;
  memcpy(asked, A, sizeof A);
  memcpy(prioKeys, P, sizeof P);
  nAsked = 3;
  nPrioKeys = 4;
  on_caps(NULL, (void *)(uintptr_t)1);
  assert(F.nAt == 3 && F.at[0] == 1 && F.at[1] == 2 && F.at[2] == 0);
  prioKeys[0] = 20;
}
static void addon_priority_flow(void) {
  void *tok = (void *)(uintptr_t)1;
  /* Advanced ranking with the addon on top: DebridSearch's 720p over Torrentio's 1080p, whatever came first */
  prio_start(0);
  want_order("custom", "addon,res,lang,quality,size,direct");
  offer_as("Movie 1080p WEB-DL 4 GB Torrentio", 0);
  offer_as("Movie 1080p WEB-DL 4 GB Comet", 1);
  offer_as("Movie 720p WEB-DL 2 GB DebridSearch", 2);
  on_done(3, tok);
  assert(calls == 1 && strstr(lastTitle, "DebridSearch"));
  /* ...the next addon when the first one has nothing the line carries */
  prio_start(0);
  want_order("custom", "addon,res,lang,quality,size,direct");
  offer_as("Movie 1080p WEB-DL 4 GB Comet", 1);
  offer_as("Movie 1080p REMUX 300 GB DebridSearch", 2);
  offer_as("Movie 720p WEB-DL 2 GB Torrentio", 0);
  on_done(3, tok);
  assert(calls == 1 && strstr(lastTitle, "Torrentio"));
  /* the addon last: only between equal streams; the picture ranking leaves it out */
  prio_start(0);
  want_order("custom", "res,lang,quality,size,direct,addon");
  offer_as("Movie 1080p WEB-DL 4 GB Torrentio", 0);
  offer_as("Movie 720p WEB-DL 2 GB DebridSearch", 2);
  on_done(3, tok);
  assert(calls == 1 && strstr(lastTitle, "Torrentio"));
  prio_start(0);
  want_order("custom", "res,lang,quality,size,direct,addon");
  offer_as("Movie 1080p WEB-DL 4 GB Torrentio", 0);
  offer_as("Movie 1080p WEB-DL 4 GB DebridSearch", 2);
  on_done(3, tok);
  assert(calls == 1 && strstr(lastTitle, "DebridSearch"));
  prio_start(0);
  want_order("picture", "");
  offer_as("Movie 720p WEB-DL 2 GB DebridSearch", 2);
  offer_as("Movie 1080p WEB-DL 4 GB Torrentio", 0);
  on_done(3, tok);
  assert(calls == 1 && strstr(lastTitle, "Torrentio"));
  /* "First in the addon's list": DebridSearch's at once, though Torrentio answered first and Comet not yet */
  prio_start(1);
  offer_as("Movie 1080p Torrentio", 0);
  on_ans(2, 3, 0, tok);
  assert(calls == 0);
  offer_as("Movie 720p DebridSearch", 2);
  assert(calls == 1 && strstr(lastTitle, "DebridSearch"));
  /* ...it has nothing: Torrentio's as soon as that is known */
  prio_start(1);
  offer_as("Movie 1080p Torrentio", 0);
  on_ans(2, 3, 0, tok);
  assert(calls == 0);
  on_ans(1, 3, 2, tok);
  assert(calls == 1 && strstr(lastTitle, "Torrentio"));
  /* ...it never answers: the 12 s end the wait */
  prio_start(1);
  offer_as("Movie 1080p Comet", 1);
  on_ans(2, 3, 1, tok);
  on_ans(1, 3, 0, tok);
  assert(calls == 0);
  now = 12.2;
  tick();
  assert(calls == 1 && strstr(lastTitle, "Comet"));
  /* a source list's own mark goes by the same order, by each stream's addon */
  Stream a = { 0 }, b = { 0 };
  const Stream *l[2] = { &a, &b };
  snprintf(a.url, sizeof a.url, "https://example.test/a");
  snprintf(b.url, sizeof b.url, "https://example.test/b");
  snprintf(a.title, sizeof a.title, "Movie 1080p WEB-DL 4 GB");
  snprintf(b.title, sizeof b.title, "Movie 720p WEB-DL 2 GB");
  a.addonKey = 10;
  b.addonKey = 30;
  prioKeys[0] = 30;
  TvCaps tv = { .maxRes = 1080 };
  assert(best_pick_l(l, 2, 100, &tv, 100, NULL, NULL) == &a); /* (Picture) */
  storedRank = "custom";
  storedOrder = "addon";
  assert(best_pick_l(l, 2, 100, &tv, 100, NULL, NULL) == &b);
  storedRank = storedOrder = NULL;
}

/* a series' running time as the details tell it (best_series_min's cases are in rank_test.c) */
int sb_runtime_min(const char *s) {
  return atoi(s);
}
static int told(const char *type, const char *id, const char *runtime, int episodes) {
  cJSON *m = cJSON_CreateObject(), *v = cJSON_AddArrayToObject(m, "videos");
  cJSON_AddStringToObject(m, "type", type);
  cJSON_AddStringToObject(m, "id", id);
  cJSON_AddStringToObject(m, "runtime", runtime);
  for (int i = 0; i < episodes; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddNumberToObject(e, "season", 1);
    cJSON_AddItemToArray(v, e);
  }
  int min = best_runtime(m);
  cJSON_Delete(m);
  return min;
}
static void runtimes(void) {
  assert(told("series", "tt1", "45 min", 10) == 45 && told("series", "tt1", "1014 min", 18) == 56);
  assert(told("series", "tt1", "2 min", 12) == 0);
  assert(told("series", "kitsu:12", "2 min", 12) == 2); /* (a short is told as a short there) */
  assert(told("movie", "tt2", "3 min", 2) == 3 && told("movie", "tt2", "240 min", 4) == 240);
}
int main(void) {
  runtimes();
  addon_priority_flow();
  next_episode_flow();
  next_source_flow();
  start("0");
  offer();
  now = 2;
  tick();
  assert(calls == 0 && F.tGrace);
  mail.speedReady = mail.speedOk = 1;
  mail.mbps = 100;
  tick();
  assert(calls == 1 && !F.on);
  offer();
  on_ans(0, 2, 0, (void *)(uintptr_t)1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on && F.n == 0);

  start("100");
  offer();
  assert(calls == 0);
  now = 0.5;
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on);

  start("100");
  F.durKnown = 0;
  offer();
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on);

  /* "Show the list" (autoBestNoLang): the final reply has no stream in the wanted language -> done(NULL, line) */
  start("100");
  want_lang("por", 1);
  offer_as("Movie 1080p WEB-DL 4 GB English", 0);
  now = 2;
  tick();
  assert(calls == 0 && listed == 0 && F.on); /* (an early pick needs tier 0: none) */
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 0 && listed == 1 && !F.on && strstr(lastSum, "No stream in"));
  /* ...a stream in the language that cannot be played (a cam) does not count */
  start("100");
  want_lang("por", 1);
  offer_as("Movie 1080p WEB-DL 4 GB English", 0);
  offer_as("Movie HDCAM 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 0 && listed == 1);
  /* ...a late stream in the language: the normal pick stands, in that language even if the winner was another */
  start("100");
  want_lang("por", 1);
  offer_as("Movie 2160p WEB-DL 4 GB English", 0);
  offer_as("Movie 720p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && listed == 0 && !F.on);
  /* the same winner in another language with the picture's rules (picture mode): a pick, not the list, as a Portuguese
     stream exists */
  start("100");
  want_lang("por", 1);
  want_order("picture", "");
  offer_as("Movie 2160p WEB-DL 4 GB English", 0);
  offer_as("Movie 720p WEB-DL 4 GB Dublado Portuguese", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && listed == 0);
  /* the setting off ("play"): the best of what there is */
  start("100");
  want_lang("por", 0);
  offer_as("Movie 1080p WEB-DL 4 GB English", 0);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && listed == 0);
  /* "First in the addon's list" is not affected by the list setting */
  start("100");
  F.first = 1;
  want_lang("por", 1);
  offer_as("Movie 1080p WEB-DL 4 GB English", 0);
  on_ans(0, 1, 0, (void *)(uintptr_t)1);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && listed == 0 && !strcmp(lastTitle, "Movie 1080p WEB-DL 4 GB English"));

  /* "Wait for all addons" (the default): a pick that is ideal is still not made early; the stream of a slower addon
     takes part, and a slow one is waited for only until the 12 s */
  start("100");
  F.waitAll = 1;
  offer_as("Movie 1080p WEB-DL 400 MB", 0);
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  offer_as("Movie 1080p BluRay REMUX 8 GB", 1);
  now = 5;
  tick();
  assert(calls == 0 && F.on);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on && strstr(lastTitle, "REMUX"));
  start("100");
  F.waitAll = 1;
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 11.9;
  tick();
  assert(calls == 0 && F.on);
  now = 12.2;
  tick();
  assert(calls == 1 && !F.on); /* (an addon that never answers: the 12 s end the wait) */
  /* the setting off keeps the early pick */
  start("100");
  F.waitAll = 0;
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 1 && !F.on);

  /* the addon criterion: a custom order never picks early; addon 1 (a perfect stream) came first, addon 0's stream
     (the one the order wants) comes later and must win */
  start("100");
  want_order("custom", "addon,res,lang,quality,size,direct");
  offer_as("Movie 1080p WEB-DL 4 GB Addon1", 1);
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  offer_as("Movie 720p WEB-DL 4 GB Addon0", 0);
  now = 4;
  tick();
  assert(calls == 0 && F.on);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on && strstr(lastTitle, "Addon0"));
  /* the control: the language preset takes the same early pick */
  start("100");
  want_order("lang", "");
  offer_as("Movie 1080p WEB-DL 4 GB Addon1", 1);
  now = 2;
  tick();
  assert(calls == 1 && !F.on && strstr(lastTitle, "Addon1"));
  /* the preferences: a ceiling of 720 on a 1080 panel: the 1080p stream is out, the 720p one is an early pick */
  start("100");
  F.ord.res = 720;
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 0 && F.on); /* (only a stream above the ceiling: nothing to pick yet) */
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  now = 4;
  tick();
  assert(calls == 1 && !F.on && strstr(lastTitle, "720p"));
  /* ...and no ceiling: the 1080p one is the early pick */
  start("100");
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 1 && !F.on && strstr(lastTitle, "1080p"));
  /* the headroom: a 50 GB 1080p remux over 100 min (68 Mbps) does not fit 100 Mbps at 2.5 times its bitrate, so it is
     no early pick (at 1.3 it was); a lighter one from a later addon is, and wins */
  start("100");
  offer_as("Movie 1080p BluRay REMUX 50 GB", 0);
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  offer_as("Movie 1080p WEB-DL 8 GB", 1);
  now = 4;
  tick();
  assert(calls == 1 && !F.on && strstr(lastTitle, "8 GB"));
  /* an unticked source type is no early pick */
  start("100");
  F.ord.qmask = BEST_Q_BLURAY | BEST_Q_REMUX | BEST_Q_HDTV;
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on); /* (the only stream still plays) */
  /* "Debrid only": a P2P stream is not played in best mode, and not in first mode either */
  p2pOk = 1;
  start("100");
  F.ord.stype = 1;
  offer_p2p("Movie 1080p WEB-DL 4 GB seeds: 200", 0);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 0 && !F.on && nothing == 1);
  start("100");
  offer_p2p("Movie 1080p WEB-DL 4 GB seeds: 200", 0);
  on_done(1, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on); /* (both: it plays) */
  start("100");
  F.first = 1;
  F.ord.stype = 1;
  offer_p2p("Movie 1080p WEB-DL 4 GB seeds: 200", 0);
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  on_ans(0, 1, 0, (void *)(uintptr_t)1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on && strstr(lastTitle, "720p")); /* (the later addon, not the P2P one) */
  start("100");
  F.first = 1;
  offer_p2p("Movie 1080p WEB-DL 4 GB seeds: 200", 0);
  offer_as("Movie 720p WEB-DL 2 GB", 1);
  on_ans(0, 1, 0, (void *)(uintptr_t)1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && strstr(lastTitle, "1080p")); /* (both: the first in the list) */
  /* P2P preferred: never an early pick, and it wins on the full choice */
  start("100");
  F.ord.stype = 2;
  offer_as("Movie 1080p WEB-DL 4 GB", 0);
  now = 2;
  tick();
  assert(calls == 0 && F.on);
  offer_p2p("Movie 1080p WEB-DL 4 GB seeds: 200", 1);
  on_done(2, (void *)(uintptr_t)1);
  assert(calls == 1 && !F.on && strstr(lastTitle, "seeds"));
  p2pOk = 0;
  /* the wanted language's sources after a choice in another one */
  static const struct {
    const char *want, *a, *b, *rank;
    int left;
  } LEFT[] = {
    { "spa", "Movie 1080p WEB-DL English 4 GB", "Movie 720p WEB-DL Castellano 2 GB", "picture", BEST_LEFT_LOWER },
    { "spa", "Movie 1080p WEB-DL 4 GB", "Movie 2160p WEB-DL Castellano 9 GB", "picture", BEST_LEFT_UNPLAYED },
    { "spa", "Movie 1080p WEB-DL 4 GB", "Movie 720p WEB-DL French 2 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL English 9 GB", "Movie 1080p WEB-DL Castellano 2 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL 4 GB", "Movie WEB-DL Castellano 2 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie WEB-DL 4 GB", "Movie 720p HDTV Castellano 1 GB", "size", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL 4 GB", "\xe2\x8f\xb3 Movie 1080p WEB-DL Castellano 9 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL 4 GB", "Movie 1080p TS Castellano 9 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL Castellano 4 GB", "Movie 720p WEB-DL Castellano 2 GB", "picture", BEST_LEFT_NONE },
    { "spa", "Movie 1080p WEB-DL English 4 GB", "Movie 720p WEB-DL Castellano 2 GB", "lang", BEST_LEFT_NONE },
    { "eng", "Movie 1080p WEB-DL 4 GB", "Movie 720p WEB-DL English 2 GB", "picture", BEST_LEFT_NONE },
    { "", "Movie 1080p WEB-DL 4 GB", "Movie 720p WEB-DL Castellano 2 GB", "picture", BEST_LEFT_NONE },
  };
  for (size_t i = 0; i < sizeof LEFT / sizeof *LEFT; i++) {
    start("100");
    snprintf(F.vid, sizeof F.vid, "tt%zu", i);
    want_lang(LEFT[i].want, 0);
    want_order(LEFT[i].rank, "");
    offer_as(LEFT[i].a, 0);
    offer_as(LEFT[i].b, 1);
    on_done(2, (void *)(uintptr_t)1);
    char vid[8];
    snprintf(vid, sizeof vid, "tt%zu", i);
    if (calls != 1 || best_lang_left(vid) != LEFT[i].left || best_lang_left("tt")) {
      printf("FAILED left %zu: %d, want %d (%s)\n", i, best_lang_left(vid), LEFT[i].left, lastTitle);
      return 1;
    }
  }
  /* a failed stream stays out when its addon gives the same file a new address on the next request (#494) */
  {
    Stream a = { 0 }, b = { 0 }, c = { 0 }, d = { 0 };
    snprintf(a.url, sizeof a.url, "https://aio.test/sealed/AAA/movie.mkv");
    snprintf(a.filename, sizeof a.filename, "Movie.2024.1080p.HEVC.444.mkv");
    a.size = 15032385536;
    b = a; /* the same file, sealed anew */
    snprintf(b.url, sizeof b.url, "https://aio.test/sealed/BBB/movie.mkv");
    c = b; /* another file of the same name and size would not be told apart; one of another size is */
    c.size = 9000000000;
    snprintf(c.url, sizeof c.url, "https://aio.test/sealed/CCC/movie.mkv");
    snprintf(d.url, sizeof d.url, "https://plain.test/x.mkv"); /* no filename or size: by its address only */
    assert(!was_skipped(&a) && !was_skipped(&b));
    best_skip(&a);
    assert(was_skipped(&a) && was_skipped(&b) && !was_skipped(&c) && !was_skipped(&d));
    best_skip(&d);
    Stream e = { 0 };
    snprintf(e.url, sizeof e.url, "https://plain.test/y.mkv");
    assert(was_skipped(&d) && !was_skipped(&e));
    assert(!first_usable_and_fresh(&b) && first_usable_and_fresh(&c));
    double failedAt = now; /* half an hour later both are streams like any other: the connection may have been down */
    now = failedAt + 1700;
    assert(was_skipped(&b) && was_skipped(&d));
    best_skip(&d); /* (failed again: counted from now) */
    now = failedAt + 1900;
    assert(!was_skipped(&a) && !was_skipped(&b) && first_usable_and_fresh(&b) && was_skipped(&d));
    now = failedAt;
    /* one that broke while it played: a fresh link to the same file is let through once */
    Stream f = a, g = a;
    f.size = g.size = 12000000000;
    snprintf(f.url, sizeof f.url, "https://aio.test/sealed/FFF/movie.mkv");
    snprintf(g.url, sizeof g.url, "https://aio.test/sealed/GGG/movie.mkv");
    best_skip_link(&f);
    assert(was_skipped(&f) && !was_skipped(&g));
    best_skip_link(&g);
    assert(was_skipped(&g));
    snprintf(g.url, sizeof g.url, "https://aio.test/sealed/HHH/movie.mkv");
    assert(was_skipped(&g));
    snprintf(e.url, sizeof e.url, "https://plain.test/z.mkv"); /* no file named: its address, as before */
    best_skip_link(&e);
    assert(was_skipped(&e));
  }
  puts("early autoplay flow passed");
}
