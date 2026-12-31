#include "core/applink.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* one part of a link, up to any of the ends: 1 when there is something in it, it fits, and it is plain text */
static int part(const char **p, const char *ends, int plus, char *out, size_t cap) {
  const char *s = *p;
  size_t n = 0;
  int ok = 1;
  for (; *s && !strchr(ends, *s); s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
      unsigned v;
      sscanf(s + 1, "%2x", &v);
      c = (unsigned char)v;
      s += 2;
    } else if (c == '+' && plus)
      c = ' ';
    if (c < 32 || c == 127 || n + 1 >= cap)
      ok = 0;
    else
      out[n++] = (char)c;
  }
  out[n] = 0;
  *p = s;
  return ok && n;
}
int applink_title(const char *url, Item *it) {
  memset(it, 0, sizeof *it);
  if (!url || strncmp(url, "stremio:///detail/", 18))
    return 0;
  const char *p = url + 18;
  if (!part(&p, "/?#", 0, it->type, sizeof it->type) || *p++ != '/' || !part(&p, "/?#", 0, it->id, sizeof it->id))
    return 0;
  if (*p == '/') {
    p++;
    if (!part(&p, "/?#", 0, it->videoId, sizeof it->videoId))
      it->videoId[0] = 0;
  }
  return 1;
}
int applink_search(const char *url, char *out, size_t cap) {
  if (!url || strncmp(url, "stremio:///search", 17) || (url[17] != '?' && strncmp(url + 17, "/?", 2)))
    return 0;
  for (const char *p = strchr(url, '?'); p && *p && *p != '#'; p = strpbrk(p, "&#")) {
    p++;
    if (!strncmp(p, "search=", 7) || !strncmp(p, "query=", 6)) {
      p = strchr(p, '=') + 1;
      return part(&p, "&#", 1, out, cap);
    }
  }
  return 0;
}
int applink_catalogue(const char *url, CatLink *o) {
  memset(o, 0, sizeof *o);
  if (!url || strncmp(url, "stremio:///discover/", 20))
    return 0;
  const char *p = url + 20;
  if (!part(&p, "/?#", 0, o->addon, sizeof o->addon) || *p++ != '/' || !part(&p, "/?#", 0, o->type, sizeof o->type) ||
      *p++ != '/' || !part(&p, "/?#", 0, o->id, sizeof o->id) || *p == '/')
    return 0;
  size_t n = 0;
  while (*p == '?' || *p == '&') {
    size_t l = strcspn(++p, "&#");
    if (!strncmp(p, "genre=", 6)) {
      const char *g = p + 6;
      if (!part(&g, "&#", 1, o->genre, sizeof o->genre))
        o->genre[0] = 0;
    }
    if (l && strncmp(p, "skip=", 5)) {
      if (n + 3 * l + 2 > sizeof o->extra)
        return 0; /* (cut short it would be another list) */
      if (n)
        o->extra[n++] = '&';
      for (size_t i = 0; i < l; i++)
        if (p[i] == '+')
          n += (size_t)snprintf(o->extra + n, 4, "%%20");
        else
          o->extra[n++] = p[i];
    }
    p += l;
  }
  o->extra[n] = 0;
  return 1;
}
