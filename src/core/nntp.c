#include "core/nntp.h"
#include "core/net.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define CONNECT_MS 10000
#define LOOK_MS 500 /* how often a wait looks whether it is still wanted */
#define BODY_MAX (4 << 20) /* a part is under 1 MB; one far larger is not a part of a film */

struct NntpConn {
  NetSock *s;
  int waitMs, quiet; /* how long to wait for the next bytes; the last wait ended with none */
  const volatile int *stop;
  char buf[65536];
  size_t at, len;
};

static int hexv(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}
static void pct_decode(const char *p, size_t n, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap; i++) {
    if (p[i] == '%' && i + 2 < n && hexv((unsigned char)p[i + 1]) >= 0 && hexv((unsigned char)p[i + 2]) >= 0) {
      out[o++] = (char)(hexv((unsigned char)p[i + 1]) << 4 | hexv((unsigned char)p[i + 2]));
      i += 2;
    } else
      out[o++] = p[i];
  }
  out[o] = 0;
}
int nntp_server_parse(const char *s, NntpServer *out) {
  memset(out, 0, sizeof *out);
  while (*s == ' ')
    s++;
  out->tls = 1;
  if (!strncasecmp(s, "nntps://", 8))
    s += 8;
  else if (!strncasecmp(s, "snews://", 8))
    s += 8;
  else if (!strncasecmp(s, "nntp://", 7)) {
    s += 7;
    out->tls = 0;
  } else if (!strncasecmp(s, "news://", 7)) {
    s += 7;
    out->tls = 0;
  } else if (strstr(s, "://"))
    return 0;
  size_t end = strcspn(s, " \t\r\n");
  const char *e = s + end;
  for (const char *t = e; *t; t++)
    if (!isspace((unsigned char)*t))
      return 0;
  const char *at = NULL;
  for (const char *p = s; p < e; p++) /* the last '@' before the path: a password may hold one, encoded or not */
    if (*p == '@')
      at = p;
    else if (*p == '/' && at)
      break;
  const char *h = s;
  if (at) {
    const char *colon = memchr(s, ':', (size_t)(at - s));
    pct_decode(s, colon ? (size_t)(colon - s) : (size_t)(at - s), out->user, sizeof out->user);
    if (colon)
      pct_decode(colon + 1, (size_t)(at - colon - 1), out->pass, sizeof out->pass);
    h = at + 1;
  }
  const char *he = h;
  while (he < e && *he != ':' && *he != '/')
    he++;
  if (he == h || (size_t)(he - h) >= sizeof out->host)
    return 0;
  memcpy(out->host, h, (size_t)(he - h));
  out->host[he - h] = 0;
  for (char *c = out->host; *c; c++)
    if (!(isalnum((unsigned char)*c) || *c == '.' || *c == '-' || *c == '_'))
      return 0;
  out->port = out->tls ? 563 : 119;
  const char *p = he;
  if (p < e && *p == ':') {
    long v = strtol(p + 1, NULL, 10);
    if (v <= 0 || v > 65535)
      return 0;
    out->port = (int)v;
    p++;
    while (p < e && isdigit((unsigned char)*p))
      p++;
  }
  out->conns = 4;
  if (p < e && *p == '/') {
    long v = strtol(p + 1, NULL, 10);
    if (v > 0)
      out->conns = v > 50 ? 50 : (int)v;
  }
  return 1;
}
static void pct_encode(const char *s, char *out, size_t cap) {
  size_t o = 0;
  for (; *s && o + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
      out[o++] = (char)c;
    else
      o += (size_t)snprintf(out + o, cap - o, "%%%02X", c);
  }
  out[o] = 0;
}
void nntp_server_format(const NntpServer *sv, char *out, size_t cap) {
  char u[400] = "", p[400] = "";
  pct_encode(sv->user, u, sizeof u);
  pct_encode(sv->pass, p, sizeof p);
  snprintf(out, cap, "%s://%s%s%s%s%s:%d/%d", sv->tls ? "nntps" : "nntp", u, p[0] ? ":" : "", p, u[0] ? "@" : "",
           sv->host, sv->port, sv->conns);
}
void nntp_server_label(const NntpServer *sv, char *out, size_t cap) {
  snprintf(out, cap, "%s:%d (%s, %d)", sv->host, sv->port, sv->tls ? "TLS" : "plain", sv->conns);
}

/* ---- the connection ---- */
static long long now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int fill(NntpConn *c) {
  if (c->at && c->at == c->len)
    c->at = c->len = 0;
  if (c->at > 0 && c->len == sizeof c->buf) {
    memmove(c->buf, c->buf + c->at, c->len - c->at);
    c->len -= c->at;
    c->at = 0;
  }
  if (c->len == sizeof c->buf)
    return 0;
  long k = -2;
  for (long long end = now_ms() + c->waitMs, left; k == -2 && !(c->stop && *c->stop) && (left = end - now_ms()) > 0;)
    k = net_sock_recv(c->s, c->buf + c->len, sizeof c->buf - c->len, (int)(left < LOOK_MS ? left : LOOK_MS));
  c->quiet = k == -2 && !(c->stop && *c->stop);
  if (k <= 0)
    return 0;
  c->len += (size_t)k;
  return 1;
}
/* the next line without its CR LF into out (cut to cap); 0 when the connection broke */
static int get_line(NntpConn *c, char *out, size_t cap, size_t *outLen) {
  size_t o = 0;
  for (;;) {
    char *nl = c->at < c->len ? memchr(c->buf + c->at, '\n', c->len - c->at) : NULL;
    size_t take = nl ? (size_t)(nl - (c->buf + c->at)) : c->len - c->at;
    size_t room = o + take < cap ? take : (cap > o ? cap - o - 1 : 0);
    memcpy(out + o, c->buf + c->at, room);
    o += room;
    c->at += take + (nl ? 1 : 0);
    if (nl)
      break;
    if (!fill(c))
      return 0;
  }
  if (o && out[o - 1] == '\r')
    o--;
  out[o] = 0;
  if (outLen)
    *outLen = o;
  return 1;
}
static int code_of(const char *l) {
  return isdigit((unsigned char)l[0]) && isdigit((unsigned char)l[1]) && isdigit((unsigned char)l[2])
             ? (l[0] - '0') * 100 + (l[1] - '0') * 10 + (l[2] - '0')
             : -1;
}
/* a refusal that is about the account's connections, not its sign-in: servers say so with 400, 481, 482 or 502 alike,
   and only the text tells ("481 too many connections", "502 Connection limit exceeded"); a "connection" alone does not
   ("481 Connection refused: wrong password") */
static int too_many(const char *l) {
  return strcasestr(l, "too many") || strcasestr(l, "connections") || strcasestr(l, "connection limit");
}
static int cmd(NntpConn *c, const char *line, char *ans, size_t cap) {
  if (!net_sock_send(c->s, line, strlen(line), c->waitMs))
    return -1;
  if (!get_line(c, ans, cap, NULL))
    return -1;
  return code_of(ans);
}
static int lost(const NntpConn *c) { /* why nothing came */
  return c->quiet ? NNTP_QUIET : NNTP_NET;
}
void nntp_wait(NntpConn *c, int waitMs) {
  c->waitMs = waitMs;
}
NntpConn *nntp_open(const NntpServer *sv, int waitMs, const volatile int *stop, int *err, char *why, size_t whyCap) {
  NntpConn *c = calloc(1, sizeof *c);
  if (!c) {
    *err = NNTP_NET;
    snprintf(why, whyCap, "%s", "no memory");
    return NULL;
  }
  c->waitMs = waitMs;
  c->stop = stop;
  int conMs = waitMs < CONNECT_MS ? waitMs : CONNECT_MS;
  long long t0 = now_ms();
  c->s = net_sock_open(sv->host, sv->port, sv->tls, conMs, why, whyCap);
  if (!c->s) {
    free(c);
    *err = now_ms() - t0 >= conMs - 100 ? NNTP_QUIET : NNTP_NET; /* (refused at once, or no answer at all) */
    return NULL;
  }
  char l[512];
  if (!get_line(c, l, sizeof l, NULL)) {
    *err = lost(c);
    snprintf(why, whyCap, "%s", "no greeting");
    nntp_close(c);
    return NULL;
  }
  int code = code_of(l);
  if (code != 200 && code != 201) {
    *err = code == 400 || code == 502 ? NNTP_BUSY : NNTP_PROTO;
    snprintf(why, whyCap, "greeting %d", code);
    nntp_close(c);
    return NULL;
  }
  if (sv->user[0]) {
    char line[300];
    if (strpbrk(sv->user, "\r\n") || strpbrk(sv->pass, "\r\n")) {
      *err = NNTP_AUTH;
      snprintf(why, whyCap, "%s", "a line break in the sign-in");
      nntp_close(c);
      return NULL;
    }
    snprintf(line, sizeof line, "AUTHINFO USER %s\r\n", sv->user);
    code = cmd(c, line, l, sizeof l);
    if (code == 381) {
      snprintf(line, sizeof line, "AUTHINFO PASS %s\r\n", sv->pass);
      code = cmd(c, line, l, sizeof l);
    }
    memset(line, 0, sizeof line);
    if (code != 281) {
      *err = code < 0 ? lost(c) : code == 400 || too_many(l) ? NNTP_BUSY : NNTP_AUTH;
      snprintf(why, whyCap, "sign-in answered %d", code);
      nntp_close(c);
      return NULL;
    }
  }
  return c;
}
static int article_cmd(NntpConn *c, const char *verb, const char *msgid, int want) {
  if (!msgid[0] || strpbrk(msgid, "\r\n<> \t") || strlen(msgid) > 400)
    return NNTP_MISSING;
  char line[512], l[512];
  snprintf(line, sizeof line, "%s <%s>\r\n", verb, msgid);
  int code = cmd(c, line, l, sizeof l);
  if (code < 0)
    return lost(c);
  if (code == want)
    return NNTP_OK;
  if (code == 430 || code == 423 || code == 420)
    return NNTP_MISSING;
  if (code == 480 || code == 481)
    return NNTP_AUTH;
  if (code == 400 || code == 502)
    return NNTP_BUSY;
  return NNTP_PROTO;
}
int nntp_stat(NntpConn *c, const char *msgid) {
  return article_cmd(c, "STAT", msgid, 223);
}
int nntp_body(NntpConn *c, const char *msgid, char **out, size_t *len) {
  *out = NULL;
  *len = 0;
  int r = article_cmd(c, "BODY", msgid, 222);
  if (r != NNTP_OK)
    return r;
  size_t cap = 1 << 20, o = 0;
  char *b = malloc(cap);
  if (!b)
    return NNTP_NET; /* (the rest of the body is still on its way: the connection cannot be used again) */
  for (;;) {
    /* one line, read straight into b */
    size_t start = o;
    int got = 0;
    for (;;) {
      char *nl = c->at < c->len ? memchr(c->buf + c->at, '\n', c->len - c->at) : NULL;
      size_t take = nl ? (size_t)(nl - (c->buf + c->at)) + 1 : c->len - c->at;
      if (o + take + 1 > cap) {
        if (cap >= BODY_MAX) {
          free(b);
          return NNTP_PROTO;
        }
        size_t nc = cap * 2;
        while (nc < o + take + 1)
          nc *= 2;
        char *nb = realloc(b, nc);
        if (!nb) {
          free(b);
          return NNTP_NET;
        }
        b = nb;
        cap = nc;
      }
      memcpy(b + o, c->buf + c->at, take);
      o += take;
      c->at += take;
      if (nl) {
        got = 1;
        break;
      }
      if (!fill(c))
        break;
    }
    if (!got) {
      free(b);
      return lost(c);
    }
    size_t ll = o - start; /* with its LF (and maybe CR) */
    size_t body = ll - 1 - (ll >= 2 && b[o - 2] == '\r');
    if (body == 1 && b[start] == '.') { /* the end */
      o = start;
      break;
    }
    if (b[start] == '.') { /* a dot-stuffed line */
      memmove(b + start, b + start + 1, ll - 1);
      o--;
      body--;
    }
    o = start + body; /* lines kept with "\n" alone */
    b[o++] = '\n';
  }
  b[o] = 0;
  *out = b;
  *len = o;
  return NNTP_OK;
}
void nntp_close(NntpConn *c) {
  if (!c)
    return;
  if (c->s) {
    static const char q[] = "QUIT\r\n";
    net_sock_send(c->s, q, sizeof q - 1, 1000);
    net_sock_close(c->s);
  }
  free(c);
}
const char *nntp_why(int err) {
  switch (err) {
  case NNTP_OK:
    return "ok";
  case NNTP_MISSING:
    return "article missing";
  case NNTP_AUTH:
    return "sign-in refused";
  case NNTP_NET:
    return "connection failed";
  case NNTP_BUSY:
    return "server busy";
  case NNTP_QUIET:
    return "no answer in time";
  default:
    return "unexpected answer";
  }
}
