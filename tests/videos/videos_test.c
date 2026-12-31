/* tests/videos: which catalogues and entries are a video site's (src/core/videos.c), from the shapes the addons send */
#include "core/videos.h"
#include <stdio.h>
#include <string.h>

static int bad;
#define OK(c)                                            \
  do {                                                   \
    if (!(c)) {                                          \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
      bad++;                                             \
    }                                                    \
  } while (0)

static int cats(const char *manifest) { /* how many of its catalogues are video ones */
  cJSON *m = cJSON_Parse(manifest);
  const cJSON *c;
  int n = 0;
  cJSON_ArrayForEach(c, cJSON_GetObjectItem(m, "catalogs"))
    n += vid_catalogue(m, c);
  cJSON_Delete(m);
  return n;
}
static const char *line(const char *meta) {
  static char out[96];
  cJSON *m = cJSON_Parse(meta);
  vid_line(m, out, sizeof out);
  cJSON_Delete(m);
  return out;
}
static const char *order(const char *videos) {
  static char out[64];
  int ix[16];
  cJSON *v = cJSON_Parse(videos);
  int n = vid_order(v, ix, 16);
  out[0] = 0;
  for (int i = 0; i < n; i++)
    snprintf(out + strlen(out), sizeof out - strlen(out), "%d", ix[i]);
  cJSON_Delete(v);
  return out;
}

int main(void) {
  OK(vid_id("yt_id:UCxyz") && vid_id("yt:abc") && vid_id("yt_abc") && vid_id("youtube:abc") && vid_id("YT-abc"));
  OK(!vid_id("ytsomething") && !vid_id("tt0111161") && !vid_id("mhub:live:1") && !vid_id("") && !vid_id(NULL));

  /* the address of a video's page, and nothing else of YouTube's */
  char yt[20];
  OK(vid_link("https://www.youtube.com/watch?v=jNQXAC9IVRw", yt, sizeof yt) && !strcmp(yt, "jNQXAC9IVRw"));
  OK(vid_link("https://youtu.be/jNQXAC9IVRw?t=5", yt, sizeof yt) && !strcmp(yt, "jNQXAC9IVRw"));
  OK(vid_link("https://m.youtube.com/shorts/aqz-KE-bpKQ&x=1", yt, sizeof yt) && !strcmp(yt, "aqz-KE-bpKQ"));
  OK(!vid_link("https://www.youtube.com/channel/UCxyz", yt, sizeof yt) && !vid_link("https://www.youtube.com/", yt, 20));
  OK(!vid_link("https://www.youtube.com.example/watch?v=jNQXAC9IVRw", yt, sizeof yt) && !vid_link(NULL, yt, 20));
  OK(!vid_link("https://www.youtube.com/watch?v=", yt, sizeof yt) && !vid_link("https://youtu.be/a/../b", yt, 20));
  OK(!vid_link("https://youtu.be/aaaaaaaaaaaaaaaaaaaaaaaaaaaa", yt, sizeof yt) && !vid_link("http://youtu.be/x", yt, 20));

  /* the channels addon: type "channel" and YouTube's ids alone */
  OK(cats("{\"idPrefixes\":[\"yt_id:\"],\"catalogs\":[{\"type\":\"channel\",\"id\":\"top\"},"
          "{\"type\":\"channel\",\"id\":\"videos\"}]}") == 2);
  /* live channels of the same type stay where they are: other ids, some other ids, or no word about them */
  OK(cats("{\"idPrefixes\":[\"mhub\"],\"catalogs\":[{\"type\":\"channel\",\"id\":\"live\"}]}") == 0);
  OK(cats("{\"idPrefixes\":[\"yt_id:\",\"mhub\"],\"catalogs\":[{\"type\":\"channel\",\"id\":\"live\"}]}") == 0);
  OK(cats("{\"catalogs\":[{\"type\":\"channel\",\"id\":\"live\"}]}") == 0);
  OK(cats("{\"catalogs\":[{\"type\":\"tv\",\"id\":\"youtube\"}]}") == 0);
  /* the ids named by a resource */
  OK(cats("{\"resources\":[\"catalog\",{\"name\":\"meta\",\"types\":[\"channel\"],\"idPrefixes\":[\"yt\"]}],"
          "\"catalogs\":[{\"type\":\"channel\",\"id\":\"a\"}]}") == 1);
  OK(cats("{\"idPrefixes\":[\"yt\"],\"resources\":[{\"name\":\"meta\",\"idPrefixes\":[\"mhub\"]}],"
          "\"catalogs\":[{\"type\":\"channel\",\"id\":\"a\"}]}") == 0);
  /* a type of its own, by its name or by the ids; films and series never */
  OK(cats("{\"catalogs\":[{\"type\":\"YouTube\",\"id\":\"a\"},{\"type\":\"yt_search\",\"id\":\"b\"},"
          "{\"type\":\"My YT\",\"id\":\"c\"}]}") == 3);
  OK(cats(
         "{\"idPrefixes\":[\"yt_id:\"],\"catalogs\":[{\"type\":\"Clips\",\"id\":\"a\"},{\"type\":\"movie\",\"id\":\"b\"},"
         "{\"type\":\"series\",\"id\":\"c\"}]}") == 1);
  OK(cats("{\"idPrefixes\":[\"tt\"],\"catalogs\":[{\"type\":\"bytes\",\"id\":\"a\"},{\"type\":\"events\",\"id\":\"b\"},"
          "{\"type\":\"other\",\"id\":\"c\"}]}") == 0);

  OK(vid_kind("channel", "yt_id:UC1", "square") == VID_CHANNEL);
  OK(vid_kind("channel", "yt_id:UC1", NULL) == VID_CHANNEL);
  OK(vid_kind("channel", "yt_abc", "landscape") == VID_VIDEO);
  OK(vid_kind("YouTube", "yt_id:abc", "landscape") == VID_VIDEO);
  OK(vid_kind("YouTube", "yt_id:UC1", "square") == VID_CHANNEL);
  OK(vid_kind("yt_video", "yt:abc", NULL) == VID_VIDEO);
  OK(vid_kind("channel", "mhub:live:1", "square") == VID_NONE);
  OK(vid_kind("channel", "mhub:live:1", "landscape") == VID_NONE);
  OK(vid_kind("movie", "yt_abc", "landscape") == VID_NONE && vid_kind("series", "yt:abc", "landscape") == VID_NONE);
  OK(vid_kind("tv", "yt:abc", NULL) == VID_NONE && vid_kind(NULL, "yt:abc", NULL) == VID_NONE);

  OK(!strcmp(
      line("{\"released\":\"2026-12-03T10:00:00.000Z\",\"runtime\":\"12 min\",\"links\":[{\"name\":\"Lofi  Room\","
           "\"category\":\"Directors\"}]}"),
      "2026-12-03   12 min   Lofi Room"));
  OK(!strcmp(line("{\"releaseInfo\":2025,\"links\":[{\"name\":\"Drama\",\"category\":\"Genres\"}]}"), "2025"));
  OK(!strcmp(line("{\"releaseInfo\":\"12:34\",\"director\":[\"Orbit\"],\"released\":\"1970-01-01T00:00:00Z\"}"),
             "12:34   Orbit"));
  OK(!strcmp(line("{\"releaseInfo\":\"2019-\",\"runtime\":\"1h 2m\"}"), "2019   1h 2m"));
  OK(!strcmp(line("{}"), ""));
  {
    /* a long name is cut at the end of a letter */
    char j[400] = "{\"director\":\"";
    for (int i = 0; i < 80; i++)
      strcat(j, "\xc3\xa9");
    strcat(j, "\"}");
    const char *l = line(j);
    OK(strlen(l) < 96 && strlen(l) % 2 == 0);
  }
  VidLine p;
  vid_line_parts("2026-12-03   12 min   Lofi Room", &p);
  OK(!strcmp(p.date, "2026-12-03") && !strcmp(p.length, "12 min") && !strcmp(p.channel, "Lofi Room"));
  vid_line_parts("2025   Orbit", &p);
  OK(!strcmp(p.date, "2025") && !p.length[0] && !strcmp(p.channel, "Orbit"));
  vid_line_parts("12:34", &p);
  OK(!p.date[0] && !strcmp(p.length, "12:34") && !p.channel[0]);
  vid_line_parts("", &p);
  OK(!p.date[0] && !p.length[0] && !p.channel[0]);

  char u[128];
  vid_picture("https://i.ytimg.com/vi/abc/default.jpg", u, sizeof u);
  OK(!strcmp(u, "https://i.ytimg.com/vi/abc/hqdefault.jpg"));
  vid_picture("https://i4.ytimg.com/vi/abc/mqdefault.jpg?x=1", u, sizeof u);
  OK(!strcmp(u, "https://i4.ytimg.com/vi/abc/hqdefault.jpg"));
  vid_picture("https://i.ytimg.com/vi/abc/maxresdefault.jpg", u, sizeof u);
  OK(!strcmp(u, "https://i.ytimg.com/vi/abc/maxresdefault.jpg"));
  vid_picture("https://example.org/default.jpg", u, sizeof u);
  OK(!strcmp(u, "https://example.org/default.jpg"));

  /* oldest first as sent: newest first as shown; undated ones last, in their own order */
  OK(!strcmp(
      order(
          "[{\"id\":\"a\",\"released\":\"2023-01-01T00:00:00Z\"},{\"id\":\"b\",\"released\":\"2024-01-01T00:00:00Z\"},"
          "{\"id\":\"c\"},{\"id\":\"d\",\"released\":\"2025-01-01T00:00:00Z\"},{\"id\":\"e\"}]"),
      "31024"));
  OK(!strcmp(
      order(
          "[{\"id\":\"a\",\"released\":\"1970-01-01T00:00:00Z\"},{\"id\":\"b\",\"released\":\"1970-01-01T00:00:00Z\"}]"),
      "01"));
  /* an entry that only links to a page is not a video */
  OK(!strcmp(
      order(
          "[{\"id\":\"a\",\"streams\":[{\"externalUrl\":\"https://x\"}]},{\"id\":\"b\",\"streams\":[{\"ytId\":\"q\"}]},"
          "{\"id\":\"c\",\"streams\":[]},{\"title\":\"no id\"}]"),
      "12"));
  OK(vid_order(NULL, NULL, 4) == 0);

  OK(!strcmp(line("{\"runtime\":\"0 min\",\"releaseInfo\":1970,\"director\":\"Orbit\"}"), "Orbit"));
  OK(vid_type("YouTube") && vid_type("yt_search") && !vid_type("channel") && !vid_type("analytics"));
  /* a channel's own name in its details, and nothing else touched */
  static const char *const N[][3] = { { "UC1", "Orbit - Videos", "Orbit" },
                                      { "UC1", "Orbital - Videos", "Orbital - Videos" },
                                      { "UC1", "Orbit", "Orbit" } };
  for (int i = 0; i < 3; i++) {
    char j[300];
    snprintf(
        j, sizeof j,
        "{\"id\":\"yt_id:%s\",\"type\":\"YouTube\",\"posterShape\":\"square\",\"name\":\"%s\",\"links\":[{\"name\":"
        "\"Orbit\",\"category\":\"Directors\"}]}",
        N[i][0], N[i][1]);
    cJSON *m = cJSON_Parse(j);
    vid_tidy(m);
    OK(!strcmp(cJSON_GetObjectItem(m, "name")->valuestring, N[i][2]));
    cJSON_Delete(m);
  }
  return bad != 0;
}
