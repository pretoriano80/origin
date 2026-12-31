/* A short mutation fuzz of the M3U reader, the playlist addresses (core/iptv.c) and the XMLTV guide (iptv_guide.c):
   seed playlists with bytes changed, cut, inserted and repeated, each handed over in a buffer of exactly its length (no
   NUL after it, so a read past the text is caught), must give some channels or none, every one sound: its texts inside
   the arena and ended, its category one of the list's, its id unique. A seed guide goes through the same. Random
   server, name and password text through the Xtream address and the address checks must never overrun a buffer (run
   under AddressSanitizer and UBSan by tests/fuzz/run.sh when SB_ASAN is set). Then two lists a playlist could really
   be: a large text with no address at all, and many channels of one name, must each be read quickly. Deterministic: the
   same seed, the same texts. */
#include "core/iptv.h"
#include "core/iptv_guide.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
void clock_hm(char *out, size_t cap, int hour, int min) {
  snprintf(out, cap, "%02d:%02d", hour, min);
}
static const char *seeds[] = {
  ("#EXTM3U\n#EXTINF:-1 tvg-id=\"a.de\" tvg-logo=\"http://l/a.png\" group-title=\"News\",Das Erste HD\n"
   "http://h/a.m3u8\n#EXTINF:-1 group-title='Sport',Sky, Sport 1\nhttps://h:8080/b.ts|User-Agent=x\n"),
  "\xef\xbb\xbf#EXTM3U\r\n#EXTINF:0,One\r\n#EXTVLCOPT:http-user-agent=x\r\nhttp://h/1\r\n#EXTGRP:Kids\rhttp://h/2\r",
  "http://h/plain\nrtmp://h/x\n#EXTINF:-1 tvg-name=\"T\",\nudp://@239.0.0.1:1234\n#EXTINF:-1,\nhttp://h/x/y?z=1#f\n",
  "#EXTINF:-1 tvg-id= tvg-logo=\"unterminated group-title=\"G\nhttp://h/1\n#EXTINF:,\nhttp:// spaced/no\nhttps://\n",
};
static const char *tok[] = { "#EXTM3U",  "#EXTINF:-1 ", "tvg-id=\"", "tvg-logo='", "group-title=\"", "tvg-name=",
                             "#EXTGRP:", "http://",     "https://", "rtmp://",    "://",           ",",
                             "\"",       "'",           "|",        "\r\n",       "\n",            "\r",
                             " ",        "=",           "\xc3\xa9", "\xe2\x80",   "\xff",          "%" };
static unsigned long long rs = 1;
static unsigned rnd(void) {
  rs = rs * 6364136223846793005ULL + 1442695040888963407ULL;
  return (unsigned)(rs >> 33);
}
static size_t mutate(const char *seed, char *o, size_t cap) {
  size_t n = strlen(seed) < cap ? strlen(seed) : cap;
  memcpy(o, seed, n);
  int k = 1 + rnd() % 12;
  while (k--) {
    unsigned r = rnd() % 6, at = n ? rnd() % (unsigned)n : 0;
    if (r == 0 && n) /* a byte changed */
      o[at] = (char)(rnd() % 256);
    else if (r == 1 && n) /* cut */
      n = at;
    else if (r == 2) { /* a token inserted */
      const char *t = tok[rnd() % (sizeof tok / sizeof *tok)];
      size_t l = strlen(t);
      if (n + l <= cap) {
        memmove(o + at + l, o + at, n - at);
        memcpy(o + at, t, l);
        n += l;
      }
    } else if (r == 3 && n) { /* a long run of one byte (a name or an address past its cap) */
      size_t l = 1 + rnd() % 5000;
      if (n + l <= cap) {
        memmove(o + at + l, o + at, n - at);
        memset(o + at, "a/\"x,"[rnd() % 5], l);
        n += l;
      }
    } else if (r == 4 && n) { /* a part repeated */
      size_t l = rnd() % (n - at + 1);
      if (n + l <= cap) {
        memmove(o + at + l, o + at, n - at);
        memcpy(o + at, o + at + l, l);
        n += l;
      }
    } else if (n) /* a NUL inside */
      o[at] = 0;
  }
  return n;
}
static int id_cmp(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}
static int check(const IptvList *l, int r) {
  if (r < 0 || r != l->n || l->n > IPTV_MAX_CHANNELS || (r && (!l->arena || l->arenaLen > IPTV_MAX_ARENA)))
    return 0;
  for (int i = 0; i < l->n; i++) {
    const IptvChan *c = &l->ch[i];
    unsigned offs[] = { c->name, c->logo, c->url, c->tvgid };
    for (int k = 0; k < 4; k++)
      if (offs[k] >= l->arenaLen || !memchr(l->arena + offs[k], 0, l->arenaLen - offs[k]))
        return 0;
    if (c->group >= l->ngroups || strncasecmp(iptv_url(l, i), "http", 4) || strncmp(c->id, "iptv:", 5) ||
        !memchr(c->id, 0, sizeof c->id))
      return 0;
  }
  const char **ids = malloc((size_t)(l->n ? l->n : 1) * sizeof *ids); /* every id its own */
  for (int i = 0; i < l->n; i++)
    ids[i] = l->ch[i].id;
  qsort(ids, (size_t)l->n, sizeof *ids, id_cmp);
  int ok = 1;
  for (int i = 1; i < l->n && ok; i++)
    ok = strcmp(ids[i - 1], ids[i]) != 0;
  free(ids);
  return ok && (!l->n || iptv_find(l, l->ch[l->n - 1].id) == l->n - 1);
}
static void rtext(char *o, size_t cap) {
  size_t n = rnd() % cap;
  for (size_t i = 0; i < n; i++)
    o[i] = rnd() % 3 ? "ab:/.@[]%? 1\t"[rnd() % 13] : (char)(rnd() % 255 + 1);
  o[n] = 0;
}
/* an XMLTV guide (core/iptv_guide.c), now and then called gzip so that its bytes reach the inflating too */
static const char GUIDE[] =
    "<tv><programme start=\"20300101090000 +0100\" stop='203001011000' channel=\"a&amp;b\"><title lang=\"en\">Don&#039;t "
    "&#x1F600; &lt;x&gt;</title></programme>\n<programme channel='c' stop='20300101110000 UTC' start='20300101100000'>"
    "<title><![CDATA[Tom & Jerry]]></title></programme></tv>";
static void guide_round(char *buf, size_t cap) {
  size_t n = mutate(GUIDE, buf, cap);
  unsigned char *t = malloc(n ? n : 1);
  memcpy(t, buf, n);
  if (n > 10 && rnd() % 8 == 0)
    memcpy(t, "\x1f\x8b\x08\0\0\0\0\0\0\x03", 10);
  IptvGuide *g = iptv_guide_read(t, n, 1893490200);
  free(t);
  IptvShow sh[4];
  char line[40];
  int k = iptv_guide_shows(g, rnd() % 2 ? "c" : "a&b", 0, sh, 4);
  while (k--)
    rs += strlen(sh[k].title);
  iptv_schedule(g, "c", 1893490200, line, 1 + rnd() % sizeof line, 3);
  iptv_guide_free(g);
}
static double secs(void) {
  return (double)clock() / CLOCKS_PER_SEC;
}
int main(int argc, char **argv) {
  long it = argc > 1 ? atol(argv[1]) : 3000;
  rs = argc > 2 ? (unsigned long long)atol(argv[2]) : 1;
  size_t cap = 64 * 1024;
  char *buf = malloc(cap);
  for (long i = 0; i < it; i++) {
    guide_round(buf, cap);
    size_t n = mutate(seeds[rnd() % (sizeof seeds / sizeof *seeds)], buf, cap);
    char *t = malloc(n ? n : 1); /* exactly the text: a read past it is caught */
    memcpy(t, buf, n);
    IptvList l;
    int r = iptv_parse(t, n, rnd() % 4 ? "0123abcd" : "bad", &l);
    if (!check(&l, r)) {
      fprintf(stderr, "iptv fuzz: an unsound list at %ld\n", i);
      return 1;
    }
    iptv_free(&l);
    free(t);
    char s[300], u[200], p[200], out[600], lab[64], lid[IPTV_LIST_ID_LEN + 1];
    rtext(s, sizeof s);
    rtext(u, sizeof u);
    rtext(p, sizeof p);
    if (iptv_xtream_url(s, u, p, out, rnd() % 2 ? sizeof out : 1 + rnd() % 80) && !iptv_url_ok(out)) {
      fprintf(stderr, "iptv fuzz: an Xtream address that is not one at %ld\n", i);
      return 1;
    }
    iptv_url_ok(s);
    iptv_url_label(s, lab, rnd() % 2 ? sizeof lab : 1 + rnd() % 8);
    iptv_id_list(s, lid);
  }
  free(buf);
  /* a large text with no address (an error page, a file that is no playlist): read in one pass, not line by line to
     its end */
  size_t big = 8u << 20;
  char *t = malloc(big);
  for (size_t i = 0; i < big; i += 2) {
    t[i] = 'a';
    t[i + 1] = '\n';
  }
  IptvList l;
  double t0 = secs();
  int r = iptv_parse(t, big, "0123abcd", &l);
  double dt = secs() - t0;
  iptv_free(&l);
  if (r != 0 || dt > 5) {
    fprintf(stderr, "iptv fuzz: a text of no channels gave %d in %.1f s\n", r, dt);
    return 1;
  }
  /* the most channels, all of one name and no tvg-id: each still gets its own id, quickly */
  size_t o = 0;
  for (int i = 0; i < IPTV_MAX_CHANNELS; i++)
    o += (size_t)snprintf(t + o, big - o, "#EXTINF:-1,Same\nhttp://h/%d\n", i);
  t0 = secs();
  r = iptv_parse(t, o, "0123abcd", &l);
  dt = secs() - t0;
  int ok = r == IPTV_MAX_CHANNELS && check(&l, r);
  iptv_free(&l);
  free(t);
  if (!ok || dt > 5) {
    fprintf(stderr, "iptv fuzz: %d channels of one name gave %d in %.1f s\n", IPTV_MAX_CHANNELS, r, dt);
    return 1;
  }
  puts("done");
  return 0;
}
