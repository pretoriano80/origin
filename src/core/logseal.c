/* Log text scrubbing and sealing. The scrubbing follows the web app's helper rule for rule. The patterns are those
   regular expressions written out by hand, pass after pass in the same order, with their exact matching rules (greedy
   runs, word boundaries on ASCII letters, digits and '_', lengths counted in UTF-16 units, JavaScript's whitespace
   set). */
#include "core/logseal.h"
#include "sbcrypto.h"
#include "uecc/uECC.h"
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>

typedef struct {
  char *p;
  size_t n, cap;
} Buf;
static void b_put(Buf *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) {
    size_t cap = (b->n + n + 1) * 2 + 64;
    char *np = realloc(b->p, cap);
    if (!np)
      return; /* no memory: the text stops here (b_done then gives what was kept) */
    b->p = np;
    b->cap = cap;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}
static void b_str(Buf *b, const char *s) {
  b_put(b, s, strlen(s));
}
static char *b_done(Buf *b) {
  if (!b->p && (b->p = malloc(1)))
    b->p[0] = 0;
  return b->p;
}

static int is_alpha(int c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
static int is_digit(int c) {
  return c >= '0' && c <= '9';
}
static int is_alnum(int c) {
  return is_alpha(c) || is_digit(c);
}
static int is_word(int c) {
  return is_alnum(c) || c == '_';
}
static int is_hex(int c) {
  return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
/* the byte length of the UTF-8 character at s (1 for a stray byte) and its code point */
static int u8(const unsigned char *s, uint32_t *cp) {
  if (s[0] < 0x80) {
    *cp = s[0];
    return 1;
  }
  if ((s[0] & 0xe0) == 0xc0 && (s[1] & 0xc0) == 0x80) {
    *cp = ((s[0] & 0x1fu) << 6) | (s[1] & 0x3f);
    return 2;
  }
  if ((s[0] & 0xf0) == 0xe0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80) {
    *cp = ((s[0] & 0x0fu) << 12) | ((s[1] & 0x3fu) << 6) | (s[2] & 0x3f);
    return 3;
  }
  if ((s[0] & 0xf8) == 0xf0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80 && (s[3] & 0xc0) == 0x80) {
    *cp = ((s[0] & 0x07u) << 18) | ((s[1] & 0x3fu) << 12) | ((s[2] & 0x3fu) << 6) | (s[3] & 0x3f);
    return 4;
  }
  *cp = s[0];
  return 1;
}
static int js_space(uint32_t c) {
  return c == ' ' || (c >= 9 && c <= 13) || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
         c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000 || c == 0xfeff;
}
static int units(uint32_t cp) {
  return cp > 0xffff ? 2 : 1;
} /* a JavaScript string's length counts UTF-16 units */
/* a character that may sit in a link: [^\s"'<>] (plus extra excluded ASCII bytes) */
static int link_ch(const unsigned char *s, const char *extra, int *n) {
  uint32_t cp;
  *n = u8(s, &cp);
  if (!s[0] || js_space(cp) || cp == '"' || cp == '\'' || cp == '<' || cp == '>')
    return 0;
  return !(cp < 128 && extra && strchr(extra, (int)cp));
}
static size_t scheme_len(const char *s) {
  if (!strncmp(s, "https://", 8))
    return 8;
  if (!strncmp(s, "http://", 7))
    return 7;
  return 0;
}

/* [A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}: the end of a match starting at s, or 0 */
static int local_ch(int c) {
  return is_alnum(c) || c == '.' || c == '_' || c == '%' || c == '+' || c == '-';
}
static int dom_ch(int c) {
  return is_alnum(c) || c == '.' || c == '-';
}
static size_t email_at(const char *s) {
  size_t i = 0;
  while (local_ch((unsigned char)s[i]))
    i++;
  if (!i || s[i] != '@')
    return 0;
  const char *d = s + i + 1;
  size_t D = 0;
  while (dom_ch((unsigned char)d[D]))
    D++;
  for (size_t e = D ? D - 1 : 0; e >= 1 && e < D; e--) {
    if (d[e] != '.')
      continue;
    size_t L = 0;
    while (is_alpha((unsigned char)d[e + 1 + L]))
      L++;
    if (L >= 2)
      return i + 1 + e + 1 + L;
  }
  return 0;
}
static char *pass_email(const char *s, const char *rep) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    if (local_ch((unsigned char)s[i])) {
      size_t m = email_at(s + i);
      if (m) {
        b_str(&b, rep);
        i += m;
        continue;
      }
      size_t j = i;
      while (local_ch((unsigned char)s[j]))
        j++;
      b_put(&b, s + i, j - i);
      i = j;
      continue;
    } /* every later start in this run meets the same '@' (or none): no match either */
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}

/* the name of the user's own folder ("/Users/<name>/", "C:\\Users\\<name>\\", "/home/<name>/"), often a real name, as
   "~": the length of what stays before the name, or 0 when no such folder starts at s */
static size_t home_at(const char *s, size_t *name) {
  static const char *DIRS[] = { "Users", "home" };
  if (s[0] != '/' && s[0] != '\\')
    return 0;
  for (size_t d = 0; d < sizeof DIRS / sizeof DIRS[0]; d++) {
    size_t l = strlen(DIRS[d]);
    if (strncmp(s + 1, DIRS[d], l) || (s[1 + l] != '/' && s[1 + l] != '\\'))
      continue;
    const char *n = s + l + 2;
    *name = strcspn(n, "/\\\"<>|:*?\r\n\t");
    if (!*name || *n == ' ' || *name > 100 || (n[*name] != '/' && n[*name] != '\\') ||
        (*name == 6 && !strncmp(n, "Shared", 6)))
      return 0;
    return l + 2;
  }
  return 0;
}
static char *pass_home(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    size_t name,
        keep = !i || !(is_word((unsigned char)s[i - 1]) || s[i - 1] == '.' || s[i - 1] == '-') /* (not in a link) */
                   ? home_at(s + i, &name)
                   : 0;
    if (keep) {
      b_put(&b, s + i, keep);
      b_str(&b, "~");
      i += keep + name;
      continue;
    }
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}

/* ---- the app log line (kept on the TV) ---- */
char *logscrub_line(const char *line) {
  size_t n = strlen(line);
  if (n > 2000) {
    n = 2000;
    while (n && ((unsigned char)line[n] & 0xc0) == 0x80)
      n--;
  } /* .slice(0, 2000) */
  char *s = malloc(n + 1);
  memcpy(s, line, n);
  s[n] = 0;
  /* (https?:\/\/[^\s"'<>?#]+)[?#][^\s"'<>]* -> $1?… */
  {
    Buf b = { 0 };
    size_t i = 0;
    while (i < n) {
      size_t sl = scheme_len(s + i), j = i + sl;
      int k, any = 0;
      if (sl) {
        while (link_ch((unsigned char *)s + j, "?#", &k)) {
          j += k;
          any = 1;
        }
      }
      if (sl && any && (s[j] == '?' || s[j] == '#')) {
        b_put(&b, s + i, j - i);
        b_str(&b, "?\xe2\x80\xa6");
        j++;
        while (link_ch((unsigned char *)s + j, NULL, &k))
          j += k;
        i = j;
        continue;
      }
      b_put(&b, s + i, 1);
      i++;
    }
    free(s);
    s = b_done(&b);
    n = strlen(s);
  }
  /* [A-Za-z0-9_\-]{24,} -> … */
  {
    Buf b = { 0 };
    size_t i = 0;
    while (i < n) {
      size_t j = i;
      while (is_word((unsigned char)s[j]) || s[j] == '-')
        j++;
      if (j - i >= 24) {
        b_str(&b, "\xe2\x80\xa6");
        i = j;
        continue;
      }
      if (j > i) {
        b_put(&b, s + i, j - i);
        i = j;
        continue;
      }
      b_put(&b, s + i, 1);
      i++;
    }
    free(s);
    s = b_done(&b);
  }
  {
    char *t = pass_email(s, "<email>");
    free(s);
    s = t;
  }
  if (s) {
    char *t = pass_home(s);
    free(s);
    s = t;
  }
  for (char *p = s; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (c <= 8 || (c >= 11 && c <= 31))
      *p = ' ';
  }
  return s;
}

/* ---- the shared bundle ---- */
static const char *KW[] = { "authKey",       "auth_key", "apikey", "api_key", "token", "access_token",
                            "refresh_token", "password", "passwd", "secret",  "bearer" };
static int g2_ch(const unsigned char *s, int *n) {
  uint32_t cp;
  *n = u8(s, &cp);
  return s[0] && (cp == '"' || cp == '\'' || cp == ':' || cp == '=' || js_space(cp));
}
static int g3_ch(const unsigned char *s, int *n, int *u) {
  uint32_t cp;
  *n = u8(s, &cp);
  *u = units(cp);
  return s[0] && !js_space(cp) && !strchr("\"'&,;<>", (int)(cp < 128 ? cp : 1));
}
/* (authKey|…|bearer)(["'\s:=]+)([^\s"'&,;<>]{4,}) gi -> $1$2[redacted] */
static char *pass_keys(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    int hit = 0;
    for (size_t w = 0; w < sizeof KW / sizeof KW[0] && !hit; w++) {
      size_t kl = strlen(KW[w]);
      if (strncasecmp(s + i, KW[w], kl))
        continue;
      size_t ends[256];
      int ne = 0;
      size_t j = i + kl;
      int k;
      while (ne < 256 && g2_ch((const unsigned char *)s + j, &k)) {
        j += k;
        ends[ne++] = j;
      }
      for (int e = ne - 1; e >= 0 && !hit; e--) { /* the greedy run first, then shorter */
        size_t g = ends[e];
        int u, cnt = 0;
        while (g3_ch((const unsigned char *)s + g, &k, &u)) {
          g += k;
          cnt += u;
        }
        if (cnt >= 4) {
          b_put(&b, s + i, ends[e] - i);
          b_str(&b, "[redacted]");
          i = g;
          hit = 1;
        }
      }
    }
    if (!hit) {
      b_put(&b, s + i, 1);
      i++;
    }
  }
  return b_done(&b);
}
static int seg_bad(const char *s, size_t n) {
  size_t u = 0;
  for (size_t i = 0; i < n;) {
    uint32_t cp;
    int k = u8((const unsigned char *)s + i, &cp);
    u += units(cp);
    i += k;
  }
  if (u >= 20)
    return 1;
  for (size_t i = 0; i < n; i++)
    if (s[i] == '=' || s[i] == '|' || s[i] == '%')
      return 1;
  if (n < 16)
    return 0;
  for (size_t i = 0; i < n; i++)
    if (!(is_alnum((unsigned char)s[i]) || s[i] == '+' || s[i] == '_' || s[i] == '-'))
      return 0;
  return 1;
}
/* a link keeps its scheme, host and plain path; credentials, query, fragment and token-like parts go */
static void link_clean(Buf *b, const char *u, size_t n) {
  size_t sl = scheme_len(u), h = sl, j = sl;
  while (j < n && u[j] != '@' && u[j] != '/')
    j++;
  if (j < n && u[j] == '@' && j + 1 < n && u[j + 1] != '/' && u[j + 1] != '?' && u[j + 1] != '#')
    h = j + 1; /* (?:[^@\/]*@)? when a host follows */
  size_t he = h;
  while (he < n && u[he] != '/' && u[he] != '?' && u[he] != '#')
    he++;
  if (he == h) {
    b_str(b, "[link]");
    return;
  }
  size_t pe = he;
  while (pe < n && u[pe] != '?' && u[pe] != '#')
    pe++;
  b_put(b, u, sl);
  b_put(b, u + h, he - h);
  if (pe == he)
    return;
  for (size_t a = he;;) { /* split('/') of the path: its first part is the empty one before the leading '/' */
    size_t z = a;
    while (z < pe && u[z] != '/')
      z++;
    if (seg_bad(u + a, z - a))
      b_str(b, "[\xe2\x80\xa6]");
    else
      b_put(b, u + a, z - a);
    if (z >= pe)
      break;
    b_put(b, "/", 1);
    a = z + 1;
  }
}
static char *pass_links(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    size_t sl = scheme_len(s + i), j = i + sl;
    int k;
    if (sl && link_ch((const unsigned char *)s + j, NULL, &k)) {
      while (link_ch((const unsigned char *)s + j, NULL, &k))
        j += k;
      link_clean(&b, s + i, j - i);
      i = j;
      continue;
    }
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}
static int wb(const char *s, size_t i, size_t n) {
  int a = i > 0 && is_word((unsigned char)s[i - 1]), c = i < n && is_word((unsigned char)s[i]);
  return a != c;
} /* \b */
/* \b(?:\d{1,3}\.){3}\d{1,3}\b -> [ip] */
static size_t ip_at(const char *s, size_t i, size_t n) {
  if (!wb(s, i, n))
    return 0;
  size_t j = i;
  for (int g = 0; g < 4; g++) {
    size_t d = j;
    while (is_digit((unsigned char)s[j]))
      j++;
    if (j == d || j - d > 3)
      return 0;
    if (g < 3) {
      if (s[j] != '.')
        return 0;
      j++;
    }
  }
  return wb(s, j, n) ? j - i : 0;
}
static char *pass_ip(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    size_t m = is_digit((unsigned char)s[i]) ? ip_at(s, i, n) : 0;
    if (m) {
      b_str(&b, "[ip]");
      i += m;
      continue;
    }
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}
/* \b[0-9a-fA-F]{40}\b -> the first 8 and … */
static char *pass_hash(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    if (is_hex((unsigned char)s[i]) && wb(s, i, n) && i + 40 <= n) {
      size_t j = i;
      while (j < i + 40 && is_hex((unsigned char)s[j]))
        j++;
      if (j == i + 40 && wb(s, j, n)) {
        b_put(&b, s + i, 8);
        b_str(&b, "\xe2\x80\xa6");
        i = j;
        continue;
      }
    }
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}
/* \b(?=[A-Za-z0-9+_-]*\d)(?=[A-Za-z0-9+_-]*[A-Za-z])[A-Za-z0-9+_-]{24,}={0,2} -> [redacted] */
static int tok_ch(int c) {
  return is_alnum(c) || c == '+' || c == '_' || c == '-';
}
static char *pass_tokens(const char *s) {
  Buf b = { 0 };
  size_t i = 0, n = strlen(s);
  while (i < n) {
    if (tok_ch((unsigned char)s[i]) && wb(s, i, n)) {
      size_t j = i;
      int dg = 0, al = 0;
      while (tok_ch((unsigned char)s[j])) {
        dg |= is_digit((unsigned char)s[j]);
        al |= is_alpha((unsigned char)s[j]);
        j++;
      }
      if (j - i >= 24 && dg && al) {
        if (s[j] == '=')
          j++;
        if (s[j] == '=')
          j++;
        b_str(&b, "[redacted]");
        i = j;
        continue;
      }
    }
    b_put(&b, s + i, 1);
    i++;
  }
  return b_done(&b);
}
char *logscrub_share(const char *text) {
  char *(*passes[])(const char *) = { pass_keys, pass_links, NULL, pass_home, pass_ip, pass_hash, pass_tokens };
  char *s = text ? strdup(text) : NULL;
  for (size_t p = 0; s && p < sizeof passes / sizeof passes[0]; p++) {
    char *t = passes[p] ? passes[p](s) : pass_email(s, "[email]");
    free(s);
    s = t; /* (NULL when a pass had no memory: the text is not given out unscrubbed) */
  }
  return s;
}

/* ---- the code and the seal ---- */
int plat_random(void *buf, int n); /* (platform/plat.h) */
static int rnd(unsigned char *b, size_t n) {
  return plat_random(b, (int)n);
}
static int ecc_rng(uint8_t *dest, unsigned size) {
  return rnd(dest, size);
}
int logseal_code(char out[5]) {
  static const char A[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
  unsigned char b[4];
  if (!rnd(b, 4))
    return 0;
  for (int i = 0; i < 4; i++)
    out[i] = A[b[i] & 31]; /* 256 = 8 x 32: no bias */
  out[4] = 0;
  return 1;
}
static unsigned char *gzip_of(const char *text, size_t len, size_t *outLen) { /* as zlib.gzipSync */
  z_stream z;
  memset(&z, 0, sizeof z);
  if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK)
    return NULL;
  uLong cap = deflateBound(&z, (uLong)len);
  unsigned char *gz = malloc(cap);
  if (!gz) {
    deflateEnd(&z);
    return NULL;
  }
  z.next_in = (Bytef *)text;
  z.avail_in = (uInt)len;
  z.next_out = gz;
  z.avail_out = (uInt)cap;
  int rc = deflate(&z, Z_FINISH);
  *outLen = z.total_out;
  deflateEnd(&z);
  if (rc != Z_STREAM_END) {
    free(gz);
    return NULL;
  }
  return gz;
}
static char *b64(const unsigned char *d, size_t n) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *o = malloc((n + 2) / 3 * 4 + 1), *p = o;
  if (!o)
    return NULL;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    *p++ = A[v >> 18 & 63];
    *p++ = A[v >> 12 & 63];
    *p++ = i + 1 < n ? A[v >> 6 & 63] : '=';
    *p++ = i + 2 < n ? A[v & 63] : '=';
  }
  *p = 0;
  return o;
}
size_t logseal_unb64(const char *s, unsigned char *out, size_t cap) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  uint32_t v = 0;
  int bits = 0;
  size_t n = 0;
  for (; *s && n < cap; s++) {
    const char *k = *s == '=' ? NULL : strchr(A, *s);
    if (!k)
      continue;
    v = v << 6 | (uint32_t)(k - A);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out[n++] = (unsigned char)(v >> bits);
    }
  }
  return n;
}
/* ---- the recipients: src/core/logkeys.inc, one reviewed line per person who may read shared logs ---- */
#define LOGKEY(pub, who) { pub, who },
static const struct {
  const char *pub, *who;
} KEYS[] = {
#include "core/logkeys.inc"
};
#define NKEYS (sizeof KEYS / sizeof KEYS[0])
typedef char logkeys_fit_the_page[NKEYS <= LOGSEAL_MAX_RECIPIENTS ? 1 : -1];
size_t logkeys_count(void) {
  return NKEYS;
}
int logkeys_get(size_t i, unsigned char pub[65], const char **who) {
  if (i >= NKEYS)
    return 0;
  if (who)
    *who = KEYS[i].who;
  return logseal_unb64(KEYS[i].pub, pub, 65) == 65 && strlen(KEYS[i].pub) == 88 && pub[0] == 4 &&
         uECC_valid_public_key(pub + 1, uECC_secp256r1());
}
size_t logkeys_load(unsigned char (*pubs)[65], size_t cap) {
  size_t n = 0;
  for (size_t i = 0; i < NKEYS && n < cap; i++)
    if (logkeys_get(i, pubs[n], NULL))
      n++;
  return n;
}

/* ---- the seal: one content key for the text, wrapped once for each recipient ---- */
#define WRAP 64 /* per recipient: key id (4) | iv (12) | wrapped content key (32) | tag (16) */
char *logseal_seal(const char *code, const unsigned char (*pubs)[65], size_t nr, const char *text, size_t len) {
  if (!nr || nr > LOGSEAL_MAX_RECIPIENTS || strlen(code) > 16)
    return NULL;
  const struct uECC_Curve_t *cv = uECC_secp256r1();
  uECC_set_rng(ecc_rng);
  for (size_t r = 0; r < nr; r++)
    if (pubs[r][0] != 4 || !uECC_valid_public_key(pubs[r] + 1, cv))
      return NULL;
  size_t gl;
  unsigned char *gz = gzip_of(text, len, &gl);
  if (!gz)
    return NULL;
  /* the page holds ~64 KB: keep the newest part. Text compresses unevenly (the newest lines may hardly compress), so
     the cut is estimated again until it fits */
  size_t from = 0;
  for (int k = 0; gl > 40000 && k < 12; k++) {
    size_t have = len - from, keep = (size_t)((double)have * 40000 / gl * (k ? 0.9 : 1.0));
    if (keep >= have)
      keep = have - have / 10;
    from = len - keep;
    while (from < len && ((unsigned char)text[from] & 0xc0) == 0x80)
      from++;
    free(gz);
    gz = gzip_of(text + from, len - from, &gl);
    if (!gz)
      return NULL;
  }
  if (gl > 40000) { /* (still over: the newest 39 000 bytes, which gzip cannot grow past 40 000) */
    from = len > 39000 ? len - 39000 : 0;
    while (from < len && ((unsigned char)text[from] & 0xc0) == 0x80)
      from++;
    free(gz);
    gz = gzip_of(text + from, len - from, &gl);
    if (!gz)
      return NULL;
  }
  size_t hl = 5 + 65 + WRAP * nr, n = hl + 12 + 16 + gl;
  unsigned char *out = malloc(n);
  if (!out) {
    free(gz);
    return NULL;
  }
  uint8_t priv[32], cek[32], kek[32], shared[32], h[32];
  char *r = NULL;
  size_t prl = strlen(code) + 40, aadl = 5 + strlen(code) + 1 + hl + 1;
  char *pre = malloc(prl + 65 + 65 + 32);
  uint8_t *aad = malloc(aadl);
  if (!pre || !aad)
    goto done;
  memcpy(out, "SBL4", 4);
  out[4] = (unsigned char)nr;
  out[5] = 4;
  if (!uECC_make_key(out + 6, priv, cv) || !rnd(cek, 32))
    goto done;
  for (size_t i = 0; i < nr; i++) {
    unsigned char *w = out + 70 + WRAP * i;
    if (!uECC_shared_secret(pubs[i] + 1, priv, shared, cv))
      goto done;
    int pl = snprintf(pre, prl, "stremioorigin-logs-v2|%s|", code);
    memcpy(pre + pl, out + 5, 65); /* the one-time key, then this recipient's key, then the shared secret */
    memcpy(pre + pl + 65, pubs[i], 65);
    memcpy(pre + pl + 130, shared, 32);
    sbc_sha256(pre, (size_t)pl + 162, kek);
    sbc_sha256(pubs[i], 65, h);
    memcpy(w, h, 4);
    if (!rnd(w + 4, 12))
      goto done;
    char wa[32]; /* "SBL4w|" and a code of at most 16 characters */
    int wl = snprintf(wa, sizeof wa, "SBL4w|%s", code);
    if (wl < 0 || (size_t)wl >= sizeof wa)
      goto done;
    sbc_gcm_encrypt(kek, 256, w + 4, (const uint8_t *)wa, (size_t)wl, cek, 32, w + 16, w + 48);
  }
  if (!rnd(out + hl, 12))
    goto done;
  int al = snprintf((char *)aad, aadl, "SBL4|%s|", code);
  memcpy(aad + al, out, hl); /* the whole header is signed: no recipient can be added, dropped or swapped */
  sbc_gcm_encrypt(cek, 256, out + hl, aad, (size_t)al + hl, gz, gl, out + hl + 28, out + hl + 12);
  r = b64(out, n);
done:
  memset(priv, 0, sizeof priv);
  memset(cek, 0, sizeof cek);
  memset(kek, 0, sizeof kek);
  memset(shared, 0, sizeof shared);
  free(pre);
  free(aad);
  free(gz);
  free(out);
  return r;
}
