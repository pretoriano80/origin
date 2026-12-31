/* UI strings: the English text is the key, the dictionaries in assets/i18n translate it. {name}
   placeholders are filled by T1/T2. Arabic turns the layout right-to-left. */
#ifndef SB_I18N_H
#define SB_I18N_H
void i18n_lock(void);
void i18n_unlock(void); /* around T() calls made off the main thread */
int i18n_init(const char *assetDir, const char *lang); /* lang: "auto", "en", "ar", "fr"... */
const char *i18n_lang(void);
const char *i18n_tv_lang(void); /* the platform UI language, with the region for supported variants */
int i18n_refresh_tv_lang(void); /* main thread, after a late platform locale arrives: 1 when the TV's language changed */
int i18n_rtl(void);
unsigned i18n_gen(void); /* bumps with every language change: strings kept by screens are made again */
void i18n_bump_gen(void); /* the same without a new language (a new Text size: what screens measured is stale) */
const char *T(const char *en);
const char *
i18n_key_of(const char *translated); /* the English key of a translated string, or NULL (rare uses only: it searches) */
/* fills {k1} -> v1 (and {k2} -> v2); returns a rotating static buffer */
const char *T1(const char *en, const char *k1, const char *v1);
const char *T2(const char *en, const char *k1, const char *v1, const char *k2, const char *v2);
/* an episode's short name, "S3 E16", with the language's own letters ("T3 E16" in Spanish) and `sep` between the two;
   no season (below 0): "E16" alone. A rotating static buffer, as T1's */
const char *Tep(int season, int episode, const char *sep);
/* a counted string: Tn("{n} years ago", n) fills {n} and, for a language that spells a count differently (Russian,
   Polish, Arabic: 2 to 4, 21, "two"), picks the entry named "{n} years ago#few" (#zero, #one, #two, #few, #many) when
   the dictionary has it, else the plain one. A word without {n} works too: Tn("Watched", 1) is said of one title, where
   T("Watched") may be said of many ("Watched#one" in Spanish, French...). English needs nothing: its dictionary is the
   code. */
const char *Tn(const char *en, long n);
enum { PLURAL_OTHER, PLURAL_ZERO, PLURAL_ONE, PLURAL_TWO, PLURAL_FEW, PLURAL_MANY };
int i18n_plural(const char *lang, long n); /* the CLDR category of a whole number n in a language ("ru", "pl", "ar"...) */
/* a language's name (its English one) as it stands inside a sentence: "español", not "Español", where the app's
   language writes them so. Good until the third call after */
const char *i18n_lang_said(const char *name);
const char *i18n_lang_name(const char *code); /* the language's own name for the picker */
int i18n_lang_count(void);
const char *i18n_lang_code(int i);
#endif
