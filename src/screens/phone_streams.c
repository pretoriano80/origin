/* A title's streams on a phone: a bottom sheet that rises over the page, with a grab handle; a finger drags it down
   to dismiss, a tap above it, the close button or Back shuts it too. At its head the name, the episode and how many
   sources came; then chips (All, one per addon) and the sort; then the list, the stream last played first and the best
   pick for this device next (when that setting is on). A row reads like a source list, not an addon's dump: the
   resolution as a badge, the release's name, pills for HDR, audio, source and codec, and the size, seeders and
   languages, all read from the stream's text by the same code the player's info chips use (core/best.c). A tap plays
   a row; a long press or the (i) opens its raw text. The lookups are the TV sheet's (core/stremio.c). */
#include "screens/phone.h"
#include "core/form.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/keys.h"
#include "core/audiolang.h"
#include "core/best.h"
#include "core/downloads.h"
#include "core/stremio.h"
#include "core/streamid.h"
#include "core/json.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define MAXG ADDONS_MAX
#define MAXI (STREAMS_MAX_KEPT + 2) /* resume and best-pick rows */
enum { R_PLAIN, R_RESUME, R_BEST };
#define SRC_MAX 60 /* streams kept per addon (the most it can show) */
typedef struct {
  char name[96];
  Stream *items;
  int n;
  Stream *src; /* what the addon sent: its rows are taken from these (derive) */
  int nsrc, nextOrd;
  signed char tier[SRC_MAX];
  int sord[SRC_MAX];
} Group;
static struct {
  int open, closing, season, episode;
  Tween k;
  unsigned tok;
  int loading, pending, asked;
  char type[16], id[64], vid[80], title[256], label[300];
  Group g[MAXG];
  int ng, per, extra;
  Stream resume;
  int hasResume;
  unsigned resumeVer; /* sb_resume_version() when S.resume was read */
  const Stream *items[MAXI];
  int kind[MAXI], group[MAXI], n;
  int filter;
  char bestSum[192], bestBadge[192]; /* bestBadge: "Hindi · 1080p · Blu-ray · Debrid" */
  Scroller list, chips;
  BestLangs langs; /* this title's audio languages */
  unsigned langVer;
  int showAll, hidden; /* showAll: "Show all sources" was tapped for this list; hidden: what the language setting hides */
  int sort; /* 0 the addons' own order, in sections; 1 best first, one list */
  int detail; /* the row whose raw text is open, -1 none */
  char raw[1400];
  Pull pull; /* the finger dragging the sheet down */
  Tween rel; /* the sheet springing back up after a short drag */
  int hasPress, pressSeen; /* a finger is on a row: which one (row_key), seen again this frame */
  unsigned long long pressKey;
  StreamTags tag[MAXI]; /* what each row shows, read once per rebuild */
} S;
static Screen sheet;

static void groups_clear(void) {
  for (int i = 0; i < S.ng; i++) {
    free(S.g[i].items);
    free(S.g[i].src);
  }
  memset(S.g, 0, sizeof S.g);
  S.ng = 0;
}
typedef struct {
  const Stream *s;
  int g, ord;
  double sc;
} Ranked;
static int ranked_cmp(const void *a, const void *b) {
  const Ranked *x = a, *y = b;
  return x->sc < y->sc ? 1 : x->sc > y->sc ? -1 : x->ord - y->ord;
}
/* best first: the score the automatic pick uses (core/best.c), plus its language tiers; what it would leave out (a
   cam, a file not cached yet) goes last */
static double rank_of(const Stream *s, double dur) {
  BestRate r;
  if (!best_rate(s, NULL, -1, dur, &r))
    return -1e9;
  int t = best_lang_tier(s, &S.langs);
  return r.sc - (r.is3d ? 1000 : 0) + (t == 0 ? 60 : t == 1 ? 30 : t == 3 ? -160 : 0);
}
static void tags_read(void) {
  for (int i = 0; i < S.n; i++)
    best_stream_tags(S.items[i], &S.langs, S.title, &S.tag[i]);
}
static void rebuild(void) {
  int n = 0;
  S.hidden = 0;
  for (int g = 0; g < S.ng; g++)
    S.hidden += best_tiers_hidden(S.g[g].tier, S.g[g].nsrc);
  if (S.hasResume && S.filter < 0) {
    S.items[n] = &S.resume;
    S.kind[n] = R_RESUME;
    S.group[n] = -1;
    n++;
  }
  int first = n;
  if (S.sort == 1) {
    static Ranked rk[MAXI];
    int m = 0;
    double dur = best_dur(sb_meta_cached(S.type, S.id), S.type);
    for (int g = 0; g < S.ng; g++) {
      if (S.filter >= 0 && g != S.filter)
        continue;
      for (int i = 0; i < S.g[g].n && m < MAXI - 2; i++, m++)
        rk[m] = (Ranked){ &S.g[g].items[i], g, m, rank_of(&S.g[g].items[i], dur) };
    }
    qsort(rk, (size_t)m, sizeof rk[0], ranked_cmp);
    for (int i = 0; i < m && n < MAXI - 1; i++) {
      S.items[n] = rk[i].s;
      S.kind[n] = R_PLAIN;
      S.group[n] = rk[i].g;
      n++;
    }
  } else
    for (int g = 0; g < S.ng && n < MAXI - 1; g++) {
      if (S.filter >= 0 && g != S.filter)
        continue;
      for (int i = 0; i < S.g[g].n && n < MAXI - 1; i++) {
        S.items[n] = &S.g[g].items[i];
        S.kind[n] = R_PLAIN;
        S.group[n] = g;
        n++;
      }
    }
  if (best_on() && S.filter < 0 && n > first) {
    BestRate r;
    const Stream *b =
        best_pick_l(S.items + first, n - first, best_dur(sb_meta_cached(S.type, S.id), S.type), NULL, -1, &r, &S.langs);
    if (b && n < MAXI) {
      if (S.sort == 1) { /* one list: the pick leaves its place and goes first */
        for (int i = first; i < n; i++)
          if (S.items[i] == b) {
            memmove(S.items + i, S.items + i + 1, (size_t)(n - i - 1) * sizeof *S.items);
            memmove(S.kind + i, S.kind + i + 1, (size_t)(n - i - 1) * sizeof *S.kind);
            memmove(S.group + i, S.group + i + 1, (size_t)(n - i - 1) * sizeof *S.group);
            n--;
            break;
          }
      }
      memmove(S.items + first + 1, S.items + first, (size_t)(n - first) * sizeof *S.items);
      memmove(S.kind + first + 1, S.kind + first, (size_t)(n - first) * sizeof *S.kind);
      memmove(S.group + first + 1, S.group + first, (size_t)(n - first) * sizeof *S.group);
      S.items[first] = b;
      S.kind[first] = R_BEST;
      S.group[first] = -1;
      n++;
      snprintf(S.bestSum, sizeof S.bestSum, "%s", r.sum);
      best_badge(&r, &S.langs, S.bestBadge, sizeof S.bestBadge);
    }
  }
  S.n = n;
  S.detail = -1;
  tags_read();
}
/* each addon's rows, the user's audio language first: as the TV sheet takes them (streams.c derive()), from what the
   addon sent, again when the languages change */
static int src_add(Group *g, const Stream *arr, int n) {
  for (int i = 0; i < n; i++) {
    int t = best_src_tier(&arr[i], &S.langs, S.showAll), at = g->nsrc;
    if (g->nsrc >= SRC_MAX) {
      at = -1; /* full: it takes the place of the last one in the worst tier, if that is worse than its own */
      for (int q = 0; q < g->nsrc; q++)
        if (g->tier[q] > t &&
            (at < 0 || g->tier[q] > g->tier[at] || (g->tier[q] == g->tier[at] && g->sord[q] > g->sord[at])))
          at = q;
      if (at < 0)
        continue;
    } else {
      Stream *s = realloc(g->src, (size_t)(g->nsrc + 1) * sizeof *s);
      if (!s)
        return 0;
      g->src = s;
      g->nsrc++;
    }
    g->src[at] = arr[i];
    g->tier[at] = (signed char)t;
    g->sord[at] = g->nextOrd++;
  }
  return 1;
}
static void derive(int gi) {
  Group *g = &S.g[gi];
  int lim = S.per + (gi < S.extra), ord[SRC_MAX], m = 0;
  for (int t = 0; t < BEST_TIER_HIDDEN; t++)
    for (int last = -1;;) {
      int pick = -1;
      for (int i = 0; i < g->nsrc; i++)
        if (g->tier[i] == t && g->sord[i] > last && (pick < 0 || g->sord[i] < g->sord[pick]))
          pick = i;
      if (pick < 0)
        break;
      ord[m++] = pick;
      last = g->sord[pick];
    }
  int k = m < lim ? m : lim;
  if (k < m && best_on()) {
    const Stream *all[SRC_MAX];
    int na = 0;
    for (int i = 0; i < g->nsrc; i++)
      if (g->tier[i] != BEST_TIER_HIDDEN)
        all[na++] = &g->src[i];
    const Stream *b =
        best_pick_l(all, na, best_dur(sb_meta_cached(S.type, S.id), S.type), NULL, -1, NULL, &S.langs);
    int bi = b ? (int)(b - g->src) : -1, kept = 0;
    for (int i = 0; i < k; i++)
      if (ord[i] == bi)
        kept = 1;
    if (bi >= 0 && !kept)
      ord[k - 1] = bi;
  }
  Stream *x = k > 0 ? realloc(g->items, (size_t)k * sizeof *x) : g->items;
  if (k > 0 && !x)
    return;
  g->items = x;
  for (int i = 0; i < k; i++)
    g->items[i] = g->src[ord[i]];
  g->n = k;
}
static void add(const Stream *arr, int n, int gi, const char *name) {
  if (gi < 0 || gi >= MAXG)
    return;
  Group *g = &S.g[gi];
  if (gi >= S.ng)
    S.ng = gi + 1;
  if (!g->name[0])
    snprintf(g->name, sizeof g->name, "%s", name ? name : T("Addon"));
  if (!src_add(g, arr, n))
    return;
  derive(gi);
  rebuild();
}
static void langs_refresh(void) {
  BestLangs L;
  audiolang_langs(S.type, S.id, &L);
  S.langVer = audiolang_version();
  if (best_langs_eq(&L, &S.langs))
    return;
  S.langs = L;
  for (int g = 0; g < S.ng; g++) {
    for (int i = 0; i < S.g[g].nsrc; i++)
      S.g[g].tier[i] = (signed char)best_src_tier(&S.g[g].src[i], &S.langs, S.showAll);
    if (S.g[g].nsrc)
      derive(g);
  }
  rebuild();
}
static void resume_load(void) {
  S.resumeVer = sb_resume_version();
  Stream r;
  if (!sb_resume_stream(S.id, S.vid, &r)) {
    S.hasResume = 0;
    return;
  }
  S.resume = r;
  S.hasResume = 1;
  snprintf(S.resume.name, sizeof S.resume.name, "%s", T("Resume last stream"));
}
static void on_part(StreamGroup *g, int gi, void *ud) {
  if ((unsigned)(uintptr_t)ud == S.tok) {
    if (S.hasResume && sb_resume_version() != S.resumeVer) /* core refreshed the saved stream before this part */
      resume_load();
    add(g->items, g->n, gi, g->name);
  }
  free(g->items);
}
static void on_done(int total, void *ud) {
  (void)total;
  if ((unsigned)(uintptr_t)ud == S.tok) {
    S.loading = 0;
    rebuild();
  }
}
static void on_ans(int pending, int count, int idx, void *ud) {
  (void)idx;
  if ((unsigned)(uintptr_t)ud == S.tok) {
    S.pending = pending;
    S.asked = count;
  }
}

static float sheet_h(void) {
  return SB_H * 0.88f;
}
/* the finger lifted: a drag past a quarter of the sheet, or a quick flick down, dismisses it from where it is; less
   springs it back, and so does a touch the system cancelled */
static void pull_end(float dy, float v) {
  float H = sheet_h();
  S.pull.dy = 0;
  if (!S.pull.cancelled && (dy > H * 0.25f || (v > 700 && dy > 12))) {
    tween_set(&S.rel, 0);
    tween_set(&S.k, 1 - dy / H);
    phone_streams_close();
  } else {
    tween_set(&S.rel, dy);
    tween_to(&S.rel, 0, 0.25f, EASE_STD);
  }
}
void phone_streams_show(const char *type, const char *id, const char *vid, const char *title, const char *label,
                        int season, int episode) {
  groups_clear();
  S.showAll = 0;
  S.hidden = 0;
  memset(S.items, 0, sizeof S.items);
  S.n = 0;
  S.filter = -1;
  S.detail = -1;
  S.hasPress = 0;
  S.pull.end = pull_end;
  S.pull.dy = 0;
  tween_set(&S.rel, 0);
  S.bestSum[0] = S.bestBadge[0] = 0;
  S.pending = 0;
  S.asked = 0;
  int na = sb_stream_addons(type, vid, NULL, ADDONS_MAX);
  S.per = na > STREAMS_MAX_KEPT / 60 ? STREAMS_MAX_KEPT / na : 60;
  S.extra = S.per < 60 ? STREAMS_MAX_KEPT % na : 0;
  snprintf(S.type, sizeof S.type, "%s", type);
  snprintf(S.id, sizeof S.id, "%s", id);
  snprintf(S.vid, sizeof S.vid, "%s", vid);
  audiolang_prefetch(S.type, S.id);
  audiolang_langs(S.type, S.id, &S.langs);
  S.langVer = audiolang_version();
  snprintf(S.title, sizeof S.title, "%s", title ? title : "");
  snprintf(S.label, sizeof S.label, "%s", label ? label : "");
  S.season = season;
  S.episode = episode;
  resume_load();
  S.open = 1;
  S.closing = 0;
  S.loading = 1;
  S.tok++;
  tween_to(&S.k, 1, 0.3f, EASE_STD);
  scroller_set(&S.list, 0);
  scroller_set(&S.chips, 0);
  rebuild();
  sheet.light = 1;
  app_overlay = &sheet;
  sb_streams_ex(type, vid, on_part, on_done, on_ans, (void *)(uintptr_t)S.tok);
}
/* the player's failure screen asks for the list: the episode's label is read from the videos the player holds */
void phone_streams_open_for(const char *type, const char *id, const char *vid, const char *title,
                            const struct cJSON *videos) {
  char lb[300] = "";
  int season = -1, episode = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos)
    if (!strcmp(js_str(v, "id", ""), vid) && strcmp(vid, id)) {
      int sn = (int)js_num(v, "season", 0), ep = (int)js_num(v, "episode", js_num(v, "number", 0));
      const char *n = js_str(v, "name", js_str(v, "title", ""));
      season = sn;
      episode = ep;
      snprintf(lb, sizeof lb, "%s%s%s", Tep(sn, ep, " \xc2\xb7 "), *n ? "  \xc2\xb7  " : "", n);
      break;
    }
  phone_streams_show(type, id, vid, title, lb, season, episode);
}
void phone_streams_close(void) {
  if (!S.open || S.closing)
    return;
  S.closing = 1;
  S.tok++;
  tween_to(&S.k, 0, 0.22f, EASE_CSS_EASEIN);
}
int phone_streams_on(void) {
  return S.open && !S.closing;
}
static void close_act(int a, int b) {
  (void)a;
  (void)b;
  phone_streams_close();
}
static void chip_act(int g, int b) {
  (void)b;
  if (g != S.filter)
    plat_haptic(HAPTIC_TICK);
  S.filter = g;
  rebuild();
  scroller_set(&S.list, 0);
}
/* Which row a finger is on is a source, not a place: the list re-sorts when a later addon answers, and a tap or a long
   press is resolved when it lifts, by position. The row drawn under the finger is remembered by what it is (kind and
   the stream's own text) and the action goes to that one, wherever it is by then; when it is gone the tap does nothing. */
static unsigned long long row_key(int i) {
  unsigned long long h = 1469598103934665603ULL ^ (unsigned)S.kind[i];
  const Stream *s = S.items[i];
  const char *f[] = { s->addon, s->name, s->title, s->url, s->ext, s->hash };
  for (size_t q = 0; q < sizeof f / sizeof f[0]; q++) {
    for (const unsigned char *p = (const unsigned char *)f[q]; *p; p++)
      h = (h ^ *p) * 1099511628211ULL;
    h = (h ^ 0xff) * 1099511628211ULL;
  }
  return h;
}
static int row_now(int i) {
  if (!S.hasPress)
    return i;
  if (i >= 0 && i < S.n && row_key(i) == S.pressKey)
    return i;
  for (int j = 0; j < S.n; j++)
    if (row_key(j) == S.pressKey)
      return j;
  return -1;
}
static void play_act(int i, int b) {
  (void)b;
  i = row_now(i);
  if (i < 0 || i >= S.n)
    return;
  Stream s = *S.items[i];
  if (!s.url[0] && s.ext[0] && !app_opens_here(s.ext)) {
    if (!plat_open_url(s.ext))
      toast(T("Could not open the link"), 2000, NULL);
    return;
  } /* a web page: the phone's browser */
  S.open = 0;
  S.closing = 0;
  if (app_overlay == &sheet)
    app_overlay = NULL;
  tween_set(&S.k, 0);
  if (S.kind[i] != R_PLAIN) /* the last played and the best rows: chosen by the app, a failure moves on by itself */
    S.kind[i] == R_BEST ? app_play_best(&s, S.type, S.id, S.vid, 0) : app_play_auto(&s, S.type, S.id, S.vid, 0);
  else {
    s.picked = 1;
    app_play(&s, S.type, S.id, S.vid, 0);
  }
}

static int downloadable(int i) {
  return downloads_enabled() && S.kind[i] != R_RESUME && !sb_live_play(S.type, S.id, S.vid) &&
         downloads_eligible(S.items[i]);
}

static void download_act(int i, int b) {
  (void)b;
  i = row_now(i);
  if (i < 0 || i >= S.n || !downloadable(i))
    return;
  Download d = { .season = S.season, .episode = S.episode };
  snprintf(d.type, sizeof d.type, "%s", S.type);
  snprintf(d.id, sizeof d.id, "%s", S.id);
  snprintf(d.vid, sizeof d.vid, "%s", S.vid);
  snprintf(d.title, sizeof d.title, "%s", S.title);
  snprintf(d.label, sizeof d.label, "%s", S.label);
  int result = downloads_add(&d, S.items[i], 0);
  toast(T(result == DL_ADD_OK       ? "Added to Downloads"
          : result == DL_ADD_EXISTS ? "Already in Downloads"
                                    : "Could not add download"),
        2200, NULL);
}

static int key(int k) {
  if (k == K_BACK)
    phone_streams_close();
  return 1;
}
static void tick(float dt) {
  tween_tick(&S.k, dt);
  tween_tick(&S.rel, dt);
  scroller_tick(&S.list, dt);
  scroller_tick(&S.chips, dt);
  if (S.open && !S.closing && audiolang_version() != S.langVer)
    langs_refresh(); /* the title's original language came in */
  if (S.closing && S.k.v <= 0.001f) {
    S.open = S.closing = 0;
    groups_clear();
    S.n = 0;
    if (app_overlay == &sheet)
      app_overlay = NULL;
  }
}

/* ---- the rows ---- */
#define ROW_PAD 12.0f
#define BADGE_W 46.0f
#define BADGE_H 26.0f
#define SEC_H 30.0f /* an addon's section head */
#define PILL_H 20.0f

/* the extra pills a row shows: HDR first (lit), then the sound, the source, the codec */
typedef struct {
  char t[24];
  int hot;
} RowPill;
static int pills_of(const StreamTags *g, RowPill *p, int max) {
  int n = 0;
  char hdr[32];
  snprintf(hdr, sizeof hdr, "%s", g->hdr);
  for (char *q = hdr; *q && n < max;) {
    char *e = strstr(q, " \xc2\xb7 ");
    if (e)
      *e = 0;
    snprintf(p[n].t, sizeof p[n].t, "%s", q);
    p[n++].hot = 1;
    if (!e)
      break;
    q = e + 4;
  }
  if (g->audio[0] && n < max) { /* "EAC3 Atmos 5.1" as the sound's name on a box: "DD+ Atmos 5.1" */
    const char *a = g->audio;
    if (!strncmp(a, "EAC3", 4))
      snprintf(p[n].t, sizeof p[n].t, "DD+%s", a + 4);
    else if (!strncmp(a, "AC3", 3))
      snprintf(p[n].t, sizeof p[n].t, "DD%s", a + 3);
    else
      snprintf(p[n].t, sizeof p[n].t, "%s", a);
    p[n++].hot = 0;
  }
  if (g->source[0] && n < max) {
    snprintf(p[n].t, sizeof p[n].t, "%s", g->source);
    p[n++].hot = 0;
  }
  if (g->codec[0] && n < max) {
    snprintf(p[n].t, sizeof p[n].t, "%s", g->codec);
    p[n++].hot = 0;
  }
  return n;
}
static void size_text(double mb, char *out, size_t cap) {
  if (mb >= 1024)
    snprintf(out, cap, "%.1f GB", mb / 1024);
  else if (mb > 0)
    snprintf(out, cap, "%.0f MB", mb);
  else
    out[0] = 0;
}
/* the line under the pills: "21.3 GB · 15 seeds · ES · EN · Torrentio" (the addon when rows are not in its section) */
static void meta_text(int i, int withAddon, char *out, size_t cap) {
  const Stream *s = S.items[i];
  const StreamTags *g = &S.tag[i];
  char b[48], parts[5][96];
  int n = 0;
  size_text(g->sizeMB, b, sizeof b);
  if (b[0])
    snprintf(parts[n++], 96, "%s", b);
  if (g->seeds >= 0) {
    snprintf(parts[n++], 96, "%s", g->seeds == 1 ? T("1 seed") : Tn("{n} seeds", g->seeds));
  }
  if (g->langs[0])
    snprintf(parts[n++], 96, "%s", g->langs);
  else if (g->multi)
    snprintf(parts[n++], 96, "%s", T("Multi"));
  if (!s->url[0] && s->ext[0] && !app_opens_here(s->ext))
    snprintf(parts[n++], 96, "%s", T("Opens in your browser"));
  if (withAddon && s->addon[0])
    snprintf(parts[n++], 96, "%s", s->addon);
  size_t k = 0;
  out[0] = 0;
  for (int q = 0; q < n && k + 1 < cap; q++)
    k += (size_t)snprintf(out + k, cap - k, "%s%s", q ? "  \xc2\xb7  " : "", parts[q]);
}
static float row_h(int i) {
  const StreamTags *g = &S.tag[i];
  RowPill p[8];
  int np = pills_of(g, p, 8);
  float h = ROW_PAD + (S.kind[i] != R_PLAIN ? 16 : 0) + 20 + (np ? 4 + PILL_H : 0) + 4 + 18 + ROW_PAD;
  float min = ROW_PAD + BADGE_H + 6 + 16 + ROW_PAD;
  if (downloadable(i))
    min = 88; /* two buttons at its right: the (i), and the download under it */
  if (h < min)
    h = min;
  if (S.detail == i) {
    h += 10 + 4 * 18 + 8;
  }
  return h;
}
static void sort_act(int a, int b) {
  (void)a;
  (void)b;
  S.sort = !S.sort;
  rebuild();
  scroller_set(&S.list, 0);
}
static void detail_act(int i, int b) {
  (void)b;
  i = row_now(i);
  if (i < 0 || i >= S.n)
    return;
  S.detail = S.detail == i ? -1 : i;
  if (S.detail == i)
    best_raw_text(S.items[i], S.raw, sizeof S.raw);
}
/* "Show all sources": what the language setting hid is listed for this list (the setting itself is kept) */
static void show_all_act(int a, int b) {
  (void)a;
  (void)b;
  S.showAll = 1;
  for (int g = 0; g < S.ng; g++) {
    for (int i = 0; i < S.g[g].nsrc; i++)
      S.g[g].tier[i] = (signed char)best_src_tier(&S.g[g].src[i], &S.langs, S.showAll);
    if (S.g[g].nsrc)
      derive(g);
  }
  rebuild();
}
static void retry_act(int a, int b) {
  (void)a;
  (void)b;
  char type[16], id[64], vid[80], title[256], label[300];
  snprintf(type, sizeof type, "%s", S.type);
  snprintf(id, sizeof id, "%s", S.id);
  snprintf(vid, sizeof vid, "%s", S.vid);
  snprintf(title, sizeof title, "%s", S.title);
  snprintf(label, sizeof label, "%s", S.label);
  phone_streams_show(type, id, vid, title, label, S.season, S.episode);
}
static void draw_badge(const StreamTags *g, float x, float y) {
  int k4 = !strcmp(g->res, "4K") || !strcmp(g->res, "8K"), hd = !strcmp(g->res, "1080p") || !strcmp(g->res, "1440p");
  gfx_rrect(x, y, BADGE_W, BADGE_H, 7, k4 ? ACC : WHITE_A(hd ? 44 : 22));
  const char *t = g->res[0] ? g->res : "\xe2\x80\x94";
  text_draw(t, x + BADGE_W / 2, y + BADGE_H / 2 - text_line_height(13) / 2.0f, 13, 800,
            k4          ? ACC_FG
            : g->res[0] ? PH_TXT
                        : PH_TXT2,
            0, BADGE_W - 6, ALIGN_CENTER);
}
static void draw_row(int i, float x, float y, float W, float h, int withAddon) {
  const Stream *s = S.items[i];
  const StreamTags *g = &S.tag[i];
  float cw = W - 2 * PH_M, cx = x + PH_M, tx = cx + ROW_PAD + BADGE_W + 12, rw = cw - (tx - cx) - ROW_PAD - 26;
  int pr = touch_pressed(NULL, play_act, i, 0), sp = S.kind[i] != R_PLAIN;
  int dl = downloadable(i), dp = dl && touch_pressed(NULL, download_act, i, 0);
  int on = pr || dp || touch_pressed(NULL, detail_act, i, 0); /* the row, or a button of it */
  if (on && !S.hasPress) { /* the finger just came down on this row */
    S.hasPress = 1;
    S.pressKey = row_key(i);
  }
  S.pressSeen |= on;
  gfx_rrect(cx, y, cw, h - 8, 12, pr ? WHITE_A(34) : sp ? col_alpha(ACC | 0xff000000u, 0.22f) : WHITE_A(10));
  draw_badge(g, cx + ROW_PAD, y + ROW_PAD);
  const char *cache = stream_cache_icon(s);
  float by = y + ROW_PAD + BADGE_H + 6;
  if (cache)
    icon_draw(cache, cx + ROW_PAD + BADGE_W / 2 - 8, by, 16, s->cache == STREAM_CACHE_READY ? ACC : PH_TXT2);
  else if (s->p2p)
    text_draw(T("P2P"), cx + ROW_PAD + BADGE_W / 2, by, 11, 700, PH_TXT2, 0, BADGE_W, ALIGN_CENTER);
  float ty = y + ROW_PAD;
  if (sp) {
    text_draw(S.kind[i] == R_RESUME ? T("Last played") : T("Best for this device"), tx, ty, 11, 800,
              col_mix(ACC, 0xffffffffu, 0.35f), 0.2f, rw, ALIGN_LEFT);
    ty += 16;
  }
  const char *nm = g->release[0] ? g->release : s->name[0] ? s->name : s->addon;
  text_draw(nm, tx, ty + (20 - text_line_height(14)) / 2.0f, 14, 700, PH_TXT, 0, rw, ALIGN_LEFT);
  ty += 24;
  RowPill p[8];
  int np = pills_of(g, p, 8);
  if (np) {
    float px = tx;
    for (int q = 0; q < np; q++) {
      float w = text_width(p[q].t, 11, 700, 0) + 14;
      if (px + w > tx + rw + 24)
        break;
      gfx_rrect(px, ty, w, PILL_H, 6, p[q].hot ? col_alpha(ACC | 0xff000000u, 0.34f) : WHITE_A(20));
      text_draw(p[q].t, px + 7, ty + (PILL_H - text_line_height(11)) / 2.0f, 11, 700, p[q].hot ? PH_TXT : PH_TXT2, 0, 0,
                ALIGN_LEFT);
      px += w + 4;
    }
    ty += PILL_H + 4;
  }
  char meta[300];
  meta_text(i, withAddon || sp, meta, sizeof meta);
  text_draw(meta, tx, ty + (18 - text_line_height(PH_TX_SMALL)) / 2.0f, PH_TX_SMALL, 500, PH_TXT2, 0, rw + 24,
            ALIGN_LEFT);
  ty += 18;
  if (S.detail == i) {
    gfx_rect(tx, ty + 5, rw + 24, 1, WHITE_A(30));
    text_draw_wrapped(S.raw, tx, ty + 10, rw + 24, 4, PH_TX_SMALL, 400, PH_TXT2, 0, ALIGN_LEFT, 18);
  }
  /* the (i): the raw text (a long press does it too) */
  icon_draw("ph_info", cx + cw - ROW_PAD - 18, y + ROW_PAD + 2, 18, S.detail == i ? PH_TXT : PH_TXT2);
  hit_add_hold(cx, y, cw, h - 8, NULL, play_act, detail_act, i, 0);
  hit_act(cx + cw - 52, y, 52, 44, detail_act, i, 0);
  if (dl) {
    icon_draw("ph_download", cx + cw - ROW_PAD - 20, y + 54, 22, dp ? ACC : PH_TXT);
    hit_act(cx + cw - 52, y + 44, 52, 44, download_act, i, 0);
  }
}
static void draw_skeleton(float x, float y, float W, int n) {
  for (int q = 0; q < n; q++) {
    float cx = x + PH_M, cw = W - 2 * PH_M, ty = y + q * 80;
    gfx_rrect(cx, ty, cw, 72, 12, WHITE_A(10));
    ph_box(cx + ROW_PAD, ty + ROW_PAD, BADGE_W, BADGE_H, 7);
    ph_box(cx + ROW_PAD + BADGE_W + 12, ty + 16, (cw - 100) * 0.8f, 12, 6);
    ph_box(cx + ROW_PAD + BADGE_W + 12, ty + 40, (cw - 100) * 0.5f, 10, 5);
  }
}
static void draw_page(void) {
  if (!S.open)
    return;
  float k = S.k.v, H = sheet_h();
  float dy = S.pull.drag ? S.pull.dy : S.rel.v;
  if (dy < 0)
    dy = 0;
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(150 * k * (1 - dy / H))));
  float top = SB_H - H * k + dy, W = SB_W, x0 = 0;
  float safeTop = phone_top_inset(), bottom = phone_bottom();
  if (top < safeTop + dy)
    top = safeTop + dy;
  if (W > 640) {
    x0 = (SB_W - 640) / 2;
    W = 640;
  } /* a tablet: a column in the middle */
  hit_act(0, 0, SB_W, top, close_act, 0, 0);
  gfx_rrect(x0, top, W, H + 20, 18, PH_SURF);
  hit_shield(x0, top, W, H);
  touch_pull(x0, top, W, H, &S.pull);
  gfx_rrect(x0 + W / 2 - 18, top + 8, 36, 5, 2.5f, WHITE_A(70)); /* the grab handle */
  /* the head: the title, then the episode and how many sources came */
  float y = top + 24;
  text_draw(S.title, x0 + PH_M, y, PH_TX_ROW + 1, 800, PH_TXT, -0.2f, W - 2 * PH_M - 100, ALIGN_LEFT);
  float cxb = x0 + W - PH_M - 22, cyb = top + 36;
  int pr = touch_pressed(NULL, close_act, 0, 0);
  gfx_circle(cxb, cyb, 16, pr ? WHITE_A(60) : WHITE_A(22));
  icon_draw("ph_close", cxb - 10, cyb - 10, 20, PH_TXT);
  hit_act(cxb - 22, cyb - 22, 44, 44, close_act, 0, 0);
  float cxr = cxb - 44; /* the addons asked again, beside it; faint while they are being asked */
  if (!S.loading) {
    gfx_circle(cxr, cyb, 16, touch_pressed(NULL, retry_act, 0, 1) ? WHITE_A(60) : WHITE_A(22));
    hit_act(cxr - 22, cyb - 22, 44, 44, retry_act, 0, 1);
  }
  icon_draw("refresh", cxr - 10, cyb - 10, 20, WHITE_A(S.loading ? 70 : 255));
  y += 26;
  int found = 0; /* the addons' rows: the last played one is there before any addon answers */
  for (int i = 0; i < S.n; i++)
    found += S.kind[i] == R_PLAIN;
  {
    char sub[340];
    /* how many there are is never cut: the episode's name gives way */
    snprintf(sub, sizeof sub, "%s%s", S.label[0] && found > 0 ? "  \xc2\xb7  " : "",
             found > 0 ? Tn("{n} found", found) : "");
    float room = W - 2 * PH_M - 100, sw = sub[0] ? text_width(sub, PH_TX_SMALL + 1, 500, 0) : 0, at = 0;
    if (S.label[0]) {
      at = fminf(text_width(S.label, PH_TX_SMALL + 1, 500, 0), fmaxf(40, room - sw));
      text_draw(S.label, x0 + PH_M, y, PH_TX_SMALL + 1, 500, PH_TXT2, 0, at + 1, ALIGN_LEFT);
    }
    if (sub[0])
      text_draw(sub, x0 + PH_M + at, y, PH_TX_SMALL + 1, 500, PH_TXT2, 0, room - at + 1, ALIGN_LEFT);
    y += 22;
  }
  /* the chips (a 36 dp look on a 44 dp target) and, at the right, the sort */
  {
    const char *sl = T(S.sort ? "Best first" : "By addon");
    float sw = text_width(sl, PH_TX_SMALL + 1, 700, 0) + 38, sx = x0 + W - PH_M - sw, cw = S.n > 1 ? sx - x0 - 8 : W;
    float cx = x0 + PH_M - S.chips.off, c0 = cx;
    touch_region(x0, y - 4, cw, 44, &S.chips, NULL);
    gfx_clip_push(x0, y - 4, cw, 44);
    for (int g = -1; g < S.ng; g++) {
      if (g >= 0 && !S.g[g].n)
        continue;
      const char *t = g < 0 ? T("All") : S.g[g].name;
      float w = text_width(t, PH_TX_SMALL + 1, 700, 0) + 28;
      if (w > 200)
        w = 200;
      if (cx + w > x0 && cx < x0 + cw) {
        int on = S.filter == g, p = touch_pressed(NULL, chip_act, g, 0);
        gfx_rrect(cx, y, w, 36, 18, on ? WHITE_A(255) : p ? WHITE_A(50) : WHITE_A(22));
        text_draw(t, cx + w / 2, y + 18 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 700,
                  on ? RGB(18, 18, 20) : PH_TXT, 0, w - 16, ALIGN_CENTER);
        hit_act(cx, y - 4, w, 44, chip_act, g, 0);
      }
      cx += w + 8;
    }
    gfx_clip_pop();
    scroller_limits(&S.chips, 0, cx - c0 - 8 + 2 * PH_M - cw);
    if (S.n > 1) {
      gfx_rrect_h(sx - 24, y, 24, 36, 0, col_alpha(PH_SURF, 0), PH_SURF);
      gfx_rect(sx - 2, y, W - (sx - x0) + 2, 36, PH_SURF);
      int sp = touch_pressed(NULL, sort_act, 0, 0);
      gfx_rrect(sx, y, sw, 36, 18, sp ? WHITE_A(50) : WHITE_A(22));
      icon_draw("ph_down", sx + 8, y + 8, 20, PH_TXT2);
      text_draw(sl, sx + 28, y + 18 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 700, PH_TXT, 0,
                sw - 34, ALIGN_LEFT);
      hit_act(sx, y - 4, sw, 44, sort_act, 0, 0);
    }
    y += 44;
  }
  /* how far the addons have answered: a thin line over the list while it waits, running when none has yet */
  if (S.loading) {
    float f = S.asked ? (float)(S.asked - S.pending) / (float)S.asked : 0;
    gfx_rect(x0 + PH_M, y - 1, W - 2 * PH_M, 2, WHITE_A(18));
    if (S.asked)
      gfx_rect(x0 + PH_M, y - 1, (W - 2 * PH_M) * f, 2, ACC);
    else {
      float t = (float)fmod(app_now() * 0.9, 1.0), bw = (W - 2 * PH_M) * 0.3f;
      gfx_clip_push(x0 + PH_M, y - 1, W - 2 * PH_M, 2);
      gfx_rect(x0 + PH_M + (W - 2 * PH_M + bw) * t - bw, y - 1, bw, 2, ACC);
      gfx_clip_pop();
    }
    touch_note_moving();
  }
  /* the list */
  float ly = y, lh = bottom - y;
  touch_region(x0, ly, W, lh, NULL, &S.list);
  gfx_clip_push(x0, ly, W, lh);
  float yy = ly - S.list.off + 6;
  S.pressSeen = 0;
  int sections = S.sort == 0 && S.filter < 0 && S.ng > 1;
  for (int i = 0; i < S.n; i++) {
    float sh = 0;
    if (sections && S.kind[i] == R_PLAIN && S.group[i] >= 0 &&
        (i == 0 || S.group[i] != S.group[i - 1] || S.kind[i - 1] != R_PLAIN))
      sh = SEC_H;
    float h = row_h(i) + 8;
    if (yy + sh + h > ly && yy < bottom) {
      if (sh)
        text_draw(S.g[S.group[i]].name, x0 + PH_M + 4, yy + 8, PH_TX_SMALL, 700, PH_TXT2, 0.2f, W - 2 * PH_M,
                  ALIGN_LEFT);
      draw_row(i, x0, yy + sh, W, h, !sections);
    }
    yy += sh + h;
  }
  if (!S.pressSeen) /* no finger on a row any more */
    S.hasPress = 0;
  if (S.loading && !S.n) {
    draw_skeleton(x0, yy, W, 4);
    yy += 4 * 80;
    char m[120];
    snprintf(m, sizeof m, "%s (%d)", T("Asking your addons"), S.pending);
    text_draw(m, x0 + W / 2, yy + 4, PH_TX_BODY, 600, PH_TXT2, 0, W - 32, ALIGN_CENTER);
    yy += 36;
  } else if (S.loading) {
    char m[120];
    snprintf(m, sizeof m, "%s (%d)", T("Asking your addons"), S.pending);
    text_draw(m, x0 + W / 2, yy + 8, PH_TX_BODY, 600, PH_TXT2, 0, W - 32, ALIGN_CENTER);
    yy += 40;
  } else if (!found && S.filter < 0 && S.hidden > 0 && !S.showAll) { /* every stream that came is in a language left out by Settings */
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d", S.hidden);
    float cy = yy + 56;
    cy += phone_say(T("No sources in your languages"), x0 + W / 2, cy, W - 48, PH_TX_ROW + 1, 800);
    int nl = text_draw_wrapped(T1("All {n} sources are in other languages than the ones you chose in Settings", "n", cnt),
                               x0 + W / 2, cy + 30, W - 64, 4, PH_TX_BODY, 400, PH_TXT2, 0, ALIGN_CENTER, 20);
    float bw = fmaxf(160, text_width(T("Show all sources"), PH_TX_BODY, 700, 0) + 64);
    phone_button(T("Show all sources"), "eye", x0 + W / 2 - bw / 2, cy + 30 + nl * 20 + 20, bw, 44, 1, show_all_act, 0, 0);
    yy = cy + 30 + nl * 20 + 90;
  } else if (!found) { /* (a last played row alone is not a list) */
    int none = sb_stream_addons(S.type, S.vid, NULL, ADDONS_MAX) == 0;
    float cy = yy + 56;
    cy += phone_say(T("No streams found."), x0 + W / 2, cy, W - 48, PH_TX_ROW + 1, 800);
    int nl = text_draw_wrapped(
        none
            ? T("None of your addons offers streams for this title.")
            : T("Your addons found nothing for this title, or could not be reached. Check your connection and try again."),
        x0 + W / 2, cy + 30, W - 64, 4, PH_TX_BODY, 400, PH_TXT2, 0, ALIGN_CENTER, 20);
    if (!none) {
      float bw = fmaxf(160, text_width(T("Try again"), PH_TX_BODY, 700, 0) + 64);
      phone_button(T("Try again"), "restart", x0 + W / 2 - bw / 2, cy + 30 + nl * 20 + 20, bw, 44, 1, retry_act, 0, 0);
    }
    yy = cy + 30 + nl * 20 + 90;
  }
  gfx_clip_pop();
  scroller_limits(&S.list, 0, yy + S.list.off - ly + 16 - lh);
}
static void draw(void) {
  int m = ph_mirror_begin();
  draw_page();
  ph_mirror_end(m);
}
static Screen sheet = { NULL, NULL, key, tick, draw, NULL, NULL, NULL, NULL };
