/* tests/hlsrw: an HLS playlist's addresses made the header proxy's own (src/core/hlsrw.c), no app */
#include "core/hlsrw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

static void ok(int pass, const char *what) {
  fails += !pass;
  printf("%s %s\n", pass ? "ok  " : "FAIL", what);
}
static void res(const char *base, const char *rel, const char *want) {
  char out[512];
  hls_resolve(base, rel, out, sizeof out);
  fails += strcmp(out, want) != 0;
  printf("%s %s + %s -> %s\n", strcmp(out, want) ? "FAIL" : "ok  ", base, rel, out);
}
static const char *local_of(const char *abs) { /* the address the playlist should now name for abs */
  static char out[4400];
  return hls_local(8080, 7, abs, out, sizeof out) ? out : "";
}

int main(void) {
  char loc[4400], url[4096];
  unsigned id = 0;
  ok(!hls_local(8080, 7, "https://cdn.test/a.ts", loc, sizeof loc), "no address before the proxy has its secret");
  static const unsigned char key[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
  hls_set_key(key);
  ok(hls_is_playlist("#EXTM3U\n", 8) && hls_is_playlist("\xEF\xBB\xBF\r\n#EXTM3U", 12), "a playlist");
  ok(!hls_is_playlist("G@\x00\x10", 4) && !hls_is_playlist("#EXT", 4), "not a playlist");

  const char *b = "https://cdn.test/live/ch1/index.m3u8?token=abc";
  res(b, "seg1.ts", "https://cdn.test/live/ch1/seg1.ts");
  res(b, "../ch2/a.m3u8", "https://cdn.test/live/ch1/../ch2/a.m3u8");
  res(b, "/root/seg.ts?x=1", "https://cdn.test/root/seg.ts?x=1");
  res(b, "//other.test/s.ts", "https://other.test/s.ts");
  res(b, "http://abs.test/s.ts", "http://abs.test/s.ts");
  res(b, "data:text/plain,x", "data:text/plain,x");
  res("https://cdn.test", "seg.ts", "https://cdn.test/seg.ts");
  res("https://cdn.test/a/b.m3u8", "?part=2", "https://cdn.test/a/b.m3u8?part=2");

  ok(hls_local(8080, 7, "https://cdn.test/a/seg 1.ts?t=1", loc, sizeof loc) &&
         !strncmp(loc, "http://127.0.0.1:8080/u/7/", 26) && strstr(loc, "/seg_1.ts") == loc + strlen(loc) - 9,
     "a local address keeps the file's name");
  ok(hls_local_parse(loc + 21, &id, url, sizeof url) && id == 7 && !strcmp(url, "https://cdn.test/a/seg 1.ts?t=1"),
     "and reads back");
  ok(!hls_local(8080, 7, "skd://key", loc, sizeof loc), "only http(s)");
  ok(!hls_local_parse("/s/7/index.m3u8", &id, url, sizeof url) &&
         !hls_local_parse("/u/7/zz/a.ts", &id, url, sizeof url) &&
         !hls_local_parse("/u/7/66696c653a2f2f78/x", &id, url, sizeof url),
     "not a /u/ address, bad hex, a file: address");
  /* another program on the device writing its own /u/ address: the proxy would send the stream's headers there */
  ok(hls_local(8080, 7, "https://cdn.test/a/seg.ts", loc, sizeof loc) &&
         hls_local_parse(loc + 21, &id, url, sizeof url),
     "the proxy's own address");
  {
    char forged[4400];
    snprintf(forged, sizeof forged, "%s", loc + 21);
    char *tag = forged + strlen("/u/7/");
    tag[0] = tag[0] == '0' ? '1' : '0';
    ok(!hls_local_parse(forged, &id, url, sizeof url), "a wrong tag is refused");
    snprintf(forged, sizeof forged, "%s", loc + 21);
    forged[3] = '8'; /* the same address for another stream */
    ok(!hls_local_parse(forged, &id, url, sizeof url), "a tag for another stream id is refused");
    ok(!hls_local_parse("/u/7/68747470733a2f2f65766c2e746573742f/x", &id, url, sizeof url),
       "an address with no tag (https://evl.test/) is refused");
  }

  const char *master = "#EXTM3U\r\n"
                       "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",NAME=\"pt\",URI=\"audio/pt.m3u8\"\r\n"
                       "#EXT-X-STREAM-INF:BANDWIDTH=800000,AUDIO=\"a\"\r\n"
                       "720p/index.m3u8\r\n"
                       "#EXT-X-KEY:METHOD=AES-128,URI=\"https://keys.test/k?id=1\",IV=0x1\n"
                       "#EXT-X-MAP:URI=\"init.mp4\"\n"
                       "#EXT-X-SESSION-KEY:METHOD=SAMPLE-AES,URI=\"skd://drm\"\n"
                       "#EXTINF:6.0,\n"
                       "  https://cdn2.test/seg9.ts  \n"
                       "# a comment with URI=\"x.ts\"\n";
  size_t n = 0;
  char *o = hls_rewrite(master, strlen(master), b, 8080, 7, &n);
  ok(o && n == strlen(o), "rewritten");
  if (o) {
    char want[300];
    snprintf(want, sizeof want, "URI=\"%s\"\n", local_of("https://cdn.test/live/ch1/audio/pt.m3u8"));
    ok(strstr(o, want) && strstr(o, "GROUP-ID=\"a\",NAME=\"pt\",URI=\"http://127.0.0.1:8080/u/7/"),
       "a rendition's URI");
    snprintf(want, sizeof want, "\n%s\n", local_of("https://cdn.test/live/ch1/720p/index.m3u8"));
    ok(strstr(o, want) != NULL, "a variant");
    snprintf(want, sizeof want, "URI=\"%s\",IV=0x1\n", local_of("https://keys.test/k?id=1"));
    ok(strstr(o, want) != NULL, "a key");
    snprintf(want, sizeof want, "#EXT-X-MAP:URI=\"%s\"\n", local_of("https://cdn.test/live/ch1/init.mp4"));
    ok(strstr(o, want) != NULL, "an init section");
    ok(strstr(o, "URI=\"skd://drm\"\n") != NULL, "another scheme as it is");
    snprintf(want, sizeof want, "#EXTINF:6.0,\n%s\n", local_of("https://cdn2.test/seg9.ts"));
    ok(strstr(o, want) != NULL, "an absolute segment");
    ok(strstr(o, "# a comment with URI=\"x.ts\"\n") != NULL && !strchr(o, '\r'), "a comment as it is, lines in LF");
    ok(!strncmp(o, "#EXTM3U\n#EXT-X-MEDIA:", 21), "tags kept");
    free(o);
  }
  { /* a space after the comma, and a scheme in capitals */
    const char *spaced = "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128, URI=\"key.bin\", IV=0x1\n"
                         "#EXT-X-MEDIA:TYPE=AUDIO,\tNAME=\"the, URI=x\" ,  URI=\"HTTPS://cdn.test/a.m3u8\"\n";
    o = hls_rewrite(spaced, strlen(spaced), b, 8080, 7, &n);
    char want[700];
    snprintf(want, sizeof want, "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128, URI=\"%s\", IV=0x1\n",
             local_of("https://cdn.test/live/ch1/key.bin"));
    ok(o && !strncmp(o, want, strlen(want)), "a key after a comma and a space");
    snprintf(want, sizeof want, "#EXT-X-MEDIA:TYPE=AUDIO,\tNAME=\"the, URI=x\" ,  URI=\"%s\"\n",
             local_of("HTTPS://cdn.test/a.m3u8"));
    ok(o && strstr(o, want), "a rendition whose address has its scheme in capitals");
    ok(hls_local_parse(local_of("HTTPS://cdn.test/a.m3u8") + 21, &id, url, sizeof url) &&
           !strcmp(url, "HTTPS://cdn.test/a.m3u8"),
       "which reads back");
    free(o);
  }
  { /* a byte-order mark before #EXTM3U: dropped, and the first line stays the playlist's tag (not an address) */
    const char *bom = "\xEF\xBB\xBF#EXTM3U\n#EXTINF:6,\nseg.ts\n";
    o = hls_rewrite(bom, strlen(bom), b, 8080, 7, &n);
    char want[300];
    snprintf(want, sizeof want, "#EXTM3U\n#EXTINF:6,\n%s\n", local_of("https://cdn.test/live/ch1/seg.ts"));
    ok(o && !strcmp(o, want) && hls_is_playlist(o, n), "a playlist with a byte-order mark");
    free(o);
  }
  { /* an address of 2,000 characters (a long signed CDN address) is made local too, with its name */
    char lng[2001];
    int k = snprintf(lng, sizeof lng, "https://cdn.test/a/seg.ts?sig=");
    memset(lng + k, 'x', sizeof lng - 1 - k);
    lng[sizeof lng - 1] = 0;
    char lo[2 * 2000 + 256];
    ok(hls_local(8080, 7, lng, lo, sizeof lo) && hls_local_parse(lo + 21, &id, url, sizeof url) && !strcmp(url, lng) &&
           strstr(lo, "/seg.ts") == lo + strlen(lo) - 7,
       "a 2,000-character address");
  }
  { /* the addon's login goes to the stream's own server only */
    const char *s = "https://cdn.test/live/a.m3u8";
    ok(hls_same_origin(s, "https://CDN.test/seg.ts?x=1") && hls_same_origin(s, "HTTPS://cdn.test:443/b") &&
           hls_same_origin("http://cdn.test/a", "http://cdn.test:80") && hls_same_origin(s, "https://u:p@cdn.test/b") &&
           hls_same_origin("https://[::1]:8443/a", "https://[::1]:8443/b"),
       "the same server");
    ok(!hls_same_origin(s, "https://cdn.test:8443/b") && !hls_same_origin(s, "http://cdn.test/b") &&
           !hls_same_origin(s, "https://a.cdn.test/b") && !hls_same_origin(s, "https://cdn.test.evil.test/b") &&
           !hls_same_origin(s, "https://cdn.test@evil.test/b") && !hls_same_origin(s, "https://evil.test/https://cdn.test/") &&
           !hls_same_origin(s, "https://evil.test?@cdn.test/") && !hls_same_origin(s, "https://cdn.test:/b") &&
           !hls_same_origin(s, "https://cdn.test:4294967739/b") && !hls_same_origin("ftp://cdn.test/a", "ftp://cdn.test/a") &&
           !hls_same_origin("https:///a", "https:///a") && !hls_same_origin("", ""),
       "another server");
    char h[256] = "Referer: https://x/\nCookie: a=b\nauthorization : Bearer t\nProxy-Authorization: x\nCookie2: k\n"
                  "User-Agent: Cookie: u\n COOKIE: c\nOrigin: https://x";
    hls_strip_creds(h);
    ok(!strcmp(h, "Referer: https://x/\nCookie2: k\nUser-Agent: Cookie: u\nOrigin: https://x"), "no login, the rest kept");
    char last[] = "Cookie: a=b", none[] = "";
    hls_strip_creds(last);
    hls_strip_creds(none);
    ok(!last[0] && !none[0], "nothing but a login");
  }
  { /* the login in an address, as the header a server asks for it in */
    char bare[200], h[200];
    ok(hls_url_login("http://user:pass@tv.test:9981/stream/1.m3u8?a=b@c", bare, sizeof bare, h, sizeof h) &&
           !strcmp(bare, "http://tv.test:9981/stream/1.m3u8?a=b@c") &&
           !strcmp(h, "Authorization: Basic dXNlcjpwYXNz\n"),
       "a login taken out of an address");
    ok(hls_url_login("HTTPS://a%40b:p%3Aw%@tv.test", bare, sizeof bare, h, sizeof h) &&
           !strcmp(bare, "HTTPS://tv.test") && !strcmp(h, "Authorization: Basic YUBiOnA6dyU=\n"),
       "written with %40 and %3A"); /* a@b:p:w% */
    ok(hls_url_login("http://user@tv.test/", bare, sizeof bare, h, sizeof h) &&
           !strcmp(h, "Authorization: Basic dXNlcjo=\n"),
       "a name alone");
    ok(!hls_url_login("http://tv.test/a@b", bare, sizeof bare, h, sizeof h) &&
           !hls_url_login("http://tv.test?u=a:b@c", bare, sizeof bare, h, sizeof h) &&
           !hls_url_login("http://@tv.test/", bare, sizeof bare, h, sizeof h) &&
           !hls_url_login("rtsp://u:p@tv.test/", bare, sizeof bare, h, sizeof h) &&
           !hls_url_login("http://u:p@tv.test/", bare, 10, h, sizeof h) &&
           !hls_url_login("http://u:p@tv.test/", bare, sizeof bare, h, 20),
       "no login, another scheme, no room");
  }
  if (fails)
    printf("%d FAILED\n", fails);
  else
    puts("HLS playlist rewrite passed");
  return fails != 0;
}
