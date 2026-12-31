/* Similar: a grid of titles of the same genre. Also a person's films and series (OK on a face on a title page),
   the most notable first, from Wikidata (cast, director, writer, with their IMDb ids; ranked by how many wikis
   cover each). */
#include "screens/similar.h"
#include "screens/faces.h"
#include "screens/detail.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/json.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include "ui/img.h"
#include "screens/sheet.h"
#include <stdio.h>
#include <string.h>
#include "core/hit.h"
#include "core/net.h"
#include "core/tmdb.h"
#include "core/recs_core.h"
#include "core/recs.h"
#include "core/upnext.h"
#include "core/applink.h"
#include "core/videos.h"
#include "core/store.h"
#include <stdlib.h>
#include <time.h>

#define COLS 6
#define ROWH (CARD_H + 26.0f)
static struct {
  DetailParams p;
  ItemList items;
  int idx;
  char title[300];
  int loading, empty, person;
  int failed; /* no list came, or no answer for a person's page; said, with Try again */
  int naming; /* the person's IMDb id is still being looked up (faces.c) */
  char personLang[16];
  double loadT0;
  struct {
    float x, y;
    int shown;
    Timer1 pop;
  } ring;
  Tween gridY;
  Timer1 fade;
  Nudge nudge;
  unsigned gen;
} G;
/* the pages of this kind that Back can come to, the last one on show: whose each is and the title in focus. A person's
   page leads to a title, and that to another person's (as many as app.c keeps) */
#define VISITS 8
static struct {
  DetailParams p;
  char focus[sizeof G.p.it.id];
} visit[VISITS];
static int nvisit;
static char want[sizeof G.p.it.id]; /* back on a page: the title to put the focus on, once the list has it */
static int inlineRow;
static int sim_active(void) {
  return SCR == (inlineRow ? SCR_DETAIL : SCR_SIM);
}
#define MAXPT 1000 /* as See All's */
typedef struct {
  char id[16], type[8], name[128];
} PT;
typedef struct {
  char who[16], lang[16];
  int n;
  PT *t;
} PersonMem;
static PersonMem pmem[8];
static int pmemN;
static void person_lost(void) {
  G.loading = 0;
  G.failed = 1;
}
static void person_show(const PersonMem *m) {
  itemlist_clear(&G.items);
  G.items.items = calloc((size_t)m->n + 1, sizeof(Item));
  G.items.n = 0;
  if (!G.items.items) {
    person_lost();
    return;
  }
  for (int i = 0; i < m->n; i++) {
    Item *it = &G.items.items[G.items.n++];
    snprintf(it->id, sizeof it->id, "%s", m->t[i].id);
    snprintf(it->type, sizeof it->type, "%s", m->t[i].type);
    snprintf(it->name, sizeof it->name, "%s", m->t[i].name);
    snprintf(it->poster, sizeof it->poster, "https://images.metahub.space/poster/small/%s/img", m->t[i].id);
  }
  G.loading = 0;
  G.empty = G.items.n == 0;
  timer_start(&G.fade, 0.3f);
  G.idx = 0;
  G.ring.shown = 0;
}
static void on_person(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != G.gen || !sim_active())
    return;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *b = js_arr(js_obj(j, "results"), "bindings");
  if (!b) {
    net_json_free(j);
    person_lost();
    return;
  }
  int most = cJSON_GetArraySize(b);
  if (most > MAXPT)
    most = MAXPT;
  PT *pt = calloc((size_t)most + 1, sizeof *pt);
  if (!pt) {
    net_json_free(j);
    person_lost();
    return;
  }
  PersonMem *m = &pmem[pmemN++ % 8];
  free(m->t);
  memset(m, 0, sizeof *m);
  m->t = pt;
  snprintf(m->who, sizeof m->who, "%s", G.p.it.id);
  snprintf(m->lang, sizeof m->lang, "%s", G.personLang);
  const cJSON *r;
  cJSON_ArrayForEach(r, b) {
    if (m->n >= most)
      break;
    const char *tt = js_str(js_obj(r, "imdb"), "value", ""), *nm = js_str(js_obj(r, "lab"), "value", "");
    if (!*tt || !*nm)
      continue;
    PT *t = &m->t[m->n++];
    snprintf(t->id, sizeof t->id, "%s", tt);
    snprintf(t->name, sizeof t->name, "%s", nm);
    snprintf(t->type, sizeof t->type, "%s", !strcmp(js_str(js_obj(r, "s"), "value", ""), "1") ? "series" : "movie");
  }
  net_json_free(j);
  person_show(m);
}
static void person_load(void);
/* opened before the title page knew who it is: the id is asked by name, and taken as soon as it is there */
static void person_naming(void) {
  char id[sizeof G.p.it.id];
  int k = faces_person(0, id, sizeof id);
  if (k == FACE_KNOWN) {
    snprintf(G.p.it.id, sizeof G.p.it.id, "%s", id);
    G.naming = G.failed = 0;
    G.loading = 1;
    person_load();
  } else if (k == FACE_NONE) {
    G.naming = G.failed = G.loading = 0;
    G.empty = 1;
  } else if (k == FACE_LOST)
    person_lost();
}
static void person_load(void) {
  if (!G.p.it.id[0]) {
    const char *who = G.p.it.name;
    G.naming = 1;
    faces_find(&who, 1, NULL, NULL);
    person_naming();
    return;
  }
  const char *lang = i18n_lang();
  if (strlen(lang) >= sizeof G.personLang || strspn(lang, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-") != strlen(lang))
    lang = "en";
  snprintf(G.personLang, sizeof G.personLang, "%s", lang);
  for (int i = 0; i < 8; i++)
    if (pmem[i].who[0] && !strcmp(pmem[i].who, G.p.it.id) && !strcmp(pmem[i].lang, lang)) {
      person_show(&pmem[i]);
      return;
    } /* kept in memory */
  const char *id = G.p.it.id;
  if (strncmp(id, "nm", 2)) {
    G.loading = 0;
    G.empty = 1;
    return;
  }
  for (const char *q = id + 2; *q; q++)
    if (*q < '0' || *q > '9') {
      G.loading = 0;
      G.empty = 1;
      return;
    }
  static const char *FILM = "wd:Q11424 wd:Q24869 wd:Q506240 wd:Q93204 wd:Q202866 wd:Q29168811 wd:Q17123180",
                    *SER = "wd:Q5398426 wd:Q1259759 wd:Q526877 wd:Q581714";
  char q[1600];
  snprintf(
      q, sizeof q,
      "SELECT ?imdb (SAMPLE(COALESCE(?local, ?base, ?en)) AS ?lab) (MIN(?yy) AS ?yr) (MAX(?ser) AS ?s) (MAX(?sl) AS ?pop) WHERE { ?p wdt:P345 \"%s\" . "
      "{ ?f wdt:P161 ?p } UNION { ?f wdt:P57 ?p } UNION { ?f wdt:P58 ?p } ?f wdt:P345 ?imdb . FILTER(STRSTARTS(?imdb, \"tt\")) "
      "{ ?f wdt:P31 ?t . VALUES ?t { %s } BIND(0 AS ?ser) } UNION { ?f wdt:P31 ?t . VALUES ?t { %s } BIND(1 AS ?ser) } "
      "?f wikibase:sitelinks ?sl . OPTIONAL { ?f wdt:P577 ?d . BIND(YEAR(?d) AS ?yy) } "
      "OPTIONAL { ?f rdfs:label ?local . FILTER(LCASE(LANG(?local)) = LCASE(\"%s\")) } "
      "OPTIONAL { ?f rdfs:label ?base . FILTER(LANG(?base) = \"%.2s\") } "
      "OPTIONAL { ?f rdfs:label ?en . FILTER(LANG(?en) = \"en\") } } GROUP BY ?imdb ORDER BY DESC(?pop) LIMIT %d",
      id, FILM, SER, lang, lang, MAXPT);
  char u[5200] = "https://query.wikidata.org/sparql?format=json&query=";
  size_t o = strlen(u);
  for (const char *s = q; *s && o + 4 < sizeof u; s++) {
    unsigned char c = *s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '!' || c == '~' || c == '*' || c == '\'' || c == '(' || c == ')')
      u[o++] = c;
    else
      o += snprintf(u + o, sizeof u - o, "%%%02X", c);
  }
  u[o] = 0;
  net_get(u, on_person, (void *)(uintptr_t)G.gen);
}
/* ---- a title's similar ones. With a TMDB key: the collection's other films first (in order), then TMDB's
   recommendations and similar titles blended as Home's "Because you watched" row ranks them (same language up, so a
   Hindi film is not followed by Hollywood's top list), each given its IMDb id a few at a time, cards appearing in
   rank order as their ids come. The list is kept on disk for 3 days. Without a key, too few, or TMDB failing: the
   Cinemeta top lists of the title's first three genres, the titles in more of them first. Always left out: the title,
   what was watched, what Home was told "Not interested". ---- */
#define SIM_MAX 30
#define SIM_CAND 48
#define SIM_FLY 4
static struct {
  unsigned gen;
  int on, done, waits;
  char kind;
  int tmdb, ncand, next, fly, shown;
  RecSeedX seed;
  RecCand *rb, *sb, *own, *coll, *cand;
  int nown, ncoll;
  char ids[SIM_CAND][16];
  unsigned char st[SIM_CAND]; /* 0 to ask, 1 asked, 2 answered */
  unsigned req[SIM_CAND], ask; /* the requests out: an id's, and the one before the ids (find, details, lists) */
  unsigned more[2];
  int cut; /* the 15 s ran out or an ask failed: the list is not kept (the next visit asks again) */
  cJSON *keep; /* what is kept on disk: every candidate with its id, in order, before what this profile has seen */
  double until;
} TM;
static int *simDis, nDis; /* "Not interested" on Home (TMDB keys), read on entering */
static char (*disTT)[16]; /* the same as IMDb ids, as far as Home's id file knows them (for cards with no TMDB key) */
static int nDisTT;
static struct {
  unsigned gen;
  int on, base, ng, answered, bad; /* a bit per genre list: it has come; it could not be had */
  char ge[3][128];
  ItemList l[3];
} FB;
typedef struct {
  int key;
  char tt[16];
} SimId;
static SimId simIds[256]; /* TMDB -> IMDb ids met this session */
static const char *simid_get(int key) {
  for (int i = 0; i < 256; i++)
    if (simIds[i].key == key && simIds[i].tt[0])
      return simIds[i].tt;
  return NULL;
}
static void simid_put(int key, const char *tt) {
  static int at;
  SimId *s = &simIds[at++ & 255];
  s->key = key;
  snprintf(s->tt, sizeof s->tt, "%s", tt);
}
static void tm_cancel(void) {
  for (int i = 0; i < TM.ncand; i++)
    if (TM.st[i] == 1 && TM.req[i]) {
      net_cancel(TM.req[i]);
      TM.req[i] = 0;
    }
  if (TM.ask)
    net_cancel(TM.ask);
  for (int i = 0; i < 2; i++)
    if (TM.more[i])
      net_cancel(TM.more[i]);
  TM.ask = TM.more[0] = TM.more[1] = 0;
  TM.fly = 0;
}
static void tm_free(void) {
  tm_cancel();
  cJSON_Delete(TM.keep);
  free(TM.rb);
  free(TM.sb);
  free(TM.own);
  free(TM.coll);
  free(TM.cand);
  memset(&TM, 0, sizeof TM);
}
static void fb_free(void) {
  for (int i = 0; i < 3; i++)
    itemlist_clear(&FB.l[i]);
  memset(&FB, 0, sizeof FB);
}
static int tt_ok(const char *s) {
  if (!s || strncmp(s, "tt", 2) || !s[2] || strlen(s) >= 16 || strspn(s + 2, "0123456789") != strlen(s + 2))
    return 0;
  return strspn(s + 2, "0") != strlen(s + 2); /* (tt0000000 is no title) */
}
static void sim_dis_load(void) {
  const cJSON *dm = store_node("recsDismissed"), *d;
  int cap = cJSON_GetArraySize(dm);
  free(simDis);
  simDis = cap ? malloc(sizeof *simDis * (size_t)cap) : NULL;
  nDis = 0;
  if (simDis)
    cJSON_ArrayForEach(d, dm)
      if (cJSON_IsNumber(d) && nDis < cap)
        simDis[nDis++] = d->valueint;
  free(disTT);
  nDisTT = 0;
  int tcap = 2 * cap + cJSON_GetArraySize(store_node("recsDismissedTT")) + 8;
  disTT = malloc(sizeof *disTT * (size_t)tcap);
  if (disTT)
    nDisTT = recs_dismissed_imdb(disTT, tcap);
}
static int sim_dismissed(int key) {
  for (int i = 0; key && i < nDis; i++)
    if (simDis[i] == key)
      return 1;
  return 0;
}
/* left out: the title, one already in the list, one put away as "Not interested" (key: its TMDB key, 0 = look it up
   among the ids met this session, or by its IMDb id in Home's id file), a film seen, a series begun (an episode watched or part played;
   being in My List is not) */
static int title_dismissed(const char *id, int key) { /* "Not interested" */
  if (!key)
    for (int i = 0; i < 256 && !key; i++)
      if (simIds[i].tt[0] && !strcmp(simIds[i].tt, id))
        key = simIds[i].key;
  if (sim_dismissed(key))
    return 1;
  for (int i = 0; i < nDisTT; i++)
    if (!strcmp(disTT[i], id))
      return 1;
  return 0;
}
static int sim_skip(const char *id, int upto, int key) {
  if (!id[0] || !strcmp(id, G.p.it.id))
    return 1;
  for (int i = 0; i < upto; i++)
    if (!strcmp(G.items.items[i].id, id))
      return 1;
  return title_dismissed(id, key) || lib_seen(lib_get(id));
}
static void sim_shown(void) { /* the first cards in: the grid fades up */
  if (G.loading) {
    G.loading = 0;
    timer_start(&G.fade, 0.3f);
    G.idx = 0;
    G.ring.shown = 0;
  }
  G.empty = G.items.n == 0;
}
static void sim_ready(void) {
  if (!G.items.items) {
    G.items.items = calloc(SIM_MAX + 1, sizeof(Item)); /* (+1: the scratch slot tm_publish writes past a full grid) */
    G.items.n = 0;
  }
}
/* -- the Cinemeta lists: each genre's latest answer replaces its own part (a cached one, then the fresh one) -- */
static void fb_merge(void) {
  sim_ready();
  if (!G.items.items)
    return;
  char was[64] = "";
  if (G.idx < G.items.n)
    snprintf(was, sizeof was, "%s", G.items.items[G.idx].id); /* the title under the focus stays under it */
  G.items.n = FB.base;
  int nl = FB.ng ? FB.ng : 1;
  for (int want = nl; want >= 1 && G.items.n < SIM_MAX; want--) /* in all the lists first, then in fewer */
    for (int s = 0; s < nl && G.items.n < SIM_MAX; s++)
      for (int i = 0; i < FB.l[s].n && G.items.n < SIM_MAX; i++) {
        const Item *it = &FB.l[s].items[i];
        int in = 0, first = 1;
        for (int t = 0; t < nl; t++)
          for (int j = 0; j < FB.l[t].n; j++)
            if (!strcmp(FB.l[t].items[j].id, it->id)) {
              in++;
              if (t < s)
                first = 0; /* counted with an earlier list */
              break;
            }
        if (in != want || !first || sim_skip(it->id, G.items.n, 0))
          continue;
        G.items.items[G.items.n++] = *it;
      }
  for (int i = 0; was[0] && i < G.items.n; i++)
    if (!strcmp(G.items.items[i].id, was)) {
      G.idx = i;
      break;
    }
  if (G.idx >= G.items.n)
    G.idx = G.items.n ? G.items.n - 1 : 0;
  if (G.items.n || FB.answered == (1 << nl) - 1)
    sim_shown(); /* ("Nothing found" only once every list has answered) */
  G.failed = G.empty && FB.bad;
}
static void on_fb(ItemList *l, int cached, void *ud) {
  uintptr_t u = (uintptr_t)ud;
  int s = (int)(u & 3);
  if ((unsigned)(u >> 2) != (FB.gen & 0x3fffffffu) || !FB.on || !sim_active()) {
    itemlist_free(l);
    return;
  }
  itemlist_clear(&FB.l[s]);
  if (l) {
    FB.l[s] = *l;
    free(l);
  } else { /* no memory for the answer: this list counts as answered and empty */
    memset(&FB.l[s], 0, sizeof FB.l[s]);
    FB.l[s].total = -1;
  }
  (void)cached;
  if (!FB.l[s].n && FB.l[s].total == -1)
    FB.bad |= 1 << s;
  else
    FB.bad &= ~(1 << s);
  FB.answered |= 1 << s; /* (a kept answer may be all that comes: it counts; a fresh one after it replaces it) */
  fb_merge();
}
static void fb_start(void) {
  if (FB.on)
    return;
  FB.on = 1;
  FB.gen = G.gen;
  sim_ready();
  FB.base = G.items.n;
  int nl = FB.ng ? FB.ng : 1;
  for (int s = 0; s < nl; s++) {
    char u[512];
    if (FB.ng)
      snprintf(u, sizeof u, CINEMETA "/catalog/%s/top/genre=%s.json", G.p.it.type, FB.ge[s]);
    else
      snprintf(u, sizeof u, CINEMETA "/catalog/%s/top.json", G.p.it.type);
    sb_catalog_url(u, G.p.it.type, 31, on_fb, (void *)(((uintptr_t)(G.gen & 0x3fffffffu) << 2) | (uintptr_t)s));
  }
}
/* -- TMDB -- */
/* kept for every profile alike: the whole ranked list, each profile's seen and dismissed ones left out on reading */
static void tm_keep(const Item *it, int key) {
  if (!TM.keep && !(TM.keep = cJSON_CreateArray()))
    return;
  cJSON *o = cJSON_CreateObject();
  if (!o)
    return;
  cJSON_AddStringToObject(o, "id", it->id);
  cJSON_AddNumberToObject(o, "k", key);
  cJSON_AddStringToObject(o, "type", it->type);
  cJSON_AddStringToObject(o, "name", it->name);
  cJSON_AddStringToObject(o, "poster", it->poster);
  cJSON_AddStringToObject(o, "background", it->background);
  cJSON_AddStringToObject(o, "metaLine", it->metaLine);
  cJSON_AddItemToArray(TM.keep, o);
}
static void tm_save(void) {
  if (cJSON_GetArraySize(TM.keep) < 6 || TM.cut)
    return; /* (cut short: a list missing some is not kept) */
  char *t = cJSON_PrintUnformatted(TM.keep);
  if (t) {
    char ck[96];
    snprintf(ck, sizeof ck, "similar:%s", G.p.it.id);
    cache_write(ck, (const unsigned char *)t, strlen(t));
  }
  free(t);
}
static int tm_load_saved(void) {
  char ck[96];
  snprintf(ck, sizeof ck, "similar:%s", G.p.it.id);
  size_t n;
  unsigned char *t = cache_read(ck, 3 * 24 * 3600, &n);
  if (!t)
    return 0;
  cJSON *a = cJSON_ParseWithLength((const char *)t, n);
  free(t);
  int valid = 0;
  const cJSON *r, *arr = cJSON_IsArray(a) ? a : NULL;
  cJSON_ArrayForEach(r, arr)
    valid += cJSON_IsObject(r) && tt_ok(js_str(r, "id", NULL)) && js_str(r, "name", "")[0];
  if (valid < 6) { /* (unreadable: asked again) */
    cJSON_Delete(a);
    return 0;
  }
  sim_ready();
  const cJSON *o;
  cJSON_ArrayForEach(o, a) {
    if (!G.items.items || G.items.n >= SIM_MAX)
      break;
    const char *id = js_str(o, "id", "");
    if (!cJSON_IsObject(o) || !tt_ok(id) || !js_str(o, "name", "")[0] ||
        sim_skip(id, G.items.n, (int)js_num(o, "k", 0)))
      continue;
    Item *it = &G.items.items[G.items.n++];
    memset(it, 0, sizeof *it);
    snprintf(it->id, sizeof it->id, "%s", id);
    snprintf(it->type, sizeof it->type, "%s", js_str(o, "type", "movie"));
    snprintf(it->name, sizeof it->name, "%s", js_str(o, "name", ""));
    snprintf(it->poster, sizeof it->poster, "%s", js_str(o, "poster", ""));
    snprintf(it->background, sizeof it->background, "%s", js_str(o, "background", ""));
    snprintf(it->metaLine, sizeof it->metaLine, "%s", js_str(o, "metaLine", ""));
  }
  cJSON_Delete(a);
  if (G.items.n)
    sim_shown(); /* (fewer than 6 left for this profile: the genre lists fill up after them, see on_meta) */
  return 1;
}
static int linksIn; /* how many of the list are the details' own links (links_first) */
static void tm_finish(void) {
  if (TM.done)
    return;
  TM.done = 1;
  TM.on = 0;
  tm_cancel();
  tm_save();
  if (G.items.n - linksIn < 6)
    fb_start(); /* too few: the genre lists after them */
  else
    sim_shown();
}
/* the cards whose ids have come, in rank order (one still waited for holds back those after it) */
static void tm_publish(void) {
  sim_ready();
  while (TM.shown < TM.ncand && TM.st[TM.shown] == 2 && G.items.items) {
    const RecCand *c = &TM.cand[TM.shown];
    const char *tt = TM.ids[TM.shown];
    TM.shown++;
    if (!tt[0] || !strcmp(tt, G.p.it.id) || !c->title[0])
      continue; /* (no id, itself, or no name to show) */
    int key = recs_key(c->tmdb, c->kind);
    Item *it = &G.items.items[G.items.n];
    memset(it, 0, sizeof *it);
    snprintf(it->id, sizeof it->id, "%s", tt);
    snprintf(it->type, sizeof it->type, "%s", c->kind == 't' ? "series" : "movie");
    snprintf(it->name, sizeof it->name, "%s", c->title);
    snprintf(it->poster, sizeof it->poster, "https://image.tmdb.org/t/p/w342%s", c->poster);
    if (c->backdrop[0])
      snprintf(it->background, sizeof it->background, "https://image.tmdb.org/t/p/w1280%s", c->backdrop);
    else
      snprintf(it->background, sizeof it->background, "%s", it->poster);
    snprintf(it->description, sizeof it->description, "%s", c->overview);
    if (strlen(c->date) >= 4)
      snprintf(it->metaLine, sizeof it->metaLine, "%.4s", c->date);
    tm_keep(it, key);
    if (G.items.n < SIM_MAX && !sim_skip(tt, G.items.n, key))
      G.items.n++; /* (past 30 the slot is only a scratch copy for the kept list) */
  }
  if (G.items.n)
    sim_shown();
  if (TM.shown >= TM.ncand)
    tm_finish();
}
static void tm_pump(void);
static void on_ext(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  uintptr_t u = (uintptr_t)ud;
  int i = (int)(u & 63);
  if ((unsigned)(u >> 6) != (TM.gen & 0x3ffffffu) || TM.done || !sim_active() || i >= TM.ncand)
    return;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *im = cJSON_GetObjectItemCaseSensitive(j, "imdb_id");
  int good = cJSON_IsNull(im) || (cJSON_IsString(im) && tt_ok(im->valuestring));
  if (j ? !good : st != 404)
    TM.cut = 1; /* a real answer: an IMDb id, null (none), or 404 (TMDB has no such title any more); else not kept */
  const char *tt = good && cJSON_IsString(im) ? im->valuestring : "";
  if (*tt) {
    snprintf(TM.ids[i], sizeof TM.ids[i], "%s", tt);
    simid_put(recs_key(TM.cand[i].tmdb, TM.cand[i].kind), tt);
  }
  net_json_free(j);
  TM.st[i] = 2;
  TM.req[i] = 0;
  TM.fly--;
  tm_pump();
}
static void tm_pump(void) {
  while (TM.fly < SIM_FLY && TM.next < TM.ncand) {
    int i = TM.next++;
    const RecCand *c = &TM.cand[i];
    const char *known = simid_get(recs_key(c->tmdb, c->kind));
    if (known) {
      snprintf(TM.ids[i], sizeof TM.ids[i], "%s", known);
      TM.st[i] = 2;
      continue;
    }
    char p[64];
    snprintf(p, sizeof p, "/%s/%d/external_ids", c->kind == 't' ? "tv" : "movie", c->tmdb);
    TM.st[i] = 1;
    if (!(TM.req[i] = tmdb_request(p, on_ext, (void *)(((uintptr_t)(TM.gen & 0x3ffffffu) << 6) | (uintptr_t)i)))) {
      TM.st[i] = 2; /* (the key went away) */
      TM.cut = 1;
      continue;
    }
    TM.fly++;
  }
  tm_publish();
}
static int cmp_date(const void *a, const void *b) {
  return strcmp(((const RecCand *)a)->date, ((const RecCand *)b)->date);
}
/* everything in: the order */
static void tm_rank(void) {
  if (TM.waits > 0)
    return;
  RecPrefs pr;
  memset(&pr, 0, sizeof pr);
  /* (no exclusions here: what is kept serves every profile; each one's dismissed and seen go at showing) */
  pr.today = (long)(time(NULL) / 86400);
  RecCand *out = malloc(sizeof(RecCand) * SIM_CAND);
  TM.cand = malloc(sizeof(RecCand) * SIM_CAND);
  if (!out || !TM.cand) {
    free(out);
    tm_finish();
    return;
  }
  /* titles with no name are no use as cards: out before the ranking merges the lists (so a named copy of the same
     title in another list is the one kept) */
  RecCand *ls[3] = { TM.seed.recs, TM.seed.sim, TM.own };
  int *ln[3] = { &TM.seed.nrecs, &TM.seed.nsim, &TM.nown };
  for (int f = 0; f < 3; f++) {
    int m = 0;
    for (int i = 0; ls[f] && i < *ln[f]; i++)
      if (ls[f][i].title[0])
        ls[f][m++] = ls[f][i];
    *ln[f] = m;
  }
  TM.seed.own = TM.own;
  TM.seed.nown = TM.nown;
  int n = recs_byw_rank(&TM.seed, &pr, TM.own, TM.nown, out, SIM_CAND);
  /* the collection's other films first, oldest first; those not out yet left out */
  char today[12];
  time_t now = time(NULL);
  struct tm tmv;
  gmtime_r(&now, &tmv);
  strftime(today, sizeof today, "%Y-%m-%d", &tmv);
  if (TM.ncoll > 1)
    qsort(TM.coll, (size_t)TM.ncoll, sizeof *TM.coll, cmp_date);
  int k = 0;
  for (int i = 0; i < TM.ncoll && k < SIM_CAND; i++) {
    const RecCand *c = &TM.coll[i];
    if (c->tmdb == TM.tmdb || !c->date[0] || strcmp(c->date, today) > 0 || !c->title[0])
      continue;
    TM.cand[k++] = *c;
  }
  int nc = k;
  for (int i = 0; i < n && k < SIM_CAND; i++) {
    if (!out[i].title[0])
      continue; /* (no name to show) */
    int dup = 0;
    for (int j = 0; j < nc; j++)
      if (TM.cand[j].tmdb == out[i].tmdb && TM.cand[j].kind == out[i].kind)
        dup = 1;
    if (!dup)
      TM.cand[k++] = out[i];
  }
  free(out);
  TM.ncand = k;
  TM.until = app_now() + 15;
  tm_pump();
  if (!TM.ncand)
    tm_finish();
}
static void tm_fail(void) {
  tm_finish();
}
static int tm_mine(void *ud) {
  return (unsigned)(uintptr_t)ud == TM.gen && TM.on && !TM.done && sim_active();
}
static void on_own(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!tm_mine(ud))
    return;
  TM.more[1] = 0;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  if (!js_arr(j, "results"))
    TM.cut = 1;
  if (j && (TM.own = malloc(sizeof(RecCand) * RECS_LIST)))
    TM.nown = recs_parse(js_arr(j, "results"), TM.kind, TM.own, RECS_LIST);
  net_json_free(j);
  TM.waits--;
  tm_rank();
}
static void on_coll(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!tm_mine(ud))
    return;
  TM.more[0] = 0;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  if (!js_arr(j, "parts"))
    TM.cut = 1;
  if (j && (TM.coll = malloc(sizeof(RecCand) * RECS_LIST)))
    TM.ncoll = recs_parse(js_arr(j, "parts"), 'm', TM.coll, RECS_LIST);
  net_json_free(j);
  TM.waits--;
  tm_rank();
}
static void on_full(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!tm_mine(ud))
    return;
  TM.ask = 0;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  TM.rb = malloc(sizeof(RecCand) * RECS_LIST);
  TM.sb = malloc(sizeof(RecCand) * RECS_LIST);
  if (!j || !TM.rb || !TM.sb || !recs_parse_seed(j, TM.kind, &TM.seed, TM.rb, RECS_LIST, TM.sb, RECS_LIST)) {
    net_json_free(j);
    tm_fail();
    return;
  }
  if (!js_arr(js_obj(j, "recommendations"), "results") || !js_arr(js_obj(j, "similar"), "results"))
    TM.cut = 1; /* a part of the answer missing: shown, not kept */
  TM.waits = 1; /* (this answer: held until the asks below are out) */
  int coll = (int)js_num(js_obj(j, "belongs_to_collection"), "id", 0);
  net_json_free(j);
  char p[512];
  if (coll > 0) {
    snprintf(p, sizeof p, "/collection/%d", coll);
    if ((TM.more[0] = tmdb_request(p, on_coll, (void *)(uintptr_t)TM.gen)))
      TM.waits++;
  }
  /* a title not in English: popular ones in its language and genres, as Home does (TMDB's own lists lean Western) */
  if (TM.seed.lang[0] && strcmp(TM.seed.lang, "en")) {
    char gs[48] = "";
    size_t o = 0;
    for (int g = 0; g < TM.seed.ng && g < 3; g++)
      o += (size_t)snprintf(gs + o, sizeof gs - o, "%s%d", g ? "|" : "", TM.seed.genres[g]);
    snprintf(p, sizeof p, "/discover/%s?with_original_language=%s%s%s&sort_by=popularity.desc&vote_count.gte=25",
             TM.kind == 't' ? "tv" : "movie", TM.seed.lang, gs[0] ? "&with_genres=" : "", gs);
    if ((TM.more[1] = tmdb_request(p, on_own, (void *)(uintptr_t)TM.gen)))
      TM.waits++;
  }
  TM.waits--;
  tm_rank();
}
static void on_find(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!tm_mine(ud))
    return;
  TM.ask = 0;
  cJSON *j = st == 200 ? net_json(body) : NULL;
  const cJSON *mv = js_arr(j, "movie_results"), *tv = js_arr(j, "tv_results");
  const cJSON *first = TM.kind == 't' ? tv : mv, *other = TM.kind == 't' ? mv : tv;
  const cJSON *hit = cJSON_GetArrayItem(first, 0);
  if (!hit && (hit = cJSON_GetArrayItem(other, 0)))
    TM.kind = TM.kind == 't' ? 'm' : 't';
  TM.tmdb = (int)js_num(hit, "id", 0);
  net_json_free(j);
  char p[160];
  snprintf(p, sizeof p, "/%s/%d?append_to_response=keywords,credits,recommendations,similar,external_ids",
           TM.kind == 't' ? "tv" : "movie", TM.tmdb);
  TM.seed.kind = TM.kind;
  if (TM.tmdb <= 0 || !(TM.ask = tmdb_request(p, on_full, (void *)(uintptr_t)TM.gen)))
    tm_fail();
}
static void tm_start(void) {
  TM.gen = G.gen;
  TM.on = 1;
  TM.kind = !strcmp(G.p.it.type, "series") ? 't' : 'm';
  char p[96];
  snprintf(p, sizeof p, "/find/%s?external_source=imdb_id", G.p.it.id);
  if (strncmp(G.p.it.id, "tt", 2) || !tmdb_has_key() || !(TM.ask = tmdb_request(p, on_find, (void *)(uintptr_t)TM.gen)))
    tm_fail();
}
/* -- the titles its details link to (stremio:///detail/...): a season kept as a title of its own, the films of its
   collection. The addon says they belong together: before the others, watched or not -- */
#define LINKS_MAX 12
static void on_link(cJSON *m, void *ud) {
  uintptr_t u = (uintptr_t)ud;
  if (!m || (unsigned)u != (G.gen & 0xfffffffu) || !sim_active())
    return;
  const char *id = js_str(m, "id", "");
  for (int i = 0; i < G.items.n && i < LINKS_MAX; i++) {
    Item *it = &G.items.items[i];
    if (strcmp(it->id, id))
      continue;
    if (js_str(m, "poster", "")[0])
      snprintf(it->poster, sizeof it->poster, "%s", js_str(m, "poster", ""));
    if (!it->background[0])
      snprintf(it->background, sizeof it->background, "%s", js_str(m, "background", ""));
  }
}
static void links_first(const cJSON *m) {
  const cJSON *l;
  if (linksIn)
    return;
  Item *in = calloc(LINKS_MAX, sizeof *in), *to = NULL;
  int n = 0;
  if (!in)
    return;
  cJSON_ArrayForEach(l, js_arr(m, "links")) {
    Item *it = &in[n];
    const char *nm = js_str(l, "name", "");
    if (n == LINKS_MAX || !*nm || !applink_title(js_str(l, "url", ""), it) || !strcmp(it->id, G.p.it.id) ||
        vid_kind(it->type, it->id, NULL))
      continue;
    int dup = 0;
    for (int i = 0; i < n; i++)
      dup |= !strcmp(in[i].id, it->id);
    if (dup || title_dismissed(it->id, 0))
      continue;
    it->videoId[0] = 0; /* (the title's page: which episode is the viewer's place in it) */
    snprintf(it->name, sizeof it->name, "%s", nm);
    if (tt_ok(it->id))
      snprintf(it->poster, sizeof it->poster, "https://images.metahub.space/poster/small/%s/img", it->id);
    n++;
  }
  sim_ready();
  if (n && G.items.items && (to = calloc(SIM_MAX + 1, sizeof *to))) {
    linksIn = n;
    char was[64] = "";
    if (G.idx > 0 && G.idx < G.items.n)
      snprintf(was, sizeof was, "%s", G.items.items[G.idx].id); /* the title under the focus stays under it */
    int k = n;
    memcpy(to, in, (size_t)n * sizeof *to);
    for (int i = 0; i < G.items.n && k < SIM_MAX; i++) {
      int dup = 0;
      for (int j = 0; j < n; j++)
        dup |= !strcmp(in[j].id, G.items.items[i].id);
      if (!dup)
        to[k++] = G.items.items[i];
    }
    free(G.items.items);
    G.items.items = to;
    G.items.n = k;
    for (int i = 0; was[0] && i < k; i++)
      if (!strcmp(to[i].id, was))
        G.idx = i;
    sim_shown();
    unsigned gen = G.gen;
    for (int i = 0; i < n && gen == G.gen; i++)
      if (!in[i].poster[0])
        sb_meta(in[i].type, in[i].id, on_link, (void *)(uintptr_t)(G.gen & 0xfffffffu));
  }
  free(in);
}
static void on_meta(cJSON *m, void *ud) {
  if ((unsigned)(uintptr_t)ud != G.gen || !sim_active())
    return;
  const TmdbLoc *L = tmdb_loc(G.p.it.type, G.p.it.id, 1);
  const char *nm = L && L->name && L->name[0] ? L->name : js_str(m, "name", G.p.it.name);
  if (*nm)
    snprintf(G.title, sizeof G.title, "%s", T1("Similar to {name}", "name", nm));
  /* the first three genres in Cinemeta's English (also when the page shows them translated), for the fallback */
  const cJSON *gs = js_arr(m, "_genresEn"), *g;
  if (!gs || !cJSON_GetArraySize(gs))
    gs = js_arr(m, "genres");
  FB.ng = 0;
  cJSON_ArrayForEach(g, gs) {
    if (FB.ng >= 3)
      break;
    if (!cJSON_IsString(g) || !g->valuestring[0])
      continue;
    int ascii = 1;
    for (const char *q = g->valuestring; *q; q++)
      if ((unsigned char)*q >= 0x80)
        ascii = 0; /* a translated name: left out */
    if (!ascii)
      continue;
    char *d = FB.ge[FB.ng];
    for (const char *s = g->valuestring; *s && d < FB.ge[FB.ng] + 120; s++)
      if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-')
        *d++ = *s;
      else
        d += snprintf(d, 4, "%%%02X", (unsigned char)*s);
    *d = 0;
    FB.ng++;
  }
  links_first(m);
  if (TM.on || FB.on)
    return; /* (a second answer: the lists are on their way) */
  if (TM.done) { /* the kept list: too few of it left for this profile, the genre lists after them */
    if (G.items.n - linksIn < 6)
      fb_start();
    return;
  }
  tm_start();
}
static void start(const void *pp, const cJSON *meta) {
  inlineRow = meta != NULL;
  if (pp)
    G.p = *(const DetailParams *)pp;
  G.gen++;
  tm_free();
  fb_free();
  itemlist_clear(&G.items);
  linksIn = 0;
  G.idx = 0;
  G.loading = 1;
  G.loadT0 = app_now();
  G.empty = G.failed = G.naming = 0;
  G.ring.shown = 0;
  tween_set(&G.gridY, 0);
  G.person = !strcmp(G.p.it.type, "person");
  if (G.person) {
    snprintf(G.title, sizeof G.title, "%s", G.p.it.name);
    person_load();
    return;
  }
  snprintf(G.title, sizeof G.title, "%s", T("Similar"));
  sim_dis_load();
  if (tm_load_saved())
    TM.done = 1; /* kept from the last 3 days */
  if (meta)
    on_meta((cJSON *)meta, (void *)(uintptr_t)G.gen);
  else
    sb_meta(G.p.it.type, G.p.it.id, on_meta, (void *)(uintptr_t)G.gen);
}
static void enter(const void *pp) {
  want[0] = 0;
  if (pp) {
    if (nvisit == VISITS)
      memmove(visit, visit + 1, --nvisit * sizeof *visit);
    visit[nvisit].p = *(const DetailParams *)pp;
    visit[nvisit++].focus[0] = 0;
  } else if (nvisit) {
    G.p = visit[nvisit - 1].p;
    snprintf(want, sizeof want, "%s", visit[nvisit - 1].focus);
  }
  start(pp, NULL);
}
/* the focus kept for Back, or put back where it was: a list that comes in parts may bring the title late */
static void focus_keep(void) {
  if (!nvisit || !G.items.n)
    return;
  if (!want[0]) {
    snprintf(visit[nvisit - 1].focus, sizeof visit->focus, "%s",
             G.idx > 0 && G.idx < G.items.n ? G.items.items[G.idx].id : "");
    return;
  }
  for (int i = 0; i < G.items.n; i++)
    if (!strcmp(G.items.items[i].id, want)) {
      G.idx = i;
      want[0] = 0;
      tween_set(&G.gridY, i / COLS > 1 ? -(i / COLS - 1) * ROWH : 0);
      return;
    }
  if (app_now() - G.loadT0 > 15)
    want[0] = 0;
}
void sim_row_start(const DetailParams *p, const cJSON *meta) {
  start(p, meta);
}
void sim_row_stop(void) {
  if (!inlineRow)
    return;
  inlineRow = 0;
  G.gen++;
  tm_free();
  fb_free();
  itemlist_clear(&G.items);
}
const ItemList *sim_row_items(void) {
  return inlineRow ? &G.items : NULL;
}
static const Item *focused(void) {
  return G.idx < G.items.n ? &G.items.items[G.idx] : NULL;
}
static void open_it(const Item *it) {
  DetailParams p;
  memset(&p, 0, sizeof p);
  p.it = *it;
  app_go(SCR_DETAIL, &p, 0);
}
static void again(int i, int b) {
  (void)i;
  (void)b;
  if (G.failed)
    start(NULL, NULL);
}
static int key(int k) {
  want[0] = 0; /* (the viewer has chosen where to be) */
  if (k == K_BACK && nvisit)
    nvisit--;
  if (k == K_BACK && G.person)
    detail_back_from(G.p.it.name);
  if (!G.items.n) {
    if (k == K_UP)
      topnav_focus();
    else if (k == K_OK)
      again(0, 0);
    return k != K_BACK;
  }
  int i0 = G.idx;
  if (k == K_RIGHT)
    G.idx = G.idx + 1 < G.items.n ? G.idx + 1 : G.idx;
  else if (k == K_LEFT) {
    if (G.idx > 0)
      G.idx--;
  } else if (k == K_DOWN)
    G.idx = G.idx + COLS < G.items.n
                ? G.idx + COLS
                : (G.items.n - 1 > G.idx && G.idx / COLS < (G.items.n - 1) / COLS ? G.items.n - 1 : G.idx);
  else if (k == K_UP) {
    if (G.idx - COLS >= 0)
      G.idx -= COLS;
    else {
      topnav_focus();
      return 1;
    }
  } else if (k == K_OK) {
    open_it(&G.items.items[G.idx]);
    return 1;
  } else if (k == K_BACK)
    return 0;
  if (G.idx == i0)
    nudge_start(&G.nudge, k);
  return 1;
}
/* the text art of the titles around the focus, for their pages (drawn there at 520x175): ready when one opens */
static void logos_ahead(void) {
  static double at0;
  double now = app_now();
  if (now - at0 < 0.5)
    return;
  at0 = now;
  for (int i = G.idx - COLS; i <= G.idx + COLS; i++) {
    if (i < 0 || i >= G.items.n)
      continue;
    char lu[512];
    sb_logo_of(&G.items.items[i], lu, sizeof lu);
    if (lu[0])
      img_prefetch_pri(lu, 520, 175);
  }
}
static void check_timeout(void) {
  if (TM.on && !TM.done && TM.ncand && app_now() > TM.until) { /* ids still out after 15 s: show what came */
    tm_cancel();
    TM.cut = 1;
    for (int i = 0; i < TM.ncand; i++)
      TM.st[i] = 2;
    tm_publish();
  }
}
void sim_row_tick(void) {
  if (inlineRow)
    check_timeout();
}
static void tick(float dt) {
  check_timeout();
  focus_keep();
  if (G.naming) {
    faces_tick();
    person_naming();
  }
  logos_ahead();
  timer_tick(&G.ring.pop, dt);
  tween_tick(&G.gridY, dt);
  timer_tick(&G.fade, dt);
  nudge_tick(&G.nudge, dt);
  int row = G.idx / COLS;
  float y = row > 1 ? (row - 1) * ROWH : 0;
  if (!app_scroll_hold())
    tween_to(&G.gridY, -y, 0.3f, EASE_OUT); /* (a desktop's hover: the grid stays put) */
  /* the ring jumps to the card and lands with a small pop (never glides across the others) */
  if (G.items.n) {
    int rtl = app_rtl();
    float cx = 48 + 14 + (G.idx % COLS) * (CARD_W + CARD_GAP), cy = 16 + row * ROWH;
    if (rtl)
      cx = SB_W - cx - CARD_W;
    if (!G.ring.shown || G.ring.x != cx || G.ring.y != cy) {
      static double last;
      int pop = !G.ring.shown || focus_pops(&last);
      G.ring.x = cx;
      G.ring.y = cy;
      G.ring.shown = 1;
      if (pop)
        timer_start(&G.ring.pop, 0.2f);
      else
        G.ring.pop.on = 0;
    }
  } /* held: it jumps, lit */
}
static int origin(float *x, float *y) {
  if (topNav.active || G.idx >= G.items.n)
    return 0;
  int row = G.idx / COLS;
  float cx = 48 + 14 + (G.idx % COLS) * (CARD_W + CARD_GAP);
  if (app_rtl())
    cx = SB_W - cx - CARD_W;
  *x = cx + CARD_W / 2;
  *y = 120 + 104 + G.gridY.v + 16 + row * ROWH + CARD_H / 2;
  return 1;
}
static void sim_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topnav_leave();
  want[0] = 0;
  if (was || G.idx != i)
    G.idx = i;
}
/* a card on screen takes its name and poster in the app's language once TMDB's answer is in (as Home's and Search's) */
static void translate(Item *it) {
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->name && L->name[0] && strcmp(it->name, L->name))
    snprintf(it->name, sizeof it->name, "%s", L->name);
  if (L && L->poster && L->poster[0] && strcmp(it->poster, L->poster))
    snprintf(it->poster, sizeof it->poster, "%s", L->poster);
}
static void draw(void) {
  int rtl = app_rtl();
  text_draw(G.title, rtl ? SB_W - 48 : 48, 120, 44, 800, WHITE_A(255), -0.8f, SB_W - 96,
            rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  float top = 120 + 104;
  gfx_clip_push(34, top, SB_W - 34, SB_H - top);
  float fa = G.fade.on ? 1 - powf(1 - timer_x(&G.fade), 2) : 1;
  gfx_opacity_push(fa);
  gfx_offset_push(nudge_x(&G.nudge), nudge_y(&G.nudge) + top + G.gridY.v);
  if (G.loading) { /* loading: a thin line under the title, a short accent stroke sweeping along it */
    double t = app_now() - G.loadT0;
    float in = (float)((t - 0.15) / 0.3);
    in = in < 0 ? 0 : in > 1 ? 1 : in;
    if (in > 0) {
      float W = 360, x0 = rtl ? SB_W - 48 - 40 - W : 48 + 40, ph = (float)fmod(t, 1.4) / 1.4f,
            e = ph * ph * (3 - 2 * ph), sw = W * 0.32f, sx = x0 - sw + (W + sw) * e;
      gfx_opacity_push(in);
      gfx_rrect(x0, 52, W, 3, 1.5f, WHITE_A(22));
      float l = sx < x0 ? x0 : sx, r = sx + sw > x0 + W ? x0 + W : sx + sw;
      if (r - l > 1)
        gfx_rrect(l, 52, r - l, 3, 1.5f, ACC);
      gfx_opacity_pop();
    }
  } /* the stroke enters and leaves at the line's ends */
  if (G.empty && !G.loading && !G.failed)
    text_draw(G.person ? T("No films found for this person") : T("Nothing found."), rtl ? SB_W - 48 - 40 : 48 + 40, 40,
              27, 400, WHITE_A(191), 0, 0, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  if (G.failed && !G.loading) {
    const char *b = T("Try again");
    float bw = text_width(b, 26, 600, 0) + 56, bh = 60, bx = rtl ? SB_W - 48 - 40 - bw : 48 + 40;
    int on = !topNav.active;
    text_draw(G.person ? T("Could not load this person’s films") : T("Could not load similar titles"),
              rtl ? SB_W - 48 - 40 : 48 + 40, 40, 27, 400, WHITE_A(191), 0, 0, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    gfx_rrect(bx, 96, bw, bh, bh / 2, on ? ACC : WHITE_A(26));
    text_draw(b, bx + bw / 2, 96 + (bh - text_line_height(26)) / 2, 26, 600, on ? ACC_FG : WHITE_A(230), 0, 0,
              ALIGN_CENTER);
    hit_add(bx, 96, bw, bh, sim_focus, again, 0, 0);
  }
  /* the cards; the focused one last, over its neighbours as it grows */
  int fi = !topNav.active && G.idx < G.items.n ? G.idx : -1;
  float hp = app_hold_progress();
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < G.items.n; i++) {
      if ((i == fi) != pass)
        continue;
      int row = i / COLS;
      float y = 16 + row * ROWH;
      if (y + G.gridY.v > SB_H - top || y + CARD_H + G.gridY.v < 0)
        continue;
      float x = 48 + 14 + (i % COLS) * (CARD_W + CARD_GAP);
      if (rtl)
        x = SB_W - x - CARD_W;
      unsigned long long lk = lift_key(&G, i);
      lift_begin(lk, pass, pass ? hp : 0, x, y, CARD_W, CARD_H, CARD_R);
      translate(&G.items.items[i]);
      card_draw(&G.items.items[i], x, y, 0, 1, abs(row - G.idx / COLS) <= 2);
      if (pass && hp > 0)
        hold_trace_draw(x, y, CARD_W, CARD_H, CARD_R, ease_apply(EASE_IN_OUT, hp));
      lift_end(lk, x, y, CARD_W, CARD_H, CARD_R);
      hit_add(x, y, CARD_W, CARD_H, sim_focus, NULL, i, 0);
    }
  gfx_offset_pop();
  gfx_opacity_pop();
  gfx_clip_pop();
}
/* gone from the screen: the asks still out are called off (their answers would be thrown away) */
static void leave(void) {
  tm_cancel();
}
Screen simScreen = { enter, leave, key, tick, draw, focused, open_it, NULL, origin };
