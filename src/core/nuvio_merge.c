/* See nuvio_merge.h. Every lookup goes through a small hash map: a library of a few thousand titles against a few
   thousand rows must stay linear on a TV's CPU. */
#include "core/nuvio_merge.h"
#include "core/epid.h"
#include "core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>

#define EP_PREFIX "__nuvio_episode__:"

/* ---- numbers from rows (any size a server cares to send: 1e308, NaN) ------------------------- */
static int clamp_int(double d) {
  if (!(d == d))
    return 0;
  if (d >= (double)INT_MAX)
    return INT_MAX;
  if (d <= (double)INT_MIN)
    return INT_MIN;
  return (int)d;
}
static long long clamp_ll(double d) {
  if (!(d == d))
    return 0;
  if (d >= 9223372036854775807.0) /* (2^63, as a double) */
    return LLONG_MAX;
  if (d <= -9223372036854775808.0)
    return LLONG_MIN;
  return (long long)d;
}

/* ---- times ----------------------------------------------------------------------------------- */
/* Work with civil dates directly. Some supported targets use a 32-bit time_t. */
static long days_before_year(int year) {
  long y = year - 1;
  return 365 * y + y / 4 - y / 100 + y / 400;
}
static int month_days(int year, int month) {
  static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return days[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}
static int date_digits(const char **p, int width, int sep, int *out) {
  int value = 0;
  for (int i = 0; i < width; i++) {
    int c = **p;
    if (c < '0' || c > '9')
      return 0;
    value = value * 10 + c - '0';
    ++*p;
  }
  if (sep) {
    if (**p != sep)
      return 0;
    ++*p;
  }
  *out = value;
  return 1;
}
static double iso_ms(const char *s) { /* UTC through seconds; the suffix is treated as before. */
  int year, month, day, hour = 0, min = 0, sec = 0;
  if (!s || !date_digits(&s, 4, '-', &year) || !date_digits(&s, 2, '-', &month) ||
      !date_digits(&s, 2, 0, &day) || year < 1 || month < 1 || month > 12 || day < 1 ||
      day > month_days(year, month))
    return 0;
  if (*s == 'T' || (*s == ' ' && s[1] >= '0' && s[1] <= '9')) {
    s++;
    if (!date_digits(&s, 2, ':', &hour) || !date_digits(&s, 2, ':', &min) ||
        !date_digits(&s, 2, 0, &sec) || hour > 24 || min > 59 || sec > 60)
      return 0;
  }
  while (*s == ' ' || *s == '\t')
    s++;
  if (*s && *s != '.' && *s != 'Z' && *s != '+' && *s != '-')
    return 0;
  long days = days_before_year(year) - days_before_year(1970) + day - 1;
  for (int m = 1; m < month; m++)
    days += month_days(year, m);
  return (days * 86400.0 + hour * 3600 + min * 60 + sec) * 1000.0;
}
void nm_ms_iso(double ms, char *out, size_t cap) {
  double sec = ms / 1000;
  if (!(sec == sec))
    sec = 0;
  if (sec < -62135596800.0)
    sec = -62135596800.0;
  if (sec > 253402300799.0)
    sec = 253402300799.0;
  long long whole = (long long)sec;
  long day = (long)(whole / 86400);
  int tod = (int)(whole % 86400);
  if (tod < 0) {
    tod += 86400;
    day--;
  }
  day += days_before_year(1970);
  int year = 1, high = 10000;
  while (high - year > 1) {
    int middle = (year + high) / 2;
    if (days_before_year(middle) <= day)
      year = middle;
    else
      high = middle;
  }
  day -= days_before_year(year);
  int month = 1;
  while (day >= month_days(year, month))
    day -= month_days(year, month++);
  snprintf(out, cap, "%04d-%02d-%02ldT%02d:%02d:%02d.000Z", year, month, day + 1,
           tod / 3600, tod / 60 % 60, tod % 60);
}
double nm_row_ms(const cJSON *v) {
  if (cJSON_IsNumber(v))
    return v->valuedouble > 1e12 ? v->valuedouble : v->valuedouble * 1000.0;
  if (cJSON_IsString(v) && v->valuestring) {
    char *e;
    double d = strtod(v->valuestring, &e);
    if (e != v->valuestring && !*e)
      return d > 1e12 ? d : d * 1000.0;
    return iso_ms(v->valuestring);
  }
  return 0;
}
static const cJSON *fld(const cJSON *o, const char *k) {
  return cJSON_GetObjectItemCaseSensitive(o, k);
}
static double t_of(const cJSON *o, const char *k) {
  return nm_row_ms(fld(o, k));
}

/* ---- a string -> pointer map (the keys belong to the trees they came from) ---------------------- */
typedef struct {
  const char **k;
  void **v;
  unsigned cap, n;
} Map;
static unsigned hs(const char *s) {
  unsigned h = 2166136261u;
  while (*s)
    h = (h ^ (unsigned char)*s++) * 16777619u;
  return h;
}
static void map_init(Map *m, unsigned want) {
  unsigned c = 64;
  while (c < want * 2)
    c <<= 1;
  m->cap = c;
  m->n = 0;
  m->k = calloc(c, sizeof *m->k);
  m->v = calloc(c, sizeof *m->v);
}
static void map_free(Map *m) {
  free(m->k);
  free(m->v);
  memset(m, 0, sizeof *m);
}
static void map_grow(Map *m);
static void *map_get(const Map *m, const char *k) {
  if (!m->cap || !k)
    return NULL;
  unsigned i = hs(k) & (m->cap - 1);
  while (m->k[i]) {
    if (!strcmp(m->k[i], k))
      return m->v[i];
    i = (i + 1) & (m->cap - 1);
  }
  return NULL;
}
static void map_put(Map *m, const char *k, void *v) {
  if (!m->cap || !k)
    return;
  if ((m->n + 1) * 2 > m->cap)
    map_grow(m);
  unsigned i = hs(k) & (m->cap - 1);
  while (m->k[i]) {
    if (!strcmp(m->k[i], k)) {
      m->k[i] = k;
      m->v[i] = v;
      return;
    }
    i = (i + 1) & (m->cap - 1);
  }
  m->k[i] = k;
  m->v[i] = v;
  m->n++;
}
static void map_grow(Map *m) {
  Map o = *m;
  m->cap = o.cap * 2;
  m->n = 0;
  m->k = calloc(m->cap, sizeof *m->k);
  m->v = calloc(m->cap, sizeof *m->v);
  for (unsigned i = 0; i < o.cap; i++)
    if (o.k[i]) {
      unsigned j = hs(o.k[i]) & (m->cap - 1);
      while (m->k[j])
        j = (j + 1) & (m->cap - 1);
      m->k[j] = o.k[i];
      m->v[j] = o.v[i];
      m->n++;
    }
  free(o.k);
  free(o.v);
}
static void set_of(Map *m, const cJSON *arr) {
  const cJSON *e;
  if (cJSON_IsArray(arr))
    cJSON_ArrayForEach(e, arr)
      if (cJSON_IsString(e) && e->valuestring)
        map_put(m, e->valuestring, (void *)e);
}

/* ---- item helpers ---------------------------------------------------------------------------- */
typedef struct {
  const NmIn *in;
  NmOut *out;
  Map items, chg;
  int cap;
} Cx;
static void mark(Cx *c, cJSON *it) {
  const char *id = js_str(it, "_id", NULL);
  if (!id || map_get(&c->chg, id))
    return;
  map_put(&c->chg, id, it);
  if (c->out->nChanged == c->cap) {
    int nc = c->cap ? c->cap * 2 : 256;
    cJSON **n = realloc(c->out->changed, sizeof *n * (size_t)nc);
    if (!n)
      return;
    c->out->changed = n;
    c->cap = nc;
  }
  c->out->changed[c->out->nChanged++] = it;
}
static void set_s(cJSON *o, const char *k, const char *v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddStringToObject(o, k, v ? v : "");
}
static void set_n(cJSON *o, const char *k, double v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddNumberToObject(o, k, v);
}
static void set_b(cJSON *o, const char *k, int v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddBoolToObject(o, k, v);
}
static cJSON *state_of(cJSON *it) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
  if (!s) {
    s = cJSON_CreateObject();
    cJSON_AddItemToObject(it, "state", s);
  }
  return s;
}
static double item_mtime(const cJSON *it) {
  return t_of(it, "_mtime");
}
/* When a title was last changed here, as lib_change_ms counts it (nvAt), and the notes of what the viewer did: nvSaved,
   put in the Library (below 0: taken out); state.nvMine, a mark set (below 0: taken off). A title last changed by an
   older version has none of them: its _mtime then */
static double changed_at(const cJSON *it) {
  const cJSON *v = fld(it, "nvAt");
  return cJSON_IsNumber(v) ? v->valuedouble : item_mtime(it);
}
static int old_change(const cJSON *it, double last) {
  return !fld(it, "nvAt") && item_mtime(it) > last;
}
static double mine_at(const cJSON *s, int isEp, int se, int ep) {
  char k[24] = "film";
  if (isEp)
    snprintf(k, sizeof k, "%d:%d", se, ep);
  return js_num(js_obj(s, "nvMine"), k, 0);
}
/* a title this device did not have: kept out of the Library (removed + temp) until a row says it was saved */
static cJSON *ensure_item(Cx *c, const char *id, const char *type, const char *name) {
  cJSON *l = map_get(&c->items, id);
  if (l)
    return l;
  char iso[40];
  nm_ms_iso(c->in->now, iso, sizeof iso);
  l = cJSON_CreateObject();
  cJSON_AddStringToObject(l, "_id", id);
  cJSON_AddStringToObject(l, "name", name ? name : "");
  cJSON_AddStringToObject(l, "type", type && *type ? type : "movie");
  cJSON_AddStringToObject(l, "poster", "");
  cJSON_AddStringToObject(l, "posterShape", "poster");
  cJSON_AddStringToObject(l, "background", "");
  cJSON_AddStringToObject(l, "logo", "");
  cJSON_AddStringToObject(l, "year", "");
  cJSON_AddBoolToObject(l, "removed", 1);
  cJSON_AddBoolToObject(l, "temp", 1);
  cJSON_AddStringToObject(l, "_ctime", iso);
  cJSON_AddStringToObject(l, "_mtime", "1970-01-01T00:00:00.000Z");
  cJSON *s = cJSON_AddObjectToObject(l, "state");
  cJSON_AddStringToObject(s, "lastWatched", "1970-01-01T00:00:00.000Z");
  cJSON_AddNumberToObject(s, "timeOffset", 0);
  cJSON_AddNumberToObject(s, "duration", 0);
  cJSON_AddNumberToObject(s, "timesWatched", 0);
  cJSON_AddStringToObject(s, "video_id", "");
  cJSON_AddStringToObject(s, "watched", "");
  cJSON_AddItemToObject(c->in->lib, id, l);
  map_put(&c->items, js_str(l, "_id", ""), l);
  mark(c, l);
  return l;
}
/* "tt123:2:5" -> season 2, episode 5 (EPID_SEASON); an anime id, "kitsu:7442:5", is season 1 (EPID_ANIME) */
static int vid_se(const char *vid, int *se, int *ep) {
  long s, e;
  int kind = epid_read(vid, &s, &e);
  if (!kind)
    return 0;
  *se = clamp_int((double)s);
  *ep = clamp_int((double)e);
  return kind;
}
static int eps_has(const cJSON *s, int se, int ep) {
  char k[24];
  snprintf(k, sizeof k, "%d:%d", se, ep);
  const cJSON *a = js_arr(s, "nvEps"), *e;
  if (a)
    cJSON_ArrayForEach(e, a)
      if (cJSON_IsString(e) && !strcmp(e->valuestring, k))
        return 1;
  return 0;
}
static void eps_set(cJSON *s, int se, int ep, int on) {
  char k[24];
  snprintf(k, sizeof k, "%d:%d", se, ep);
  cJSON *a = cJSON_GetObjectItemCaseSensitive(s, "nvEps");
  if (!cJSON_IsArray(a)) {
    cJSON_DeleteItemFromObjectCaseSensitive(s, "nvEps");
    a = cJSON_AddArrayToObject(s, "nvEps");
  }
  int i = 0;
  cJSON *e;
  cJSON_ArrayForEach(e, a) {
    if (cJSON_IsString(e) && !strcmp(e->valuestring, k)) {
      if (!on)
        cJSON_DeleteItemFromArray(a, i);
      return;
    }
    i++;
  }
  if (on)
    cJSON_AddItemToArray(a, cJSON_CreateString(k));
}
static char *body_of(cJSON *p) {
  char *s = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  return s;
}
static cJSON *params(const NmIn *in) {
  cJSON *p = cJSON_CreateObject();
  cJSON_AddNumberToObject(p, "p_profile_id", in->profile);
  return p;
}
static const char *row_str2(const cJSON *r, const char *a, const char *b) {
  return js_str(r, a, js_str(r, b, ""));
}

static cJSON *params_as_client(const NmIn *in) {
  cJSON *p = params(in);
  cJSON_AddStringToObject(p, "p_origin_client_id", in->client ? in->client : "");
  return p;
}

/* a channel's id can be a whole address (addons.h). One longer than this is not sent while Nuvio does not have it: rows
   go as one list, which a server that refuses such a key would refuse whole */
#define NM_SENT 240
/* ---- the Library: saved titles --------------------------------------------------------------- */
static void str_or_null(cJSON *o, const char *k, const char *v) {
  if (*v)
    cJSON_AddStringToObject(o, k, v);
  else
    cJSON_AddNullToObject(o, k);
}
static const char *theirs_or_ours(const char *theirs, const char *ours, int *news) {
  if (*theirs || !*ours)
    return theirs;
  *news = 1;
  return ours;
}
static int label_ok(const char *s) { /* a year or a date: text, not the control bytes some rows carry */
  for (; *s; s++)
    if ((unsigned char)*s < 0x20 || *s == 0x7f)
      return 0;
  return 1;
}
static int rating_ok(const cJSON *v) {
  return cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble <= 10;
}
/* the rows as request bodies of NM_LIB_BATCH each (the rows leave the array) */
static char **batches(const NmIn *in, const char *key, cJSON *rows, int *count) {
  int n = (cJSON_GetArraySize(rows) + NM_LIB_BATCH - 1) / NM_LIB_BATCH;
  char **out = n ? calloc((size_t)n, sizeof *out) : NULL;
  if (!out)
    return NULL;
  for (int b = 0; b < n; b++) {
    cJSON *part = cJSON_CreateArray(), *p = params_as_client(in);
    for (int i = 0; i < NM_LIB_BATCH && rows->child; i++)
      cJSON_AddItemToArray(part, cJSON_DetachItemViaPointer(rows, rows->child));
    cJSON_AddItemToObject(p, key, part);
    out[b] = body_of(p);
  }
  *count = n;
  return out;
}
/* what was taken back in Nuvio's own app: noted for WeTrakr (core/wetrakr_lib.c, "undo" and "taken") */
static cJSON *undone_note(Cx *c, cJSON *l) {
  cJSON *t = cJSON_GetObjectItemCaseSensitive(l, "_wetrakrTell");
  if (!t)
    t = cJSON_AddObjectToObject(l, "_wetrakrTell");
  set_n(t, "at", c->in->now);
  cJSON_DeleteItemFromObjectCaseSensitive(t, "settled");
  c->out->nTold++;
  return t;
}
static void unmark_note(Cx *c, cJSON *l, const cJSON *s, int isEp, int se, int ep) {
  char k[48] = "movie";
  if (isEp)
    snprintf(k, sizeof k, "episode:%d:%d", se, ep);
  const cJSON *ids = fld(fld(fld(s, "wetrakrOwnership"), k), "play_ids");
  int here = isEp ? eps_has(s, se, ep) : js_num(s, "timesWatched", 0) > 0;
  /* (a film with a place in it is being watched again) */
  if (!c->in->tell || c->in->last <= 0 || !here || (isEp && !cJSON_GetArraySize(ids)) ||
      (!isEp && js_num(s, "timeOffset", 0) > 0))
    return;
  cJSON *t = undone_note(c, l), *undo = cJSON_GetObjectItemCaseSensitive(t, "undo");
  if (!undo)
    undo = cJSON_AddObjectToObject(t, "undo");
  cJSON_DeleteItemFromObjectCaseSensitive(undo, k);
  cJSON_AddItemToObject(undo, k, ids ? cJSON_Duplicate(ids, 1) : cJSON_CreateArray()); /* (a film: its plays may be kept
                                                                                          under its other id) */
  if (!isEp)
    set_n(t, "upto", c->in->last);
  if (!isEp)
    cJSON_DeleteItemFromObjectCaseSensitive(t, "film");
}
static void type_key(const char *id, const char *type, char *out, size_t cap) {
  snprintf(out, cap, "%s\t%s", type, id);
}
static void merge_lib(Cx *c, Map *remote, Map *prevIds, Map *prevLocalIds) {
  const NmIn *in = c->in;
  NmOut *o = c->out;
  const cJSON *row;
  cJSON *it;
  double last = in->last;
  int first = last <= 0;
  cJSON_ArrayForEach(row, in->rLib) {
    const char *id = js_str(row, "content_id", NULL);
    if (!id || !*id)
      continue;
    cJSON *l = map_get(&c->items, id);
    if (l && js_bool(l, "removed", 0) &&
        (-js_num(l, "nvSaved", 0) > last || ((!js_bool(l, "temp", 0) || js_bool(l, "_wetrakrUndone", 0)) &&
                                             map_get(prevLocalIds, id) && old_change(l, last))))
      continue; /* removed here since: stays removed (the push drops it) */
    if (!l)
      l = ensure_item(c, id, js_str(row, "content_type", "movie"), js_str(row, "name", ""));
    if (js_bool(l, "removed", 1) || js_bool(l, "temp", 1)) {
      if (in->tell && !first && !map_get(prevIds, id)) { /* saved there since: for WeTrakr's Planning, as tell_note */
        cJSON *t = cJSON_GetObjectItemCaseSensitive(l, "_wetrakrTell");
        if (!t)
          t = cJSON_AddObjectToObject(l, "_wetrakrTell");
        set_n(t, "at", in->now);
        set_n(t, "saved", in->now);
        o->nTold++;
      }
      set_b(l, "removed", 0);
      set_b(l, "temp", 0);
      cJSON_DeleteItemFromObjectCaseSensitive(l, "_wetrakrUndone");
      mark(c, l);
    }
    const char *k[3] = { "name", "poster", "background" };
    for (int i = 0; i < 3; i++) {
      const char *v = js_str(row, k[i], "");
      if (*v && !js_str(l, k[i], "")[0]) {
        set_s(l, k[i], v);
        mark(c, l);
      }
    }
    if (item_mtime(l) <= 0) {
      char iso[40];
      nm_ms_iso(t_of(row, "added_at"), iso, sizeof iso);
      set_s(l, "_mtime", iso);
      mark(c, l);
    }
  }
  if (!in->libCapped && !in->libShort)
    cJSON_ArrayForEach(it, in->lib) {
      const char *id = js_str(it, "_id", "");
      if (js_bool(it, "removed", 1) || js_bool(it, "temp", 0))
        continue;
      if (!map_get(remote, id) && map_get(prevIds, id) && js_num(it, "nvSaved", 0) <= last && !old_change(it, last)) {
        set_b(it, "removed", 1);
        if (in->tell)
          set_n(undone_note(c, it), "taken", 1);
        mark(c, it);
      }
    } /* removed on the phone */
  /* only what Nuvio does not have goes up: titles saved here, and details its row is without. What its row holds stays */
  cJSON *rows = cJSON_CreateArray(), *del = cJSON_CreateArray();
  int n = 0, nr = in->rLib ? cJSON_GetArraySize(in->rLib) : 0;
  /* A film and a series may have one id (TMDB numbers them apart). The Library here has one title per id: the account's
     row of the same type is that title's, and the other row is left alone */
  Map typed;
  cJSON *keys = cJSON_CreateArray(); /* (the map keeps the pointers) */
  char tk[300];
  map_init(&typed, (unsigned)nr + 1);
  cJSON_ArrayForEach(row, in->rLib) {
    type_key(js_str(row, "content_id", ""), js_str(row, "content_type", "movie"), tk, sizeof tk);
    if (map_get(&typed, tk))
      continue;
    cJSON *k = cJSON_CreateString(tk);
    cJSON_AddItemToArray(keys, k);
    map_put(&typed, k->valuestring, (void *)row);
  }
  cJSON_ArrayForEach(it, in->lib) {
    const char *id = js_str(it, "_id", ""), *type = js_str(it, "type", "movie");
    /* ("other" is not saved to the account from here, but the account's own stay in it) */
    if (js_bool(it, "removed", 1) || js_bool(it, "temp", 0) || (!strcmp(type, "other") && !map_get(remote, id)))
      continue;
    n++;
    cJSON_AddItemToArray(o->libLocalIds, cJSON_CreateString(id));
    type_key(id, type, tk, sizeof tk);
    const cJSON *src = map_get(&typed, tk);
    if (!src && map_get(remote, id))
      continue; /* (there under another type alone: that row is the account's, not this title under its name) */
    if (!src && (strlen(id) > NM_SENT || (in->libShort && map_get(prevIds, id))))
      continue;
    cJSON *r = cJSON_CreateObject();
    int news = !src;
    double added = src ? t_of(src, "added_at") : 0;
    if (!added)
      added = t_of(it, "_ctime");
    if (!added)
      added = in->now;
    cJSON_AddStringToObject(r, "content_id", id);
    cJSON_AddStringToObject(r, "content_type", js_str(it, "type", "movie"));
    cJSON_AddStringToObject(r, "name", js_str(it, "name", ""));
    str_or_null(r, "poster", js_str(it, "poster", ""));
    cJSON_AddStringToObject(r, "poster_shape", src ? js_str(src, "poster_shape", "POSTER") : "POSTER");
    str_or_null(r, "background", js_str(it, "background", ""));
    cJSON_AddStringToObject(r, "description",
                            theirs_or_ours(js_str(src, "description", ""), js_str(it, "description", ""), &news));
    const char *rel = js_str(src, "release_info", ""), *yr = js_str(it, "year", "");
    cJSON_AddStringToObject(r, "release_info", theirs_or_ours(label_ok(rel) ? rel : "", label_ok(yr) ? yr : "", &news));
    const cJSON *ir = fld(src, "imdb_rating"), *mine = fld(it, "imdbRating");
    if (!rating_ok(ir) && rating_ok(mine)) {
      ir = mine;
      news = 1;
    }
    if (rating_ok(ir))
      cJSON_AddNumberToObject(r, "imdb_rating", ir->valuedouble);
    else
      cJSON_AddNullToObject(r, "imdb_rating");
    const cJSON *gn = fld(src, "genres"), *gm = fld(it, "genres");
    if (!cJSON_GetArraySize(gn) && cJSON_GetArraySize(gm)) {
      gn = gm;
      news = 1;
    }
    cJSON_AddItemToObject(r, "genres", cJSON_IsArray(gn) ? cJSON_Duplicate(gn, 1) : cJSON_CreateArray());
    str_or_null(r, "addon_base_url",
                theirs_or_ours(js_str(src, "addon_base_url", ""), js_str(it, "addonBaseUrl", ""), &news));
    cJSON_AddNumberToObject(r, "added_at", added);
    if (news)
      cJSON_AddItemToArray(rows, r);
    else
      cJSON_Delete(r);
  }
  /* and what was removed here goes there too, by name: rows that are not sent stay as they are */
  cJSON_ArrayForEach(row, in->rLib) {
    const char *id = js_str(row, "content_id", NULL);
    cJSON *l = id && *id ? map_get(&c->items, id) : NULL;
    if (!l || !js_bool(l, "removed", 0))
      continue;
    /* (both rows of an id two titles have: the one left would bring the title back here) */
    const char *rt = js_str(row, "content_type", js_str(l, "type", "movie"));
    cJSON *k = cJSON_CreateObject();
    cJSON_AddStringToObject(k, "content_id", id);
    cJSON_AddStringToObject(k, "content_type", rt);
    cJSON_AddItemToArray(del, k);
    /* until the row is gone there: a request that failed must not read as "saved on the phone" at the next sync */
    cJSON_AddItemToArray(o->libLocalIds, cJSON_CreateString(id));
  }
  map_free(&typed);
  cJSON_Delete(keys);
  /* a library here much shorter than what came down is a fault on this side, never a user's few removals (an import
     from WeTrakr taken back is many at once, and each says so) */
  int undone = 0;
  cJSON_ArrayForEach(it, in->lib) undone += js_bool(it, "removed", 1) && js_bool(it, "_wetrakrUndone", 0);
  if (nr > 10 && n + undone < nr / 2)
    o->refusedShrink = 1;
  if (!in->libCapped && !o->refusedShrink) {
    o->nLib = cJSON_GetArraySize(rows);
    o->nLibDel = cJSON_GetArraySize(del);
    o->pushLib = batches(in, "p_items", rows, &o->nPushLib);
    o->delLib = batches(in, "p_keys", del, &o->nDelLib);
  }
  cJSON_Delete(rows);
  cJSON_Delete(del);
}

/* ---- watch progress: the newest row of each title decides where it stands here ------------------ */
static double prog_t(const cJSON *r) {
  double t = t_of(r, "last_watched");
  return t ? t : t_of(r, "updated_at");
}
static void prog_key(const char *id, int isEp, int se, int ep, char *out, size_t cap) {
  if (isEp)
    snprintf(out, cap, "%s_s%de%d", id, se, ep);
  else
    snprintf(out, cap, "%s", id);
}
/* A place that was at Nuvio and has no row there any more was taken out of Continue Watching on another device: it goes
   here too. Not when many are missing at once, which looks like a list that was emptied, nor when the list may be cut
 */
#define GONE_MAX 5
#define PROG_WHOLE 900
static int prog_missing(const Cx *c, const Map *there, const cJSON *it) {
  const cJSON *s = fld(it, "state"), *sent = fld(s, "nvPlayed");
  double off = js_num(s, "timeOffset", 0), dur = js_num(s, "duration", 0);
  return off > 0 && dur >= 60000 && off < dur * 0.9 && cJSON_IsNumber(sent) && sent->valuedouble <= c->in->last &&
         *js_str(s, "video_id", "") && !map_get(there, js_str(it, "_id", ""));
}
static void prog_gone(Cx *c, const Map *there) {
  cJSON *it;
  int n = 0, rows = cJSON_GetArraySize(c->in->rProg);
  if (c->in->last <= 0 || !rows || rows >= PROG_WHOLE)
    return;
  cJSON_ArrayForEach(it, c->in->lib)
    n += prog_missing(c, there, it);
  if (!n)
    return;
  fprintf(stderr, "[nuvio] places that are no longer in the account: %d%s\n", n, n > GONE_MAX ? ", kept here" : "");
  if (n > GONE_MAX)
    return;
  cJSON_ArrayForEach(it, c->in->lib) {
    if (!prog_missing(c, there, it))
      continue;
    cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
    int se = 0, ep = 0;
    set_n(s, "timeOffset", 0);
    if (!(vid_se(js_str(s, "video_id", ""), &se, &ep) && eps_has(s, se, ep))) /* (watched: its next one may show) */
      set_n(s, "cwOff", c->in->now);
    mark(c, it);
  }
}
/* Rows nobody needs, which Nuvio's own app goes on showing: of a title taken out of Continue Watching, every one it had
   then, and of an episode or a film marked watched since it stood there. One that is nearly through is not shown */
static void prog_stale(Cx *c, const cJSON *rows, Map *byKey, cJSON *del) {
  cJSON *row;
  Map seen;
  int off = 0, done = 0;
  map_init(&seen, c->in->rWat ? (unsigned)cJSON_GetArraySize(c->in->rWat) : 8);
  cJSON *keys = cJSON_CreateArray(); /* (the map holds their text) */
  const cJSON *w;
  char key[260];
  cJSON_ArrayForEach(w, c->in->rWat) {
    const cJSON *se = fld(w, "season"), *ep = fld(w, "episode");
    prog_key(js_str(w, "content_id", ""), cJSON_IsNumber(se) && cJSON_IsNumber(ep), clamp_int(js_num(w, "season", 0)),
             clamp_int(js_num(w, "episode", 0)), key, sizeof key);
    const cJSON *had = map_get(&seen, key);
    if (had && t_of(had, "watched_at") >= t_of(w, "watched_at"))
      continue;
    cJSON *k = cJSON_CreateString(key);
    cJSON_AddItemToArray(keys, k);
    if (k)
      map_put(&seen, k->valuestring, (void *)w);
  }
  cJSON_ArrayForEach(row, rows) {
    const char *pk = js_str(row, "progress_key", ""), *id = js_str(row, "content_id", "");
    const cJSON *rs = fld(row, "season"), *re = fld(row, "episode");
    const cJSON *l = map_get(&c->items, id), *s = l ? fld(l, "state") : NULL;
    int isEp = cJSON_IsNumber(rs) && cJSON_IsNumber(re), se = clamp_int(js_num(row, "season", 0)),
        ep = clamp_int(js_num(row, "episode", 0));
    double t = prog_t(row), lt = t_of(s, "lastWatched"), pos = js_num(row, "position_ms", js_num(row, "position", 0)),
           dur = js_num(row, "duration_ms", js_num(row, "duration", 0));
    if (map_get(byKey, pk) != row)
      continue; /* (going already) */
    int out = s && js_num(s, "cwOff", 0) >= lt && lt > 0 && js_num(s, "timeOffset", 0) <= 0 && t <= lt + 1000;
    if (!out) {
      prog_key(id, isEp, se, ep, key, sizeof key);
      w = map_get(&seen, key);
      if (!w || t_of(w, "watched_at") <= t || (dur > 0 && pos >= dur * 0.9) ||
          (s && mine_at(s, isEp, se, ep) < -c->in->last))
        continue;
      done++;
    } else
      off++;
    map_put(byKey, pk, NULL);
    cJSON_AddItemToArray(del, cJSON_CreateString(pk));
  }
  if (off || done)
    fprintf(stderr,
            "[nuvio] places taken out of the account: %d of titles removed from Continue Watching, %d watched since\n",
            off, done);
  map_free(&seen);
  cJSON_Delete(keys);
}
static void merge_prog(Cx *c) {
  const NmIn *in = c->in;
  NmOut *o = c->out;
  const cJSON *row;
  cJSON *it;
  double last = in->last;
  Map newest;
  map_init(&newest, in->rProg ? (unsigned)cJSON_GetArraySize(in->rProg) : 8);
  cJSON_ArrayForEach(row, in->rProg) {
    const char *id = js_str(row, "content_id", NULL);
    if (!id || !*id)
      continue;
    const cJSON *b = map_get(&newest, id);
    if (!b || prog_t(row) > prog_t(b))
      map_put(&newest, id, (void *)row);
  }
  cJSON_ArrayForEach(row, in->rProg) {
    const char *id = js_str(row, "content_id", NULL);
    if (!id || !*id || map_get(&newest, id) != row)
      continue;
    double t = prog_t(row);
    cJSON *l = ensure_item(c, id, js_str(row, "content_type", "movie"), NULL);
    cJSON *s = state_of(l);
    if (t <= t_of(s, "lastWatched") + 1000)
      continue; /* this device is as new or newer */
    const char *vid = js_str(row, "video_id", "");
    char v[200];
    if (!strncmp(vid, EP_PREFIX, strlen(EP_PREFIX)))
      snprintf(v, sizeof v, "%s:%s", id, vid + strlen(EP_PREFIX));
    else if (*vid)
      snprintf(v, sizeof v, "%s", vid);
    else if (cJSON_IsNumber(fld(row, "season")))
      snprintf(v, sizeof v, "%s:%d:%d", id, clamp_int(js_num(row, "season", 0)), clamp_int(js_num(row, "episode", 0)));
    else
      snprintf(v, sizeof v, "%s", id);
    double pos = js_num(row, "position_ms", js_num(row, "position", 0)),
           dur = js_num(row, "duration_ms", js_num(row, "duration", 0));
    char iso[40];
    nm_ms_iso(t, iso, sizeof iso);
    set_s(s, "video_id", v);
    set_n(s, "timeOffset", pos);
    set_n(s, "duration", dur);
    set_s(s, "lastWatched", iso);
    set_n(s, "nvPlayed", 1); /* (not played here: nothing to send) */
    if (item_mtime(l) < t)
      set_s(l, "_mtime", iso);
    mark(c, l);
  }
  prog_gone(c, &newest);
  map_free(&newest);
  /* marked as watched elsewhere since it was played here: the place it stands at is done with, as it is there */
  cJSON_ArrayForEach(row, in->rWat) {
    cJSON *l = map_get(&c->items, js_str(row, "content_id", ""));
    cJSON *s = l ? cJSON_GetObjectItemCaseSensitive(l, "state") : NULL;
    if (!s || js_num(s, "timeOffset", 0) <= 0 || t_of(row, "watched_at") <= t_of(s, "lastWatched"))
      continue;
    const char *id = js_str(l, "_id", ""), *vid = js_str(s, "video_id", "");
    const cJSON *rs = fld(row, "season"), *re = fld(row, "episode");
    int se = 0, ep = 0, isEp = *vid && strcmp(vid, id) ? vid_se(vid, &se, &ep) : EPID_NONE;
    int rowEp = cJSON_IsNumber(rs) && cJSON_IsNumber(re);
    if (rowEp ? !isEp || clamp_int(rs->valuedouble) != se || clamp_int(re->valuedouble) != ep || eps_has(s, se, ep)
              : isEp || js_num(s, "timesWatched", 0) > 0)
      continue; /* another video, or a mark this device has: a place after it is a second viewing */
    if (mine_at(s, rowEp, se, ep) < -in->last)
      continue; /* (taken off here) */
    set_n(s, "timeOffset", 0);
    mark(c, l);
  }
  /* only what this device watched since goes up (a finished one's row is deleted). Nuvio keeps the rows a push leaves
     out, and one at 90% or more marks its title watched: another's, sent back, would undo an "unwatched" made since */
  cJSON *theirs = cJSON_CreateArray(), *up = cJSON_CreateArray(), *del = cJSON_CreateArray();
  Map byKey;
  map_init(&byKey, in->rProg ? (unsigned)cJSON_GetArraySize(in->rProg) + 16 : 16);
  cJSON_ArrayForEach(row, in->rProg) {
    cJSON *e = cJSON_Duplicate(row, 1);
    cJSON_AddItemToArray(theirs, e);
    const char *pk = js_str(e, "progress_key", NULL);
    if (!pk) {
      char key[260];
      const char *id = js_str(e, "content_id", "");
      const cJSON *se = fld(e, "season"), *ep = fld(e, "episode");
      prog_key(id, cJSON_IsNumber(se) && cJSON_IsNumber(ep), clamp_int(js_num(e, "season", 0)),
               clamp_int(js_num(e, "episode", 0)), key, sizeof key);
      cJSON_AddStringToObject(e, "progress_key", key);
      pk = js_str(e, "progress_key", "");
    }
    map_put(&byKey, pk, e);
  }
  prog_stale(c, theirs, &byKey, del);
  cJSON_ArrayForEach(it, in->lib) {
    cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
    if (!s)
      continue;
    const char *id = js_str(it, "_id", ""), *vid = js_str(s, "video_id", "");
    double lt = t_of(s, "lastWatched");
    if (js_num(s, "nvPlayed", lt) <= last || !*vid)
      continue;
    int se = 0, ep = 0, isEp = strcmp(vid, id) ? vid_se(vid, &se, &ep) : EPID_NONE;
    char key[260];
    prog_key(id, isEp, se, ep, key, sizeof key);
    double off = js_num(s, "timeOffset", 0), dur = js_num(s, "duration", 0);
    cJSON *ex = map_get(&byKey, key);
    if (ex) {
      double et = t_of(ex, "last_watched"), eu = t_of(ex, "updated_at");
      /* a finished one: an app that sends its whole list again makes the row new, not what was watched */
      if ((off <= 0 ? prog_t(ex) : et > eu ? et : eu) + 1000 >= lt)
        continue;
    } /* Nuvio has it as new already (either of its times) */
    if (isEp == EPID_ANIME) { /* a row sent before with the title's own number as its season: it goes */
      char old[260];
      prog_key(id, 1, clamp_int(strtod(strchr(vid, ':') + 1, NULL)), ep, old, sizeof old);
      cJSON *was = strcmp(old, key) ? map_get(&byKey, old) : NULL;
      if (was) {
        map_put(&byKey, js_str(was, "progress_key", ""), NULL);
        cJSON_AddItemToArray(del, cJSON_CreateString(old));
      }
    }
    if (off <= 0) {
      if (ex) {
        map_put(&byKey, js_str(ex, "progress_key", ""), NULL);
        cJSON_AddItemToArray(del, cJSON_CreateString(key));
      }
      continue;
    }
    if (dur > 0 && dur < 60000)
      continue; /* (clips and trailers stay here) */
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "content_id", id);
    cJSON_AddStringToObject(r, "content_type", js_str(it, "type", "movie"));
    cJSON_AddStringToObject(r, "video_id", vid);
    if (isEp) {
      cJSON_AddNumberToObject(r, "season", se);
      cJSON_AddNumberToObject(r, "episode", ep);
    } else {
      cJSON_AddNullToObject(r, "season");
      cJSON_AddNullToObject(r, "episode");
    }
    cJSON_AddNumberToObject(r, "position", (double)clamp_ll(off));
    cJSON_AddNumberToObject(r, "duration", (double)clamp_ll(dur));
    cJSON_AddNumberToObject(r, "last_watched", lt);
    cJSON_AddStringToObject(r, "progress_key", key);
    cJSON_AddItemToArray(up, r);
    map_put(&byKey, js_str(r, "progress_key", ""), r);
  }
  map_free(&byKey);
  cJSON_Delete(theirs); /* (the map held their keys' text) */
  if (cJSON_GetArraySize(del)) {
    cJSON *p = params(in);
    cJSON_AddItemToObject(p, "p_keys", del);
    cJSON_AddStringToObject(p, "p_origin_client_id", in->client ? in->client : "");
    o->delProg = body_of(p);
  } else
    cJSON_Delete(del);
  int n = cJSON_GetArraySize(up);
  if (n) {
    cJSON *p = params_as_client(in);
    cJSON_AddItemToObject(p, "p_entries", up);
    o->pushProg = body_of(p);
    o->nProg = n;
  } else
    cJSON_Delete(up);
}

/* ---- watched: movies by timesWatched, episodes by state.nvEps ("S:E") ---------------------------- */
static void w_row(cJSON *rows, const char *id, const char *type, const char *title, int isEp, int se, int ep,
                  double at) {
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "content_id", id);
  cJSON_AddStringToObject(r, "content_type", type);
  cJSON_AddStringToObject(r, "title", title);
  if (isEp) {
    cJSON_AddNumberToObject(r, "season", se);
    cJSON_AddNumberToObject(r, "episode", ep);
  } else {
    cJSON_AddNullToObject(r, "season");
    cJSON_AddNullToObject(r, "episode");
  }
  cJSON_AddNumberToObject(r, "watched_at", at);
  cJSON_AddItemToArray(rows, r);
}
static void w_key(char *out, size_t cap, const char *id, int isEp, int se, int ep) {
  if (isEp)
    snprintf(out, cap, "%s|%d|%d", id, se, ep);
  else
    snprintf(out, cap, "%s", id);
}
static void w_keep(cJSON *keys, Map *seen, const char *key) {
  cJSON *e = cJSON_CreateString(key);
  cJSON_AddItemToArray(keys, e);
  map_put(seen, e->valuestring, e);
}
/* when WeTrakr has this episode watched, or the day it aired where WeTrakr does not know when (core/wetrakr_lib.c keeps
   both), 0 with neither. madeUp: the day it aired, when the other is known by now */
static double wt_at(const cJSON *s, int se, int ep, double now, double *madeUp) {
  char k[48];
  snprintf(k, sizeof k, "episode:%d:%d", se, ep);
  const cJSON *own = fld(fld(s, "wetrakrOwnership"), k);
  double at = js_num(own, "at", 0), aired = js_num(own, "aired", 0);
  if (madeUp)
    *madeUp = at > 0 && at != aired ? aired : 0;
  if (at <= 0)
    at = aired;
  return at > now ? now : at;
}
static int cmp_dbl(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}
/* the dates Origin made up: episodes used to go up with the time of the sync, a whole second, the same for all of one
   sync. (NULL: none, or no memory) */
static double *sync_stamps(const cJSON *rows, int *count) {
  int n = 0, m = 0, k = 0;
  const cJSON *r;
  double *v = malloc((size_t)(cJSON_GetArraySize(rows) + 1) * sizeof *v);
  *count = 0;
  if (!v)
    return NULL;
  cJSON_ArrayForEach(r, rows) {
    double t = t_of(r, "watched_at");
    if (t > 0 && fmod(t, 1000) == 0 && cJSON_IsNumber(fld(r, "episode")))
      v[n++] = t;
  }
  qsort(v, (size_t)n, sizeof *v, cmp_dbl);
  for (int i = 0; i < n; i = m) {
    for (m = i + 1; m < n && v[m] == v[i]; m++)
      ;
    if (m - i > 1)
      v[k++] = v[i];
  }
  *count = k;
  return v;
}
/* a mark made on another device: WeTrakr may not have it (core/wetrakr_lib.c looks, and has the note's fields) */
static void tell_note(Cx *c, cJSON *l, const cJSON *s, int isEp, int se, int ep, double at) {
  if (!c->in->tell || c->in->last <= 0) /* (a first sync brings what is old) */
    return;
  cJSON *t = cJSON_GetObjectItemCaseSensitive(l, "_wetrakrTell"), *eps;
  if (!t)
    t = cJSON_AddObjectToObject(l, "_wetrakrTell");
  if (at <= 0 || at > c->in->now)
    at = c->in->now;
  set_n(t, "at", c->in->now);
  if (isEp) {
    char k[32];
    snprintf(k, sizeof k, "%d:%d", se, ep);
    eps = cJSON_GetObjectItemCaseSensitive(t, "eps");
    if (!eps)
      eps = cJSON_AddObjectToObject(t, "eps");
    set_n(eps, k, at);
  } else {
    const cJSON *own = fld(fld(s, "wetrakrOwnership"), "movie");
    set_n(t, "film", at);
    set_n(t, "had", cJSON_GetArraySize(fld(own, "play_ids")) + js_num(own, "unmapped", 0));
    set_n(t, "gone", js_num(own, "gone", 0));
  }
  c->out->nTold++;
}
static void merge_watched(Cx *c, Map *prevW, Map *prevSent) {
  const NmIn *in = c->in;
  NmOut *o = c->out;
  const cJSON *row;
  cJSON *it;
  double last = in->last;
  char key[260];
  Map seen, dels;
  map_init(&seen, in->rWat ? (unsigned)cJSON_GetArraySize(in->rWat) + 64 : 64);
  map_init(&dels, 16);
  cJSON *rows = cJSON_CreateArray(), *del = cJSON_CreateArray(), *delNames = cJSON_CreateArray();
  int nStamps = 0;
  double *stamps = sync_stamps(in->rWat, &nStamps);
  cJSON_ArrayForEach(row, in->rWat) {
    const char *id = js_str(row, "content_id", NULL);
    if (!id || !*id)
      continue;
    const cJSON *se = fld(row, "season"), *ep = fld(row, "episode");
    int isEp = cJSON_IsNumber(se) && cJSON_IsNumber(ep), sn = isEp ? clamp_int(se->valuedouble) : 0,
        en = isEp ? clamp_int(ep->valuedouble) : 0;
    w_key(key, sizeof key, id, isEp, sn, en);
    cJSON *l = map_get(&c->items, id);
    cJSON *s = l ? state_of(l) : NULL;
    int here = l && (isEp ? eps_has(s, sn, en) : js_num(s, "timesWatched", 0) > 0);
    if (!here && l && map_get(prevW, key) && -mine_at(s, isEp, sn, en) > last) { /* unwatched here since */
      cJSON *k = cJSON_CreateObject();
      cJSON_AddStringToObject(k, "content_id", id);
      if (isEp) {
        cJSON_AddNumberToObject(k, "season", sn);
        cJSON_AddNumberToObject(k, "episode", en);
      }
      cJSON_AddItemToArray(del, k);
      cJSON *nm = cJSON_CreateString(key);
      cJSON_AddItemToArray(delNames, nm);
      map_put(&dels, nm->valuestring, nm);
      continue;
    }
    if (!here) {
      l = ensure_item(c, id, js_str(row, "content_type", "movie"), row_str2(row, "title", "name"));
      s = state_of(l);
      if (isEp)
        eps_set(s, sn, en, 1);
      else
        set_n(s, "timesWatched", 1);
      tell_note(c, l, s, isEp, sn, en, t_of(row, "watched_at"));
      mark(c, l);
    }
    w_keep(o->wKeys, &seen, key);
    /* what Nuvio has stays as it is there, but for a made-up date where the real one is known */
    double madeUp = 0, at = t_of(row, "watched_at"), real = isEp ? wt_at(s, sn, en, in->now, &madeUp) : 0;
    if (real > 0 && ((madeUp > 0 && at == madeUp) ||
                     (at - real > 3600e3 && nStamps && bsearch(&at, stamps, (size_t)nStamps, sizeof at, cmp_dbl)))) {
      w_row(rows, id, js_str(row, "content_type", "series"), row_str2(row, "title", "name"), 1, sn, en, real);
      o->nDated++;
    }
  }
  free(stamps);
  /* removed on the phone since the last sync: unwatched here too */
  if (in->watShort) {
    const cJSON *k;
    cJSON_ArrayForEach(k, in->prevW)
      if (cJSON_IsString(k) && !map_get(&seen, k->valuestring) && !map_get(&dels, k->valuestring) &&
          !map_get(prevSent, k->valuestring)) /* (one that may never have been there goes up below) */
        w_keep(o->wKeys, &seen, k->valuestring);
  } else if (!in->watCapped && cJSON_IsArray(in->prevW)) {
    const cJSON *k;
    cJSON_ArrayForEach(k, in->prevW) {
      if (!cJSON_IsString(k) || map_get(&seen, k->valuestring) || map_get(&dels, k->valuestring))
        continue;
      char id[NM_SENT + 24]; /* (with its season and episode) */
      int se = 0, ep = 0;
      snprintf(id, sizeof id, "%s", k->valuestring);
      char *bar = strchr(id, '|');
      int isEp = bar && sscanf(bar, "|%d|%d", &se, &ep) == 2;
      if (bar)
        *bar = 0;
      cJSON *l = map_get(&c->items, id);
      if (!l || map_get(prevSent, k->valuestring) || (in->oldKeys ? changed_at(l) > last : old_change(l, last)))
        continue; /* (it may never have been there: it goes up below) */
      cJSON *s = state_of(l);
      if (mine_at(s, isEp, se, ep) > last)
        continue; /* watched again here */
      unmark_note(c, l, s, isEp, se, ep);
      if (isEp)
        eps_set(s, se, ep, 0);
      else
        set_n(s, "timesWatched", 0);
      mark(c, l);
    }
  }
  /* watched here and not on the phone */
  cJSON_ArrayForEach(it, in->lib) {
    cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
    if (!s)
      continue;
    cJSON *mine = cJSON_GetObjectItemCaseSensitive(s, "nvMine"), *next;
    for (cJSON *m = mine ? mine->child : NULL; m; m = next) { /* notes the account has taken since: they go */
      next = m->next;
      if (m->valuedouble <= last && m->valuedouble >= -last) {
        cJSON_Delete(cJSON_DetachItemViaPointer(mine, m));
        mark(c, it);
      }
    }
    const char *id = js_str(it, "_id", ""), *ty = js_str(it, "type", "movie");
    if (strcmp(ty, "series") && js_num(s, "timesWatched", 0) > 0 && strlen(id) <= NM_SENT && !map_get(&seen, id)) {
      double lw = t_of(s, "lastWatched");
      w_row(rows, id, ty, js_str(it, "name", ""), 0, 0, 0, lw ? lw : in->now);
      w_keep(o->wKeys, &seen, id);
      cJSON_AddItemToArray(o->wOn, cJSON_CreateString(id));
    }
    const cJSON *eps = js_arr(s, "nvEps"), *e;
    if (eps)
      cJSON_ArrayForEach(e, eps) {
        int se, ep;
        if (!cJSON_IsString(e) || sscanf(e->valuestring, "%d:%d", &se, &ep) != 2)
          continue;
        w_key(key, sizeof key, id, 1, se, ep);
        if (map_get(&seen, key))
          continue;
        double at = wt_at(s, se, ep, in->now, NULL), lw = t_of(s, "lastWatched");
        if (at <= 0) /* (a mark made here sets the title's date) */
          at = lw > 0 && lw < in->now ? lw : in->now;
        w_row(rows, id, "series", js_str(it, "name", ""), 1, se, ep, at);
        w_keep(o->wKeys, &seen, key);
        cJSON_AddItemToArray(o->wOn, cJSON_CreateString(key));
      }
  }
  if (cJSON_GetArraySize(del) && !in->watCapped) {
    cJSON *p = params_as_client(in);
    cJSON_AddItemToObject(p, "p_keys", del);
    o->delW = body_of(p);
  } else
    cJSON_Delete(del);
  o->wOff = delNames;
  map_free(&seen);
  map_free(&dels);
  int n = cJSON_GetArraySize(rows);
  if (n && !in->watCapped) {
    cJSON *p = params_as_client(in);
    cJSON_AddItemToObject(p, "p_items", rows);
    o->pushW = body_of(p);
    o->nW = n;
  } else
    cJSON_Delete(rows);
  if (in->watCapped) { /* nothing was sent, and a partial pull cannot confirm absence: the last whole list stays */
    o->nDated = 0;
    cJSON_Delete(o->wKeys);
    o->wKeys = cJSON_IsArray(in->prevW) ? cJSON_Duplicate(in->prevW, 1) : cJSON_CreateArray();
  }
}

void nm_merge(const NmIn *in, NmOut *o) {
  memset(o, 0, sizeof *o);
  o->libIds = cJSON_CreateArray();
  o->libLocalIds = cJSON_CreateArray();
  o->wKeys = cJSON_CreateArray();
  o->wOn = cJSON_CreateArray();
  Cx c;
  memset(&c, 0, sizeof c);
  c.in = in;
  c.out = o;
  unsigned nl = (unsigned)cJSON_GetArraySize(in->lib);
  map_init(&c.items, nl + 256);
  map_init(&c.chg, 256);
  cJSON *it;
  cJSON_ArrayForEach(it, in->lib) {
    const char *id = js_str(it, "_id", NULL);
    if (id)
      map_put(&c.items, id, it);
  }
  Map remote, prevIds, prevLocalIds, prevW, prevSent;
  const cJSON *row;
  map_init(&remote, in->rLib ? (unsigned)cJSON_GetArraySize(in->rLib) : 8);
  cJSON_ArrayForEach(row, in->rLib) {
    const char *id = js_str(row, "content_id", NULL);
    if (!id || !*id)
      continue;
    if (!map_get(&remote, id))
      cJSON_AddItemToArray(o->libIds, cJSON_CreateString(id));
    map_put(&remote, id, (void *)row);
  }
  if (in->libCapped || in->libShort) {
    cJSON_ArrayForEach(row, in->prevIds) {
      if (cJSON_IsString(row) && row->valuestring && *row->valuestring && !map_get(&remote, row->valuestring))
        cJSON_AddItemToArray(o->libIds, cJSON_CreateString(row->valuestring));
    }
  } /* A partial pull can confirm presence but cannot confirm absence. */
  map_init(&prevIds, in->prevIds ? (unsigned)cJSON_GetArraySize(in->prevIds) : 8);
  set_of(&prevIds, in->prevIds);
  const cJSON *localIds = in->prevLocalIds ? in->prevLocalIds : in->prevIds;
  map_init(&prevLocalIds, (unsigned)cJSON_GetArraySize(localIds));
  set_of(&prevLocalIds, localIds);
  map_init(&prevW, in->prevW ? (unsigned)cJSON_GetArraySize(in->prevW) : 8);
  set_of(&prevW, in->prevW);
  map_init(&prevSent, in->prevSent ? (unsigned)cJSON_GetArraySize(in->prevSent) : 8);
  set_of(&prevSent, in->prevSent);
  merge_lib(&c, &remote, &prevIds, &prevLocalIds);
  merge_prog(&c);
  merge_watched(&c, &prevW, &prevSent);
  if (in->libShort) /* (removed here, its row not seen: still to be told at the next sync) */
    cJSON_ArrayForEach(row, localIds) {
      const cJSON *l = cJSON_IsString(row) ? map_get(&c.items, row->valuestring) : NULL;
      if (l && js_bool(l, "removed", 0) && !map_get(&remote, row->valuestring))
        cJSON_AddItemToArray(o->libLocalIds, cJSON_CreateString(row->valuestring));
    }
  map_free(&remote);
  map_free(&prevIds);
  map_free(&prevLocalIds);
  map_free(&prevW);
  map_free(&prevSent);
  map_free(&c.items);
  map_free(&c.chg);
}
void nm_into_live(cJSON *live, const cJSON *merged, double since) {
  cJSON *s = state_of(live), *e, *next;
  const cJSON *ms = js_obj(merged, "state"), *eps = js_arr(ms, "nvEps"), *v;
  int se, ep;
  cJSON_ArrayForEach(v, eps)
    if (cJSON_IsString(v) && sscanf(v->valuestring, "%d:%d", &se, &ep) == 2 && !(-mine_at(s, 1, se, ep) > since))
      eps_set(s, se, ep, 1);
  cJSON *le = cJSON_GetObjectItemCaseSensitive(s, "nvEps");
  for (e = cJSON_IsArray(le) ? le->child : NULL; e; e = next) {
    next = e->next;
    if (cJSON_IsString(e) && sscanf(e->valuestring, "%d:%d", &se, &ep) == 2 && !eps_has(ms, se, ep) &&
        !(mine_at(s, 1, se, ep) > since))
      cJSON_Delete(cJSON_DetachItemViaPointer(le, e));
  }
  double film = mine_at(s, 0, 0, 0), times = js_num(ms, "timesWatched", 0);
  if (!(film > since || -film > since) && times != js_num(s, "timesWatched", 0))
    set_n(s, "timesWatched", times);
  double saved = js_num(live, "nvSaved", 0);
  int out = js_bool(merged, "removed", 1);
  if (!(saved > since || -saved > since) && out != js_bool(live, "removed", 1)) {
    set_b(live, "removed", out);
    if (!out)
      set_b(live, "temp", 0);
  }
}
/* the notes this merge made for WeTrakr (_wetrakrTell, "at" its time), but for what the viewer has settled here since
 */
void nm_tell_into_live(cJSON *live, const cJSON *merged, double since, double now) {
  const cJSON *t = fld(merged, "_wetrakrTell"), *s = fld(live, "state"), *e;
  if (!t || js_num(t, "at", 0) != now)
    return;
  cJSON *n = cJSON_GetObjectItemCaseSensitive(live, "_wetrakrTell");
  if (!n)
    n = cJSON_AddObjectToObject(live, "_wetrakrTell");
  int film = fabs(mine_at(s, 0, 0, 0)) > since, saved = fabs(js_num(live, "nvSaved", 0)) > since;
  cJSON_ArrayForEach(e, t) {
    const char *k = e->string;
    int list = !strcmp(k, "eps") || !strcmp(k, "undo");
    if (!strcmp(k, "settled") || ((!strcmp(k, "saved") || !strcmp(k, "taken")) && saved) ||
        ((!strcmp(k, "film") || !strcmp(k, "had") || !strcmp(k, "gone") || !strcmp(k, "upto")) && film))
      continue;
    if (!list) {
      cJSON_DeleteItemFromObjectCaseSensitive(n, k);
      cJSON_AddItemToObject(n, k, cJSON_Duplicate(e, 1));
      continue;
    }
    cJSON *to = cJSON_GetObjectItemCaseSensitive(n, k);
    if (!to)
      to = cJSON_AddObjectToObject(n, k);
    const cJSON *m;
    cJSON_ArrayForEach(m, e) {
      int se = 0, ep = 0, isEp = sscanf(m->string, *k == 'e' ? "%d:%d" : "episode:%d:%d", &se, &ep) == 2;
      if (isEp ? fabs(mine_at(s, 1, se, ep)) > since : film)
        continue;
      cJSON_DeleteItemFromObjectCaseSensitive(to, m->string);
      cJSON_AddItemToObject(to, m->string, cJSON_Duplicate(m, 1));
    }
  }
  if (fld(t, "undo") || fld(t, "taken")) /* (they are to be looked at again) */
    cJSON_DeleteItemFromObjectCaseSensitive(n, "settled");
}
static int drop_repeated(cJSON *rows) {
  int n = 0;
  Map ids;
  map_init(&ids, (unsigned)cJSON_GetArraySize(rows) + 8);
  for (cJSON *r = rows->child, *next; r; r = next) {
    next = r->next;
    const char *id = js_str(r, "id", "");
    if (!*id)
      continue;
    if (map_get(&ids, id)) {
      cJSON_Delete(cJSON_DetachItemViaPointer(rows, r));
      n++;
    } else
      map_put(&ids, id, r);
  }
  map_free(&ids);
  return n;
}
int nm_rows_from_pages(char **bodies, const int *kind, int nb, cJSON *rows[3], int again[3]) {
  int whole = 1;
  memset(again, 0, 3 * sizeof *again);
  for (int k = 0; k < 3; k++)
    if (!(rows[k] = cJSON_CreateArray()))
      whole = 0;
  for (int i = 0; i < nb; i++) {
    cJSON *t = whole ? cJSON_Parse(bodies[i]) : NULL;
    free(bodies[i]);
    bodies[i] = NULL;
    if (!cJSON_IsArray(t) || kind[i] < 0 || kind[i] > 2) {
      cJSON_Delete(t);
      whole = 0;
      continue;
    }
    cJSON *e;
    while ((e = t->child))
      cJSON_AddItemToArray(rows[kind[i]], cJSON_DetachItemViaPointer(t, e));
    cJSON_Delete(t);
  }
  for (int k = 0; whole && k < 3; k++)
    again[k] = drop_repeated(rows[k]);
  return whole;
}
void nm_out_free(NmOut *o) {
  free(o->changed);
  for (int i = 0; i < o->nPushLib; i++)
    free(o->pushLib[i]);
  for (int i = 0; i < o->nDelLib; i++)
    free(o->delLib[i]);
  free(o->pushLib);
  free(o->delLib);
  free(o->pushProg);
  free(o->delProg);
  free(o->pushW);
  free(o->delW);
  cJSON_Delete(o->libIds);
  cJSON_Delete(o->libLocalIds);
  cJSON_Delete(o->wKeys);
  cJSON_Delete(o->wOn);
  cJSON_Delete(o->wOff);
  memset(o, 0, sizeof *o);
}
