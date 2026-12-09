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
const char *T1(const char *en, const char *k, const char *v) {
  (void)k;
  (void)v;
  return en;
}
const char *store_get(const char *key, const char *fallback) {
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
int main(void) {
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
  puts("early autoplay flow passed");
}
