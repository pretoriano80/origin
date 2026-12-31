#include "core/iptv_guide.h"
#include "core/clockfmt.h"
#include "core/iptv.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* XMLTV subset: programme start, stop, channel and first title. No external resources.
   The strings point into one owned copy. Keep only the next day. A big provider's guide has 50 000 programmes in the
   16 MB taken of it: it is read on a thread of its own (iptv_lists.c), and nothing here may be slow per programme (a
   sscanf and a timegm for each time made that 0.3 s on a desktop, seconds on a TV). */
typedef struct {
  char *id, *title;
  const char *rest; /* the programme's text after its title, read only when it is asked for */
  time_t start, stop;
} Show;
struct IptvGuide {
  char *xml;
  Show *shows;
  int n;
};
void iptv_guide_free(IptvGuide *g) {
  if (g) {
    free(g->shows);
    free(g->xml);
    free(g);
  }
}
static int by_time(const void *a, const void *b) {
  const Show *x = a, *y = b;
  int cmp = strcmp(x->id, y->id);
  return cmp ? cmp : (x->start > y->start) - (x->start < y->start);
}
static int digits(const char *s, int n) { /* n digits, known to be digits */
  int v = 0;
  while (n--)
    v = v * 10 + (*s++ - '0');
  return v;
}
/* "20260102150405 +0100": the zone may be missing or named UTC, GMT or Z (all UTC), and so may the seconds */
static int stamp(const char *s, time_t *out) {
  size_t n = s ? strspn(s, "0123456789") : 0;
  if (n != 14 && n != 12)
    return 0;
  const char *tz = s + n;
  while (isspace((unsigned char)*tz))
    tz++;
  long off = 0;
  if (*tz == '+' || *tz == '-') {
    if (strspn(tz + 1, "0123456789") != 4 || tz[5])
      return 0;
    off = (digits(tz + 1, 2) * 60L + digits(tz + 3, 2)) * (*tz == '-' ? -60 : 60);
  } else if (*tz && strcmp(tz, "UTC") && strcmp(tz, "GMT") && strcmp(tz, "Z"))
    return 0;
  int y = digits(s, 4), m = digits(s + 4, 2), d = digits(s + 6, 2), hh = digits(s + 8, 2), mm = digits(s + 10, 2),
      ss = n == 14 ? digits(s + 12, 2) : 0;
  if (y < 1970 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31 || hh > 24 || mm > 59 || ss > 60 || off < -50400 ||
      off > 50400)
    return 0;
  y -= m < 3; /* (the days since 1970, the year counted from March so that a leap day is its last) */
  long era = y / 400, yoe = y - era * 400, doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  long days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  int64_t t = (int64_t)days * 86400 + hh * 3600L + mm * 60L + ss - off;
  *out = (time_t)t;
  return (int64_t)*out == t; /* (a 32-bit TV's time_t ends in January 2038) */
}
/* "&#039;", "&#x27;" (PHP writes an apostrophe so, and Xtream panels are PHP): its UTF-8 in out, how much of s it is;
   0 when it is not one, or a control character */
static int char_ref(const char *s, char *out, int *n) {
  if (s[0] != '&' || s[1] != '#')
    return 0;
  int hex = s[2] == 'x' || s[2] == 'X';
  const char *p = s + 2 + hex, *q = p;
  unsigned long c = 0;
  for (; isxdigit((unsigned char)*q) && (hex || isdigit((unsigned char)*q)) && q - p < 8; q++)
    c = c * (hex ? 16 : 10) + (unsigned long)(isdigit((unsigned char)*q) ? *q - '0' : (*q | 32) - 'a' + 10);
  if (q == p || *q != ';' || c < 32 || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
    return 0;
  int k = 0;
  if (c < 0x80)
    out[k++] = (char)c;
  else {
    int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out[k++] = (char)((more == 1 ? 0xc0 : more == 2 ? 0xe0 : 0xf0) | c >> (6 * more));
    while (more--)
      out[k++] = (char)(0x80 | ((c >> (6 * more)) & 0x3f));
  }
  *n = k; /* (never longer than what it stands for) */
  return (int)(q + 1 - s);
}
static void unescape(char *s) {
  static const char *const entity[] = { "&amp;", "&lt;", "&gt;", "&quot;", "&apos;" };
  char *out = s;
  while (*s) {
    if (*s == '&') {
      int k = 0, n;
      while (k < 5 && strncmp(s, entity[k], strlen(entity[k])))
        k++;
      if (k < 5) {
        *out++ = "&<>\"'"[k];
        s += strlen(entity[k]);
        continue;
      }
      char u[4];
      if ((k = char_ref(s, u, &n))) {
        memcpy(out, u, (size_t)n);
        out += n;
        s += k;
        continue;
      }
    }
    *out++ = isspace((unsigned char)*s) ? ' ' : *s;
    s++;
  }
  *out = 0;
}
static int programme(char *p, Show *show) {
  char *end = strchr(p, '>');
  if (!end)
    return 0;
  *end++ = 0;
  while (*p) {
    p += strspn(p, " \t\r\n");
    char *key = p;
    char *eq = strchr(p, '=');
    if (!eq)
      break;
    p = eq + 1;
    while (eq > key && isspace((unsigned char)eq[-1]))
      eq--;
    *eq = 0;
    p += strspn(p, " \t\r\n");
    if (*p != '"' && *p != 39)
      return 0;
    char quote = *p++, *val = p;
    p = strchr(p, quote);
    if (!p)
      return 0;
    *p++ = 0;
    if (!strcmp(key, "channel"))
      show->id = val;
    else if (!strcmp(key, "start") && !stamp(val, &show->start))
      return 0;
    else if (!strcmp(key, "stop") && !stamp(val, &show->stop))
      return 0;
  }
  if (!show->id || !*show->id || !show->start || show->stop <= show->start)
    return 0;
  p = strstr(end, "<title");
  if (!p || !(p = strchr(p, '>')))
    return 0;
  show->title = ++p;
  end = strstr(p, "</title>");
  if (!end || end == p)
    return 0;
  *end = 0;
  show->rest = end + 8;
  unescape(show->id);
  p += strspn(p, " \t\r\n");
  if (!strncmp(p, "<![CDATA[", 9) && (end = strstr(p, "]]>"))) { /* (text as it is) */
    show->title = p + 9;
    *end = 0;
  } else
    unescape(show->title);
  return *show->title != 0;
}
/* a gzip file (guides are often published as guide.xml.gz), up to the size read of any guide: its text, or NULL */
static char *gunzip(const unsigned char *body, size_t len, size_t *n) {
  z_stream z;
  memset(&z, 0, sizeof z);
  if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK)
    return NULL;
  z.next_in = (Bytef *)(uintptr_t)body;
  z.avail_in = (uInt)len;
  size_t cap = 0, o = 0;
  char *out = NULL;
  for (int rc = Z_OK; o < IPTV_MAX_BYTES;) {
    if (o == cap) {
      size_t nc = cap ? cap * 2 : 1u << 20;
      char *t = realloc(out, nc + 1);
      if (!t)
        break; /* (its start, then) */
      out = t;
      cap = nc;
    }
    z.next_out = (Bytef *)out + o;
    z.avail_out = (uInt)(cap - o);
    rc = inflate(&z, Z_NO_FLUSH);
    o = cap - z.avail_out;
    if (rc == Z_STREAM_END && z.avail_in && inflateReset(&z) == Z_OK)
      continue; /* (several, one after the other) */
    if (rc != Z_OK)
      break; /* the end, or where it is cut or damaged: what came before it is read */
  }
  inflateEnd(&z);
  if (!o) {
    free(out);
    return NULL;
  }
  *n = o < IPTV_MAX_BYTES ? o : IPTV_MAX_BYTES;
  return out;
}
IptvGuide *iptv_guide_read(const unsigned char *body, size_t len, time_t now) {
  if (!body || !len || len > IPTV_MAX_BYTES)
    return NULL;
  IptvGuide *g = calloc(1, sizeof *g);
  if (!g)
    return NULL;
  if (len > 2 && body[0] == 0x1f && body[1] == 0x8b)
    g->xml = gunzip(body, len, &len);
  else if ((g->xml = malloc(len + 1)))
    memcpy(g->xml, body, len);
  if (!g->xml)
    goto fail;
  g->xml[len] = 0;
  char *p = g->xml;
  int cap = 0;
  while (g->n < 100000 && (p = strstr(p, "<programme"))) {
    p += 10;
    if (!isspace((unsigned char)*p))
      continue;
    char *end = strstr(p, "</programme>");
    if (!end)
      break;
    *end = 0;
    Show show = {0};
    int valid = programme(p, &show);
    p = end + 12;
    if (!valid || show.stop <= now || show.start >= now + 86400)
      continue;
    if (g->n == cap) {
      cap = cap ? cap * 2 : 256;
      Show *tmp = realloc(g->shows, cap * sizeof *tmp);
      if (!tmp)
        goto fail;
      g->shows = tmp;
    }
    g->shows[g->n++] = show;
  }
  if (g->n) {
    qsort(g->shows, g->n, sizeof *g->shows, by_time);
    return g;
  }
fail:
  iptv_guide_free(g);
  return NULL;
}
static int first_show(const IptvGuide *g, const char *id) {
  int lo = 0, hi = g->n;
  while (lo < hi) {
    int mid = (lo + hi) / 2;
    if (strcmp(g->shows[mid].id, id) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}
int iptv_guide_shows(const IptvGuide *g, const char *id, time_t from, IptvShow *out, int max) {
  int n = 0;
  if (!g || !id || !*id)
    return 0;
  for (int i = first_show(g, id); i < g->n && n < max && !strcmp(id, g->shows[i].id); i++)
    if (g->shows[i].stop > from)
      out[n++] = (IptvShow){ g->shows[i].title, g->shows[i].start, g->shows[i].stop };
  return n;
}
int iptv_guide_desc(const IptvGuide *g, const char *id, time_t start, char *out, size_t cap) {
  if (!cap)
    return 0;
  *out = 0;
  if (!g || !id || !*id)
    return 0;
  for (int i = first_show(g, id); i < g->n && !strcmp(id, g->shows[i].id); i++) {
    if (g->shows[i].start != start)
      continue;
    const char *p = strstr(g->shows[i].rest, "<desc"), *end = p ? strstr(p, "</desc>") : NULL;
    if (!end || !(p = strchr(p, '>')) || p > end)
      return 0;
    p++;
    p += strspn(p, " \t\r\n");
    int raw = !strncmp(p, "<![CDATA[", 9);
    if (raw) {
      p += 9;
      const char *e = strstr(p, "]]>");
      end = e && e < end ? e : end;
    }
    size_t n = end > p ? (size_t)(end - p) : 0;
    if (n >= cap) {
      n = cap - 1;
      while (n && ((unsigned char)p[n] & 0xc0) == 0x80)
        n--; /* (never half a letter) */
    }
    memcpy(out, p, n);
    out[n] = 0;
    if (!raw)
      unescape(out);
    return *out != 0;
  }
  return 0;
}
static int format_shows(const IptvGuide *g, const char *id, time_t now, char *out, size_t cap, int skip, int limit) {
  if (!cap)
    return 0;
  *out = 0;
  if (!g || !id || !*id)
    return 0;
  int lo = first_show(g, id), count = 0;
  for (; lo < g->n && count < limit; lo++) {
    const Show *s = &g->shows[lo];
    if (strcmp(id, s->id))
      break;
    if (s->stop <= now)
      continue;
    if (skip > 0) {
      skip--;
      continue;
    }
    struct tm *t = localtime(&s->start);
    if (!t)
      continue;
    size_t off = strlen(out);
    char at[16];
    clock_hm(at, sizeof at, t->tm_hour, t->tm_min);
    int n = snprintf(out + off, cap - off, "%s%s %s", count ? " · " : "", at, s->title);
    count++;
    if (n < 0 || (size_t)n >= cap - off)
      break;
  }
  return count;
}

int iptv_schedule(const IptvGuide *g, const char *id, time_t now, char *out, size_t cap, int limit) {
  return format_shows(g, id, now, out, cap, 0, limit);
}
int iptv_show_at(const IptvGuide *g, const char *id, time_t now, int pos, char *out, size_t cap) {
  return format_shows(g, id, now, out, cap, pos, 1);
}
