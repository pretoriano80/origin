/* The addon protocol's links to a page of the app: what each names, escapes undone, and which are no such link */
#include "core/applink.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int title(const char *u, const char *type, const char *id, const char *vid) {
  Item it;
  return applink_title(u, &it) && !strcmp(it.type, type) && !strcmp(it.id, id) && !strcmp(it.videoId, vid);
}
static int search(const char *u, const char *want) {
  char q[40];
  return applink_search(u, q, sizeof q) && !strcmp(q, want);
}
static CatLink c;
static int cat(const char *u, const char *addon, const char *type, const char *id, const char *extra) {
  return applink_catalogue(u, &c) && !strcmp(c.addon, addon) && !strcmp(c.type, type) && !strcmp(c.id, id) &&
         !strcmp(c.extra, extra);
}
int main(void) {
  Item it;
  char q[40], u[700];
  assert(title("stremio:///detail/movie/tt0111161", "movie", "tt0111161", ""));
  assert(title("stremio:///detail/series/tt0944947/tt0944947:1:2", "series", "tt0944947", "tt0944947:1:2"));
  assert(title("stremio:///detail/series/kitsu%3A1/kitsu%3a1%3A5?autoPlay=true", "series", "kitsu:1", "kitsu:1:5"));
  assert(title("stremio:///detail/movie/tt0111161?x=/y", "movie", "tt0111161", ""));
  assert(title("stremio:///detail/movie/tt0111161/", "movie", "tt0111161", ""));
  assert(!applink_title("stremio:///detail/movie", &it) && !applink_title("stremio:///detail//tt1", &it));
  assert(!applink_title("https://addon.test/detail/movie/tt1", &it) && !applink_title(NULL, &it));
  assert(!applink_title("stremio:///detail/movie/tt1%0a2", &it));
  snprintf(u, sizeof u, "stremio:///detail/movie/%0100d", 1);
  assert(!applink_title(u, &it)); /* (an id cut short is another title's) */

  assert(search("stremio:///search?search=Tom%20Hanks", "Tom Hanks") &&
         search("stremio:///search?search=Tom+Hanks", "Tom Hanks"));
  assert(search("stremio:///search?a=1&query=C%2B%2B#x", "C++") && search("stremio:///search/?search=a%26b", "a&b"));
  assert(!applink_search("stremio:///search?search=", q, sizeof q) &&
         !applink_search("stremio:///search", q, sizeof q));
  assert(!applink_search("stremio:///searching?search=a", q, sizeof q));

  assert(cat("stremio:///discover/https%3A%2F%2Fa.test%2Fmanifest.json/movie/top?genre=Science+Fiction&skip=100",
             "https://a.test/manifest.json", "movie", "top", "genre=Science%20Fiction"));
  assert(!strcmp(c.genre, "Science Fiction"));
  assert(cat("stremio:///discover/https%3A%2F%2Fa.test%2Fmanifest.json/series/a%2Fb", "https://a.test/manifest.json",
             "series", "a/b", "") &&
         !c.genre[0]);
  assert(cat("stremio:///discover/x/movie/top?skip=20&genre=a&sort=b", "x", "movie", "top", "genre=a&sort=b"));
  assert(!applink_catalogue("stremio:///discover/x/movie", &c) && !applink_catalogue("stremio:///discover/", &c));
  assert(!applink_catalogue("stremio:///discover/https://a.test/manifest.json/movie/top", &c)); /* (not encoded) */
  snprintf(u, sizeof u, "stremio:///discover/x/movie/top?genre=%0300d", 1);
  assert(!applink_catalogue(u, &c));
  puts("addon links passed");
  return 0;
}
