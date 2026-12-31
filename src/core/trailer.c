#include "core/trailer.h"
#include "core/debuglog.h"
#include "core/net.h"
#include "core/json.h"
#include "core/audiolang.h"
#include "core/i18n.h"
#include "core/store.h"
#include "core/tmdb.h"
#include "core/trailerloc.h"
#include "core/trailer_youtube.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* YouTube extraction is dead in waves (every Piped mirror answers "Sign in to confirm you're not a bot",
   Innertube wants tokens), while IMDb hosts its own trailers on its CDN and every title shown already has an
   IMDb id: IMDb first, YouTube only as the fallback. IMDb's signed URLs live about two days. */
#define IMDB_GQL "https://api.graphql.imdb.com/"
#define YT_VER "20.10.38"
#define YT_UA "com.google.android.youtube/" YT_VER " (Linux; U; Android 14)"
#define WEB_UA "Mozilla/5.0 (Web0S; Linux) StremioOrigin"
static const char *PIPED[] = { "https://api.piped.private.coffee", "https://pipedapi.kavin.rocks",
                               "https://pipedapi.ducks.party", "https://pipedapi.reallyaweso.me",
                               "https://pipedapi.adminforge.de" };
#define NPIPED 5
static int pipedGood = -1;
static double pipedBad[NPIPED]; /* the mirror that worked last; failures cool down 3 min */
static int noImdb = -1; /* SB_TRAILER_NOIMDB=1: tests the YouTube fallback */

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
static void cpy(char *d, size_t cap, const char *s) {
  snprintf(d, cap, "%s", s ? s : "");
}

/* ---- small caches: a key, when, and a JSON value (owned) ------------------------------------- */
#define MEMO_N 24
typedef struct {
  char key[96];
  double at;
  cJSON *v;
} Memo;
static Memo imdbCache[MEMO_N], imdbFail[MEMO_N], ytCache[MEMO_N], ytFail[MEMO_N], ytCap[MEMO_N], cineYt[MEMO_N],
    trCache[MEMO_N],
    locCache[MEMO_N]; /* locCache: "tt…|es" -> [{key, name}] TMDB's trailers in that language, best first */
static cJSON *memo_get(Memo *m, const char *key, double maxAge) {
  double t = now_s();
  for (int i = 0; i < MEMO_N; i++)
    if (m[i].v && !strcmp(m[i].key, key))
      return t - m[i].at < maxAge ? m[i].v : NULL;
  return NULL;
}
static void memo_put(Memo *m, const char *key, cJSON *v) {
  int k = -1;
  for (int i = 0; i < MEMO_N && k < 0; i++)
    if (m[i].v && !strcmp(m[i].key, key))
      k = i;
  for (int i = 0; i < MEMO_N && k < 0; i++)
    if (!m[i].v)
      k = i;
  if (k < 0) {
    k = 0;
    for (int i = 1; i < MEMO_N; i++)
      if (m[i].at < m[k].at)
        k = i;
  }
  cJSON_Delete(m[k].v);
  cpy(m[k].key, sizeof m[k].key, key);
  m[k].at = now_s();
  m[k].v = v;
}
static void memo_del(Memo *m, const char *key) {
  for (int i = 0; i < MEMO_N; i++)
    if (m[i].v && !strcmp(m[i].key, key)) {
      cJSON_Delete(m[i].v);
      m[i].v = NULL;
    }
}

/* ---- languages --------------------------------------------------------------------------------- */
static const char *LANGS[][2] = {
  { "eng", "English" },        { "spa", "Spanish" },   { "fre", "French" },    { "fra", "French" },
  { "ger", "German" },         { "deu", "German" },    { "ita", "Italian" },   { "por", "Portuguese" },
  { "rus", "Russian" },        { "ara", "Arabic" },    { "dut", "Dutch" },     { "nld", "Dutch" },
  { "pol", "Polish" },         { "tur", "Turkish" },   { "swe", "Swedish" },   { "rum", "Romanian" },
  { "ron", "Romanian" },       { "gre", "Greek" },     { "heb", "Hebrew" },    { "hin", "Hindi" },
  { "kor", "Korean" },         { "jpn", "Japanese" },  { "chi", "Chinese" },   { "zho", "Chinese" },
  { "cze", "Czech" },          { "dan", "Danish" },    { "fin", "Finnish" },   { "nor", "Norwegian" },
  { "hun", "Hungarian" },      { "bul", "Bulgarian" }, { "ukr", "Ukrainian" }, { "srp", "Serbian" },
  { "hrv", "Croatian" },       { "slo", "Slovak" },    { "slv", "Slovenian" }, { "spl", "Spanish (LA)" },
  { "pob", "Portuguese (BR)" }
};
static int lower(int c) {
  return c >= 'A' && c <= 'Z' ? c + 32 : c;
}
/* a caption's language: the "/en-US-…" part of its URL, else its display name, else English */
static void guess_lang(const char *name, const char *url, char *out) {
  static const char *two[][2] = { { "en", "eng" }, { "es", "spa" }, { "fr", "fre" }, { "de", "ger" }, { "it", "ita" },
                                  { "pt", "por" }, { "ru", "rus" }, { "ar", "ara" }, { "nl", "dut" }, { "pl", "pol" },
                                  { "tr", "tur" }, { "sv", "swe" }, { "ro", "rum" }, { "el", "gre" }, { "he", "heb" },
                                  { "hi", "hin" }, { "ko", "kor" }, { "ja", "jpn" }, { "zh", "chi" } };
  for (const char *p = url ? strchr(url, '/') : NULL; p; p = strchr(p + 1, '/')) {
    int n = 0;
    while (n < 3 && lower(p[1 + n]) >= 'a' && lower(p[1 + n]) <= 'z')
      n++;
    for (int k = n; k >= 2; k--) {
      char c = p[1 + k];
      if (c != '-' && c != '_')
        continue;
      char code[4] = { 0 };
      for (int i = 0; i < k; i++)
        code[i] = (char)lower(p[1 + i]);
      for (size_t i = 0; i < sizeof two / sizeof two[0]; i++)
        if (!strcmp(code, two[i][0])) {
          strcpy(out, two[i][1]);
          return;
        }
      if (k == 3) {
        strcpy(out, code);
        return;
      }
      goto byname;
    } /* the first match decides, as the pattern would */
  }
byname:
  for (size_t i = 0; name && i < sizeof LANGS / sizeof LANGS[0]; i++)
    if (!strcasecmp(name, LANGS[i][1])) {
      strcpy(out, LANGS[i][0]);
      return;
    }
  strcpy(out, "eng");
}

static int valid_tt(const char *s, int minD, int maxD) {
  if (!s || s[0] != 't' || s[1] != 't')
    return 0;
  int n = 0;
  for (const char *p = s + 2; *p; p++, n++)
    if (*p < '0' || *p > '9')
      return 0;
  return n >= minD && n <= maxD;
}
static int is_yt_host(const char *url) {
  const char *h = strstr(url, "://");
  if (!h)
    return 0;
  h += 3;
  const char *e = h + strcspn(h, "/:?#");
  size_t n = (size_t)(e - h);
  static const char *d[] = { "youtube.com", "googlevideo.com", "ytimg.com" };
  for (int i = 0; i < 3; i++) {
    size_t l = strlen(d[i]);
    if (n >= l && !strncasecmp(e - l, d[i], l) && (n == l || e[-(long)l - 1] == '.'))
      return 1;
  }
  return 0;
}

/* ---- jobs: one trailer_find each; they live while any request or timer still points at them ---- */
typedef struct Job {
  unsigned tok;
  int lq, cancelled, sent, refs;
  char imdb[24], type[16], key[200], fallbackKey[200];
  char yt[8][20];
  int nyt, ytAt; /* ytAt: the one being tried */
  TrailerCb cb;
  void *ud;
  double deadline;
  cJSON *out;
  int deliver; /* the answer, handed over on the next tick when it came at once */
  int got;
  cJSON *imdbList, *caps; /* IMDb and the captioned YouTube cuts, asked side by side */
  int imdbTry;
  int imdbLost; /* its request failed */
  double imdbRetryAt;
  int capsLeft, capsFired;
  double capsCapAt;
  int cineTi, cineLost; /* cineLost: one of its requests failed */
  char loc[3], locRegion[3]; /* the language TMDB is asked for a trailer in ("" = none: IMDb as ever) */
  TrailerLoc locs[TRAILERLOC_MAX]; /* the trailers in that language, best first, tried in turn */
  int nlocs, locAt, own; /* own: they are the ones the title's metadata marks, and not TMDB's */
  int locPhase, locOnly; /* 1 while TMDB / the video is being asked; 0 once answered or given up; locOnly: no IMDb */
  double locCapAt, locEnd; /* the one being tried, and all of them */
  unsigned locReq; /* the TMDB request in flight for it */
  cJSON *spare; /* an answer in another language than the viewer's, for when nothing else is found */
  struct Job *next;
} Job;
static Job *jobs;
static unsigned nextTok = 1;
static void job_unref(Job *j) {
  if (--j->refs > 0)
    return;
  for (Job **pp = &jobs; *pp; pp = &(*pp)->next)
    if (*pp == j) {
      *pp = j->next;
      break;
    }
  cJSON_Delete(j->imdbList);
  cJSON_Delete(j->caps);
  cJSON_Delete(j->out);
  cJSON_Delete(j->spare);
  free(j);
}
static void deliver(Job *j) {
  cJSON *o = j->out;
  j->out = NULL;
  j->deliver = 0;
  if (j->cancelled || !j->cb) {
    cJSON_Delete(o);
    return;
  }
  const char *url = js_str(o, "url", "");
  if (!*url) {
    j->cb(NULL, js_str(o, "err", "unavailable"), j->ud);
    cJSON_Delete(o);
    return;
  }
  Trailer *t = calloc(1, sizeof *t);
  const char *hls = js_str(o, "hls", "");
  /* Trailer quality: Auto starts with the 1080p or 720p MP4 (it plays where the HLS is refused), the HLS kept for when it
     fails; High starts with the HLS, which the TV can seek (the MP4s mark too few keyframes). The background trailer
     keeps the 480p MP4 */
  int mp4First = js_num(o, "good", 0) > 0 && strcmp(store_get("trailerQuality", "mp4"), "hls");
  if (*hls && !j->lq && mp4First) {
    cpy(t->url, sizeof t->url, url);
    cpy(t->alt, sizeof t->alt, hls);
    cpy(t->mime, sizeof t->mime, "video/mp4");
  } else if (*hls && !j->lq) {
    cpy(t->url, sizeof t->url, hls);
    cpy(t->alt, sizeof t->alt, url);
    cpy(t->mime, sizeof t->mime, "application/x-mpegurl");
  } else {
    cpy(t->url, sizeof t->url, url);
    cpy(t->mime, sizeof t->mime, "video/mp4");
  }
  cpy(t->name, sizeof t->name, js_str(o, "name", "Trailer"));
  t->runtime = (int)js_num(o, "runtime", 0);
  cpy(t->source, sizeof t->source, js_str(o, "source", ""));
  const cJSON *s;
  cJSON_ArrayForEach(s, js_arr(o, "subs")) {
    if (t->nsubs >= TRAILER_MAX_SUBS)
      break;
    TrailerSub *d = &t->subs[t->nsubs++];
    cpy(d->url, sizeof d->url, js_str(s, "url", ""));
    cpy(d->lang, sizeof d->lang, js_str(s, "lang", "eng"));
    cpy(d->name, sizeof d->name, js_str(s, "name", "English"));
    cpy(d->kind, sizeof d->kind, js_str(s, "kind", "srt"));
  }
  j->cb(t, NULL, j->ud);
  free(t);
  cJSON_Delete(o);
}
static void send(Job *j, cJSON *o) {
  if (j->sent) {
    cJSON_Delete(o);
    return;
  }
  if (j->spare && !*js_str(o, "url", "")) {
    cJSON_Delete(o);
    o = j->spare;
    j->spare = NULL;
  }
  j->sent = 1;
  if (*js_str(o, "url", ""))
    memo_put(trCache, j->key, cJSON_Duplicate(o, 1)); /* pressing Trailer again is instant */
  SB_DEBUG_LOG("[trailer] %s -> %s %s\n", j->imdb[0] ? j->imdb : (j->nyt ? j->yt[0] : "?"),
          js_str(o, "source", js_str(o, "err", "")), js_str(o, "name", ""));
  j->out = o;
  j->deliver = 1;
  j->refs++; /* delivered on the next tick: never inside trailer_find */
}

static int has_url(const cJSON *v, char u[][2048], int n) {
  static const char *const K[] = { "url", "hls", "master", "full", "hi", "lo" };
  for (int k = 0; k < 6; k++)
    for (int i = 0; i < n; i++)
      if (u[i][0] && !strcmp(js_str(v, K[k], ""), u[i]))
        return 1;
  return 0;
}
int trailer_refused(const char *url) {
  char u[4][2048] = { { 0 } };
  int more = 0;
  cpy(u[0], sizeof u[0], url);
  for (int i = 0; i < MEMO_N; i++) /* the kept answer, and the video's other addresses */
    if (trCache[i].v && has_url(trCache[i].v, u, 1)) {
      cpy(u[1], sizeof u[1], js_str(trCache[i].v, "url", ""));
      cpy(u[2], sizeof u[2], js_str(trCache[i].v, "hls", ""));
      cpy(u[3], sizeof u[3], js_str(trCache[i].v, "master", ""));
      cJSON_Delete(trCache[i].v);
      trCache[i].v = NULL;
    }
  for (int i = 0; i < MEMO_N; i++)
    if (ytCache[i].v && has_url(ytCache[i].v, u, 4)) { /* (for a few minutes, as one that gives no address) */
      memo_put(ytFail, ytCache[i].key, cJSON_CreateTrue());
      cJSON_Delete(ytCache[i].v);
      ytCache[i].v = NULL;
      more = 1; /* (IMDb's, or that there is none is said) */
    }
  for (int i = 0; i < MEMO_N; i++) {
    cJSON *l = imdbCache[i].v;
    for (int k = cJSON_GetArraySize(l) - 1; k >= 0; k--)
      if (has_url(cJSON_GetArrayItem(l, k), u, 4)) {
        cJSON_DeleteItemFromArray(l, k);
        more |= cJSON_GetArraySize(l) > 0;
      }
    if (l && !cJSON_GetArraySize(l)) { /* none left there: YouTube's, for the next ten minutes */
      memo_put(imdbFail, imdbCache[i].key, cJSON_CreateTrue());
      cJSON_Delete(l);
      imdbCache[i].v = NULL;
    }
  }
  return more;
}

/* ---- the best variant of an HLS master ----------------------------------------------------------- */
/* IMDb's masters list 360p first and the TV starts on the first variant (blurry for seconds, sometimes for
   good): the player gets the best variant's own playlist, resolution first, then bitrate */
static void resolve_url(const char *base, const char *rel, char *out, size_t cap) {
  if (!strncmp(rel, "http://", 7) || !strncmp(rel, "https://", 8)) {
    cpy(out, cap, rel);
    return;
  }
  const char *sch = strstr(base, "://");
  if (!sch) {
    cpy(out, cap, rel);
    return;
  }
  if (!strncmp(rel, "//", 2)) {
    snprintf(out, cap, "%.*s:%s", (int)(sch - base), base, rel);
    return;
  }
  const char *host = sch + 3, *path = host + strcspn(host, "/?#");
  if (rel[0] == '/') {
    snprintf(out, cap, "%.*s%s", (int)(path - base), base, rel);
    return;
  }
  const char *q = path + strcspn(path, "?#"), *slash = q;
  while (slash > path && slash[-1] != '/')
    slash--;
  if (slash == path)
    snprintf(out, cap, "%.*s/%s", (int)(path - base), base, rel);
  else
    snprintf(out, cap, "%.*s%s", (int)(slash - base), base, rel);
}
static int hls_top(const char *master, const char *txt, char *out, size_t cap) {
  double best = -1;
  out[0] = 0;
  const char *p = txt;
  while (p && *p) {
    const char *e = p + strcspn(p, "\r\n");
    if (!strncmp(p, "#EXT-X-STREAM-INF:", 18)) {
      char attrs[512];
      snprintf(attrs, sizeof attrs, "%.*s", (int)(e - p - 18), p + 18);
      double bw = 0;
      long rw = 0, rh = 0;
      char *b = attrs;
      for (char *a = attrs; *a; a++)
        if ((a == attrs || a[-1] == ',') && !strncmp(a, "BANDWIDTH=", 10)) {
          bw = atof(a + 10);
          break;
        }
      if ((b = strstr(attrs, "RESOLUTION=")))
        sscanf(b + 11, "%ldx%ld", &rw, &rh);
      const char *n = e;
      char nx[1024] = "";
      while (*n) {
        n += strspn(n, "\r\n");
        const char *ne = n + strcspn(n, "\r\n");
        const char *s = n;
        while (s < ne && (*s == ' ' || *s == '\t'))
          s++;
        if (s < ne && *s != '#') {
          const char *t = ne;
          while (t > s && (t[-1] == ' ' || t[-1] == '\t'))
            t--;
          snprintf(nx, sizeof nx, "%.*s", (int)(t - s), s);
          break;
        }
        n = ne;
      }
      double score = (double)rw * rh * 1e5 + bw / 1000;
      if (nx[0] && score > best) {
        best = score;
        resolve_url(master, nx, out, cap);
      }
    }
    p = *e ? e + 1 : NULL;
  }
  return out[0] != 0;
}
typedef struct {
  Job *j;
  cJSON *o;
} HlsReq;
static void on_hls(int st, const unsigned char *body, size_t len, void *ud) {
  HlsReq *r = ud;
  char top[2048] = "";
  if (st >= 200 && st < 300 && hls_top(js_str(r->o, "hls", ""), (const char *)body, top, sizeof top)) {
    cJSON_AddStringToObject(r->o, "master", js_str(r->o, "hls", ""));
    cJSON_ReplaceItemInObjectCaseSensitive(r->o, "hls", cJSON_CreateString(top));
  }
  send(r->j, r->o);
  job_unref(r->j);
  free(r);
}
static void reply(Job *j, cJSON *o) {
  if (j->sent) {
    cJSON_Delete(o);
    return;
  }
  if (*js_str(o, "hls", "") && !j->lq) {
    HlsReq *r = malloc(sizeof *r);
    r->j = j;
    r->o = o;
    j->refs++;
    net_get_timeout(js_str(o, "hls", ""), 4000, on_hls, r);
    return;
  }
  send(j, o);
}

/* ---- YouTube: Innertube's Android client, then Piped mirrors ------------------------------------- */
typedef void (*YtCb)(cJSON *res, void *ud); /* res: {lo, hi, len, subs} (owned by the callee) or NULL */
typedef struct {
  char vid[20];
  YtCb cb;
  void *ud;
  int k, order[NPIPED], n;
} YtReq;
static void on_innertube(int st, const unsigned char *body, size_t len, void *ud) {
  YtReq *r = ud;
  cJSON *j = st > 0 ? net_json(body) : NULL, *out = NULL;
  if (j) {
    const char *lo = "", *hi = "";
    const cJSON *f;
    cJSON_ArrayForEach(f, js_arr(js_obj(j, "streamingData"), "formats")) {
      const char *u = js_str(f, "url", "");
      if (!*u || strncmp(js_str(f, "mimeType", ""), "video/mp4", 9))
        continue;
      int itag = (int)js_num(f, "itag", 0);
      if (itag == 22)
        hi = u;
      else if (itag == 18)
        lo = u;
      else if (!*lo)
        lo = u;
    }
    cJSON *subs = cJSON_CreateArray();
    const cJSON *c;
    cJSON_ArrayForEach(c, js_arr(js_obj(js_obj(j, "captions"), "playerCaptionsTracklistRenderer"), "captionTracks")) {
      const char *bu = js_str(c, "baseUrl", "");
      if (!*bu)
        continue;
      const cJSON *nm = js_obj(c, "name"), *runs = js_arr(nm, "runs"), *r0 = runs ? cJSON_GetArrayItem(runs, 0) : NULL;
      const char *snm = js_str(r0, "text", js_str(nm, "simpleText", "English"));
      if (!*snm)
        snm = "English";
      char lc[16];
      cpy(lc, sizeof lc, js_str(c, "languageCode", ""));
      for (char *q = lc; *q; q++)
        *q = (char)lower(*q);
      char lang[8];
      if (!strcmp(lc, "en"))
        strcpy(lang, "eng");
      else if (strlen(lc) == 2)
        guess_lang(snm, "", lang);
      else
        cpy(lang, sizeof lang, lc);
      cJSON *s = cJSON_CreateObject();
      cJSON_AddStringToObject(s, "name", snm);
      cJSON_AddStringToObject(s, "lang", lang);
      cJSON_AddStringToObject(s, "url", bu);
      cJSON_AddStringToObject(s, "kind", "timedtext");
      cJSON_AddItemToArray(subs, s);
    }
    if (*lo || *hi || cJSON_GetArraySize(subs)) {
      out = cJSON_CreateObject();
      cJSON_AddStringToObject(out, "lo", lo);
      cJSON_AddStringToObject(out, "hi", hi);
      cJSON_AddNumberToObject(
          out, "len", js_numstr(js_obj(j, "videoDetails"), "lengthSeconds", 0)); /* to match it against IMDb's cuts */
      cJSON_AddItemToObject(out, "subs", subs);
    } else
      cJSON_Delete(subs);
    net_json_free(j);
  }
  r->cb(out, r->ud);
  free(r);
}
static void yt_innertube(const char *vid, YtCb cb, void *ud) {
  YtReq *r = calloc(1, sizeof *r);
  cpy(r->vid, sizeof r->vid, vid);
  r->cb = cb;
  r->ud = ud;
  char body[512];
  snprintf(body, sizeof body,
           "{\"videoId\":\"%s\",\"context\":{\"client\":{\"clientName\":\"ANDROID\",\"clientVersion\":\"" YT_VER
           "\",\"androidSdkVersion\":34,\"hl\":\"en\",\"gl\":\"US\"}},\"contentCheckOk\":true,\"racyCheckOk\":true}",
           vid);
  net_post_hdr_t("https://www.youtube.com/youtubei/v1/player?prettyPrint=false", body, "application/json",
                 "User-Agent: " YT_UA "\nX-Youtube-Client-Name: 3\nX-Youtube-Client-Version: " YT_VER, 10000,
                 on_innertube, r);
}
static void piped_try(YtReq *r);
static void on_piped(int st, const unsigned char *body, size_t len, void *ud) {
  YtReq *r = ud;
  int ii = r->order[r->k];
  cJSON *j = st > 0 ? net_json(body) : NULL;
  const char *lo = "", *hi = "";
  const cJSON *v;
  cJSON_ArrayForEach(v, js_arr(j, "videoStreams")) {
    if (js_bool(v, "videoOnly", 0) || !*js_str(v, "url", "") || strncmp(js_str(v, "mimeType", ""), "video/mp4", 9))
      continue;
    int q = atoi(js_str(v, "quality", "0"));
    if (q >= 480) {
      if (!*hi)
        hi = js_str(v, "url", "");
    } else if (!*lo)
      lo = js_str(v, "url", "");
  }
  if (*lo || *hi) {
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "lo", lo);
    cJSON_AddStringToObject(out, "hi", hi);
    cJSON_AddItemToObject(out, "subs", cJSON_CreateArray());
    pipedGood = ii;
    pipedBad[ii] = 0;
    fprintf(stderr, "[yt] piped ok via %s\n", PIPED[ii]);
    net_json_free(j);
    r->cb(out, r->ud);
    free(r);
    return;
  }
  if (!j)
    pipedBad[ii] = now_s(); /* network or parse failure: this mirror cools down */
  net_json_free(j);
  r->k++;
  piped_try(r);
}
static void piped_try(YtReq *r) {
  if (r->k >= r->n) {
    r->cb(NULL, r->ud);
    free(r);
    return;
  }
  char u[256];
  snprintf(u, sizeof u, "%s/streams/%s", PIPED[r->order[r->k]], r->vid);
  net_get_hdr(u, "User-Agent: " WEB_UA "\nAccept: */*", on_piped, r);
}
static void yt_piped(const char *vid, YtCb cb, void *ud) {
  YtReq *r = calloc(1, sizeof *r);
  cpy(r->vid, sizeof r->vid, vid);
  r->cb = cb;
  r->ud = ud;
  double t = now_s();
  int fresh[NPIPED], nf = 0, cool[NPIPED], nc = 0; /* throttled mirrors only as a last resort */
#define PUSH(i)                               \
  do {                                        \
    if (pipedBad[i] && t - pipedBad[i] < 180) \
      cool[nc++] = (i);                       \
    else                                      \
      fresh[nf++] = (i);                      \
  } while (0)
  if (pipedGood >= 0)
    PUSH(pipedGood);
  for (int i = 0; i < NPIPED; i++)
    if (i != pipedGood)
      PUSH(i);
#undef PUSH
  for (int i = 0; i < nf; i++)
    r->order[r->n++] = fresh[i];
  for (int i = 0; i < nc; i++)
    r->order[r->n++] = cool[i];
  piped_try(r);
}
/* one YouTube video: the low or high MP4 (cached 2 h; a dead one is left alone for 3 min) */
typedef void (*YtUrlCb)(Job *j, const char *vid, const char *url, const char *err);
typedef struct {
  Job *j;
  char vid[20];
  YtUrlCb cb;
} YtRes;
static const char *yt_pick(const cJSON *c, int lq) {
  const char *lo = js_str(c, "lo", ""), *hi = js_str(c, "hi", "");
  return lq ? (*lo ? lo : hi) : (*hi ? hi : lo);
}
static void yt_res_done(YtRes *r, cJSON *res) {
  if (res) {
    const char *u = yt_pick(res, r->j->lq);
    memo_put(ytCache, r->vid, res);
    r->cb(r->j, r->vid, u, *u ? "" : "no format");
  } else {
    memo_put(ytFail, r->vid, cJSON_CreateTrue());
    fprintf(stderr, "[yt] %s unresolved\n", r->vid);
    r->cb(r->j, r->vid, "", "unavailable");
  }
  job_unref(r->j);
  free(r);
}
static void on_res_piped(cJSON *res, void *ud) {
  yt_res_done(ud, res);
}
static void on_res_inner(cJSON *res, void *ud) {
  YtRes *r = ud;
  if (res)
    yt_res_done(r, res);
  else
    yt_piped(r->vid, on_res_piped, r);
}
static void yt_resolve(Job *j, const char *vid, YtUrlCb cb) {
  if (!valid_yt(vid)) {
    cb(j, vid, "", "bad id");
    return;
  }
  const cJSON *c = memo_get(ytCache, vid, 2 * 3600);
  if (c) {
    const char *u = yt_pick(c, j->lq);
    cb(j, vid, u, *u ? "" : "no format");
    return;
  }
  if (memo_get(ytFail, vid, 180)) {
    cb(j, vid, "", "unavailable");
    return;
  } /* mirror outages recover: asked again after 3 min */
  YtRes *r = calloc(1, sizeof *r);
  r->j = j;
  j->refs++;
  cpy(r->vid, sizeof r->vid, vid);
  r->cb = cb;
  yt_innertube(vid, on_res_inner, r);
}

/* ---- IMDb ----------------------------------------------------------------------------------------- */
static int score(const cJSON *v) {
  const char *nm = js_str(v, "name", "");
  int run = (int)js_num(v, "run", 0);
  char low[256];
  size_t i = 0;
  for (; nm[i] && i < sizeof low - 1; i++)
    low[i] = (char)lower(nm[i]);
  low[i] = 0;
  return (js_bool(v, "trailer", 0) ? 100 : 0) + (strstr(low, "official") ? 20 : 0) + (strstr(low, "trailer") ? 10 : 0) +
         (run >= 50 ? 5 : 0) + (cJSON_GetArraySize(js_arr(v, "subs")) ? 15 : 0);
}
/* the videos worth playing, best first: real trailers, "official" ones, captions, a sane length (no 15 s teasers) */
static cJSON *imdb_list(const cJSON *j) {
  const cJSON *e;
  cJSON *list = cJSON_CreateArray();
  cJSON_ArrayForEach(e, js_arr(js_obj(js_obj(js_obj(j, "data"), "title"), "primaryVideos"), "edges")) {
    const cJSON *n = js_obj(e, "node");
    if (!n)
      continue;
    const char *ct = js_str(js_obj(n, "contentType"), "id", "");
    cJSON *v = cJSON_CreateObject(), *subs = cJSON_CreateArray();
    const cJSON *t;
    cJSON_ArrayForEach(t, js_arr(n, "timedTextTracks")) {
      const char *u = js_str(t, "url", "");
      if (!*u)
        continue;
      const char *snm = js_str(js_obj(t, "displayName"), "value", "English");
      char lang[8];
      guess_lang(snm, u, lang);
      cJSON *s = cJSON_CreateObject();
      cJSON_AddStringToObject(s, "name", snm);
      cJSON_AddStringToObject(s, "lang", lang);
      cJSON_AddStringToObject(s, "url", u);
      cJSON_AddStringToObject(s, "kind", "srt");
      cJSON_AddItemToArray(subs, s);
    }
    const char *lo = "", *hi = "", *full = "", *hls = "";
    const cJSON *pu;
    cJSON_ArrayForEach(pu, js_arr(n, "playbackURLs")) {
      const char *d = js_str(pu, "videoDefinition", ""), *m = js_str(pu, "mimeType", ""), *u = js_str(pu, "url", "");
      /* IMDb's newer MP4s mark only ~2 keyframes per trailer, so every seek restarted it; their HLS is cut in ~12 s
         segments that each start on a keyframe, and webOS plays HLS itself. HLS first, the MP4 as the fallback */
      if (!strcmp(m, "application/x-mpegurl") && *u) {
        hls = u;
        continue;
      }
      if (strcmp(m, "video/mp4") || !*u)
        continue;
      if (!strcmp(d, "DEF_480p") || (!strcmp(d, "DEF_SD") && !*lo))
        lo = u;
      else if (!strcmp(d, "DEF_720p"))
        hi = u;
      else if (!strcmp(d, "DEF_1080p"))
        full = u;
      else if (!strcmp(d, "DEF_240p") && !*lo)
        lo = u;
    }
    cJSON_AddStringToObject(v, "name", js_str(js_obj(n, "name"), "value", "Trailer"));
    cJSON_AddNumberToObject(v, "run", js_num(js_obj(n, "runtime"), "value", 0));
    cJSON_AddBoolToObject(v, "trailer", strstr(ct, "trailer") != NULL);
    cJSON_AddStringToObject(v, "lo", lo);
    cJSON_AddStringToObject(v, "hi", hi);
    cJSON_AddStringToObject(v, "full", full);
    cJSON_AddStringToObject(v, "hls", hls);
    cJSON_AddItemToObject(v, "subs", subs);
    if (*lo || *hi || *full)
      cJSON_AddItemToArray(list, v);
    else
      cJSON_Delete(v);
  }
  /* a stable sort (at most 10) */
  int n = cJSON_GetArraySize(list);
  if (n < 2)
    return list;
  cJSON **a = malloc(n * sizeof *a);
  int *sc = malloc(n * sizeof *sc);
  for (int i = 0; i < n; i++) {
    a[i] = cJSON_DetachItemFromArray(list, 0);
    sc[i] = score(a[i]);
  }
  for (int i = 1; i < n; i++) {
    cJSON *x = a[i];
    int s = sc[i], k = i - 1;
    while (k >= 0 && sc[k] < s) {
      a[k + 1] = a[k];
      sc[k + 1] = sc[k];
      k--;
    }
    a[k + 1] = x;
    sc[k + 1] = s;
  }
  for (int i = 0; i < n; i++)
    cJSON_AddItemToArray(list, a[i]);
  free(a);
  free(sc);
  return list;
}
static void decide(Job *j);
static void imdb_done(Job *j, cJSON *list) {
  j->imdbList = list;
  if (++j->got == 2)
    decide(j);
}
static void imdb_ask(Job *j);
static void on_imdb(int st, const unsigned char *body, size_t len, void *ud) {
  Job *j = ud;
  cJSON *r = st > 0 ? net_json(body) : NULL;
  if (!r && ++j->imdbTry < 2) {
    j->imdbRetryAt = now_s() + 1.2;
    return;
  } /* a dropped request: asked once more (the ref stays for the retry) */
  cJSON *list = imdb_list(r);
  int n = cJSON_GetArraySize(list);
  if (n) {
    memo_put(imdbCache, j->imdb, cJSON_Duplicate(list, 1));
    memo_del(imdbFail, j->imdb);
  } else if (js_obj(js_obj(r, "data"), "title"))
    memo_put(imdbFail, j->imdb, cJSON_CreateTrue()); /* a real "no videos", not a failed request */
  else if (!js_obj(r, "data"))
    j->imdbLost = 1; /* (no answer, or an error page) */
  SB_DEBUG_LOG("[trailer] imdb %s -> %d video(s)%s%s\n", j->imdb, n, n ? " best=" : "",
          n ? js_str(cJSON_GetArrayItem(list, 0), "name", "") : "");
  cJSON_Delete(r);
  if (!n) {
    cJSON_Delete(list);
    list = NULL;
  }
  imdb_done(j, list);
  job_unref(j);
}
static void imdb_ask(Job *j) {
  char q[512];
  snprintf(
      q, sizeof q,
      "query{title(id:\"%s\"){primaryVideos(first:10){edges{node{name{value} runtime{value} contentType{id} playbackURLs{url mimeType videoDefinition} timedTextTracks{url type displayName{value}}}}}}}",
      j->imdb);
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "query", q);
  char *body = cJSON_PrintUnformatted(b);
  cJSON_Delete(b);
  net_post_hdr_t(IMDB_GQL, body, "application/json", "x-imdb-client-name: imdb-web-next\nUser-Agent: Mozilla/5.0",
                 10000, on_imdb, j);
  free(body);
}
static void imdb_trailers(Job *j) {
  if (noImdb < 0) {
    const char *e = getenv("SB_TRAILER_NOIMDB");
    noImdb = e && *e && *e != '0';
  }
  if (noImdb || !valid_tt(j->imdb, 5, 10)) {
    imdb_done(j, NULL);
    return;
  }
  const cJSON *c = memo_get(imdbCache, j->imdb, 3 * 3600);
  if (c) {
    imdb_done(j, cJSON_Duplicate(c, 1));
    return;
  }
  if (memo_get(imdbFail, j->imdb, 600)) {
    imdb_done(j, NULL);
    return;
  }
  j->refs++;
  imdb_ask(j);
}

/* ---- YouTube cuts that have captions: [{id, len, subs}] (side by side, 6 s at most, cached 1 h: the
   caption URLs are signed and expire) ----------------------------------------------------------------- */
static void caps_fin(Job *j) {
  if (j->capsFired)
    return;
  j->capsFired = 1;
  if (++j->got == 2)
    decide(j);
  job_unref(j); /* the 6 s timer's ref */
}
typedef struct {
  Job *j;
  char id[20];
} CapReq;
static void on_cap(cJSON *yd, void *ud) {
  CapReq *r = ud;
  Job *j = r->j;
  cJSON *v = NULL;
  if (yd && cJSON_GetArraySize(js_arr(yd, "subs")) && js_num(yd, "len", 0) > 0) {
    v = cJSON_CreateObject();
    cJSON_AddStringToObject(v, "id", r->id);
    cJSON_AddNumberToObject(v, "len", js_num(yd, "len", 0));
    cJSON_AddItemToObject(v, "subs", cJSON_Duplicate(js_arr(yd, "subs"), 1));
  }
  memo_put(ytCap, r->id, v ? cJSON_Duplicate(v, 1) : cJSON_CreateNull());
  cJSON_Delete(yd);
  if (v) {
    if (!j->capsFired)
      cJSON_AddItemToArray(j->caps, v);
    else
      cJSON_Delete(v);
  }
  if (--j->capsLeft == 0)
    caps_fin(j);
  job_unref(j);
  free(r);
}
static void yt_captioned(Job *j) {
  int n = j->nyt < 5 ? j->nyt : 5;
  j->caps = cJSON_CreateArray();
  j->capsLeft = n;
  j->capsFired = 0;
  j->refs++;
  j->capsCapAt = now_s() + 6;
  for (int i = 0; i < n; i++) {
    const cJSON *c = memo_get(ytCap, j->yt[i], 3600);
    if (c) {
      if (!cJSON_IsNull(c))
        cJSON_AddItemToArray(j->caps, cJSON_Duplicate(c, 1));
      j->capsLeft--;
      continue;
    }
    CapReq *r = calloc(1, sizeof *r);
    r->j = j;
    j->refs++;
    cpy(r->id, sizeof r->id, j->yt[i]);
    yt_innertube(j->yt[i], on_cap, r);
  }
  if (j->capsLeft == 0)
    caps_fin(j);
}

/* ---- the answer ------------------------------------------------------------------------------------ */
static void imdb_reply(Job *j, const cJSON *v, const cJSON *subs) {
  const char *lo = js_str(v, "lo", ""), *hi = js_str(v, "hi", ""), *full = js_str(v, "full", "");
  const char *u = j->lq ? (*lo ? lo : *hi ? hi : full) : (*full ? full : *hi ? hi : lo);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "url", u);
  cJSON_AddNumberToObject(o, "good", *full || *hi); /* an MP4 of 720p or more */
  cJSON_AddStringToObject(o, "hls", js_str(v, "hls", ""));
  cJSON_AddStringToObject(o, "name", js_str(v, "name", "Trailer"));
  cJSON_AddNumberToObject(o, "runtime", js_num(v, "run", 0));
  cJSON_AddStringToObject(o, "source", "imdb");
  cJSON_AddItemToObject(o, "subs", subs ? cJSON_Duplicate(subs, 1) : cJSON_CreateArray());
  reply(j, o);
}
static cJSON *err_obj(const char *e) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "err", e);
  return o;
}
/* a resolved YouTube video as the answer: with the caption tracks the resolver kept for that very video */
static void reply_youtube(Job *j, const char *vid, const char *url, const char *name) {
  const cJSON *subs = js_arr(memo_get(ytCache, vid, 1e9), "subs");
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "url", url);
  cJSON_AddStringToObject(o, "name", name);
  cJSON_AddStringToObject(o, "source", "youtube");
  cJSON_AddItemToObject(o, "subs", subs ? cJSON_Duplicate(subs, 1) : cJSON_CreateArray());
  reply(j, o);
}
static void on_yt_url(Job *j, const char *vid, const char *url, const char *err) {
  if (!*url && ++j->ytAt < j->nyt && !j->sent && !j->cancelled) { /* (taken down, or not for this country) */
    yt_resolve(j, j->yt[j->ytAt], on_yt_url);
    return;
  }
  if (!*url) {
    reply(j, err_obj(j->imdbLost ? "failed" : *err ? err : "unavailable"));
    return;
  }
  reply_youtube(j, vid, url, "Trailer");
}
static void decide(Job *j) {
  const cJSON *list = j->imdbList;
  int nl = cJSON_GetArraySize(list), nc = cJSON_GetArraySize(j->caps);
  if (nl) {
    const cJSON *v0 = cJSON_GetArrayItem(list, 0), *s0 = js_arr(v0, "subs");
    if (cJSON_GetArraySize(s0) || !nc) {
      imdb_reply(j, v0, s0);
      return;
    }
    /* IMDb's trailer has no captions: a YouTube cut's captions fit only the IMDb trailer of the same length (±2 s) */
    const cJSON *v;
    cJSON_ArrayForEach(v, list) {
      int run = (int)js_num(v, "run", 0);
      if (!js_bool(v, "trailer", 0) || !run)
        continue;
      const cJSON *c;
      cJSON_ArrayForEach(c, j->caps) {
        double d = run - js_num(c, "len", 0);
        if (d <= 2 && d >= -2) {
          imdb_reply(j, v, js_arr(c, "subs"));
          return;
        }
      }
    }
    imdb_reply(j, v0, NULL);
    return;
  }
  if (!j->nyt) {
    reply(j,
          err_obj(j->imdbLost || j->cineLost ? "failed" : "unavailable")); /* (nobody answered: not the same as none) */
    return;
  }
  j->ytAt = 0;
  yt_resolve(j, j->yt[0], on_yt_url);
}
static void with_yt(Job *j) {
  j->got = 0;
  if (j->nyt && !j->lq)
    yt_captioned(j);
  else {
    j->caps = cJSON_CreateArray();
    j->capsFired = 1;
    j->got++;
  } /* no captions to match: no timer either */
  imdb_trailers(j);
}

/* ---- every YouTube trailer Cinemeta knows for a title (movie, then series) ------------------------- */
static int add_ids(Job *j, const cJSON *arr) {
  const cJSON *t;
  cJSON_ArrayForEach(t, arr) {
    if (j->nyt >= 5)
      break;
    const char *s = js_str(t, "source", "");
    if (!*s)
      s = js_str(t, "ytId", "");
    if (!*s || !valid_yt(s))
      continue;
    int dup = 0;
    for (int i = 0; i < j->nyt; i++)
      if (!strcmp(j->yt[i], s))
        dup = 1;
    if (!dup)
      cpy(j->yt[j->nyt++], sizeof j->yt[0], s);
  }
  return j->nyt;
}
static void cine_next(Job *j);
static void on_cine(int st, const unsigned char *body, size_t len, void *ud) {
  Job *j = ud;
  cJSON *r = st > 0 ? net_json(body) : NULL;
  const cJSON *m = js_obj(r, "meta");
  j->nyt = 0;
  add_ids(j, js_arr(m, "trailers"));
  add_ids(j, js_arr(m, "trailerStreams"));
  j->cineLost |= st != 404 && (st != 200 || !r);
  cJSON_Delete(r);
  if (j->nyt) {
    cJSON *ids = cJSON_CreateArray();
    for (int i = 0; i < j->nyt; i++)
      cJSON_AddItemToArray(ids, cJSON_CreateString(j->yt[i]));
    memo_put(cineYt, j->imdb, ids);
    with_yt(j);
  } else
    cine_next(j);
  job_unref(j);
}
static void cine_next(Job *j) {
  static const char *types[] = { "movie", "series" };
  if (j->cineTi >= 2) {
    if (!j->cineLost)
      memo_put(cineYt, j->imdb, cJSON_CreateArray()); /* (an answer, even "none"; a failed request is not kept) */
    with_yt(j);
    return;
  }
  char u[256];
  snprintf(u, sizeof u, "https://v3-cinemeta.strem.io/meta/%s/%s.json", types[j->cineTi++], j->imdb);
  j->refs++;
  net_get_hdr(u, "User-Agent: " WEB_UA "\nAccept: */*", on_cine, j);
}
static void cinemeta_yt(Job *j) {
  if (!valid_tt(j->imdb, 1, 20)) {
    with_yt(j);
    return;
  }
  const cJSON *c = memo_get(cineYt, j->imdb, 1e12), *s;
  if (c && !cJSON_GetArraySize(c))
    c = memo_get(cineYt, j->imdb, 24 * 3600); /* (none: asked again after a day) */
  if (c) {
    j->nyt = 0;
    cJSON_ArrayForEach(s, c)
      if (cJSON_IsString(s) && j->nyt < 8)
        cpy(j->yt[j->nyt++], sizeof j->yt[0], s->valuestring);
    with_yt(j);
    return;
  }
  cine_next(j);
}

/* ---- a trailer in the wanted language: the title's own metadata can mark one (an addon set to that language), and
   TMDB lists a title's videos with their language; the YouTube one in it is played (the same resolver as the
   fallback), else IMDb's as ever. Never a reason to wait: no key, no network, no such
   video, an unresolved one or more than 6 s all end in the usual lookup. The answer for a title is kept a day.
   ---------------- */
#define LOC_WAIT 6.0
#define LOC_NEXT_WAIT 4.0 /* the least each trailer after the first gets, */
#define LOC_END 12.0 /* and all of them together: the usual lookup still has its time then */
#define LOC_PREVIEW_WAIT 2.5 /* a Home preview waits this long for the localized trailer, then IMDb's plays */
int trailer_lang(char two[3], char region[3]) {
  return trailerloc_code(store_get("trailerLang", "auto"), audiolang_auto(), store_get("defaultAudioTrack", "eng"),
                         i18n_lang(), two, region);
}
/* the answer kept for this job's key, delivered on the next tick; 0 when there is none */
static int use_cached(Job *j) {
  const cJSON *tc = memo_get(trCache, j->key, 1800);
  if (!tc)
    return 0;
  j->sent = 1;
  j->out = cJSON_Duplicate(tc, 1);
  j->deliver = 1;
  j->refs++;
  return 1;
}
/* the usual lookup (IMDb, else the title's YouTube ids). Its answer is kept under the key of the language-less
   question, apart from a localized trailer's: a fallback given while TMDB failed must not stand in for the language
   once TMDB answers again */
static void normal_start(Job *j) {
  if (j->locOnly) {
    send(j, err_obj("unavailable"));
    return;
  }
  cpy(j->key, sizeof j->key, j->fallbackKey);
  if (use_cached(j))
    return;
  if (j->nyt || !j->imdb[0])
    with_yt(j);
  else
    cinemeta_yt(j);
}
static void loc_stop(Job *j) {
  j->locPhase = 0;
  if (j->locReq) {
    net_cancel(j->locReq); /* (its callback still runs, and lets go of its ref) */
    j->locReq = 0;
  }
}
static void loc_tmdb(Job *j);
static void loc_giveup(Job *j) {
  if (!j->locPhase)
    return;
  loc_stop(j);
  normal_start(j);
}
static void on_loc_url(Job *j, const char *vid, const char *url, const char *err) {
  (void)err;
  if (!j->locPhase)
    return; /* given up meanwhile: the usual lookup is running */
  if (!*url) {
    if (++j->locAt < j->nlocs && !j->cancelled) { /* taken down, or closed to this country: the next one */
      if (!j->locOnly)
        j->locCapAt = fmin(fmax(j->locCapAt, now_s() + LOC_NEXT_WAIT), j->locEnd);
      yt_resolve(j, j->locs[j->locAt].key, on_loc_url);
    } else if (j->own) { /* the addon's do not play: TMDB may know another */
      loc_tmdb(j);
    } else
      loc_giveup(j);
    return;
  }
  j->locPhase = 0;
  fprintf(stderr, "[trailer] %s -> a trailer in %s\n", j->imdb, j->loc);
  const char *name = j->locs[j->locAt].name;
  reply_youtube(j, vid, url, *name ? name : "Trailer");
}
static void loc_key(const Job *j, char *out, size_t cap) {
  snprintf(out, cap, "%s|%s%s%s", j->imdb, j->loc, j->locRegion[0] ? "-" : "", j->locRegion);
}
static void loc_try(Job *j) { /* those in locs, from the first */
  j->locAt = 0;
  if (j->nlocs)
    yt_resolve(j, j->locs[0].key, on_loc_url);
  else
    loc_giveup(j);
}
static void on_loc_videos(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  Job *j = ud;
  j->locReq = 0;
  if (j->locPhase) {
    cJSON *r = st == 200 ? net_json(body) : NULL;
    char k[40];
    j->nlocs = trailerloc_pick(js_arr(r, "results"), j->loc, j->locRegion, j->locs, TRAILERLOC_MAX);
    if (r) {
      cJSON *l = cJSON_CreateArray();
      for (int i = 0; i < j->nlocs; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "key", j->locs[i].key);
        cJSON_AddStringToObject(e, "name", j->locs[i].name);
        cJSON_AddItemToArray(l, e);
      }
      loc_key(j, k, sizeof k);
      memo_put(locCache, k, l); /* (an answer, even "none"; a failed request is not kept) */
    }
    net_json_free(r);
    fprintf(stderr, "[trailer] %s: TMDB has %d trailer(s) in %s\n", j->imdb, j->nlocs, j->loc);
    loc_try(j);
  }
  job_unref(j);
}
static void on_loc_find(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  Job *j = ud;
  j->locReq = 0;
  if (j->locPhase) {
    cJSON *r = st == 200 ? net_json(body) : NULL;
    TmdbTitleRef title = tmdb_find_result(r, j->type);
    if (title.id) {
      j->refs++;
      j->locReq = tmdb_title_videos(title, j->loc, j->locRegion, on_loc_videos, j);
      if (!j->locReq) {
        j->refs--;
        loc_giveup(j);
      }
    } else {
      if (r) {
        char k[40];
        loc_key(j, k, sizeof k);
        memo_put(locCache, k, cJSON_CreateArray()); /* TMDB does not know the title */
      }
      loc_giveup(j);
    }
    net_json_free(r);
  }
  job_unref(j);
}
static void loc_begin(Job *j) {
  j->locPhase = 1;
  j->locCapAt = now_s() + (j->locOnly ? LOC_PREVIEW_WAIT : LOC_WAIT);
  j->locEnd = now_s() + LOC_END;
  if (j->own)
    loc_try(j);
  else
    loc_tmdb(j);
}
static void loc_tmdb(Job *j) {
  char k[40], p[160];
  j->own = j->nlocs = 0;
  if (!valid_tt(j->imdb, 5, 10) || !tmdb_has_key()) {
    loc_giveup(j);
    return;
  }
  loc_key(j, k, sizeof k);
  const cJSON *c = memo_get(locCache, k, 24 * 3600), *v;
  if (c) {
    cJSON_ArrayForEach(v, c)
      if (j->nlocs < TRAILERLOC_MAX) {
        cpy(j->locs[j->nlocs].key, sizeof j->locs[0].key, js_str(v, "key", ""));
        cpy(j->locs[j->nlocs++].name, sizeof j->locs[0].name, js_str(v, "name", ""));
      }
    loc_try(j);
    return;
  }
  snprintf(p, sizeof p, "/find/%s?external_source=imdb_id", j->imdb);
  j->refs++;
  j->locReq = tmdb_request(p, on_loc_find, j);
  if (!j->locReq) {
    j->refs--;
    loc_giveup(j);
  }
}

/* ---- previews: for the cards near the focus, a short clip of the title itself from IMDb, or its trailer -----
   Asked many titles at a time and before the card is reached, so the address is here when the card opens. Two small
   requests: which videos a title has (no addresses: a few KB for a whole row), then the addresses of the ones picked.
   Only videos filed under the title itself and named as a clip or scene of it: IMDb also files its own shows and
   editorial pieces ("Tom Hardy Through the Years", under one of his films) as clips. Checked on frames of the picks. */
#define CL_N 96
#define CL_BATCH 12
enum { CL_EMPTY, CL_WANT, CL_LIST, CL_PICKED, CL_URLS, CL_READY, CL_NONE };
typedef struct {
  char id[16], vid[32], name[64];
  int st, run, isClip;
  double at, retryAt;
  char *lo, *hi;
} ClipE;
static ClipE CL[CL_N];
static int clListBusy, clUrlBusy;
static ClipE *cl_find(const char *id) {
  for (int i = 0; i < CL_N; i++)
    if (CL[i].id[0] && !strcmp(CL[i].id, id))
      return &CL[i];
  return NULL;
}
static void cl_reset(ClipE *e) {
  free(e->lo);
  free(e->hi);
  e->lo = e->hi = NULL;
  e->st = CL_EMPTY;
  e->vid[0] = 0;
  e->name[0] = 0;
  e->run = e->isClip = 0;
}
static ClipE *cl_slot(void) { /* an empty place, else the oldest answer */
  ClipE *b = NULL;
  for (int i = 0; i < CL_N; i++) {
    ClipE *e = &CL[i];
    if (!e->id[0])
      return e;
    if ((e->st == CL_READY || e->st == CL_NONE || e->st == CL_EMPTY) && (!b || e->at < b->at))
      b = e;
  }
  return b;
}
static int has_ci(const char *s, const char *w) {
  size_t n = strlen(w);
  for (; *s; s++) {
    size_t i = 0;
    while (i < n && s[i] && lower((unsigned char)s[i]) == w[i])
      i++;
    if (i == n)
      return 1;
  }
  return 0;
}
static int cl_alnum(int c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
static int cl_word(const char *s, const char *w) {
  size_t n = strlen(w);
  for (const char *p = s; *p; p++) {
    size_t i = 0;
    while (i < n && p[i] && lower((unsigned char)p[i]) == w[i])
      i++;
    if (i == n && (p == s || !cl_alnum((unsigned char)p[-1])) && !cl_alnum((unsigned char)p[n]))
      return 1;
  }
  return 0;
}
static int cl_starts(const char *nm, const char *title) {
  size_t i = 0;
  if (!*title)
    return 0;
  for (; title[i]; i++)
    if (lower((unsigned char)nm[i]) != lower((unsigned char)title[i]))
      return 0;
  return nm[i] == ':' || (nm[i] == ' ' && nm[i + 1] == '-');
} /* "Title: A Scene" */
static int cl_episode(const char *nm) {
  for (const char *p = strchr(nm, '('); p; p = strchr(p + 1, '(')) {
    int s, e;
    char c;
    if (sscanf(p, "(S%d, E%d%c", &s, &e, &c) == 3 && c == ')')
      return 1;
  }
  return 0;
} /* "... (S1, E8)": a scene of that episode */
void trailer_clips_want(const char *imdb) {
  if (!imdb || !valid_tt(imdb, 5, 10) || strlen(imdb) >= sizeof CL[0].id)
    return;
  double t = now_s();
  ClipE *e = cl_find(imdb);
  if (e) {
    if (e->st == CL_LIST || e->st == CL_PICKED || e->st == CL_URLS)
      return;
    if ((e->st == CL_READY && t - e->at < 3 * 3600) || (e->st == CL_NONE && t - e->at < 3600) ||
        (e->st == CL_EMPTY && e->retryAt > t))
      return;
    cl_reset(e);
  } else {
    e = cl_slot();
    if (!e)
      return;
    cl_reset(e);
    cpy(e->id, sizeof e->id, imdb);
  }
  e->retryAt = 0;
  e->st = CL_WANT;
  e->at = t;
}
int trailer_clip_ready(const char *imdb, int hd, char *url, size_t cap, int *isClip, char *name, size_t ncap) {
  ClipE *e = imdb ? cl_find(imdb) : NULL;
  if (!e)
    return 0;
  if (e->st == CL_NONE)
    return -1;
  if (e->st != CL_READY || now_s() - e->at >= 3 * 3600)
    return 0; /* (its signed addresses are good for about two days: well inside that) */
  cpy(url, cap, hd ? e->hi : e->lo);
  if (isClip)
    *isClip = e->isClip;
  if (name)
    cpy(name, ncap, e->name);
  return 1;
}
/* a title's video to preview: a clip of about a minute, else a trailer */
static void cl_pick(ClipE *e, const cJSON *title) {
  const cJSON *ed;
  int best = 0;
  e->vid[0] = 0;
  cJSON_ArrayForEach(ed, js_arr(js_obj(title, "primaryVideos"), "edges")) {
    const cJSON *n = js_obj(ed, "node");
    if (!n || strcmp(js_str(js_obj(n, "primaryTitle"), "id", ""), e->id))
      continue;
    const char *ct = js_str(js_obj(n, "contentType"), "id", ""), *nm = js_str(js_obj(n, "name"), "value", ""),
               *vid = js_str(n, "id", "");
    int run = (int)js_num(js_obj(n, "runtime"), "value", 0), clip = strstr(ct, "clip") != NULL, sc = 0;
    if (!*vid || strlen(vid) >= sizeof e->vid || has_ci(nm, "subtitled") || has_ci(nm, "dubbed") ||
        has_ci(nm, "interview") || has_ci(nm, "featurette") || has_ci(nm, "behind the") || has_ci(nm, "blu-ray") ||
        has_ci(nm, "announcement"))
      continue;
    if (clip && !has_ci(nm, "trailer") && run >= 20 && run <= 180 &&
        (cl_word(nm, "clip") || cl_word(nm, "scene") || cl_episode(nm) ||
         cl_starts(nm, js_str(js_obj(title, "titleText"), "text", ""))))
      sc = 1000 - abs(run - 60);
    else if (strstr(ct, "trailer") && run >= 30 && run <= 240)
      sc = 500 + (has_ci(nm, "official") ? 20 : 0);
    if (sc > best) {
      best = sc;
      cpy(e->vid, sizeof e->vid, vid);
      cpy(e->name, sizeof e->name, nm);
      e->run = run;
      e->isClip = clip;
    }
  }
  e->st = best ? CL_PICKED : CL_NONE;
  e->at = now_s();
  fprintf(stderr, "[clips] %s -> %s\n", e->id, best ? e->name : "nothing to preview");
}
static void cl_done_all(int from, int answered) {
  double t = now_s();
  for (int i = 0; i < CL_N; i++)
    if (CL[i].st == from) {
      if (answered) {
        CL[i].st = CL_NONE;
        CL[i].at = t;
      } else {
        CL[i].st = CL_EMPTY;
        CL[i].at = t;
        CL[i].retryAt = t + 20;
      }
    }
}
static void on_cl_list(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  clListBusy = 0;
  cJSON *r = st > 0 ? net_json(body) : NULL;
  const cJSON *ts = js_arr(js_obj(r, "data"), "titles"), *x;
  if (ts)
    cJSON_ArrayForEach(x, ts) {
      ClipE *e = cl_find(js_str(x, "id", ""));
      if (e && e->st == CL_LIST)
        cl_pick(e, x);
    }
  if (!ts)
    fprintf(stderr, "[clips] list failed (HTTP %d)\n", st);
  cl_done_all(CL_LIST, ts != NULL);
  cJSON_Delete(r);
}
static void on_cl_urls(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  clUrlBusy = 0;
  cJSON *r = st > 0 ? net_json(body) : NULL;
  const cJSON *vs = js_arr(js_obj(r, "data"), "videos"), *x;
  if (vs)
    cJSON_ArrayForEach(x, vs) {
      const char *vid = js_str(x, "id", "");
      ClipE *e = NULL;
      for (int i = 0; i < CL_N && !e; i++)
        if (CL[i].st == CL_URLS && !strcmp(CL[i].vid, vid))
          e = &CL[i];
      if (!e)
        continue;
      const char *p480 = "", *sd = "", *p720 = "", *p1080 = "";
      const cJSON *pu;
      cJSON_ArrayForEach(pu, js_arr(x, "playbackURLs")) {
        const char *d = js_str(pu, "videoDefinition", ""), *u = js_str(pu, "url", "");
        if (strcmp(js_str(pu, "mimeType", ""), "video/mp4") || !*u)
          continue;
        if (!strcmp(d, "DEF_480p"))
          p480 = u;
        else if (!strcmp(d, "DEF_SD"))
          sd = u;
        else if (!strcmp(d, "DEF_720p"))
          p720 = u;
        else if (!strcmp(d, "DEF_1080p"))
          p1080 = u;
      }
      const char *lo = *p480   ? p480
                       : *sd   ? sd
                       : *p720 ? p720
                               : p1080,
                 *hi = *p720 ? p720
                       : *p1080
                           ? p1080
                           : lo; /* (MP4s that open with their index: the TV starts from the first bytes, no seek) */
      if (!*lo) {
        e->st = CL_NONE;
        e->at = now_s();
        continue;
      }
      e->lo = strdup(lo);
      e->hi = strdup(hi);
      e->st = CL_READY;
      e->at = now_s();
    }
  if (!vs)
    fprintf(stderr, "[clips] addresses failed (HTTP %d)\n", st);
  cl_done_all(CL_URLS, vs != NULL);
  cJSON_Delete(r);
}
static void cl_post(const char *q, NetCb cb) {
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "query", q);
  char *body = cJSON_PrintUnformatted(b);
  cJSON_Delete(b);
  net_post_bg(IMDB_GQL, body, "application/json", "x-imdb-client-name: imdb-web-next\nUser-Agent: Mozilla/5.0", 8000,
              cb, NULL);
  free(body);
}
static void cl_pump(void) {
  double t = now_s();
  int wants = 0, picked = 0;
  for (int i = 0; i < CL_N; i++) {
    if (CL[i].st == CL_WANT) {
      if (t - CL[i].at > 5)
        CL[i].st = CL_EMPTY;
      else
        wants++;
    } else if (CL[i].st == CL_PICKED)
      picked++;
  } /* (scrolled past long ago: not asked) */
  if (wants && !clListBusy) {
    char ids[CL_BATCH * 20 + 8], q[CL_BATCH * 20 + 200];
    int n = 0, at = 0;
    for (; n < CL_BATCH; n++) {
      ClipE *b = NULL;
      for (int i = 0; i < CL_N; i++)
        if (CL[i].st == CL_WANT && (!b || CL[i].at > b->at))
          b = &CL[i];
      if (!b)
        break;
      b->st = CL_LIST;
      at += snprintf(ids + at, sizeof ids - at, "%s\"%s\"", n ? "," : "", b->id);
    } /* the latest asked go first */
    snprintf(
        q, sizeof q,
        "query{titles(ids:[%s]){id titleText{text} primaryVideos(first:50){edges{node{id name{value} runtime{value} contentType{id} primaryTitle{id}}}}}}",
        ids);
    clListBusy = 1;
    cl_post(q, on_cl_list);
  }
  if (picked && !clUrlBusy) {
    char ids[CL_BATCH * 36 + 8], q[CL_BATCH * 36 + 200];
    int n = 0, at = 0;
    for (int i = 0; i < CL_N && n < CL_BATCH; i++)
      if (CL[i].st == CL_PICKED) {
        CL[i].st = CL_URLS;
        at += snprintf(ids + at, sizeof ids - at, "%s\"%s\"", n ? "," : "", CL[i].vid);
        n++;
      }
    snprintf(q, sizeof q, "query{videos(ids:[%s]){id playbackURLs{url mimeType videoDefinition}}}", ids);
    clUrlBusy = 1;
    cl_post(q, on_cl_urls);
  }
}

/* ---- the API ----------------------------------------------------------------------------------------- */
/* type: the title's own ("movie", "series"), when it is known: TMDB lists a series and a film apart */
static unsigned find_job(const cJSON *meta, const char *imdbId, const char *type, const char *ytIds, int lowQuality,
                         int locOnly, TrailerCb cb, void *ud) {
  Job *j = calloc(1, sizeof *j);
  j->tok = nextTok++;
  j->lq = !!lowQuality;
  j->cb = cb;
  j->ud = ud;
  j->refs = 1;
  j->next = jobs;
  jobs = j;
  j->locOnly = locOnly;
  cpy(j->imdb, sizeof j->imdb, imdbId);
  cpy(j->type, sizeof j->type, type);
  int wanted = trailer_lang(j->loc, j->locRegion);
  if (wanted)
    j->own = j->nlocs = trailerloc_own(meta, j->loc, j->locRegion, j->locs, TRAILERLOC_MAX);
  if (!wanted || (!j->own && !(valid_tt(j->imdb, 5, 10) && tmdb_has_key())))
    j->loc[0] = j->locRegion[0] = 0; /* nobody to ask for one */
  snprintf(j->fallbackKey, sizeof j->fallbackKey, "%s|%s|%d", j->imdb, ytIds ? ytIds : "", j->lq);
  if (j->loc[0]) /* (what is kept under it is a trailer in that language, never the fallback) */
    snprintf(j->key, sizeof j->key, "%s|%d|%s%s%s|%s|loc", j->imdb, j->lq, j->loc, j->locRegion[0] ? "-" : "",
             j->locRegion, j->own ? j->locs[0].key : "");
  else
    cpy(j->key, sizeof j->key, j->fallbackKey);
  j->deadline =
      now_s() + 20; /* the TV can be busy (app start): slow beats failed, but never a hang on a dead upstream */
  if (locOnly && !j->loc[0]) {
    send(j, err_obj("unavailable")); /* (previews: nothing in another language to look for) */
  } else if (!use_cached(j)) {
    char buf[200];
    cpy(buf, sizeof buf, ytIds);
    char *tokenState = NULL;
    for (char *s = strtok_r(buf, ",", &tokenState); s && j->nyt < 8; s = strtok_r(NULL, ",", &tokenState))
      if (valid_yt(s))
        cpy(j->yt[j->nyt++], sizeof j->yt[0], s);
    if (j->loc[0])
      loc_begin(j);
    else
      normal_start(j);
  }
  unsigned tok = j->tok;
  job_unref(j); /* the start's own ref */
  return tok;
}
unsigned trailer_find(const char *imdbId, const char *ytIds, int lowQuality, TrailerCb cb, void *ud) {
  return find_job(NULL, imdbId, NULL, ytIds, lowQuality, 0, cb, ud);
}
/* an addon's trailer given as a plain video address (a stream with a url, not a YouTube id): played as it is */
static cJSON *direct_obj(const cJSON *t) {
  const char *u = js_str(t, "url", "");
  cJSON *o = cJSON_CreateObject();
  int hls = strstr(u, ".m3u8") != NULL;
  cJSON_AddStringToObject(o, hls ? "hls" : "url", u);
  if (hls)
    cJSON_AddStringToObject(o, "url", u);
  cJSON_AddStringToObject(o, "name", js_str(t, "title", js_str(t, "name", "Trailer")));
  cJSON_AddStringToObject(o, "source", "addon");
  return o;
}
static unsigned direct_job(const cJSON *t, const char *id, TrailerCb cb, void *ud) {
  Job *j = calloc(1, sizeof *j);
  j->tok = nextTok++;
  j->cb = cb;
  j->ud = ud;
  j->sent = 1;
  j->deliver = 1;
  j->refs = 1;
  j->next = jobs;
  jobs = j;
  j->out = direct_obj(t);
  SB_DEBUG_LOG("[trailer] %s -> the addon's own address\n", id ? id : "");
  return j->tok;
}
unsigned trailer_find_loc(const cJSON *meta, const char *imdbId, const char *type, int lowQuality, TrailerCb cb,
                          void *ud) {
  char two[3], region[3];
  int fits;
  const cJSON *t = trailer_lang(two, region) ? trailerloc_direct(meta, two, region, 0, &fits) : NULL;
  if (t && fits == TRAILERLOC_IN) /* (a preview is loaded as an MP4) */
    return direct_job(t, imdbId, cb, ud);
  return find_job(meta, imdbId, type, NULL, lowQuality, 1, cb, ud);
}
unsigned trailer_find_meta(const cJSON *meta, const char *id, int lowQuality, TrailerCb cb, void *ud) {
  char two[3] = "", region[3] = "";
  int fits;
  trailer_lang(two, region);
  const cJSON *direct = trailerloc_direct(meta, two, region, 1, &fits);
  char imdb[24], yt[128];
  trailer_imdb_id(meta, id, imdb, sizeof imdb);
  trailer_yt_ids(meta, yt, sizeof yt);
  /* (one the addon marks in another language waits: the lookup may find one in the viewer's) */
  if (direct && (!two[0] || fits != TRAILERLOC_OTHER || (!imdb[0] && !yt[0])))
    return direct_job(direct, id, cb, ud);
  if (!imdb[0] && !yt[0]) { /* nothing to look up: the answer still comes on a tick */
    Job *j = calloc(1, sizeof *j);
    j->tok = nextTok++;
    j->cb = cb;
    j->ud = ud;
    j->sent = 1;
    j->out = err_obj("unavailable");
    j->deliver = 1;
    j->refs = 1;
    j->next = jobs;
    jobs = j;
    return j->tok;
  }
  unsigned tok = find_job(meta, imdb, js_str(meta, "type", ""), yt, lowQuality, 0, cb, ud);
  if (direct && jobs && jobs->tok == tok) { /* (answers come on a tick: the job is there) */
    if (jobs->out && !*js_str(jobs->out, "url", "")) { /* known already: nothing to be found */
      cJSON_Delete(jobs->out);
      jobs->out = direct_obj(direct);
    } else
      jobs->spare = direct_obj(direct);
  }
  return tok;
}
void trailer_cancel(unsigned tok) {
  for (Job *j = jobs; j; j = j->next)
    if (j->tok == tok) {
      j->cancelled = 1;
      loc_stop(j); /* its TMDB chain ends here: no videos asked, no YouTube video resolved for a card left behind */
      return;
    }
}
void trailer_tick(void) {
  cl_pump();
  if (!jobs)
    return;
  double t = now_s();
  for (Job *j = jobs, *n; j; j = n) {
    j->refs++; /* nothing below may free it while it is looked at */
    if (j->deliver) {
      deliver(j);
      j->refs--;
    } /* the ref send() took */
    if (!j->sent && t >= j->deadline) {
      send(j, err_obj("timeout"));
      deliver(j);
      j->refs--;
    }
    if (j->locPhase && t >= j->locCapAt) { /* TMDB or the video took too long */
      if (!j->locOnly)
        loc_giveup(j); /* the usual lookup */
      else if (!j->sent)
        send(j, err_obj("timeout")); /* (a preview: IMDb's plays now, and what still comes in is kept, so the next
                                        time on this card has it) */
    }
    if (j->imdbRetryAt && t >= j->imdbRetryAt) {
      j->imdbRetryAt = 0;
      imdb_ask(j);
    }
    if (j->caps && !j->capsFired && t >= j->capsCapAt)
      caps_fin(j);
    n = j->next;
    job_unref(j);
  }
}

/* ---- what a title offers ------------------------------------------------------------------------------ */
const char *trailer_imdb_id(const cJSON *meta, const char *id, char *out, size_t cap) {
  const char *x = js_str(meta, "imdb_id", "");
  if (!*x)
    x = id ? id : "";
  if (!*x)
    x = js_str(meta, "id", "");
  char b[64];
  cpy(b, sizeof b, x);
  char *c = strchr(b, ':');
  if (c)
    *c = 0;
  cpy(out, cap, valid_tt(b, 1, 20) ? b : "");
  return out;
}
const char *trailer_yt_ids(const cJSON *meta, char *out, size_t cap) {
  Job tmp;
  memset(&tmp, 0, sizeof tmp);
  add_ids(&tmp, js_arr(meta, "trailers"));
  add_ids(&tmp, js_arr(meta, "trailerStreams"));
  out[0] = 0;
  for (int i = 0; i < tmp.nyt; i++) {
    size_t l = strlen(out);
    snprintf(out + l, cap - l, "%s%s", i ? "," : "", tmp.yt[i]);
  }
  return out;
}
int trailer_available(const cJSON *meta, const char *id) {
  char b[24];
  return cJSON_GetArraySize(js_arr(meta, "trailers")) > 0 || cJSON_GetArraySize(js_arr(meta, "trailerStreams")) > 0 ||
         *trailer_imdb_id(meta, id, b, sizeof b);
}

/* ---- captions ------------------------------------------------------------------------------------------ */
typedef struct {
  void (*cb)(Cue *, int, void *);
  void *ud;
} SubReq;
static void on_sub(int st, const unsigned char *body, size_t len, void *ud) {
  SubReq *r = ud;
  Cue *c = NULL;
  int n = 0;
  if (st >= 200 && st < 300 && len)
    n = subs_parse_any((const char *)body, &c);
  if (st < 0) {
    free(r);
    return;
  }
  r->cb(c, n, r->ud);
  free(r);
}
unsigned trailer_sub_load(const TrailerSub *s, void (*cb)(Cue *, int, void *), void *ud) {
  SubReq *r = malloc(sizeof *r);
  r->cb = cb;
  r->ud = ud;
  return net_get_hdr(s->url,
                     is_yt_host(s->url) ? "User-Agent: " YT_UA "\nAccept: */*" : "User-Agent: " WEB_UA "\nAccept: */*",
                     on_sub, r);
}
