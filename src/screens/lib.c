/* The Library, built for the couch: the focused title on top as on Home (its logo, its facts, two lines about it,
   over its own backdrop), the categories and the sort as one row of round buttons (the focused one opens into a
   pill with its name and count, the current category stays open on a quiet surface, the sort always shows its
   order), and a grid of large posters under them, the focused row on top. */
#include "screens/board.h"
#include "screens/lib.h"
#include "core/videos.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/iptv_lists.h"
#include "core/json.h"
#include "core/store.h"
#include "ui/shared.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include "core/hit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stddef.h>

#define CHANNELS 6
#define NF 7
#define NB (NF + 2) /* the categories, then the type, then the sort */
#define TYB NF /* the type: All, Movies or Shows, with the filters that are not a type themselves */
#define COLS 5
#define REM_MAX 200 /* the most titles the grid looks through to find the one just taken out (its fade) */
#define LW 300.0f /* the posters */
#define LSTEP 352.0f
#define GRID_X 62.0f
#define GRID_TOP 300.0f
#define ROW0_Y (GRID_TOP + 36)
#define RAIL_X 48.0f
#define RAIL_Y 212.0f
#define PILL_H 60.0f /* as the top bar's */
static const char *F_LB[NF] = { "All", "Movies", "Shows", "In progress", "Watched", "Not watched", "TV Channels" };
static const char *T_KEY[3] = { "all", "movie", "series" };
static const char *T_LB[3] = { "All", "Movies", "Shows" };
static const char *T_IC[3] = { "lib_all", "lib_movie", "lib_series" };
static const char *S_KEY[4] = { "added", "watched", "az", "year" };
static const char *S_LB[4] = { "Recently added", "Recently watched", "A\xe2\x80\x93Z", "Newest" };

typedef struct {
  Item it;
  int year, cw, done, caught; /* caught: a series still going, every aired episode seen (with Continue) */
  int going, hist; /* going: In progress (part played, caught up, or a series begun and not seen to its end); hist:
                      played but never saved, shown only under In progress and Watched */
  int off, group; /* off: dismissed from Continue Watching, so not In progress either; group: the title it is, the same
                     for one saved under two catalogues' ids (-1: its own) */
  double added, seen;
  float pct, left;
  char poster[512];
} LibIt; /* poster: the address the card draws */
/* the head's words: its facts (they can come a moment later than the title, then they crossfade in place); mp and
   lftW: the meta line and the time left, measured when the facts are made */
typedef struct {
  int left;
  float pct;
  char meta[200], gen[200], bits[120], lft[80], desc[1024];
  int measured;
  float lftW;
  MetaParts mp;
} Facts;
#define FACTS_WORDS offsetof(Facts, measured) /* what is compared: the words, not their measures */
typedef struct {
  Item it;
  int on;
  char logo[512];
  Facts f;
} Head;
static struct {
  Tween sortDot; /* the lit dot of the sort pill (glides to the order chosen) */
  int built;
  unsigned ver;
  LibIt *all;
  int nall;
  int *items;
  int n;
  int counts[NF];
  int zone; /* 0 the rail, 1 the grid */
  int tab, ri, idx;
  /* the rail: each button glides to its place, its label fades in as it opens; three pills (current, sort, focus) */
  float lw[NB];
  char lbl[NB][96], cnt[NF][12];
  Tween bx[NB], la[NB], bw[NB]; /* bw: each button's width, gliding as it opens into a pill with its name */
  Pill pc, ps, pf, pt;
  Timer1 press;
  Nudge nudge;
  int laid;
  /* the grid */
  Tween gridY, fsc, osc;
  int fcur, fold;
  Timer1 ringPop, gridIn;
  Tween ringA; /* the focused poster lifts (1.05), the one left settles back */
  /* the head: what is shown, what it replaces (held until the crossfade is over), and what comes next */
  Head cur, prev;
  Facts fprev;
  Timer1 headIn, factsIn;
  char hLogo[512];
  char wantId[64], shownId[64];
  int wantIdx, wantStage;
  double wantAt, logoDeadline, metaDeadline;
  LibIt remIt;
  int remIdx;
  double remAt; /* one just taken out: it fades and shrinks where it was while the ones after move back a place */
} L;

int lib_ph_channels(void) {
  return L.tab == CHANNELS;
}
static float card_h(void) {
  return lib_ph_channels() ? LW : 450.0f;
}
static float row_h(void) {
  return lib_ph_channels() ? LW + 80 : 486.0f;
}
/* a card's picture: a poster, a channel's square, a video's own 16:9 (these two with their name under it) */
static float pic_h(const Item *it) {
  return it->video == VID_VIDEO ? LW * 9 / 16 : card_is_channel(it) ? LW : card_h();
}

/* ---- the data ---- */
/* the library, or a playlist's lock (its saved channels are listed only while it is open) */
static unsigned lib_ver(void) {
  return lib_version() + iptv_meta_rev();
}
static double iso_ms(const cJSON *v) {
  if (cJSON_IsNumber(v))
    return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) {
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    int ms = 0;
    if (sscanf(v->valuestring, "%d-%d-%dT%d:%d:%d.%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
               &tm.tm_sec, &ms) >= 6) {
      tm.tm_year -= 1900;
      tm.tm_mon -= 1;
      return (double)timegm(&tm) * 1000 + ms;
    }
  }
  return 0;
}
/* a resume point that is not at the very end (Continue Watching's rule; the length may be unknown) */
static int playing(const cJSON *st) {
  double to = js_num(st, "timeOffset", 0), d = js_num(st, "duration", 0);
  return to > 0 && !(d > 0 && to > d * 0.96);
}
static void load(void) {
  free(L.all);
  L.all = NULL;
  L.nall = 0;
  cJSON *lib = store_node("lib");
  if (!cJSON_IsObject(lib))
    return;
  int cap = cJSON_GetArraySize(lib);
  if (!cap)
    return;
  L.all = calloc(cap, sizeof *L.all);
  if (!L.all)
    return;
  LibGroups *groups = lib_groups_new(cap);
  const cJSON *x;
  cJSON_ArrayForEach(x, lib) {
    if (!js_str(x, "name", "")[0] || iptv_hidden(js_str(x, "_id", "")))
      continue;
    const cJSON *st = js_obj(x, "state");
    const char *ty = js_str(x, "type", "");
    int movie = !strcmp(ty, "movie"), begun = !strcmp(ty, "series") && lib_seen(x), hist = js_bool(x, "removed", 0);
    /* a title played but never saved is kept removed + temp (Continue Watching reads those): it counts as watched or in
       progress here too. One taken out of the list (removed, not temp) stays out */
    if (hist && (!js_bool(x, "temp", 0) || !(movie || begun) || !(begun || playing(st) || lib_movie_watched(x))))
      continue;
    LibIt *o = &L.all[L.nall++];
    memset(o, 0, sizeof *o);
    Item *it = &o->it;
    snprintf(it->id, sizeof it->id, "%s", js_str(x, "_id", ""));
    const char *type = js_str(x, "type", "");
    it->video = vid_kind(type, it->id, js_str(x, "posterShape", NULL));
    snprintf(it->type, sizeof it->type, "%s",
             it->video || sb_type_channel(type) || !strcmp(type, "series") ? type : "movie");
    snprintf(it->name, sizeof it->name, "%s", js_str(x, "name", ""));
    snprintf(it->poster, sizeof it->poster, "%s", js_str(x, "poster", ""));
    snprintf(it->background, sizeof it->background, "%s", js_str(x, "background", ""));
    snprintf(it->logo, sizeof it->logo, "%s", js_str(x, "logo", ""));
    const char *vid = js_str(st, "video_id", "");
    snprintf(it->videoId, sizeof it->videoId, "%s", *vid ? vid : it->id);
    o->year = atoi(js_str(x, "year", ""));
    if (!o->year)
      o->year = atoi(js_str(x, "releaseInfo", ""));
    o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_ctime"));
    if (!o->added)
      o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_mtime"));
    o->seen = iso_ms(cJSON_GetObjectItemCaseSensitive(st, "lastWatched"));
    /* the entry at hand (lib_get(it->id) when kept under its own id): looking each one up again walked the library
       once per title */
    const cJSON *l = x->string && !strcmp(x->string, it->id) ? x : lib_get(it->id);
    CwInfo ci;
    o->cw = lib_cw_info_node(l, it, &ci);
    if (o->cw) {
      o->pct = ci.pct;
      o->left = ci.leftMin;
      it->progress = ci.pct;
      it->left = ci.leftMin;
    }
    int caught = 0;
    o->done = lib_node_watched(l, it, &caught); /* (a series whose list left memory keeps its last answer) */
    o->caught = !o->done && caught;
    /* a series between two episodes is in progress too (it was filed under Not watched) */
    o->going = !o->done && (o->cw || o->caught || begun || (movie && playing(st)));
    o->hist = hist;
    o->off = o->going && lib_cw_dismissed(x);

    if (hist && !o->done && !o->going) {
      L.nall--; /* (a film played to its very end without being marked: as Continue Watching, not shown) */
      continue;
    }
    o->group = lib_group(groups, it->type, it->id);
    sb_poster_of(it, o->poster, sizeof o->poster);
  }
  lib_groups_free(groups);
}
static int type_key(void) {
  const char *s = store_get("libType", "all");
  for (int i = 0; i < 3; i++)
    if (!strcmp(s, T_KEY[i]))
      return i;
  return 0;
}
static int g_ty; /* the type chosen (the Movies, Shows and TV Channels filters say theirs themselves) */
static int pass(const LibIt *o, int f) {
  int tv = card_is_channel(&o->it) && !o->it.video; /* (a video site's channel goes with the videos) */
  if (f == CHANNELS || tv)
    return f == CHANNELS && tv;
  if (o->hist && f != 3 && f != 4)
    return 0; /* played, never saved: My List itself is what was saved */
  if (g_ty && f != 1 && f != 2 && strcmp(o->it.type, T_KEY[g_ty]))
    return 0;
  switch (f) {
  case 0:
    return 1;
  case 1:
    return !strcmp(o->it.type, "movie");
  case 2:
    return !strcmp(o->it.type, "series");
  case 3:
    return o->going && !o->off;
  case 4:
    return o->done;
  default:
    return !o->done && !o->caught; /* (one begun and not finished is here too, as well as In progress) */
  }
}
/* the titles of a filter into out, each once: one saved under two catalogues' ids shows the entry added last */
static int filtered(int f, int *out, int *best) {
  int n = 0;
  for (int i = 0; best && i < L.nall; i++)
    best[i] = -1;
  for (int j = 0; j < L.nall; j++) {
    if (!pass(&L.all[j], f))
      continue;
    int g = L.all[j].group;
    if (!best || g < 0 || g >= L.nall || best[g] < 0) {
      if (best && g >= 0 && g < L.nall)
        best[g] = n;
      out[n++] = j;
    } else if (L.all[j].added > L.all[out[best[g]]].added)
      out[best[g]] = j;
  }
  return n;
}
static int sort_key(void) {
  const char *s = store_get("libSort", "added");
  for (int i = 0; i < 4; i++)
    if (!strcmp(s, S_KEY[i]))
      return i;
  return 0;
}
static int g_sk;
static int cmp(const void *a, const void *b) {
  const LibIt *x = &L.all[*(const int *)a], *y = &L.all[*(const int *)b];
  double d;
  if (g_sk == 2)
    return strcasecmp(x->it.name, y->it.name);
  if (g_sk == 3 && y->year != x->year)
    return y->year - x->year;
  if (g_sk == 1 && (d = y->seen - x->seen) != 0)
    return d > 0 ? 1 : -1;
  d = y->added - x->added;
  return d > 0 ? 1 : d < 0 ? -1 : 0;
}
static void head_want(void);
static void render_list(int rise) {
  free(L.items);
  L.items = NULL;
  L.n = 0;
  g_sk = sort_key();
  g_ty = type_key();
  size_t cap = (size_t)(L.nall ? L.nall : 1);
  int *tmp = malloc(cap * sizeof *tmp), *best = malloc(cap * sizeof *best), m = 0;
  for (int t = 0; t < NF; t++) {
    L.counts[t] = tmp ? filtered(t, tmp, best) : 0;
    snprintf(L.cnt[t], sizeof L.cnt[t], "%d", L.counts[t]);
  }
  if (tmp)
    m = filtered(L.tab, tmp, best);
  free(best);
  if (m)
    qsort(tmp, (size_t)m, sizeof *tmp, cmp);
  L.n = m; /* (every one: the watch history can run past a few hundred; only the rows in view are drawn) */
  L.items = tmp;
  if (L.idx > L.n - 1)
    L.idx = L.n ? L.n - 1 : 0;
  if (rise)
    timer_start(&L.gridIn, 0.3f + 0.12f);
  /* (the pill row keeps its motion: a filter applied on the move must not snap it) */ /* a new filter or order: the
                                                                                          cards rise into place one
                                                                                          column after another */
}
static void render(void) {
  render_list(1);
}
static const LibIt *at(int i) {
  return i >= 0 && i < L.n ? &L.all[L.items[i]] : NULL;
}

/* ---- the rail ---- */
static void rail_labels(void) {
  for (int i = 0; i < NB; i++) {
    if (i < NF) {
      snprintf(L.lbl[i], sizeof L.lbl[i], "%s", T(F_LB[i]));
      L.lw[i] = 28 + text_width(L.lbl[i], 26, 500, 0) + 10 + text_width(L.cnt[i], 26, 500, 0) + 28;
    } else {
      snprintf(L.lbl[i], sizeof L.lbl[i], "%s", T(i == TYB ? T_LB[type_key()] : S_LB[sort_key()]));
      L.lw[i] = 24 + 30 + 10 + text_width(L.lbl[i], 26, 500, 0) + 28;
    }
  } /* (the type and the sort: an icon, then the choice in words) */
  float room = SB_W - 2 * RAIL_X - L.lw[TYB] - L.lw[NB - 1] - (NB - 1) * 16, total = 0;
  for (int i = 0; i < NF; i++)
    total += L.lw[i];
  if (total > room && room > 0)
    for (int i = 0; i < NF; i++)
      L.lw[i] *= room / total;
}
static int is_open(int i) {
  (void)i;
  return 1;
} /* every pill shows its words (3.0.0: no icon-only filters) */
static float btn_w(int i) {
  return L.lw[i];
}
static void rail_paint(int snap) {
  rail_labels();
  float x = 0;
  int fi = L.zone == 0 ? L.ri : -1; /* the bar taking the focus leaves the pill where it was, as the page does */
  float px[NB], pw[NB];
  for (int i = 0; i < NB; i++) {
    float w = btn_w(i);
    if (i == NB - 1)
      x = SB_W - 2 * RAIL_X - w; /* the order sits apart at the far end: it sorts, it does not filter */
    else if (i == TYB)
      x = SB_W - 2 * RAIL_X - L.lw[NB - 1] - 16 - w; /* the type sits just before it */
    px[i] = x;
    pw[i] = w;
    if (snap || !L.laid) {
      tween_set(&L.bx[i], x);
      tween_set(&L.bw[i], w);
    } else {
      tween_to(&L.bx[i], x, GLIDE_DUR, GLIDE_EASE);
      tween_to(&L.bw[i], w, GLIDE_DUR, GLIDE_EASE);
    }
    tween_to(&L.la[i], is_open(i) ? 1 : 0, snap ? 0 : 0.18f, EASE_IN_OUT);
    if (snap || !L.laid)
      tween_set(&L.la[i], is_open(i) ? 1 : 0);
    x += w + 16;
  }
  L.laid = 1;
  if (fi != L.tab)
    pill_to(&L.pc, px[L.tab], RAIL_Y, pw[L.tab], PILL_H);
  else
    pill_hide(&L.pc);
  if (fi != NB - 1)
    pill_to(&L.ps, px[NB - 1], RAIL_Y, pw[NB - 1], PILL_H);
  else
    pill_hide(&L.ps);
  if (fi != TYB)
    pill_to(&L.pt, px[TYB], RAIL_Y, pw[TYB], PILL_H);
  else
    pill_hide(&L.pt);
  if (fi >= 0)
    pill_to(&L.pf, px[fi], RAIL_Y, pw[fi], PILL_H);
  else
    pill_hide(&L.pf);
}

/* ---- 3.0.0: My List has no head (a title's backdrop and details over the grid); the grid is the page ---- */
static void head_want(void) {
  L.cur.on = L.prev.on = 0;
  L.wantStage = 0;
}
/* ---- the screen ---- */
static void lift(int i) {
  if (i == L.fcur)
    return;
  L.fold = L.fcur;
  tween_set(&L.osc, L.fsc.v);
  tween_to(&L.osc, 1, 0.24f, EASE_OUT);
  L.fcur = i;
  tween_set(&L.fsc, 1);
  if (i >= 0) {
    tween_to(&L.fsc, 1.05f, 0.24f, EASE_OUT);
    static double last;
    if (focus_pops(&last))
      timer_start(&L.ringPop, 0.2f);
    else
      L.ringPop.on = 0;
  }
} /* held: no pop, the outline stays lit on the poster */
static void paint(void) {
  rail_paint(0);
  head_want();
  lift(L.zone == 1 ? L.idx : -1);
  tween_to(&L.ringA, L.zone == 1 ? 1 : 0, 0.16f, EASE_IN_OUT);
  int row = L.zone == 1 ? L.idx / COLS : 0;
  if (!app_scroll_hold())
    tween_to(&L.gridY, -row * row_h(), 0.32f, EASE_OUT);
} /* (a desktop's hover: the grid stays put) */
static void enter(const void *p) {
  (void)p;
  int keep = L.built && L.ver == lib_ver();
  if (!L.built)
    L.zone = 1; /* the first visit opens on the grid */
  L.built = 1;
  if (!keep) {
    L.ver = lib_ver();
    load();
    render();
  }
  L.pc.dur = L.ps.dur = L.pf.dur = L.pt.dur = GLIDE_DUR;
  bg_set(NULL, 0, NULL); /* no backdrop behind My List */
  L.cur.on = L.cur.on && L.shownId[0];
  L.prev.on = 0;
  L.headIn.on = L.factsIn.on = 0;
  rail_paint(1);
  if (!L.n) {
    L.zone = 0;
    L.ri = L.tab;
  }
  L.fcur = L.fold = -1;
  paint();
  tween_set(&L.gridY, L.gridY.to);
  timer_start(&L.gridIn, 0.3f + 0.12f);
  if (L.cur.on)
    timer_start(&L.headIn, 0.35f); /* every visit: the cards rise in and the head fades up again, not only the first */
}
/* before the first visit: the titles sorted, the first two rows of posters (as drawn) and the first title's
   backdrop, logo and details */
int lib_warm(void) {
  if (SCR == SCR_LIB)
    return 1;
  if (!L.built) {
    L.zone = 1;
    L.built = 1;
    L.ver = lib_ver();
    load();
    render();
    return 0;
  }
  int ok = 1;
  if (img_budget_mb() < 80) {
    const LibIt *o = at(0);
    if (o)
    return !o || sb_meta_cached(o->it.type, o->it.id) != NULL;
  } /* a small picture budget: the data only (see board_warm) */
  for (int i = 0; i < COLS * 2 && i < L.n; i++) {
    const char *src = at(i)->poster;
    if (!src[0])
      continue;
    int fit = card_fit(&at(i)->it, 0), h = (int)pic_h(&at(i)->it);
    img_get_shaped(src, (int)LW, h, CARD_R, fit);
    if (!img_shaped_loaded(src, (int)LW, h, CARD_R, fit) && !img_shaped_failed(src, (int)LW, h, CARD_R, fit))
      ok = 0;
  }
  const LibIt *o = at(0);
  if (!o)
    return ok;
  char bu[512];
  const char *b = sb_bg_mid(&o->it, bu, sizeof bu);
  if (b && *b) {
    img_get(b, 1280, 720, NULL);
    if (!img_loaded(b) && !img_failed(b))
      ok = 0;
  }
  return ok && sb_meta_cached(o->it.type, o->it.id) != NULL;
}
void lib_from_bar(void) {
  L.zone = 0;
  L.ri = L.tab;
  paint();
}
static const Item *focused(void) {
  const LibIt *o = L.zone == 1 ? at(L.idx) : NULL;
  return o ? &o->it : NULL;
}
static int key(int k) {
  if (L.zone == 0) {
    int r0 = L.ri;
    if (k == K_RIGHT) {
      if (L.ri < NB - 1)
        L.ri++;
      else
        nudge_start(&L.nudge, k);
    } else if (k == K_LEFT) {
      if (L.ri > 0)
        L.ri--;
      else
        nudge_start(&L.nudge, k);
    }
    if (L.ri != r0)
      sound_play(SND_FILTER); /* the filters' own tap */
    if ((k == K_RIGHT || k == K_LEFT) && L.ri < NF && L.ri != L.tab) {
      L.tab = L.ri;
      L.idx = 0;
      render();
    } /* a filter applies as the focus lands on it */
    else if (k == K_UP) {
      topnav_focus();
      rail_paint(0);
      return 1;
    } else if (k == K_OK && L.ri == TYB) {
      store_set("libType", T_KEY[(type_key() + 1) % 3]);
      sound_play(SND_FILTER);
      L.idx = 0;
      timer_start(&L.press, 0.25f);
      render();
      paint();
      return 1;
    } /* OK on the type: the next one */
    else if (k == K_OK && L.ri == NB - 1) {
      int si = (sort_key() + 1) % 4;
      store_set("libSort", S_KEY[si]);
      sound_play(SND_FILTER);
      L.idx = 0;
      timer_start(&L.press, 0.25f);
      render();
      paint();
      return 1;
    } /* OK on the sort: the next order */
    else if (k == K_OK && L.ri < NF && L.ri != L.tab) {
      L.tab = L.ri;
      L.idx = 0;
      sound_play(SND_FILTER);
      render();
    } /* a click on another filter: that one (the keys apply it as they land) */
    else if (k == K_DOWN || (k == K_OK && L.ri < NF)) {
      L.ri = L.tab;
      if (L.n)
        L.zone = 1;
      else
        nudge_start(&L.nudge, k);
    } /* down (or OK) into the titles */
    else if (k == K_BACK)
      return 0;
    paint();
    return 1;
  }
  int i0 = L.idx;
  if (k == K_RIGHT) {
    if (L.idx % COLS < COLS - 1 && L.idx < L.n - 1)
      L.idx++;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_LEFT) {
    if (L.idx % COLS > 0)
      L.idx--;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_DOWN) {
    if (L.idx + COLS < L.n)
      L.idx += COLS;
    else if (L.idx / COLS < (L.n - 1) / COLS)
      L.idx = L.n - 1;
    else
      nudge_start(&L.nudge, k);
  } else if (k == K_UP) {
    if (L.idx >= COLS)
      L.idx -= COLS;
    else {
      L.zone = 0;
      L.ri = L.tab;
    }
  } else if (k == K_BACK)
    return 0;
  (void)i0;
  paint();
  return 1;
}
/* a series' episode list came after the grid was made (or left): its watched / caught-up state may have changed, which
   moves it between the filters. Looked at every 2 s at most when the metadata moved; rebuilt only if a state differs */
static int lib_meta_moved(void) {
  static unsigned seen;
  static long minute;
  static double at;
  long mn = (long)(time(NULL) / 60); /* (an episode airing moves a series too: looked at each minute) */
  if (!L.built || (seen == sb_meta_version() && minute == mn) || app_now() - at < 2)
    return 0;
  seen = sb_meta_version();
  minute = mn;
  at = app_now();
  /* the library walked beside the list (load() took the titles in the library's order): none looked up by id, which
     walked the library once per series */
  const cJSON *lib = store_node("lib"), *x = cJSON_IsObject(lib) ? lib->child : NULL;
  for (int i = 0; i < L.nall; i++) {
    LibIt *o = &L.all[i];
    while (x && strncmp(js_str(x, "_id", ""), o->it.id, sizeof o->it.id - 1))
      x = x->next; /* (the entries load() left out) */
    if (!x)
      return 1; /* not where it was: the library moved under the list, which is read again */
    const cJSON *l = x->string && !strcmp(x->string, o->it.id) ? x : lib_get(o->it.id);
    x = x->next;
    if (strcmp(o->it.type, "series"))
      continue; /* (a series whose list left memory answers as the badges do: its last state is kept) */
    int c = 0, d = lib_node_watched(l, &o->it, &c);
    c = !d && c;
    if (d != o->done || c != o->caught)
      return 1;
  }
  return 0;
}
/* a series whose episode list is not in memory (after a start) has no watched answer: its list is fetched, two every
   2 s, each again after 10 minutes at the soonest; its answer is then kept (lib_item_watched) when the list leaves memory again */
static void lib_series_warm(void) {
  static double at;
  static struct {
    char id[64];
    double at;
  } tried[256]; /* the titles fetched lately (by id): each again after 10 minutes at the soonest */
  static int nt;
  static int from; /* where the last look stopped: a long history is gone through in turn, not its start again */
  if (!L.built || app_now() - at < 2)
    return;
  at = app_now();
  int n = 0, looked = 0;
  for (int q = 0, first = from; q < L.nall && n < 2; q++) {
    int i = (first + q) % L.nall;
    const Item *it = &L.all[i].it;
    if (strcmp(it->type, "series"))
      continue;
    if (++looked > 32)
      break; /* (the rest next time: each one's marks are read) */
    from = i + 1;
    if (sb_meta_cached("series", it->id) || lib_series_fresh(it->id))
      continue;
    int k = -1;
    for (int j = 0; j < nt && k < 0; j++)
      if (!strcmp(tried[j].id, it->id))
        k = j;
    if (k >= 0 && app_now() - tried[k].at < 600)
      continue;
    if (k < 0)
      k = nt < 256 ? nt++ : (int)(at * 7) % 256; /* (full: one replaced) */
    snprintf(tried[k].id, sizeof tried[k].id, "%s", it->id);
    tried[k].at = app_now();
    sb_meta_warm("series", it->id);
    n++;
  }
}
static void tick(float dt) {
  lib_series_warm();
  if (lib_meta_moved())
    L.ver = lib_ver() - 1;
  if (L.built && L.ver != lib_ver()) {
    L.ver = lib_ver();
    int nw = L.n;
    LibIt *was = nw && nw <= REM_MAX ? malloc(sizeof(LibIt) * (size_t)nw) : NULL;
    if (was)
      for (int i = 0; i < nw; i++)
        was[i] = *at(i); /* the grid as it was, to find one taken out */
    load();
    render_list(0); /* (the same page brought up to date: the cards stay where they are) */
    if (was && L.n == nw - 1)
      for (int i = 0; i < nw; i++) {
        int in = 0;
        for (int j = 0; j < L.n && !in; j++)
          in = !strcmp(at(j)->it.id, was[i].it.id);
        if (!in) {
          L.remIt = was[i];
          L.remIdx = i;
          L.remAt = app_now();
          break;
        }
      }
    free(was);
    if (!L.n) {
      L.zone = 0;
      L.ri = L.tab;
    }
    paint();
  } /* the library changed (the card menu, a sync) */
  for (int i = 0; i < NB; i++) {
    tween_tick(&L.bx[i], dt);
    tween_tick(&L.la[i], dt);
    tween_tick(&L.bw[i], dt);
  }
  pill_tick(&L.pc, dt);
  pill_tick(&L.ps, dt);
  pill_tick(&L.pt, dt);
  pill_tick(&L.pf, dt);
  timer_tick(&L.press, dt);
  nudge_tick(&L.nudge, dt);
  tween_tick(&L.gridY, dt);
  tween_tick(&L.sortDot, dt);
  tween_tick(&L.fsc, dt);
  tween_tick(&L.osc, dt);
  tween_tick(&L.ringA, dt);
  timer_tick(&L.ringPop, dt);
  timer_tick(&L.gridIn, dt);
  timer_tick(&L.headIn, dt);
  timer_tick(&L.factsIn, dt);
}
static float col_x(int c) {
  float x = GRID_X + c * LSTEP;
  return app_rtl() ? SB_W - x - LW : x;
}
/* the pointer: on a category or the sort, on a poster */
static void rail_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topnav_leave();
  if (was || L.zone != 0 || L.ri != i) {
    L.zone = 0;
    L.ri = i;
    paint();
  }
}
static void card_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topnav_leave();
  if (was || L.zone != 1 || L.idx != i) {
    L.zone = 1;
    L.idx = i;
    paint();
  }
}
static void draw_card(const LibIt *o, float x, float y, int load) {
  const char *src = o->poster;
  int fit = card_fit(&o->it, 0);
  float H = pic_h(&o->it);
  GLuint t = src[0] && (load || img_shaped_loaded(src, (int)LW, (int)H, CARD_R, fit))
                 ? img_get_shaped(src, (int)LW, (int)H, CARD_R, fit)
                 : 0;
  int failed = !t && (!src[0] || img_shaped_failed(src, (int)LW, (int)H, CARD_R, fit));
  if (card_is_channel(&o->it) && !o->it.video) {
    ph_surface(x, y, LW, LW, CARD_R);
    if (t)
      ph_picture(t, x, y, LW, LW, CARD_R, WHITE_A(255));
    text_draw(o->it.name, x + LW / 2, y + LW + 10, 25, 500, WHITE_A(240), 0, LW, ALIGN_CENTER);
    return;
  }
  if (!failed && fit == FIT_CONTAIN && t)
    ph_surface(x, y, LW, H, CARD_R);
  if (!failed)
    ph_picture(t, x, y, LW, H, CARD_R,
               WHITE_A(255)); /* the waiting look until the poster has faded in over it (corners are in the picture) */
  else {
    ph_surface(x, y, LW, H, CARD_R);
    text_draw_wrapped(o->it.name, app_rtl() ? x + LW - 16 : x + 16, y + 16, LW - 32, 6, 28, 400, WHITE_A(230), 0,
                      ALIGN_START, 28 * 1.3f);
  } /* the title only when the art failed */
  if (o->it.video && !failed)
    text_draw_wrapped(o->it.name, x + LW / 2, y + H + 10, LW, H > LW * 0.9f ? 2 : 3, 25, 500, WHITE_A(240), 0,
                      ALIGN_CENTER, 33);
  if (o->done) {
    float bx = app_rtl() ? x + 12 : x + LW - 12 - 46;
    gfx_shadow(bx, y + 14, 46, 46, 23, 10, BLACK_A(140));
    gfx_circle(bx + 23, y + 12 + 23, 23, acc_a(0.96f));
    icon_draw("check", bx + 9, y + 12 + 9, 28, WHITE_A(255));
  }
  if (o->cw) {
    gfx_rrect(x + 12, y + H - 12 - 5, LW - 24, 5, 2.5f, WHITE_A(64));
    float pw = (LW - 24) * clampf(o->pct, 0, 1);
    if (pw > 1)
      gfx_rrect(app_rtl() ? x + LW - 12 - pw : x + 12, y + H - 12 - 5, pw, 5, 2.5f, WHITE_A(255));
  }
}
static void facts_draw(Facts *F, float hx, float y, int al, int rtl) {
  float mw;
  if (!F->measured || ((F->meta[0] || F->gen[0]) && meta_stale(&F->mp))) {
    F->measured = 1; /* on the first frame they show */
    if (F->meta[0] || F->gen[0])
      meta_prep(&F->mp, F->meta, F->gen, NULL, 25);
    F->lftW = F->lft[0] ? text_width(F->lft, 25, 600, 0) : 0;
  }
  if (F->meta[0] || F->gen[0])
    mw = meta_draw_p(&F->mp, hx, y, WHITE_A(255), al);
  else
    mw = text_draw(F->bits, hx, y, 25, 600, WHITE_A(255), 0, 0, al);
  if (F->lft[0]) {
    float lx = mw > 0 ? 22 : 0, tw = F->lftW;
    text_draw(F->lft, rtl ? hx - mw - lx : hx + mw + lx, y, 25, 600, WHITE_A(255), 0, 0, al);
    if (F->left) {
      float bx = rtl ? hx - mw - lx - tw - 18 - 200 : hx + mw + lx + tw + 18, by = y + text_line_height(25) / 2 - 3;
      gfx_rrect(bx, by, 200, 6, 3, WHITE_A(64));
      float pw = 200 * clampf(F->pct, 0, 1);
      gfx_rrect(rtl ? bx + 200 - pw : bx, by, pw, 6, 3, WHITE_A(255));
    }
  }
  y += text_line_height(25) + 12;
  if (F->desc[0])
    text_draw_wrapped(F->desc, hx, y, 1150, 2, 27, 400, WHITE_A(209), 0, al, 40);
}
/* one title in the head at alpha a; old = the facts it had a moment ago, still fading out under the new ones (fk) */
static void draw(void) {
  int rtl = app_rtl();
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float hx = rtl ? SB_W - 48 : 48;
  /* the page's name, as Netflix's My List: no backdrop, no title's details over the grid */
  text_draw(T("My List"), hx, 118, 44, 600, WHITE_A(255), -0.4f, 0, al);
  /* the rail: pills under the buttons */
  float nx = L.zone == 0 ? nudge_x(&L.nudge) : 0, ny = L.zone == 0 ? nudge_y(&L.nudge) : 0;
#define RX(px, w) (rtl ? SB_W - RAIL_X - (px) - (w) : RAIL_X + (px))
  {
    const Pill *ps[3] = { &L.pc, &L.ps, &L.pt };
    for (int k = 0; k < 3; k++) {
      const Pill *p = ps[k];
      if (p->a.v > 0.001f) {
        gfx_opacity_push(p->a.v);
        gfx_rrect(RX(p->x.v, p->w.v), RAIL_Y, p->w.v, PILL_H, PILL_H / 2, WHITE_A(46));
        gfx_opacity_pop();
      }
    }
  }
  if (L.pf.a.v > 0.001f) {
    float pk = L.press.on ? (timer_x(&L.press) < 0.36f ? 1 - 0.04f * timer_x(&L.press) / 0.36f
                                                       : 0.96f + 0.04f * (timer_x(&L.press) - 0.36f) / 0.64f)
                          : 1; /* OK: the highlight gives under the press */
    float px = RX(L.pf.x.v, L.pf.w.v) + nx;
    gfx_opacity_push(L.pf.a.v);
    gfx_scale_push(pk, pk, px, RAIL_Y + PILL_H / 2);
    gfx_rrect(px, RAIL_Y + ny, L.pf.w.v, PILL_H, PILL_H / 2, RGB(0xe5, 0xe5, 0xe5));
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  for (int i = 0; i < NB; i++) {
    int f = L.zone == 0 && i == L.ri, open = is_open(i);
    float w = L.bw[i].v > 1 ? L.bw[i].v : btn_w(i), x = RX(L.bx[i].v, w), bxn = f ? nx : 0, byn = f ? ny : 0;
    hit_add(x, RAIL_Y, w, PILL_H, rail_focus, NULL, i, 0);
    (void)open;
    uint32_t fg = f ? RGB(0x14, 0x14, 0x14) : WHITE_A(235);
    float pad = i < NF ? fmaxf(4, (w - text_width(L.lbl[i], 26, 500, 0) - 10 - text_width(L.cnt[i], 26, 500, 0)) / 2) : 28;
    float ty = RAIL_Y + PILL_H / 2 - text_line_height(26) / 2.0f + byn;
    if (i >= NF) { /* the type and the sort: an icon, then the choice in words (OK moves to the next one) */
      icon_draw(i == TYB ? T_IC[type_key()] : "lib_sort", (rtl ? x + w - 24 - 30 : x + 24) + bxn, RAIL_Y + 15 + byn, 30,
                fg);
      pad = 24 + 30 + 10;
    }
    gfx_clip_push(x, RAIL_Y, w, PILL_H);
    float tx = (rtl ? x + w - pad : x + pad) + bxn;
    float tw = text_draw(L.lbl[i], tx, ty, 26, 500, fg, 0, 0, al);
    if (i < NF)
      text_draw(L.cnt[i], rtl ? tx - tw - 10 : tx + tw + 10, ty, 26, 500, col_alpha(fg, 0.6f), 0, 0, al);
    gfx_clip_pop();
  }
#undef RX
  /* the grid: the focused row on top, the rows around it */
  gfx_clip_push(34, GRID_TOP, SB_W - 34, SB_H - GRID_TOP);
  if (!L.n) {
    float y = GRID_TOP + 14 + 30;
    int any = L.nall > 0;
    text_draw(any ? T("Nothing here yet") : T("Your library is empty."), hx, y, 30, 600, WHITE_A(217), 0, SB_W - 96,
              al);
    text_draw(any ? T("Try another filter") : T("Hold OK on any title (or use + Library) to add it here."), hx,
              y + text_line_height(30) + 10, 25, 400, WHITE_A(191), 0, SB_W - 96, al);
  }

  float gy = L.gridY.v;
  int r0 = (int)(-gy / row_h() + 0.5f), fr = L.idx / COLS, rows = (L.n + COLS - 1) / COLS;
  float gx = L.zone == 1 ? nudge_x(&L.nudge) : 0, gyn = L.zone == 1 ? nudge_y(&L.nudge) : 0, y0;
  float rk = L.remAt > 0 ? (float)((app_now() - L.remAt) / 0.4) : 1;
  int rem = rk < 1;
  if (rem)
    rk = 1 - powf(1 - rk, 3);
  else
    L.remAt = 0;
  if (rem) {
    int j = L.remIdx;
    float sx = col_x(j % COLS), sy = ROW0_Y + (j / COLS) * row_h() + gy,
          s = 0.86f + 0.14f * (1 - rk); /* the one taken out, fading and shrinking where it was */
    gfx_opacity_push(1 - rk);
    gfx_scale_push(s, s, sx + LW / 2, sy + card_h() / 2);
    draw_card(&L.remIt, sx, sy, 0);
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  for (int pass = 0; pass < 2; pass++) /* the focused poster last, over its neighbours as it grows */
    for (int r = r0 - 1; r < rows; r++) {
      if (r < 0)
        continue;
      float y = ROW0_Y + r * row_h() + gy;
      if (y > SB_H)
        break;
      if (y + card_h() < GRID_TOP)
        continue;
      int near = r >= fr - 1 && r <= fr + 3;
      for (int c = 0; c < COLS; c++) {
        int i = r * COLS + c;
        if (i >= L.n)
          break;
        const LibIt *o = at(i);
        float x = col_x(c);
        if (rem && i >= L.remIdx) {
          int j = i + 1;
          float ox = col_x(j % COLS), oy = ROW0_Y + (j / COLS) * row_h() + gy;
          x = ox + (x - ox) * rk;
          y0 = oy + (y - oy) * rk;
        } else
          y0 = y; /* (one taken out before it: from its old place to its new one) */
        int isF = L.zone == 1 && i == L.idx;
        if (isF != pass)
          continue;
        hit_add(x, y0, LW, card_h(), card_focus, NULL, i, 0);
        float ia = 1, iy = 0;
        if (L.gridIn.on) {
          float t = L.gridIn.t - (c < 4 ? c * 0.03f : 0.12f);
          float k = clampf(t / 0.3f, 0, 1);
          k = 1 - powf(1 - k, 5);
          ia = k;
          iy = 26 * (1 - k);
        }
        if (ia < 1)
          gfx_opacity_push(ia);
        float hold = isF ? app_hold_progress() : 0;
        unsigned long long lk = lift_key(&L, i);
        gfx_offset_push(isF ? gx : 0, (isF ? gyn : 0) + iy);
        lift_begin(lk, isF, hold, x, y0, LW, pic_h(&at(i)->it), CARD_R);
        draw_card(o, x, y0, isF || near);
        if (hold > 0)
          hold_trace_draw(x, y0, LW, pic_h(&at(i)->it), CARD_R, ease_apply(EASE_IN_OUT, hold));
        lift_end(lk, x, y0, LW, pic_h(&at(i)->it), CARD_R);
        gfx_offset_pop();
        if (ia < 1)
          gfx_opacity_pop();
      }
    }
  gfx_clip_pop();
}
static int origin(float *x, float *y) {
  if (L.zone != 1 || !L.n || topNav.active)
    return 0;
  int c = L.idx % COLS, r = L.idx / COLS;
  *x = col_x(c) + LW / 2;
  *y = ROW0_Y + r * row_h() + L.gridY.v + card_h() / 2;
  return 1;
}
Screen libScreen = { enter, NULL, key, tick, draw, focused, NULL, NULL, origin };

/* ---- phones (screens/phone_lib.c): the same titles, filters and orders, read as data ---- */
void lib_ph_refresh(void) {
  lib_series_warm();
  if (lib_meta_moved())
    L.ver = lib_ver() - 1;
  if (!L.built || L.ver != lib_ver()) {
    L.built = 1;
    L.ver = lib_ver();
    load();
    render();
  }
}
int lib_ph_count(void) {
  return L.n;
}
const Item *lib_ph_item(int i) {
  const LibIt *o = at(i);
  return o ? &o->it : NULL;
}
int lib_ph_filter(void) {
  return L.tab;
}
void lib_ph_set_filter(int f) {
  if (f >= 0 && f < NF && f != L.tab) {
    L.tab = f;
    render();
  }
}
int lib_ph_filters(const char **labels, int *counts, int max) {
  int n = 0;
  for (int i = 0; i < NF && n < max; i++) {
    labels[n] = T(F_LB[i]);
    counts[n] = L.counts[i];
    n++;
  }
  return n;
}
int lib_ph_sort(void) {
  return sort_key();
}
void lib_ph_next_sort(void) {
  int si = (sort_key() + 1) % 4;
  store_set("libSort", S_KEY[si]);
  render();
}
const char *lib_ph_sort_label(void) {
  return T(S_LB[sort_key()]);
}
