/* Live TV playlists: the M3U text read into channels (attributes, categories, line ends, bad lines, the caps), the
   Xtream login as an address, and the channel ids that stay the same when a playlist is fetched again. */
#include "core/iptv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c)                                           \
  do {                                                     \
    if (!(c)) {                                            \
      fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                             \
    }                                                      \
  } while (0)
#define LID "0a1b2c3d"

static int parse(const char *t, IptvList *l) {
  return iptv_parse(t, strlen(t), LID, l);
}
static int has_group(const IptvList *l, const char *g) {
  for (int i = 0; i < l->ngroups; i++)
    if (!strcmp(iptv_group_name(l, i), g))
      return 1;
  return 0;
}

static void basics(void) {
  const char *t = "#EXTM3U\n"
                  "#EXTINF:-1 tvg-id=\"bbc1.uk\" tvg-name=\"BBC One\" tvg-logo=\"http://l.example/bbc1.png\" "
                  "group-title=\"News\",BBC One HD\n"
                  "http://s.example:8080/live/u/p/1.ts\n"
                  "#EXTINF:-1 tvg-id=\"\" group-title=\"Sport\",Eurosport, 1\n"
                  "https://s.example/live/2.m3u8\n";
  IptvList l;
  CHECK(parse(t, &l) == 2);
  CHECK(l.n == 2 && l.skipped == 0 && !l.truncated);
  CHECK(!strcmp(iptv_name(&l, 0), "BBC One HD"));
  CHECK(!strcmp(iptv_logo(&l, 0), "http://l.example/bbc1.png"));
  CHECK(!strcmp(iptv_tvg_id(&l, 0), "bbc1.uk"));
  CHECK(!strcmp(iptv_url(&l, 0), "http://s.example:8080/live/u/p/1.ts"));
  CHECK(!strcmp(iptv_group(&l, 0), "News"));
  CHECK(!strcmp(iptv_name(&l, 1), "Eurosport, 1")); /* a comma inside the name */
  CHECK(!strcmp(iptv_group(&l, 1), "Sport"));
  CHECK(!strcmp(iptv_logo(&l, 1), ""));
  CHECK(has_group(&l, "News") && has_group(&l, "Sport") && has_group(&l, ""));
  int total = 0;
  for (int g = 0; g < l.ngroups; g++)
    total += l.groupCount[g];
  CHECK(total == 2);
  iptv_free(&l);
}

static void line_ends_and_bom(void) {
  const char *crlf = "\xef\xbb\xbf#EXTM3U\r\n#EXTINF:-1 group-title=\"A\",One\r\nhttp://a/1\r\n\r\n"
                     "#EXTINF:-1,Two\r\nhttp://a/2\r\n";
  IptvList l;
  CHECK(parse(crlf, &l) == 2);
  CHECK(!strcmp(iptv_name(&l, 0), "One") && !strcmp(iptv_url(&l, 0), "http://a/1"));
  CHECK(!strcmp(iptv_name(&l, 1), "Two") && !strcmp(iptv_group(&l, 1), ""));
  iptv_free(&l);
  const char *cr = "#EXTM3U\r#EXTINF:-1,One\rhttp://a/1\r#EXTINF:-1,Two\rhttp://a/2";
  CHECK(parse(cr, &l) == 2); /* old Mac line ends, no final line break */
  CHECK(!strcmp(iptv_url(&l, 1), "http://a/2"));
  iptv_free(&l);
}

static void attribute_forms(void) {
  const char *t = "#EXTM3U\n"
                  "#EXTINF:-1 group-title='Kids' tvg-logo='http://l/x.png',Single quotes\nhttp://a/1\n"
                  "#EXTINF:0 group-title=Movies tvg-id=m1,Unquoted\nhttp://a/2\n"
                  "#EXTINF:-1 TVG-ID=\"up1\" Group-Title=\"Up\",Upper case keys\nhttp://a/3\n"
                  "#EXTINF:-1,\nhttp://a/4\n" /* no name at all */
                  "#EXTINF:-1 tvg-name=\"Only tvg name\",\nhttp://a/5\n"
                  "#EXTINF:-1 tvg-id=\"only.id\",\nhttp://a/6\n"
                  "#EXTINF:-1 group-title=\"Quoted, comma\" tvg-logo=\"http://l/y.png\",Name\nhttp://a/7\n"
                  "#EXTINF:-1 tvg-logo=\"http://l/z.png\"\nhttp://a/8\n"; /* no comma: no name */
  IptvList l;
  CHECK(parse(t, &l) == 8);
  CHECK(!strcmp(iptv_group(&l, 0), "Kids") && !strcmp(iptv_logo(&l, 0), "http://l/x.png"));
  CHECK(!strcmp(iptv_group(&l, 1), "Movies") && !strcmp(iptv_tvg_id(&l, 1), "m1"));
  CHECK(!strcmp(iptv_group(&l, 2), "Up") && !strcmp(iptv_tvg_id(&l, 2), "up1"));
  CHECK(!strcmp(iptv_name(&l, 3), "4")); /* the address's last part */
  CHECK(!strcmp(iptv_name(&l, 4), "Only tvg name"));
  CHECK(!strcmp(iptv_name(&l, 5), "only.id"));
  CHECK(!strcmp(iptv_group(&l, 6), "Quoted, comma") && !strcmp(iptv_name(&l, 6), "Name"));
  CHECK(!strcmp(iptv_logo(&l, 7), "http://l/z.png") && !strcmp(iptv_name(&l, 7), "8"));
  iptv_free(&l);
}

static void odd_lines(void) {
  const char *t = "#EXTM3U\n"
                  "#EXTINF:-1 group-title=\"G\",Has options\n#EXTVLCOPT:http-user-agent=VLC\n#KODIPROP:x=y\n"
                  "http://a/1|User-Agent=VLC&Referer=x\n" /* Kodi's header suffix is dropped */
                  "#EXTINF:-1,Rtmp\nrtmp://a/live\n"
                  "#EXTINF:-1,Rtsp\nrtsp://a/live\n"
                  "#EXTINF:-1,Spaced\nhttp://a/with space\n"
                  "#EXTINF:-1,Dangling\n" /* two #EXTINF, the address goes to the later */
                  "#EXTINF:-1,Later\nHTTP://A/2\n"
                  "#EXTGRP:From group line\n#EXTINF:-1,Grouped\nhttp://a/3\n"
                  "#EXTINF:-1,Last, no address\n";
  IptvList l;
  CHECK(parse(t, &l) == 3);
  CHECK(l.skipped == 3); /* rtmp, rtsp and the spaced one */
  CHECK(!strcmp(iptv_url(&l, 0), "http://a/1"));
  CHECK(!strcmp(iptv_name(&l, 1), "Later") && !strcmp(iptv_url(&l, 1), "HTTP://A/2"));
  CHECK(!strcmp(iptv_name(&l, 2), "Grouped"));
  iptv_free(&l);
  /* a plain list of addresses, no #EXTINF */
  CHECK(parse("http://h.example/live/one.ts\nhttp://h.example/live/two.ts\n", &l) == 2);
  CHECK(!strcmp(iptv_name(&l, 0), "one.ts"));
  iptv_free(&l);
}

static void not_a_playlist(void) {
  IptvList l;
  CHECK(parse("", &l) == 0);
  CHECK(parse("<html><body><a href=\"http://x\">404</a></body></html>", &l) == 0);
  CHECK(parse("{\"user_info\":{\"auth\":0}}", &l) == 0);
  CHECK(parse("#EXTM3U\n", &l) == 0);
  CHECK(parse("#EXTM3U\n#EXTINF:-1,Only rtmp\nrtmp://a/b\n", &l) == 0 && l.skipped == 1);
  CHECK(iptv_parse(NULL, 5, LID, &l) == 0);
  /* control characters in a name are spaces; an overlong name is cut, never in the middle of a letter */
  char *big = malloc(2000);
  strcpy(big, "#EXTINF:-1,Tab\there ");
  for (int i = 0; i < 400; i++)
    strcat(big, "\xc3\xa9");
  strcat(big, "\nhttp://a/1\n");
  CHECK(parse(big, &l) == 1);
  CHECK(!strncmp(iptv_name(&l, 0), "Tab here ", 9));
  size_t n = strlen(iptv_name(&l, 0));
  CHECK(n < 256 && n % 2 == 1); /* "Tab here " is 9 bytes, then whole two-byte letters */
  iptv_free(&l);
  free(big);
}

/* a playlist of n channels */
static char *make(int n, int shuffle, const char *tail) {
  size_t cap = (size_t)n * 160 + 64;
  char *t = malloc(cap + strlen(tail));
  size_t o = (size_t)snprintf(t, cap, "#EXTM3U\n");
  for (int k = 0; k < n; k++) {
    int i = shuffle ? (k * 7919) % n : k;
    o += (size_t)snprintf(t + o, cap - o,
                          "#EXTINF:-1 tvg-id=\"ch%d.x\" tvg-logo=\"http://l/%d.png\" group-title=\"G%d\",Channel %d\n"
                          "http://h/live/%d.ts?t=%d\n",
                          i, i, i % 40, i, i, shuffle ? 1000 + k : 0);
  }
  strcpy(t + o, tail);
  return t;
}

static void caps(void) {
  IptvList l;
  char *t = make(IPTV_MAX_CHANNELS + 500, 0, "");
  int n = parse(t, &l);
  CHECK(n == IPTV_MAX_CHANNELS && l.n == IPTV_MAX_CHANNELS && l.truncated);
  CHECK(l.ngroups == 41); /* 40 and the empty one */
  CHECK(!strcmp(iptv_name(&l, IPTV_MAX_CHANNELS - 1), "Channel 19999"));
  iptv_free(&l);
  free(t);
  /* a text past the byte cap: its start is read, cut at a line end */
  size_t big = (size_t)IPTV_MAX_BYTES + 4096;
  char *b = malloc(big + 1);
  size_t o = (size_t)snprintf(b, big + 1, "#EXTM3U\n");
  while (o + 80 < big)
    o += (size_t)snprintf(b + o, big + 1 - o, "#EXTINF:-1,x\nhttp://h/1\n");
  b[o] = 0;
  n = iptv_parse(b, o, LID, &l);
  CHECK(n > 0 && l.truncated);
  iptv_free(&l);
  free(b);
  /* more categories than are told apart: the later ones are channels of no category */
  size_t cap = (size_t)(IPTV_MAX_GROUPS + 100) * 80 + 64;
  char *g = malloc(cap);
  o = (size_t)snprintf(g, cap, "#EXTM3U\n");
  for (int i = 0; i < IPTV_MAX_GROUPS + 100; i++)
    o += (size_t)snprintf(g + o, cap - o, "#EXTINF:-1 group-title=\"Cat %d\",C%d\nhttp://h/%d\n", i, i, i);
  CHECK(parse(g, &l) == IPTV_MAX_GROUPS + 100);
  CHECK(l.ngroups == IPTV_MAX_GROUPS);
  CHECK(!strcmp(iptv_group(&l, IPTV_MAX_GROUPS + 50), ""));
  CHECK(!strcmp(iptv_group(&l, 3), "Cat 3"));
  iptv_free(&l);
  free(g);
  /* an address and a name past their limits are left out or cut */
  char *u = malloc(IPTV_URL_MAX + 100);
  strcpy(u, "#EXTM3U\n#EXTINF:-1,Long\nhttp://h/");
  size_t ul = strlen(u);
  memset(u + ul, 'a', IPTV_URL_MAX);
  strcpy(u + ul + IPTV_URL_MAX, "\n#EXTINF:-1,Short\nhttp://h/ok\n");
  CHECK(parse(u, &l) == 1 && l.skipped == 1 && !strcmp(iptv_name(&l, 0), "Short"));
  iptv_free(&l);
  free(u);
}

static void ids(void) {
  IptvList a, b;
  char *t1 = make(300, 0, ""), *t2 = make(300, 1, "");
  CHECK(parse(t1, &a) == 300 && parse(t2, &b) == 300);
  int same = 0;
  for (int i = 0; i < a.n; i++) {
    int j = iptv_find(&b, a.ch[i].id); /* the order and the addresses differ: the id of a channel does not */
    if (j >= 0 && !strcmp(iptv_name(&a, i), iptv_name(&b, j)) && strcmp(iptv_url(&a, i), iptv_url(&b, j)))
      same++;
  }
  CHECK(same == 300);
  for (int i = 0; i < a.n; i++) /* and each is found where it is, with the table or without it */
    CHECK(iptv_find(&a, a.ch[i].id) == i);
  CHECK(a.nslots >= 600 && iptv_find(&a, "iptv:" LID ":000000000000") < 0 && iptv_find(&a, "") < 0);
  free(a.slots);
  a.slots = NULL;
  CHECK(iptv_find(&a, a.ch[299].id) == 299 && iptv_find(&a, "x") < 0);
  for (int i = 0; i < a.n; i += 7) /* all different, all well formed */
    CHECK(strlen(a.ch[i].id) == 26 && !strncmp(a.ch[i].id, "iptv:" LID ":", 14));
  for (int i = 1; i < 50; i++)
    CHECK(strcmp(a.ch[i].id, a.ch[i - 1].id));
  char lid[9];
  CHECK(iptv_id_list(a.ch[0].id, lid) && !strcmp(lid, LID));
  CHECK(!iptv_id_list("iptv:zz", lid) && !iptv_id_list("tt1234567", lid) && !iptv_id_list("iptv:0a1b2c3dXabc", lid));
  CHECK(iptv_is_id(a.ch[3].id) && !iptv_is_id("tt0111161") && !iptv_is_id(NULL));
  iptv_free(&a);
  iptv_free(&b);
  free(t1);
  free(t2);

  /* another playlist: another id for the same channel */
  const char *one = "#EXTINF:-1 tvg-id=\"x\",X\nhttp://a/1\n";
  CHECK(parse(one, &a) == 1 && iptv_parse(one, strlen(one), "ffffffff", &b) == 1);
  CHECK(strcmp(a.ch[0].id, b.ch[0].id) && !strncmp(b.ch[0].id, "iptv:ffffffff:", 14));
  iptv_free(&a);
  iptv_free(&b);

  /* with no tvg-id the name is the key, whatever its case, spaces or marks; the group and address are not */
  const char *n1 = "#EXTINF:-1 group-title=\"A\",Das Erste HD\nhttp://a/1\n";
  const char *n2 = "#EXTINF:-1 group-title=\"B\",das-erste  hd\nhttp://other/9?token=abc\n";
  CHECK(parse(n1, &a) == 1 && parse(n2, &b) == 1 && !strcmp(a.ch[0].id, b.ch[0].id));
  iptv_free(&a);
  iptv_free(&b);

  /* the same key twice: told apart by the order, and the same on every fetch */
  const char *twin = "#EXTINF:-1 tvg-id=\"cnn\",CNN HD\nhttp://a/hd\n#EXTINF:-1 tvg-id=\"cnn\",CNN SD\nhttp://a/sd\n"
                     "#EXTINF:-1,CNN HD\nhttp://a/x\n#EXTINF:-1,Same\nhttp://a/s1\n#EXTINF:-1,Same\nhttp://a/s2\n";
  CHECK(parse(twin, &a) == 5 && parse(twin, &b) == 5);
  for (int i = 0; i < 5; i++) {
    CHECK(!strcmp(a.ch[i].id, b.ch[i].id));
    for (int j = 0; j < i; j++)
      CHECK(strcmp(a.ch[i].id, a.ch[j].id));
  }
  iptv_free(&a);
  iptv_free(&b);

  /* a bad list id is not trusted into the ids */
  CHECK(iptv_parse(one, strlen(one), "../../x", &a) == 1 && !strncmp(a.ch[0].id, "iptv:00000000:", 14));
  iptv_free(&a);
}

static int xt(const char *s, const char *u, const char *p, char *out, size_t cap) {
  return iptv_xtream_url(s, u, p, out, cap);
}
static void xtream(void) {
  char o[400];
  CHECK(xt("host.example:8080", "user", "pass", o, sizeof o) &&
        !strcmp(o, "http://host.example:8080/get.php?username=user&password=pass&type=m3u_plus&output=ts"));
  CHECK(xt("http://host.example:8080", "u", "p", o, sizeof o) && !strncmp(o, "http://host.example:8080/get.php?", 33));
  CHECK(xt("https://host.example/", "u", "p", o, sizeof o) && !strncmp(o, "https://host.example/get.php?", 29));
  CHECK(xt("  HTTP://Host.Example:80/c/  ", "u", "p", o, sizeof o) &&
        !strncmp(o, "http://Host.Example:80/get.php?", 31));
  CHECK(xt("1.2.3.4", "u", "p", o, sizeof o) && !strncmp(o, "http://1.2.3.4/get.php?", 23));
  /* characters that would break the query are encoded */
  CHECK(xt("h.example", "a b&c", "p@ss/w=rd#1%", o, sizeof o) &&
        strstr(o, "username=a%20b%26c&password=p%40ss%2Fw%3Drd%231%25&type="));
  CHECK(xt("h.example", "ü", "p", o, sizeof o) && strstr(o, "username=%C3%BC&"));
  /* nothing usable */
  CHECK(!xt("", "u", "p", o, sizeof o) && !xt("h.example", "", "p", o, sizeof o) &&
        !xt("h.example", "u", "", o, sizeof o));
  CHECK(!xt("   ", "u", "p", o, sizeof o) && !xt("h.example", "  ", "p", o, sizeof o));
  CHECK(!xt("ftp://h.example", "u", "p", o, sizeof o) && !xt("h.example:abc", "u", "p", o, sizeof o));
  CHECK(!xt("h.example:", "u", "p", o, sizeof o) && !xt("my host", "u", "p", o, sizeof o));
  CHECK(!xt("h.example:123456", "u", "p", o, sizeof o));
  CHECK(xt("h.example/some path", "u", "p", o, sizeof o) &&
        !strncmp(o, "http://h.example/get.php?", 25)); /* (a path goes) */
  CHECK(!xt(NULL, "u", "p", o, sizeof o) && !xt("h", NULL, "p", o, sizeof o) && !xt("h", "u", NULL, o, sizeof o));
  /* too small an output: nothing half written is a success */
  CHECK(!xt("host.example:8080", "user", "pass", o, 20) && !xt("host.example", "user", "pass", o, 0));
  char ex[120];
  size_t need = strlen("http://host.example/get.php?username=user&password=pass&type=m3u_plus&output=ts") + 1;
  CHECK(xt("host.example", "user", "pass", ex, need) && !xt("host.example", "user", "pass", ex, need - 1));
  /* a built address is a good playlist address and reads back as its host only */
  CHECK(xt("host.example:8080", "user", "pass", o, sizeof o) && iptv_url_ok(o));
  char lb[64];
  iptv_url_label(o, lb, sizeof lb);
  CHECK(!strcmp(lb, "host.example"));
  /* an address with credentials in it never gives them as its label */
  iptv_url_label("http://me:secret@pl.example:99/list.m3u?token=abc", lb, sizeof lb);
  CHECK(!strcmp(lb, "pl.example"));
  iptv_url_label("https://[::1]:8080/x", lb, sizeof lb);
  CHECK(!strcmp(lb, "[::1]"));
  iptv_url_label("not a url", lb, sizeof lb);
  CHECK(!lb[0]);
  iptv_url_label("http://averyveryverylonghostnamethatdoesnotfit.example/x", lb, 10);
  CHECK(strlen(lb) == 9);
}

static void url_check(void) {
  CHECK(iptv_url_ok("http://h.example/list.m3u") &&
        iptv_url_ok("https://h.example:8443/get.php?username=a&password=b"));
  CHECK(iptv_url_ok("HTTPS://1.2.3.4/x"));
  CHECK(!iptv_url_ok("ftp://h.example/x") && !iptv_url_ok("h.example/x") && !iptv_url_ok("http://") &&
        !iptv_url_ok("http:///x"));
  CHECK(!iptv_url_ok("http://h.example/a b") && !iptv_url_ok("http://h.example/a\nb") && !iptv_url_ok(NULL) &&
        !iptv_url_ok(""));
  CHECK(!iptv_url_ok("file:///etc/passwd") && !iptv_url_ok("javascript:alert(1)") &&
        !iptv_url_ok("http://h:99999999/x"));
  char *long_url = malloc(IPTV_URL_MAX + 50);
  strcpy(long_url, "http://h.example/");
  memset(long_url + strlen(long_url), 'a', IPTV_URL_MAX);
  long_url[17 + IPTV_URL_MAX] = 0;
  CHECK(!iptv_url_ok(long_url));
  free(long_url);
}

/* broken pieces of a playlist stuck together: nothing may crash or read past a text (the sanitizer build is the judge)
 */
static void garbage(void) {
  static const char *const bit[] = {
    "#EXTM3U",  "#EXTINF:", "-1",           " ",    ",",       "=",        "\"",  "'",      "tvg-id", "group-title",
    "tvg-logo", "\n",       "\r\n",         "\r",   "http://", "https://", "a.b", "/x",     "|",      "#EXTGRP:",
    "\xc3",     "\xe2\x82", "\xef\xbb\xbf", "name", ":80",     "?q=1",     "\t",  "rtmp://"
  };
  unsigned x = 12345;
  for (int round = 0; round < 3000; round++) {
    char t[600];
    size_t o = 0;
    int parts = 1 + (int)(x % 40);
    for (int i = 0; i < parts; i++) {
      x = x * 1103515245u + 12345u;
      const char *b = bit[(x >> 8) % (sizeof bit / sizeof bit[0])];
      size_t bl = strlen(b);
      if (o + bl >= sizeof t)
        break;
      memcpy(t + o, b, bl);
      o += bl;
    }
    IptvList l;
    int n = iptv_parse(t, o, LID, &l);
    for (int i = 0; i < n; i++)
      CHECK(strlen(iptv_name(&l, i)) < 256 && (iptv_url(&l, i)[0] | 32) == 'h');
    iptv_free(&l);
    char out[200];
    iptv_url_label(t, out, sizeof out);
    (void)iptv_url_ok(t);
    (void)iptv_xtream_url(t, t, t, out, sizeof out);
  }
}

/* a panel's channels as JSON: numbers as text or not, null, fields we do not know, a cut answer */
static void panel(void) {
  char url[600], api[700];
  CHECK(iptv_xtream_url("panel.example:8080", "us er", "p&s", url, sizeof url));
  CHECK(
      iptv_xtream_api(url, "get_live_streams", api, sizeof api) &&
      !strcmp(api, "http://panel.example:8080/player_api.php?username=us%20er&password=p%26s&action=get_live_streams"));
  CHECK(!iptv_xtream_api("http://a.example/list.m3u", "x", api, sizeof api) && !iptv_xtream_api(url, "x", api, 20));
  static const char C[] = "[{\"category_id\":\"5\",\"category_name\":\"News; \\\"all\\\"\",\"parent_id\":0},\n"
                          " {\"category_id\":6,\"category_name\":\"D\\u00e9portes\"}]";
  static const char S[] =
      "[{\"num\":1,\"name\":\"\\u2503FR\\u2503 One\",\"stream_type\":\"live\",\"stream_id\":101,\"stream_icon\":\"http:\\/\\/i\\/1.png\","
      "\"epg_channel_id\":\"one.fr\",\"category_id\":\"5\",\"category_ids\":[5,6],\"custom_sid\":null},"
      "{\"name\":\"Two, too\",\"stream_id\":\"102\",\"stream_icon\":null,\"epg_channel_id\":null,\"category_id\":6,\"x\":{\"a\":[\"}\"]}},"
      "{\"name\":\"No id\",\"stream_id\":null},"
      "{\"name\":\"\\ud83d\\ude00\\nThree\",\"stream_id\":103,\"category_id\":\"77\"},"
      "{\"name\":\"Cut\",\"stream_id\":104,\"categ";
  size_t n;
  char *t = iptv_xtream_m3u(url, C, sizeof C - 1, S, sizeof S - 1, 0, &n);
  CHECK(t && n == strlen(t));
  IptvList l;
  CHECK(t && iptv_parse(t, n, LID, &l) == 3);
  if (t) {
    CHECK(!strcmp(iptv_name(&l, 0), "\u2503FR\u2503 One") && !strcmp(iptv_tvg_id(&l, 0), "one.fr") &&
          !strcmp(iptv_logo(&l, 0), "http://i/1.png") && !strcmp(iptv_group(&l, 0), "News, 'all'"));
    CHECK(!strcmp(iptv_url(&l, 0), "http://panel.example:8080/live/us%20er/p%26s/101.ts"));
    CHECK(!strcmp(iptv_name(&l, 1), "Two, too") && !strcmp(iptv_group(&l, 1), "D\u00e9portes") && !*iptv_logo(&l, 1));
    CHECK(!strcmp(iptv_name(&l, 2), "\U0001f600 Three") && !*iptv_group(&l, 2));
    iptv_free(&l);
  }
  free(t);
  t = iptv_xtream_m3u(url, NULL, 0, S, sizeof S - 1, 0, &n); /* (its categories did not come) */
  CHECK(t && strstr(t, "group-title=\"\",Two"));
  free(t);
  /* a list broken off: its start when there is nothing better, and nothing when there is; one that ends well is whole
   */
  CHECK(!iptv_xtream_m3u(url, C, sizeof C - 1, S, sizeof S - 1, 1, &n));
  static const char ONE[] = "\xef\xbb\xbf[null,{\"stream_id\":7,\"name\":\"A\",\"category_id\":5},null,"
                            "{\"stream_id\":8,\"name\":\"B\"}, null ]\n";
  static const char GAPS[] = "{\"0\":{\"stream_id\":7,\"name\":\"A\"},\"3\":{\"stream_id\":8,\"name\":\"B\"}}";
  CHECK(!iptv_xtream_m3u(url, C, sizeof C - 9, ONE, sizeof ONE - 1, 1, &n)); /* (half the categories) */
  CHECK(!iptv_xtream_m3u(url, "<html>", 6, ONE, sizeof ONE - 1, 1, &n));
  static const struct {
    const char *t;
    size_t n;
  } good[] = { { ONE, sizeof ONE - 1 }, { GAPS, sizeof GAPS - 1 } };
  for (int i = 0; i < 2; i++) {
    t = iptv_xtream_m3u(url, i ? "{\"1\":{\"category_id\":\"5\",\"category_name\":\"X\"}}" : "[]", i ? 46 : 2,
                        good[i].t, good[i].n, 1, &n);
    CHECK(t && iptv_parse(t, n, LID, &l) == 2 && !l.truncated && !strcmp(iptv_name(&l, 1), "B"));
    if (t)
      iptv_free(&l);
    free(t);
  }
  { /* more channels than are kept, and more text than is read: the first ones, and it is said */
    size_t cap = IPTV_MAX_BYTES, o = 1;
    char *big = malloc(cap + 1);
    big[0] = '[';
    int k = 0;
    for (; k < IPTV_MAX_CHANNELS + 5; k++)
      o += (size_t)snprintf(big + o, cap - o, "%s{\"stream_id\":%d,\"name\":\"N\"}", k ? "," : "", k + 1);
    big[o++] = ']';
    t = iptv_xtream_m3u(url, NULL, 0, big, o, 1, &n);
    CHECK(t && iptv_parse(t, n, LID, &l) > 1000 && l.truncated);
    if (t)
      iptv_free(&l);
    free(t);
    o = 1;
    char pad[1001];
    memset(pad, 'x', 1000);
    pad[1000] = 0;
    for (k = 0; o + 1100 < cap; k++)
      o += (size_t)snprintf(big + o, cap - o, "%s{\"stream_id\":%d,\"x\":\"%s\"}", k ? "," : "", k + 1, pad);
    memset(big + o, ' ', cap - o);
    t = iptv_xtream_m3u(url, NULL, 0, big, cap, 1, &n);
    CHECK(t && iptv_parse(t, n, LID, &l) == k && l.truncated);
    if (t)
      iptv_free(&l);
    free(t);
    free(big);
  }
  /* what is no such answer, and every way one can be cut */
  static const char *const no[] = {
    "", "[]", "{}", "null", "<html>", "{\"user_info\":{\"auth\":0}}", "[[[[", "[\"a\"]"
  };
  for (size_t i = 0; i < sizeof no / sizeof *no; i++)
    CHECK(!iptv_xtream_m3u(url, no[i], strlen(no[i]), no[i], strlen(no[i]), 0, &n) && !n);
  for (size_t i = 0; i < sizeof S; i++) {
    char *own = malloc(i + 1), *cut = malloc(i + 1); /* (exact, for the address checks) */
    memcpy(own, S, i);
    memcpy(cut, C, i < sizeof C ? i : sizeof C - 1);
    free(iptv_xtream_m3u(url, cut, i < sizeof C ? i : sizeof C - 1, own, i, 0, &n));
    free(own);
    free(cut);
  }
}

/* attributes written with a slip, a channel in several categories, and lists that are not of channels */
static void slips(void) {
  static const struct {
    const char *line, *name, *group, *tvg;
  } T[] = {
    { "-1,tvg-id=\"c1\" group-title=\"Sport\",Nord 12", "Nord 12", "Sport", "c1" },
    { "-1 tvg-id=\"q1\" group-title=\"Sport,Nord 13", "Nord 13", "Sport", "q1" },
    { "-1 tvg-name=\"The \"Best\" Of, Vol 2\" group-title=\"Music\",The \"Best\" Of, Vol 2", "The \"Best\" Of, Vol 2",
      "Music", "" },
    { "-1 tvg-id = \"e1\" group-title = \"News\",Nord 17", "Nord 17", "News", "e1" },
    { "-1 tvg-name=\"A, B\" group-title=\"News\"", "A, B", "News", "" },
    { "-1 tvg-id=\"a\"group-title=\"News\",One, two \"three\"", "One, two \"three\"", "News", "a" },
    { "-1 group-title=\"News;Public\",Nord 1", "Nord 1", "News", "" },
    { "-1 group-title=\" ; Kids ;Family\",Nord 2", "Nord 2", "Kids", "" },
    { "-1 group-title=\"Food &amp; Drink;Family\",Nord 3", "Nord 3", "Food &amp; Drink", "" },
    { "-1 group-title=\";\",Nord 4", "Nord 4", "", "" },
  };
  for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
    char t[400];
    snprintf(t, sizeof t, "#EXTM3U\n#EXTINF:%s\nhttp://a/1\n", T[i].line);
    IptvList l;
    int n = iptv_parse(t, strlen(t), LID, &l);
    CHECK(n == 1);
    if (n == 1 && (strcmp(iptv_name(&l, 0), T[i].name) || strcmp(iptv_group(&l, 0), T[i].group) ||
                   strcmp(iptv_tvg_id(&l, 0), T[i].tvg))) {
      fprintf(stderr, "%s: \"%s\" in \"%s\", id \"%s\"\n", T[i].line, iptv_name(&l, 0), iptv_group(&l, 0),
              iptv_tvg_id(&l, 0));
      fails++;
    }
    iptv_free(&l);
  }
  IptvList l;
  CHECK(parse("#EXTM3U\n#EXTINF:-1 logo=http://a/l.png,Nord\n#EXTGRP:Film;Drama\nhttp://a/1\n", &l) == 1);
  CHECK(!strcmp(iptv_logo(&l, 0), "http://a/l.png") && !strcmp(iptv_group(&l, 0), "Film"));
  iptv_free(&l);
  /* one stream's own list: its pieces are no channels */
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6.0,\nhttps://a/seg9.ts\n", &l) == 0 && !l.skipped);
}

static void ampersands(void) { /* an "&" in a category's name, and the ";" between two */
  static const char T[] = "#EXTM3U\n#EXTINF:-1 group-title=\"R&B;Soul\",A\nhttp://a/1\n"
                          "#EXTINF:-1 group-title=\"News &amp; Talk;Public\",B\nhttp://a/2\n";
  IptvList l;
  CHECK(iptv_parse(T, sizeof T - 1, LID, &l) == 2);
  CHECK(!strcmp(iptv_group(&l, 0), "R&B") && !strcmp(iptv_group(&l, 1), "News &amp; Talk"));
  iptv_free(&l);
}
int main(void) {
  basics();
  line_ends_and_bom();
  attribute_forms();
  odd_lines();
  not_a_playlist();
  slips();
  caps();
  ids();
  xtream();
  panel();
  ampersands();
  url_check();
  garbage();
  if (fails) {
    fprintf(stderr, "%d check(s) failed\n", fails);
    return 1;
  }
  printf("iptv: all checks passed\n");
  return 0;
}
