/* The title and story shown in the app's language (core/loctitle.h), on TMDB's answers: a translation without a title
   means the original one, another country's title is only the last resort. */
#include "core/loctitle.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define TR(lang, country, title, story)                                                                                \
  "{\"iso_639_1\":\"" lang "\",\"iso_3166_1\":\"" country "\",\"data\":{\"title\":\"" title "\",\"overview\":\"" story \
  "\"}}"
#define PANDA(more)                                                                                             \
  "{\"original_language\":\"en\",\"original_title\":\"Kung Fu Panda\"," more                                    \
  "\"translations\":{\"translations\":[" TR("pt", "PT", "O Panda do Kung Fu", "Para surpresa de todos") "," TR( \
      "pt", "BR", "",                                                                                           \
      "Po e um panda") "," TR("es", "MX", "Panda MX",                                                           \
                              "Cuando el Valle") "," TR("es", "ES", "",                                         \
                                                        "El protagonista") "," TR("fr", "CA", "Panda CA", "") "]}}"

static void check(const char *json, const char *kind, const char *lang, const char *name, const char *story, int exact,
                  const char *what) {
  cJSON *d = cJSON_Parse(json);
  LocTitle t = loc_title(d, kind, lang);
  if (!d || strcmp(t.name, name) || strcmp(t.overview, story) || t.exact != exact) {
    fails++;
    printf("FAIL %s: \"%s\" / \"%s\" exact %d\n", what, t.name, t.overview, t.exact);
  }
  cJSON_Delete(d);
}

int main(void) {
  check(PANDA(""), "movie", "pt-BR", "Kung Fu Panda", "Po e um panda", 1, "Brazil: the same title as the original");
  check(PANDA(""), "movie", "pt", "O Panda do Kung Fu", "Para surpresa de todos", 1, "Portugal has its own");
  check(PANDA(""), "movie", "es", "Kung Fu Panda", "El protagonista", 1, "Spain: not Mexico's");
  check(PANDA(""), "movie", "fr", "Panda CA", "", 0, "no French one but Canada's");
  check(PANDA(""), "movie", "de", "", "", 0, "no translation at all");
  check(PANDA("\"alternative_titles\":{\"titles\":[{\"iso_3166_1\":\"BR\",\"title\":\"O Panda\",\"type\":\"\"}]},"),
        "movie", "pt-BR", "O Panda", "Po e um panda", 1, "Brazil's own among the alternative titles");
  check("{\"original_language\":\"ja\",\"original_title\":\"X\",\"translations\":{\"translations\":[" TR(
            "pt", "PT", "A Viagem", "a") "," TR("pt", "BR", "", "b") "]}}",
        "movie", "pt-BR", "A Viagem", "b", 0, "an original in another script is not shown");
  check("{\"original_language\":\"en\",\"original_title\":\"X\",\"translations\":{\"translations\":[" TR(
            "pt", "PT", "A Viagem", "a") "," TR("pt", "BR", "", "") "]}}",
        "movie", "pt-BR", "A Viagem", "a", 0, "an empty translation says nothing");
  check("{\"original_language\":\"en\",\"original_name\":\"Lost\",\"translations\":{\"translations\":[{\"iso_639_1\":"
        "\"pt\",\"iso_3166_1\":\"PT\",\"data\":{\"name\":\"Perdidos\",\"overview\":\"a\"}},{\"iso_639_1\":\"pt\","
        "\"iso_3166_1\":\"BR\",\"data\":{\"name\":\"\",\"overview\":\"b\"}}]}}",
        "tv", "pt-BR", "Lost", "b", 1, "a series");
  check("{\"original_language\":\"pt\",\"original_title\":\"Cidade de Deus\",\"origin_country\":[\"BR\"]}", "movie",
        "pt-BR", "Cidade de Deus", "", 1, "a Brazilian film");
  /* a film in the viewer's own language: its own title, not Mexico's, and not none (the add-on's English one) */
#define SAINTS(tr)                                                                                                    \
  "{\"original_language\":\"es\",\"original_title\":\"Los santos inocentes\",\"translations\":{\"translations\":[" tr \
  "]}}"
  check(SAINTS(TR("es", "MX", "Los inocentes", "m") "," TR("es", "ES", "", "Una familia")), "movie", "es",
        "Los santos inocentes", "Una familia", 1, "a Spanish film in Spain, not Mexico's title");
  check(SAINTS(TR("en", "US", "The Holy Innocents", "A family")), "movie", "es", "Los santos inocentes", "", 1,
        "a Spanish film with no Spanish translation");
  check(SAINTS(TR("es", "ES", "Los santos", "Una familia")), "movie", "es", "Los santos", "Una familia", 1,
        "Spain's own title comes first");
  check(SAINTS(TR("fr", "FR", "Les saints innocents", "f")), "movie", "fr", "Les saints innocents", "f", 1,
        "the same film in French");
  check(SAINTS(TR("en", "US", "The Holy Innocents", "A family")), "movie", "it", "", "", 0,
        "and in Italian, which has none: the add-on's");
  if (!fails)
    printf("loctitle: ok\n");
  return fails != 0;
}
