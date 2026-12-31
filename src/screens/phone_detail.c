/* A title's page on a phone: its picture across the top, the name (its logo when there is one), the year and length,
   Play (the best stream when that setting is on, else the list), Streams, My List, Trailer, Watched, the story, the
   cast's names, and for a series its seasons and episodes. The page scrolls; a tap on an episode plays it, a long
   press lists its streams. The data is the TV page's (the addons' details, the library, the best pick). */
#include "screens/phone.h"
#include "screens/player.h"
#include "screens/detail.h"
#include "screens/faces.h"
#include "screens/profiles.h"
#include "screens/similar.h"
#include "core/form.h"
#include "platform/plat.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/json.h"
#include "core/best.h"
#include "core/tmdb.h"
#include "core/downloads.h"
#include "core/stremio.h"
#include "core/upnext.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/img.h"
#include "ui/widgets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAXS 40
typedef struct {
  int n;
  const cJSON **eps;
  int neps;
} Season;
/* a story opened out. The text module wraps 12 lines at most, so it is drawn in pieces of that many, one under the
   other; where each starts is kept while the text, the width and the letters' size stay the same */
#define STORY_PIECES 16
typedef struct {
  unsigned key;
  float w, lh;
  int n, lines;
  int nl[STORY_PIECES];
  size_t from[STORY_PIECES + 1];
} Story;
static struct {
  DetailParams p;
  cJSON *meta;
  unsigned gen;
  Item it;
  Season s[MAXS];
  int ns, si;
  int siToView; /* the season's pill is to be brought into view */
  int *watched;
  unsigned watchedVer;
  int seenAll; /* a series: its Watched button's state (made with the flags above) */
  const cJSON *const *vids;
  int nvids;
  Scroller page, seasons;
  float placeW, placePart; /* the window's width when last drawn, and how much of the episode under the bar is gone */
  int placeEp; /* that episode, -1: the page is not down to them */
  int descOpen, locDone, failed;
  char epOpen[128]; /* the episode whose whole story is shown */
  int epTurn; /* the episode whose story is to open or close, counted from 1 */
  Story story, epStory;
  int seasonDownload, unwatchedOnly, downloadQuality;
  TmdbWait tw;
  Scroller castRow, related;
  int ncast, wantRelated;
  char names[8][128], photos[8][512];
  char now[2][160]; /* a channel: the programme on now and the next one */
  time_t nowAt;
} D;
static float CL = PH_M, CW = 360; /* the column the page's words and rows sit in: the page's width, to 680 dp */
static int is_series(void);
static int is_tv(void) { /* a channel that plays itself (sb_live_play): no seasons (a "tv" one's videos are the
                            programme), no trailer, nothing to mark watched. A "channel" with videos is episodic */
  return sb_live_play(D.p.it.type, D.p.it.id, js_str(js_obj(D.meta, "behaviorHints"), "defaultVideoId", NULL)) &&
         !is_series();
}
static int is_series(void) {
  if (!strcmp(D.p.it.type, "tv"))
    return 0;
  if (!strcmp(D.p.it.type, "series"))
    return 1;
  if (!D.meta || !strcmp(D.p.it.type, "movie") || js_str(js_obj(D.meta, "behaviorHints"), "defaultVideoId", NULL))
    return 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, js_arr(D.meta, "videos")) {
    const char *id = js_str(v, "id", "");
    if (*id && strcmp(id, D.p.it.id))
      return 1;
  }
  return 0;
}
static const char *ID(void) {
  return D.p.it.id;
}
static const char *film_vid(void) {
  if (is_tv())
    return ID();
  const char *dv = js_str(js_obj(D.meta, "behaviorHints"), "defaultVideoId", NULL);
  return dv && *dv ? dv : ID();
}
static int cmp_ep(const void *a, const void *b) {
  const cJSON *x = *(const cJSON **)a, *y = *(const cJSON **)b;
  double ex = js_num(x, "episode", js_num(x, "number", 0)), ey = js_num(y, "episode", js_num(y, "number", 0));
  return ex < ey ? -1 : ex > ey;
}
static void seasons_free(void) {
  for (int i = 0; i < D.ns; i++)
    free(D.s[i].eps);
  D.ns = 0;
  D.si = 0;
}
static void build_seasons(void) {
  seasons_free();
  const cJSON *v;
  cJSON_ArrayForEach(v, js_arr(D.meta, "videos")) {
    int sn = (int)js_num(v, "season", 0), k = -1;
    for (int i = 0; i < D.ns; i++)
      if (D.s[i].n == sn) {
        k = i;
        break;
      }
    if (k < 0) {
      if (D.ns >= MAXS)
        continue;
      k = D.ns++;
      D.s[k].n = sn;
      D.s[k].eps = NULL;
      D.s[k].neps = 0;
    }
    Season *s = &D.s[k];
    const cJSON **g = realloc(s->eps, (size_t)(s->neps + 1) * sizeof *g);
    if (!g)
      continue;
    s->eps = g;
    s->eps[s->neps++] = v;
  }
  for (int i = 1; i < D.ns; i++)
    for (int j = i; j > 0; j--) {
      int a = D.s[j - 1].n, b = D.s[j].n;
      if ((a == 0 && b != 0) || (a != 0 && b != 0 && a > b)) {
        Season t = D.s[j];
        D.s[j] = D.s[j - 1];
        D.s[j - 1] = t;
      } else
        break;
    }
  for (int i = 0; i < D.ns; i++)
    qsort(D.s[i].eps, (size_t)D.s[i].neps, sizeof *D.s[i].eps, cmp_ep);
  /* the season being watched */
  const char *cur = js_str(js_obj(lib_get(ID()), "state"), "video_id", "");
  for (int i = 0; i < D.ns && *cur; i++)
    for (int e = 0; e < D.s[i].neps; e++)
      if (!strcmp(js_str(D.s[i].eps[e], "id", ""), cur))
        D.si = i;
  D.siToView = 1;
}
static int unreleased(const cJSON *v) { /* (by the time it airs, as the countdown on its card) */
  time_t at;
  return sb_video_release_at(v, &at) && at > time(NULL);
}
static void watched_check(void) { /* one flag per video, made again when the library moves */
  if (!D.meta || D.watchedVer == lib_version() + 1)
    return;
  D.watchedVer = lib_version() + 1;
  const cJSON *videos = js_arr(D.meta, "videos");
  int n = cJSON_GetArraySize((cJSON *)videos);
  free(D.watched);
  D.watched = n ? calloc((size_t)n, sizeof(int)) : NULL;
  cJSON *lit = lib_get(ID());
  if (lit && D.watched)
    lib_ep_watched_map(lit, videos, D.watched);
  /* (a walk over every episode, with the account's marks unpacked: not for each frame) */
  D.seenAll = is_series() && lib_series_watched(lit, videos);
}
static int ep_watched(const cJSON *v) {
  if (!D.watched)
    return 0;
  int i = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, js_arr(D.meta, "videos")) {
    if (x == v)
      return D.watched[i];
    i++;
  }
  return 0;
}
static void face_ready(int i, const char *id, const char *img, void *ud) {
  (void)id;
  if ((unsigned)(uintptr_t)ud == D.gen && i >= 0 && i < D.ncast)
    snprintf(D.photos[i], sizeof D.photos[i], "%s", img);
}
static void make_cast(void) {
  const char *names[8];
  int n = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, js_arr(D.meta, "cast")) {
    if (n < 8 && cJSON_IsString(x) && *x->valuestring)
      names[n++] = x->valuestring;
  }
  if (!n) {
    cJSON_ArrayForEach(x, js_arr(D.meta, "links")) {
      const char *name = js_str(x, "name", "");
      if (n < 8 && *name && !strcmp(js_str(x, "category", ""), "Cast"))
        names[n++] = name;
    }
  }
  int same = n == D.ncast;
  for (int i = 0; i < n; i++)
    same &= !strcmp(D.names[i], names[i]);
  if (same)
    return;
  faces_cancel();
  D.ncast = n;
  memset(D.photos, 0, sizeof D.photos);
  for (int i = 0; i < n; i++)
    snprintf(D.names[i], sizeof D.names[i], "%s", names[i]);
  if (n)
    faces_find(names, n, face_ready, (void *)(uintptr_t)D.gen);
}
/* the details in the app's language (the TV page does the same): the story, the genres and the episodes' names are
   changed in place; the name and the logo come beside the English ones */
static void loc_apply(void) {
  if (!D.meta || D.locDone)
    return;
  int st = tmdb_state(D.p.it.type, ID(), 0);
  const TmdbLoc *L = st == TMDB_READY ? tmdb_loc(D.p.it.type, ID(), 0) : NULL;
  if (L) {
    tmdb_apply_meta(D.meta, L);
    D.locDone = 1;
    const char *d = js_str(D.meta, "description", NULL);
    if (d)
      snprintf(D.it.description, sizeof D.it.description, "%s", d);
    make_cast();
  } else if (st == TMDB_NONE || st == TMDB_OFF)
    D.locDone = 1;
}
static void on_meta(cJSON *m, void *ud) {
  if ((unsigned)(uintptr_t)ud != D.gen || SCR != SCR_DETAIL)
    return;
  if (!m) { /* the details did not come: a card says so, with Retry (what the page holds already stays) */
    if (!D.meta)
      D.failed = 1;
    return;
  }
  D.failed = 0;
  if (D.meta)
    cJSON_Delete(D.meta);
  D.meta = cJSON_Duplicate(m, 1);
  D.locDone = 0;
  Item it = D.p.it;
  sb_fill_item(&it, D.meta, D.p.it.type);
  snprintf(it.id, sizeof it.id, "%s", ID());
  D.it = it;
  if (is_series())
    build_seasons();
  D.watchedVer = 0;
  D.nowAt = 0;
  make_cast();
  loc_apply();
}

/* ---- playing ---- */
static void ep_label(const cJSON *v, char *out, size_t cap) {
  if (!v) {
    snprintf(out, cap, "%s", js_str(D.meta, "releaseInfo", ""));
    return;
  }
  int s = (int)js_num(v, "season", 0), e = (int)js_num(v, "episode", js_num(v, "number", 0));
  const char *n = js_str(v, "name", js_str(v, "title", ""));
  snprintf(out, cap, "%s%s%s", Tep(s, e, " · "), *n ? "  ·  " : "", n);
}
static const cJSON *video_of(const char *vid) {
  const cJSON *v;
  cJSON_ArrayForEach(v, js_arr(D.meta, "videos"))
    if (!strcmp(js_str(v, "id", ""), vid))
      return v;
  return NULL;
}
static void open_list(const char *vid) {
  const cJSON *v = is_series() ? video_of(vid) : NULL;
  char lb[300];
  ep_label(v, lb, sizeof lb);
  phone_streams_show(D.p.it.type, ID(), vid, D.it.name[0] ? D.it.name : D.p.it.name, lb,
                     v ? (int)js_num(v, "season", 0) : -1, v ? (int)js_num(v, "episode", js_num(v, "number", 0)) : 0);
}
static const int qualities[] = { 0, 1080, 720 };
static void download_season_act(int a, int b) {
  (void)a;
  (void)b;
  D.seasonDownload = !D.seasonDownload;
}
static void season_scope_act(int a, int b) {
  (void)a;
  (void)b;
  D.unwatchedOnly = !D.unwatchedOnly;
}
static void season_quality_act(int a, int b) {
  (void)a;
  (void)b;
  D.downloadQuality = (D.downloadQuality + 1) % (int)(sizeof qualities / sizeof *qualities);
}
static void queue_season_act(int a, int b) {
  (void)a;
  (void)b;
  if (!D.ns || !D.seasonDownload)
    return;
  const Season *s = &D.s[D.si];
  int added = 0, failed = 0, exists = 0;
  Download d = { .season = s->n };
  snprintf(d.type, sizeof d.type, "%s", D.p.it.type);
  snprintf(d.id, sizeof d.id, "%s", ID());
  snprintf(d.title, sizeof d.title, "%s", D.it.name[0] ? D.it.name : D.p.it.name);
  for (int i = 0; i < s->neps; i++) {
    const cJSON *v = s->eps[i];
    if (sb_video_unreleased(v) || (D.unwatchedOnly && ep_watched(v)))
      continue;
    snprintf(d.vid, sizeof d.vid, "%s", js_str(v, "id", ""));
    if (!d.vid[0])
      continue;
    d.episode = (int)js_num(v, "episode", js_num(v, "number", i + 1));
    ep_label(v, d.label, sizeof d.label);
    int result = downloads_add(&d, NULL, qualities[D.downloadQuality]);
    added += result == DL_ADD_OK;
    exists += result == DL_ADD_EXISTS;
    failed += result == DL_ADD_FAILED;
  }
  D.seasonDownload = 0;
  toast(T(failed   ? (added ? "Some episodes could not be queued" : "Could not add downloads")
          : added  ? "Added to Downloads"
          : exists ? "Already in Downloads"
                   : "No episodes to download"),
        2400, NULL);
}
static const cJSON *resume_state(void) { /* a live channel has nothing to resume */
  return is_tv() ? NULL : js_obj(lib_get(ID()), "state");
}
static const Download *ready(const char *vid) { /* its file is here */
  return kids_active() ? NULL : downloads_ready(ID(), vid);
}
static void play_vid(const char *vid) {
  const cJSON *v = is_series() ? video_of(vid) : NULL;
  if (v && unreleased(v)) {
    toast(T("This episode has not aired yet"), 2200, NULL);
    return;
  }
  const Download *file = ready(vid); /* (another source: Streams, or a long press on the episode) */
  if (file && player_play_download(file->key))
    return;
  const cJSON *st = resume_state();
  Stream r;
  if (st && js_num(st, "timeOffset", 0) > 60000 && (!is_series() || !strcmp(js_str(st, "video_id", ""), vid)) &&
      sb_resume_stream(ID(), vid, &r)) {
    app_play_auto(&r, D.p.it.type, ID(), vid, 0);
    return;
  }
  if (best_on())
    player_choose_best(D.p.it.type, ID(), vid);
  else
    open_list(vid);
}
/* what Play plays: the film, or the episode being watched, else the first not yet seen */
static int play_target(char *vid, size_t cap) {
  if (!is_series()) {
    snprintf(vid, cap, "%s", film_vid());
    return 1;
  }
  const char *c = js_str(js_obj(lib_get(ID()), "state"), "video_id", NULL);
  if (c && *c && video_of(c)) {
    snprintf(vid, cap, "%s", c);
    return 1;
  }
  watched_check();
  for (int i = 0; i < D.ns; i++) {
    if (!D.s[i].n && D.ns > 1)
      continue;
    for (int e = 0; e < D.s[i].neps; e++)
      if (!ep_watched(D.s[i].eps[e]) && !unreleased(D.s[i].eps[e])) {
        snprintf(vid, cap, "%s", js_str(D.s[i].eps[e], "id", ""));
        return 1;
      }
  }
  if (D.ns && D.s[0].neps) {
    snprintf(vid, cap, "%s", js_str(D.s[0].eps[0], "id", ""));
    return 1;
  }
  return 0;
}
/* "Watch from the beginning", as on the TV's page: there is a place to go on from, and the stream it was playing is
   remembered (that one plays, from 0) */
static int restart_target(char *vid, size_t cap, Stream *st) {
  const cJSON *ls = resume_state();
  if (!ls || js_num(ls, "timeOffset", 0) <= 60000 || !play_target(vid, cap))
    return 0;
  if (is_series() && strcmp(js_str(ls, "video_id", ""), vid))
    return 0;
  return sb_resume_stream(ID(), vid, st);
}
static int restart_can(void) { /* (worked out again when the library changes, not at every frame) */
  static unsigned ver = ~0u, gen;
  static const cJSON *meta;
  static int can;
  if (ver != lib_version() || gen != D.gen || meta != D.meta) {
    char vid[80];
    Stream st;
    ver = lib_version();
    gen = D.gen;
    meta = D.meta;
    can = restart_target(vid, sizeof vid, &st);
  }
  return can;
}
static void restart_act(int a, int b) {
  (void)a;
  (void)b;
  char vid[80];
  Stream st;
  if (restart_target(vid, sizeof vid, &st))
    app_play_auto(&st, D.p.it.type, ID(), vid, 1);
}
static void shuffle_act(int a, int b) {
  (void)a;
  (void)b;
  player_shuffle_episodes(D.p.it.type, ID(), js_arr(D.meta, "videos"));
}
static void play_act(int a, int b) {
  (void)a;
  (void)b;
  char vid[80];
  if (D.meta && play_target(vid, sizeof vid))
    play_vid(vid);
}
static void list_streams_act(int a, int b) {
  (void)a;
  (void)b;
  char vid[80];
  if (D.meta && play_target(vid, sizeof vid))
    open_list(vid);
}
static void mylist_act(int a, int b) {
  (void)a;
  (void)b;
  int had = lib_has(ID()), done = lib_toggle(&D.it);
  toast(T(!done ? "Could not load title" : had ? "Removed from your Library" : "Added to your Library"), 1800, NULL);
}
static void trailer_act(int a, int b) {
  (void)a;
  (void)b;
  detail_trailer(D.p.it.type, ID(), D.it.name);
}
static void watched_act(int a, int b) {
  (void)a;
  (void)b;
  if (!D.meta)
    return;
  if (is_series()) { /* the whole series: every aired episode, as the TV's title page does */
    cJSON *l = lib_get(ID());
    const cJSON *vs = js_arr(D.meta, "videos");
    int on = !lib_series_watched(l, vs);
    if (!l) {
      Item it = D.it;
      snprintf(it.id, sizeof it.id, "%s", ID());
      if (!it.type[0])
        snprintf(it.type, sizeof it.type, "%s", D.p.it.type);
      l = lib_new_item(&it);
    }
    if (l)
      lib_set_series_aired(l, vs, on);
    app_refresh_boards();
  } else
    lib_toggle_watched(&D.it, js_arr(D.meta, "videos"));
  D.watchedVer = 0;
}
static void back_act(int a, int b) {
  (void)a;
  (void)b;
  app_back();
}
static void retry_act(int a, int b) {
  (void)a;
  (void)b;
  D.failed = 0;
  D.gen++;
  sb_meta(D.p.it.type, ID(), on_meta, (void *)(uintptr_t)D.gen);
}
static void more_act(int a, int b) {
  (void)a;
  (void)b;
  D.descOpen = !D.descOpen;
}
static void season_act(int i, int b) {
  (void)b;
  if (i >= 0 && i < D.ns && i != D.si) {
    plat_haptic(HAPTIC_TICK);
    D.si = i;
  }
}
/* its height */
static float story_fit(Story *t, const char *s, float w, int px, float lh) {
  unsigned key = 2166136261u;
  for (const char *p = s; *p; p++)
    key = (key ^ (unsigned char)*p) * 16777619u;
  float own = text_line_height(px); /* (a larger Text size: its lines are further apart) */
  if (own > lh)
    lh = own;
  if (t->n && t->key == key && t->w == w && t->lh == lh)
    return t->lines * t->lh;
  memset(t, 0, sizeof *t);
  t->key = key;
  t->w = w;
  t->lh = lh;
  while (t->n < STORY_PIECES && s[t->from[t->n]]) {
    size_t next = 0;
    int nl = text_wrap_page(s + t->from[t->n], w, 12, px, 400, 0, &next);
    if (nl <= 0 || !next)
      break;
    t->nl[t->n] = nl;
    t->lines += nl;
    t->from[t->n + 1] = t->from[t->n] + next;
    t->n++;
  }
  return t->lines * t->lh;
}
static void story_draw(const Story *t, const char *s, float x, float y, int px, uint32_t color, float bottom) {
  static char piece[TEXT_PAGE_WINDOW + 1];
  for (int i = 0; i < t->n; y += t->nl[i++] * t->lh) {
    size_t len = t->from[i + 1] - t->from[i];
    if (y >= bottom || y + t->nl[i] * t->lh <= 0 || len >= sizeof piece)
      continue;
    memcpy(piece, s + t->from[i], len);
    while (len && (piece[len - 1] == ' ' || piece[len - 1] == '\n'))
      len--; /* (a break at its end is no line of it) */
    piece[len] = 0;
    text_draw_wrapped(piece + strspn(piece, " \n"), x, y, t->w, 12, px, 400, color, 0, ALIGN_LEFT, t->lh);
  }
}
static void ep_story(int s, int e) {
  if (s >= D.ns || e >= D.s[s].neps)
    return;
  D.epTurn = e + 1;
}
static const char *ep_words(const cJSON *v) {
  return js_str(v, "overview", js_str(v, "description", ""));
}
/* the room an episode's line takes, th its picture's height */
static float ep_row_h(const cJSON *v, float th) {
  const char *ov = ep_words(v);
  if (!*ov)
    return th + 18;
  float full = strcmp(D.epOpen, js_str(v, "id", "")) ? 0 : story_fit(&D.epStory, ov, CW - 22, PH_TX_SMALL + 1, 18);
  return th + 24 + (full > 36 ? full : 36);
}
/* a story opens or closes: its episode stays where it is on the screen, or comes back into view when its line begins
   above it; the stories opened out over it do not push it away. y: the first line; returns where that is now */
static float ep_turn(const Season *s, float y, float th, float above) {
  int k = D.epTurn - 1;
  D.epTurn = 0;
  if (k >= s->neps)
    return y;
  float was = y, now = y;
  for (int e = 0; e < k; e++)
    was += ep_row_h(s->eps[e], th);
  const char *id = js_str(s->eps[k], "id", "");
  snprintf(D.epOpen, sizeof D.epOpen, "%s", strcmp(D.epOpen, id) ? id : "");
  for (int e = 0; e < k; e++)
    now += ep_row_h(s->eps[e], th);
  float d = now - (was < above ? above : was);
  scroller_set(&D.page, D.page.off + d);
  return y - d;
}
static void ep_tap(int s, int e) {
  if (s < D.ns && e < D.s[s].neps)
    play_vid(js_str(D.s[s].eps[e], "id", ""));
}
static void ep_hold(int s, int e) {
  if (s < D.ns && e < D.s[s].neps)
    open_list(js_str(D.s[s].eps[e], "id", ""));
}

static void enter(const void *pp) {
  if (pp)
    D.p = *(const DetailParams *)pp;
  D.gen++;
  if (D.meta)
    cJSON_Delete(D.meta);
  D.meta = NULL;
  seasons_free();
  free(D.watched);
  D.watched = NULL;
  D.watchedVer = 0;
  D.seenAll = 0;
  D.it = D.p.it;
  D.nowAt = 0;
  D.now[0][0] = D.now[1][0] = 0;
  faces_cancel();
  sim_row_stop();
  D.ncast = D.wantRelated = 0;
  scroller_set(&D.castRow, 0);
  scroller_set(&D.related, 0);
  D.descOpen = 0;
  D.epOpen[0] = 0;
  D.epTurn = 0;
  D.failed = 0;
  D.locDone = 0;
  memset(&D.tw, 0, sizeof D.tw);
  D.seasonDownload = D.unwatchedOnly = D.downloadQuality = 0;
  scroller_set(&D.page, 0);
  D.placeW = 0;
  scroller_set(&D.seasons, 0);
  sb_meta(D.p.it.type, ID(), on_meta, (void *)(uintptr_t)D.gen);
  if (D.p.openStreams) {
    D.p.openStreams = 0;
    if (D.p.it.videoId[0])
      open_list(D.p.it.videoId);
    else {
      D.p.openStreams = 2;
    }
  } /* (Play from a card: once the details say what to play) */
}
static void leave(void) {
  faces_cancel();
  sim_row_stop();
  phone_streams_close();
}
static void tick(float dt) {
  scroller_tick(&D.page, dt);
  scroller_tick(&D.seasons, dt);
  scroller_tick(&D.castRow, dt);
  scroller_tick(&D.related, dt);
  faces_tick();
  if (D.wantRelated && D.meta && !sim_row_items())
    sim_row_start(&D.p, D.meta);
  sim_row_tick();
  watched_check();
  loc_apply();
  if (D.p.openStreams == 2 && D.meta) {
    D.p.openStreams = 0;
    play_act(0, 0);
  } /* the hero's Play: as Play here */
}

/* ---- drawing ---- */
/* one small tag of the facts line (year, length): a soft box */
static float chip(const char *t, float x, float y) {
  float w = text_width(t, PH_TX_SMALL, 700, 0) + 16;
  gfx_rrect(x, y, w, 24, 6, WHITE_A(28));
  text_draw(t, x + 8, y + 12 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 700, PH_TXT, 0, 0, ALIGN_LEFT);
  return w;
}
static float imdb_chip(const char *v, float x, float y) { /* IMDb's yellow tag, then the score */
  float w = text_width("IMDb", PH_TX_SMALL - 1, 800, 0) + 12;
  gfx_rrect(x, y, w, 24, 6, RGB(0xf5, 0xc5, 0x18));
  text_draw("IMDb", x + 6, y + 12 - text_line_height(PH_TX_SMALL - 1) / 2.0f, PH_TX_SMALL - 1, 800, RGB(18, 18, 20), 0,
            0, ALIGN_LEFT);
  float vw = text_width(v, PH_TX_BODY, 700, 0);
  text_draw(v, x + w + 6, y + 12 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 700, PH_TXT, 0, 0, ALIGN_LEFT);
  return w + 6 + vw;
}
static float programme_draw(float y) { /* a channel: On now / Up next, read again every 30 s */
  time_t t = time(NULL);
  if (D.meta && t >= D.nowAt) {
    detail_programme_facts(js_arr(D.meta, "videos"), D.now);
    D.nowAt = t + 30;
  }
  for (int i = 0; i < 2; i++)
    if (D.now[i][0]) {
      int w = i ? 500 : 700, n = text_wrap_count(D.now[i], CW, 2, PH_TX_BODY, w, 0);
      text_draw_wrapped(D.now[i], CL, y, CW, 2, PH_TX_BODY, w, i ? PH_TXT2 : PH_TXT, 0, ALIGN_LEFT, 20);
      y += n * 20 + 6;
    }
  return y;
}
/* the facts line: year, length, IMDb's score; the first two lines of it wrap when the column is narrow */
static float facts_draw(float y) {
  if (is_tv())
    return programme_draw(y);
  char yr[40] = "", rt[40] = "", ir[16] = "";
  if (D.meta) {
    const char *rel = js_str(D.meta, "releaseInfo", NULL);
    if (rel)
      snprintf(yr, sizeof yr, "%s", rel);
    else if (js_num(D.meta, "year", 0))
      snprintf(yr, sizeof yr, "%d", (int)js_num(D.meta, "year", 0));
    else
      snprintf(yr, sizeof yr, "%s", js_str(D.meta, "year", ""));
    int mn = sb_runtime_min(js_str(D.meta, "runtime", ""));
    if (mn > 0)
      sb_fmt_runtime(mn, rt, sizeof rt);
    else
      snprintf(rt, sizeof rt, "%s", js_str(D.meta, "runtime", ""));
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(D.meta, "imdbRating");
    if (cJSON_IsNumber(r))
      snprintf(ir, sizeof ir, "%.1f", r->valuedouble);
    else if (cJSON_IsString(r))
      snprintf(ir, sizeof ir, "%s", r->valuestring);
  } else if (D.it.metaLine[0]) { /* the card's line until the details are in */
    text_draw(phone_meta(D.it.metaLine), CL, y + 2, PH_TX_BODY, 600, PH_TXT2, 0, CW, ALIGN_LEFT);
    return y + 30;
  }
  float x = CL, x1 = CL + CW;
  if (*yr) {
    x += chip(yr, x, y) + 8;
  }
  if (*rt) {
    float w = text_width(rt, PH_TX_SMALL, 700, 0) + 16;
    if (x + w > x1 && x > CL) {
      x = CL;
      y += 30;
    }
    x += chip(rt, x, y) + 8;
  }
  if (*ir) {
    float w = text_width(ir, PH_TX_BODY, 700, 0) + text_width("IMDb", PH_TX_SMALL - 1, 800, 0) + 18;
    if (x + w > x1 && x > CL) {
      x = CL;
      y += 30;
    }
    x += imdb_chip(ir, x, y) + 8;
  }
  int here = !is_series() && ready(film_vid());
  if (here) {
    float w = 24 + text_width(T("Downloaded"), PH_TX_SMALL, 700, 0) + 16;
    if (x + w > x1 && x > CL) {
      x = CL;
      y += 30;
    }
    gfx_rrect(x, y, w, 24, 6, WHITE_A(28));
    icon_draw("ph_download", x + 7, y + 4, 16, PH_TXT);
    text_draw(T("Downloaded"), x + 28, y + 12 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 700, PH_TXT, 0, 0,
              ALIGN_LEFT);
  }
  return y + (*yr || *rt || *ir || here ? 32 : 0);
}
/* a labelled action: its icon above its name, the whole tile 56 dp high */
static void action_tile(const char *icon, const char *label, float x, float y, float w, int on, HitFn act) {
  int pr = touch_pressed(NULL, act, 0, 0);
  gfx_rrect(x, y, w, 56, 12, on ? WHITE_A(46) : pr ? WHITE_A(60) : WHITE_A(26));
  icon_draw(icon, x + w / 2 - 11, y + 8, 22, pr ? WHITE_A(150) : PH_TXT);
  phone_icon_name(label, x + w / 2, y + 36, w - 4, PH_TX_SMALL - 1, 600, pr ? WHITE_A(150) : PH_TXT2);
  hit_act(x, y, w, 56, act, 0, 0);
}
static float episodes_draw(float y, float bottom) {
  if (!D.ns)
    return y;
  /* the seasons: a strip of pills */
  if (D.ns > 1) {
    float x = CL - D.seasons.off, x0 = x, sx = 0;
    touch_region(0, y - 4, SB_W, 44, &D.seasons, NULL);
    for (int i = 0; i < D.ns; i++) {
      char t[48];
      if (D.s[i].n)
        snprintf(t, sizeof t, "%s %d", T("Season"), D.s[i].n);
      else
        snprintf(t, sizeof t, "%s", T("Specials"));
      float w = text_width(t, PH_TX_BODY, 700, 0) + 28;
      int on = i == D.si, pr = touch_pressed(NULL, season_act, i, 0);
      if (on)
        sx = x - x0 + w / 2;
      if (x + w > 0 && x < SB_W) {
        gfx_rrect(x, y, w, 36, 18, on ? WHITE_A(255) : pr ? WHITE_A(50) : WHITE_A(24));
        text_draw(t, x + w / 2, y + 18 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 700,
                  on ? RGB(18, 18, 20) : PH_TXT, 0, 0, ALIGN_CENTER);
        hit_act(x - 4, y - 4, w + 8, PH_TOUCH, season_act, i, 0); /* (a 36 pill, a 44 target) */
      }
      x += w + 8;
    }
    float max = x - x0 - 8 + 2 * CL - SB_W;
    scroller_limits(&D.seasons, 0, max);
    if (D.siToView) { /* season 21 is not on the first pills */
      D.siToView = 0;
      float off = sx + CL - SB_W / 2;
      scroller_set(&D.seasons, off > max ? (max > 0 ? max : 0) : off > 0 ? off : 0);
    }
    y += 52;
  } else {
    char t[48];
    snprintf(t, sizeof t, "%s", D.s[0].n ? T("Episodes") : T("Specials"));
    text_draw(t, CL, y, PH_TX_ROW, 700, PH_TXT, 0, 0, ALIGN_LEFT);
    y += 34;
  }
  Season *s = &D.s[D.si];
  if (downloads_enabled() && s->neps && strcmp(D.p.it.type, "channel") &&
      downloads_ready_season(ID(), s->n) < s->neps) {
    float w = CW;
    float actionWidth = phone_is_tablet() && w > 320 ? 320 : w;
    phone_button(T(D.seasonDownload ? "Cancel season download" : "Download season"), NULL, CL, y, actionWidth, 44, 0,
                 download_season_act, 0, 0);
    y += 52;
    if (D.seasonDownload) {
      static const char *qualityNames[] = { "Quality: Auto", "Quality: Up to 1080p", "Quality: Up to 720p" };
      const char *labels[] = { D.unwatchedOnly ? "Unwatched only" : "All aired episodes",
                               qualityNames[D.downloadQuality], "Start download" };
      const HitFn actions[] = { season_scope_act, season_quality_act, queue_season_act };
      if (w > 720)
        w = 720;
      int columns = w >= 600 ? 3 : 1;
      float cell = (w - 8 * (columns - 1)) / columns;
      for (int i = 0; i < 3; i++)
        phone_button(T(labels[i]), NULL, CL + (i % columns) * (cell + 8), y + (i / columns) * 50, cell, 44, i == 2,
                     actions[i], 0, 0);
      y += (2 / columns) * 50 + 54;
    }
  }
  float tw = SB_W >= 600 ? 200 : 136, th = tw * 9 / 16;
  const char *cur = js_str(js_obj(lib_get(ID()), "state"), "video_id", "");
  /* the window has another width (a tablet turned): the episodes have another height, and the one under the bar stays
     there. Not on the player's canvas, as in scroller_limits */
  float line = phone_top_inset() + PH_TOPBAR, turnTo = -1;
  int real = gfx_touch_dp() > 0, turned = real && D.placeW > 0 && fabsf(D.placeW - SB_W) > 0.5f, was = D.placeEp;
  if (real) {
    D.placeW = SB_W;
    if (!turned)
      D.placeEp = -1;
  }
  if (D.epTurn)
    y = ep_turn(s, y, th, phone_top_inset() + PH_TOPBAR + 8);
  for (int e = 0; e < s->neps; e++) {
    const cJSON *v = s->eps[e];
    const char *ov = ep_words(v);
    int open = *ov && !strcmp(D.epOpen, js_str(v, "id", ""));
    float rowH = ep_row_h(v, th), ovH = rowH - th - 24;
    if (turned && e == was)
      turnTo = y + D.page.off + D.placePart * rowH - line;
    else if (real && !turned && D.placeEp < 0 && y <= line && y + rowH > line) {
      D.placeEp = e;
      D.placePart = (line - y) / rowH;
    }
    if (y + rowH > 0 && y < bottom) {
      int pr = touch_pressed(NULL, ep_tap, D.si, e);
      if (pr)
        gfx_rrect(CL - 6, y - 6, CW + 12, rowH - 4, 10, WHITE_A(14));
      const char *thumb = js_str(v, "thumbnail", "");
      char bb[512];
      if (!*thumb)
        thumb = sb_bg_mid(&D.it, bb, sizeof bb);
      phone_art(thumb, CL, y, tw, th, 6);
      if (unreleased(v)) {
        gfx_rrect(CL, y, tw, th, 6, BLACK_A(140));
        text_draw(T("Soon"), CL + tw / 2, y + th / 2 - 8, PH_TX_SMALL, 700, PH_TXT, 0, 0, ALIGN_CENTER);
      } else {
        gfx_circle(CL + tw / 2, y + th / 2, 16, BLACK_A(120));
        icon_draw("play", CL + tw / 2 - 10, y + th / 2 - 10, 20, WHITE_A(235));
      }
      if (!strcmp(cur, js_str(v, "id", ""))) {
        double off = js_num(js_obj(lib_get(ID()), "state"), "timeOffset", 0),
               dur = js_num(js_obj(lib_get(ID()), "state"), "duration", 0);
        if (dur > 0) {
          float k = (float)(off / dur);
          if (k > 1)
            k = 1;
          gfx_rrect(CL + 6, y + th - 7, tw - 12, 3, 1.5f, WHITE_A(80));
          gfx_rrect(CL + 6, y + th - 7, (tw - 12) * k, 3, 1.5f, ACC | 0xff000000u);
        }
      }
      if (ep_watched(v)) {
        gfx_circle(CL + tw - 12, y + 12, 9, BLACK_A(170));
        icon_draw("check", CL + tw - 19, y + 5, 14, WHITE_A(240));
      }
      if (ready(js_str(v, "id", ""))) {
        gfx_circle(CL + 12, y + 12, 9, BLACK_A(170));
        icon_draw("ph_download", CL + 5, y + 5, 14, WHITE_A(240));
      }
      char t[300];
      int num = (int)js_num(v, "episode", js_num(v, "number", e + 1));
      snprintf(t, sizeof t, "%d. %s", num, js_str(v, "name", js_str(v, "title", "")));
      float tx = CL + tw + 12, tww = CL + CW - tx;
      text_draw_wrapped(t, tx, y + 2, tww, 2, PH_TX_BODY, 700, PH_TXT, 0, ALIGN_LEFT, 19);
      char rel[64];
      sb_fmt_date(js_str(v, "released", js_str(v, "firstAired", "")), rel, sizeof rel);
      if (rel[0])
        text_draw(rel, tx, y + 44, PH_TX_SMALL, 500, PH_TXT2, 0, tww, ALIGN_LEFT);
      /* a story of more than two lines: a tap on it shows the rest, and hides it again */
      int cut = *ov && (open || text_wrap_count(ov, CW, 3, PH_TX_SMALL + 1, 400, 0) > 2);
      if (open)
        story_draw(&D.epStory, ov, CL, y + th + 8, PH_TX_SMALL + 1, PH_TXT2, bottom);
      else if (*ov)
        text_draw_wrapped(ov, CL, y + th + 8, CW - (cut ? 22 : 0), 2, PH_TX_SMALL + 1, 400, PH_TXT2, 0, ALIGN_LEFT, 18);
      hit_add_hold(CL - 6, y - 6, CW + 12, rowH - 4, NULL, ep_tap, ep_hold, D.si, e);
      if (cut) {
        icon_draw(open ? "k_up" : "k_down", CL + CW - 16, y + th + 8 + ovH - 17, 16, PH_TXT2);
        hit_add_hold(CL - 6, y + th + 2, CW + 12, rowH - th - 12, NULL, ep_story, ep_hold, D.si, e);
      }
    }
    y += rowH;
  }
  if (turnTo >= 0)
    scroller_set(&D.page, turnTo);
  return y;
}
/* a channel has no backdrop: its tile, as the rows draw it (logo on the plate, the name in the band) */
static float channel_head(float y0, float top, float W, float *ph) {
  float cw = CW > 420 ? 420 : CW, ch = cw * 9 / 16;
  *ph = top + PH_TOPBAR + 8 + ch;
  if (y0 + *ph > 0)
    phone_wide(&D.it, (W - cw) / 2, y0 + top + PH_TOPBAR + 8, cw, ch);
  return *ph + 18;
}
/* a title: the picture from the very top of the screen, its lower part fading into the page; at half the page's speed
 */
static float title_head(float y0, float top, float W, float *phOut) {
  float ph = top + W * 9 / 16, cap = SB_H * 0.45f > 240 ? SB_H * 0.45f : 240;
  if (ph > cap)
    ph = cap;
  float ay = D.page.off > 0 ? -D.page.off * 0.5f : y0;
  char bb[512];
  const char *bu = sb_bg_large(&D.it, bb, sizeof bb);
  if (!*bu)
    bu = sb_poster_of(&D.it, bb, sizeof bb);
  if (y0 + ph > 0) {
    gfx_clip_push(0, 0, W, y0 + ph);
    phone_art(bu, 0, ay, W, ph, 0);
    gfx_clip_pop();
  }
  gfx_rrect_v(0, y0, W, top + PH_TOPBAR + 30, 0, BLACK_A(150), BLACK_A(0)); /* the status bar and Back stay legible */
  gfx_rrect_v(0, y0 + ph * 0.4f, W, ph * 0.6f + 1, 0, PAGE & 0x00ffffffu, PAGE);
  *phOut = ph;
  return ph - 34;
}
/* a title's name: its logo, else its words (translated when TMDB has it) */
static float title_name(float y, const char *nm) {
  Item li = D.it;
  const char *ll = D.meta ? js_str(D.meta, "locLogo", "") : "";
  if (*ll)
    snprintf(li.logo, sizeof li.logo, "%s", ll);
  char lb[512];
  const char *lu = D.meta && js_bool(D.meta, "locNoLogo", 0) ? "" : sb_logo_of(&li, lb, sizeof lb);
  float asp;
  GLuint lt = lu && *lu ? img_get(lu, 400, 140, &asp) : 0;
  if (lt && asp > 0) {
    float lh = 64, lw = lh * asp;
    if (lw > CW * 0.75f) {
      lw = CW * 0.75f;
      lh = lw / asp;
    }
    gfx_image(lt, CL, y + 64 - lh, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1);
    return y + 76;
  }
  int n = text_wrap_count(nm, CW, 2, PH_TX_H1, 800, -0.4f);
  text_draw_wrapped(nm, CL, y, CW, 2, PH_TX_H1, 800, PH_TXT, -0.4f, ALIGN_LEFT, 32);
  return y + n * 32 + 8;
}
/* a channel: favourite it, or pick its stream; no trailer, nothing to mark watched */
static float channel_actions(float y) {
  float tw4 = (CW - 8) / 2;
  int inlib = lib_has(ID());
  action_tile(inlib ? "check" : "plus", T("My List"), CL, y, tw4, inlib, mylist_act);
  action_tile("p_src", T("Streams"), CL + (tw4 + 8), y, tw4, 0, list_streams_act);
  return y + 56 + 18;
}
/* a title: My List, Trailer, Watched, Streams */
static float title_actions(float y) {
  float tw4 = (CW - 3 * 8) / 4;
  int seen = D.meta && (is_series() ? D.seenAll : lib_movie_watched(lib_get(ID())));
  /* a series still going with every aired episode seen: "Up to date", not "Watched" (tapping still unmarks them) */
  int upToDate = seen && is_series() && sb_series_ended(D.meta) != 1;
  int inlib = lib_has(ID());
  action_tile(inlib ? "check" : "plus", T("My List"), CL, y, tw4, inlib, mylist_act);
  action_tile("trailer", T("Trailer"), CL + (tw4 + 8), y, tw4, 0, trailer_act);
  action_tile(seen ? "eye" : "eyeOff", upToDate ? T("Up to date") : Tn("Watched", 1), CL + 2 * (tw4 + 8), y, tw4, seen,
              watched_act);
  action_tile("p_src", T("Streams"), CL + 3 * (tw4 + 8), y, tw4, 0, list_streams_act);
  return y + 56 + 18;
}
static void related_tap(int i, int unused) {
  (void)unused;
  const ItemList *items = sim_row_items();
  if (items && i >= 0 && i < items->n)
    app_open_item(&items->items[i]);
}
static float strip(float y, float bottom, int cast) {
  const ItemList *items = sim_row_items();
  int n = cast ? D.ncast : items ? items->n : 0;
  if (!n)
    return y;
  float w = cast ? 84 : 106, step = w + 10, h = cast ? 110 : 159;
  Scroller *s = cast ? &D.castRow : &D.related;
  scroller_limits(s, 0, n * step - 10 - CW);
  if (y < bottom && y + h + 30 > 0) {
    text_draw(cast ? T("Cast") : T("Similar"), CL, y, PH_TX_ROW, 700, PH_TXT, 0, CW, ALIGN_LEFT);
    float top = y + 30;
    gfx_clip_push(CL, top, CW, h);
    touch_region(CL, top, CW, h, s, &D.page);
    for (int i = 0; i < n; i++) {
      float x = CL + i * step - s->off;
      if (x + w <= CL || x >= CL + CW)
        continue;
      if (cast) {
        gfx_circle(x + 42, top + 34, 34, WHITE_A(24));
        if (D.photos[i][0]) /* Crop from the top, like the TV cast strip. */
          ph_picture(img_get_shaped(D.photos[i], 68, 68, 34, 2), x + 8, top, 68, 68, 34, WHITE_A(255));
        text_draw_wrapped(D.names[i], x + 42, top + 74, w, 2, PH_TX_SMALL, 600, PH_TXT, 0, ALIGN_CENTER, 16);
      } else {
        phone_poster(&items->items[i], x, top, w, h);
        hit_act(x, top, w, h, related_tap, i, 0);
      }
    }
    gfx_clip_pop();
  }
  return y + h + 48;
}
static void draw_page(void) {
  float top = phone_top_inset(), bottom = phone_bottom(), W = SB_W;
  CW = (W < 680 ? W : 680) - 2 * PH_M;
  CL = (W - CW) / 2;
  gfx_rect(0, 0, W, SB_H, PAGE);
  touch_region(0, 0, W, bottom, NULL, &D.page);
  float y0 = -D.page.off, y = y0, similarAt = 0;
  int tv = is_tv();
  float ph;
  y += tv ? channel_head(y0, top, W, &ph) : title_head(y0, top, W, &ph);
  /* the name: its logo, else its words (translated when TMDB has it) */
  const char *ln = D.meta ? js_str(D.meta, "locName", "") : "";
  const char *nm = *ln ? ln : D.it.name[0] ? D.it.name : D.p.it.name;
  if (!tv) /* (a channel's name is in its tile) */
    y = title_name(y, nm);
  y = facts_draw(y);
  if (D.meta) { /* the genres, up to three */
    char gen[200] = "";
    int n = 0;
    const cJSON *g;
    cJSON_ArrayForEach(g, js_arr(D.meta, "genres")) {
      if (n >= 3 || !cJSON_IsString(g))
        break;
      size_t l = strlen(gen);
      snprintf(gen + l, sizeof gen - l, "%s%s", n ? "  ·  " : "", T(g->valuestring));
      n++;
    }
    if (*gen) {
      text_draw(gen, CL, y, PH_TX_BODY, 500, PH_TXT2, 0, CW, ALIGN_LEFT);
      y += 26;
    }
  }
  y += 6;
  if (D.failed && !D.meta) { /* the details did not come */
    gfx_rrect(CL, y, CW, 132, 12, PH_SURF);
    text_draw(T("Could not load title"), CL + CW / 2, y + 26, PH_TX_ROW, 700, PH_TXT, 0, CW - 32, ALIGN_CENTER);
    text_draw(T("No internet connection"), CL + CW / 2, y + 54, PH_TX_BODY, 400, PH_TXT2, 0, CW - 32, ALIGN_CENTER);
    phone_button(T("Retry"), NULL, CL + CW / 2 - 70, y + 80, 140, 44, 1, retry_act, 0, 0);
    y += 132 + 16;
  } else {
    /* Play, then the four actions */
    char vid[80] = "";
    int has = D.meta && play_target(vid, sizeof vid);
    char pl[160];
    const cJSON *st = resume_state();
    int resume =
        st && js_num(st, "timeOffset", 0) > 60000 && (!is_series() || !strcmp(js_str(st, "video_id", ""), vid));
    if (is_series() && has) {
      const cJSON *v = video_of(vid);
      snprintf(pl, sizeof pl, "%s %s", T(resume ? "Resume" : "Play"),
               Tep((int)js_num(v, "season", 0), (int)js_num(v, "episode", js_num(v, "number", 0)), ":"));
    } else
      snprintf(pl, sizeof pl, "%s", T(resume ? "Resume" : "Play"));
    gfx_opacity_push(has || !D.meta ? 1 : 0.4f);
    phone_button(pl, "play", CL, y, CW, 48, 1, play_act, 0, 0);
    gfx_opacity_pop();
    y += 48 + 10;
    if (resume && has && restart_can()) {
      phone_button(T("Watch from the beginning"), "restart", CL, y, CW, 48, 0, restart_act, 0, 0);
      y += 48 + 10;
    }
    y = tv ? channel_actions(y) : title_actions(y);
    if (is_series() && cJSON_GetArraySize(js_arr(D.meta, "videos")) > 1) {
      action_tile("shuffle", T("Shuffle episodes"), CL, y, CW, 0, shuffle_act);
      y += 56 + 18;
    }
    /* the story (tap for all of it) */
    int txt = D.meta && (D.locDone || tmdb_wait(&D.tw, D.p.it.type, ID(), 0, TMDB_WAIT_PAGE));
    const char *desc = D.meta ? js_str(D.meta, "description", D.it.description) : D.it.description;
    if (D.meta && !txt) {
      ph_text(CL, y, CW, 3, PH_TX_BODY, 21, ALIGN_LEFT);
      y += 80;
    } else if (*desc) {
      int all = text_wrap_count(desc, CW, 4, PH_TX_BODY, 400, 0);
      uint32_t col = RGBA(0xf2, 0xf1, 0xf6, 215);
      float h = D.descOpen ? story_fit(&D.story, desc, CW, PH_TX_BODY, 21) : (all > 3 ? 3 : all) * 21;
      if (D.descOpen)
        story_draw(&D.story, desc, CL, y, PH_TX_BODY, col, bottom);
      else
        text_draw_wrapped(desc, CL, y, CW, 3, PH_TX_BODY, 400, col, 0, ALIGN_LEFT, 21);
      hit_act(CL, y, CW, h, more_act, 0, 0);
      y += h;
      if (all > 3) { /* the way to the rest, and back */
        const char *ml = T(D.descOpen ? "Show less" : "Show more");
        text_draw(ml, CL, y + 14 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY, 700, ACC | 0xff000000u, 0, CW,
                  ALIGN_LEFT);
        hit_act(CL, y, text_width(ml, PH_TX_BODY, 700, 0) + 24, PH_TOUCH, more_act, 0, 0);
        y += PH_TOUCH - 6;
      }
      y += 14;
    } else if (!D.meta) {
      ph_text(CL, y, CW, 3, PH_TX_BODY, 21, ALIGN_LEFT);
      y += 80;
    }
    y = strip(y, bottom, 1);
    if (is_series()) {
      y += 8;
      y = episodes_draw(y, bottom);
    }
    if (!tv && D.meta && (!strcmp(D.it.type, "movie") || !strcmp(D.it.type, "series"))) {
      if (y < bottom + 300 || D.p.similar)
        D.wantRelated = 1;
      similarAt = y - y0 - top - PH_TOPBAR - 8;
      y = strip(y, bottom, 0);
    }
  }
  scroller_limits(&D.page, 0, y - y0 + 24 - bottom);
  if (D.page.drag)
    D.p.similar = 0; /* (the viewer has gone on already) */
  if (D.p.similar && sim_row_items() && sim_row_items()->n) { /* opened for them: down to the row once it is there */
    D.p.similar = 0;
    scroller_to(&D.page, fminf(similarAt, D.page.max));
  }
  /* the bar: clear over the picture, filling in as the page goes up under it; Back is always there */
  {
    float full = ph - top - PH_TOPBAR, k = (D.page.off - (full - 60)) / 60;
    if (k < 0)
      k = 0;
    if (k > 1)
      k = 1;
    float bh = top + PH_TOPBAR;
    if (k > 0) {
      gfx_rect(0, 0, W, bh, RGBA(18, 18, 20, (int)(255 * k)));
      text_draw(nm, CL + 52, top + PH_TOPBAR / 2 - text_line_height(PH_TX_ROW) / 2.0f, PH_TX_ROW, 700,
                RGBA(0xf2, 0xf1, 0xf6, (int)(255 * k)), 0, CW - 52, ALIGN_LEFT);
      hit_shield(0, 0, W, bh);
    }
    int pr = touch_pressed(NULL, back_act, 0, 0);
    gfx_circle(CL + 20, top + PH_TOPBAR / 2, 20, pr ? WHITE_A(70) : BLACK_A(110));
    ph_icon_dir("ph_back", CL + 8, top + PH_TOPBAR / 2 - 12, 24, PH_TXT);
    hit_act(CL - PH_M, top, 64, PH_TOPBAR, back_act, 0, 0);
  }
}
static int key(int k) {
  (void)k;
  return 0;
}
static void draw(void) {
  int m = ph_mirror_begin();
  draw_page();
  ph_mirror_end(m);
}
Screen phoneDetail = { enter, leave, key, tick, draw, NULL, NULL, NULL, NULL };
