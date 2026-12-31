/* findtext_test.c : the words typed to find a setting (core/findtext.c) */
#include "core/findtext.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(x)                             \
  do {                                       \
    checks++;                                \
    if (!(x)) {                              \
      printf("FAIL %d: %s\n", __LINE__, #x); \
      fails++;                               \
    }                                        \
  } while (0)

static int folds(const char *s, const char *want) {
  char o[200];
  find_fold(s, o, sizeof o);
  if (!strcmp(o, want))
    return 1;
  printf("  \"%s\" gave \"%s\"\n", s, o);
  return 0;
}
static int score(const char *q, const char *name, const char *more) {
  char a[200], b[200], c[400];
  find_fold(q, a, sizeof a);
  find_fold(name, b, sizeof b);
  find_fold(more, c, sizeof c);
  return find_score(a, b, c);
}
int main(void) {
  CHECK(folds("Subtitle size", " subtitle size "));
  CHECK(folds("  Wi-Fi  (5 GHz)...", " wi fi 5 ghz "));
  CHECK(folds("", "") && folds(" - ", ""));
  CHECK(folds("Reproducción ÁÉÍÓÚÑ", " reproduccion aeioun "));
  CHECK(folds("Größe Straße œuvre Łódź çağ İIıi", " grosse strasse oeuvre lodz cag iiii "));
  CHECK(folds("ДЁРНУТЬ ещё", " дернуть еще "));
  CHECK(folds("ΑΒ", " αβ "));
  CHECK(folds("\xd8\xa3\xd9\x8e\xd8\xad", " \xd8\xa7\xd8\xad ")); /* an alef with hamza and a vowel mark */
  CHECK(folds("e\xcc\x81t\xc3\xa9", " ete ")); /* the accent on its own */
  CHECK(folds("\xe2\x80\x9chdr\xe2\x80\x9d \xc2\xb7 4K", " hdr 4k "));
  CHECK(folds("\xe5\xad\x97\xe5\xb9\x95", " \xe5\xad\x97\xe5\xb9\x95 "));
  /* whatever the room, whole letters and the end */
  for (size_t cap = 1; cap < 24; cap++) {
    char o[32];
    memset(o, 'x', sizeof o);
    find_fold("ещё ß字 a", o, cap);
    CHECK(strlen(o) < cap && o[cap] == 'x');
    size_t n = strlen(o);
    CHECK(!n || o[n - 1] == ' ' || n == 1);
  }

  CHECK(score("subtitle", "Subtitle size", "") > score("subtitle", "Size", "the size of subtitles"));
  CHECK(score("size", "Size", "") > score("size", "Size of the text", "") &&
        score("size", "Size of the text", "") > score("size", "Text size", ""));
  CHECK(score("title", "Subtitles", "") > 0 && score("title", "Title page", "") > score("title", "Subtitles", ""));
  CHECK(!score("zzz", "Subtitles", "all about them") && !score("", "Subtitles", "") && !score("  ", "Subtitles", ""));
  /* every word counts, wherever each one is */
  CHECK(score("text size", "Size", "of the text") > 0 && !score("text colour", "Size", "of the text"));
  CHECK(score("size text", "Text size", "") > 0);
  /* a short word only from the start of another */
  CHECK(score("tv", "TV", "") > 0 && !score("ut", "Subtitles", "") && score("su", "Subtitles", "") > 0);
  CHECK(score("subtitulos", "Tama\xc3\xb1o de subt\xc3\xadtulos", "") > 0 && score("tamano", "Tama\xc3\xb1o", "") > 0);
  CHECK(score("les", "Subtitles", "") > 0); /* (the end of the last word) */
  CHECK(!score("hdr", "", "") && !find_score("hdr", " hdr ", "")); /* (a query that was not made ready) */
  /* what is typed to find a channel or a language */
  CHECK(find_in("12. Telecinco Espa\xc3\xb1"
                "a",
                "espana") &&
        find_in("ESPANA", "Espa\xc3\xb1"
                          "a"));
  CHECK(find_in("\xd0\x9f\xd0\x95\xd0\xa0\xd0\x92\xd0\xab\xd0\x99", "\xd0\xbf\xd0\xb5\xd1\x80\xd0\xb2"));
  CHECK(find_in("Portugu\xc3\xaas (Brasil)", "gues ") && find_in("pt-BR", "pt-b") && !find_in("La 1", "la 2"));
  CHECK(find_in("Canal+", "+") && !find_in("Canal", "+") && find_in("La 1", ""));
  CHECK(find_in("M+ Acci\xc3\xb3n", "m+ accion") && !find_in("Comedy Central", "m+") && find_in("12. #0 HD", "#0"));
  CHECK(!find_in("Canal 10", "#0") && find_in("A&E", "a&e") && find_in("A&E", "e") && find_in("Canal+", "canal"));
  /* Romanian, Vietnamese, Greek, Ukrainian, and the digits of Arabic and Persian keyboards */
  CHECK(find_in("Știrile ProTV", "stirile") && find_in("ȘTIRI", "știri") && find_in("Việt Nam Phở", "viet nam pho"));
  CHECK(find_in("Ελλάδα", "ελλαδα") && find_in("ΕΛΛΆΔΑ", "ελλάδα") && find_in("ΟΔΟΣ", "οδός"));
  CHECK(find_in("Ґанок", "ґанок") && find_in("12", "١٢") && find_in("قناة ۱۲", "12") && !find_in("13", "١٢"));
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
