/* addon addresses: the transport URL's base, and the request URLs built on it (issue #5: Meteor carries its whole
   setup in the address, often past 512 characters; addons with a ?query keep it on every request, as the official core)
 */
#include "core/addons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* addons.c asks the store for the addon list only in code this test does not reach */
cJSON *sb_addons(void) {
  return NULL;
}
int sb_addon_on(const cJSON *a) {
  (void)a;
  return 1;
}

static int fails;
static void eq(const char *what, const char *got, const char *want) {
  if (strcmp(got, want)) {
    fails++;
    printf("FAIL %s\n  got  %s\n  want %s\n", what, got, want);
  } else
    printf("ok   %s\n", what);
}
static void base_of(const char *transport, char *out, size_t cap) {
  cJSON *ad = cJSON_CreateObject();
  cJSON_AddStringToObject(ad, "transportUrl", transport);
  addon_base(ad, out, cap);
  cJSON_Delete(ad);
}
int main(void) {
  char b[ADDON_URL_MAX], u[ADDON_URL_MAX + 512];
  base_of("https://v3-cinemeta.strem.io/manifest.json", b, sizeof b);
  eq("plain base", b, "https://v3-cinemeta.strem.io");
  addon_url(u, sizeof u, b, "meta", "movie", "tt0816692", NULL);
  eq("plain meta", u, "https://v3-cinemeta.strem.io/meta/movie/tt0816692.json");
  base_of("https://x.example/abc/", b, sizeof b);
  eq("no manifest.json, trailing slash", b, "https://x.example/abc");

  /* a ?query stays on every request, after the path */
  base_of("https://q.example/cfg/manifest.json?token=a1&lang=hu", b, sizeof b);
  eq("query base", b, "https://q.example/cfg?token=a1&lang=hu");
  addon_url(u, sizeof u, b, "stream", "series", "tt1:1:2", NULL);
  eq("query stream", u, "https://q.example/cfg/stream/series/tt1%3A1%3A2.json?token=a1&lang=hu");
  addon_url(u, sizeof u, b, "subtitles", "movie", "tt1", "videoSize=5");
  eq("query subtitles", u, "https://q.example/cfg/subtitles/movie/tt1/videoSize=5.json?token=a1&lang=hu");
  addon_join(u, sizeof u, b, "/catalog/movie/top");
  eq("query catalog path", u, "https://q.example/cfg/catalog/movie/top?token=a1&lang=hu");
  {
    char p[ADDON_URL_MAX + 512];
    snprintf(p, sizeof p, "%s", u);
    addon_join(u, sizeof u, p, "/skip=20.json");
    eq("query catalog page", u, "https://q.example/cfg/catalog/movie/top/skip=20.json?token=a1&lang=hu");
  }

  /* a Meteor-sized address (1500 characters of setup) comes through whole */
  char tok[1501];
  for (int i = 0; i < 1500; i++)
    tok[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"[(i * 7) % 64];
  tok[1500] = 0;
  char t[1700], want[2000];
  snprintf(t, sizeof t, "https://meteor.example/%s/manifest.json", tok);
  base_of(t, b, sizeof b);
  snprintf(want, sizeof want, "https://meteor.example/%s", tok);
  eq("long base kept whole", b, want);
  addon_url(u, sizeof u, b, "stream", "movie", "tt0816692", NULL);
  snprintf(want, sizeof want, "https://meteor.example/%s/stream/movie/tt0816692.json", tok);
  eq("long stream URL kept whole", u, want);
  /* a whole sign-in in the address (8000 characters): short and legible in the lists, whole on the way out */
  {
    static char big[8001], url[9000], full[9000];
    for (int i = 0; i < 8000; i++)
      big[i] = "0123456789abcdef"[(i * 7 + i / 16) % 16];
    snprintf(url, sizeof url, "https://videos.example/%s/manifest.json", big);
    base_of(url, b, sizeof b);
    addon_url(u, sizeof u, b, "meta", "YouTube", "yt_id:abc", NULL);
    eq("long: on its own host", strncmp(b, "https://videos.example/", 23) ? "no" : "yes", "yes");
    eq("long: short in the lists", strlen(b) < 80 && !strstr(b, "0123456789abcdef0123") ? "yes" : "no", "yes");
    char *f = addon_full(u);
    snprintf(full, sizeof full, "https://videos.example/%s/meta/YouTube/yt_id%%3Aabc.json", big);
    eq("long: whole on the way out", f ? f : "(none)", full);
    free(f);
    snprintf(url, sizeof url, "https://videos.example/manifest.json?setup=%s", big);
    char b2[ADDON_URL_MAX];
    base_of(url, b2, sizeof b2);
    eq("long: another address, another stand-in", strcmp(b, b2) ? "yes" : "no", "yes");
    addon_join(u, sizeof u, b2, "/catalog/YouTube/a.json");
    f = addon_full(u);
    snprintf(full, sizeof full, "https://videos.example/catalog/YouTube/a.json?setup=%s", big);
    eq("long: its query last", f ? f : "(none)", full);
    free(f);
    eq("long: an ordinary address is left alone", addon_full("https://videos.example/x/meta/a/b.json") ? "no" : "yes",
       "yes");
    eq("long: an unknown stand-in", addon_full("https://videos.example/.long/0123456789abcdef/a.json") ? "no" : "yes",
       "yes");
  }
  /* a channel whose id is a whole address in base64 (a bridge to another app's plugins): short in the lists, itself in
     the address that is asked, also on a long base; the same stand-in each time */
  {
    static char id[3000], id2[3000], want2[3200];
    char s1[64], s2[64], s3[64];
    strcpy(id, "cnc:");
    for (int i = 4; i < 2996; i++)
      id[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"[(i * 7 + i / 64) % 64];
    strcpy(id + 2996, "a==");
    strcpy(id2, id);
    id2[2000] = id[2000] == 'x' ? 'y' : 'x';
    eq("long id: kept", addon_id_short(id, s1, sizeof s1) && strlen(s1) < sizeof s1 ? "yes" : "no", "yes");
    eq("long id: begins as it did", strncmp(s1, id, 40) ? "no" : "yes", "yes");
    addon_id_short(id2, s2, sizeof s2);
    addon_id_short(id, s3, sizeof s3);
    eq("long id: another id, another stand-in", strcmp(s1, s2) ? "yes" : "no", "yes");
    eq("long id: the same each time", s3, s1);
    addon_url(u, sizeof u, "https://bridge.example/u/1", "stream", "tv", s1, NULL);
    char *f = addon_full(u);
    snprintf(want2, sizeof want2, "https://bridge.example/u/1/stream/tv/cnc%%3A%.*s%%3D%%3D.json", 2993, id + 4);
    eq("long id: whole on the way out", f ? f : "(none)", want2);
    free(f);
    f = addon_id_full(s2);
    eq("long id: itself again", f ? f : "(none)", id2);
    free(f);
    /* an addon whose prefix is longer than what the stand-in keeps is asked for its own channels, and only those */
    cJSON *far = cJSON_Parse("{\"manifest\":{\"types\":[\"tv\"],\"resources\":[\"stream\"]}}");
    cJSON *pre = cJSON_AddArrayToObject(cJSON_GetObjectItem(far, "manifest"), "idPrefixes");
    char p50[51];
    snprintf(p50, sizeof p50, "%s", id2);
    cJSON_AddItemToArray(pre, cJSON_CreateString(p50));
    eq("long id: a long prefix", addon_serves(far, "stream", "tv", s2) ? "asked" : "not asked", "asked");
    p50[49] = p50[49] == 'x' ? 'y' : 'x';
    cJSON_ReplaceItemInArray(pre, 0, cJSON_CreateString(p50));
    eq("long id: another long prefix", addon_serves(far, "stream", "tv", s2) ? "asked" : "not asked", "not asked");
    cJSON_Delete(far);
    eq("a short id is itself", addon_id_short("tt0816692", s3, sizeof s3) ? s3 : "(none)", "tt0816692");
    eq("a short id has none behind it", addon_id_full("tt0816692") ? "no" : "yes", "yes");
    eq("an unknown stand-in", addon_id_full("cnc:abc~~0123456789abcdef") ? "no" : "yes", "yes");
    static char huge[9001];
    memset(huge, 'a', 9000);
    eq("an id too long to ask for", addon_id_short(huge, s3, sizeof s3) || s3[0] ? "kept" : "left out", "left out");
    /* more than are kept: the last ones are there, the first are gone */
    char last[64] = "";
    for (int i = 0; i < 17000; i++) {
      snprintf(id2, sizeof id2, "cnc:%070d", i);
      addon_id_short(id2, last, sizeof last);
    }
    f = addon_id_full(last);
    eq("many long ids: the last", f ? f : "(none)", id2);
    free(f);
    eq("many long ids: the oldest left", addon_id_full(s1) ? "still there" : "gone", "gone");
    eq("many long ids: which is known", addon_id_lost(s1) && !addon_id_lost(last) ? "yes" : "no", "yes");
    eq("an ordinary id is never lost",
       addon_id_lost("tt0816692") || addon_id_lost("a~~b") || addon_id_lost("news~~0123456789abcdef") ? "yes" : "no",
       "no");
  }
  /* a catalog asked with a genre picked from its options: that one, whether or not it is required, and the other
     required properties as the default row has them */
  {
    char x[200];
    cJSON *req =
              cJSON_Parse("{\"extra\":[{\"name\":\"genre\",\"isRequired\":true,\"options\":[\"Sports\",\"News\"]}]}"),
          *opt = cJSON_Parse("{\"extra\":[{\"name\":\"genre\",\"options\":[\"Docs\"]},{\"name\":\"search\"}]}"),
          *two = cJSON_Parse("{\"extra\":[{\"name\":\"year\",\"isRequired\":true,\"options\":[\"2025\",\"2024\"]},"
                             "{\"name\":\"genre\",\"isRequired\":true,\"options\":[\"A\"]}]}"),
          *bad = cJSON_Parse("{\"extra\":[{\"name\":\"search\",\"isRequired\":true},{\"name\":\"genre\"}]}"),
          *old = cJSON_Parse("{\"extraSupported\":[\"genre\"]}");
    eq("genre picked, required", addon_cat_extra_with(req, "genre", "News", x, sizeof x) ? "-1" : x, "genre=News");
    eq("genre picked, optional", addon_cat_extra_with(opt, "genre", "Docs", x, sizeof x) ? "-1" : x, "genre=Docs");
    eq("genre with spaces encoded", addon_cat_extra_with(req, "genre", "Movies and series", x, sizeof x) ? "-1" : x,
       "genre=Movies%20and%20series");
    eq("other required kept", addon_cat_extra_with(two, "genre", "B", x, sizeof x) ? "-1" : x, "year=2025&genre=B");
    eq("other required without options", addon_cat_extra_with(bad, "genre", "Docs", x, sizeof x) ? "-1" : x, "-1");
    eq("old short form", addon_cat_extra_with(old, "genre", "News", x, sizeof x) ? "-1" : x, "genre=News");
    cJSON_Delete(req);
    cJSON_Delete(opt);
    cJSON_Delete(two);
    cJSON_Delete(bad);
    cJSON_Delete(old);
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
