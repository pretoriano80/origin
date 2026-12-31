/* Settings > Search: which of IMDb and the addons are asked, the language asked of IMDb, and the results put together.
 */
#include "screens/search.c"
#include "core/addons.h"
#include "core/iptv_lists.h"
#include <assert.h>

static cJSON *addons;
static struct {
  char k[64], v[16];
} kv[16];
static int nkv;
static const char *appLang = "en";
cJSON *store_node(const char *key) {
  return !strcmp(key, "addons") ? addons : NULL;
}
void store_set(const char *key, const char *value) {
  int i = 0;
  while (i < nkv && strcmp(kv[i].k, key))
    i++;
  if (i == nkv)
    nkv++;
  snprintf(kv[i].k, sizeof kv[i].k, "%s", key);
  snprintf(kv[i].v, sizeof kv[i].v, "%s", value);
}
const char *store_get(const char *key, const char *fallback) {
  for (int i = 0; i < nkv; i++)
    if (!strcmp(kv[i].k, key))
      return kv[i].v;
  return fallback;
}
const char *i18n_lang(void) {
  return appLang;
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
/* what putting the results together calls of the rest of the app */
Scr SCR;
TopNav topNav;
double app_now(void) {
  return 100;
}
int plat_mem_total_mb(void) {
  return 0;
}
void net_cancel_queued(unsigned id) {
  (void)id;
}
static int linkDown;
int net_link_down(void) {
  return linkDown;
}
unsigned store_serial(void) {
  return 1;
}
int tmcol_is(const Item *it) {
  (void)it;
  return 0;
}
int app_disc_tab_on(int dtype) {
  (void)dtype;
  return 0;
}
const char *T(const char *en) {
  return en;
}
int iptv_count(void) {
  return 0;
}
int iptv_info(int i, IptvInfo *out) {
  (void)i;
  (void)out;
  return 0;
}
int iptv_live_defs(CatalogDef *out, int max, const char *want) {
  (void)out;
  (void)max;
  (void)want;
  return 0;
}
unsigned iptv_generation(void) {
  return 0;
}

static void asks(const char *want, int live) {
  static CatalogDef d[8];
  char got[100] = "";
  int n = sb_search_defs_chosen("x y", d, 8, live);
  for (int i = 0; i < n; i++)
    snprintf(got + strlen(got), sizeof got - strlen(got), "%.1s ", d[i].url + 8);
  if (strcmp(got, want))
    fprintf(stderr, "asked \"%s\", want \"%s\"\n", got, want);
  assert(!strcmp(got, want));
}
static void sources(void) {
  static SearchFrom f[8];
  static CatalogDef d[8];
#define SEARCHES "\"extra\":[{\"name\":\"search\"}]"
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\",\"name\":\"A\","
                       "\"catalogs\":[{\"id\":\"s\",\"type\":\"movie\"," SEARCHES "}]}},"
                       "{\"transportUrl\":\"https://b.test/manifest.json\",\"manifest\":{\"id\":\"b\",\"name\":\"B\","
                       "\"catalogs\":[{\"id\":\"s\",\"type\":\"movie\"," SEARCHES
                       "},{\"id\":\"t\",\"type\":\"tv\"," SEARCHES "}]}},"
                       "{\"transportUrl\":\"https://c.test/manifest.json\",\"manifest\":{\"id\":\"c\",\"name\":\"C\","
                       "\"catalogs\":[{\"id\":\"s\",\"type\":\"movie\"}]}}]");
  assert(addons);
  /* nothing chosen: all, and an addon with no search is no source */
  int n = sb_search_from(f, 8);
  assert(n == 3 && !strcmp(f[0].name, "IMDb") && !strcmp(f[1].name, "A") && !strcmp(f[2].name, "B"));
  assert(f[0].on && f[1].on && f[2].on && sb_search_imdb());
  assert(sb_search_from(f, 2) == 2);
  asks("a b b ", 0);
  asks("b ", 1);
  /* A off: not asked by Search; a collection's page and Kids' list of titles go on asking everything */
  n = sb_search_from(f, 8);
  assert(sb_search_from_set(f, n, 1, 0));
  asks("b b ", 0);
  assert(sb_search_defs_type("x", d, 8, 0) == 3);
  /* only IMDb: no catalogue at all, but the only Live TV addon still answers a search of the channels */
  n = sb_search_from(f, 8);
  assert(!f[1].on && sb_search_from_set(f, n, 2, 0));
  asks("", 0);
  asks("b ", 1);
  /* the last one cannot be taken off */
  n = sb_search_from(f, 8);
  assert(f[0].on && !f[1].on && !f[2].on && !sb_search_from_set(f, n, 0, 0) && sb_search_imdb());
  /* only B; then B is switched off: the ones left are asked, not nobody, and B's choice is back with it */
  assert(sb_search_from_set(f, n, 2, 1));
  n = sb_search_from(f, 8);
  assert(sb_search_from_set(f, n, 0, 0) && !sb_search_imdb());
  asks("b b ", 0);
  store_set("adOn_b", "false");
  n = sb_search_from(f, 8);
  assert(n == 2 && f[0].on && f[1].on && sb_search_imdb());
  asks("a ", 0);
  store_set("adOn_b", "true");
  asks("b b ", 0);
  assert(!sb_search_imdb());
  /* a tick taken off while all counted as ticked leaves exactly the others */
  store_set("adOn_b", "false");
  n = sb_search_from(f, 8);
  assert(sb_search_from_set(f, n, 0, 0));
  asks("a ", 0);
  assert(!sb_search_imdb());
}
static void language(void) {
  char h[96];
  assert(!sb_suggest_headers(h, sizeof h));
  appLang = "pt-BR";
  assert(!strcmp(sb_suggest_headers(h, sizeof h), "x-imdb-user-country: BR\nx-imdb-user-language: pt-BR"));
  appLang = "pt";
  assert(!strcmp(sb_suggest_headers(h, sizeof h), "x-imdb-user-country: PT\nx-imdb-user-language: pt-PT"));
  store_set("sugLang", "es");
  assert(strstr(sb_suggest_headers(h, sizeof h), "es-ES"));
  store_set("sugLang", "en"); /* English in an app in Portuguese */
  assert(!sb_suggest_headers(h, sizeof h));
}
static void put(ItemList *l, const char *id, const char *name) {
  if (!l->items)
    l->items = calloc(8, sizeof(Item));
  Item *it = &l->items[l->n++];
  snprintf(it->id, sizeof it->id, "%s", id);
  snprintf(it->type, sizeof it->type, "movie");
  snprintf(it->name, sizeof it->name, "%s", name);
}
static void shown(const char *want) {
  char got[300] = "";
  for (int i = 0; i < S.items.n; i++)
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s|", S.items.items[i].name);
  if (strcmp(got, want))
    fprintf(stderr, "shown \"%s\", want \"%s\"\n", got, want);
  assert(!strcmp(got, want));
}
static void results(void) {
  snprintf(S.q, sizeof S.q, "lion");
  snprintf(S.askedQ, sizeof S.askedQ, "lion");
  put(&S.top, "tt1", "O Rei Leão");
  S.ncat = 2;
  S.catCine[0] = 1;
  put(&S.cat[0], "tt1", "The Lion King");
  put(&S.cat[0], "tt3", "Lionheart");
  put(&S.cat[0], "tt2", "Lion");
  put(&S.cat[1], "tt4", "Leão de Aço");
  put(&S.cat[1], "tt3", "Leão Branco");
  merge();
  /* IMDb's title stays; Cinemeta's gives way to the other addon's, in its place */
  shown("O Rei Leão|Leão de Aço|Leão Branco|Lion|");
  /* more is typed: a title found by another name of its own stays until the answers come, one whose name stopped
     fitting goes */
  snprintf(S.q, sizeof S.q, "lion k");
  keep_fitting();
  shown("O Rei Leão|Leão de Aço|Leão Branco|");
  /* another word altogether: nothing of the last search stays */
  snprintf(S.q, sizeof S.q, "matrix");
  keep_fitting();
  shown("");
}
static void ask(const char *q, int ncat) { /* a search with nothing answered yet */
  drop_asked();
  snprintf(S.q, sizeof S.q, "%s", q);
  snprintf(S.askedQ, sizeof S.askedQ, "%s", q);
  S.topDone = S.catGone = 1;
  S.ncat = ncat;
  memset(S.catCine, 0, sizeof S.catCine);
  memset(S.catDone, 0, sizeof S.catDone);
  memset(S.catFail, 0, sizeof S.catFail);
}
static void late_answers(void) {
  itemlist_clear(&S.items);
  S.zone = 0;
  ask("star", 3);
  put(&S.cat[0], "a1", "Star 1");
  put(&S.cat[0], "a2", "Star 2");
  put(&S.cat[0], "a3", "Star 3");
  merge();
  shown("Star 1|Star 2|Star 3|");
  /* the focus is on the keys: a late addon takes its turns among the others */
  put(&S.cat[1], "b1", "Stark 1");
  put(&S.cat[1], "b2", "Stark 2");
  merge();
  shown("Star 1|Stark 1|Star 2|Stark 2|Star 3|");
  /* it is among the results: nothing on show moves or changes, a title already there is not shown twice, and what is
     new comes after */
  S.zone = 2;
  S.ri = 3;
  put(&S.cat[2], "c1", "Starman");
  put(&S.cat[2], "b2", "Stark 2 by another name");
  put(&S.cat[2], "c3", "STAR 3");
  put(&S.cat[2], "c4", "Starship");
  merge();
  shown("Star 1|Stark 1|Star 2|Stark 2|Star 3|Starman|Starship|");
  assert(S.ri == 3);
  /* the next search: titles of the last one that still fit stay until the first answer, then go, unless the viewer
     has moved to one of them since */
  ask("star", 1);
  put(&S.cat[0], "d1", "Star Trek");
  merge();
  shown("Star Trek|");
  ask("star", 1);
  S.pickTok = S.tok;
  put(&S.cat[0], "e1", "Star Wars");
  merge();
  shown("Star Trek|Star Wars|");
  /* a phone has no focus: its results stay while they are scrolled */
  S.zone = 0;
  S.hold = 1;
  ask("star", 1);
  put(&S.cat[0], "f1", "Star Dust");
  merge();
  shown("Star Trek|Star Wars|Star Dust|");
  S.hold = 0;
  merge();
  shown("Star Dust|");
}
static void all_shown(void) { /* what the addons found is all there, whoever they are */
  itemlist_clear(&S.items);
  ask("n", NCAT);
  for (int c = 0; c < NCAT; c++) {
    S.cat[c].items = calloc(20, sizeof(Item));
    for (int i = 0; i < 20; i++) {
      Item *it = &S.cat[c].items[S.cat[c].n++];
      snprintf(it->id, sizeof it->id, "n%d.%d", c, i);
      snprintf(it->name, sizeof it->name, "n %d %d", c, i);
      snprintf(it->poster, sizeof it->poster, "https://p.test/%d.%d", c, i);
    }
  }
  merge();
  assert(S.items.n == NCAT * 20 && S.npu == S.items.n);
  assert(!strcmp(S.items.items[NCAT].id, "n0.1") && !strcmp(S.pu[S.items.n - 1], "https://p.test/31.19"));
}
static void says(const char *want) {
  merge();
  const char *got = S.fail ? search_failed_words() : "";
  if (strcmp(got, want))
    fprintf(stderr, "said \"%s\", want \"%s\"\n", got, want);
  assert(!strcmp(got, want) && search_failed() == (want[0] != 0));
}
static void failures(void) {
  itemlist_clear(&S.items);
  store_set("seOn_#imdb", "true");
  assert(sb_search_imdb());
  S.topFail = 0;
  ask("zz", 2);
  S.catDone[0] = 1;
  S.catFail[0] = 1;
  says(""); /* (one is still out) */
  S.catDone[1] = 1;
  says("Some of your addons did not answer");
  S.catFail[1] = 1;
  says("Your addons did not answer");
  S.topFail = 1;
  says("Search is unavailable right now. Try again in a moment");
  linkDown = 1;
  says("No internet connection");
  linkDown = 0;
  S.catFail[0] = S.catFail[1] = 0;
  S.topFail = 0;
  says(""); /* (all answered: there is no such title) */
  linkDown = 1;
  says(""); /* (they did answer) */
  S.catFail[0] = 1;
  says("Some of your addons did not answer"); /* (its server is gone, not the network) */
  S.catFail[1] = 1;
  says("Your addons did not answer"); /* (IMDb did) */
  S.catFail[1] = 0;
  linkDown = 0;
  put(&S.cat[1], "z1", "ZZ Top");
  says("");
}
/* the drawn keyboard: every key has its place and its letter, in the Latin letters and in an alphabet of its own */
static int alphabet;
const char *osk_alphabet(int r, int up) {
  static const char *const LO[] = { "йцукенгшщз", "хъфывапрол", "джэячсмить", "бюё.,-_@" }, *const UP[] = {
    "ЙЦУКЕНГШЩЗ", "ХЪФЫВАПРОЛ", "ДЖЭЯЧСМИТЬ", "БЮЁ.,-_@"
  };
  return !alphabet ? NULL : up ? UP[r] : LO[r];
}
static void keyboard(void) {
  char t[8];
  for (int i = 0; i < 3; i++) {
    alphabet = i > 0;
    latinKeys = i > 1;
    assert(keys_of() == (i == 1 ? 38 : SEARCH_NK) && row_len(SEARCH_KROWS) == (i ? 4 : 3));
    for (int k = 0; k < keys_of() + row_len(SEARCH_KROWS); k++) {
      int r, c;
      float x, y, w;
      key_rc(k, &r, &c);
      assert(r <= SEARCH_KROWS && c < row_len(r) && key_at(r, c) == k);
      key_pos(k, &x, &y, &w);
      assert(x >= 0 && x + w <= 552 && y == r * SEARCH_KROWH);
      if (k < keys_of()) {
        key_text(k, 0, t, sizeof t);
        assert(t[0]);
      }
    }
    assert(key_at(3, 30) == keys_of() - 1); /* (a key that the other letters do not have) */
  }
  key_text(10, 1, t, sizeof t);
  assert(!strcmp(t, "Q"));
  latinKeys = 0;
  key_text(10, 1, t, sizeof t);
  assert(!strcmp(t, "Х"));
  key_text(37, 0, t, sizeof t);
  assert(!strcmp(t, "@"));
  alphabet = 0;
}
int main(void) {
  keyboard();
  sources();
  language();
  results();
  late_answers();
  all_shown();
  failures();
  puts("search sources, suggestion language and results passed");
  return 0;
}
