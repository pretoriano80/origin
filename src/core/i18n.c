#include "core/file_read.h"
#include <pthread.h>
#include "core/i18n.h"
#include "core/store.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>

static char lang[8] = "en";
static int rtl;
/* The dictionary: the strings in the order they were first read (T() and i18n_key_of look them up), and a hash index
   over them, so that a string read again replaces the value in place and the load is linear in the strings, not
   quadratic (a cJSON object is a list: deleting and appending each string walked it). T() runs for every label in every
   frame. */
typedef struct {
  char *key, *val;
} Ent;
static Ent *ents;
static unsigned entN, entCap;
static int *idx; /* entry number + 1, 0 = empty */
static unsigned idxCap;
static unsigned hash_str(const char *s) {
  unsigned h = 2166136261u;
  while (*s)
    h = (h ^ (unsigned char)*s++) * 16777619u;
  return h;
}
static void dict_free(void) {
  for (unsigned i = 0; i < entN; i++) {
    free(ents[i].key);
    free(ents[i].val);
  }
  free(ents);
  free(idx);
  ents = NULL;
  idx = NULL;
  entN = entCap = idxCap = 0;
}
static int dict_reindex(unsigned want) {
  unsigned cap = 64;
  while (cap < want * 2)
    cap <<= 1;
  int *ni = calloc(cap, sizeof *ni);
  if (!ni)
    return 0;
  for (unsigned e = 0; e < entN; e++) {
    unsigned i = hash_str(ents[e].key) & (cap - 1);
    while (ni[i])
      i = (i + 1) & (cap - 1);
    ni[i] = (int)e + 1;
  }
  free(idx);
  idx = ni;
  idxCap = cap;
  return 1;
}
static const Ent *dict_find(const char *key) {
  if (!idx)
    return NULL;
  unsigned i = hash_str(key) & (idxCap - 1);
  while (idx[i]) {
    if (!strcmp(ents[idx[i] - 1].key, key))
      return &ents[idx[i] - 1];
    i = (i + 1) & (idxCap - 1);
  }
  return NULL;
}
/* a string read again takes the value of the one read last */
static void dict_put(const char *key, const char *val) {
  Ent *e = (Ent *)dict_find(key);
  if (e) {
    char *v = strdup(val);
    if (v) {
      free(e->val);
      e->val = v;
    }
    return;
  }
  if (entN == entCap) {
    unsigned nc = entCap ? entCap * 2 : 256;
    Ent *g = realloc(ents, nc * sizeof *ents);
    if (!g)
      return;
    ents = g;
    entCap = nc;
  }
  if ((entN + 1) * 2 > idxCap && !dict_reindex(entN + 1))
    return;
  char *k = strdup(key), *v = strdup(val);
  if (!k || !v) {
    free(k);
    free(v);
    return;
  }
  ents[entN].key = k;
  ents[entN].val = v;
  entN++;
  unsigned i = hash_str(k) & (idxCap - 1);
  while (idx[i])
    i = (i + 1) & (idxCap - 1);
  idx[i] = (int)entN;
}
static const struct {
  const char *code, *name;
} languages[] = { { "en", "English" }, { "ar", "العربية" },  { "fr", "Français" },  { "es", "Español" },
                  { "de", "Deutsch" }, { "it", "Italiano" }, { "pt", "Português" }, { "pt-BR", "Português (Brasil)" },
                  { "ru", "Русский" }, { "tr", "Türkçe" },   { "pl", "Polski" },    { "nl", "Nederlands" } };

static const char *lang_name(const char *code) {
  for (int i = 0; i < i18n_lang_count(); i++)
    if (!strcmp(languages[i].code, code))
      return languages[i].name;
  return NULL;
}
static int brazilian_locale(const char *loc) {
  return !strncasecmp(loc, "pt", 2) && (loc[2] == '-' || loc[2] == '_') && !strncasecmp(loc + 3, "BR", 2) &&
         (!loc[5] || loc[5] == '.' || loc[5] == '@');
}
/* Use the platform locale, its last saved value, or the environment. Keep the region for supported variants. */
static char tvLang[8];
const char *i18n_tv_lang(void) {
  if (tvLang[0])
    return tvLang;
  const char *loc = plat_ui_locale();
  if (loc && *loc)
    store_set("tvUiLocale", loc);
  else
    loc = store_get("tvUiLocale", NULL);
  if (!loc || !*loc)
    loc = getenv("LANG");
  if (!loc || strlen(loc) < 2)
    loc = "en";
  if (brazilian_locale(loc)) {
    snprintf(tvLang, sizeof tvLang, "%s", "pt-BR");
    return tvLang;
  }
  tvLang[0] = (char)(loc[0] | 32);
  tvLang[1] = (char)(loc[1] | 32);
  tvLang[2] = 0;
  return tvLang;
}
static void first_run_again(const char *ui);
static int autoLang; /* the UI language follows the TV (the last init_ was "auto", or a language that is not offered) */
static int lang_name_ok(const char *code);
int i18n_refresh_tv_lang(void) { /* 1 when the TV's language is not the one used so far */
  char old[sizeof tvLang];
  snprintf(old, sizeof old, "%s", tvLang);
  tvLang[0] = 0;
  const char *now = i18n_tv_lang(); /* (also persists it when the UI uses a manual preference) */
  if (!strcmp(old, now))
    return 0;
  /* the language the UI will have once it is reloaded for the new answer (Auto follows the TV; a manual choice stays),
     for the defaults below: `lang` is still the old one here */
  first_run_again(autoLang ? (lang_name_ok(now) ? now : "en") : lang);
  return 1;
}
static char wroteSubs[8], wroteAudio[8]; /* what this run stored as the first-run defaults */
/* the subtitle and audio languages for the TV's language (NULL: none known for it) */
static void default_languages(const char *ui, const char **sub, const char **audio) {
  static const char *M[][2] = { { "en", "eng" }, { "ar", "ara" }, { "fr", "fre" }, { "es", "spa" }, { "de", "ger" },
                                { "it", "ita" }, { "pt", "por" }, { "ru", "rus" }, { "tr", "tur" }, { "pl", "pol" },
                                { "nl", "dut" }, { "sv", "swe" }, { "he", "heb" }, { "hi", "hin" }, { "ja", "jpn" },
                                { "ko", "kor" }, { "zh", "chi" } };
  const char *tv = i18n_tv_lang(), *c = NULL;
  for (size_t i = 0; i < sizeof M / sizeof M[0]; i++)
    if (!strncmp(M[i][0], tv, 2))
      c = M[i][1];
  *sub = !strcmp(ui, "pt-BR") || !strcmp(tv, "pt-BR") ? "pob" : c;
  *audio = c;
}
/* first run: the subtitle and audio languages follow the TV's language too (only while never chosen: a choice
   made in Settings is never overridden) */
static void first_run_defaults(void) {
  static int done;
  if (done)
    return;
  done = 1;
  if (!store_get("subsPtBrMigrated", NULL)) {
    if (!strcmp(lang, "pt-BR") && !strcmp(store_get("subsLang", ""), "por"))
      store_set("subsLang", "pob");
    store_set("subsPtBrMigrated", "1");
  }
  if (store_get("subsLang", NULL) && store_get("defaultAudioTrack", NULL))
    return;
  const char *sub, *audio;
  default_languages(lang, &sub, &audio);
  if (sub && !store_get("subsLang", NULL)) {
    store_set("subsLang", sub);
    snprintf(wroteSubs, sizeof wroteSubs, "%s", sub);
  }
  if (audio && !store_get("defaultAudioTrack", NULL)) {
    store_set("defaultAudioTrack", audio);
    snprintf(wroteAudio, sizeof wroteAudio, "%s", audio);
  }
}
/* the TV's language arrived after the first start chose these: they are chosen again, but only where the stored value
   is still the one this run wrote (a choice made in Settings since is never overridden) */
static void first_run_again(const char *ui) {
  const char *sub, *audio;
  default_languages(ui, &sub, &audio);
  const char *cur = store_get("subsLang", NULL);
  if (sub && wroteSubs[0] && cur && !strcmp(cur, wroteSubs)) {
    store_set("subsLang", sub);
    snprintf(wroteSubs, sizeof wroteSubs, "%s", sub);
  }
  cur = store_get("defaultAudioTrack", NULL);
  if (audio && wroteAudio[0] && cur && !strcmp(cur, wroteAudio)) {
    store_set("defaultAudioTrack", audio);
    snprintf(wroteAudio, sizeof wroteAudio, "%s", audio);
  }
}
static unsigned langGen = 1;
unsigned i18n_gen(void) {
  return langGen;
}
void i18n_bump_gen(void) {
  langGen++;
}
/* 1 when the file is a whole language merged when the package was made ("__packed": true, tools/i18n-check.py
   --stage-assets) */
static int merge_strings(const char *path) {
  char *text = file_read_all(path, 2 * 1024 * 1024, NULL);
  if (!text)
    return 0;
  cJSON *part = cJSON_Parse(text);
  free(text);
  if (!cJSON_IsObject(part)) {
    fprintf(stderr, "[i18n] bad %s\n", path);
    cJSON_Delete(part);
    return 0;
  }
  const cJSON *it;
  cJSON_ArrayForEach(it, part)
    if (cJSON_IsString(it) && it->string && it->valuestring)
      dict_put(it->string, it->valuestring);
  int packed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(part, "__packed"));
  cJSON_Delete(part);
  return packed;
}
static int name_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}
/* Load the base dictionary, then the feature dictionaries for the same locale. A string in two files takes the value of
   the one loaded last, so the files go in name order: readdir's own order differs per file system (APFS, ext4, the
   Android and webOS ones), and the same build showed a different word per device. */
static void load_strings(const char *dir, const char *code) {
  char path[1400];
  snprintf(path, sizeof path, "%s/%s.json", dir, code);
  if (merge_strings(path))
    return; /* a packed language holds all of its files already: ones an older copy left beside it (a portable zip
               unpacked over the last one) are not read, so their old strings cannot override the new ones */
  DIR *d = opendir(dir);
  struct dirent *e;
  size_t ll = strlen(code);
  char **names = NULL;
  size_t nn = 0, cap = 0;
  while (d && (e = readdir(d))) {
    size_t n = strlen(e->d_name);
    if (n <= ll + 6 || strncmp(e->d_name, code, ll) || e->d_name[ll] != '.' || strcmp(e->d_name + n - 5, ".json"))
      continue;
    if (nn == cap) {
      char **g = realloc(names, (cap ? cap * 2 : 64) * sizeof *names);
      if (!g)
        break;
      names = g;
      cap = cap ? cap * 2 : 64;
    }
    if (!(names[nn] = strdup(e->d_name)))
      break;
    nn++;
  }
  if (d)
    closedir(d);
  if (nn)
    qsort(names, nn, sizeof *names, name_cmp);
  for (size_t i = 0; i < nn; i++) {
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    merge_strings(path);
    free(names[i]);
  }
  free(names);
}
static int lang_name_ok(const char *code) {
  return lang_name(code) != NULL;
}
static int init_(const char *assetDir, const char *want) {
  langGen++;
  autoLang = !(want && (brazilian_locale(want) || lang_name(want)));
  /* "auto" uses the platform language when supported, otherwise English. */
  if (want && brazilian_locale(want))
    snprintf(lang, sizeof lang, "%s", "pt-BR");
  else if (want && lang_name(want))
    snprintf(lang, sizeof lang, "%s", want);
  else {
    const char *tv = i18n_tv_lang();
    snprintf(lang, sizeof lang, "%s", lang_name(tv) ? tv : "en");
  }
  first_run_defaults();
  dict_free();
  if (strcmp(lang, "en")) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/i18n", assetDir);
    dict_reindex(1024);
    if (!strcmp(lang, "pt-BR"))
      load_strings(dir, "pt");
    load_strings(dir, lang);
  }
  rtl = !strcmp(lang, "ar");
  return 1;
}
/* the recommendations worker translates row titles off the main thread: it holds this while it does, and a language
 * change waits the few ms */
static pthread_mutex_t swapMu = PTHREAD_MUTEX_INITIALIZER;
void i18n_lock(void) {
  pthread_mutex_lock(&swapMu);
}
void i18n_unlock(void) {
  pthread_mutex_unlock(&swapMu);
}
int i18n_init(const char *assetDir, const char *want) {
  i18n_lock();
  int r = init_(assetDir, want);
  i18n_unlock();
  return r;
}
const char *i18n_lang(void) {
  return lang;
}
int i18n_rtl(void) {
  return rtl;
}
const char *T(const char *en) {
  if (!en)
    return en;
  const Ent *e = dict_find(en);
  return e && e->val[0] ? e->val : en;
}
const char *i18n_key_of(const char *tr) {
  if (!tr)
    return NULL;
  for (unsigned i = 0; i < entN; i++)
    if (!strcmp(ents[i].val, tr))
      return ents[i].key;
  return NULL;
}
int i18n_plural(const char *l, long count) {
  unsigned long n = count < 0 ? 0UL - (unsigned long)count : (unsigned long)count;
  unsigned long m10 = n % 10, m100 = n % 100;
  if (!strcmp(l, "ru"))
    return m10 == 1 && m100 != 11 ? PLURAL_ONE : m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14) ? PLURAL_FEW : PLURAL_MANY;
  if (!strcmp(l, "pl"))
    return n == 1 ? PLURAL_ONE : m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14) ? PLURAL_FEW : PLURAL_MANY;
  if (!strcmp(l, "ar"))
    return n == 0 ? PLURAL_ZERO : n == 1 ? PLURAL_ONE : n == 2 ? PLURAL_TWO : m100 >= 3 && m100 <= 10 ? PLURAL_FEW
           : m100 >= 11                                                                                  ? PLURAL_MANY
                                                                                                         : PLURAL_OTHER;
  if (!strncmp(l, "fr", 2) || !strncmp(l, "pt", 2))
    return n <= 1 ? PLURAL_ONE : PLURAL_OTHER;
  return n == 1 ? PLURAL_ONE : PLURAL_OTHER;
}
static char bufs[8][1024];
static int bi;
static void subst(char *out, size_t cap, const char *s, const char *k1, const char *v1, const char *k2,
                  const char *v2) {
  size_t o = 0;
  while (*s && o + 1 < cap) {
    if (*s == '{') {
      const char *e = strchr(s, '}');
      if (e) {
        size_t kl = e - s - 1;
        const char *v = NULL;
        if (k1 && strlen(k1) == kl && !strncmp(s + 1, k1, kl))
          v = v1;
        else if (k2 && strlen(k2) == kl && !strncmp(s + 1, k2, kl))
          v = v2;
        if (v) {
          size_t vl = strlen(v);
          if (vl > cap - 1 - o)
            vl = cap - 1 - o;
          memcpy(out + o, v, vl);
          o += vl;
          s = e + 1;
          continue;
        }
      }
    }
    out[o++] = *s++;
  }
  out[o] = 0;
}
const char *T1(const char *en, const char *k1, const char *v1) {
  char *b = bufs[bi++ & 7];
  subst(b, 1024, T(en), k1, v1 ? v1 : "", NULL, NULL);
  return b;
}
const char *Tn(const char *en, long n) {
  static const char *const cat[] = { "", "#zero", "#one", "#two", "#few", "#many" };
  char num[24], key[512];
  snprintf(num, sizeof num, "%ld", n);
  int c = i18n_plural(lang, n);
  if (c != PLURAL_OTHER && en && snprintf(key, sizeof key, "%s%s", en, cat[c]) < (int)sizeof key) {
    const Ent *e = dict_find(key);
    if (e && e->val[0]) /* a blank variant counts as missing: the plain string is used */
      return T1(key, "n", num);
  }
  return T1(en, "n", num);
}
const char *T2(const char *en, const char *k1, const char *v1, const char *k2, const char *v2) {
  char *b = bufs[bi++ & 7];
  subst(b, 1024, T(en), k1, v1 ? v1 : "", k2, v2 ? v2 : "");
  return b;
}
const char *Tep(int season, int episode, const char *sep) {
  static const char *const DOT = " \xc2\xb7 "; /* (between the two in the dictionaries' entry) */
  char s[16], e[16], *b = bufs[bi++ & 7];
  snprintf(s, sizeof s, "%d", season);
  snprintf(e, sizeof e, "%d", episode);
  const char *t = T("S{s} \xc2\xb7 E{e}"), *mid = strstr(t, DOT);
  char ep[64];
  subst(ep, sizeof ep, mid ? mid + strlen(DOT) : "E{e}", "e", e, NULL, "");
  if (season < 0) {
    snprintf(b, 1024, "%s", ep);
    return b;
  }
  char se[64], head[64];
  snprintf(head, sizeof head, "%.*s", mid ? (int)(mid - t) : 4, mid ? t : "S{s}");
  subst(se, sizeof se, head, "s", s, NULL, "");
  snprintf(b, 1024, "%s%s%s", se, sep, ep);
  return b;
}
const char *i18n_lang_name(const char *code) {
  const char *name = lang_name(code);
  return name ? name : code;
}
int i18n_lang_count(void) {
  return (int)(sizeof languages / sizeof languages[0]);
}
const char *i18n_lang_code(int i) {
  return i >= 0 && i < i18n_lang_count() ? languages[i].code : "en";
}
const char *i18n_lang_said(const char *name) {
  static const char *const small[] = { "es", "fr", "it", "pt", "pt-BR" };
  static char out[3][64];
  static int at;
  const char *s = T(name);
  for (size_t i = 0; i < sizeof small / sizeof *small; i++)
    if (!strcmp(lang, small[i])) {
      char *o = out[at = (at + 1) % 3];
      snprintf(o, sizeof out[0], "%s", s);
      if (o[0] >= 'A' && o[0] <= 'Z')
        o[0] |= 32;
      return o;
    }
  return s;
}
