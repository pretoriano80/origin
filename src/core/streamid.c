#include "core/streamid.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* the first 40-hex-digit run in a link (a debrid resolve link carries the torrent's info hash), lower-cased */
static int url_hash(const char *u, char out[41]) {
  size_t run = 0;
  for (const char *p = u;; p++) {
    if (*p && isxdigit((unsigned char)*p))
      run++;
    else {
      if (run == 40) {
        for (int i = 0; i < 40; i++)
          out[i] = (char)tolower((unsigned char)p[-40 + i]);
        out[40] = 0;
        return 1;
      }
      run = 0;
      if (!*p)
        return 0;
    }
  }
}
static size_t path_len(const char *u) {
  return strcspn(u, "?#");
}
int sb_stream_is_debrid_link(const Stream *s) {
  return s->url[0] && !s->p2p && strncmp(s->url, "ytid:", 5) && strncmp(s->url, "nzb:", 4);
}
int sb_stream_same(const Stream *a, const Stream *b) {
  if (!sb_stream_is_debrid_link(a) || !sb_stream_is_debrid_link(b))
    return 0;
  if (a->addonKey && b->addonKey ? a->addonKey != b->addonKey : strcmp(a->addon, b->addon))
    return 0;
  char ha[41], hb[41];
  if (url_hash(a->url, ha) && url_hash(b->url, hb))
    return !strcmp(ha, hb) && (!a->filename[0] || !b->filename[0] || !strcmp(a->filename, b->filename)); /* a pack: one hash, many files */
  if (a->filename[0] && b->filename[0])
    return !strcmp(a->filename, b->filename);
  size_t n = path_len(a->url);
  return n && n == path_len(b->url) && !strncmp(a->url, b->url, n);
}
int sb_stream_file_id(const Stream *s, char *out, size_t cap) {
  char h[41] = "";
  int sized = s->size > 0;
  out[0] = 0;
  if (!s->hash[0] && !(sized && s->filename[0])) /* (a name and a size say enough: the link's digits may be a token) */
    url_hash(s->url, h);
  if (!s->hash[0] && !h[0] && !s->filename[0])
    return 0;
  snprintf(out, cap, "%.60s|%.40s|%.0f|%.220s", s->hash, h, sized ? s->size : 0, s->filename);
  return 1;
}
int sb_stream_addon_at(const Stream *s, const StreamAddon *a, int n) {
  int at = -1, same = 0;
  for (int i = 0; i < n; i++) {
    if (s->addonKey && s->addonKey == a[i].key)
      return i;
    if (!strcmp(a[i].name, s->addon) && !same++)
      at = i;
  }
  return same == 1 || !s->addonKey ? at : -1; /* (two of one name: only the address tells them apart) */
}
int sb_stream_stale(const Stream *s, double now) {
  if (s->savedAt <= 0 || !sb_stream_is_debrid_link(s) || strncmp(s->url, "http", 4))
    return 0;
  return s->savedAt <= 1 || now - s->savedAt > SB_LINK_FRESH_MS || s->savedAt > now + 3600e3; /* (a clock put back) */
}
int sb_stream_refresh(Stream *old, const Stream *fresh) {
  if (!sb_stream_same(old, fresh))
    return 0;
  int changed = old->cache != fresh->cache || old->debridVerified != fresh->debridVerified ||
                strcmp(old->title, fresh->title) || strcmp(old->name, fresh->name);
  old->cache = fresh->cache;
  old->debridVerified = fresh->debridVerified;
  memcpy(old->title, fresh->title, sizeof old->title);
  memcpy(old->name, fresh->name, sizeof old->name);
  return changed;
}
int sb_stream_refresh_first(Stream *old, const Stream *items, int n) {
  for (int i = 0; i < n; i++)
    if (sb_stream_same(old, &items[i]))
      return sb_stream_refresh(old, &items[i]);
  return 0;
}
int sb_magnet_hash(const char *x, char out[41]) {
  size_t n = 0;
  while (n < 41 && isalnum((unsigned char)x[n]))
    n++;
  if (n == 40) {
    for (int i = 0; i < 40; i++)
      if (!isxdigit((unsigned char)x[i]))
        return 0;
    memcpy(out, x, 40);
    out[40] = 0;
    return 1;
  }
  if (n != 32)
    return 0;
  unsigned bits = 0, have = 0;
  int o = 0;
  for (int i = 0; i < 32; i++) {
    int c = toupper((unsigned char)x[i]), v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= '2' && c <= '7' ? c - '2' + 26 : -1;
    if (v < 0)
      return 0;
    bits = (bits << 5 | (unsigned)v) & 0xfff;
    for (have += 5; have >= 4; have -= 4)
      out[o++] = "0123456789abcdef"[bits >> (have - 4) & 15];
  }
  out[40] = 0;
  return 1;
}
