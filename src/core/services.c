#include "core/services.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/net.h"
#include "core/recs.h"
#include "core/store.h"
#include "core/tmdb.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define IMG "https://image.tmdb.org/t/p/"
#define ROW_AGE 86400L /* a row is asked again after a day */
#define LIST_AGE (7L * 86400L)

/* ---- the services of the region ---- */
static Service known[SERVICES_LIST];
static int nknown, asking, asked;
static time_t againAt; /* the list did not come whole: not asked again before this */
static char knownIn[8]; /* the region they are of */
static unsigned gen;
static cJSON *half[2]; /* TMDB's two answers: the services with films, and those with series */
unsigned services_gen(void) {
  return gen;
}
/* shops that rent and sell, which have nothing in a subscription, and what is another service's shelf or cheaper plan
 */
static int no_service(int id, const char *name) {
  static const int SHOPS[] = { 2, 3, 7, 10, 18, 20, 35, 40, 68, 105, 130, 192 };
  for (size_t i = 0; i < sizeof SHOPS / sizeof *SHOPS; i++)
    if (SHOPS[i] == id)
      return 1;
  return id <= 0 || !*name || strstr(name, "Channel") || strstr(name, "with Ads") || strstr(name, "Kids");
}
/* "Amazon Prime Video" and "Disney Plus" as they are called */
static void tidy_name(const char *in, char *out, size_t cap) {
  if (!strncmp(in, "Amazon Prime", 12))
    in += 7;
  while (*in == ' ')
    in++;
  snprintf(out, cap, "%s", in);
  size_t l = strlen(out);
  while (l && out[l - 1] == ' ')
    out[--l] = 0;
  if (l > 5 && !strcmp(out + l - 5, " Plus"))
    snprintf(out + l - 5, cap - (l - 5), "+");
}
typedef struct {
  Service s;
  int at; /* TMDB's place for it in the region */
} Ranked;
static int by_place(const void *a, const void *b) {
  const Ranked *x = a, *y = b;
  return x->at != y->at ? (x->at < y->at ? -1 : 1) : x->s.id - y->s.id;
}
static void renumber(void);
static void list_make(const char *cc) {
  static Ranked r[256];
  int n = 0;
  for (int h = 0; h < 2; h++) {
    const cJSON *p;
    cJSON_ArrayForEach(p, js_arr(half[h], "results")) {
      int id = (int)js_num(p, "provider_id", 0), i = 0;
      const char *nm = js_str(p, "provider_name", "");
      /* (one with no place in the region goes after those that have one) */
      int at = (int)js_num(js_obj(p, "display_priorities"), cc, 1000 + js_num(p, "display_priority", 999));
      char name[sizeof r->s.name];
      if (no_service(id, nm))
        continue;
      tidy_name(nm, name, sizeof name);
      while (i < n && r[i].s.id != id && strcmp(r[i].s.name, name))
        i++;
      if (i < n) { /* the films' and the series' list have it, or two numbers have one name: the region's own */
        if (at < r[i].at) {
          r[i].at = at;
          r[i].s.id = id;
        }
        continue;
      }
      if (n == (int)(sizeof r / sizeof *r))
        continue;
      memset(&r[n], 0, sizeof r[n]);
      r[n].s.id = id;
      r[n].at = at;
      snprintf(r[n++].s.name, sizeof r->s.name, "%s", name);
    }
  }
  qsort(r, (size_t)n, sizeof *r, by_place);
  nknown = 0;
  for (int i = 0; i < n && nknown < SERVICES_LIST; i++)
    known[nknown++] = r[i].s;
  renumber();
}
static void list_key(const char *cc, int h, char *out, size_t cap) {
  snprintf(out, cap, "svcl:%s:%s", cc, h ? "tv" : "movie");
}
static void list_end(void) {
  list_make(knownIn);
  gen++;
  if (!half[0] || !half[1]) {
    asked = 0;
    againAt = time(NULL) + 60;
  }
}
static void on_list(int st, const unsigned char *b, size_t len, void *ud) {
  int h = (int)(size_t)ud & 1;
  asking--;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  if (js_arr(j, "results")) {
    char k[40];
    list_key(knownIn, h, k, sizeof k);
    cache_write(k, b, len);
    cJSON_Delete(half[h]);
    half[h] = j;
  } else
    net_json_free(j);
  if (asking)
    return;
  if (strcmp(knownIn, recs_region())) { /* (another region was chosen meanwhile) */
    asked = 0;
    againAt = 0;
    return;
  }
  list_end();
}
static void list_ask(void) {
  const char *cc = recs_region();
  int same = !strcmp(cc, knownIn);
  if (asking || (same && (asked || time(NULL) < againAt)) || !tmdb_has_key())
    return;
  asked = 1;
  if (!same)
    nknown = 0;
  snprintf(knownIn, sizeof knownIn, "%s", cc);
  asking = 1; /* (this loop's own: an answer that comes at once must not end it early) */
  for (int h = 0; h < 2; h++) {
    char k[40], p[80];
    size_t n = 0;
    cJSON_Delete(half[h]);
    half[h] = NULL;
    list_key(cc, h, k, sizeof k);
    unsigned char *c = cache_read(k, LIST_AGE, &n);
    if (c) {
      half[h] = cJSON_Parse((const char *)c);
      free(c);
      if (half[h])
        continue;
    }
    snprintf(p, sizeof p, "/watch/providers/%s?watch_region=%s", h ? "tv" : "movie", cc);
    if (tmdb_request(p, on_list, (void *)(size_t)h))
      asking++;
  }
  if (--asking == 0)
    list_end();
}

/* ---- the ticked ones ---- */
static unsigned moved; /* ticks changed here */
static const cJSON *ticked(void) {
  const cJSON *l = store_node(SERVICES_KEY);
  return cJSON_IsArray(l) ? l : NULL;
}
static int has(const Service *l, int n, int id) {
  while (n > 0 && l[n - 1].id != id)
    n--;
  return n > 0;
}
/* some services have another number in another region (Prime Video): the ticked ones take this region's */
static void renumber(void) {
  cJSON *l = NULL, *t;
  int at = 0;
  for (const cJSON *o = ticked() ? ticked()->child : NULL; o; o = o->next, at++) {
    if (has(known, nknown, (int)js_num(o, "id", 0)))
      continue;
    for (int i = 0; i < nknown; i++)
      if (!strcmp(known[i].name, js_str(o, "name", ""))) {
        l = l ? l : cJSON_Duplicate(ticked(), 1);
        t = cJSON_GetObjectItem(cJSON_GetArrayItem(l, at), "id");
        if (t)
          cJSON_SetNumberValue(t, known[i].id);
        break;
      }
  }
  if (l) {
    moved++;
    store_set_node(SERVICES_KEY, l);
  }
}
int services_list(Service *out, int max) {
  static const Service FIRST[] = { { 8, 0, "Netflix" }, { 119, 0, "Prime Video" }, { 337, 0, "Disney+" } };
  int n = 0;
  const cJSON *t;
  list_ask();
  renumber(); /* (another profile's ticks can still have another region's numbers) */
  const Service *l = nknown ? known : FIRST;
  int nl = nknown ? nknown : (int)(sizeof FIRST / sizeof *FIRST);
  cJSON_ArrayForEach(t, ticked()) {
    int id = (int)js_num(t, "id", 0);
    if (n < max && id > 0 && !has(l, nl, id) && !has(out, n, id)) {
      out[n] = (Service){ .id = id, .on = 1 };
      snprintf(out[n++].name, sizeof out->name, "%s", js_str(t, "name", ""));
    }
  }
  for (int i = 0; i < nl && n < max; i++) {
    out[n] = l[i];
    cJSON_ArrayForEach(t, ticked())
      if ((int)js_num(t, "id", 0) == l[i].id)
        out[n].on = 1;
    n++;
  }
  return n;
}
int services_set(const Service *s, int on) {
  cJSON *l = cJSON_CreateArray();
  const cJSON *t;
  int n = 0, ok = l != NULL;
  cJSON_ArrayForEach(t, ticked()) {
    if (!ok || (int)js_num(t, "id", 0) == s->id)
      continue;
    ok = cJSON_AddItemToArray(l, cJSON_Duplicate(t, 1));
    n++;
  }
  if (ok && on) {
    cJSON *o = n < SERVICES_MAX ? cJSON_CreateObject() : NULL;
    ok = o && cJSON_AddNumberToObject(o, "id", s->id) && cJSON_AddStringToObject(o, "name", s->name) &&
         cJSON_AddItemToArray(l, o);
    if (!ok)
      cJSON_Delete(o);
  }
  if (!ok) {
    cJSON_Delete(l);
    return 0;
  }
  moved++;
  return store_set_node(SERVICES_KEY, l);
}

/* ---- the addon ---- */
static cJSON *man_make(void) {
  cJSON *e = cJSON_CreateObject();
  cJSON *m = cJSON_CreateObject(), *c = cJSON_CreateArray();
  if (!e || !m || !c) {
    cJSON_Delete(e);
    cJSON_Delete(m);
    cJSON_Delete(c);
    return NULL;
  }
  cJSON_AddStringToObject(e, "transportUrl", SERVICES_BASE "/manifest.json");
  cJSON_AddStringToObject(m, "id", "origin.services");
  cJSON_AddStringToObject(m, "name", T("Streaming services"));
  cJSON_AddItemToArray(cJSON_AddArrayToObject(m, "resources"), cJSON_CreateString("catalog"));
  cJSON *ty = cJSON_AddArrayToObject(m, "types");
  cJSON_AddItemToArray(ty, cJSON_CreateString("movie"));
  cJSON_AddItemToArray(ty, cJSON_CreateString("series"));
  const cJSON *t;
  cJSON_ArrayForEach(t, ticked())
    for (int s = 0; s < 2; s++) {
      char id[16];
      cJSON *o = cJSON_CreateObject(), *x = cJSON_CreateObject();
      snprintf(id, sizeof id, "%d", (int)js_num(t, "id", 0));
      cJSON_AddStringToObject(o, "type", s ? "series" : "movie");
      cJSON_AddStringToObject(o, "id", id);
      cJSON_AddStringToObject(o, "name", js_str(t, "name", ""));
      cJSON_AddStringToObject(x, "name", "skip");
      cJSON_AddItemToArray(cJSON_AddArrayToObject(o, "extra"), x);
      cJSON_AddItemToArray(c, o);
    }
  cJSON_AddItemToObject(m, "catalogs", c);
  cJSON_AddItemToObject(e, "manifest", m);
  return e;
}
/* the list handed out: the account's entries by reference (their trees are not copied), then this one's. It is made
   again when an entry is not the one it points to any more, or the ticks or the language moved */
cJSON *services_merge(cJSON *raw) {
  static cJSON *merged;
  static const cJSON *seen;
  static unsigned lang, at;
  renumber();
  const cJSON *t = ticked(), *a, *b;
  if (!t || !t->child || !tmdb_has_key())
    return raw;
  if (merged && seen == t->child && at == moved && lang == i18n_gen()) {
    a = raw ? raw->child : NULL;
    b = merged->child;
    while (a && b && a->child == b->child) {
      a = a->next;
      b = b->next;
    }
    if (!a && b && !b->next)
      return merged;
  }
  cJSON *l = cJSON_CreateArray(), *own = man_make();
  int ok = l && own;
  cJSON_ArrayForEach(a, raw)
    ok = ok && cJSON_AddItemReferenceToArray(l, (cJSON *)a);
  if (!ok || !cJSON_AddItemToArray(l, own)) {
    cJSON_Delete(l);
    cJSON_Delete(own);
    return raw;
  }
  cJSON_Delete(merged);
  merged = l;
  seen = t->child;
  at = moved;
  lang = i18n_gen();
  return merged;
}
int services_is(const char *url) {
  return !strncmp(url, SERVICES_BASE, sizeof SERVICES_BASE - 1);
}

/* ---- IMDb ids: TMDB's lists have only its own, and the app, its library and the addons know a title by IMDb's. Each
   is asked once and kept ---- */
#define IDS_KEY "svc:ids"
#define IDS_MAX 6000
typedef struct {
  int tmdb; /* a series' is negative */
  unsigned imdb;
} IdPair;
static IdPair *ids;
static int nids, capIds, idsRead, idsNew;
static unsigned id_find(int tmdb) {
  for (int i = 0; i < nids; i++)
    if (ids[i].tmdb == tmdb)
      return ids[i].imdb;
  return 0;
}
static void id_keep(int tmdb, unsigned imdb) {
  if (nids == IDS_MAX) { /* the oldest quarter goes */
    nids -= IDS_MAX / 4;
    memmove(ids, ids + IDS_MAX / 4, (size_t)nids * sizeof *ids);
  }
  if (nids == capIds) {
    int c = capIds ? capIds * 2 : 256;
    IdPair *g = realloc(ids, (size_t)c * sizeof *g);
    if (!g)
      return;
    ids = g;
    capIds = c;
  }
  ids[nids++] = (IdPair){ tmdb, imdb };
}
static void ids_read(void) {
  size_t n = 0;
  if (idsRead)
    return;
  idsRead = 1;
  char *t = (char *)cache_read(IDS_KEY, 0, &n), *p = t, *e;
  while (p && *p) { /* a line each: TMDB's, IMDb's */
    long a = strtol(p, &e, 10);
    unsigned long b = e > p ? strtoul(e, &p, 10) : 0;
    if (!a || !b)
      break;
    id_keep((int)a, (unsigned)b);
    while (*p == '\n')
      p++;
  }
  free(t);
}
static void ids_save(void) {
  size_t cap = (size_t)nids * 24 + 1, o = 0;
  char *t = idsNew ? malloc(cap) : NULL;
  if (!t)
    return;
  t[0] = 0;
  for (int i = 0; i < nids; i++)
    o += (size_t)snprintf(t + o, cap - o, "%d %u\n", ids[i].tmdb, ids[i].imdb);
  cache_write(IDS_KEY, (const unsigned char *)t, o);
  free(t);
  idsNew = 0;
}

/* ---- a row ---- */
typedef struct {
  ServicesCb cb;
  void *ud;
  char key[96];
  int tv, pending;
  int missed; /* ids that nobody answered for */
  cJSON *res; /* TMDB's answer, while the ids are asked */
} RowReq;
typedef struct IdReq {
  RowReq *r;
  int tmdb;
  struct IdReq *next;
} IdReq;
/* TMDB is asked for the ids a few at a time: a dozen services are hundreds of them, on the lane the page just opened
   and the other rows wait in too (5 workers) */
#define IDS_FLY 3
static IdReq *idHead, *idTail; /* the ones that wait */
static int idFly; /* the ones out */
static void answer(const cJSON *kept, ServicesCb cb, void *ud) {
  cb(js_arr(kept, "metas"), (int)js_num(kept, "n", 0), js_bool(kept, "more", 0), ud);
}
/* no answer now: the copy of another day, if there is one */
static void row_fail(RowReq *r) {
  size_t n = 0;
  unsigned char *c = cache_read(r->key, 0, &n);
  cJSON *j = c ? cJSON_Parse((const char *)c) : NULL;
  answer(j, r->cb, r->ud);
  cJSON_Delete(j);
  free(c);
  net_json_free(r->res);
  free(r);
}
static void add_pic(cJSON *m, const char *key, const char *size, const char *path) {
  char u[160];
  if (path[0] != '/')
    return;
  snprintf(u, sizeof u, IMG "%s%s", size, path);
  cJSON_AddStringToObject(m, key, u);
}
static void row_done(RowReq *r) {
  size_t oldN = 0;
  unsigned char *old = r->missed ? cache_read(r->key, 0, &oldN) : NULL;
  ids_save();
  if (old) { /* (the whole row of another day before a part of today's) */
    free(old);
    row_fail(r);
    return;
  }
  cJSON *o = cJSON_CreateObject(), *l = cJSON_AddArrayToObject(o, "metas");
  const cJSON *t, *res = js_arr(r->res, "results");
  cJSON_ArrayForEach(t, res) {
    int id = (int)js_num(t, "id", 0);
    unsigned im = id > 0 ? id_find(r->tv ? -id : id) : 0;
    cJSON *m = im ? cJSON_CreateObject() : NULL;
    if (!m)
      continue; /* (no IMDb id: no page to open) */
    char s[24];
    snprintf(s, sizeof s, "tt%07u", im);
    cJSON_AddStringToObject(m, "id", s);
    cJSON_AddStringToObject(m, "type", r->tv ? "series" : "movie");
    cJSON_AddStringToObject(m, "name", js_str(t, r->tv ? "name" : "title", ""));
    add_pic(m, "poster", "w342", js_str(t, "poster_path", ""));
    add_pic(m, "background", "w1280", js_str(t, "backdrop_path", ""));
    cJSON_AddStringToObject(m, "description", js_str(t, "overview", ""));
    snprintf(s, sizeof s, "%.4s", js_str(t, r->tv ? "first_air_date" : "release_date", ""));
    cJSON_AddStringToObject(m, "releaseInfo", s);
    cJSON_AddItemToArray(l, m);
  }
  cJSON_AddNumberToObject(o, "n", cJSON_GetArraySize(res));
  cJSON_AddBoolToObject(o, "more", js_num(r->res, "page", 1) < js_num(r->res, "total_pages", 1));
  char *txt = cJSON_PrintUnformatted(o);
  if (txt && !r->missed) /* (with titles missing it is not kept: the next time asks for those) */
    cache_write(r->key, (const unsigned char *)txt, strlen(txt));
  cJSON_free(txt);
  /* (not one id came: no answer, rather than a page with nothing on it) */
  answer(r->missed && !cJSON_GetArraySize(l) ? NULL : o, r->cb, r->ud);
  cJSON_Delete(o);
  net_json_free(r->res);
  free(r);
}
static void on_id(int st, const unsigned char *b, size_t len, void *ud);
static void id_over(IdReq *q, int missed) {
  RowReq *r = q->r;
  free(q);
  r->missed += missed;
  if (--r->pending == 0)
    row_done(r);
}
static void id_pump(void) {
  while (idHead && idFly < IDS_FLY) {
    IdReq *q = idHead;
    char p[64];
    idHead = q->next;
    if (id_find(q->tmdb)) { /* (another row had the same title) */
      id_over(q, 0);
      continue;
    }
    snprintf(p, sizeof p, "/%s/%d/external_ids", q->r->tv ? "tv" : "movie", abs(q->tmdb));
    idFly++;
    if (!tmdb_request(p, on_id, q)) {
      idFly--;
      id_over(q, 1);
    }
  }
}
static void on_id(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len;
  IdReq *q = ud;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const char *im = js_str(j, "imdb_id", "");
  if (!strncmp(im, "tt", 2) && atoi(im + 2) > 0) {
    id_keep(q->tmdb, (unsigned)atoi(im + 2));
    idsNew = 1;
  }
  int missed = !j && st != 404;
  net_json_free(j);
  idFly--;
  id_over(q, missed);
  id_pump();
}
static void on_row(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len;
  RowReq *r = ud;
  r->res = st == 200 ? net_json(b) : NULL;
  if (!js_arr(r->res, "results")) {
    row_fail(r);
    return;
  }
  ids_read();
  const cJSON *t;
  r->pending = 1; /* (this loop's own) */
  cJSON_ArrayForEach(t, js_arr(r->res, "results")) {
    int id = (int)js_num(t, "id", 0), key = r->tv ? -id : id;
    if (id <= 0 || id_find(key))
      continue;
    IdReq *q = malloc(sizeof *q);
    if (!q) {
      r->missed++;
      continue;
    }
    *q = (IdReq){ r, key, NULL };
    r->pending++;
    if (idHead)
      idTail->next = q;
    else
      idHead = q;
    idTail = q;
  }
  id_pump();
  if (--r->pending == 0)
    row_done(r);
}
void services_catalog(const char *url, ServicesCb cb, void *ud) {
  char type[8] = "", cc[8];
  int id = 0, skip = 0;
  list_ask(); /* (the numbers of this region: renumber) */
  const char *p = strstr(url, "/catalog/"), *sk = strstr(url, "skip=");
  RowReq *r = calloc(1, sizeof *r);
  if (!r || !p || sscanf(p, "/catalog/%7[a-z]/%d", type, &id) != 2 || id <= 0) {
    free(r);
    cb(NULL, 0, 0, ud);
    return;
  }
  if (sk)
    skip = atoi(sk + 5);
  int page = skip > 0 ? (skip + SERVICES_PAGE - 1) / SERVICES_PAGE + 1 : 1;
  r->cb = cb;
  r->ud = ud;
  r->tv = !strcmp(type, "series");
  snprintf(cc, sizeof cc, "%s", recs_region());
  snprintf(r->key, sizeof r->key, "svc:%s:%s:%s:%d:%d", cc, i18n_lang(), type, id, page);
  size_t n = 0;
  unsigned char *c = cache_read(r->key, ROW_AGE, &n);
  cJSON *kept = c ? cJSON_Parse((const char *)c) : NULL;
  free(c);
  if (js_arr(kept, "metas")) {
    free(r);
    answer(kept, cb, ud);
    cJSON_Delete(kept);
    return;
  }
  cJSON_Delete(kept);
  char path[320];
  snprintf(path, sizeof path,
           "/discover/%s?watch_region=%s&with_watch_providers=%d&with_watch_monetization_types=flatrate&sort_by="
           "popularity.desc&include_adult=false&language=%s&page=%d",
           r->tv ? "tv" : "movie", cc, id, i18n_lang(), page);
  if (!tmdb_request(path, on_row, r))
    row_fail(r);
}
