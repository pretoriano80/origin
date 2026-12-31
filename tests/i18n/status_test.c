/* The For You status line is made of whole sentences with their own plural forms (recs_status in src/core/recs.c). This
   reads the real dictionaries (assets/i18n) and checks what a few languages make of them. Run it from tests/i18n/run.sh
   with the assets folder as its argument. */
#include "core/i18n.h"
#include <stdio.h>
#include <string.h>

const char *store_get(const char *k, const char *d) {
  (void)k;
  return d;
}
void store_set(const char *k, const char *v) {
  (void)k;
  (void)v;
}
const char *plat_ui_locale(void) {
  return "";
}

static int fails;
static void is(const char *got, const char *want) {
  int ok = !strcmp(got, want);
  fails += !ok;
  printf("%s \"%s\"%s%s\n", ok ? "ok  " : "FAIL", got, ok ? "" : " wanted ", ok ? "" : want);
}
static const char *status(int picks, long mins) { /* as recs_status builds it */
  static char out[300];
  char first[200];
  snprintf(first, sizeof first, "%s", picks == 1 ? T("On. 1 pick on Home") : Tn("On. {n} picks on Home", picks));
  const char *when = mins < 60 ? Tn("{n} min ago", mins) : Tn("{n} h ago", mins / 60);
  snprintf(out, sizeof out, "%s", T2("{picks}, {when}", "picks", first, "when", when));
  return out;
}

int main(int argc, char **argv) {
  const char *assets = argc > 1 ? argv[1] : "assets";
  i18n_init(assets, "en");
  is(status(12, 5), "On. 12 picks on Home, 5 min ago");
  is(Tn("Watched", 1), "Watched");
  is(status(1, 90), "On. 1 pick on Home, 1 h ago");
  i18n_init(assets, "es");
  is(status(12, 5), "Sí. 12 recomendaciones en Inicio, hace 5 min");
  is(status(1, 120), "Sí. 1 recomendación en Inicio, hace 2 h");
  is(Tn("Watched", 1), "Visto"); /* one title, where the filter of My List says it of many */
  is(T("Watched"), "Vistos");
  i18n_init(assets, "ru");
  is(status(21, 7), "Вкл. 21 рекомендация на Главной, 7 мин назад");
  is(Tn("{n} likes", 21), "21 лайк");
  is(Tn("{n} replies", 2), "2 ответа");
  is(Tn("{n} ratings", 12), "12 оценок");
  is(status(3, 7), "Вкл. 3 рекомендации на Главной, 7 мин назад");
  is(status(5, 600), "Вкл. 5 рекомендаций на Главной, 10 ч назад");
  i18n_init(assets, "pl");
  is(status(22, 3), "Wł. 22 propozycje na Starcie, 3 min temu");
  is(status(12, 3), "Wł. 12 propozycji na Starcie, 3 min temu");
  i18n_init(assets, "ar");
  is(status(2, 2), "تشغيل. اقتراحان في الرئيسية، قبل دقيقتين");
  is(Tn("{n} likes", 2), "إعجابان");
  is(status(5, 180), "تشغيل. 5 اقتراحات في الرئيسية، قبل 3 ساعات");
  is(status(40, 30), "تشغيل. 40 اقتراحًا في الرئيسية، قبل 30 دقيقة");
  /* a season and an episode, with the language's own letters */
  static const struct {
    const char *lang, *spaced, *alone, *colon;
  } eps[] = { { "en", "S3 E16", "E17", "S0:E2" }, { "es", "T3 E16", "E17", "T0:E2" },
              { "de", "S3 F16", "F17", "S0:F2" }, { "tr", "S3 B16", "B17", "S0:B2" },
              { "ru", "С3 Э16", "Э17", "С0:Э2" }, { "ar", "م3 ح16", "ح17", "م0:ح2" } };
  for (size_t i = 0; i < sizeof eps / sizeof *eps; i++) {
    i18n_init(assets, eps[i].lang);
    is(Tep(3, 16, " "), eps[i].spaced);
    is(Tep(-1, 17, ""), eps[i].alone);
    is(Tep(0, 2, ":"), eps[i].colon);
  }
  printf(fails ? "%d FAILED\n" : "status: all passed\n", fails);
  return fails != 0;
}
