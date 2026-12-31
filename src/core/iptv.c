#include "core/iptv.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- the arena: every text of a playlist, one after the other (offset 0 is the empty text) ---- */
typedef struct {
  IptvList *l;
  size_t cap;
  int full; /* the arena's cap was reached */
  char listId[IPTV_LIST_ID_LEN + 1];
  uint64_t *key; /* per channel: the hash its id came from (before the repeats were told apart) */
  size_t keyCap;
} Ctx;

static int arena_put(Ctx *c, const char *s, size_t n, unsigned *off) {
  if (!n) {
    *off = 0;
    return 1;
  }
  IptvList *l = c->l;
  if (l->arenaLen + n + 1 > IPTV_MAX_ARENA) {
    c->full = 1;
    return 0;
  }
  if (l->arenaLen + n + 1 > c->cap) {
    size_t nc = c->cap ? c->cap * 2 : 64 * 1024;
    while (nc < l->arenaLen + n + 1)
      nc *= 2;
    if (nc > IPTV_MAX_ARENA)
      nc = IPTV_MAX_ARENA;
    char *p = realloc(l->arena, nc);
    if (!p)
      return -1;
    l->arena = p;
    c->cap = nc;
  }
  *off = (unsigned)l->arenaLen;
  memcpy(l->arena + l->arenaLen, s, n);
  l->arena[l->arenaLen + n] = 0;
  l->arenaLen += n + 1;
  return 1;
}

/* ---- hashing: FNV-1a, 64 bits ---- */
static uint64_t fnv(uint64_t h, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    h ^= (unsigned char)s[i];
    h *= 1099511628211ULL;
  }
  return h;
}
#define FNV0 14695981039346656037ULL

/* ---- small text helpers ---- */
static int is_ws(int c) {
  return c == ' ' || c == '\t' || c == '\v' || c == '\f';
}
/* the text between a and b, trimmed of spaces, its control characters turned to spaces, in a scratch buffer */
static size_t clean(const char *a, const char *b, char *out, size_t cap) {
  while (a < b && (is_ws((unsigned char)*a)))
    a++;
  while (b > a && is_ws((unsigned char)b[-1]))
    b--;
  size_t n = (size_t)(b - a);
  if (n >= cap) {
    n = cap - 1;
    while (n && ((unsigned char)a[n] & 0xc0) == 0x80)
      n--; /* never a letter cut in half */
  }
  for (size_t i = 0; i < n; i++)
    out[i] = (unsigned char)a[i] < 32 ? ' ' : a[i];
  out[n] = 0;
  return n;
}
static int starts_ci(const char *s, const char *p) {
  return !strncasecmp(s, p, strlen(p));
}
static int scheme_ok(const char *s) {
  return starts_ci(s, "http://") || starts_ci(s, "https://");
}
/* the same for a line of the text, which ends at e (no NUL there) */
static int line_starts_ci(const char *s, const char *e, const char *p) {
  size_t n = strlen(p);
  return (size_t)(e - s) >= n && !strncasecmp(s, p, n);
}
static int line_scheme_ok(const char *s, const char *e) {
  return line_starts_ci(s, e, "http://") || line_starts_ci(s, e, "https://");
}
static int line_has_scheme(const char *s, const char *e) { /* a "://" in the line, and only in it */
  for (; e - s >= 3; s++)
    if (s[0] == ':' && s[1] == '/' && s[2] == '/')
      return 1;
  return 0;
}

/* ---- one #EXTINF line ---- */
typedef struct {
  char name[256], tvgName[256], logo[512], group[128], tvgId[128];
  int have; /* an #EXTINF came, and no address yet */
} Inf;

/* "News;Public": a channel in several categories is shown in the first (";" also ends "&amp;") */
static void first_group(char *g) {
  char *from = g;
  for (char *p = g; *p; p++) {
    if (*p != ';')
      continue;
    const char *a = p;
    while (a > from && (isalnum((unsigned char)a[-1]) || a[-1] == '#'))
      a--;
    if (p - a > 1 && a > from && a[-1] == '&') /* (no entity has one letter: "R&B;Soul") */
      continue;
    char one[128];
    if (clean(from, p, one, sizeof one)) {
      strcpy(g, one);
      return;
    }
    from = p + 1; /* (nothing before it) */
  }
  if (from > g) {
    char one[128];
    clean(from, from + strlen(from), one, sizeof one);
    strcpy(g, one);
  }
}
static void group_of(const char *a, const char *b, char *out, size_t cap) {
  clean(a, b, out, cap);
  first_group(out);
}

static void attr_set(Inf *f, const char *key, size_t kn, const char *a, const char *b) {
  if (kn == 6 && !strncasecmp(key, "tvg-id", 6))
    clean(a, b, f->tvgId, sizeof f->tvgId);
  else if (kn == 8 && !strncasecmp(key, "tvg-name", 8))
    clean(a, b, f->tvgName, sizeof f->tvgName);
  else if (kn == 8 && !strncasecmp(key, "tvg-logo", 8))
    clean(a, b, f->logo, sizeof f->logo);
  else if (kn == 4 && !strncasecmp(key, "logo", 4) && !f->logo[0]) /* (Tvheadend's SAT>IP lists) */
    clean(a, b, f->logo, sizeof f->logo);
  else if (kn == 11 && !strncasecmp(key, "group-title", 11))
    group_of(a, b, f->group, sizeof f->group);
}
/* a key and its "=" at p: where the value begins, or NULL. (Spaces may stand round the "=" when a quote comes after) */
static const char *key_at(const char *p, const char *end, const char **k, size_t *kn) {
  *k = p;
  while (p < end && (isalnum((unsigned char)*p) || *p == '-' || *p == '_'))
    p++;
  *kn = (size_t)(p - *k);
  const char *eq = p;
  while (eq < end && is_ws((unsigned char)*eq))
    eq++;
  if (!*kn || eq >= end || *eq != '=')
    return NULL;
  const char *v = eq + 1;
  while (v < end && is_ws((unsigned char)*v))
    v++;
  if (v < end && (*v == '"' || *v == '\''))
    return v;
  return eq == p ? eq + 1 : NULL;
}
/* 1 when the quote at p can end a value: the line's end, a comma or another key comes after it */
static int quote_ends(const char *p, const char *end) {
  const char *k;
  size_t kn;
  for (p++; p < end && is_ws((unsigned char)*p); p++)
    ;
  return p >= end || *p == ',' || key_at(p, end, &k, &kn);
}
/* the attributes from p to end. The comma that the name comes after, or NULL when there is none. slips: end is that
   comma already; a comma between attributes and a quote inside a value are passed over */
static const char *inf_attrs(Inf *f, const char *p, const char *end, int slips) {
  while (p < end) {
    while (p < end && (is_ws((unsigned char)*p) || (slips && *p == ',')))
      p++;
    if (p >= end)
      return NULL;
    if (*p == ',')
      return p;
    const char *k;
    size_t kn;
    const char *v = key_at(p, end, &k, &kn);
    if (v) {
      const char *va, *vb;
      p = v;
      if (p < end && (*p == '"' || *p == '\'')) {
        char q = *p++;
        va = p;
        while (p < end && (*p != q || (slips && !quote_ends(p, end))))
          p++;
        vb = p;
        if (p < end)
          p++;
      } else {
        va = p;
        while (p < end && !is_ws((unsigned char)*p) && *p != ',')
          p++;
        vb = p;
      }
      attr_set(f, k, kn, va, vb);
    } else
      p += kn ? kn : 1; /* a word, or a character that begins nothing: on */
  }
  return NULL;
}
/* line: what follows "#EXTINF:"; end: its end (before the line break) */
static void inf_parse(Inf *f, const char *p, const char *end) {
  memset(f, 0, sizeof *f);
  f->have = 1;
  while (p < end && *p != ' ' && *p != ',' && *p != '\t') /* the duration */
    p++;
  const char *name = inf_attrs(f, p, end, 0);
  if (name)
    clean(name + 1, end, f->name, sizeof f->name);
  int quotes = 0;
  for (const char *q = p; q < end; q++)
    quotes += *q == '"';
  if (name ? !strstr(f->name, "=\"") : !(quotes & 1))
    return;
  /* A small slip (a comma right after the duration, a quote inside a value or one that is missing) would leave the
     attributes in the name. The name then comes after the last quote with a comma behind it, or the last comma */
  const char *cut = NULL;
  for (const char *q = p; q < end; q++)
    if (*q == ',' && q > p) {
      const char *b = q;
      while (b > p && is_ws((unsigned char)b[-1]))
        b--;
      if (b > p && b[-1] == '"')
        cut = q;
    }
  for (const char *q = end; !cut && q > p; q--)
    if (q[-1] == ',')
      cut = q - 1;
  if (!cut)
    return;
  memset(f, 0, sizeof *f);
  f->have = 1;
  inf_attrs(f, p, cut, 1);
  clean(cut + 1, end, f->name, sizeof f->name);
}

/* ---- the channel's id: stable while its tvg-id (or its name) stays ---- */
typedef struct {
  uint64_t *h;
  unsigned *c; /* how many times the hash came up */
  size_t cap;
} Seen;
static int seen_init(Seen *s, size_t n) {
  size_t cap = 16;
  while (cap < n * 2)
    cap *= 2;
  s->h = calloc(cap, sizeof *s->h);
  s->c = calloc(cap, sizeof *s->c);
  s->cap = cap;
  if (!s->h || !s->c) {
    free(s->h);
    free(s->c);
    return 0;
  }
  return 1;
}
/* 1 when h was there already (and bumps its count: the number of times is *times) */
static int seen_add(Seen *s, uint64_t h, int *times) {
  if (!h)
    h = 1;
  size_t i = (size_t)(h ^ (h >> 29)) & (s->cap - 1);
  while (s->h[i] && s->h[i] != h)
    i = (i + 1) & (s->cap - 1);
  if (!s->h[i]) {
    s->h[i] = h;
    s->c[i] = 1;
    *times = 1;
    return 0;
  }
  s->c[i]++; /* (at most a list's channels: every repeat gets a suffix of its own, never a long chain of "+") */
  *times = (int)s->c[i];
  return 1;
}
/* lowercased letters and digits only (bytes of other scripts kept), so "Das Erste HD" and "das-erste hd" agree */
static void norm_key(const char *s, char *out, size_t cap) {
  size_t o = 0;
  for (; *s && o + 1 < cap; s++) {
    unsigned char ch = (unsigned char)*s;
    if (ch >= 0x80 || isalnum(ch))
      out[o++] = ch >= 0x80 ? (char)ch : (char)tolower(ch);
  }
  out[o] = 0;
}

/* ---- the whole text ---- */
static int add_group(Ctx *c, const char *g, int *cap, unsigned short *out) {
  IptvList *l = c->l;
  for (int i = l->ngroups - 1; i >= 0; i--) /* (the latest first: channels come grouped) */
    if (!strcmp(l->arena + l->groupName[i], g)) {
      *out = (unsigned short)i;
      return 1;
    }
  if (l->ngroups >= IPTV_MAX_GROUPS) {
    *out = 0; /* group 0 is the one with no name */
    return 1;
  }
  if (l->ngroups >= *cap) {
    int nc = *cap ? *cap * 2 : 16;
    unsigned *np = realloc(l->groupName, (size_t)nc * sizeof *np);
    if (!np)
      return -1;
    l->groupName = np;
    *cap = nc;
  }
  unsigned off;
  int r = arena_put(c, g, strlen(g), &off);
  if (r <= 0)
    return r;
  l->groupName[l->ngroups] = off;
  *out = (unsigned short)l->ngroups++;
  return 1;
}

void iptv_free(IptvList *l) {
  if (!l)
    return;
  free(l->ch);
  free(l->arena);
  free(l->groupName);
  free(l->groupCount);
  free(l->slots);
  memset(l, 0, sizeof *l);
}

static int list_id_ok(const char *id) {
  if (!id || strlen(id) != IPTV_LIST_ID_LEN)
    return 0;
  for (int i = 0; i < IPTV_LIST_ID_LEN; i++)
    if (!isxdigit((unsigned char)id[i]))
      return 0;
  return 1;
}

/* the last part of an address's path (its host when it has none), for a channel with no name at all */
static void url_tail(const char *u, char *out, size_t cap) {
  const char *s = u + (starts_ci(u, "https://") ? 8 : 7), *e = u + strcspn(u, "?#"), *slash = NULL;
  for (const char *q = s; q < e; q++)
    if (*q == '/')
      slash = q;
  if (slash && slash + 1 < e)
    clean(slash + 1, e, out, cap);
  else
    clean(s, s + strcspn(s, "/?#"), out, cap);
}

/* the id's key of a channel: its tvg-id, else its name, else its address */
static uint64_t chan_key(const Ctx *c, const char *tvgId, const char *name, const char *url, size_t un) {
  char key[300];
  norm_key(tvgId[0] ? tvgId : name, key, sizeof key);
  uint64_t h = fnv(FNV0, c->listId, IPTV_LIST_ID_LEN);
  return *key ? fnv(h, key, strlen(key)) : fnv(h, url, un);
}
/* every id, the repeats of one key told apart by the order they come in (which a refresh keeps) */
static int make_ids(Ctx *c) {
  IptvList *l = c->l;
  Seen s;
  if (!seen_init(&s, (size_t)l->n))
    return 0;
  for (int i = 0; i < l->n; i++) {
    uint64_t h = c->key[i];
    int times;
    if (seen_add(&s, h, &times)) {
      char suf[24];
      int sn = snprintf(suf, sizeof suf, "#%d", times);
      uint64_t h2 = fnv(h, suf, (size_t)sn);
      int again;
      while (seen_add(&s, h2, &again))
        h2 = fnv(h2, "+", 1); /* (a hash that meets another's: vanishingly rare) */
      h = h2;
    }
    snprintf(l->ch[i].id, sizeof l->ch[i].id, "iptv:%s:%012llx", c->listId,
             (unsigned long long)(h & 0xffffffffffffULL));
  }
  free(s.h);
  free(s.c);
  return 1;
}
/* where an id starts in the table: the end of its own hash */
static unsigned id_slot(const char *id, unsigned nslots) {
  size_t n = strlen(id);
  return (unsigned)strtoul(id + (n > 7 ? n - 7 : 0), NULL, 16) & (nslots - 1);
}
/* the channels by id: Live TV looks one up for every card it shows, among up to 20 000 */
static void index_ids(IptvList *l) {
  unsigned n = 64;
  while (n < (unsigned)l->n * 2)
    n *= 2;
  l->slots = calloc(n, sizeof *l->slots);
  if (!l->slots)
    return;
  l->nslots = n;
  for (int i = 0; i < l->n; i++) {
    unsigned k = id_slot(l->ch[i].id, n);
    while (l->slots[k])
      k = (k + 1) & (n - 1);
    l->slots[k] = i + 1;
  }
}
/* room for one more channel and its key */
static int grow(Ctx *c, int *chCap) {
  IptvList *l = c->l;
  if (l->n < *chCap)
    return 1;
  int nc = *chCap ? *chCap * 2 : 256;
  if (nc > IPTV_MAX_CHANNELS)
    nc = IPTV_MAX_CHANNELS;
  IptvChan *np = realloc(l->ch, (size_t)nc * sizeof *np);
  if (np)
    l->ch = np;
  uint64_t *nk = realloc(c->key, (size_t)nc * sizeof *nk);
  if (nk)
    c->key = nk;
  if (!np || !nk)
    return 0;
  *chCap = nc;
  return 1;
}

#define CUT_LINE "#ORIGIN-CUT\n" /* the end of a text of ours that is the start of a larger list */
int iptv_parse(const char *text, size_t len, const char *listId, IptvList *out) {
  memset(out, 0, sizeof *out);
  if (!text || !len)
    return 0;
  Ctx c;
  memset(&c, 0, sizeof c);
  c.l = out;
  snprintf(c.listId, sizeof c.listId, "%s", list_id_ok(listId) ? listId : "00000000");
  if (len >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) {
    text += 3;
    len -= 3;
  }
  if (len > IPTV_MAX_BYTES) { /* the start of a larger text, cut at a line end */
    len = IPTV_MAX_BYTES;
    while (len && text[len - 1] != '\n' && text[len - 1] != '\r')
      len--;
    out->truncated = 1;
  }
  int chCap = 0, grCap = 0, rc = 0;
  out->arena = malloc(c.cap = 64 * 1024);
  if (!out->arena)
    goto nomem;
  out->arena[0] = 0; /* offset 0: the empty text every missing field points at */
  out->arenaLen = 1;
  unsigned short g0;
  if (add_group(&c, "", &grCap, &g0) < 0) /* group 0: the channels with no category */
    goto nomem;
  Inf inf;
  memset(&inf, 0, sizeof inf);
  char extgrp[128] = "";
  int streamed = 0;
  const char *p = text, *end = text + len;
  while (p < end) {
    const char *ls = p;
    while (p < end && *p != '\n' && *p != '\r')
      p++;
    const char *le = p;
    while (p < end && (*p == '\n' || *p == '\r'))
      p++;
    while (ls < le && is_ws((unsigned char)*ls))
      ls++;
    while (le > ls && is_ws((unsigned char)le[-1]))
      le--;
    if (ls == le)
      continue;
    if (*ls == '#') {
      if (le - ls == sizeof CUT_LINE - 2 && !memcmp(ls, CUT_LINE, sizeof CUT_LINE - 2))
        out->truncated = 1;
      if (le - ls >= 8 && !strncasecmp(ls, "#EXTINF:", 8))
        inf_parse(&inf, ls + 8, le);
      else if (le - ls >= 8 && !strncasecmp(ls, "#EXTGRP:", 8))
        group_of(ls + 8, le, extgrp, sizeof extgrp);
      else if (line_starts_ci(ls, le, "#EXT-X-TARGETDURATION:")) {
        streamed = 1; /* one stream's own list: what it names are pieces of a few seconds, not channels */
        break;
      }
      continue; /* #EXTM3U, #EXTVLCOPT, #KODIPROP and the rest: nothing we use */
    }
    if (!line_scheme_ok(ls, le)) {
      if (line_has_scheme(ls, le)) /* rtmp, rtsp, udp...: a TV's player may not play it */
        out->skipped++;
      inf.have = 0;
      extgrp[0] = 0;
      continue;
    }
    size_t un = (size_t)(le - ls);
    const char *bar = memchr(ls, '|', un); /* Kodi's "address|Header=value": the address alone */
    if (bar)
      un = (size_t)(bar - ls);
    while (un && is_ws((unsigned char)ls[un - 1]))
      un--;
    if (un > IPTV_URL_MAX || un < 8 || memchr(ls, ' ', un)) {
      out->skipped++;
      inf.have = 0;
      extgrp[0] = 0;
      continue;
    }
    if (out->n >= IPTV_MAX_CHANNELS) {
      out->truncated = 1;
      break;
    }
    char url[IPTV_URL_MAX + 1], tail[256];
    memcpy(url, ls, un);
    url[un] = 0;
    const char *name = inf.have ? inf.name : "";
    if (!*name && inf.have)
      name = inf.tvgName;
    if (!*name && inf.have)
      name = inf.tvgId;
    if (!*name) {
      url_tail(url, tail, sizeof tail);
      name = tail;
    }
    const char *logo = inf.have ? inf.logo : "", *tvgId = inf.have ? inf.tvgId : "";
    const char *group = inf.have && inf.group[0] ? inf.group : extgrp;
    unsigned short g = 0;
    int r = group[0] ? add_group(&c, group, &grCap, &g) : 1;
    if (r == 0) { /* the arena is full */
      out->truncated = 1;
      break;
    }
    if (r < 0 || !grow(&c, &chCap))
      goto nomem;
    IptvChan *ch = &out->ch[out->n];
    memset(ch, 0, sizeof *ch);
    if (r > 0)
      r = arena_put(&c, name, strlen(name), &ch->name);
    if (r > 0)
      r = arena_put(&c, logo, strlen(logo), &ch->logo);
    if (r > 0)
      r = arena_put(&c, url, un, &ch->url);
    if (r > 0)
      r = arena_put(&c, tvgId, strlen(tvgId), &ch->tvgid);
    if (r < 0)
      goto nomem;
    if (r == 0) { /* the arena is full: this is the start of a larger playlist */
      out->truncated = 1;
      break;
    }
    ch->group = g;
    c.key[out->n++] = chan_key(&c, tvgId, name, url, un);
    inf.have = 0;
    extgrp[0] = 0;
  }
  if (!out->n || streamed) {
    int skipped = streamed ? 0 : out->skipped;
    iptv_free(out);
    out->skipped = skipped;
    free(c.key);
    return 0;
  }
  if (!make_ids(&c))
    goto nomem;
  out->groupCount = calloc((size_t)out->ngroups, sizeof(int));
  if (!out->groupCount)
    goto nomem;
  for (int i = 0; i < out->n; i++)
    out->groupCount[out->ch[i].group]++;
  { /* the arena and the channels shrunk to what they hold */
    char *a = realloc(out->arena, out->arenaLen);
    if (a)
      out->arena = a;
    IptvChan *k = realloc(out->ch, (size_t)out->n * sizeof *k);
    if (k)
      out->ch = k;
  }
  index_ids(out);
  rc = out->n;
  free(c.key);
  return rc;
nomem:
  iptv_free(out);
  free(c.key);
  return -1;
}

static const char *at(const IptvList *l, unsigned off) {
  return l->arena + off;
}
const char *iptv_name(const IptvList *l, int i) {
  return at(l, l->ch[i].name);
}
const char *iptv_logo(const IptvList *l, int i) {
  return at(l, l->ch[i].logo);
}
const char *iptv_url(const IptvList *l, int i) {
  return at(l, l->ch[i].url);
}
const char *iptv_tvg_id(const IptvList *l, int i) {
  return at(l, l->ch[i].tvgid);
}
const char *iptv_group_name(const IptvList *l, int g) {
  return g >= 0 && g < l->ngroups ? at(l, l->groupName[g]) : "";
}
const char *iptv_group(const IptvList *l, int i) {
  return iptv_group_name(l, l->ch[i].group);
}
int iptv_find(const IptvList *l, const char *id) {
  if (l->slots) {
    for (unsigned k = id_slot(id, l->nslots); l->slots[k]; k = (k + 1) & (l->nslots - 1))
      if (!strcmp(l->ch[l->slots[k] - 1].id, id))
        return l->slots[k] - 1;
    return -1;
  }
  for (int i = 0; i < l->n; i++)
    if (!strcmp(l->ch[i].id, id))
      return i;
  return -1;
}
int iptv_is_id(const char *id) {
  return id && !strncmp(id, "iptv:", 5);
}
int iptv_id_list(const char *id, char out[IPTV_LIST_ID_LEN + 1]) {
  if (!iptv_is_id(id) || strlen(id) < 5 + IPTV_LIST_ID_LEN + 1 || id[5 + IPTV_LIST_ID_LEN] != ':')
    return 0;
  memcpy(out, id + 5, IPTV_LIST_ID_LEN);
  out[IPTV_LIST_ID_LEN] = 0;
  return list_id_ok(out);
}

/* ---- addresses ---- */
static const char HEXD[] = "0123456789ABCDEF";
/* percent-encodes s into out at *o; 0 when it does not fit */
static int enc(const char *s, char *out, size_t cap, size_t *o) {
  for (; *s; s++) {
    unsigned char ch = (unsigned char)*s;
    if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      if (*o + 2 > cap)
        return 0;
      out[(*o)++] = (char)ch;
    } else {
      if (*o + 4 > cap)
        return 0;
      out[(*o)++] = '%';
      out[(*o)++] = HEXD[ch >> 4];
      out[(*o)++] = HEXD[ch & 15];
    }
  }
  return 1;
}
/* the authority of an address (host and port): where it begins and its length; the scheme is 0 for none, else its
   length with "://" */
static int authority(const char *s, size_t *scheme, const char **host, size_t *hlen) {
  *scheme = 0;
  if (starts_ci(s, "http://"))
    *scheme = 7;
  else if (starts_ci(s, "https://"))
    *scheme = 8;
  else if (strstr(s, "://"))
    return 0;
  const char *a = s + *scheme;
  size_t n = strcspn(a, "/?#");
  const char *at = memchr(a, '@', n); /* user:password@host: the host after it */
  if (at) {
    n -= (size_t)(at + 1 - a);
    a = at + 1;
  }
  if (!n)
    return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char ch = (unsigned char)a[i];
    if (!(isalnum(ch) || ch == '.' || ch == '-' || ch == ':' || ch == '_' || ch == '[' || ch == ']'))
      return 0;
  }
  if (a[0] == ':' || a[n - 1] == ':')
    return 0;
  const char *colon = memchr(a, ':', n);
  if (colon && a[0] != '[') { /* host:port with digits only */
    if (colon + 1 == a + n || n - (size_t)(colon + 1 - a) > 5)
      return 0;
    for (const char *q = colon + 1; q < a + n; q++)
      if (!isdigit((unsigned char)*q))
        return 0;
    if (memchr(colon + 1, ':', n - (size_t)(colon + 1 - a)))
      return 0;
  }
  *host = a;
  *hlen = n;
  return 1;
}
int iptv_xtream_url(const char *server, const char *user, const char *pass, char *out, size_t cap) {
  if (!server || !user || !pass || !cap)
    return 0;
  char srv[300];
  clean(server, server + strlen(server), srv, sizeof srv);
  char u[130], pw[130];
  clean(user, user + strlen(user), u, sizeof u);
  clean(pass, pass + strlen(pass), pw, sizeof pw);
  if (!*srv || !*u || !*pw || strlen(user) > 128 || strlen(pass) > 128)
    return 0;
  size_t sch;
  const char *host;
  size_t hl;
  if (!authority(srv, &sch, &host, &hl))
    return 0;
  size_t o = 0;
  int n = snprintf(out, cap, "%s://%.*s/get.php?username=", sch == 8 ? "https" : "http", (int)hl, host);
  if (n < 0 || (size_t)n >= cap)
    return 0;
  o = (size_t)n;
  if (!enc(u, out, cap, &o))
    return 0;
  const char *mid = "&password=";
  if (o + strlen(mid) + 1 > cap)
    return 0;
  memcpy(out + o, mid, strlen(mid));
  o += strlen(mid);
  if (!enc(pw, out, cap, &o))
    return 0;
  const char *tail = "&type=m3u_plus&output=ts";
  if (o + strlen(tail) + 1 > cap)
    return 0;
  memcpy(out + o, tail, strlen(tail) + 1);
  return 1;
}
/* ---- an Xtream panel's channels from player_api.php, for the panels that refuse get.php ---- */
/* the login in an address made by iptv_xtream_url: its server ("http://host:port"), name and password (as encoded) */
static int xtream_parts(const char *url, int len[3], const char *at[3]) {
  const char *q = strstr(url, "/get.php?username="), *pw = q ? strstr(q, "&password=") : NULL;
  if (!pw)
    return 0;
  at[0] = url;
  at[1] = q + 18;
  at[2] = pw + 10;
  len[0] = (int)(q - url);
  len[1] = (int)(pw - at[1]);
  len[2] = (int)strcspn(at[2], "&");
  return len[0] > 0 && len[1] > 0 && len[2] > 0;
}
int iptv_xtream_api(const char *url, const char *action, char *out, size_t cap) {
  int l[3];
  const char *a[3];
  if (!xtream_parts(url, l, a))
    return 0;
  int n = snprintf(out, cap, "%.*s/player_api.php?username=%.*s&password=%.*s&action=%s", l[0], a[0], l[1], a[1], l[2],
                   a[2], action);
  return n > 0 && (size_t)n < cap;
}
/* one JSON value at p, passed over; a text or a number is also written to out (NULL: not wanted). NULL: it is cut off
   or no JSON. Read without building a tree: a panel's answer can be 10 MB, and its tree many times that */
static const char *js_ws(const char *p, const char *e) {
  while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
    p++;
  return p;
}
static unsigned js_hex(const char *p, const char *e) { /* 4 digits, or 0 */
  unsigned v = 0;
  if (e - p < 4)
    return 0;
  for (int i = 0; i < 4; i++) {
    int c = p[i] | 32;
    if (!isxdigit((unsigned char)p[i]))
      return 0;
    v = v * 16 + (unsigned)(c >= 'a' ? c - 'a' + 10 : c - '0');
  }
  return v;
}
static const char *js_value(const char *p, const char *e, char *out, size_t cap) {
  size_t o = 0;
  if (out)
    *out = 0;
  if (p >= e)
    return NULL;
  if (*p == '"') {
    for (p++; p < e && *p != '"'; p++) {
      char b[4];
      size_t n = 1;
      b[0] = *p;
      if (*p == '\\') {
        if (++p >= e)
          return NULL;
        b[0] = *p == 'n' || *p == 'r' || *p == 't' || *p == 'b' || *p == 'f' ? ' ' : *p;
        if (*p == 'u') {
          unsigned c = js_hex(p + 1, e);
          p += e - p > 4 ? 4 : 0;
          if (c >= 0xd800 && c < 0xdc00 && e - p > 6 && p[1] == '\\' && p[2] == 'u') {
            unsigned d = js_hex(p + 3, e);
            if (d >= 0xdc00 && d < 0xe000) {
              c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00);
              p += 6;
            }
          }
          if (c < 32 || (c >= 0xd800 && c < 0xe000))
            c = ' ';
          n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
          b[0] = (char)(n == 1 ? c : n == 2 ? 0xc0 | c >> 6 : n == 3 ? 0xe0 | c >> 12 : 0xf0 | c >> 18);
          for (size_t i = 1; i < n; i++)
            b[i] = (char)(0x80 | ((c >> (6 * (n - 1 - i))) & 63));
        }
      }
      if (out && o + n < cap) {
        memcpy(out + o, b, n);
        o += n;
      } else
        cap = 0; /* (full: nothing after it either) */
    }
    if (out) {
      while (!cap && o && ((unsigned char)out[o - 1] & 0xc0) == 0x80)
        o--; /* (never half a letter at the end) */
      if (!cap && o && (unsigned char)out[o - 1] >= 0xc0)
        o--;
      out[o] = 0;
    }
    return p < e ? p + 1 : NULL;
  }
  if (*p == '{' || *p == '[') {
    int deep = 0;
    for (; p < e; p++) {
      if (*p == '"') {
        if (!(p = js_value(p, e, NULL, 0)))
          return NULL;
        p--;
      } else if (*p == '{' || *p == '[')
        deep++;
      else if ((*p == '}' || *p == ']') && !--deep)
        return p + 1;
    }
    return NULL;
  }
  const char *from = p;
  while (p < e && !strchr(",]} \t\r\n", *p))
    p++;
  if (out && isdigit((unsigned char)*from) && (size_t)(p - from) < cap) { /* (null and false stay "") */
    memcpy(out, from, (size_t)(p - from));
    out[p - from] = 0;
  }
  return p > from ? p : NULL;
}
/* what stands between two objects of a list: "[", ",", null, and the "3": of a list with gaps, which PHP writes as an
   object */
static const char *js_between(const char *p, const char *e) {
  while (p < e) {
    if (strchr("[, \t\r\n", *p))
      p++;
    else if (e - p >= 4 && !memcmp(p, "null", 4))
      p += 4;
    else if (*p == '"') {
      const char *q = js_value(p, e, NULL, 0);
      q = q ? js_ws(q, e) : e;
      if (q >= e || *q != ':')
        break;
      p = js_ws(q + 1, e);
    } else if (*p == '{') {
      const char *k = js_ws(p + 1, e), *q = k < e && *k == '"' && k + 1 < e && isdigit((unsigned char)k[1]) ? k : NULL;
      q = q ? js_value(q, e, NULL, 0) : NULL;
      q = q ? js_ws(q, e) : e;
      q = q < e && *q == ':' ? js_ws(q + 1, e) : e;
      if (q >= e || *q != '{')
        break;
      p = q;
    } else
      break;
  }
  return p;
}
static const char *js_start(const char *p, const char *e) { /* past a byte order mark */
  return p && e - p >= 3 && !memcmp(p, "\xef\xbb\xbf", 3) ? p + 3 : p;
}
static int js_ended(const char *p, const char *e) { /* nothing but the end of the list follows */
  p = js_between(p, e);
  return p < e && (*p == ']' || *p == '}');
}
/* the next object of a list of them: the texts of the keys asked for ("" for one that is not there) */
typedef struct {
  const char *key;
  char v[512];
} JsField;
static const char *js_object(const char *p, const char *e, JsField *f, int n) {
  p = js_between(p, e);
  if (p >= e || *p != '{')
    return NULL;
  for (int i = 0; i < n; i++)
    f[i].v[0] = 0;
  for (p++;;) {
    p = js_ws(p, e);
    if (p < e && *p == '}')
      return p + 1;
    if (p < e && *p == ',') {
      p++;
      continue;
    }
    char key[32];
    if (p >= e || *p != '"' || !(p = js_value(p, e, key, sizeof key)))
      return NULL;
    p = js_ws(p, e);
    if (p >= e || *p != ':')
      return NULL;
    p = js_ws(p + 1, e);
    int k = 0;
    while (k < n && strcmp(f[k].key, key))
      k++;
    if (!(p = js_value(p, e, k < n ? f[k].v : NULL, k < n ? sizeof f[k].v : 0)))
      return NULL;
  }
}
/* a value inside the quotes of an #EXTINF line, or a name after them */
static void line_text(char *s) {
  for (; *s; s++)
    if ((unsigned char)*s < 32)
      *s = ' ';
    else if (*s == '"')
      *s = '\'';
}
char *iptv_xtream_m3u(const char *url, const char *cats, size_t nc, const char *streams, size_t ns, int whole,
                      size_t *len) {
  int l[3], ncat = 0, last = 0, chans = 0;
  const char *a[3], *e = streams + ns;
  struct {
    char id[24], name[128];
  } *cat = malloc(IPTV_MAX_GROUPS * sizeof *cat);
  size_t cap = 256u << 10, o = 0;
  char *out = malloc(cap);
  *len = 0;
  if (!cat || !out || !xtream_parts(url, l, a))
    goto none;
  JsField cf[2] = { { "category_id", "" }, { "category_name", "" } };
  const char *at = js_start(cats, cats ? cats + nc : NULL); /* read up to here */
  for (const char *p = at; cats && ncat < IPTV_MAX_GROUPS && (p = js_object(p, cats + nc, cf, 2)); ncat++) {
    at = p;
    line_text(cf[1].v);
    snprintf(cat[ncat].id, sizeof cat[ncat].id, "%.23s", cf[0].v);
    clean(cf[1].v, cf[1].v + strlen(cf[1].v), cat[ncat].name, sizeof cat[ncat].name);
    for (char *c = cat[ncat].name; *c; c++)
      if (*c == ';') /* (one category here: in a list it would end the first of several) */
        *c = ',';
  }
  if (whole && cats && ncat < IPTV_MAX_GROUPS && !js_ended(at, cats + nc))
    goto none;
  o = (size_t)snprintf(out, cap, "#EXTM3U\n");
  at = js_start(streams, e);
  JsField f[5] = {
    { "name", "" }, { "stream_id", "" }, { "stream_icon", "" }, { "epg_channel_id", "" }, { "category_id", "" }
  };
  for (const char *p = at; streams && chans < IPTV_MAX_CHANNELS && (p = js_object(p, e, f, 5));) {
    at = p;
    if (!f[1].v[0] || strspn(f[1].v, "0123456789") != strlen(f[1].v))
      continue;
    for (int i = 0; i < 4; i++)
      line_text(f[i].v);
    int k = 0; /* (channels come grouped: the last one's first) */
    while (k < ncat && strcmp(cat[(last + k) % ncat].id, f[4].v))
      k++;
    last = k < ncat ? (last + k) % ncat : last;
    char one[4096];
    int n = snprintf(
        one, sizeof one, "#EXTINF:-1 tvg-id=\"%s\" tvg-logo=\"%s\" group-title=\"%s\",%s\n%.*s/live/%.*s/%.*s/%s.ts\n",
        f[3].v, f[2].v, k < ncat ? cat[last].name : "", f[0].v, l[0], a[0], l[1], a[1], l[2], a[2], f[1].v);
    if (n < 0 || (size_t)n >= sizeof one)
      continue;
    if (o + (size_t)n + sizeof CUT_LINE >= cap) {
      char *t = cap < IPTV_MAX_BYTES ? realloc(out, cap * 2) : NULL;
      if (!t)
        goto full; /* (the first ones, then) */
      out = t;
      cap *= 2;
    }
    memcpy(out + o, one, (size_t)n + 1);
    o += (size_t)n;
    chans++;
  }
  if (!chans || (whole && ns < IPTV_MAX_BYTES && chans < IPTV_MAX_CHANNELS && !js_ended(at, e)))
    goto none;
  if (!js_ended(at, e)) {
  full:
    memcpy(out + o, CUT_LINE, sizeof CUT_LINE);
    o += sizeof CUT_LINE - 1;
  }
  free(cat);
  *len = o;
  return out;
none:
  free(cat);
  free(out);
  return NULL;
}
int iptv_url_ok(const char *url) {
  if (!url || !scheme_ok(url) || strlen(url) > IPTV_URL_MAX)
    return 0;
  for (const char *p = url; *p; p++)
    if ((unsigned char)*p <= 32 || *p == 127)
      return 0;
  size_t sch;
  const char *host;
  size_t hl;
  return authority(url, &sch, &host, &hl);
}
void iptv_url_label(const char *url, char *out, size_t cap) {
  if (!cap)
    return;
  out[0] = 0;
  size_t sch;
  const char *host;
  size_t hl;
  if (!url || !authority(url, &sch, &host, &hl))
    return;
  const char *cut =
      host[0] == '[' ? memchr(host, ']', hl) : memchr(host, ':', hl); /* (an IPv6 address keeps its colons) */
  if (cut)
    hl = (size_t)(cut - host) + (host[0] == '[');
  if (hl >= cap)
    hl = cap - 1;
  memcpy(out, host, hl);
  out[hl] = 0;
}
