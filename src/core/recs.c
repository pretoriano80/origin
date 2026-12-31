/* "For You" (see recs.h): the watch history -> seeds -> TMDB lists -> recs_core ranking -> Home's rows.
   One worker thread does every file read, JSON parse, ranking and page build; the main thread only decides when,
   sends the requests the worker asks for and swaps in what it finished (see "threads" below). */
#include "core/recs.h"
#include "core/debuglog.h"
#include "core/recs_core.h"
#include "core/sbthread.h"
#include "core/app.h"
#include "core/form.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/store.h"
#include "core/tmdb.h"
#include "core/stremio.h"
#include "core/nuvio.h"
#include "core/prof.h"
#include "platform/plat.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define IMG_P "https://image.tmdb.org/t/p/w342"
#define IMG_B "https://image.tmdb.org/t/p/w1280"
#define RESULT_AGE (12 * 3600)
#define INFLIGHT \
  3 /* requests asked of TMDB at once (the id lookups after the page is up: at most 2 of them, and only while idle) */
#define BILL 8 /* billboard titles */
#define SHOWN_MIN 8 /* a row with fewer known cards than this never reaches the page */
#define SLICE_US                                                                                       \
  100 /* what one main-thread tick may spend on gathering the library's seeds or moving the old id map \
       */

/* ---- small JSON helpers ---- */
static const char *rjs(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
static double rjn(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
  return cJSON_IsNumber(v) ? v->valuedouble : 0;
}
static long today_days(void) {
  return (long)(time(NULL) / 86400);
}
static long long us_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
static long long cpu_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---- settings ---- */
static const struct {
  const char *cc, *name, *langs;
} REGIONS[] = {
  { "IN", "India", "hi,en" },         { "US", "the US", "en" },         { "GB", "the UK", "en" },
  { "IE", "Ireland", "en" },          { "CA", "Canada", "en,fr" },      { "AU", "Australia", "en" },
  { "DE", "Germany", "de,en" },       { "FR", "France", "fr,en" },      { "ES", "Spain", "es,en" },
  { "IT", "Italy", "it,en" },         { "BR", "Brazil", "pt,en" },      { "MX", "Mexico", "es,en" },
  { "JP", "Japan", "ja,en" },         { "KR", "South Korea", "ko,en" }, { "PK", "Pakistan", "ur,hi,en" },
  { "BD", "Bangladesh", "bn,hi,en" }, { "AE", "the UAE", "ar,hi,en" },  { "NL", "the Netherlands", "nl,en" },
  { "TR", "Turkey", "tr,en" },        { "PL", "Poland", "pl,en" }
};
#define NREG ((int)(sizeof REGIONS / sizeof REGIONS[0]))
/* the audio setting's 3-letter codes (LANG_OPTS in settings.c) as TMDB's 2-letter ones */
static const char *const AUDIO[][2] = { { "eng", "en" }, { "ara", "ar" }, { "fre", "fr" }, { "spa", "es" },
                                        { "ger", "de" }, { "ita", "it" }, { "por", "pt" }, { "rus", "ru" },
                                        { "tur", "tr" }, { "pol", "pl" }, { "dut", "nl" }, { "swe", "sv" },
                                        { "heb", "he" }, { "hin", "hi" }, { "jpn", "ja" }, { "kor", "ko" },
                                        { "chi", "zh" }, { "tam", "ta" }, { "tel", "te" }, { "mal", "ml" },
                                        { "kan", "kn" }, { "ben", "bn" }, { "mar", "mr" }, { "pan", "pa" } };
const char *recs_region_name(const char *cc) {
  for (int i = 0; i < NREG; i++)
    if (!strcmp(REGIONS[i].cc, cc))
      return REGIONS[i].name;
  return cc;
}
int recs_on(void) {
  return strcmp(store_get("recsOn", "true"), "false") != 0;
}
void recs_set_on(int on) {
  store_set("recsOn", on ? "true" : "false");
  recs_refresh();
}
int recs_paused(void) {
  return !strcmp(store_get("recsPaused", "false"), "true");
}
void recs_set_paused(int on) {
  store_set("recsPaused", on ? "true" : "false");
}
int recs_hide_cinema(void) {
  return !strcmp(store_get("recsHideCinema", "false"), "true");
}
int recs_no_anime(void) {
  return !strcmp(store_get("recsNoAnime", "false"), "true");
}
/* the Anime tab's switch: anime is left out of Shows and Movies. The two pages are rebuilt (Home's page is made again
   from the cached lists on the way: no request) */
void recs_set_no_anime(int on) {
  if (!on == !recs_no_anime())
    return;
  store_set("recsNoAnime", on ? "true" : "false");
  recs_refresh();
}
void recs_set_hide_cinema(int on) {
  store_set("recsHideCinema", on ? "true" : "false");
  recs_refresh();
}
const char *recs_region(void) {
  const char *r = store_get("recsRegion", "");
  if (r[0])
    return r;
  static char cc[4];
  if (cc[0])
    return cc;
#if SB_WINDOWED
  {
    const char *c = plat_country();
    if (c) {
      snprintf(cc, sizeof cc, "%s", c);
      return cc;
    }
  } /* the system's country first */
#endif
  const char *loc = plat_ui_locale();
  const char *d = loc ? strpbrk(loc, "-_") : NULL; /* "en-IN" */
  if (d && strlen(d + 1) >= 2) {
    cc[0] = (char)(d[1] & ~0x20);
    cc[1] = (char)(d[2] & ~0x20);
    cc[2] = 0;
  } else
    snprintf(cc, sizeof cc, "US");
  return cc;
}
/* the chosen languages, in order: recsLang1 (main), recsLang2 (second), then recsLang3 .. recsLang8. One key each, so
   an older build still reads the first two and ignores the rest */
void recs_lang_key(int slot, char *out, size_t cap) {
  snprintf(out, cap, "recsLang%d", slot + 1);
}
void recs_set_region(const char *cc) {
  store_set("recsRegion", cc ? cc : "");
  for (int i = 0; i < RECS_MAX_LANGS; i++) {
    char k[16];
    recs_lang_key(i, k, sizeof k);
    store_set(k, "");
  }
  recs_refresh();
}
/* after slot `slot` was set to v: no language twice (another slot holding v is emptied), and no gap from the third
   slot on (the later ones move up). The first two stay where they are: main and second keep their own rows. */
void recs_langs_tidy(int slot, const char *v) {
  char k[16];
  if (v && v[0])
    for (int i = 0; i < RECS_MAX_LANGS; i++) {
      if (i == slot)
        continue;
      recs_lang_key(i, k, sizeof k);
      if (!strcmp(store_get(k, ""), v))
        store_set(k, "");
    }
  char keep[RECS_MAX_LANGS][4];
  int n = 0;
  for (int i = 2; i < RECS_MAX_LANGS; i++) {
    recs_lang_key(i, k, sizeof k);
    const char *c = store_get(k, "");
    if (c[0])
      snprintf(keep[n++], 4, "%.3s", c);
  }
  for (int i = 2; i < RECS_MAX_LANGS; i++) {
    recs_lang_key(i, k, sizeof k);
    store_set(k, i - 2 < n ? keep[i - 2] : "");
  }
}
static const char *region_langs(const char *cc) {
  for (int i = 0; i < NREG; i++)
    if (!strcmp(REGIONS[i].cc, cc))
      return REGIONS[i].langs;
  return "en";
}
/* the old single "Languages" choice ("hi,en") becomes Main hi + Second en, once */
void recs_langs_migrate(void) {
  const char *o = store_get("recsLangs", "");
  if (!o[0])
    return;
  char a[4] = "", b[4] = "";
  int k = 0;
  const char *p = o;
  while (*p && k < 2) {
    while (*p == ',' || *p == ' ')
      p++;
    int n = 0;
    char t[4];
    while (*p && *p != ',' && *p != ' ') {
      if (n < 3)
        t[n++] = *p;
      p++;
    }
    t[n] = 0;
    if (n >= 2)
      snprintf(k++ ? b : a, 4, "%s", t);
  }
  if (!store_get("recsLang1", "")[0] && a[0]) {
    store_set("recsLang1", a);
    store_set("recsLang2", b);
  }
  store_remove("recsLangs");
}
/* "main,second,third..." as chosen; main "" = Automatic (the second, if any, is added to the automatic ones, and the
   rest are not used) */
static void chosen_langs(char *out, size_t cap) {
  out[0] = 0;
  if (!store_get("recsLang1", "")[0])
    return;
  size_t o = 0;
  for (int i = 0; i < RECS_MAX_LANGS; i++) {
    char k[16];
    recs_lang_key(i, k, sizeof k);
    const char *c = store_get(k, "");
    if (!c[0] || strlen(c) > 3)
      continue;
    char pad[6];
    snprintf(pad, sizeof pad, ",%s,", c);
    char seen[64];
    snprintf(seen, sizeof seen, ",%s,", out);
    if (strstr(seen, pad))
      continue; /* (twice: once) */
    int w = snprintf(out + o, cap - o, "%s%s", o ? "," : "", c);
    if (w < 0 || (size_t)w >= cap - o)
      break;
    o += (size_t)w;
  }
}
const char *recs_langs(void) {
  static char l[48];
  chosen_langs(l, sizeof l);
  return l[0] ? l : region_langs(recs_region());
}
void recs_set_langs(const char *mainCode, const char *secondCode) {
  store_set("recsLang1", mainCode ? mainCode : "");
  store_set("recsLang2", secondCode ? secondCode : "");
  recs_refresh();
}
/* the default audio language as 2 letters; "" when the setting is off, unset or not in the table */
static void audio_code(char out[4]) {
  out[0] = 0;
  if (!strcmp(store_get("enableDefaultAudioTrack", "true"), "false"))
    return;
  const char *a = store_get("defaultAudioTrack", "");
  if (strlen(a) == 2) {
    snprintf(out, 4, "%s", a);
    return;
  }
  for (size_t i = 0; i < sizeof AUDIO / sizeof AUDIO[0]; i++)
    if (!strcmp(AUDIO[i][0], a)) {
      snprintf(out, 4, "%s", AUDIO[i][1]);
      return;
    }
}
static unsigned fnv(const char *s) {
  unsigned h = 2166136261u;
  while (*s)
    h = (h ^ (unsigned char)*s++) * 16777619u;
  return h;
}
/* what a page depends on: when it changes the page is made again (and a saved page for another one is not used) */
static unsigned settings_sig(char *buf, size_t cap) {
  char au[4];
  audio_code(au);
  char ch[48];
  chosen_langs(ch, sizeof ch);
  snprintf(buf, cap, "%s|%s,%s|%s|%s|%d|%d|%s", recs_region(), store_get("recsLang1", ""), store_get("recsLang2", ""),
           au, store_get("enableDefaultAudioTrack", "true"), recs_hide_cinema(), recs_on(), i18n_lang());
  if (strchr(ch, ',') && strchr(strchr(ch, ',') + 1, ',')) {
    size_t l = strlen(buf);
    snprintf(buf + l, cap - l, "|L%s", ch);
  } /* a third language or more: part of the page (with one or two, the signature stays as it was, so a saved page
       still fits) */
  char s[160];
  if (prof_scope(s, sizeof s)) {
    size_t l = strlen(buf);
    snprintf(buf + l, cap - l, "|%s", s);
  } /* each profile its own page (an account with none: as it always was) */
  return fnv(buf);
}

/* =====================================================================================================
   threads: the worker (W) owns every file read, JSON parse, recs_parse, ranking, page build and file write; the
   main thread (M) never parses and never walks more than SLICE_US of the library or the old id map per tick.
     M: recs_tick (decides, gathers seeds in slices, pumps requests), on_resp (copies a body, posts it), the
        getters (copy a few cards out of the page under the mutex), recs_dismiss
     W: worker_main, do_load, run (the pipeline), fetch (cache reads, waits for answers), pass-1/2 id lookups,
        page_make / page_save / the id table
   They talk through two lists under one mutex: messages M -> W (load, run, a response, save, ...) and wants
   W -> M ("please ask TMDB for this"). The page W built is swapped in with a pointer under the same mutex;
   only W ever frees a page, so the pointer a getter holds is good while it holds the mutex.
   ===================================================================================================== */
typedef struct Want {
  struct Want *next;
  unsigned gen;
  int tag, low;
  char path[400];
} Want;
typedef struct Msg {
  struct Msg *next;
  int type, status, tag;
  unsigned gen;
  unsigned char *body;
  size_t len;
  void *p;
} Msg;
enum { MG_NOP, MG_LOAD, MG_RUN, MG_RESP, MG_SAVE, MG_MIG, MG_DROP };
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static Msg *inH, *inT;
static Want *wH;
static unsigned gen = 1;
static int workerOn;
static unsigned gen_now(void) {
  return __atomic_load_n(&gen, __ATOMIC_ACQUIRE);
}
static void msg_post(Msg *m) {
  m->next = NULL;
  pthread_mutex_lock(&mu);
  if (inT)
    inT->next = m;
  else
    inH = m;
  inT = m;
  pthread_cond_signal(&cv);
  pthread_mutex_unlock(&mu);
}
static void msg_post_type(int type, void *p) {
  Msg *m = calloc(1, sizeof *m);
  if (!m)
    return;
  m->type = type;
  m->p = p;
  msg_post(m);
}
static Msg *msg_take(void) {
  pthread_mutex_lock(&mu);
  while (!inH)
    pthread_cond_wait(&cv, &mu);
  Msg *m = inH;
  inH = m->next;
  if (!inH)
    inT = NULL;
  pthread_mutex_unlock(&mu);
  return m;
}
static void msg_free(Msg *m) {
  free(m->body);
  free(m);
}
static void want_add(unsigned g, int tag, int low, const char *path) {
  Want *w = calloc(1, sizeof *w);
  if (!w)
    return;
  w->gen = g;
  w->tag = tag;
  w->low = low;
  snprintf(w->path, sizeof w->path, "%s", path);
  pthread_mutex_lock(&mu);
  Want **pp = &wH;
  while (*pp)
    pp = &(*pp)->next;
  *pp = w;
  pthread_mutex_unlock(&mu);
}
/* the run in flight is void (a setting changed, or the network is gone): its wants are dropped, its answers ignored, W
 * woken */
static void cancel_run(void) {
  pthread_mutex_lock(&mu);
  __atomic_store_n(&gen, gen + 1, __ATOMIC_RELEASE);
  while (wH) {
    Want *w = wH;
    wH = w->next;
    free(w);
  }
  pthread_mutex_unlock(&mu);
  msg_post_type(MG_NOP, NULL);
}

/* ---- the IMDb ids: kind + TMDB id -> the number in "tt0816692" and its digit count (the zeros are kept). A file of
   12-byte records in the data folder (not the store: every store flush would carry it), the newest ID_KEEP. It lives
   in memory only while W works on it (about 1.3 ms to read, 0.3 MB at the bound). ---- */
#define ID_KEEP 20000
#define ID_MAGIC 0x31444952u /* "RID1" */
typedef struct {
  unsigned key, num;
  unsigned char dig, pad[3];
} IdRec;
static IdRec *idr;
static int idn, idcap, *idh, idLoaded, idDirty;
static unsigned idhn;
static unsigned hash32(unsigned k) {
  return (k * 2654435761u) >> 11;
}
static unsigned ckey(char kind, int tmdb) {
  return ((unsigned)tmdb << 1) | (kind == 't');
} /* (TMDB ids are far below 2^31) */
static int tt_parse(const char *s, unsigned *num, int *dig) {
  if (!s || s[0] != 't' || s[1] != 't')
    return 0;
  const char *p = s + 2;
  unsigned long long v = 0;
  int d = 0;
  while (*p >= '0' && *p <= '9') {
    if (++d > 9)
      return 0;
    v = v * 10 + (unsigned)(*p++ - '0');
  }
  if (!d || *p || !v)
    return 0;
  *num = (unsigned)v;
  *dig = d;
  return 1;
}
static void id_hash_build(void) {
  free(idh);
  idhn = 1024;
  while (idhn < (unsigned)(idn + 512) * 2)
    idhn <<= 1;
  idh = calloc(idhn, sizeof *idh);
  if (!idh) {
    idhn = 0;
    return;
  }
  for (int j = 0; j < idn; j++) {
    unsigned i = hash32(idr[j].key) & (idhn - 1);
    while (idh[i])
      i = (i + 1) & (idhn - 1);
    idh[i] = j + 1;
  }
}
static IdRec *id_find(unsigned key) {
  if (!idhn)
    return NULL;
  unsigned m = idhn - 1, i = hash32(key) & m;
  int j;
  while ((j = idh[i])) {
    if (idr[j - 1].key == key)
      return &idr[j - 1];
    i = (i + 1) & m;
  }
  return NULL;
}
static void id_add(unsigned key, unsigned num, int dig) {
  if (!idh)
    id_hash_build();
  if (!idh || id_find(key))
    return;
  if (idn == idcap) {
    int nc = idcap ? idcap * 2 : 2048;
    IdRec *n = realloc(idr, sizeof *n * (size_t)nc);
    if (!n)
      return;
    idr = n;
    idcap = nc;
  }
  idr[idn].key = key;
  idr[idn].num = num;
  idr[idn].dig = (unsigned char)dig;
  idn++;
  idDirty = 1;
  if ((unsigned)(idn + 1) * 2 > idhn)
    id_hash_build();
  else {
    unsigned i = hash32(key) & (idhn - 1);
    while (idh[i])
      i = (i + 1) & (idhn - 1);
    idh[i] = idn;
  }
}
static int id_tmdb_of(unsigned num, int tv) {
  for (int j = idn - 1; j >= 0; j--)
    if (idr[j].num == num && (int)(idr[j].key & 1) == tv)
      return (int)(idr[j].key >> 1);
  return 0;
} /* (a seed: a scan of a few thousand at most, once per seed) */
static char pageName[220] = "recspage.bin"; /* (under mu: W reads it) */
/* page 0 is pageName; Shows and Movies keep "-t" / "-m" before the ".bin" */
static void page_file(int pg, char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  snprintf(out, cap, "%s", pageName);
  pthread_mutex_unlock(&mu);
  size_t l = strlen(out);
  if (pg > 0 && l > 4 && !strcmp(out + l - 4, ".bin"))
    snprintf(out + l - 4, cap - (l - 4), "-%c.bin", pg == 1 ? 't' : pg == 2 ? 'm' : 'a');
}
static void page_file_set(void) {
  char n[220] = "recspage.bin";
  char s[160];
  if (prof_scope(s, sizeof s))
    snprintf(n, sizeof n, "acct/%s.page.bin", s);
  pthread_mutex_lock(&mu);
  snprintf(pageName, sizeof pageName, "%s", n);
  pthread_mutex_unlock(&mu);
}
static char *dpath(const char *name, char *out, size_t cap) {
  snprintf(out, cap, "%s/%s", store_data_dir(), name);
  return out;
}
/* written beside and renamed over: a crash keeps the old file */
static int file_put(const char *path, const void *a, size_t na, const void *b, size_t nb, const void *c, size_t nc) {
  char tmp[1300];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "wb");
  if (!f)
    return 0;
  int ok =
      (!na || fwrite(a, 1, na, f) == na) && (!nb || fwrite(b, 1, nb, f) == nb) && (!nc || fwrite(c, 1, nc, f) == nc);
  ok = fclose(f) == 0 && ok;
  if (!ok) {
    remove(tmp);
    return 0;
  }
  return rename(tmp, path) == 0;
}
static void id_load(void) {
  if (idLoaded)
    return;
  idLoaded = 1;
  idDirty = 0;
  char p[1300];
  FILE *f = fopen(dpath("recsids.bin", p, sizeof p), "rb");
  unsigned h[2];
  if (f && fread(h, 4, 2, f) == 2 && h[0] == ID_MAGIC && h[1] <= 4 * ID_KEEP) {
    idcap = (int)h[1] + 2048;
    idr = malloc(sizeof *idr * (size_t)idcap);
    if (idr)
      idn = (int)fread(idr, sizeof *idr, h[1], f);
  }
  if (f)
    fclose(f);
  id_hash_build();
}
static void id_save(void) {
  if (!idLoaded || !idDirty)
    return;
  if (idn > ID_KEEP) {
    memmove(idr, idr + (idn - ID_KEEP), sizeof *idr * ID_KEEP);
    idn = ID_KEEP;
    id_hash_build();
  }
  char p[1300];
  unsigned h[2] = { ID_MAGIC, (unsigned)idn };
  if (file_put(dpath("recsids.bin", p, sizeof p), h, sizeof h, idr, sizeof *idr * (size_t)idn, NULL, 0))
    idDirty = 0;
}
static void id_free(void) {
  free(idr);
  free(idh);
  idr = NULL;
  idh = NULL;
  idn = idcap = 0;
  idhn = 0;
  idLoaded = 0;
  idDirty = 0;
}

/* ---- the page: what stays in memory. A card is 40 bytes plus its strings in one shared blob (a title shown twice
   shares its strings). Rows are ranges of cards. The cards of a row whose id is not known yet (imdb 0) are skipped
   by the getters, and become visible when W finds the id (no version bump: Home asks again when a row comes into
   its window). One malloc block: header, rows, cards, blob, then a small hash from the IMDb number to the card. ---- */
typedef struct {
  int tmdb;
  unsigned imdb, title, poster, backdrop, overview;
  char date[12];
  unsigned char kind, dig, flags, rank;
} PCard; /* kind 0 movie, 1 series */
typedef struct {
  unsigned title;
  unsigned short first, n;
  unsigned char rank, fam, pad[2];
} PRow;
typedef struct {
  unsigned magic, ver, sig;
  int nrows, ncards, nbill;
  unsigned blobLen;
  long long at;
} PHdr;
typedef struct {
  PHdr h;
  PRow *rows;
  PCard *cards;
  char *blob;
  unsigned short *ix;
  unsigned ixn;
} Page;
enum { CF_LOVE = 1, CF_HIDE = 2, CF_NOID = 4 };
#define PG_MAGIC 0x31475052u /* "RPG1" */
/* in h.ver: built by a run whose TMDB requests partly failed (an ISP block, a timeout). Shown, but asked again soon
   instead of trusted for RESULT_AGE. Builds before this flag read such a file as no page, which is safe. */
#define PG_SHAKY 0x100u
#define PG_CARDS (BILL + RECS_PAGE_MAX * RECS_PAGE_CARDS)
#define NPG                                                                                                 \
  4 /* pages: 0 Home, 1 Shows ('t'), 2 Movies ('m'), 3 Anime (reserved: empty until the Anime tab feeds it) \
     */
#define NPG_SAVED 3
static Page *pgs[NPG];
static int shown = 1;
static unsigned ver;
/* pgs are still those of the profile used before (W lets them go at MG_DROP): not read, not saved */
static int pgOther;
static long pgAt[NPG]; /* pgs, shown, pgAt, pgOther: under mu */
static const char PG_KIND[NPG] = { 0, 't', 'm', 'a' };
static Page *page_alloc(int R, int N, unsigned blob) {
  unsigned ixn = 64;
  while (ixn < (unsigned)N * 2)
    ixn <<= 1;
  size_t o1 = (sizeof(Page) + 7) & ~(size_t)7, o2 = o1 + sizeof(PRow) * (size_t)R, o3 = o2 + sizeof(PCard) * (size_t)N,
         o4 = o3 + blob, o5 = (o4 + 1) & ~(size_t)1, total = o5 + 2 * (size_t)ixn;
  Page *p = calloc(1, total);
  if (!p)
    return NULL;
  char *b = (char *)p;
  p->rows = (PRow *)(b + o1);
  p->cards = (PCard *)(b + o2);
  p->blob = b + o3;
  p->ix = (unsigned short *)(b + o5);
  p->ixn = ixn;
  return p;
}
static int page_find(const Page *p, unsigned num, int dig) {
  unsigned m = p->ixn - 1, h = hash32(num) & m;
  unsigned short j;
  while ((j = p->ix[h])) {
    const PCard *c = &p->cards[j - 1];
    if (c->imdb == num && c->dig == dig)
      return j - 1;
    h = (h + 1) & m;
  }
  return -1;
}
static void page_ix_add(Page *p, int i) {
  const PCard *s = &p->cards[i];
  unsigned m = p->ixn - 1, h = hash32(s->imdb) & m;
  unsigned short j;
  while ((j = p->ix[h])) {
    const PCard *c = &p->cards[j - 1];
    if (c->imdb == s->imdb && c->dig == s->dig)
      return;
    h = (h + 1) & m;
  }
  p->ix[h] = (unsigned short)(i + 1);
}
static int vis(const PCard *c) {
  return c->imdb && !(c->flags & (CF_HIDE | CF_NOID));
}
static size_t page_bytes(const Page *p) {
  return sizeof(PHdr) + sizeof(PRow) * (size_t)p->h.nrows + sizeof(PCard) * (size_t)p->h.ncards + p->h.blobLen;
}
/* a copy of the live page's file image, taken under the mutex (a memcpy), written outside it */
static void page_save_pg(int pg) {
  pthread_mutex_lock(&mu);
  Page *p = pgOther ? NULL : pgs[pg]; /* (their file's name is the new profile's already) */
  size_t n = p ? page_bytes(p) : 0;
  unsigned char *b = n ? malloc(n) : NULL;
  if (b) {
    unsigned char *q = b;
    memcpy(q, &p->h, sizeof(PHdr));
    q += sizeof(PHdr);
    memcpy(q, p->rows, sizeof(PRow) * (size_t)p->h.nrows);
    q += sizeof(PRow) * (size_t)p->h.nrows;
    memcpy(q, p->cards, sizeof(PCard) * (size_t)p->h.ncards);
    q += sizeof(PCard) * (size_t)p->h.ncards;
    memcpy(q, p->blob, p->h.blobLen);
  }
  pthread_mutex_unlock(&mu);
  if (b) {
    char path[1300], name[220];
    page_file(pg, name, sizeof name);
    file_put(dpath(name, path, sizeof path), b, n, NULL, 0, NULL, 0);
    free(b);
  }
}
static void page_save_cur(void) {
  for (int i = 0; i < NPG_SAVED; i++)
    page_save_pg(i);
}
static int page_vis(const Page *p) {
  int n = 0;
  for (int k = 0; k < p->h.ncards; k++)
    n += vis(&p->cards[k]);
  return n;
}
/* Makes p the live page pg, unless the run that built it lost TMDB requests (tfail) and p is worse than the live page
   built for the same settings: fewer rows, or under half its visible cards. Then the live page stays (p is freed) and
   is marked shaky, so it is asked again in minutes. A run that failed partly and still beat the old page goes out
   marked shaky. Without this, one run during an ISP block or an outage replaced Home's picks with a near-empty page
   and the 12 h freshness check kept it. Returns 1 when p went out. */
static int page_publish(int pg, Page *p, int tfail) {
  if (tfail)
    p->h.ver |= PG_SHAKY;
  pthread_mutex_lock(&mu);
  Page *old = pgs[pg];
  int keep = tfail && old && old->h.sig == p->h.sig &&
             (p->h.nrows < old->h.nrows || 2 * page_vis(p) < page_vis(old));
  if (keep) {
    old->h.ver |= PG_SHAKY;
    pthread_mutex_unlock(&mu);
    fprintf(stderr, "[recs] page %d: kept the old page (%d rows), the new one had %d rows and %d failed requests\n",
            pg, old->h.nrows, p->h.nrows, tfail);
    free(p);
    return 0;
  }
  pgs[pg] = p;
  pgAt[pg] = (long)time(NULL);
  pthread_mutex_unlock(&mu);
  free(old);
  return 1;
}
/* the live page pg is missing, shaky, or older than RESULT_AGE (under mu) */
static int page_stale(int pg) {
  return !pgs[pg] || (pgs[pg]->h.ver & PG_SHAKY) || time(NULL) - pgAt[pg] >= RESULT_AGE;
}
/* a Shows / Movies page also depends on the "Anime tab" switch (anime is left out of them) */
static unsigned kind_sig(unsigned sig, int pg, int noAnime) {
  return sig ^ ((unsigned)pg * 0x9e3779b1u) ^ (noAnime ? 0x85ebca6bu : 0) ^
         (pg == RECS_PG_SHOWS ? 0xc2b2ae35u : 0) /* cached Shows pages predating the two-season gate */
         ^ (pg != RECS_PG_HOME ? 0x27d4eb2fu : 0); /* tab pages from before they kept the chosen languages' rows */
}
static Page *page_load(int pg, unsigned sig, long maxAge) {
  char path[1300], name[220];
  page_file(pg, name, sizeof name);
  FILE *f = fopen(dpath(name, path, sizeof path), "rb");
  if (!f)
    return NULL;
  PHdr h;
  Page *p = NULL;
  int mem = plat_mem_total_mb();
  int rowLimit = pg != RECS_PG_HOME && mem > 0 && mem <= 1200 ? 20 : RECS_PAGE_MAX;
  if (fread(&h, sizeof h, 1, f) != 1 || h.magic != PG_MAGIC || (h.ver & ~PG_SHAKY) != 1 || h.sig != sig || h.nrows < 0 ||
      h.nrows > rowLimit || h.ncards < 0 || h.ncards > PG_CARDS || h.nbill < 0 || h.nbill > h.ncards || h.blobLen < 2 ||
      h.blobLen > (8u << 20) || h.at > (long long)time(NULL) + 86400 || (long long)time(NULL) - h.at > maxAge)
    goto out;
  p = page_alloc(h.nrows, h.ncards, h.blobLen);
  if (!p)
    goto out;
  p->h = h;
  if (fread(p->rows, sizeof(PRow), (size_t)h.nrows, f) != (size_t)h.nrows ||
      fread(p->cards, sizeof(PCard), (size_t)h.ncards, f) != (size_t)h.ncards ||
      fread(p->blob, 1, h.blobLen, f) != h.blobLen || p->blob[h.blobLen - 1]) {
    free(p);
    p = NULL;
    goto out;
  }
  {
    int bad = 0;
    for (int i = 0; i < h.nrows; i++)
      bad |= p->rows[i].title >= h.blobLen || p->rows[i].first + p->rows[i].n > h.ncards;
    for (int i = 0; i < h.ncards; i++) {
      const PCard *c = &p->cards[i];
      bad |= c->title >= h.blobLen || c->poster >= h.blobLen || c->backdrop >= h.blobLen || c->overview >= h.blobLen ||
             c->kind > 1 || c->date[11];
    }
    if (bad) {
      free(p);
      p = NULL;
      goto out;
    }
  }
out:
  fclose(f);
  return p;
}
static void ver_bump(void) {
  __atomic_add_fetch(&ver, 1, __ATOMIC_RELAXED);
}
unsigned recs_version(void) {
  return __atomic_load_n(&ver, __ATOMIC_RELAXED);
}

/* the page builder's working copy: cards still pointing at their RecCand, with the ids found so far */
typedef struct {
  const RecCand *c;
  unsigned imdb;
  unsigned char dig, flags, rank;
} BCard;
typedef struct {
  const RecRowDef *def;
  int first, n;
} BRow;
typedef struct {
  BCard c[PG_CARDS];
  BRow r[RECS_PAGE_MAX];
  int nc, nr, nbill;
} PB;
typedef struct {
  char *b;
  unsigned n, cap;
} Blob;
static unsigned blob_add(Blob *B, const char *s) {
  if (!s[0])
    return 0;
  size_t l = strlen(s) + 1;
  if (B->n + l > B->cap) {
    unsigned nc = B->cap ? B->cap * 2 : 65536;
    while (nc < B->n + l)
      nc *= 2;
    char *nb = realloc(B->b, nc);
    if (!nb)
      return 0;
    B->b = nb;
    B->cap = nc;
  }
  unsigned o = B->n;
  memcpy(B->b + o, s, l);
  B->n += (unsigned)l;
  return o;
}
/* the compact page from the builder: rows that kept >= SHOWN_MIN known cards, no card without an id answer (NOID) */
static Page *page_make(const PB *b, unsigned sig) {
  int *emit = malloc(sizeof(int) * (size_t)(b->nc + 1));
  int N = 0, R = 0;
  PRow rows[RECS_PAGE_MAX];
  if (!emit)
    return NULL;
  for (int i = 0; i < b->nbill; i++)
    if (!(b->c[i].flags & CF_NOID))
      emit[N++] = i;
  int nbill = N;
  for (int r = 0; r < b->nr && R < RECS_PAGE_MAX; r++) {
    const BRow *br = &b->r[r];
    int first = N;
    for (int q = 0; q < br->n; q++)
      if (!(b->c[br->first + q].flags & CF_NOID))
        emit[N++] = br->first + q;
    memset(&rows[R], 0, sizeof rows[R]);
    rows[R].first = (unsigned short)first;
    rows[R].n = (unsigned short)(N - first);
    rows[R].rank = (br->def->flags & RECS_F_RANK) != 0;
    rows[R].fam = br->def->family;
    R++;
  }
  Blob B = { 0 };
  blob_add(&B, " ");
  B.n = 1;
  B.b[0] = 0; /* offset 0 is "" */
  PCard *tc = calloc((size_t)N + 1, sizeof *tc);
  int *rep = malloc(sizeof(int) * ((size_t)N + 1));
  unsigned kn = 64;
  while (kn < (unsigned)N * 2)
    kn <<= 1;
  int *km = calloc(kn, sizeof *km);
  Page *pg = NULL;
  if (!tc || !rep || !km || !B.b)
    goto out;
  for (int k = 0; k < N; k++) {
    const BCard *s = &b->c[emit[k]];
    const RecCand *c = s->c;
    PCard *t = &tc[k];
    unsigned key = ckey(c->kind, c->tmdb), h = hash32(key) & (kn - 1);
    int at = -1;
    while (km[h]) {
      const PCard *o = &tc[km[h] - 1];
      if (o->tmdb == c->tmdb && o->kind == (c->kind == 't')) {
        at = km[h] - 1;
        break;
      }
      h = (h + 1) & (kn - 1);
    }
    t->tmdb = c->tmdb;
    t->kind = c->kind == 't';
    t->imdb = s->imdb;
    t->dig = s->dig;
    snprintf(t->date, sizeof t->date, "%.10s", c->date);
    if (at >= 0) {
      t->title = tc[at].title;
      t->poster = tc[at].poster;
      t->backdrop = tc[at].backdrop;
      t->overview = tc[at].overview;
      rep[k] = at;
    } else {
      t->title = blob_add(&B, c->title);
      t->poster = blob_add(&B, c->poster);
      t->backdrop = blob_add(&B, c->backdrop);
      t->overview = blob_add(&B, c->overview);
      km[h] = k + 1;
      rep[k] = k;
    }
  }
  /* LOVE (billboard or a Because-you-watched row) and the Top 10 numeral belong to the title: all its cards carry the
   * best of them */
  for (int k = 0; k < nbill; k++)
    tc[rep[k]].flags |= CF_LOVE;
  for (int r = 0; r < R; r++)
    for (int q = 0; q < rows[r].n; q++) {
      int k = rows[r].first + q, o = rep[k];
      if (rows[r].fam == RF_BYW)
        tc[o].flags |= CF_LOVE;
      if (rows[r].rank && q < 10 && (!tc[o].rank || q + 1 < tc[o].rank))
        tc[o].rank = (unsigned char)(q + 1);
    }
  for (int k = 0; k < N; k++) {
    tc[k].flags = tc[rep[k]].flags;
    tc[k].rank = tc[rep[k]].rank;
  }
  for (int r = 0; r < R; r++)
    rows[r].title = blob_add(&B, b->r[r].def->title);
  pg = page_alloc(R, N, B.n);
  if (!pg)
    goto out;
  pg->h.magic = PG_MAGIC;
  pg->h.ver = 1;
  pg->h.sig = sig;
  pg->h.nrows = R;
  pg->h.ncards = N;
  pg->h.nbill = nbill;
  pg->h.blobLen = B.n;
  pg->h.at = (long long)time(NULL);
  memcpy(pg->rows, rows, sizeof(PRow) * (size_t)R);
  memcpy(pg->cards, tc, sizeof(PCard) * (size_t)N);
  memcpy(pg->blob, B.b, B.n);
  for (int k = 0; k < N; k++)
    if (pg->cards[k].imdb)
      page_ix_add(pg, k);
out:
  free(emit);
  free(tc);
  free(rep);
  free(km);
  free(B.b);
  return pg;
}

/* ---- what this profile has seen (lib_seen: a film watched, a series begun), never offered (M) ----
   Every library entry counts, saved or not, however long ago: the seeds are only the few most recent. The library is
   walked a slice at a time (SLICE_US, as the seeds are) and again whenever it changes; the finished set takes the
   place of the last one, and when the two differ Home is told (ver_bump) so its rows drop the cards at once, the
   cards it holds included. Kept: the IMDb numbers ("tt0137523") and the TMDB keys of "tmdb:550" entries, sorted. A
   copy goes to W with each run, so the ranking fills the rows with titles not seen. */
typedef struct {
  unsigned *tt;
  int ntt, ctt;
  int *tm;
  int ntm, ctm;
} Seen;
static Seen seenCur, seenNew; /* M only */
static const cJSON *seenIt;
static unsigned seenLv, seenSer, seenDoneLv;
static int seenWalk, seenDone;
static int cmp_uint(const void *a, const void *b) {
  unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
  return x < y ? -1 : x > y;
}
static int cmp_int(const void *a, const void *b) {
  int x = *(const int *)a, y = *(const int *)b;
  return x < y ? -1 : x > y;
}
/* p with room for one more of n (grown when full), or NULL (no memory: p is kept as it was) */
static void *seen_room(void *p, int *cap, int n, size_t sz) {
  if (n < *cap)
    return p;
  int nc = *cap ? *cap * 2 : 256;
  void *q = realloc(p, sz * (size_t)nc);
  if (q)
    *cap = nc;
  return q;
}
static void seen_add(const cJSON *it) {
  const char *id = rjs(it, "_id");
  unsigned num;
  int dig;
  if (tt_parse(id, &num, &dig)) {
    unsigned *q = lib_seen(it) ? seen_room(seenNew.tt, &seenNew.ctt, seenNew.ntt, sizeof *q) : NULL;
    if (q) {
      seenNew.tt = q;
      seenNew.tt[seenNew.ntt++] = num;
    }
  } else if (!strncmp(id, "tmdb:", 5)) { /* "tmdb:550": a TMDB addon's own id */
    const char *ty = rjs(it, "type"), *d = id + 5;
    size_t len = strlen(d);
    int *q = len && len <= 9 && d[0] != '0' && strspn(d, "0123456789") == len &&
                     (!strcmp(ty, "movie") || !strcmp(ty, "series")) && lib_seen(it)
                 ? seen_room(seenNew.tm, &seenNew.ctm, seenNew.ntm, sizeof *q)
                 : NULL;
    if (q) {
      seenNew.tm = q;
      seenNew.tm[seenNew.ntm++] = recs_key(atoi(d), !strcmp(ty, "series") ? 't' : 'm');
    }
  }
}
/* one slice of the walk; at its end the new set goes live */
static void seen_step(void) {
  if (seenWalk && (lib_version() != seenLv || store_serial() != seenSer))
    seenWalk = 0; /* the library moved under the walk (a node may be gone): again from the start */
  if (!seenWalk) {
    if (seenDone && seenDoneLv == lib_version())
      return;
    const cJSON *l = lib_all();
    seenIt = l ? l->child : NULL;
    seenNew.ntt = seenNew.ntm = 0;
    seenLv = lib_version();
    seenSer = store_serial();
    seenWalk = 1;
  }
  long long t0 = us_now();
  int k = 0;
  while (seenIt) {
    seen_add(seenIt);
    seenIt = seenIt->next;
    if ((++k & 7) == 0 && us_now() - t0 > SLICE_US)
      return;
  }
  seenWalk = 0;
  if (seenNew.ntt)
    qsort(seenNew.tt, (size_t)seenNew.ntt, sizeof *seenNew.tt, cmp_uint);
  if (seenNew.ntm)
    qsort(seenNew.tm, (size_t)seenNew.ntm, sizeof *seenNew.tm, cmp_int);
  int same = seenDone && seenNew.ntt == seenCur.ntt && seenNew.ntm == seenCur.ntm &&
             (!seenNew.ntt || !memcmp(seenNew.tt, seenCur.tt, sizeof *seenNew.tt * (size_t)seenNew.ntt)) &&
             (!seenNew.ntm || !memcmp(seenNew.tm, seenCur.tm, sizeof *seenNew.tm * (size_t)seenNew.ntm));
  Seen t = seenCur;
  seenCur = seenNew;
  seenNew = t;
  seenDone = 1;
  seenDoneLv = seenLv;
  if (!same && (seenCur.ntt || seenCur.ntm || t.ntt || t.ntm))
    ver_bump(); /* (progress saves that change nothing seen move no row) */
}
/* another profile or account: its own set from the start (the last one's titles are not left out of its picks) */
static void seen_reset(void) {
  seenWalk = seenDone = 0;
  seenCur.ntt = seenCur.ntm = 0;
}
static int seen_card(const PCard *c) {
  return (c->imdb && seenCur.ntt &&
          bsearch(&c->imdb, seenCur.tt, (size_t)seenCur.ntt, sizeof *seenCur.tt, cmp_uint)) ||
         (seenCur.ntm && bsearch(&(int){ recs_key(c->tmdb, c->kind ? 't' : 'm') }, seenCur.tm, (size_t)seenCur.ntm,
                                 sizeof *seenCur.tm, cmp_int));
}
/* what the getters hand out: a card with its id, not hidden, not seen (vis() stays W's and the publish check's) */
static int shows(const PCard *c) {
  return vis(c) && !seen_card(c);
}

/* ---- the getters (main thread): a few cards copied out under the mutex ---- */

static void inflate(Item *it, const Page *p, const PCard *c) {
  snprintf(it->id, sizeof it->id, "tt%0*u", c->dig, c->imdb);
  snprintf(it->type, sizeof it->type, "%s", c->kind ? "series" : "movie");
  snprintf(it->name, sizeof it->name, "%s", p->blob + c->title);
  snprintf(it->poster, sizeof it->poster, IMG_P "%s", p->blob + c->poster);
  if (p->blob[c->backdrop])
    snprintf(it->background, sizeof it->background, IMG_B "%s", p->blob + c->backdrop);
  else
    snprintf(it->background, sizeof it->background, IMG_P "%s", p->blob + c->poster); /* (no backdrop on TMDB) */
  snprintf(it->description, sizeof it->description, "%s", p->blob + c->overview);
  if (strlen(c->date) >= 4)
    snprintf(it->metaLine, sizeof it->metaLine, "%.4s", c->date); /* (epName stays empty on a card) */
}
static Page *pg_lock(int pg) {
  pthread_mutex_lock(&mu);
  if (pg < 0 || pg >= NPG || !pgs[pg] || !shown || pgOther) {
    pthread_mutex_unlock(&mu);
    return NULL;
  }
  return pgs[pg];
}
static void pg_unlock(void) {
  pthread_mutex_unlock(&mu);
}
static int items_of(const Page *p, int first, int n, ItemList *l) {
  memset(l, 0, sizeof *l);
  int k = 0;
  for (int i = 0; i < n; i++)
    k += shows(&p->cards[first + i]);
  if (!k)
    return 0;
  l->items = calloc((size_t)k, sizeof(Item));
  if (!l->items)
    return 0;
  for (int i = 0; i < n; i++)
    if (shows(&p->cards[first + i]))
      inflate(&l->items[l->n++], p, &p->cards[first + i]);
  l->total = l->n;
  return l->n;
}
int recs_billboard_k(int pg, ItemList *l) {
  memset(l, 0, sizeof *l);
  Page *p = pg_lock(pg);
  if (!p)
    return 0;
  int n = items_of(p, 0, p->h.nbill, l);
  pg_unlock();
  return n;
}
/* DEVELOPMENT AID: SB_RECS_FAKE=36 makes that many "Test row N" rows of the cards of the page, cycled (no network,
 * nothing kept) */
static int fake_rows(void) {
  static int n = -1;
  if (n < 0) {
    const char *e = getenv("SB_RECS_FAKE");
    n = e ? atoi(e) : 0;
    if (n > 200)
      n = 200;
    if (n < 0)
      n = 0;
  }
  return n;
}
static int fake_total(const Page *p) {
  int k = 0;
  for (int i = 0; i < p->h.ncards; i++)
    k += vis(&p->cards[i]);
  return k;
}
static const PCard *fake_card(const Page *p, int k) {
  for (int i = 0; i < p->h.ncards; i++)
    if (vis(&p->cards[i]) && k-- == 0)
      return &p->cards[i];
  return NULL;
}
int recs_billboard(ItemList *l) {
  return recs_billboard_k(0, l);
}
int recs_page_ready(int pg) {
  Page *p = pg_lock(pg);
  if (!p)
    return 0;
  pg_unlock();
  return 1;
}
int recs_rows_k(int pg) {
  Page *p = pg_lock(pg);
  if (!p)
    return 0;
  int n = fake_rows() ? (fake_total(p) ? fake_rows() : 0) : p->h.nrows;
  pg_unlock();
  return n;
}
int recs_rows(void) {
  return recs_rows_k(0);
}
int recs_row_info_k(int pg, int i, char *t, size_t cap, int *rank, int *count) {
  Page *p = pg_lock(pg);
  if (!p)
    return 0;
  int ok = 0;
  if (fake_rows()) {
    int tot = fake_total(p);
    if (i >= 0 && i < fake_rows() && tot) {
      snprintf(t, cap, "Test row %d", i + 1);
      *rank = i % 6 == 2;
      *count = tot < 20 ? tot : 20;
      ok = 1;
    }
  } else if (i >= 0 && i < p->h.nrows) {
    const PRow *r = &p->rows[i];
    int k = 0;
    for (int q = 0; q < r->n; q++)
      k += shows(&p->cards[r->first + q]);
    snprintf(t, cap, "%s", p->blob + r->title);
    *rank = r->rank;
    *count = k;
    ok = 1;
  }
  pg_unlock();
  return ok;
}
int recs_row_info(int i, char *t, size_t cap, int *rank, int *count) {
  return recs_row_info_k(0, i, t, cap, rank, count);
}
int recs_row_items_k(int pg, int i, ItemList *l) {
  memset(l, 0, sizeof *l);
  Page *p = pg_lock(pg);
  if (!p)
    return 0;
  int n = 0;
  if (fake_rows()) {
    int tot = fake_total(p), m = tot < 20 ? tot : 20;
    if (i >= 0 && i < fake_rows() && tot && (l->items = calloc((size_t)m, sizeof(Item)))) {
      for (int c = 0; c < m; c++)
        inflate(&l->items[c], p, fake_card(p, (i * 3 + c) % tot));
      l->n = l->total = n = m;
    }
  } else if (i >= 0 && i < p->h.nrows)
    n = items_of(p, p->rows[i].first, p->rows[i].n, l);
  pg_unlock();
  return n;
}
int recs_row_items(int i, ItemList *l) {
  return recs_row_items_k(0, i, l);
}
static const PCard *card_of(const Page *p, const Item *it) {
  unsigned num;
  int dig;
  if (!tt_parse(it->id, &num, &dig))
    return NULL;
  int i = page_find(p, num, dig);
  return i >= 0 ? &p->cards[i] : NULL;
}
int recs_rank_of(const Item *it) {
  int r = 0;
  for (int pg = 0; pg < NPG && !r; pg++) {
    Page *p = pg_lock(pg);
    if (!p)
      continue;
    const PCard *c = card_of(p, it);
    r = c ? c->rank : 0;
    pg_unlock();
  }
  return r;
}
int recs_badges(const Item *it) {
  if (it->id[0] != 't' || it->id[1] != 't')
    return 0;
  Page *p = NULL;
  const PCard *c = NULL;
  for (int pg = 0; pg < NPG && !c; pg++) {
    if (!(p = pg_lock(pg)))
      continue;
    if (!(c = card_of(p, it)))
      pg_unlock();
  }
  if (!c)
    return 0;
  int b = 0;
  {
    if (c->flags & CF_LOVE)
      b |= RECS_LOVE;
    /* "Recently added": out in the last 60 days (the year alone says too little) */
    long d = recs_days(c->date), t = today_days();
    if (d && t - d >= 0 && t - d <= 60)
      b |= RECS_NEW;
  }
  pg_unlock();
  return b;
}
int recs_dismissed_imdb(char (*out)[16], int max) {
  const cJSON *dm = store_node("recsDismissed"), *d;
  int nd = cJSON_GetArraySize(dm), n = 0, k = 0;
  if (max <= 0)
    return 0;
  cJSON_ArrayForEach(d, store_node("recsDismissedTT")) /* kept with the dismissal (from this build on) */
    if (cJSON_IsString(d) && n < max)
      snprintf(out[n++], 16, "%s", d->valuestring);
  if (!nd)
    return n;
  int *keys = malloc(sizeof *keys * (size_t)nd);
  if (!keys)
    return n;
  cJSON_ArrayForEach(d, dm)
    if (cJSON_IsNumber(d) && k < nd)
      keys[k++] = d->valueint;
  qsort(keys, (size_t)k, sizeof *keys, cmp_int);
  char p[1300];
  FILE *f = fopen(dpath("recsids.bin", p, sizeof p), "rb"); /* (written beside and renamed over: always whole) */
  unsigned h[2];
  if (f && fread(h, 4, 2, f) == 2 && h[0] == ID_MAGIC && h[1] <= 4 * ID_KEEP) {
    IdRec r;
    for (unsigned i = 0; i < h[1] && n < max && fread(&r, sizeof r, 1, f) == 1; i++) {
      int tmdb = (int)(r.key >> 1), rk = recs_key(tmdb, (r.key & 1) ? 't' : 'm');
      if (bsearch(&rk, keys, (size_t)k, sizeof *keys, cmp_int))
        snprintf(out[n++], 16, "tt%0*u", r.dig, r.num);
    }
  }
  if (f)
    fclose(f);
  free(keys);
  return n;
}
void recs_dismiss(const Item *it) {
  unsigned num;
  int dig, key = 0;
  if (!tt_parse(it->id, &num, &dig))
    return;
  { /* its IMDb id kept too, so lists without TMDB ids (Similar's) leave it out whatever the id file holds */
    cJSON *tt = store_branch("recsDismissedTT", 1), *s = tt ? cJSON_CreateString(it->id) : NULL;
    if (s && cJSON_AddItemToArray(tt, s))
      store_set_node("recsDismissedTT", tt);
    else
      cJSON_Delete(s);
  }
  pthread_mutex_lock(&mu);
  for (int pg = 0; pg < NPG && !key; pg++) /* the title is found on any page, then hidden on all of them */
    if (pgs[pg]) {
      int i = page_find(pgs[pg], num, dig);
      if (i >= 0) {
        int k = pgs[pg]->cards[i].kind;
        key = recs_key(pgs[pg]->cards[i].tmdb, k ? 't' : 'm');
      }
    }
  if (key)
    for (int pg = 0; pg < NPG; pg++)
      for (int j = 0; pgs[pg] && j < pgs[pg]->h.ncards; j++) {
        PCard *c = &pgs[pg]->cards[j];
        if (recs_key(c->tmdb, c->kind ? 't' : 'm') == key)
          c->flags |= CF_HIDE;
      }
  pthread_mutex_unlock(&mu);
  if (!key)
    return;
  cJSON *dm = store_branch("recsDismissed", 1), *item = dm ? cJSON_CreateNumber(key) : NULL;
  if (!item)
    return;
  if (!cJSON_AddItemToArray(dm, item)) {
    cJSON_Delete(item);
    return;
  }
  store_set_node("recsDismissed", dm);
  ver_bump();
  msg_post_type(MG_SAVE, NULL);
}

/* =====================================================================================================
   W: the run
   ===================================================================================================== */
static unsigned loadWant; /* the saved page asked for last (another profile since: an older answer is dropped) */
static int wbusy, wquiet, wlastOk,
    loadState; /* set by W, read by M with atomics (loadState: 0 asked, 1 nothing usable, 2 page in) */
typedef struct {
  char imdb[16];
  char tk;
  double w, age;
  int tried;
} GSeed;
typedef struct {
  unsigned gen, sig;
  long today;
  char region[8], explicitL[48], regionL[48], audio[4], secondL[4];
  int hideCinema, lowMem, noAnime, nseeds, ndis, *dis;
  unsigned *seenTT; /* the seen set as M had it (sorted copies): IMDb numbers, TMDB keys */
  int nseenTT, *seenTM, nseenTM;
  GSeed seeds[RECS_MAX_SEEDS];
} RunCfg;
static struct {
  int requests, cached, fails, netfail, tfail; /* tfail: no answer, 429 or 5xx (a 404 is an answer) */
} st;
typedef struct {
  const char *path, *key;
  long maxAge;
} Req;
typedef void (*Got)(int i, int status, const unsigned char *b, size_t n, void *ud);
/* Asks for every request (the disk cache first, then TMDB through M), calls got for each answer as it comes, returns
   when all are in. 0: the run was cancelled, or the network is gone (6 failures in a row: the rest would each wait 20
   s). */
static int fetch(unsigned G, const Req *rq, int n, Got got, void *ud, int low) {
  char *seen = calloc((size_t)(n ? n : 1), 1);
  int wait = 0, ok = 1;
  if (!seen)
    return 0;
  for (int i = 0; i < n; i++) {
    if (rq[i].key) {
      size_t len = 0;
      unsigned char *b = cache_read(rq[i].key, rq[i].maxAge, &len);
      if (b) {
        st.cached++;
        got(i, 200, b, len, ud);
        free(b);
        seen[i] = 1;
        continue;
      }
    }
    want_add(G, i, low, rq[i].path);
    wait++;
  }
  while (wait > 0 && ok) {
    if (gen_now() != G) { /* (a run already void takes no message: the next one may be another profile's MG_DROP) */
      ok = 0;
      break;
    }
    Msg *m = msg_take();
    if (gen_now() != G) {
      msg_free(m);
      ok = 0;
      break;
    }
    if (m->type == MG_SAVE)
      page_save_cur();
    else if (m->type == MG_RESP && m->gen == G && m->tag >= 0 && m->tag < n && !seen[m->tag]) {
      seen[m->tag] = 1;
      wait--;
      st.requests++;
      if (m->status == 200 && m->body) {
        st.netfail = 0;
        if (rq[m->tag].key)
          cache_write(rq[m->tag].key, m->body, m->len);
        got(m->tag, 200, m->body, m->len, ud);
      } else {
        st.fails++;
        st.tfail += m->status == 0 || m->status == 429 || m->status >= 500;
        st.netfail = m->status == 0 ? st.netfail + 1 : 0;
        got(m->tag, m->status, NULL, 0, ud);
        if (st.netfail >= 6)
          ok = 0;
      }
    }
    msg_free(m);
  }
  free(seen);
  if (!ok && gen_now() == G)
    cancel_run();
  return ok;
}

/* ---- one run, W only ---- */
typedef struct {
  unsigned key;
  int tmdb;
  char tk;
} Need;
static struct {
  RunCfg *c;
  RecSeedX *X;
  RecCand *rb, *sb;
  int stm[RECS_MAX_SEEDS], slot[RECS_PAGE_IN + RECS_MAX_SEEDS];
  unsigned char okS[RECS_MAX_SEEDS];
  RecRowDef *defs;
  RecCand **rc;
  int *rn;
  RecCand *tmp;
  int listsOK;
  PB *pb;
  Need *need;
  int nneed, pageMode;
} rs;
static const char *tr_cb(const char *s) {
  return T(s);
} /* (a dictionary entry: valid until the next language change) */
static void got_find(int i, int status, const unsigned char *b, size_t n, void *ud) {
  (void)ud;
  if (status != 200)
    return;
  int s = rs.slot[i];
  const GSeed *g = &rs.c->seeds[s];
  unsigned num;
  int dig;
  cJSON *j = cJSON_ParseWithLength((const char *)b, n);
  if (!j)
    return;
  const cJSON *e =
      cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j, g->tk == 'm' ? "movie_results" : "tv_results"), 0);
  int id = e ? (int)rjn(e, "id") : 0;
  if (id > 0 && tt_parse(g->imdb, &num, &dig)) {
    rs.stm[s] = id;
    id_add(ckey(g->tk, id), num, dig);
  }
  cJSON_Delete(j);
}
static void got_seed(int i, int status, const unsigned char *b, size_t n, void *ud) {
  (void)ud;
  if (status != 200)
    return;
  int s = rs.slot[i];
  const GSeed *g = &rs.c->seeds[s];
  RecSeedX *x = &rs.X[s];
  unsigned num;
  int dig;
  cJSON *j = cJSON_ParseWithLength((const char *)b, n);
  if (!j)
    return;
  memset(x, 0, sizeof *x);
  if (recs_parse_seed(j, g->tk, x, rs.rb + (size_t)s * RECS_LIST, RECS_LIST, rs.sb + (size_t)s * RECS_LIST,
                      RECS_LIST)) {
    rs.okS[s] = 1;
    x->w = g->w;
    x->ageDays = g->age;
    x->tried = g->tried;
    if (tt_parse(x->imdb[0] == 't' ? x->imdb : g->imdb, &num, &dig))
      id_add(ckey(g->tk, x->tmdb), num, dig);
  } /* the details carry the seed's own id */
  cJSON_Delete(j);
}
static void got_row(int i, int status, const unsigned char *b, size_t n, void *ud) {
  (void)ud;
  if (status != 200)
    return;
  int d = rs.slot[i];
  cJSON *j = cJSON_ParseWithLength((const char *)b, n);
  if (!j)
    return;
  int k = recs_parse(cJSON_GetObjectItemCaseSensitive(j, "results"), rs.defs[d].kind, rs.tmp, RECS_LIST);
  rs.listsOK++;
  if (k > 0 && (rs.rc[d] = malloc(sizeof(RecCand) * (size_t)k))) {
    memcpy(rs.rc[d], rs.tmp, sizeof(RecCand) * (size_t)k);
    rs.rn[d] = k;
  }
  cJSON_Delete(j);
}
typedef struct {
  const RecCand *cards;
  unsigned char eligible[RECS_LIST];
} SeasonCheck;
static void got_seasons(int i, int status, const unsigned char *body, size_t size, void *ud) {
  if (status != 200)
    return;
  SeasonCheck *check = ud;
  cJSON *j = cJSON_ParseWithLength((const char *)body, size);
  if (j && rjn(j, "number_of_seasons") >= 2) {
    check->eligible[i] = 1;
    unsigned num;
    int dig;
    const cJSON *external = cJSON_GetObjectItemCaseSensitive(j, "external_ids");
    if (tt_parse(rjs(external, "imdb_id"), &num, &dig))
      id_add(ckey('t', check->cards[i].tmdb), num, dig);
  }
  cJSON_Delete(j);
}
/* Discover omits season counts. Check only the surviving candidates from its one page. */
static int season_filter(unsigned gen, RecCand *cards, int *count, const RecPrefs *prefs) {
  int n = recs_filter(cards, *count, prefs, cards, RECS_LIST);
  *count = 0;
  if (n < SHOWN_MIN)
    return 1;
  SeasonCheck check = { .cards = cards };
  Req reqs[RECS_LIST];
  char keys[RECS_LIST][24], paths[RECS_LIST][56];
  for (int i = 0; i < n; i++) {
    snprintf(keys[i], sizeof keys[i], "seasons|%d", cards[i].tmdb);
    snprintf(paths[i], sizeof paths[i], "/tv/%d?append_to_response=external_ids", cards[i].tmdb);
    reqs[i] = (Req){ paths[i], keys[i], RECS_AGE_SEED };
  }
  if (!fetch(gen, reqs, n, got_seasons, &check, 0))
    return 0;
  for (int i = 0; i < n; i++)
    if (check.eligible[i])
      cards[(*count)++] = cards[i];
  return 1;
}
/* an id found (or a title with none) goes to every card of that title: in the builder's copy before the page is out, in
 * the live page after */
static void ids_apply(unsigned key, unsigned num, int dig, int noid) {
  if (rs.pageMode) {
    pthread_mutex_lock(&mu);
    for (int pg = 0; pg < NPG; pg++) {
      Page *p = pgs[pg];
      for (int k = 0; p && k < p->h.ncards; k++) {
        PCard *c = &p->cards[k];
        if (c->imdb || ckey(c->kind ? 't' : 'm', c->tmdb) != key)
          continue;
        if (noid)
          c->flags |= CF_NOID;
        else {
          c->imdb = num;
          c->dig = (unsigned char)dig;
          page_ix_add(p, k);
        }
      }
    }
    pthread_mutex_unlock(&mu);
  } else
    for (int k = 0; k < rs.pb->nc; k++) {
      BCard *c = &rs.pb->c[k];
      if (c->imdb || ckey(c->c->kind, c->c->tmdb) != key)
        continue;
      if (noid)
        c->flags |= CF_NOID;
      else {
        c->imdb = num;
        c->dig = (unsigned char)dig;
      }
    }
}
static void got_ext(int i, int status, const unsigned char *b, size_t n, void *ud) {
  (void)ud;
  unsigned key = rs.need[i].key, num;
  int dig;
  if (status == 200) {
    cJSON *j = cJSON_ParseWithLength((const char *)b, n);
    if (!j)
      return;
    if (tt_parse(rjs(j, "imdb_id"), &num, &dig)) {
      id_add(key, num, dig);
      ids_apply(key, num, dig, 0);
    } else
      ids_apply(key, 0, 0, 1); /* TMDB has no IMDb id for it */
    cJSON_Delete(j);
  } else if (status == 404)
    ids_apply(key, 0, 0, 1);
}
static void need_add(char kind, int tmdb) {
  unsigned key = ckey(kind, tmdb);
  for (int i = 0; i < rs.nneed; i++)
    if (rs.need[i].key == key)
      return;
  rs.need[rs.nneed].key = key;
  rs.need[rs.nneed].tmdb = tmdb;
  rs.need[rs.nneed].tk = kind;
  rs.nneed++;
}
static int ext_fetch(unsigned G, int low) {
  Req *rq = calloc((size_t)rs.nneed, sizeof *rq);
  char(*ep)[40] = calloc((size_t)rs.nneed, sizeof *ep);
  if (!rq || !ep) {
    free(rq);
    free(ep);
    return 0;
  }
  for (int i = 0; i < rs.nneed; i++) {
    snprintf(ep[i], 40, "/%s/%d/external_ids", rs.need[i].tk == 'm' ? "movie" : "tv", rs.need[i].tmdb);
    rq[i].path = ep[i];
  }
  int ok = fetch(G, rq, rs.nneed, got_ext, NULL, low);
  free(rq);
  free(ep);
  return ok;
}
/* what the first wave must ask: the billboard, and for every row the first SHOWN_MIN cards that did not come back
 * without an id */
static void pb_wave(void) {
  const PB *b = rs.pb;
  rs.nneed = 0;
  for (int i = 0; i < b->nbill; i++)
    if (!b->c[i].imdb && !(b->c[i].flags & CF_NOID))
      need_add(b->c[i].c->kind, b->c[i].c->tmdb);
  for (int r = 0; r < b->nr; r++) {
    int taken = 0;
    for (int q = 0; q < b->r[r].n && taken < SHOWN_MIN; q++) {
      const BCard *c = &b->c[b->r[r].first + q];
      if (c->flags & CF_NOID)
        continue;
      taken++;
      if (!c->imdb)
        need_add(c->c->kind, c->c->tmdb);
    }
  }
}
static int pb_known(const PB *b, const BRow *r) {
  int k = 0;
  for (int q = 0; q < r->n; q++)
    k += b->c[r->first + q].imdb != 0;
  return k;
}

/* ---- phase 2: the Shows (pg 1) and Movies (pg 2) pages, built after Home's page is out. Everything Home's run made
   (seeds, taste, languages, exclusions, Home's rows) is read, not changed; the lists are this page's own (same cache
   and lane, 3 at a time). W only. ---- */
typedef struct {
  const RunCfg *c;
  RecSeedX *D;
  int nx;
  const RecTaste *taste;
  const RecLang *L;
  int nl;
  const int *ex;
  int nex;
  const RecCand *homePicks; /* Home's billboard: not repeated on a tab's billboard */
  int homeNb;
  const RecPrefs *P;
  const PB *home; /* Home's finished builder: its rows' defs */
  unsigned sig;
} KIn;
static int dumpOn(void) {
  static int v = -1;
  if (v < 0) {
    const char *e = getenv("SB_RECS_DUMP");
    v = e && atoi(e) > 0;
  }
  return v;
}
/* DEVELOPMENT AID (SB_RECS_DUMP=1): every row of a page with its first 5 card names */
static void page_dump(int pg) {
  pthread_mutex_lock(&mu);
  const Page *p = pgs[pg];
  if (!p) {
    fprintf(stderr, "[recs-dump] page %d: none\n", pg);
  } else {
    char line[600];
    size_t o = 0;
    for (int i = 0; i < p->h.nbill && i < 5; i++)
      o += (size_t)snprintf(line + o, sizeof line - o, "%s%s", i ? " | " : "", p->blob + p->cards[i].title);
    fprintf(stderr, "[recs-dump] page %d: %d rows, billboard %d: %s\n", pg, p->h.nrows, p->h.nbill, line);
    for (int r = 0; r < p->h.nrows; r++) {
      const PRow *w = &p->rows[r];
      o = 0;
      line[0] = 0;
      for (int q = 0; q < w->n && q < 5; q++)
        o +=
            (size_t)snprintf(line + o, sizeof line - o, "%s%s", q ? " | " : "", p->blob + p->cards[w->first + q].title);
      fprintf(stderr, "[recs-dump] p%d r%02d \"%s\" (%d): %s\n", pg, r + 1, p->blob + w->title, w->n, line);
    }
  }
  pthread_mutex_unlock(&mu);
}
static int row_on_home(const RecRowDef *d, const RecRowDef *home, int nh) {
  for (int i = 0; i < nh; i++)
    if (!strcmp(home[i].key, d->key) || (d->path[0] && !strcmp(home[i].path, d->path)))
      return 1;
  return 0;
}
/* the billboard is the first BILL picks, and it is drawn on the backdrop: titles without one (kept since posters alone
   are enough for a card) move behind the billboard's places, the rest keep their order */
static void bill_backdrops(RecCand *picks, int np) {
  int lim = np < BILL ? np : BILL;
  for (int i = 0; i < lim; i++) {
    if (picks[i].backdrop[0])
      continue;
    int j = i + 1;
    while (j < np && !picks[j].backdrop[0])
      j++;
    if (j >= np)
      break; /* (fewer titles with a backdrop than places: the billboard is shorter) */
    RecCand t = picks[j];
    memmove(&picks[i + 1], &picks[i], sizeof *picks * (size_t)(j - i));
    picks[i] = t;
  }
}
/* returns 1 when the page went out */
static int kind_page(const KIn *K, int pg) {
  const char kind = PG_KIND[pg];
  const RunCfg *c = K->c;
  const unsigned G = c->gen;
  const long long t0 = us_now();
  const int req0 = st.requests, maxDefs = c->lowMem ? 26 : 44;
  int lists = 0, ok = 0, nd = 0, nh = 0, np = 0, nb = 0, nex2 = 0, rows = 0, overlap = 0;
  const char *why = "cancelled";
  RecRowDef *sd = rs.defs, *defs = calloc((size_t)maxDefs, sizeof *defs), *hd = calloc(RECS_PAGE_MAX, sizeof *hd);
  RecCand **src = rs.rc, **rc = calloc((size_t)maxDefs, sizeof *rc), **fin = calloc((size_t)maxDefs, sizeof *fin);
  int *srn = rs.rn, *rn = calloc((size_t)maxDefs, sizeof *rn), sl = rs.listsOK;
  PB *spb = rs.pb, *pb = calloc(1, sizeof *pb);
  RecRowIn *in = calloc((size_t)maxDefs, sizeof *in);
  RecCand *picks = calloc(60, sizeof *picks);
  RecPage *pgb = calloc(1, sizeof *pgb);
  int *ex2 = malloc(sizeof(int) * (size_t)(K->nex + BILL + 1));
  const RecCand *ownP[RECS_MAX_SEEDS];
  int ownN[RECS_MAX_SEEDS], nseed = K->nx < RECS_MAX_SEEDS ? K->nx : RECS_MAX_SEEDS;
  for (int i = 0; i < nseed; i++) {
    ownP[i] = K->D[i].own;
    ownN[i] = K->D[i].nown;
  }
  if (!defs || !hd || !rc || !fin || !rn || !pb || !in || !picks || !pgb || !ex2) {
    why = "out of memory";
    goto out;
  }
  for (int r = 0; r < K->home->nr && nh < RECS_PAGE_MAX; r++)
    hd[nh++] = *K->home->r[r].def;
  RecPrefs P2 = *K->P;
  P2.kind = kind;
  P2.noAnime = c->noAnime;
  memcpy(ex2, K->ex, sizeof(int) * (size_t)K->nex);
  nex2 = K->nex;
  for (int i = 0; i < K->homeNb; i++)
    ex2[nex2++] = recs_key(K->homePicks[i].tmdb, K->homePicks[i].kind);
  P2.exclude = ex2;
  P2.nexclude = nex2;
  {
    RecRowCtx cx = { .region = c->region,
                     .today = c->today,
                     .langs = K->L,
                     .nlangs = K->nl,
                     .taste = K->taste,
                     .seeds = K->D,
                     .nseeds = K->nx,
                     .lowMem = c->lowMem,
                     .tr = tr_cb };
    i18n_lock();
    nd = recs_rows_build_kind(&cx, kind, hd, nh, defs, maxDefs);
    i18n_unlock();
  }
  rs.defs = defs;
  rs.rc = rc;
  rs.rn = rn;
  rs.listsOK = 0;
  {
    Req *rq = calloc((size_t)(nd ? nd : 1), sizeof *rq);
    int nr = 0, f;
    if (!rq) {
      why = "out of memory";
      goto out;
    }
    for (int d = 0; d < nd; d++)
      if (defs[d].path[0]) {
        rq[nr].path = defs[d].path;
        rq[nr].key = defs[d].key;
        rq[nr].maxAge = defs[d].maxAge;
        rs.slot[nr++] = d;
      }
    f = fetch(G, rq, nr, got_row, NULL, 0);
    lists = st.requests - req0;
    free(rq);
    if (!f)
      goto out;
    if (nr && !rs.listsOK) {
      why = "no list answered";
      goto out;
    }
  }
  for (int d = 0; d < nd; d++)
    if ((defs[d].flags & RECS_F_MULTI_SEASON) && !season_filter(G, rc[d], &rn[d], &P2))
      goto out;
  /* the lists of this kind's Because-you-watched rows feed Top picks; a thin history asks a taste list instead */
  int tpd = -1;
  for (int d = 0; d < nd; d++) {
    if (defs[d].family == RF_BYW && defs[d].seed >= 0 && defs[d].seed < K->nx) {
      K->D[defs[d].seed].own = rc[d];
      K->D[defs[d].seed].nown = rn[d];
    }
    if (defs[d].family == RF_PERSONAL && defs[d].path[0])
      tpd = d;
  }
  if (tpd >= 0)
    np = rc[tpd] ? recs_filter(rc[tpd], rn[tpd], &P2, picks, 60) : 0;
  else if (K->nx)
    np = recs_top_picks(K->D, K->nx, K->taste, &P2, 28, picks, 60);
  bill_backdrops(picks, np);
  for (int d = 0; d < nd; d++) {
    RecRowIn *r = &in[d];
    r->def = &defs[d];
    if (defs[d].family == RF_PERSONAL) {
      r->cards = picks + BILL;
      r->n = np > BILL ? (np - BILL < RECS_ROW_CARDS ? np - BILL : RECS_ROW_CARDS) : 0;
    } else if (defs[d].family == RF_BYW) {
      r->n = 0;
      r->cards = NULL;
      if (defs[d].seed >= 0 && defs[d].seed < K->nx && (fin[d] = malloc(sizeof(RecCand) * RECS_ROW_CARDS))) {
        r->cards = fin[d];
        r->n = recs_byw_rank(&K->D[defs[d].seed], &P2, rc[d], rn[d], fin[d], RECS_ROW_CARDS);
      }
    } else {
      r->cards = rc[d];
      r->n = rn[d] < RECS_ROW_CARDS ? rn[d] : RECS_ROW_CARDS;
    }
  }
  {
    int bill[BILL];
    nb = np < BILL ? np : BILL;
    for (int i = 0; i < nb; i++)
      bill[i] = recs_key(picks[i].tmdb, picks[i].kind);
    RecPageCtx pc = { .taste = K->taste,
                      .today = c->today,
                      .maxRows = c->lowMem ? 20 : 36,
                      .bill = bill,
                      .nbill = nb,
                      .exclude = K->ex,
                      .nexclude = K->nex,
                      .allowAdult = 0,
                      .minMovieAge = K->P->minMovieAge,
                      .langs = K->L,
                      .nlangs = K->nl,
                      .kind = kind,
                      .noAnime = c->noAnime };
    recs_page_build(&pc, in, nd, pgb);
  }
  rs.pb = pb;
  for (int i = 0; i < nb; i++)
    pb->c[pb->nc++].c = &picks[i];
  pb->nbill = nb;
  for (int r = 0; r < pgb->n && pb->nr < RECS_PAGE_MAX; r++) {
    const RecPageRow *pr = &pgb->rows[r];
    BRow *br = &pb->r[pb->nr++];
    br->def = in[pr->in].def;
    br->first = pb->nc;
    br->n = pr->n;
    for (int q = 0; q < pr->n; q++)
      pb->c[pb->nc++].c = &in[pr->in].cards[pr->idx[q]];
  }
  for (int k = 0; k < pb->nc; k++) {
    const IdRec *rec = id_find(ckey(pb->c[k].c->kind, pb->c[k].c->tmdb));
    if (rec) {
      pb->c[k].imdb = rec->num;
      pb->c[k].dig = (unsigned char)rec->dig;
    }
  }
  for (int wave = 0; wave < 4; wave++) {
    pb_wave();
    if (!rs.nneed)
      break;
    if (!ext_fetch(G, 0))
      goto out;
  }
  {
    int k = 0, bk = 0;
    for (int r = 0; r < pb->nr; r++)
      if (pb_known(pb, &pb->r[r]) >= SHOWN_MIN)
        pb->r[k++] = pb->r[r];
    pb->nr = k;
    for (int i = 0; i < pb->nbill; i++)
      bk += pb->c[i].imdb != 0;
    if (!pb->nr && !bk) {
      why = "no row with enough known titles";
      goto out;
    }
  }
  for (int r = 0; r < pb->nr; r++)
    overlap += row_on_home(pb->r[r].def, hd, nh);
  {
    Page *p = page_make(pb, kind_sig(K->sig, pg, c->noAnime));
    if (!p) {
      why = "out of memory";
      goto out;
    }
    if (gen_now() != G) {
      free(p);
      goto out;
    }
    rows = p->h.nrows;
    if (!page_publish(pg, p, st.tfail)) {
      why = "the old page kept";
      goto out;
    }
    ver_bump();
    ok = 1;
  }
  page_save_pg(pg);
  why = "";
out:
  SB_DEBUG_LOG("[recs] page %c: %d rows, %d lists asked, built in %lld ms%s%s\n", kind, rows, lists,
          (us_now() - t0) / 1000, why[0] ? ": " : "", why);
  if (ok && dumpOn()) {
    page_dump(pg);
    fprintf(stderr, "[recs-dump] page %c overlap with Home's rows: %d\n", kind, overlap);
  }
  for (int d = 0; d < maxDefs; d++) {
    if (rc)
      free(rc[d]);
    if (fin)
      free(fin[d]);
  }
  for (int i = 0; i < nseed; i++) {
    K->D[i].own = ownP[i];
    K->D[i].nown = ownN[i];
  }
  rs.defs = sd;
  rs.rc = src;
  rs.rn = srn;
  rs.pb = spb;
  rs.listsOK = sl;
  rs.nneed = 0;
  free(defs);
  free(hd);
  free(rc);
  free(fin);
  free(rn);
  free(pb);
  free(in);
  free(picks);
  free(pgb);
  free(ex2);
  return ok;
}

/* returns 1 when a page went out; the stats and the reason are logged once */
static int run(RunCfg *c) {
  unsigned G = c->gen;
  int ok = 0, ns = c->nseeds, nd = 0, nx = 0, nl = 0, np = 0, nb = 0, rows = 0, missing = 0, kb = 0, nex = 0;
  const char *why = "cancelled";
  long long w0 = us_now(), cpu0 = cpu_ms();
  memset(&st, 0, sizeof st);
  memset(&rs, 0, sizeof rs);
  rs.c = c;
  SB_DEBUG_LOG("[recs] run: %d seeds, region %s\n", ns, c->region);
  id_load();
  rs.X = calloc(RECS_MAX_SEEDS, sizeof *rs.X);
  rs.rb = calloc(RECS_MAX_SEEDS * RECS_LIST, sizeof(RecCand));
  rs.sb = calloc(RECS_MAX_SEEDS * RECS_LIST, sizeof(RecCand));
  RecSeedX *D = calloc(RECS_MAX_SEEDS, sizeof *D);
  RecTaste *taste = calloc(1, sizeof *taste);
  rs.defs = calloc(RECS_PAGE_IN, sizeof *rs.defs);
  rs.rc = calloc(RECS_PAGE_IN, sizeof *rs.rc);
  rs.rn = calloc(RECS_PAGE_IN, sizeof *rs.rn);
  rs.tmp = calloc(RECS_LIST, sizeof(RecCand));
  RecCand *picks = calloc(60, sizeof(RecCand));
  RecRowIn *in = calloc(RECS_PAGE_IN, sizeof *in);
  RecCand **fin = calloc(RECS_PAGE_IN, sizeof *fin);
  RecPage *pgb = calloc(1, sizeof *pgb);
  rs.pb = calloc(1, sizeof *rs.pb);
  rs.need = malloc(sizeof(Need) * PG_CARDS);
  int *ex = malloc(sizeof(int) * (size_t)(RECS_MAX_SEEDS + c->ndis + 1));
  RecLang L[RECS_MAX_LANGS];
  RecPrefs P;
  if (!rs.X || !rs.rb || !rs.sb || !D || !taste || !rs.defs || !rs.rc || !rs.rn || !rs.tmp || !picks || !in || !fin ||
      !pgb || !rs.pb || !rs.need || !ex) {
    why = "out of memory";
    goto out;
  }
  { /* 1. each seed's TMDB id: the table, else /find */
    Req rq[RECS_MAX_SEEDS];
    char keys[RECS_MAX_SEEDS][40], paths[RECS_MAX_SEEDS][80];
    int nr = 0;
    for (int i = 0; i < ns; i++) {
      const GSeed *g = &c->seeds[i];
      unsigned num;
      int dig;
      if (!tt_parse(g->imdb, &num, &dig))
        continue;
      if ((rs.stm[i] = id_tmdb_of(num, g->tk == 't')))
        continue;
      snprintf(paths[nr], sizeof paths[nr], "/find/%s?external_source=imdb_id", g->imdb);
      snprintf(keys[nr], sizeof keys[nr], "recs:find:%s", g->imdb);
      rq[nr].path = paths[nr];
      rq[nr].key = keys[nr];
      rq[nr].maxAge = 30 * 86400;
      rs.slot[nr++] = i;
    }
    if (nr && !fetch(G, rq, nr, got_find, NULL, 0))
      goto out;
    /* 2. their details (keywords, credits, recommendations, similar, external ids) */
    char dk[RECS_MAX_SEEDS][40], dp[RECS_MAX_SEEDS][160];
    nr = 0;
    for (int i = 0; i < ns; i++) {
      const GSeed *g = &c->seeds[i];
      if (!rs.stm[i])
        continue;
      snprintf(dp[nr], sizeof dp[nr], "/%s/%d?append_to_response=keywords,credits,recommendations,similar,external_ids",
               g->tk == 'm' ? "movie" : "tv", rs.stm[i]);
      snprintf(dk[nr], sizeof dk[nr], "recs:seed:%c%d", g->tk, rs.stm[i]);
      rq[nr].path = dp[nr];
      rq[nr].key = dk[nr];
      rq[nr].maxAge = RECS_AGE_SEED;
      rs.slot[nr++] = i;
    }
    if (nr && !fetch(G, rq, nr, got_seed, NULL, 0))
      goto out;
    for (int i = 0; i < ns; i++)
      if (rs.okS[i] && (!rs.X[i].year || rs.X[i].year >= 1930))
        D[nx++] = rs.X[i]; /* (the lists they point to stay where they are; a silent-era title in a library is a
                              curiosity or a test, and its rows would be nothing but 1890s shorts) */
    if (ns > 0 && nx == 0) {
      why = "no seed details";
      goto out;
    }
  }
  /* 3. taste, languages, candidate rows */
  recs_taste_build(D, nx, taste);
  nl = recs_langs_allowed(c->explicitL, c->regionL, c->audio, taste, L);
  if (c->secondL[0])
    nl = recs_langs_add_pick(L, nl, c->secondL, 0.6f); /* main on Automatic, a second one chosen */
  {
    RecRowCtx cx = { .region = c->region,
                     .today = c->today,
                     .langs = L,
                     .nlangs = nl,
                     .taste = taste,
                     .seeds = D,
                     .nseeds = nx,
                     .lowMem = c->lowMem,
                     .tr = tr_cb };
    i18n_lock();
    nd = recs_rows_build(&cx, rs.defs, RECS_PAGE_IN);
    i18n_unlock();
  }
  /* 4. every def with a path, 3 at a time (M), the disk cache first */
  {
    Req *rq = calloc((size_t)(nd ? nd : 1), sizeof *rq);
    int nr = 0, f;
    if (!rq) {
      why = "out of memory";
      goto out;
    }
    for (int d = 0; d < nd; d++)
      if (rs.defs[d].path[0]) {
        rq[nr].path = rs.defs[d].path;
        rq[nr].key = rs.defs[d].key;
        rq[nr].maxAge = rs.defs[d].maxAge;
        rs.slot[nr++] = d;
      }
    f = fetch(G, rq, nr, got_row, NULL, 0);
    free(rq);
    if (!f)
      goto out;
    if (nr && !rs.listsOK) {
      why = "no list answered";
      goto out;
    }
  }
  /* 5. each Because-you-watched row's own list feeds Top picks; Top picks (window 28: 8 billboard + the row); then the
   * rows themselves */
  for (int d = 0; d < nd; d++)
    if (rs.defs[d].family == RF_BYW && rs.defs[d].seed >= 0 && rs.defs[d].seed < nx) {
      D[rs.defs[d].seed].own = rs.rc[d];
      D[rs.defs[d].seed].nown = rs.rn[d];
    }
  for (int k = 0; k < nx; k++)
    ex[nex++] = recs_key(D[k].tmdb, D[k].kind);
  for (int k = 0; k < c->ndis; k++)
    ex[nex++] = c->dis[k];
  if (c->nseenTT || c->nseenTM) { /* every title seen that the id file can name, and the "tmdb:" ones: after the seeds
                                     and the dismissals, which the page builder must keep (it reads the first 4000) */
    int base = nex, *grown = realloc(ex, sizeof(int) * (size_t)(nex + c->nseenTM + idn + 1));
    if (grown) {
      ex = grown;
      for (int k = 0; k < c->nseenTM; k++)
        ex[nex++] = c->seenTM[k];
      for (int j = 0; c->nseenTT && j < idn; j++)
        if (bsearch(&idr[j].num, c->seenTT, (size_t)c->nseenTT, sizeof *c->seenTT, cmp_uint))
          ex[nex++] = recs_key((int)(idr[j].key >> 1), (idr[j].key & 1) ? 't' : 'm');
      if (nex > base)
        qsort(ex + base, (size_t)(nex - base), sizeof *ex, cmp_int); /* (a title the id file holds twice: once) */
      int m = base;
      for (int k = base; k < nex; k++)
        if (k == base || ex[k] != ex[m - 1])
          ex[m++] = ex[k];
      nex = m;
    }
  }
  memset(&P, 0, sizeof P);
  for (int l = 0; l < nl; l++) {
    P.langPick[P.nlangs] = L[l].pick;
    memcpy(P.langs[P.nlangs++], L[l].code, 4);
  }
  P.exclude = ex;
  P.nexclude = nex;
  P.today = c->today;
  P.minMovieAge = c->hideCinema ? 30 : 0;
  np = nx ? recs_top_picks(D, nx, taste, &P, 28, picks, 60) : 0;
  bill_backdrops(picks, np);
  for (int d = 0; d < nd; d++) {
    RecRowIn *r = &in[d];
    r->def = &rs.defs[d];
    if (rs.defs[d].family == RF_PERSONAL) {
      r->cards = picks + BILL;
      r->n = np > BILL ? (np - BILL < RECS_ROW_CARDS ? np - BILL : RECS_ROW_CARDS) : 0;
    } else if (rs.defs[d].family == RF_BYW) {
      r->n = 0;
      r->cards = NULL;
      if (rs.defs[d].seed >= 0 && rs.defs[d].seed < nx && (fin[d] = malloc(sizeof(RecCand) * RECS_ROW_CARDS))) {
        r->cards = fin[d];
        r->n = recs_byw_rank(&D[rs.defs[d].seed], &P, rs.rc[d], rs.rn[d], fin[d], RECS_ROW_CARDS);
      }
    } else {
      r->cards = rs.rc[d];
      r->n = rs.rn[d] < RECS_ROW_CARDS ? rs.rn[d] : RECS_ROW_CARDS;
    }
  }
  /* 6. the page: rows chosen and ordered by the builder, then the working copy with the ids we already have */
  {
    int bill[BILL];
    nb = np < BILL ? np : BILL;
    for (int i = 0; i < nb; i++)
      bill[i] = recs_key(picks[i].tmdb, picks[i].kind);
    RecPageCtx pc = { .taste = taste,
                      .today = c->today,
                      .maxRows = c->lowMem ? 20 : 36,
                      .bill = bill,
                      .nbill = nb,
                      .exclude = ex,
                      .nexclude = nex,
                      .allowAdult = 0,
                      .minMovieAge = P.minMovieAge,
                      .langs = L,
                      .nlangs = nl };
    recs_page_build(&pc, in, nd, pgb);
  }
  {
    PB *b = rs.pb;
    for (int i = 0; i < nb; i++)
      b->c[b->nc++].c = &picks[i];
    b->nbill = nb;
    for (int r = 0; r < pgb->n && b->nr < RECS_PAGE_MAX; r++) {
      const RecPageRow *pr = &pgb->rows[r];
      BRow *br = &b->r[b->nr++];
      br->def = in[pr->in].def;
      br->first = b->nc;
      br->n = pr->n;
      for (int q = 0; q < pr->n; q++)
        b->c[b->nc++].c = &in[pr->in].cards[pr->idx[q]];
    }
    for (int k = 0; k < b->nc; k++) {
      const IdRec *rec = id_find(ckey(b->c[k].c->kind, b->c[k].c->tmdb));
      if (rec) {
        b->c[k].imdb = rec->num;
        b->c[k].dig = (unsigned char)rec->dig;
      }
    }
  }
  /* 7. IMDb ids, pass 1: the billboard and the first 8 cards of every row; a title with none is replaced by the next
   * card; a row that cannot reach 8 is dropped */
  for (int wave = 0; wave < 4; wave++) {
    pb_wave();
    if (!rs.nneed)
      break;
    if (!ext_fetch(G, 0))
      goto out;
  }
  {
    PB *b = rs.pb;
    int k = 0, bk = 0;
    for (int r = 0; r < b->nr; r++)
      if (pb_known(b, &b->r[r]) >= SHOWN_MIN)
        b->r[k++] = b->r[r];
    b->nr = k;
    for (int i = 0; i < b->nbill; i++)
      bk += b->c[i].imdb != 0;
    if (!b->nr && !bk) {
      why = "no row with enough known titles";
      goto out;
    }
  }
  {
    Page *pg = page_make(rs.pb, c->sig);
    if (!pg) {
      why = "out of memory";
      goto out;
    }
    if (gen_now() != G) {
      free(pg);
      goto out;
    }
    kb = (int)((sizeof(Page) + page_bytes(pg) + 2 * (size_t)pg->ixn + 1023) / 1024);
    rows = pg->h.nrows;
    if (page_publish(0, pg, st.tfail)) {
      ver_bump();
      ok = 1;
    } /* (the old Home page kept: the run goes on, the Shows and Movies pages get the same check) */
  }
  id_save();
  if (ok)
    page_save_pg(0);
  if (dumpOn())
    page_dump(0);
  /* phase 2: the Shows and Movies pages (own lists, same 3-at-a-time lane, mostly cached) */
  {
    KIn ki = { c, D, nx, taste, L, nl, ex, nex, picks, nb, &P, rs.pb, c->sig };
    for (int pg = 1; pg <= 2 && gen_now() == G; pg++)
      kind_page(&ki, pg);
    if (gen_now() != G)
      goto out;
  }
  /* 8. pass 2, quietly and without a version bump: the rest of the ids, 2 at a time and only while nobody is pressing
   * keys */
  rs.pageMode = 1;
  rs.nneed = 0;
  __atomic_store_n(&wquiet, 1, __ATOMIC_RELEASE);
  pthread_mutex_lock(&mu);
  for (int pg = 0; pg < NPG; pg++)
    for (int k = 0; pgs[pg] && k < pgs[pg]->h.ncards; k++) {
      const PCard *pc = &pgs[pg]->cards[k];
      if (!pc->imdb && !(pc->flags & CF_NOID) && rs.nneed < PG_CARDS)
        need_add(pc->kind ? 't' : 'm', pc->tmdb);
    }
  pthread_mutex_unlock(&mu);
  if (rs.nneed)
    ext_fetch(G, 1);
  pthread_mutex_lock(&mu);
  for (int pg = 0; pg < NPG; pg++)
    for (int k = 0; pgs[pg] && k < pgs[pg]->h.ncards; k++)
      missing += pgs[pg]->cards[k].imdb == 0 && !(pgs[pg]->cards[k].flags & CF_NOID);
  pthread_mutex_unlock(&mu);
  page_save_cur();
  id_save();
  why = "";
out:
  if (st.netfail >= 6)
    why = "network unreachable";
  fprintf(
      stderr,
      "[recs] %s: seeds %d, candidate rows %d, rows on page %d, requests %d, cached %d, failed %d (unanswered %d), ids missing %d, page %d KB, worker %lld ms cpu / %lld ms wall%s%s\n",
      ok ? "ready" : "kept the old page", nx, nd, rows, st.requests, st.cached, st.fails, st.tfail, missing, kb,
      cpu_ms() - cpu0,
      (us_now() - w0) / 1000, why[0] ? ": " : "", why);
  for (int d = 0; d < RECS_PAGE_IN; d++) {
    if (rs.rc)
      free(rs.rc[d]);
    if (fin)
      free(fin[d]);
  }
  free(rs.X);
  free(rs.rb);
  free(rs.sb);
  free(D);
  free(taste);
  free(rs.defs);
  free(rs.rc);
  free(rs.rn);
  free(rs.tmp);
  free(picks);
  free(in);
  free(fin);
  free(pgb);
  free(rs.pb);
  free(rs.need);
  free(ex);
  id_save();
  id_free();
  memset(&rs, 0, sizeof rs);
  return ok;
}

/* ---- the other jobs W gets ---- */
typedef struct {
  IdRec *r;
  int n;
} Mig;
static void page_loaded(Page *p, int pg);
static void do_load(const Msg *m) {
  Page *kp[NPG] = { 0 };
  for (int pg = 1; pg < NPG_SAVED; pg++)
    kp[pg] = page_load(pg, kind_sig(m->gen, pg, m->status), m->tag);
  Page *p = page_load(0, m->gen, m->tag);
  if (m->gen != __atomic_load_n(&loadWant, __ATOMIC_ACQUIRE)) {
    free(p);
    for (int pg = 1; pg < NPG_SAVED; pg++)
      free(kp[pg]);
    return;
  }
  kp[0] = p;
  for (int pg = 0; pg < NPG_SAVED; pg++)
    if (kp[pg])
      page_loaded(kp[pg], pg);
  __atomic_store_n(&loadState, p ? 2 : 1, __ATOMIC_RELEASE);
}
static void page_loaded(Page *p, int pg) {
  {
    id_load();
    for (int k = 0; k < p->h.ncards; k++) {
      PCard *c = &p->cards[k];
      if (!c->imdb && !(c->flags & CF_NOID)) {
        const IdRec *r = id_find(ckey(c->kind ? 't' : 'm', c->tmdb));
        if (r) {
          c->imdb = r->num;
          c->dig = (unsigned char)r->dig;
        }
      }
      if (c->imdb)
        page_ix_add(p, k);
    }
    id_free();
    pthread_mutex_lock(&mu);
    Page *old = pgs[pg];
    pgs[pg] = p;
    pgAt[pg] = (long)p->h.at;
    pthread_mutex_unlock(&mu);
    free(old);
    ver_bump();
  }
}
static void do_mig(Mig *g) {
  id_load();
  for (int i = 0; i < g->n; i++)
    id_add(g->r[i].key, g->r[i].num, g->r[i].dig);
  id_save();
  id_free();
  free(g->r);
  free(g);
}
static void *worker_main(void *a) {
  plat_thread_background(10);
  (void)a;
  for (;;) {
    Msg *m = msg_take();
    switch (m->type) {
    case MG_LOAD:
      do_load(m);
      break;
    case MG_DROP: {
      pthread_mutex_lock(&mu);
      Page *old[NPG];
      for (int i = 0; i < NPG; i++) {
        old[i] = pgs[i];
        pgs[i] = NULL;
        pgAt[i] = 0;
      }
      pgOther = 0;
      pthread_mutex_unlock(&mu);
      for (int i = 0; i < NPG; i++)
        free(old[i]);
      ver_bump();
      break;
    }
    case MG_RUN: {
      RunCfg *c = m->p;
      int ok = c->gen == gen_now() ? run(c) : 0;
      __atomic_store_n(&wlastOk, ok, __ATOMIC_RELEASE);
      free(c->dis);
      free(c->seenTT);
      free(c->seenTM);
      free(c);
      __atomic_store_n(&wquiet, 0, __ATOMIC_RELEASE);
      __atomic_store_n(&wbusy, 0, __ATOMIC_RELEASE);
      break;
    }
    case MG_SAVE:
      page_save_cur();
      break;
    case MG_MIG:
      do_mig(m->p);
      break;
    default:
      break; /* a late answer of a run that is over, or a wake-up */
    }
    msg_free(m);
  }
  return NULL;
}

/* =====================================================================================================
   M: the requests W asks for, gathering the seeds, the old id map, the tick
   ===================================================================================================== */
static int inflight, inflightLow;
typedef struct {
  unsigned gen;
  int tag, low;
} RCtx;
static void on_resp(int status, const unsigned char *body, size_t len, void *ud) {
  RCtx *c = ud;
  inflight--;
  inflightLow -= c->low;
  if (c->gen == gen_now()) {
    Msg *m = calloc(1, sizeof *m); /* (the body is freed after this returns: a copy goes to W, which parses it) */
    if (m) {
      m->type = MG_RESP;
      m->gen = c->gen;
      m->tag = c->tag;
      m->status = status;
      if (status == 200 && body) {
        m->body = malloc(len + 1);
        if (m->body) {
          memcpy(m->body, body, len);
          m->body[len] = 0;
          m->len = len;
        } else
          m->status = 0;
      }
      msg_post(m);
    }
  }
  free(c);
}
static void pump_wants(void) {
  while (inflight < INFLIGHT) {
    int idle = app_idle() >= 0.5f;
    Want *w = NULL;
    pthread_mutex_lock(&mu);
    for (Want **pp = &wH; *pp;) {
      Want *x = *pp;
      if (x->gen != gen) {
        *pp = x->next;
        free(x);
        continue;
      }
      if (x->low && (inflightLow >= 2 || !idle)) {
        pp = &x->next;
        continue;
      } /* the quiet lookups wait for a moment nobody is pressing keys */
      *pp = x->next;
      w = x;
      break;
    }
    pthread_mutex_unlock(&mu);
    if (!w)
      return;
    RCtx *c = malloc(sizeof *c);
    if (!c) {
      free(w);
      return;
    }
    c->gen = w->gen;
    c->tag = w->tag;
    c->low = w->low;
    inflight++;
    inflightLow += c->low;
    if (!tmdb_request(w->path, on_resp, c))
      on_resp(0, NULL, 0, c);
    free(w);
  }
}
/* the library's strongest seeds, in slices of SLICE_US (a big library is hundreds of entries). If the library or the
   store changes under the walk it starts again (the walk holds a pointer into the library) */
static GSeed gAll[RECS_MAX_SEEDS];
static double gW[RECS_MAX_SEEDS]; /* their weights, for the walk (the run sorts gAll) */
static cJSON *gIt;
static int gN, gRestart;
static unsigned gLib, gSer, curSig;
static int cmp_seed(const void *a, const void *b) {
  double x = ((const GSeed *)a)->w, y = ((const GSeed *)b)->w;
  return x < y ? 1 : x > y ? -1 : 0;
}
/* the stretches in which "Pause history" was on: their titles are left out for good, not only while it is on */
static void pause_note(void) {
  int on = recs_paused();
  if (!on && !store_node("recsPauses"))
    return;
  cJSON *l = store_branch("recsPauses", 1);
  time_t t = time(NULL);
  struct tm g;
  char now[32];
  gmtime_r(&t, &g);
  strftime(now, sizeof now, "%Y-%m-%dT%H:%M:%S.000Z", &g);
  cJSON *kept = l && recs_pause_note(l, on, now) ? cJSON_Duplicate(l, 1) : NULL;
  if (kept)
    store_set_node("recsPauses", kept); /* (saved now, as the switch is) */
}
static void gather_begin(void) {
  const cJSON *l = lib_all();
  gIt = l ? l->child : NULL;
  gN = 0;
  gLib = lib_version();
  gSer = store_serial();
}
static void run_post(void) {
  qsort(gAll, (size_t)gN, sizeof gAll[0], cmp_seed);
  RunCfg *c = calloc(1, sizeof *c);
  if (!c)
    return;
  c->gen = gen_now();
  c->sig = curSig;
  c->today = today_days();
  snprintf(c->region, sizeof c->region, "%.7s", recs_region());
  chosen_langs(c->explicitL, sizeof c->explicitL);
  if (!c->explicitL[0])
    snprintf(c->secondL, sizeof c->secondL, "%.3s", store_get("recsLang2", ""));
  snprintf(c->regionL, sizeof c->regionL, "%.47s", region_langs(c->region));
  audio_code(c->audio);
  c->hideCinema = recs_hide_cinema();
  c->noAnime = recs_no_anime();
  {
    int mb = plat_mem_total_mb();
    c->lowMem = mb > 0 && mb <= 1200;
  }
  c->nseeds = gN;
  memcpy(c->seeds, gAll, sizeof(GSeed) * (size_t)c->nseeds);
  const cJSON *dm = store_node("recsDismissed"), *d;
  int n = cJSON_IsArray(dm) ? cJSON_GetArraySize(dm) : 0, skip = n > 600 ? n - 600 : 0;
  c->dis = malloc(sizeof(int) * (size_t)(n + 1));
  if (c->dis)
    cJSON_ArrayForEach(d, dm) {
      if (skip > 0) {
        skip--;
        continue;
      }
      if (cJSON_IsNumber(d))
        c->dis[c->ndis++] = d->valueint;
    }
  if (seenCur.ntt && (c->seenTT = malloc(sizeof *c->seenTT * (size_t)seenCur.ntt))) {
    memcpy(c->seenTT, seenCur.tt, sizeof *c->seenTT * (size_t)seenCur.ntt);
    c->nseenTT = seenCur.ntt;
  }
  if (seenCur.ntm && (c->seenTM = malloc(sizeof *c->seenTM * (size_t)seenCur.ntm))) {
    memcpy(c->seenTM, seenCur.tm, sizeof *c->seenTM * (size_t)seenCur.ntm);
    c->nseenTM = seenCur.ntm;
  }
  __atomic_store_n(&wbusy, 1, __ATOMIC_RELEASE);
  msg_post_type(MG_RUN, c);
}
/* 1 when the walk is finished and the run has been handed to W, -1 to give up for now */
static int gather_step(double now, double *startAt) {
  if (lib_version() != gLib || store_serial() != gSer) {
    if (++gRestart > 3) {
      gRestart = 0;
      *startAt = now + 30;
      return -1;
    }
    gather_begin();
    return 0;
  }
  long long t0 = us_now();
  long today = today_days();
  int k = 0;
  while (gIt) {
    const cJSON *it = gIt;
    gIt = gIt->next;
    const char *id = rjs(it, "_id"), *ty = rjs(it, "type");
    if (!strncmp(id, "tt", 2) && (!strcmp(ty, "movie") || !strcmp(ty, "series")) && strlen(id) < sizeof gAll[0].imdb) {
      const cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
      double dur = rjn(s, "duration"), off = rjn(s, "timeOffset"), overall = rjn(s, "overallTimeWatched");
      int marked = rjn(s, "flaggedWatched") > 0 || rjn(s, "timesWatched") > 0, series = !strcmp(ty, "series");
      double frac = marked ? 1 : dur > 0 ? off / dur : 0;
      int eps = series && dur > 0 ? (int)(overall / dur) : 0;
      const char *lw = rjs(s, "lastWatched");
      if (!lw[0])
        lw = rjs(it, "_mtime");
      long d = recs_days(lw);
      double age = d ? (double)(today - d) : 365;
      double w = recs_pause_in(store_node("recsPauses"), lw) /* (watched while the history was paused) */
                     ? 0
                     : recs_seed_weight(age, frac, marked, series, eps);
      int at = w > 0.001 ? recs_seed_slot(gW, gN, w) : -1;
      if (at >= 0) {
        GSeed *x = &gAll[at];
        if (at == gN)
          gN++;
        gW[at] = w;
        memset(x, 0, sizeof *x);
        snprintf(x->imdb, sizeof x->imdb, "%s", id);
        x->tk = series ? 't' : 'm';
        x->w = w;
        x->age = age;
        x->tried = recs_tried(frac, marked, series);
      }
    }
    if ((++k & 7) == 0 && us_now() - t0 > SLICE_US)
      return 0;
  }
  gRestart = 0;
  run_post();
  return 1;
}
/* the old `recsIds` node of the store, moved into the id file: taken apart a few entries per tick (each is detached and
   freed, so the store keeps shrinking and its last flush is small), then handed to W in one piece */
static int migState;
static cJSON *migNode;
static IdRec *migBuf;
static int migN, migCap;
static void mig_step(void) {
  if (migState == 0) {
    cJSON *n = store_node("recsIds");
    if (!cJSON_IsObject(n)) {
      migState = 2;
      return;
    }
    migNode = n;
    migState = 1;
  }
  long long t0 = us_now();
  int k = 0;
  cJSON *c;
  while ((c = migNode->child)) {
    cJSON_DetachItemViaPointer(migNode, c);
    if (cJSON_IsString(c) && c->valuestring && c->string && (c->string[0] == 'm' || c->string[0] == 't')) {
      unsigned num;
      int dig; /* "m123": "tt0816692" (the objects keyed by tt carry nothing new) */
      if (tt_parse(c->valuestring, &num, &dig) && atoi(c->string + 1) > 0) {
        if (migN == migCap) {
          int nc = migCap ? migCap * 2 : 1024;
          IdRec *nb = realloc(migBuf, sizeof *nb * (size_t)nc);
          if (!nb) {
            cJSON_Delete(c);
            continue;
          }
          migBuf = nb;
          migCap = nc;
        }
        migBuf[migN].key = ckey(c->string[0], atoi(c->string + 1));
        migBuf[migN].num = num;
        migBuf[migN].dig = (unsigned char)dig;
        migN++;
      }
    }
    cJSON_Delete(c);
    if ((++k & 15) == 0 && us_now() - t0 > SLICE_US)
      return;
  }
  store_remove("recsIds");
  migState = 2;
  if (migN) {
    Mig *g = malloc(sizeof *g);
    if (g) {
      g->r = migBuf;
      g->n = migN;
      msg_post_type(MG_MIG, g);
    } else
      free(migBuf);
  } else
    free(migBuf);
  migBuf = NULL;
  migN = migCap = 0;
}

static int phase, loaded, force;
static double startAt, libAt, loadT0;
static unsigned libSeen; /* phase: 0 idle, 1 gathering seeds, 2 W has the run */
static void worker_start(void) {
  if (workerOn)
    return;
  pthread_t t;
  if (!sb_thread_start(&t, worker_main, NULL)) {
    pthread_detach(t);
    workerOn = 1;
  }
}
void recs_refresh(void) {
  force = 1;
  startAt = app_now();
  if (phase == 2)
    cancel_run();
  else
    phase = 0;
}
int recs_region_count(void) {
  return NREG;
}
const char *recs_region_code(int i) {
  return i >= 0 && i < NREG ? REGIONS[i].cc : "";
}
void recs_status(char *out, size_t cap) {
  if (!tmdb_has_key()) {
    snprintf(out, cap, "%s", T("Needs a TMDB key: add it below"));
    return;
  }
  if (!recs_on()) {
    snprintf(out, cap, "%s", T("Off: Home shows your addons' rows only"));
    return;
  }
  if (net_host_blocked() == 2) {
    snprintf(out, cap, "%s",
             form_touch() ? T("TMDB can't be reached on this network (your provider may block it). Set Private DNS to "
                              "dns.google in the device's network settings")
                          : T("TMDB can't be reached on this network (your provider may block it). Set Private DNS to "
                              "dns.google in the TV's network settings"));
    return;
  }
  if (phase == 1 || (phase == 2 && !__atomic_load_n(&wquiet, __ATOMIC_ACQUIRE))) {
    snprintf(out, cap, "%s", T("On. Getting your picks from TMDB..."));
    return;
  }
  int picks = 0;
  long at = 0;
  pthread_mutex_lock(&mu);
  if (pgs[0]) {
    Page *cur = pgs[0];
    at = pgAt[0];
    for (int i = 0; i < cur->h.nbill; i++)
      picks += shows(&cur->cards[i]);
    if (cur->h.nrows) {
      const PRow *r = &cur->rows[0];
      for (int q = 0; q < r->n; q++)
        picks += shows(&cur->cards[r->first + q]);
    }
  }
  pthread_mutex_unlock(&mu);
  if (!picks) {
    snprintf(out, cap, "%s", T("On. Watch something and your picks appear on Home"));
    return;
  }
  /* whole sentences, counted ones with their plural forms, so a language can order and decline them as it needs */
  char first[200];
  snprintf(first, sizeof first, "%s", picks == 1 ? T("On. 1 pick on Home") : Tn("On. {n} picks on Home", picks));
  long mins = at ? (long)(time(NULL) - at) / 60 : -1;
  if (mins < 0) {
    snprintf(out, cap, "%s", first);
    return;
  }
  const char *when = mins < 60 ? Tn("{n} min ago", mins) : Tn("{n} h ago", mins / 60);
  snprintf(out, cap, "%s", T2("{picks}, {when}", "picks", first, "when", when));
}
static unsigned sigSer;
static char sigNow[200];
void recs_account_changed(void) {
  if (phase == 2)
    cancel_run();
  phase = 0;
  force = 0;
  libAt = 0;
  loaded = 0;
  __atomic_store_n(&loadState, 0, __ATOMIC_RELEASE);
  sigSer = store_serial();
  curSig = settings_sig(sigNow, sizeof sigNow);
  __atomic_store_n(&loadWant, curSig, __ATOMIC_RELEASE);
  page_file_set(); /* the new profile's own page is read in the next tick: not a change of settings */
  seen_reset();
  if (workerOn) {
    pthread_mutex_lock(&mu);
    pgOther = 1;
    pthread_mutex_unlock(&mu);
    msg_post_type(MG_DROP, NULL);
  }
}
void recs_tick(void) {
  {
    static int mig;
    if (!mig) {
      mig = 1;
      recs_langs_migrate();
    }
  }
  {
    if (store_serial() != sigSer) {
      pause_note();
      sigSer = store_serial();
      char s2[200];
      unsigned h = settings_sig(s2, sizeof s2);
      if (sigNow[0] && strcmp(s2, sigNow))
        recs_refresh();
      snprintf(sigNow, sizeof sigNow, "%s", s2);
      curSig = h;
    }
  } /* a setting changed (Settings writes the store): ask again */
  double now = app_now();
  if (workerOn)
    pump_wants();
  if (migState != 2 && app_splash_done && app_idle() >= 0.5f) {
    worker_start();
    if (workerOn)
      mig_step();
  }
  int on = recs_on() && tmdb_has_key();
  {
    pthread_mutex_lock(&mu);
    int was = shown, has = pgs[0] || pgs[1] || pgs[2];
    shown = on;
    pthread_mutex_unlock(&mu);
    if (was != on && has)
      ver_bump();
  } /* off: Home loses the rows, the page stays in memory */
  if (phase == 2 && !__atomic_load_n(&wbusy, __ATOMIC_ACQUIRE)) {
    phase = 0;
    if (!force) {
      int shaky = 0;
      pthread_mutex_lock(&mu);
      for (int pg = 0; pg < NPG_SAVED; pg++)
        shaky |= pgs[pg] && (pgs[pg]->h.ver & PG_SHAKY);
      pthread_mutex_unlock(&mu);
      static int failed; /* runs in a row that gave nothing: the first are asked again soon (the network came late) */
      int ok = __atomic_load_n(&wlastOk, __ATOMIC_ACQUIRE);
      failed = ok ? 0 : failed + 1;
      startAt = now + (ok && !shaky ? RESULT_AGE : failed == 1 ? 30 : failed == 2 ? 60 : 300);
    }
  }
  if (!on) {
    if (phase == 2)
      cancel_run();
    else
      phase = 0;
    return;
  }
  seen_step();
  if (!loaded) {
    worker_start();
    if (!workerOn)
      return;
    loaded = 1;
    loadT0 = now;
    startAt = now + 4;
    libSeen = lib_version();
    Msg *m = calloc(1, sizeof *m);
    if (m) {
      m->type = MG_LOAD;
      m->gen = curSig;
      m->tag = RESULT_AGE * 4;
      m->status = recs_no_anime();
      page_file_set();
      __atomic_store_n(&loadWant, curSig, __ATOMIC_RELEASE);
      msg_post(m);
    } else
      loadState = 1;
  } /* the saved page: read by W, no parse here */
  if (loaded == 1 && __atomic_load_n(&loadState, __ATOMIC_ACQUIRE)) {
    loaded = 2;
    if (loadState == 2 && !force && startAt < loadT0 + 20)
      startAt = loadT0 + 20;
  } /* a saved page: asking again waits for Home */
  if (!recs_paused() && lib_version() != libSeen) {
    libSeen = lib_version();
    libAt = now + 30;
  } /* watched something: again in 30 s (one change, not each progress save) */
  if (libAt && now >= libAt && (phase != 2 || __atomic_load_n(&wquiet, __ATOMIC_ACQUIRE))) {
    libAt = 0;
    force = 1;
    startAt = now;
    if (phase == 2)
      cancel_run();
    else
      phase = 0;
  }
  if (phase == 0) {
    if (now < startAt || !app_splash_done || app_idle() < 0.5f || loaded < 2 || migState != 2)
      return;
    pthread_mutex_lock(&mu);
    int fresh = 1;
    for (int pg = 0; pg < NPG_SAVED; pg++)
      fresh &= !page_stale(pg); /* (a shaky page is not fresh: see page_publish) */
    pthread_mutex_unlock(&mu);
    if (!force && fresh) {
      startAt = now + 600;
      return;
    } /* fresh enough */
    gather_begin();
    phase = 1;
  }
  if (phase == 1) {
    int r = gather_step(now, &startAt);
    if (r < 0)
      phase = 0;
    else if (r > 0) {
      phase = 2;
      force = 0;
      __atomic_store_n(&wquiet, 0, __ATOMIC_RELEASE);
    }
  }
}
