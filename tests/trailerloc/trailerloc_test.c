/* tests/trailerloc: the language trailers are wanted in and the choice of TMDB's video (src/core/trailerloc.c), no app
 */
#include "core/trailerloc.h"
#include <stdio.h>
#include <string.h>

static int fails;

static void lang(const char *pref, int audioOn, const char *audio, const char *ui, int want, const char *two,
                 const char *region) {
  char t[3], r[3];
  int got = trailerloc_code(pref, audioOn, audio, ui, t, r);
  int pass = got == want && (!want || (!strcmp(t, two) && !strcmp(r, region)));
  fails += !pass;
  printf("%s pref=%s audio=%s/%d ui=%s -> %d %s %s\n", pass ? "ok  " : "FAIL", pref ? pref : "(null)",
         audio ? audio : "(null)", audioOn, ui ? ui : "(null)", got, got ? t : "", got ? r : "");
}
static void pick(const char *json, const char *two, const char *region, const char *wantKey) {
  cJSON *j = cJSON_Parse(json);
  TrailerLoc l[TRAILERLOC_MAX];
  int got = trailerloc_pick(j, two, region, l, TRAILERLOC_MAX);
  const char *key = l[0].key;
  int pass = wantKey ? got && !strcmp(key, wantKey) : !got;
  fails += !pass;
  printf("%s %s %s -> %s\n", pass ? "ok  " : "FAIL", two, region, got ? key : "none");
  cJSON_Delete(j);
}

static void own(const char *json, const char *two, const char *region, const char *wantKey) {
  cJSON *j = cJSON_Parse(json);
  TrailerLoc l[TRAILERLOC_MAX];
  int got = trailerloc_own(j, two, region, l, TRAILERLOC_MAX);
  const char *key = l[0].key;
  int pass = wantKey ? got && !strcmp(key, wantKey) : !got;
  fails += !pass;
  printf("%s addon's, %s %s -> %s\n", pass ? "ok  " : "FAIL", two, region, got ? key : "none");
  cJSON_Delete(j);
}

static void path(const char *kind, int id, const char *lang, const char *region, const char *want) {
  char out[160];
  trailerloc_videos_path(kind, id, lang, region, out, sizeof out);
  int pass = !strcmp(out, want);
  fails += !pass;
  printf("%s %s -> %s\n", pass ? "ok  " : "FAIL", kind, out);
}

int main(void) {
  lang("auto", 1, "spa", "en", 1, "es", "");
  lang("", 1, "spa", "en", 1, "es", ""); /* (unset = auto) */
  lang(NULL, 1, "fre", "en", 1, "fr", "");
  lang("auto", 1, "eng", "es", 0, "", ""); /* English audio: as ever */
  lang("auto", 0, "spa", "es", 1, "es", ""); /* Auto audio track off: the app's language */
  lang("auto", 0, "", "pt-BR", 1, "pt", "BR");
  lang("auto", 0, "", "en", 0, "", "");
  lang("auto", 1, "pob", "en", 1, "pt", "BR");
  lang("auto", 1, "por", "en", 1, "pt", "PT");
  lang("auto", 0, "", "pt", 1, "pt", "PT"); /* the app in Portuguese (Portugal): the same as "por" */
  lang("spa", 1, "eng", "en", 1, "es", ""); /* a language chosen: the audio is not asked */
  lang("eng", 1, "spa", "es", 0, "", "");
  lang("off", 1, "spa", "es", 0, "", "");
  lang("chi", 1, "eng", "en", 1, "zh", "");
  lang("auto", 1, "xyz", "en", 0, "", ""); /* a language TMDB has no code for here: nothing looked up */
  lang("ES", 1, "eng", "en", 1, "es", "");
  lang("pt-BR", 1, "eng", "en", 1, "pt", "BR");
  lang("e5", 1, "eng", "en", 0, "", "");
  lang("auto", 1, "ukr", "en", 1, "uk", ""); /* any language of the catalog the Audio row offers, not a short list */
  lang("auto", 1, "ind", "en", 1, "id", "");
  lang("heb", 1, "eng", "en", 1, "he", "");
  lang("es-ES", 1, "eng", "en", 1, "es", "ES"); /* Spanish (Spain): its release breaks the tie */
  lang("pt-PT", 1, "eng", "en", 1, "pt", "PT");
  lang("auto", 1, "spa", "es-ES", 1, "es", "");
  lang("auto", 0, "", "es-ES", 1, "es", "ES");
  lang("en-US", 1, "spa", "es", 0, "", ""); /* English by region is still English */
  lang("zxx", 1, "eng", "en", 0, "", ""); /* a catalog entry with no two-letter code */

  const char *r =
      "[{\"iso_639_1\":\"es\",\"iso_3166_1\":\"MX\",\"site\":\"YouTube\",\"key\":\"aaaaaaaaaa1\",\"type\":\"Teaser\"},"
      "{\"iso_639_1\":\"en\",\"iso_3166_1\":\"US\",\"site\":\"YouTube\",\"key\":\"eeeeeeeeee1\",\"type\":\"Trailer\","
      "\"official\":true},"
      "{\"iso_639_1\":\"es\",\"iso_3166_1\":\"MX\",\"site\":\"YouTube\",\"key\":\"bbbbbbbbbb1\",\"type\":\"Trailer\","
      "\"official\":true},"
      "{\"iso_639_1\":\"es\",\"iso_3166_1\":\"ES\",\"site\":\"YouTube\",\"key\":\"cccccccccc1\",\"type\":\"Trailer\","
      "\"official\":true},"
      "{\"iso_639_1\":\"es\",\"iso_3166_1\":\"ES\",\"site\":\"YouTube\",\"key\":\"dddddddddd1\",\"type\":\"Featurette\","
      "\"official\":true},"
      "{\"iso_639_1\":\"es\",\"iso_3166_1\":\"ES\",\"site\":\"Vimeo\",\"key\":\"ffffffffff1\",\"type\":\"Trailer\"}]";
  pick(r, "es", "", "bbbbbbbbbb1"); /* official trailer, the first of them */
  pick(r, "es", "ES", "cccccccccc1"); /* the region breaks the tie */
  pick(r, "fr", "", NULL); /* none in French: no English stand-in here (the caller falls back to IMDb) */
  pick("[{\"iso_639_1\":\"es\",\"site\":\"YouTube\",\"key\":\"aaaaaaaaaa1\",\"type\":\"Teaser\"}]", "es", "",
       "aaaaaaaaaa1"); /* a teaser when it is all there is */
  pick("[{\"iso_639_1\":\"es\",\"site\":\"YouTube\",\"key\":\"a b\",\"type\":\"Trailer\"}]", "es", "",
       NULL); /* a bad key */
  pick("[]", "es", "", NULL);
  pick("{}", "es", "", NULL);
  /* Portugal's official trailer and Brazil's own: each viewer gets their country's */
  r = "[{\"iso_639_1\":\"pt\",\"iso_3166_1\":\"PT\",\"site\":\"YouTube\",\"key\":\"pppppppppp1\",\"type\":\"Trailer\","
      "\"official\":true},"
      "{\"iso_639_1\":\"pt\",\"iso_3166_1\":\"BR\",\"site\":\"YouTube\",\"key\":\"bbbbbbbbbb1\",\"type\":\"Trailer\"},"
      "{\"iso_639_1\":\"pt\",\"iso_3166_1\":\"BR\",\"site\":\"YouTube\",\"key\":\"tttttttttt1\",\"type\":\"Teaser\","
      "\"official\":true}]";
  pick(r, "pt", "BR", "bbbbbbbbbb1");
  pick(r, "pt", "PT", "pppppppppp1");
  pick(r, "pt", "", "pppppppppp1");
  path("movie", 603, "es", "", "/movie/603/videos?language=es&include_video_language=es");
  path("movie", 603, "pt", "BR", "/movie/603/videos?language=pt&include_video_language=pt-BR,pt");
  path("tv", 1399, "pt", "PT", "/tv/1399/videos?language=pt&include_video_language=pt-PT,pt");
  /* the trailers a title's own metadata lists, marked with their language (AIOMetadata) or not */
  r = "{\"trailers\":[{\"source\":\"eeeeeeeeee1\",\"type\":\"Trailer\",\"ytId\":\"eeeeeeeeee1\",\"lang\":\"en\"},"
      "{\"source\":\"bbbbbbbbbb1\",\"type\":\"Trailer\",\"name\":\"Dublado\",\"lang\":\"pt\"}],"
      "\"trailerStreams\":[{\"title\":\"PT\",\"ytId\":\"pppppppppp1\",\"lang\":\"pt-PT\"}]}";
  own(r, "pt", "BR", "bbbbbbbbbb1");
  own(r, "pt", "PT", "pppppppppp1");
  own(r, "es", "", NULL);
  own("{\"trailers\":[{\"source\":\"eeeeeeeeee1\",\"type\":\"Trailer\"}]}", "pt", "BR", NULL); /* not said: not taken */
  own("{\"trailers\":[{\"source\":\"eeeeeeeeee1\",\"lang\":\"p\"},{\"source\":\"a b\",\"lang\":\"pt\"}]}", "pt", "BR", NULL);
  own("{\"trailers\":[{\"source\":\"ccccccccccc\",\"lang\":\"pt\",\"type\":\"Clip\"},"
      "{\"source\":\"ttttttttttt\",\"lang\":\"pt\",\"type\":\"Teaser\"}]}",
      "pt", "", "ttttttttttt"); /* a clip is not a trailer */
  own("{}", "pt", "BR", NULL);
  pick("[{\"iso_639_1\":\"en\",\"site\":\"YouTube\",\"key\":\"eeeeeeeeee1\",\"type\":\"Trailer\"}]", "es", "",
       NULL);
  printf(fails ? "FAILED: %d\n" : "all passed\n", fails);
  return fails != 0;
}
