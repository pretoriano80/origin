#include "core/addons.h"
#include "core/stremio.h"
#include "core/json.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* as encodeURIComponent: what the addon SDK's router decodes */
void addon_urlenc(const char *s, char *out, size_t cap) {
  size_t o = 0;
  static const char *hex = "0123456789ABCDEF";
  if (!cap)
    return;
  for (; s && *s && o + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.!~*'()", c))
      out[o++] = (char)c;
    else {
      out[o++] = '%';
      out[o++] = hex[c >> 4];
      out[o++] = hex[c & 15];
    }
  }
  out[o] = 0;
}
/* ---- long addresses: the stand-in is "scheme://host" LONG_MARK and the address' hash in hex ---- */
#define LONG_MARK "/.long/"
#define LONG_MAX 64
static pthread_mutex_t longMu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  unsigned long long h;
  char *base;
} longs[LONG_MAX];
static int nextLong;
static void long_base(const char *u, size_t n, const char *q, char *out, size_t cap) {
  char *b = malloc(n + strlen(q) + 1);
  const char *host = strstr(u, "://");
  size_t hl = host ? (size_t)(host + 3 - u) + strcspn(host + 3, "/?#") : 0;
  if (!b || !hl || hl + sizeof LONG_MARK + 16 > cap) {
    free(b);
    snprintf(out, cap, "%s", "");
    return;
  }
  memcpy(b, u, n);
  strcpy(b + n, q);
  unsigned long long h = 14695981039346656037ull;
  for (const char *p = b; *p; p++)
    h = (h ^ (unsigned char)*p) * 1099511628211ull;
  snprintf(out, cap, "%.*s" LONG_MARK "%016llx", (int)hl, u, h);
  pthread_mutex_lock(&longMu);
  int i = 0;
  while (i < LONG_MAX && !(longs[i].base && longs[i].h == h))
    i++;
  if (i == LONG_MAX) {
    i = nextLong;
    nextLong = (nextLong + 1) % LONG_MAX;
    free(longs[i].base);
    longs[i].h = h;
    longs[i].base = b;
    b = NULL;
  }
  pthread_mutex_unlock(&longMu);
  free(b);
}
/* ---- long ids: the stand-in is the beginning of the id (addons go by its prefix), ID_MARK and its hash in hex ---- */
#define ID_MARK "~~"
#define ID_HEAD 44
#define ID_LONGEST 8192 /* an address longer than this is refused by servers */
#define IDS_MAX 16384 /* (a thousand channels in a category, and an id of a thousand letters each, is a real addon) */
#define IDS_BYTES (16u << 20)
static struct {
  unsigned long long h;
  char *id;
  int next; /* in its chain: the place + 1 */
} ids[IDS_MAX];
static int idChain[1024], idFirst, idCount; /* kept in the order they came: the oldest goes first */
static size_t idBytes;
static int id_find(unsigned long long h) {
  int i = idChain[h % 1024];
  while (i && ids[i - 1].h != h)
    i = ids[i - 1].next;
  return i - 1;
}
static void id_drop_oldest(void) {
  int *l = &idChain[ids[idFirst].h % 1024];
  while (*l != idFirst + 1)
    l = &ids[*l - 1].next;
  *l = ids[idFirst].next;
  idBytes -= strlen(ids[idFirst].id) + 1;
  free(ids[idFirst].id);
  ids[idFirst].id = NULL;
  idFirst = (idFirst + 1) % IDS_MAX;
  idCount--;
}
int addon_id_short(const char *id, char *out, size_t cap) {
  size_t n = strlen(id), head = ID_HEAD;
  if (n < cap) {
    memcpy(out, id, n + 1);
    return 1;
  }
  if (cap)
    *out = 0;
  char *kept = n <= ID_LONGEST && cap > ID_HEAD + sizeof ID_MARK + 16 ? malloc(n + 1) : NULL;
  if (!kept)
    return 0;
  memcpy(kept, id, n + 1);
  unsigned long long h = 14695981039346656037ull;
  for (const char *p = id; *p; p++)
    h = (h ^ (unsigned char)*p) * 1099511628211ull;
  while (head && ((unsigned char)id[head] & 0xC0) == 0x80) /* (never in the middle of a letter) */
    head--;
  snprintf(out, cap, "%.*s" ID_MARK "%016llx", (int)head, id, h);
  pthread_mutex_lock(&longMu);
  if (id_find(h) < 0) {
    while (idCount && (idCount == IDS_MAX || idBytes + n + 1 > IDS_BYTES))
      id_drop_oldest();
    int i = (idFirst + idCount++) % IDS_MAX;
    ids[i].h = h;
    ids[i].id = kept;
    ids[i].next = idChain[h % 1024];
    idChain[h % 1024] = i + 1;
    idBytes += n + 1;
    kept = NULL;
  }
  pthread_mutex_unlock(&longMu);
  free(kept);
  return 1;
}
/* the id whose stand-in ends with the mark at m; NULL: none */
static char *id_at(const char *m) {
  char hex[17], *out = NULL;
  m += sizeof ID_MARK - 1;
  if (strspn(m, "0123456789abcdef") != 16)
    return NULL;
  snprintf(hex, sizeof hex, "%.16s", m);
  unsigned long long h = strtoull(hex, NULL, 16);
  pthread_mutex_lock(&longMu);
  int i = id_find(h);
  if (i >= 0)
    out = strdup(ids[i].id);
  pthread_mutex_unlock(&longMu);
  return out;
}
static const char *id_mark(const char *id) { /* where the mark of a stand-in's end is; NULL: the id is not one */
  const char *m = id ? strstr(id, ID_MARK) : NULL;
  while (m && strlen(m) > sizeof ID_MARK - 1 + 16)
    m = strstr(m + 1, ID_MARK);
  return m && strspn(m + sizeof ID_MARK - 1, "0123456789abcdef") == 16 ? m : NULL;
}
char *addon_id_full(const char *id) {
  const char *m = id_mark(id);
  return m ? id_at(m) : NULL;
}
int addon_id_lost(const char *id) {
  const char *m = id_mark(id);
  if (!m || m - id < ID_HEAD - 3) /* (shorter than any stand-in: an addon's own id) */
    return 0;
  unsigned long long h = strtoull(m + sizeof ID_MARK - 1, NULL, 16);
  pthread_mutex_lock(&longMu);
  int gone = id_find(h) < 0;
  pthread_mutex_unlock(&longMu);
  return gone;
}
/* an address with a stand-in for its id: the id itself, encoded, in its place */
static char *url_with_id(const char *url) {
  char *id = NULL, *out = NULL;
  const char *m = url ? strstr(url, ID_MARK) : NULL;
  while (m && !(id = id_at(m)))
    m = strstr(m + 1, ID_MARK);
  if (!id)
    return NULL;
  const char *from = m, *rest = m + sizeof ID_MARK - 1 + 16;
  while (from > url && from[-1] != '/')
    from--;
  size_t head = (size_t)(from - url), cap = strlen(id) * 3 + 5;
  if ((out = malloc(head + cap + strlen(rest)))) {
    memcpy(out, url, head);
    addon_urlenc(id, out + head, cap);
    strcat(out + head, rest);
  }
  free(id);
  return out;
}
static char *url_with_base(const char *url) {
  const char *host = url ? strstr(url, "://") : NULL, *m = host ? host + 3 + strcspn(host + 3, "/?#") : NULL;
  if (!m || strncmp(m, LONG_MARK, sizeof LONG_MARK - 1))
    return NULL;
  char *end, *out = NULL;
  m += sizeof LONG_MARK - 1;
  unsigned long long h = strtoull(m, &end, 16);
  if (end - m != 16)
    return NULL;
  pthread_mutex_lock(&longMu);
  for (int i = 0; i < LONG_MAX && !out; i++)
    if (longs[i].base && longs[i].h == h) {
      size_t cap = strlen(longs[i].base) + strlen(end) + 1;
      if (!(out = malloc(cap)))
        break;
      addon_join(out, cap, longs[i].base, end);
    }
  pthread_mutex_unlock(&longMu);
  return out;
}
char *addon_full(const char *url) {
  char *u = url_with_id(url), *b = url_with_base(u ? u : url);
  if (!b)
    return u;
  free(u);
  return b;
}
void addon_base(const cJSON *ad, char *out, size_t cap) {
  const char *u = js_str(ad, "transportUrl", ""), *q = strchr(u, '?');
  size_t n = q ? (size_t)(q - u) : strlen(u);
  if (n >= 14 && !strncmp(u + n - 14, "/manifest.json", 14))
    n -= 14;
  while (n && u[n - 1] == '/')
    n--;
  if (n + (q ? strlen(q) : 0) > ADDON_URL_LONG) {
    long_base(u, n, q ? q : "", out, cap);
    return;
  }
  snprintf(out, cap, "%.*s%s", (int)n, u, q ? q : "");
}
void addon_join(char *out, size_t cap, const char *base, const char *tail) {
  const char *q = strchr(base, '?');
  size_t n = q ? (size_t)(q - base) : strlen(base);
  snprintf(out, cap, "%.*s%s%s", (int)n, base, tail, q ? q : "");
}
const char *addon_name(const cJSON *ad) {
  const char *n = js_str(js_obj(ad, "manifest"), "name", "");
  return *n ? n : "Addon";
}

static int has_str(const cJSON *arr, const char *s) {
  const cJSON *t;
  cJSON_ArrayForEach(t, arr)
    if (cJSON_IsString(t) && !strcmp(t->valuestring, s))
      return 1;
  return 0;
}
/* no list, or an empty one: every id */
static int prefix_ok(const cJSON *pf, const char *id) {
  if (!id || !cJSON_IsArray(pf) || !cJSON_GetArraySize(pf))
    return 1;
  char *full = addon_id_full(id); /* (a prefix can be longer than what a stand-in keeps of its id) */
  const cJSON *p;
  int ok = 0;
  cJSON_ArrayForEach(p, pf)
    if (cJSON_IsString(p) && !strncmp(full ? full : id, p->valuestring, strlen(p->valuestring))) {
      ok = 1;
      break;
    }
  free(full);
  return ok;
}
/* the first resource of that name decides (as the official core): a plain name takes the manifest's types and
   prefixes; the object form its own (its types default to the manifest's, as the SDK documents; no prefixes there
   means every id) */
/* anyOf: a NULL-terminated list of types also taken when the declared types leave them out (NULL: none) */
static int serves(const cJSON *ad, const char *resource, const char *type, const char *id, const char *const *anyOf) {
  if (!ad || !sb_addon_on(ad))
    return 0;
  const cJSON *man = js_obj(ad, "manifest"), *res = js_arr(man, "resources"), *r;
  if (!res)
    return 0;
  int extra = 0;
  for (int k = 0; anyOf && anyOf[k] && !extra; k++)
    extra = type && !strcmp(type, anyOf[k]);
  cJSON_ArrayForEach(r, res) {
    if (cJSON_IsString(r) && r->valuestring && !strcmp(r->valuestring, resource))
      return (extra || has_str(js_arr(man, "types"), type)) &&
             prefix_ok(cJSON_GetObjectItemCaseSensitive(man, "idPrefixes"), id);
    if (cJSON_IsObject(r) && !strcmp(js_str(r, "name", ""), resource)) {
      const cJSON *ts = js_arr(r, "types");
      if (!ts)
        ts = js_arr(man, "types");
      return (extra || (ts && has_str(ts, type))) && prefix_ok(cJSON_GetObjectItemCaseSensitive(r, "idPrefixes"), id);
    }
  }
  return 0;
}
int addon_declares(const cJSON *ad, const char *resource) {
  const cJSON *r;
  if (ad && sb_addon_on(ad))
    cJSON_ArrayForEach(r, js_arr(js_obj(ad, "manifest"), "resources"))
      if (!strcmp(cJSON_IsString(r) ? r->valuestring : js_str(r, "name", ""), resource))
        return 1;
  return 0;
}
int addon_serves(const cJSON *ad, const char *resource, const char *type, const char *id) {
  return serves(ad, resource, type, id, NULL);
}
/* subtitles: an addon that declares them is asked for movies and series whatever its types say (prefixes still apply)
 */
int addon_serves_subs(const cJSON *ad, const char *type, const char *id) {
  static const char *const MS[] = { "movie", "series", NULL };
  return serves(ad, "subtitles", type, id, MS);
}
int addon_count_subs(const char *type, const char *id) {
  cJSON *a = sb_addons();
  const cJSON *ad;
  int n = 0;
  if (a)
    cJSON_ArrayForEach(ad, a)
      if (addon_serves_subs(ad, type, id))
        n++;
  return n;
}
void addon_extra_add(char *ex, size_t cap, const char *name, const char *value) {
  size_t l = strlen(ex);
  char v[600];
  addon_urlenc(value ? value : "", v, sizeof v);
  snprintf(ex + l, cap > l ? cap - l : 0, "%s%s=%s", l ? "&" : "", name, v);
}
void addon_url(char *out, size_t cap, const char *base, const char *resource, const char *type, const char *id,
               const char *extra) {
  char t[96], i[400], tail[1600];
  addon_urlenc(type, t, sizeof t);
  addon_urlenc(id, i, sizeof i);
  snprintf(tail, sizeof tail, "/%s/%s/%s%s%s.json", resource, t, i, extra && *extra ? "/" : "",
           extra && *extra ? extra : "");
  addon_join(out, cap, base, tail);
}

int addon_cat_extra(const cJSON *cat, const char *name, int *req, const cJSON **opts, int *optsLimit) {
  if (req)
    *req = 0;
  if (opts)
    *opts = NULL;
  if (optsLimit)
    *optsLimit = 1;
  const cJSON *ex = cJSON_GetObjectItemCaseSensitive(cat, "extra"), *e;
  if (cJSON_IsArray(ex)) {
    cJSON_ArrayForEach(e, ex)
      if (!strcmp(js_str(e, "name", ""), name)) {
        if (req)
          *req = js_bool(e, "isRequired", 0);
        const cJSON *o = js_arr(e, "options");
        if (opts)
          *opts = o && cJSON_GetArraySize(o) ? o : NULL;
        if (optsLimit) {
          int l = (int)js_num(e, "optionsLimit", 1);
          *optsLimit = l < 1 ? 1 : l;
        }
        return 1;
      }
    return 0;
  }
  /* the old short form */
  const cJSON *sup = js_arr(cat, "extraSupported"), *rq = js_arr(cat, "extraRequired");
  if (!sup || !has_str(sup, name))
    return 0;
  if (req && rq)
    *req = has_str(rq, name);
  return 1;
}
static int each_extra(const cJSON *cat, int i, const char **name, int *req, const cJSON **opts) {
  const cJSON *ex = cJSON_GetObjectItemCaseSensitive(cat, "extra");
  if (cJSON_IsArray(ex)) {
    const cJSON *e = cJSON_GetArrayItem(ex, i);
    if (!e)
      return 0;
    *name = js_str(e, "name", "");
    *req = js_bool(e, "isRequired", 0);
    const cJSON *o = js_arr(e, "options");
    *opts = o && cJSON_GetArraySize(o) ? o : NULL;
    return 1;
  }
  const cJSON *sup = js_arr(cat, "extraSupported"), *rq = js_arr(cat, "extraRequired"),
              *s = sup ? cJSON_GetArrayItem(sup, i) : NULL;
  if (!s)
    return 0;
  *name = cJSON_IsString(s) ? s->valuestring : "";
  *req = rq && has_str(rq, *name);
  *opts = NULL;
  return 1;
}
int addon_cat_accepts(const cJSON *cat, const char *const *names, int n) {
  for (int k = 0; k < n; k++)
    if (!addon_cat_extra(cat, names[k], NULL, NULL, NULL))
      return 0;
  const char *nm;
  int req;
  const cJSON *o;
  for (int i = 0; each_extra(cat, i, &nm, &req, &o); i++) {
    if (!req)
      continue;
    int got = 0;
    for (int k = 0; k < n; k++)
      if (!strcmp(names[k], nm))
        got = 1;
    if (!got)
      return 0;
  }
  return 1;
}
int addon_cat_default_extra(const cJSON *cat, char *out, size_t cap) {
  out[0] = 0;
  const char *nm;
  int req;
  const cJSON *o;
  for (int i = 0; each_extra(cat, i, &nm, &req, &o); i++) {
    if (!req)
      continue;
    const cJSON *f = o ? cJSON_GetArrayItem(o, 0) : NULL;
    if (!cJSON_IsString(f))
      return -1;
    addon_extra_add(out, cap, nm, f->valuestring);
  }
  return 0;
}
int addon_cat_extra_with(const cJSON *cat, const char *name, const char *value, char *out, size_t cap) {
  out[0] = 0;
  const char *nm;
  int req, given = 0;
  const cJSON *o;
  for (int i = 0; each_extra(cat, i, &nm, &req, &o); i++) {
    if (!strcmp(nm, name)) {
      addon_extra_add(out, cap, nm, value);
      given = 1;
      continue;
    }
    if (!req)
      continue;
    const cJSON *f = o ? cJSON_GetArrayItem(o, 0) : NULL;
    if (!cJSON_IsString(f))
      return -1;
    addon_extra_add(out, cap, nm, f->valuestring);
  }
  if (!given)
    addon_extra_add(out, cap, name, value);
  return 0;
}
void addon_cache_hints(const cJSON *j, AddonCache *c) {
  c->maxAge = (long)js_num(j, "cacheMaxAge", -1);
  c->staleRevalidate = (long)js_num(j, "staleRevalidate", -1);
  c->staleError = (long)js_num(j, "staleError", -1);
}
