#pragma once
/* The title and the story of a film or series in the app's language, out of TMDB's details (with its translations and,
   for Brazil, its alternative titles). TMDB keeps one translation per country and leaves the title of one empty when it
   is the same as the original: "Kung Fu Panda" has none for Brazil, and Portugal's "O Panda do Kung Fu" was taken for
   it (#751). No app state: tests/loctitle. */
#include "core/json.h"
#include <string.h>

typedef struct {
  const char *name, *overview; /* "": none */
  int exact; /* the title is that country's own */
  int original; /* ... and it is the original one */
} LocTitle;

/* the country whose words a language of the app stands for ("" for none: the first translation is taken) */
static inline const char *loc_country(const char *lang) {
  static const char *const OF[][2] = { { "es", "ES" }, { "fr", "FR" }, { "de", "DE" }, { "it", "IT" }, { "pt", "PT" },
                                       { "nl", "NL" }, { "pl", "PL" }, { "tr", "TR" }, { "ru", "RU" } };
  if (strlen(lang) == 5 && lang[2] == '-')
    return lang + 3;
  for (size_t i = 0; i < sizeof OF / sizeof *OF; i++)
    if (!strcmp(lang, OF[i][0]))
      return OF[i][1];
  return "";
}

static inline const char *loc_original(const cJSON *d, const char *kind) {
  return js_str(d, !strcmp(kind, "tv") ? "original_name" : "original_title", "");
}

/* Brazil's own title when the translation has none */
static inline const char *loc_brazil(const cJSON *d, const char *kind) {
  const cJSON *e;
  cJSON_ArrayForEach(e, js_arr(js_obj(d, "alternative_titles"), !strcmp(kind, "tv") ? "results" : "titles")) {
    const char *title = js_str(e, "title", "");
    if (*title && !strcmp(js_str(e, "iso_3166_1", ""), "BR") && !*js_str(e, "type", ""))
      return title;
  }
  if (!strcmp(js_str(d, "original_language", ""), "pt"))
    cJSON_ArrayForEach(e, js_arr(d, "origin_country"))
      if (cJSON_IsString(e) && !strcmp(e->valuestring, "BR"))
        return loc_original(d, kind);
  return "";
}

/* d: the details, kind: "movie" or "tv", lang: the app's ("es", "pt-BR") */
static inline LocTitle loc_title(const cJSON *d, const char *kind, const char *lang) {
  LocTitle r = { "", "", 0, 0 };
  const char *country = loc_country(lang);
  int storyExact = 0, sameTitle = 0;
  const cJSON *t;
  cJSON_ArrayForEach(t, js_arr(js_obj(d, "translations"), "translations")) {
    const cJSON *td = js_obj(t, "data");
    const char *code = js_str(t, "iso_639_1", "");
    if (!td || strlen(code) != 2 || strncmp(code, lang, 2))
      continue;
    int exact = !strcmp(js_str(t, "iso_3166_1", ""), country);
    const char *title = js_str(td, "title", ""), *story = js_str(td, "overview", "");
    if (!*title)
      title = js_str(td, "name", "");
    if (*title && (!*r.name || (exact && !r.exact))) {
      r.name = title;
      r.exact = exact;
    }
    if (*story && (!*r.overview || (exact && !storyExact))) {
      r.overview = story;
      storyExact = exact;
    }
    if (exact && !*title && *story)
      sameTitle = 1;
  }
  if (!r.exact && !strcmp(lang, "pt-BR")) {
    const char *title = loc_brazil(d, kind);
    if (*title) {
      r.name = title;
      r.exact = 1;
    }
  }
  /* No title of that country's own: the original stays when it is in the viewer's language (of a Spanish film Spain's
     place is empty, and another country's title is of no use), or when the country has its story (an empty title then
     means the same one). That only for an English film: of a title in another script the empty place says no more than
     that nobody filled it in. */
  const char *made = js_str(d, "original_language", "");
  if (!r.exact && *loc_original(d, kind) &&
      ((strlen(made) == 2 && !strncmp(made, lang, 2)) || (sameTitle && !strcmp(made, "en")))) {
    r.name = loc_original(d, kind);
    r.exact = r.original = 1;
  }
  return r;
}
