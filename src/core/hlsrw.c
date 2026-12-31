#include "core/hlsrw.h"
#include "core/wsframe.h"
#include "sbcrypto.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define NAME_MAX_ 120 /* the longest file name kept at the end of a local address */
#define ABS_MAX 2000 /* an address longer than this stays as it is (its hex would not fit a request line we read) */
#define TAG_HEX 16 /* the address's tag: 8 bytes of HMAC-SHA256, so the proxy fetches only what it wrote itself */

static uint8_t key[16];
static int keyed;
void hls_set_key(const unsigned char k[16]) {
  memcpy(key, k, sizeof key);
  keyed = 1;
}
static void tag_of(unsigned id, const char *abs, char out[TAG_HEX + 1]) {
  char head[16];
  int hn = snprintf(head, sizeof head, "%u\n", id);
  size_t n = strlen(abs);
  uint8_t *msg = malloc((size_t)hn + n), mac[32];
  out[0] = 0;
  if (!msg)
    return;
  memcpy(msg, head, (size_t)hn);
  memcpy(msg + hn, abs, n);
  sbc_hmac_sha256(key, sizeof key, msg, (size_t)hn + n, mac);
  free(msg);
  static const char HX[] = "0123456789abcdef";
  for (int i = 0; i < TAG_HEX / 2; i++) {
    out[2 * i] = HX[mac[i] >> 4];
    out[2 * i + 1] = HX[mac[i] & 15];
  }
  out[TAG_HEX] = 0;
}

int hls_is_playlist(const char *body, size_t n) {
  size_t i = 0;
  if (n >= 3 && !memcmp(body, "\xEF\xBB\xBF", 3))
    i = 3;
  while (i < n && (body[i] == ' ' || body[i] == '\t' || body[i] == '\r' || body[i] == '\n'))
    i++;
  return n - i >= 7 && !memcmp(body + i, "#EXTM3U", 7);
}
static int has_scheme(const char *s) { /* "https:", "data:", "skd:": a colon before any / ? # */
  size_t n = strcspn(s, ":/?#");
  return n && s[n] == ':';
}
void hls_resolve(const char *base, const char *rel, char *out, size_t cap) {
  if (has_scheme(rel) || !strstr(base, "://")) {
    snprintf(out, cap, "%s", rel); /* absolute, or another scheme (data:, skd:): as it is */
    return;
  }
  const char *sch = strstr(base, "://"), *host = sch + 3, *path = host + strcspn(host, "/?#");
  if (!strncmp(rel, "//", 2))
    snprintf(out, cap, "%.*s:%s", (int)(sch - base), base, rel);
  else if (rel[0] == '/')
    snprintf(out, cap, "%.*s%s", (int)(path - base), base, rel);
  else {
    const char *q = path + strcspn(path, "?#"), *slash = q;
    if (rel[0] == '?') {
      snprintf(out, cap, "%.*s%s", (int)(q - base), base, rel);
      return;
    }
    while (slash > path && slash[-1] != '/')
      slash--;
    if (slash == path)
      snprintf(out, cap, "%.*s/%s", (int)(path - base), base, rel);
    else
      snprintf(out, cap, "%.*s%s", (int)(slash - base), base, rel);
  }
}
int hls_local(int port, unsigned id, const char *abs, char *out, size_t cap) {
  size_t n = strlen(abs);
  char tag[TAG_HEX + 1];
  if (!keyed || (strncasecmp(abs, "http://", 7) && strncasecmp(abs, "https://", 8)) || n > ABS_MAX)
    return 0;
  tag_of(id, abs, tag);
  if (!tag[0])
    return 0;
  int k = snprintf(out, cap, "http://127.0.0.1:%d/u/%u/%s/", port, id, tag);
  if (k < 0 || (size_t)k + n * 2 + 1 + NAME_MAX_ + 1 > cap) /* (the hex, a slash, the name, the NUL) */
    return 0;
  static const char HX[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[k++] = HX[(unsigned char)abs[i] >> 4];
    out[k++] = HX[(unsigned char)abs[i] & 15];
  }
  /* the file's name stays at the end: players guess the container from it */
  const char *q = abs + strcspn(abs, "?#"), *sl = q;
  while (sl > abs && sl[-1] != '/')
    sl--;
  size_t nl = (size_t)(q - sl);
  if (nl > NAME_MAX_ || sl <= strstr(abs, "://") + 3)
    nl = 0;
  out[k++] = '/';
  for (size_t i = 0; i < nl; i++) /* (a space or a quote in it would break the request line) */
    out[k++] = strchr("-._~%", sl[i]) || (sl[i] >= '0' && sl[i] <= '9') || ((sl[i] | 32) >= 'a' && (sl[i] | 32) <= 'z')
                   ? sl[i]
                   : '_';
  out[k] = 0;
  return 1;
}
/* 1 http, 2 https, 0 neither (or a port that is not one); its host as written, and its port */
static int origin_of(const char *u, const char **host, size_t *hl, int *port) {
  int tls = !strncasecmp(u, "https://", 8);
  if (!tls && strncasecmp(u, "http://", 7))
    return 0;
  const char *h = u + (tls ? 8 : 7), *end = h + strcspn(h, "/?#");
  for (const char *p = h; p < end; p++)
    if (*p == '@')
      h = p + 1; /* (user:password@) */
  const char *d = end;
  while (d > h && d[-1] >= '0' && d[-1] <= '9')
    d--;
  *port = tls ? 443 : 80;
  if (d > h && d[-1] == ':') {
    if (d == end || end - d > 5)
      return 0;
    *port = atoi(d);
    end = d - 1;
  }
  *host = h;
  *hl = (size_t)(end - h);
  return *hl ? 1 + tls : 0;
}
int hls_same_origin(const char *a, const char *b) {
  const char *ha, *hb;
  size_t la, lb;
  int pa, pb, sa = origin_of(a, &ha, &la, &pa), sb = origin_of(b, &hb, &lb, &pb);
  return sa && sa == sb && pa == pb && la == lb && !strncasecmp(ha, hb, la);
}
void hls_strip_creds(char *hdrs) {
  static const char *const CRED[] = { "cookie", "authorization", "proxy-authorization" };
  char *out = hdrs;
  for (char *p = hdrs; *p;) {
    size_t l = strcspn(p, "\n"), sp = strspn(p, " \t\r"), k = sp + strcspn(p + sp, ":\n");
    l += p[l] == '\n';
    while (k > sp && (p[k - 1] == ' ' || p[k - 1] == '\t'))
      k--;
    int cred = 0;
    for (size_t i = 0; i < sizeof CRED / sizeof *CRED; i++)
      cred |= strlen(CRED[i]) == k - sp && !strncasecmp(p + sp, CRED[i], k - sp);
    if (!cred) {
      memmove(out, p, l);
      out += l;
    }
    p += l;
  }
  *out = 0;
}
static int hexv(char c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}
int hls_url_login(const char *url, char *bare, size_t cap, char *hdr, size_t hcap) {
  size_t s = !strncasecmp(url, "http://", 7) ? 7 : !strncasecmp(url, "https://", 8) ? 8 : 0;
  const char *u = url + s, *end = u + strcspn(u, "/?#"), *at = NULL;
  for (const char *p = u; s && p < end; p++)
    if (*p == '@')
      at = p;
  if (!at || at == u)
    return 0;
  unsigned char login[260];
  int n = 0, colon = 0;
  for (const char *p = u; p < at; p++) { /* (%40 is an @ in it) */
    if (n >= (int)sizeof login - 1)
      return 0;
    int a = *p == '%' && at - p > 2 ? hexv(p[1]) : -1, b = a >= 0 ? hexv(p[2]) : -1;
    colon |= *p == ':';
    login[n++] = (unsigned char)(b >= 0 ? a << 4 | b : *p);
    p += b >= 0 ? 2 : 0;
  }
  if (!colon)
    login[n++] = ':'; /* (a name alone: an empty password) */
  char b64[4 * ((sizeof login + 2) / 3) + 1];
  ws_b64(login, n, b64);
  int h = snprintf(hdr, hcap, "Authorization: Basic %s\n", b64), k = snprintf(bare, cap, "%.*s%s", (int)s, url, at + 1);
  return h > 0 && (size_t)h < hcap && k > 0 && (size_t)k < cap;
}
int hls_local_parse(const char *path, unsigned *id, char *url, size_t cap) {
  int at = 0;
  if (!keyed || sscanf(path, "/u/%u/%n", id, &at) != 1 || !at || strcspn(path + at, "/") != TAG_HEX)
    return 0;
  const char *t = path + at, *h = t + TAG_HEX + 1;
  if (h[-1] != '/')
    return 0;
  size_t n = strcspn(h, "/?#");
  if (!n || n % 2 || n / 2 >= cap)
    return 0;
  for (size_t i = 0; i < n; i += 2) {
    int a = hexv(h[i]), b = hexv(h[i + 1]);
    if (a < 0 || b < 0 || !(a | b))
      return 0;
    url[i / 2] = (char)(a << 4 | b);
  }
  url[n / 2] = 0;
  if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8))
    return 0;
  char want[TAG_HEX + 1];
  tag_of(*id, url, want);
  unsigned d = !want[0];
  for (int i = 0; i < TAG_HEX; i++) /* (compared in constant time) */
    d |= (unsigned)(want[i] ^ t[i]);
  return !d;
}

typedef struct {
  char *p;
  size_t n, cap;
  int oom;
} Buf;
static void put(Buf *b, const char *s, size_t n) {
  if (b->oom)
    return;
  if (b->n + n + 1 > b->cap) {
    size_t c = b->cap ? b->cap : 4096;
    while (c < b->n + n + 1)
      c *= 2;
    char *p = realloc(b->p, c);
    if (!p) {
      b->oom = 1;
      return;
    }
    b->p = p;
    b->cap = c;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}
static int attr_start(const char *s,
                      size_t j) { /* an attribute's name starts at j: first, or after ':' or ',' and blanks */
  while (j && (s[j - 1] == ' ' || s[j - 1] == '\t'))
    j--;
  return !j || s[j - 1] == ':' || s[j - 1] == ',';
}
static void put_addr(Buf *b, const char *rel, size_t n, const char *base, int port, unsigned id) {
  char r[ABS_MAX + 1], abs[ABS_MAX * 2 + 64], loc[ABS_MAX * 2 + 256];
  if (n > ABS_MAX) {
    put(b, rel, n);
    return;
  }
  memcpy(r, rel, n);
  r[n] = 0;
  hls_resolve(base, r, abs, sizeof abs);
  if (hls_local(port, id, abs, loc, sizeof loc))
    put(b, loc, strlen(loc));
  else
    put(b, abs, strlen(abs)); /* (at least not asked of the playlist's local address) */
}
char *hls_rewrite(const char *body, size_t n, const char *base, int port, unsigned id, size_t *outLen) {
  Buf b = { 0 };
  put(&b, "", 0);
  /* a byte-order mark before #EXTM3U (hls_is_playlist takes one) is dropped: kept, the first line would read as an
     address and the player would get a playlist that does not start with #EXTM3U */
  for (size_t i = n >= 3 && !memcmp(body, "\xEF\xBB\xBF", 3) ? 3 : 0; i < n;) {
    size_t e = i;
    while (e < n && body[e] != '\n')
      e++;
    size_t l = e - i;
    if (l && body[i + l - 1] == '\r')
      l--;
    const char *s = body + i;
    size_t a = 0, z = l;
    while (a < z && (s[a] == ' ' || s[a] == '\t'))
      a++;
    while (z > a && (s[z - 1] == ' ' || s[z - 1] == '\t'))
      z--;
    if (a == z)
      put(&b, s, l);
    else if (s[a] != '#')
      put_addr(&b, s + a, z - a, base, port, id); /* a variant's playlist, a segment */
    else if (z - a > 4 && !strncmp(s + a, "#EXT", 4)) { /* a tag: its URI="..." (a key, a map, a rendition) */
      size_t k = 0;
      for (;;) {
        const char *u = NULL;
        for (size_t j = k; j + 5 <= l; j++)
          if (!memcmp(s + j, "URI=\"", 5) && attr_start(s, j)) {
            u = s + j + 5;
            break;
          }
        const char *q = u ? memchr(u, '"', (size_t)(s + l - u)) : NULL;
        if (!q)
          break;
        put(&b, s + k, (size_t)(u - s) - k);
        put_addr(&b, u, (size_t)(q - u), base, port, id);
        k = (size_t)(q - s);
      }
      put(&b, s + k, l - k);
    } else
      put(&b, s, l);
    put(&b, "\n", 1);
    i = e < n ? e + 1 : n;
  }
  if (b.oom) {
    free(b.p);
    return NULL;
  }
  *outLen = b.n;
  return b.p;
}
