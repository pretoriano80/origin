/* Drive the production Live TV row builder with one installed addon. */
#include "core/stremio.h"
#include "core/iptv_lists.h"
#include "core/addons.h"
#include "core/colrows.h"
#include "core/colstore.h"
#include "core/json.h"
#include "core/saved_collections.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *addons;
static int disabled, nuvio, homeCols;
static CatalogDef rows[64];
static char prio[4096]; /* Settings > Autoplay > Addon priority, as stored */
static char offKey[80]; /* an addon switched off by this key ("adOn_...") */
static const char *hideKey, *topKey; /* Settings > Home rows: the catalogues set Hidden and First */
static cJSON *homeRows, *catalogueRows, *nvHome; /* this profile's rows on Home and in the Catalogue, and the Nuvio
                                                    account's */
cJSON *store_node(const char *key) {
  return !strcmp(key, "addons")          ? addons
         : !strcmp(key, "homeRows")      ? homeRows
         : !strcmp(key, "catalogueRows") ? catalogueRows
         : !strcmp(key, "nvHomeCats")    ? nvHome
                                         : NULL;
}
int store_set_node(const char *key, cJSON *node) {
  cJSON **at = !strcmp(key, "catalogueRows") ? &catalogueRows : &homeRows;
  assert(at == &catalogueRows || !strcmp(key, "homeRows"));
  cJSON_Delete(*at);
  *at = node;
  return 1;
}
void store_set(const char *key, const char *value) {
  assert(!strcmp(key, "autoAddonOrder"));
  snprintf(prio, sizeof prio, "%s", value);
}
void store_remove(const char *key) {
  assert(!strcmp(key, "autoAddonOrder"));
  prio[0] = 0;
}
const char *store_get(const char *key, const char *fallback) {
  if (!strcmp(key, "autoAddonOrder"))
    return prio;
  if (!strcmp(key, "acctKind"))
    return nuvio ? "nuvio" : fallback;
  if (!strcmp(key, "liveAddon"))
    return "live";
  if (!strcmp(key, "homeCollections"))
    return homeCols ? "true" : fallback;
  if (!strcmp(key, "adOn_live") && disabled)
    return "false";
  if (offKey[0] && !strcmp(key, offKey))
    return "false";
  if (hideKey && !strcmp(key, hideKey))
    return "hide";
  if (topKey && !strcmp(key, topKey))
    return "top";
  return fallback;
}
unsigned store_serial(void) { /* (every look is after a change) */
  static unsigned n;
  return ++n;
}
int anime_addon_is_local(const cJSON *ad) {
  (void)ad;
  return 0;
}
cJSON *anime_addons_merge(cJSON *raw) {
  return raw;
}
const char *T(const char *en) {
  return en;
}
/* No playlists in this test: the rows come from the addon alone. */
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

/* Settings > Home rows. home_is: the files Home asks, in order */
static void home_is(const char *want) {
  static CatalogDef hd[16];
  char got[300] = "";
  int n = sb_home_defs_all(hd, 16);
  for (int i = 0; i < n; i++) {
    const char *f = strrchr(hd[i].url, '/') + 1;
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s%.*s", i ? " " : "", (int)strcspn(f, "."), f);
  }
  if (strcmp(got, want)) {
    fprintf(stderr, "Home shows \"%s\", want \"%s\"\n", got, want);
    assert(0);
  }
}
static void home_reset(void) {
  cJSON_Delete(homeRows);
  homeRows = NULL;
}
static void catalogue_is(const char *want) {
  static CatalogDef d[8];
  char got[200] = "";
  int n = sb_all_defs(d, 8);
  for (int i = 0; i < n; i++) {
    const char *f = strrchr(d[i].url, '/') + 1;
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s%.*s", i ? " " : "", (int)strcspn(f, "."), f);
  }
  if (strcmp(got, want)) {
    fprintf(stderr, "the Catalogue shows \"%s\", want \"%s\"\n", got, want);
    assert(0);
  }
}
static void home_rows(void) {
  static HomeRow hr[8], ho[8];
  static CatalogDef hd[8];
  assert(sb_home_rows(ROWS_HOME, hr, 2) == 2);
  int n = sb_home_rows(ROWS_HOME, hr, 8);
  assert(n == 4 && sb_home_from() == HOME_FROM_ONLY_HERE);
  for (int i = 0; i < n; i++)
    for (int j = 0; j < i; j++)
      assert(strcmp(hr[i].id, hr[j].id));
  home_is("countries films sport news");
  /* the older choices, one key a catalogue, still count */
  char hide[24], top[24];
  snprintf(hide, sizeof hide, "hrow_%s", hr[1].id);
  snprintf(top, sizeof top, "hrow_%s", hr[3].id);
  hideKey = hide;
  topKey = top;
  home_is("news countries sport");
  assert(sb_all_defs(hd, 8) == 4 && strstr(hd[1].url, "/films.json")); /* (the Catalogue keeps it) */
  assert(sb_home_rows(ROWS_HOME, hr, 8) == 4 && hr[1].hidden && !hr[3].hidden);
  /* the first change keeps them, and they are not read any more */
  sb_home_hide(ROWS_HOME, &hr[0], 1, 1);
  home_is("news sport");
  hideKey = topKey = NULL;
  home_is("news sport");
  /* one shown again goes last of an order; the order is the viewer's */
  sb_home_hide(ROWS_HOME, &hr[1], 1, 0);
  home_is("news sport films");
  assert(sb_home_order(ROWS_HOME, ho, 8) == 3);
  HomeRow t = ho[0];
  ho[0] = ho[2];
  ho[2] = t;
  sb_home_order_set(ROWS_HOME, ho, 3);
  home_is("films sport news");
  sb_home_order_set(ROWS_HOME, NULL, 0);
  home_is("films sport news"); /* (the addon's order) */
  sb_home_hide(ROWS_HOME, hr, 4, 1);
  home_is(""); /* all hidden: not Cinemeta's rows in their place */
  sb_home_hide(ROWS_HOME, hr, 4, 0);
  home_is("countries films sport news");
  home_reset();
  /* with no order chosen, hiding one does not fix the places of the rest */
  sb_home_hide(ROWS_HOME, &hr[1], 1, 1);
  assert(!cJSON_GetObjectItem(homeRows, "order"));
  home_reset();
}
/* the collections among those rows: one list of the viewer's, two imported (the second pinned to the top) */
static cJSON *lists;
static ColFolder tile;
static Collection imported[2] = { { .id = "a", .title = "Studios", .folders = &tile, .nfolders = 1 },
                                  { .id = "b", .title = "Moods", .folders = &tile, .nfolders = 1, .pinTop = 1 } };
static ColSet set = { imported, 0 };
const ColSet *colstore(void) {
  return &set;
}
const cJSON *saved_collections(void) {
  return lists;
}
const char *saved_collection_name(const cJSON *collection) {
  return js_str(collection, "name", "");
}
static void order_is(int at, const char *want) {
  static HomeRow o[16], cat[8];
  static const char *const files[] = { "coun", "film", "spor", "news" }; /* (the addon's catalogues, in its order) */
  char got[300] = "";
  int n = colrows_order(at, o, 16);
  assert(sb_home_rows(at, cat, 8) == 4);
  for (int i = 0; i < n; i++) {
    const char *nm = o[i].title;
    for (int k = 0; k < 4; k++)
      if (!strcmp(o[i].id, cat[k].id))
        nm = files[k];
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s%.4s", i ? " " : "", nm);
  }
  if (strcmp(got, want)) {
    fprintf(stderr, "the rows are \"%s\", want \"%s\"\n", got, want);
    assert(0);
  }
}
static void collection_rows(void) {
  static ColRow c[8];
  static HomeRow o[16], h;
  int n;
  lists = cJSON_Parse("[{\"name\":\"Mine\",\"items\":[{\"id\":\"tt1\"}]},{\"name\":\"Empty\",\"items\":[]}]");
  set.n = 2;
  assert(colrows(ROWS_HOME, c, 8) == 0); /* (Home's switch is off) */
  homeCols = 1;
  assert(colrows(ROWS_HOME, c, 8) == 3 && c[0].saved && c[1].col == &imported[1] && c[2].col == &imported[0]);
  order_is(ROWS_HOME, "Mine Mood Stud coun film spor news"); /* at the head until they are given a place */
  /* any order, the catalogues among them; both pages keep their own */
  n = colrows_order(ROWS_HOME, o, 16);
  HomeRow t = o[0];
  o[0] = o[3];
  o[3] = t;
  sb_home_order_set(ROWS_HOME, o, n);
  order_is(ROWS_HOME, "coun Mood Stud Mine film spor news");
  order_is(ROWS_CATALOGUE, "Mine Mood Stud coun film spor news");
  home_is("countries films sport news");
  /* one hidden leaves its place, and one brought in later heads the page */
  n = colrows(ROWS_HOME, c, 8);
  colrow_home(&c[0], &h);
  sb_home_hide(ROWS_HOME, &h, 1, 1);
  order_is(ROWS_HOME, "coun Stud Mine film spor news");
  assert(colrows(ROWS_HOME, c, 8) == 3 && c[0].hidden && colrows(ROWS_CATALOGUE, c, 8) == 3 && !c[0].hidden);
  sb_home_hide(ROWS_HOME, &h, 1, 0);
  order_is(ROWS_HOME, "coun Mood Stud Mine film spor news");
  imported[0].id[0] = 'c';
  order_is(ROWS_HOME, "Stud coun Mood Mine film spor news");
  imported[0].id[0] = 'a';
  /* only the collections; with none left, every addon again */
  sb_home_addon_set(ROWS_HOME, HOME_NO_ADDON);
  order_is(ROWS_HOME, "Mood Stud Mine");
  home_is("");
  colrows_check(ROWS_HOME);
  home_is("");
  homeCols = 0;
  colrows_check(ROWS_HOME);
  home_is("countries films sport news");
  cJSON_Delete(lists);
  lists = NULL;
  set.n = 0;
  home_reset();
}
/* the Catalogue tab's rows, chosen on their own: Home's choices do not touch them, nor theirs Home's */
static void catalogue_rows(void) {
  static HomeRow r[8], o[8];
  catalogue_is("countries films sport news");
  assert(sb_home_rows(ROWS_CATALOGUE, r, 8) == 4);
  sb_home_hide(ROWS_CATALOGUE, &r[1], 1, 1);
  catalogue_is("countries sport news");
  home_is("countries films sport news");
  assert(!homeRows);
  sb_home_hide(ROWS_HOME, &r[0], 1, 1);
  home_is("films sport news");
  catalogue_is("countries sport news");
  assert(sb_home_order(ROWS_CATALOGUE, o, 8) == 3);
  HomeRow t = o[0];
  o[0] = o[2];
  o[2] = t;
  sb_home_order_set(ROWS_CATALOGUE, o, 3);
  catalogue_is("news sport countries");
  home_is("films sport news");
  sb_home_order_set(ROWS_CATALOGUE, NULL, 0);
  sb_home_hide(ROWS_CATALOGUE, r, 4, 1);
  catalogue_is("");
  sb_home_hide(ROWS_CATALOGUE, r, 4, 0);
  catalogue_is("countries films sport news");
  /* the older keys and a Nuvio account's rows are Home's only */
  home_reset();
  cJSON_Delete(catalogueRows);
  catalogueRows = NULL;
  char hide[24];
  snprintf(hide, sizeof hide, "hrow_%s", r[1].id);
  hideKey = hide;
  home_is("countries sport news");
  catalogue_is("countries films sport news");
  hideKey = NULL;
  nuvio = 1;
  nvHome = cJSON_Parse("[]");
  assert(sb_home_rows(ROWS_CATALOGUE, r, 8) == 4);
  sb_home_hide(ROWS_CATALOGUE, &r[0], 1, 1);
  catalogue_is("films sport news");
  nuvio = 0;
  cJSON_Delete(nvHome);
  nvHome = NULL;
  cJSON_Delete(catalogueRows);
  catalogueRows = NULL;
}
/* the catalogues of every addon, or of one; and a Nuvio account's settings, which rule until this device's are chosen
 */
static void home_addons(void) {
  static HomeRow hr[8];
  cJSON *was = addons;
  addons = cJSON_Parse("[{\"transportUrl\":\"https://a.test/manifest.json\",\"manifest\":{\"id\":\"a\",\"name\":\"A\","
                       "\"catalogs\":[{\"id\":\"a1\",\"type\":\"movie\"},{\"id\":\"a2\",\"type\":\"movie\"}]}},"
                       "{\"transportUrl\":\"https://w.test/manifest.json\",\"manifest\":{\"id\":"
                       "\"io.github.better-stremio.whattowatchnext\",\"name\":\"W\","
                       "\"catalogs\":[{\"id\":\"w1\",\"type\":\"movie\"}]}},"
                       "{\"transportUrl\":\"https://b.test/manifest.json\",\"manifest\":{\"id\":\"b\",\"name\":\"B\","
                       "\"catalogs\":[{\"id\":\"b1\",\"type\":\"movie\"}]}}]");
  assert(addons && sb_home_rows(ROWS_HOME, hr, 8) == 4 &&
         !strcmp(hr[2].addonId, "io.github.better-stremio.whattowatchnext"));
  static CatalogDef pin[4];
  home_is("a1 a2 b1");
  assert(sb_pinned_defs(pin, 4) == 1);
  sb_home_hide(ROWS_HOME, &hr[2], 1, 1);
  assert(sb_pinned_defs(pin, 4) == 0);
  sb_home_hide(ROWS_HOME, &hr[2], 1, 0);
  sb_home_addon_set(ROWS_HOME, "b");
  home_is("b1");
  assert(sb_pinned_defs(pin, 4) == 0 && !strcmp(sb_home_addon(ROWS_HOME), "b"));
  /* ordered while some are left out: those keep their places */
  static HomeRow ho[8];
  sb_home_addon_set(ROWS_HOME, "");
  assert(sb_home_order(ROWS_HOME, ho, 8) == 3);
  HomeRow t = ho[0];
  ho[0] = ho[2];
  ho[2] = t;
  sb_home_order_set(ROWS_HOME, ho, 3);
  home_is("b1 a2 a1");
  sb_home_addon_set(ROWS_HOME, "a");
  assert(sb_home_order(ROWS_HOME, ho, 8) == 2);
  t = ho[0];
  ho[0] = ho[1];
  ho[1] = t;
  sb_home_order_set(ROWS_HOME, ho, 2);
  home_is("a1 a2");
  sb_home_addon_set(ROWS_HOME, "");
  home_is("b1 a1 a2");
  sb_home_order_set(ROWS_HOME, NULL, 0);
  sb_home_addon_set(ROWS_HOME, "gone"); /* an addon that is not there: every one's, never an empty Home */
  home_is("a1 a2 b1");
  assert(!*sb_home_addon(ROWS_HOME) && sb_pinned_defs(pin, 4) == 1);
  sb_home_addon_set(ROWS_HOME, "");
  home_reset();
  nuvio = 1;
  nvHome = cJSON_Parse(
      "[{\"addon_id\":\"b\",\"type\":\"movie\",\"catalog_id\":\"b1\",\"order\":0,\"custom_title\":\"Mine\"},"
      "{\"addon_id\":\"a\",\"type\":\"movie\",\"catalog_id\":\"a2\",\"order\":1},"
      "{\"addon_id\":\"a\",\"type\":\"movie\",\"catalog_id\":\"a1\",\"order\":2,\"enabled\":false}]");
  home_is("b1 a2");
  assert(sb_home_from() == HOME_FROM_ACCOUNT && sb_home_rows(ROWS_HOME, hr, 8) == 0);
  sb_home_from_set(HOME_FROM_HERE); /* starts as the account's, its titles kept */
  home_is("b1 a2");
  assert(sb_home_from() == HOME_FROM_HERE && sb_home_rows(ROWS_HOME, hr, 8) == 4 && hr[0].hidden &&
         !strcmp(hr[3].title, "Mine"));
  sb_home_hide(ROWS_HOME, &hr[0], 1, 0);
  home_is("b1 a2 a1");
  sb_home_from_set(HOME_FROM_ACCOUNT);
  home_is("b1 a2");
  sb_home_from_set(HOME_FROM_HERE); /* (this device's choices were kept) */
  home_is("b1 a2 a1");
  nuvio = 0;
  cJSON_Delete(nvHome);
  nvHome = NULL;
  home_reset();
  cJSON_Delete(addons);
  addons = was;
}

/* Settings > Autoplay > Addon priority: A is installed twice (a1, a2: an entry each), B names its streams in the object
   form, one addon has no id (its address holds a key), one gives no streams */
static cJSON *stream_addon(const char *url, const char *id, const char *name, const char *res) {
  char b[400];
  snprintf(b, sizeof b, "{\"transportUrl\":\"https://%s/manifest.json\",\"manifest\":{\"id\":\"%s\",\"name\":\"%s\","
                        "\"types\":[\"anime\"],\"resources\":[%s]}}", url, id, name, res);
  return cJSON_Parse(b);
}
static void prio_is(const char *names, const char *hosts) {
  static StreamAddon l[ADDONS_MAX];
  unsigned long long k[ADDONS_MAX];
  char got[200] = "", inst[200] = "";
  int n = sb_addon_prio(l, ADDONS_MAX), nk = sb_addon_prio_keys(k, ADDONS_MAX);
  for (int i = 0; i < n; i++)
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s", l[i].name);
  for (int i = 0; i < nk; i++) {
    const cJSON *ad;
    cJSON_ArrayForEach(ad, addons)
      if (sb_addon_instance_key(ad) == k[i])
        snprintf(inst + strlen(inst), sizeof inst - strlen(inst), "%.2s ",
                 cJSON_GetObjectItem(ad, "transportUrl")->valuestring + 8);
  }
  if (strcmp(got, names) || strcmp(inst, hosts))
    printf("addons %s (want %s), installations %s(want %s)\n", got, names, inst, hosts);
  assert(!strcmp(got, names) && !strcmp(inst, hosts));
}
static void addon_priority(void) {
  static StreamAddon l[ADDONS_MAX], w[4];
  cJSON *kept = addons;
  addons = cJSON_CreateArray();
  cJSON_AddItemToArray(addons, stream_addon("a1.test", "a", "A", "\"stream\""));
  cJSON_AddItemToArray(addons, stream_addon("m1.test", "m", "M", "\"meta\""));
  cJSON_AddItemToArray(addons, stream_addon("b1.test", "live", "B", "{\"name\":\"stream\",\"types\":[\"tv\"]}"));
  cJSON_AddItemToArray(addons, stream_addon("a2.test", "a", "A2", "\"catalog\",\"stream\""));
  cJSON_AddItemToArray(addons, stream_addon("c1.test/key=secret", "", "C", "\"stream\""));
  prio_is("ABA2C", "a1 b1 a2 c1 "); /* nothing saved: the account's order */
  assert(sb_addon_prio(l, ADDONS_MAX) == 4);
  w[0] = l[2], w[1] = l[1], w[2] = l[0]; /* the second A first, the other after B */
  sb_addon_prio_set(w, 3);
  prio_is("A2BAC", "a2 b1 a1 c1 ");
  /* an order from before there were two: the id's hash ("a", then "live") stands for both of them */
  const cJSON *only = addons->child;
  cJSON *both = addons;
  addons = cJSON_CreateArray();
  cJSON_AddItemToArray(addons, cJSON_Duplicate(only, 1));
  cJSON_AddItemToArray(addons, stream_addon("b1.test", "live", "B", "\"stream\""));
  sb_addon_prio(l, ADDONS_MAX);
  cJSON_Delete(addons);
  addons = both;
  w[0] = l[0], w[1] = l[1]; /* (B, A: as the order above left them) */
  sb_addon_prio_set(w, 2);
  prio_is("BAA2C", "b1 a1 a2 c1 "); /* both of A move, C (not named) follows */
  sb_addon_prio(l, ADDONS_MAX);
  w[0] = l[3], w[1] = l[0], w[2] = l[1], w[3] = l[2];
  sb_addon_prio_set(w, 4);
  prio_is("CBAA2", "c1 b1 a1 a2 ");
  assert(!strstr(prio, "secret") && strlen(prio) <= 4 * 17); /* no address is stored */
  disabled = 1; /* B switched off here: gone from both, back in its place after */
  prio_is("CAA2", "c1 a1 a2 ");
  disabled = 0;
  prio_is("CBAA2", "c1 b1 a1 a2 ");
  cJSON_AddItemToArray(addons, stream_addon("d1.test", "d", "D", "\"stream\"")); /* a new one joins at the end */
  prio_is("CBAA2D", "c1 b1 a1 a2 d1 ");
  char again[4096];
  snprintf(again, sizeof again, "%.*s,1234,%s,zz", (int)strcspn(prio, ","), prio, prio);
  store_set("autoAddonOrder", again); /* one named twice, one not installed, rubbish at the end */
  prio_is("CBAA2D", "c1 b1 a1 a2 d1 ");
  unsigned long long all[ADDONS_MAX], two[2];
  assert(sb_addon_prio(l, 2) == 2 && sb_addon_prio_keys(all, ADDONS_MAX) == 5 && sb_addon_prio_keys(two, 2) == 2);
  assert(two[0] == all[0] && two[1] == all[1]);
  sb_addon_prio_set(NULL, 0);
  prio_is("ABA2CD", "a1 b1 a2 c1 d1 ");
  cJSON_Delete(addons);
  addons = kept;
}

/* one addon installed twice: a switch each. The key of the addon alone, from before there were two, counts for both */
static void two_installations(void) {
  cJSON *kept = addons;
  char k1[80], k2[80], name[96];
  addons = cJSON_CreateArray();
  cJSON_AddItemToArray(addons, stream_addon("a1.test/key=secret", "a", "A", "\"stream\""));
  const cJSON *a1 = addons->child;
  sb_addon_switch(a1, k1, sizeof k1);
  assert(!strcmp(k1, "adOn_a")); /* alone: as it always was */
  cJSON_AddItemToArray(addons, stream_addon("a2.test", "a", "A", "\"stream\""));
  const cJSON *a2 = a1->next;
  sb_addon_switch(a1, k1, sizeof k1);
  sb_addon_switch(a2, k2, sizeof k2);
  assert(strcmp(k1, k2) && !strncmp(k1, "adOn_a#", 7) && strlen(k1) == 15 && !strncmp(k2, "adOn_a#", 7));
  sb_addon_label(a1, name, sizeof name);
  assert(!strcmp(name, "A"));
  sb_addon_label(a2, name, sizeof name);
  assert(!strcmp(name, "A (2)"));
  assert(sb_addon_on(a1) && sb_addon_on(a2));
  snprintf(offKey, sizeof offKey, "%s", k1);
  assert(!sb_addon_on(a1) && sb_addon_on(a2));
  snprintf(offKey, sizeof offKey, "adOn_a");
  assert(!sb_addon_on(a1) && !sb_addon_on(a2));
  /* a choice stored as a value: its own key is this one only, the addon's is either */
  char own[80];
  sb_addon_own_key(a1, own, sizeof own);
  assert(sb_addon_is(a1, own) && !sb_addon_is(a2, own) && sb_addon_is(a1, "a") && sb_addon_is(a2, "a"));
  /* the other one goes: the one left keeps its own switch */
  snprintf(offKey, sizeof offKey, "%s", k1);
  cJSON_Delete(cJSON_DetachItemFromArray(addons, 1));
  char left[80];
  sb_addon_switch(a1, left, sizeof left);
  assert(!sb_addon_on(a1) && !strcmp(left, k1));
  offKey[0] = 0;
  sb_addon_switch(a1, left, sizeof left);
  assert(sb_addon_on(a1) && !strcmp(left, "adOn_a"));
  cJSON_Delete(addons);
  addons = kept;
}

/* the Shows and Movies tabs: not for addons that have other things only */
static int films_with(const char *json) {
  cJSON *was = addons;
  addons = cJSON_Parse(json);
  assert(addons);
  int wanted = sb_films_wanted();
  cJSON_Delete(addons);
  addons = was;
  return wanted;
}
#define AD(id, rest) \
  "{\"transportUrl\":\"https://" id ".test/manifest.json\",\"manifest\":{\"id\":\"" id "\"," rest "}}"
#define SPORT AD("sport", "\"types\":[\"tv\",\"events\"],\"resources\":[\"catalog\",\"meta\",\"stream\"]")
#define SUBS AD("subs", "\"types\":[\"movie\",\"series\"],\"resources\":[\"subtitles\"]")
#define TORRENTS \
  AD("tor", "\"types\":[\"movie\",\"series\"],\"resources\":[{\"name\":\"stream\",\"types\":[\"movie\"]}]")
static void films_wanted(void) {
  assert(films_with("[]") && films_with("[" SUBS "]"));
  assert(!films_with("[" SPORT "]") && !films_with("[" SPORT "," SUBS "]"));
  assert(films_with("[" SPORT "," TORRENTS "]") && films_with("[" TORRENTS "]"));
  assert(!films_with("[" AD("req", "\"catalogs\":[{\"id\":\"m\",\"type\":\"tv\",\"extra\":[{\"name\":\"genre\","
                                   "\"isRequired\":true}]}]") "]"));
  /* an addon switched off does not count */
  static const char both[] = "[" SPORT "," AD("live", "\"catalogs\":[{\"id\":\"f\",\"type\":\"movie\"}]") "]";
  assert(films_with(both));
  disabled = 1;
  assert(!films_with(both));
  disabled = 0;
}
int main(void) {
  films_wanted();
  addon_priority();
  two_installations();
  addons = cJSON_Parse("[{\"transportUrl\":\"https://example.test/manifest.json\",\"manifest\":{\"id\":\"live\","
                       "\"catalogs\":[{\"id\":\"countries\",\"type\":\"tv\",\"extra\":[{\"name\":\"genre\",\"options\":[]}]},"
                       "{\"id\":\"films\",\"type\":\"movie\"},{\"id\":\"sport\",\"type\":\"tv\"},"
                       "{\"id\":\"news\",\"type\":\"tv\"}]}}]");
  assert(addons);
  cJSON *manifest = cJSON_GetObjectItem(addons->child, "manifest");
  cJSON *first = cJSON_GetObjectItem(manifest, "catalogs")->child;
  cJSON *genre = cJSON_GetObjectItem(first, "extra")->child;
  cJSON *options = cJSON_GetObjectItem(genre, "options");
  for (int i = 0; i < 100; ++i) {
    char name[16];
    snprintf(name, sizeof name, "Country%d", i);
    cJSON_AddItemToArray(options, cJSON_CreateString(name));
  }
  home_rows();
  collection_rows();
  catalogue_rows();
  home_addons();
  assert(sb_live_defs(NULL, 0) == 1);
  assert(sb_live_defs(rows, 0) == 0);
  assert(sb_live_defs(rows, 3) == 3);
  assert(!rows[0].extra[0] && strstr(rows[1].url, "/sport.json") && strstr(rows[2].url, "/news.json"));
  assert(sb_live_defs(rows, 64) == 63); /* All, 60 categories, Sport and News */
  assert(strstr(rows[60].url, "genre=Country59") && strstr(rows[62].url, "/news.json"));
  cJSON_AddBoolToObject(genre, "isRequired", 1);
  assert(sb_live_defs(rows, 3) == 3);
  assert(strstr(rows[0].url, "genre=Country0") && strstr(rows[2].url, "/news.json"));
  /* Two long catalogues share the remaining rows after reserving News. */
  cJSON_AddItemToObject(first->next->next, "extra", cJSON_Duplicate(cJSON_GetObjectItem(first, "extra"), 1));
  assert(sb_live_defs(rows, 64) == 64);
  assert(strstr(rows[30].url, "/countries/genre=Country30"));
  assert(strstr(rows[31].url, "/sport/genre=Country0"));
  assert(strstr(rows[62].url, "/sport/genre=Country31") && strstr(rows[63].url, "/news.json"));
  /* The board has 64 rows but its catalogue buffer holds only 60 definitions. */
  static CatalogDef defs[60];
  assert(sb_live_defs(defs, 60) == 60);
  assert(strstr(defs[59].url, "/news.json"));
  cJSON_AddItemToArray(addons, cJSON_Parse("{\"transportUrl\":\"https://other.test/manifest.json\",\"manifest\":{"
                                          "\"id\":\"other\",\"catalogs\":[{\"id\":\"local\",\"type\":\"tv\"}]}}"));
  assert(sb_live_defs(defs, 60) == 60);
  disabled = 1;
  assert(sb_live_defs(defs, 60) == 1 && strstr(defs[0].url, "/local.json"));
  disabled = 0;
  assert(sb_live_defs(defs, 60) == 60 && strstr(defs[59].url, "/news.json"));
  /* Settings > Hero source: every catalogue is listed once, its id finds it again, and a gone one finds none. */
  static CatPick picks[SB_PICK_MAX];
  int np = sb_catalog_picks(picks, SB_PICK_MAX);
  assert(np == 5 && sb_catalog_picks(picks, 2) == 2);
  np = sb_catalog_picks(picks, SB_PICK_MAX);
  for (int i = 0; i < np; i++) {
    CatalogDef d;
    char id[16];
    assert(picks[i].title[0] && picks[i].addon[0]);
    assert(sb_catalog_pick_def(picks[i].id, &d));
    sb_catalog_id(&d, id, sizeof id);
    assert(!strcmp(id, picks[i].id));
    for (int j = 0; j < i; j++)
      assert(strcmp(picks[j].id, picks[i].id));
  }
  CatalogDef gone;
  assert(!sb_catalog_pick_def("", &gone) && !sb_catalog_pick_def("c00000000", &gone));
  disabled = 1;
  assert(sb_catalog_picks(picks, SB_PICK_MAX) == 1); /* (the addon switched off: only the other one is left) */
  disabled = 0;
  /* Stremio's "channel" type is Live TV's too (#486): a live channel addon that has no "tv" catalogue */
  cJSON_AddItemToArray(
      addons, cJSON_Parse("{\"transportUrl\":\"https://chan.test/manifest.json\",\"manifest\":{\"id\":\"chan\","
                          "\"types\":[\"channel\"],\"catalogs\":[{\"id\":\"canais\",\"type\":\"channel\",\"extra\":["
                          "{\"name\":\"genre\",\"options\":[\"Esportes\"]},{\"name\":\"search\"}]},"
                          "{\"id\":\"films\",\"type\":\"movie\",\"extra\":[{\"name\":\"search\"}]}]}}"));
  const cJSON *live[4];
  assert(sb_live_addons(live, 4) == 3 && live[2] == cJSON_GetArrayItem(addons, 2));
  CatalogDef found[8];
  assert(sb_search_defs_type("x", found, 8, 1) == 1 && !strcmp(found[0].type, "channel") &&
         strstr(found[0].url, "/catalog/channel/canais/search=x"));
  assert(sb_search_defs_type("x", found, 8, 0) == 2);
  assert(sb_type_channel("tv") && sb_type_channel("channel") && !sb_type_channel("movie") && !sb_type_channel(NULL));
  /* what plays live: a "tv" channel, a "channel" played as itself; not a video of a YouTube-like channel */
  assert(sb_live_play("tv", "a", "a:1") && sb_live_play("channel", "grtv:ch:x", "grtv:ch:x"));
  assert(sb_live_play("radio", "r:1", "r:1") && !sb_live_play("events", "e:1", "e:1"));
  assert(sb_live_play("channel", "grtv:ch:x", "") && sb_live_play("channel", "grtv:ch:x", NULL));
  assert(!sb_live_play("channel", "yt_id:UC1", "yt_id:UC1:v1") && !sb_live_play("movie", "tt1", "tt1"));
  cJSON_Delete(addons);
  puts("Live TV catalogue budget, channel types and addon priority passed");
  return 0;
}
