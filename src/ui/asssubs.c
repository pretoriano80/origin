/* Styled ASS / SSA subtitles through libass.

   The thread: feeds libass the script header once and each event once (as the subtitle reader brings them), and renders
   only when what shows changes: at the next event start or end, after a seek, a new event that shows now, a new size;
   while an event with an animation (\t, \move, \k, \fad) shows, at the picture's rate, halved while a render takes over
   20 ms (down to a quarter). Renders above 100 ms that come too late for 3 s straight give up, not counting the 5 s
   after opening or a seek while libass's caches fill: the lines are drawn plain again (asssubs_too_slow). The blurs
   run in NEON on ARM TVs (c/blur_template.h). A finished
   frame is handed over whole: its pieces copied tight (8-bit alpha, colour, place), or, when libass says only the
   places moved, just the places. One too large for the atlas goes as a single picture (ui/assflat.h).

   The main thread: puts a new frame's pieces in the atlas (pieces over 1000 px are cut in tiles), keeps them while the
   frame shows and draws one tinted quad each. Nothing runs while no styled track is open.

   Fonts: the file's own (its Matroska attachments, read once from the file, at most an eighth of the memory free and
   32 MB), else the bundled Inter (Noto Sans Arabic for Arabic, Persian and Urdu tracks) for every family the script
   names. No system fonts are ever scanned. libass's caches are kept small on a TV with little memory (the
   weakest have 512 MB). */
#include "ui/asssubs.h"
#include "ui/assflat.h"
#include "ui/atlas.h"
#include "ui/gfx.h"
#include "core/fontfit.h"
#include "core/net.h"
#include "core/partread.h"
#include "platform/plat.h"
#include "platform/mem.h"
#include "libass/ass.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <time.h>
#include <stdarg.h>

#define TILE 1000
#define FLAT_PX \
  (4LL * ATLAS_W * ATLAS_H) /* more than this is a single picture: the atlas has 10 pages for everything */
static volatile double assRenderMs; /* the renders' running average, for Stats for nerds */
double asssubs_render_ms(void) {
  return assRenderMs;
}

typedef struct {
  int x, y, w, h;
  uint32_t color;
  unsigned char *bm;
} Piece; /* bm: w*h alpha, tight */
typedef struct {
  Piece *p;
  int n, posOnly;
  int fw, fh;
  unsigned char *flat; /* the whole frame as one picture, and no pieces */
} Frame;
typedef struct Inst {
  pthread_t th;
  pthread_mutex_t mu;
  pthread_cond_t cv;
  int dead;
  MkvSession *mkv;
  int track;
  char url[4096], lang[16];
  /* from the main thread (under mu) */
  double t, tAt;
  int playing;
  double fps;
  unsigned gen;
  int fw, fh, vw, vh;
  float vx, vy, vww, vhh, scale, raise;
  /* to it */
  Frame *pending;
  int slow, fail;
} Inst;
static Inst *cur; /* the open one (main thread) */
static struct {
  Piece *p;
  int n;
  AtlasSlot *s;
  int *ns;
  int fw, fh;
  int flat; /* it is the picture in flatTex */
} shown; /* the frame on screen: its pieces and their atlas slots (several per tiled piece) */
static GLuint flatTex; /* kept while the track is open: a large sign comes and goes */
static int flatW, flatH;
static int failSaid;

static double wall(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}
static void frame_free(Frame *f) {
  if (!f)
    return;
  if (!f->posOnly)
    for (int i = 0; i < f->n; i++)
      free(f->p[i].bm);
  free(f->p);
  free(f->flat);
  free(f);
}

/* ---- the file's fonts: its Attachments element, file by file, fonts only, within the cap ---- */
static int ebml_id(const unsigned char *b, int n, int o, unsigned *id) {
  if (o >= n)
    return 0;
  unsigned c = b[o];
  int l = c & 0x80 ? 1 : c & 0x40 ? 2 : c & 0x20 ? 3 : c & 0x10 ? 4 : 0;
  if (!l || o + l > n)
    return 0;
  unsigned v = 0;
  for (int i = 0; i < l; i++)
    v = v * 256 + b[o + i];
  *id = v;
  return l;
}
static int ebml_size(const unsigned char *b, int n, int o, long long *sz) {
  if (o >= n)
    return 0;
  unsigned c = b[o];
  int l = 1;
  unsigned m = 0x80;
  while (l <= 8 && !(c & m)) {
    l++;
    m >>= 1;
  }
  if (l > 8 || o + l > n)
    return 0;
  long long v = c & (m - 1);
  for (int i = 1; i < l; i++)
    v = v * 256 + b[o + i];
  *sz = v;
  return l;
}
static int read_at(NetRange *r, const char *url, long long at, long len, unsigned char **out, long *got) {
  long long total;
  int st;
  *out = NULL;
  *got = 0;
  if (net_range_get(r, url, at, len, out, got, &total, &st, 15000) == NR_OK && *got > 0)
    return 1;
  free(*out); /* (what came before the time was up) */
  *out = NULL;
  return 0;
}
static int is_font(const char *name, const char *mime) {
  const char *e = strrchr(name, '.');
  return strstr(mime, "font") || strstr(mime, "truetype") || strstr(mime, "opentype") ||
         (e && (!strcasecmp(e, ".ttf") || !strcasecmp(e, ".otf") || !strcasecmp(e, ".ttc")));
}
/* read by a thread of their own (tens of files and megabytes at some seconds each on a slow stream), and handed to
   libass, which is the renderer's alone, once they are all in; those read before a large one do not wait for it */
typedef struct {
  Inst *A;
  long long at;
  pthread_t th;
  int on, in; /* the thread is there; it has read them (under A->mu, as the rest from here on) */
  int give; /* a large one is on its way: those that are here go first */
  struct FontFile {
    char name[256];
    unsigned char *d;
    int len;
  } *f;
  int n;
} FontLoad;
static int is_dead(Inst *A) {
  pthread_mutex_lock(&A->mu);
  int d = A->dead;
  pthread_mutex_unlock(&A->mu);
  return d;
}
static int font_keep(FontLoad *L, const char *name, unsigned char *d, int len) {
  pthread_mutex_lock(&L->A->mu);
  if (L->n % 16 == 0) {
    struct FontFile *f = realloc(L->f, (size_t)(L->n + 16) * sizeof *f);
    if (!f) {
      pthread_mutex_unlock(&L->A->mu);
      return 0;
    }
    L->f = f;
  }
  struct FontFile *f = &L->f[L->n++];
  snprintf(f->name, sizeof f->name, "%s", name);
  f->d = d;
  f->len = len;
  pthread_mutex_unlock(&L->A->mu);
  return 1;
}
/* what the film has buffered, seconds (-1: not known, or the track is closed: the reader is not to be touched then) */
static double film_ahead(Inst *A) {
  pthread_mutex_lock(&A->mu);
  double b = A->dead ? -1 : mkv_buffered(A->mkv);
  pthread_mutex_unlock(&A->mu);
  return b;
}
static void fonts_first(FontLoad *L) { /* the fonts that are here, before the rest of a large one */
  pthread_mutex_lock(&L->A->mu);
  if (L->n) {
    L->give = 1;
    pthread_cond_signal(&L->A->cv);
  }
  pthread_mutex_unlock(&L->A->mu);
}
/* before each part of a font: 0 = stop, the track closed. The first MB of each comes at once; the rest of a large one
   lets the film go first while little of it is buffered: less than 8 s, less than 3 once a minute went by so, and no
   more after five minutes */
typedef struct {
  Inst *A;
  FontLoad *L;
  int parts, waited; /* (waited: tenths of a second, over all the fonts) */
} FontPace;
static int font_go(void *ud, int missed) {
  FontPace *w = ud;
  if (missed)
    for (int i = 0; i < missed * 10 && !is_dead(w->A); i++)
      nanosleep(&(struct timespec){ 0, 100000000 }, NULL);
  else if (w->parts++ > 0) {
    if (w->parts == 2)
      fonts_first(w->L);
    for (double b; !is_dead(w->A) && w->waited < 3000 && (b = film_ahead(w->A)) >= 0 && b < (w->waited < 600 ? 8 : 3);
         w->waited++)
      nanosleep(&(struct timespec){ 0, 100000000 }, NULL);
  }
  return !is_dead(w->A);
}
static void read_fonts(FontLoad *L) {
  Inst *A = L->A;
  long long at = L->at;
  long long cap = 32ll << 20;
  int fm = plat_mem_free_mb();
  if (fm > 0 && (long long)fm * (1 << 20) / 8 < cap)
    cap = (long long)fm * (1 << 20) / 8;
  NetRange *r = net_range_new();
  if (!r)
    return;
  unsigned char *b;
  long n;
  int fonts = 0, lost = 0;
  long long used = 0;
  FontPace pace = { A, L, 0, 0 };
  if (!read_at(r, A->url, at, 16, &b, &n)) {
    net_range_free(r);
    return;
  }
  unsigned id;
  long long sz;
  int il = ebml_id(b, (int)n, 0, &id), sl = il ? ebml_size(b, (int)n, il, &sz) : 0;
  free(b);
  if (!il || id != 0x1941A469 || !sl) {
    net_range_free(r);
    return;
  }
  long long first = at + il + sl, p = first, end = p + sz;
  int large = 0, late = 0; /* the large ones come after all the others, wherever they are in the file */
  while (!is_dead(A)) {
    if (p >= end) {
      if (late || !large)
        break;
      late = 1;
      p = first;
    }
    int ok = 0;
    for (int k = 0; k < 3 && !ok && (!k || font_go(&pace, k)); k++)
      ok = read_at(r, A->url, p, 4096, &b, &n);
    if (!ok)
      break; /* an AttachedFile's head: name, type, then its data */
    int al = ebml_id(b, (int)n, 0, &id), as = al ? ebml_size(b, (int)n, al, &sz) : 0;
    if (!al || !as) {
      free(b);
      break;
    }
    long long fileEnd = p + al + as + sz;
    char name[256] = "", mime[96] = "";
    long long dataAt = -1, dataLen = 0;
    if (id == 0x61A7)
      for (int o = al + as; o < n;) {
        unsigned cid;
        long long cs;
        int cl = ebml_id(b, (int)n, o, &cid), csl = cl ? ebml_size(b, (int)n, o + cl, &cs) : 0;
        if (!cl || !csl)
          break;
        int d = o + cl + csl;
        if (cid == 0x465C) {
          dataAt = p + d;
          dataLen = cs;
          break;
        }
        if (d + cs > n)
          break;
        if (cid == 0x466E)
          snprintf(name, sizeof name, "%.*s", (int)(cs < 255 ? cs : 255), b + d);
        else if (cid == 0x4660)
          snprintf(mime, sizeof mime, "%.*s", (int)(cs < 95 ? cs : 95), b + d);
        o = d + (int)cs;
      }
    free(b);
    int font = dataAt > 0 && dataLen > 0 && dataLen < (24 << 20) && is_font(name, mime), later = dataLen > PART_BYTES;
    if (font && later && !late)
      large = 1;
    else if (font && later == late && used + dataLen <= cap) {
      pace.parts = 0;
      unsigned char *f = part_read(r, A->url, dataAt, (long)dataLen, font_go, &pace);
      if (f && font_keep(L, name, f, (int)dataLen)) {
        used += dataLen;
        fonts++;
      } else {
        free(f);
        lost++;
      }
    }
    if (fileEnd <= p)
      break;
    p = fileEnd;
  }
  net_range_free(r);
  fprintf(stderr, "[ass] %d font(s) from the file, %.1f MB (at most %.0f MB here)%s\n", fonts, used / 1048576.0,
          cap / 1048576.0, lost && !is_dead(A) ? ", some could not be read" : "");
}
static void *font_thread(void *arg) {
  FontLoad *L = arg;
  plat_thread_background(5);
  read_fonts(L);
  pthread_mutex_lock(&L->A->mu);
  L->in = 1;
  pthread_cond_signal(&L->A->cv);
  pthread_mutex_unlock(&L->A->mu);
  return NULL;
}
/* those that are here, given to `lib` when there is one; how many */
static int fonts_take(FontLoad *L, ASS_Library *lib) {
  pthread_mutex_lock(&L->A->mu);
  struct FontFile *f = L->f;
  int n = L->n;
  L->f = NULL;
  L->n = L->give = 0;
  pthread_mutex_unlock(&L->A->mu);
  for (int i = 0; i < n; i++) {
    if (lib)
      ass_add_font(lib, f[i].name, (char *)f[i].d, f[i].len);
    free(f[i].d); /* (libass keeps its own copy) */
  }
  free(f);
  return n;
}
/* the thread's end (it stops at the part it is reading) and the fonts nobody took yet */
static int fonts_end(FontLoad *L, ASS_Library *lib) {
  if (!L->on)
    return 0;
  pthread_join(L->th, NULL);
  L->on = 0;
  return fonts_take(L, lib);
}

/* ---- the thread ---- */
static void ass_log(int level, const char *fmt, va_list va, void *ud) {
  (void)ud;
  if (level > 2)
    return;
  char b[256];
  vsnprintf(b, sizeof b, fmt, va);
  fprintf(stderr, "[ass] libass: %s\n", b);
} /* errors and warnings only */
typedef struct {
  ASS_Track *tr;
  double t; /* the film's time */
  int shows; /* one that came shows at t */
} Feed;
static void feed(void *ud, const char *ev, double s, double e) {
  Feed *f = ud;
  if (getenv("SB_ASS_EVLOG"))
    fprintf(stderr, "[ass] event %.2f-%.2f %.60s\n", s, e, ev);
  f->shows |= s <= f->t && f->t < e;
  ass_process_chunk(f->tr, (char *)ev, (int)strlen(ev), (long long)llround(s * 1000),
                    (long long)llround((e - s) * 1000));
}
/* the app's own font for lines whose font the film does not bring, with the height of the one they were written for
   (core/fontfit.h). libass finds it by its family; without it, it reads the file itself, as it is */
static void own_font(ASS_Library *lib, const char *path, const char *fam, int ar) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *d = n > 0 && n < (8 << 20) ? malloc((size_t)n) : NULL;
  /* (Arial's; an Arabic font needs more room between two lines, for its marks) */
  if (d && fread(d, 1, (size_t)n, f) == (size_t)n && fontfit(d, n, ar ? 1.0f : 0.905f, ar ? 0.35f : 0.212f))
    ass_add_font(lib, fam, (char *)d, (int)n); /* (it keeps a copy) */
  free(d);
  fclose(f);
}
/* the next moment what shows can change (an event starting or ending), and whether an animated one shows now */
/* an event animates now: \t, \move and karaoke over its whole time, a plain \fad(in,out) only while it fades (the rest
   of it is still: the fade's end and the fade-out's start count as changes) */
static int animates(const ASS_Event *e, long long now, long long *edge) {
  const char *x = e->Text;
  if (!x)
    return 0;
  if (strstr(x, "\\t(") || strstr(x, "\\move") || strstr(x, "\\k") || strstr(x, "\\K") || strstr(x, "\\fade("))
    return 1;
  const char *f = strstr(x, "\\fad(");
  if (!f)
    return 0;
  int a = 0, b = 0;
  if (sscanf(f + 5, "%d , %d", &a, &b) < 1 && sscanf(f + 5, "%d,%d", &a, &b) < 1)
    return 1;
  long long in = e->Start + a, out = e->Start + e->Duration - b;
  if (now < in || now >= out)
    return 1;
  *edge = in > now ? in : out;
  return 0;
}
static long long next_change(ASS_Track *t, long long now, int *anim) {
  long long nx = -1;
  *anim = 0;
  for (int i = 0; i < t->n_events; i++) {
    ASS_Event *e = &t->events[i];
    long long s = e->Start, en = e->Start + e->Duration;
    if (s > now) {
      if (nx < 0 || s < nx)
        nx = s;
    } else if (en > now) {
      long long edge = -1;
      if (nx < 0 || en < nx)
        nx = en;
      if (!*anim && animates(e, now, &edge))
        *anim = 1;
      if (edge > now && edge < nx)
        nx = edge;
    }
  }
  return nx;
}
static void *run(void *arg) {
  Inst *A = arg;
  FontLoad fonts = { .A = A };
  plat_thread_background(5); /* (below the drawing and the file reader: at normal priority its heavy renders kept the
                                reader of the lines it draws waiting). Not batch: its frames are timed, see the slow-frame fallback */
  char font[1200], fam[32];
  int ar = !strncasecmp(A->lang, "ar", 2) || !strncasecmp(A->lang, "fa", 2) || !strncasecmp(A->lang, "per", 3) ||
           !strncasecmp(A->lang, "ur", 2);
  snprintf(font, sizeof font, "%s/fonts/%s", plat_asset_dir(), ar ? "NotoSansArabic.ttf" : "OnestVariable.ttf");
  snprintf(fam, sizeof fam, "%s", ar ? "Noto Sans Arabic" : "Onest");
  ASS_Library *lib = ass_library_init();
  if (lib)
    ass_set_message_cb(lib, ass_log, NULL);
  ASS_Renderer *rd = lib ? ass_renderer_init(lib) : NULL;
  ASS_Track *tr = lib ? ass_new_track(lib) : NULL;
  if (!rd || !tr) {
    fprintf(stderr, "[ass] libass would not start\n");
    pthread_mutex_lock(&A->mu);
    A->fail = 1;
    pthread_mutex_unlock(&A->mu);
    goto out;
  }
  /* A sign can be a picture of 3,800 drawn shapes that comes and goes, and drawing it takes 90 MB of them at once, kept
     or not. Kept, it takes a TV a quarter of a second when it is back, not one and a half */
  int mem = plat_mem_total_mb(), keep = mem >= 800 ? mem / 20 : 12;
  ass_set_cache_limits(rd, mem >= 800 ? 10000 : 800, keep < 96 ? keep : 96);
  ass_set_hinting(rd, ASS_HINTING_NONE);
  ass_set_shaper(rd, ASS_SHAPING_COMPLEX);
  int fontsAsked = 0;
  long long attach = -1;
  unsigned cursor = 0, gen = ~0u;
  Feed events = { .tr = tr };
  int haveHeader = 0, captions = 0, fw = 0, fh = 0, vw = 0, vh = 0;
  float scale = 0, lastX = 0, lastY = 0, lastW = 0, lastH = 0, lastRaise = 0;
  long long nextAt = -1, lastNow = -1;
  int anim = 0;
  double slowSince = 0, warmAt = wall();
  unsigned warmGen = ~0u;
  int level = 0;
  struct {
    int n, frames;
    double sum, max, at;
  } stat = { 0, 0, 0, 0, wall() }; /* a line in the log every 30 s while it renders */
  for (;;) {
    pthread_mutex_lock(&A->mu);
    if (A->dead) {
      pthread_mutex_unlock(&A->mu);
      break;
    }
    double t = A->t + (A->playing ? wall() - A->tAt : 0), fps = A->fps > 1 ? A->fps : 24;
    int playing = A->playing;
    unsigned g = A->gen;
    int nfw = A->fw, nfh = A->fh, nvw = A->vw, nvh = A->vh;
    float nsc = A->scale, vx = A->vx, vy = A->vy, vww = A->vww, vhh = A->vhh, nraise = A->raise;
    int fed = 0, fontsIn = fonts.in, fontsGive = fonts.give;
    if (!haveHeader && mkv_listed(A->mkv)) {
      mkv_style(A->mkv, A->track, 1);
      char *h = mkv_track_header(A->mkv, A->track);
      if (h) {
        ass_process_codec_private(tr, h, (int)strlen(h));
        captions = strstr(h, "; Script generated by FFmpeg") != NULL;
        free(h);
      }
      haveHeader = 1;
      attach = mkv_attachments_at(A->mkv);
    }
    events.t = t;
    events.shows = 0;
    if (haveHeader)
      fed = mkv_events_since(A->mkv, A->track, &cursor, feed, &events); /* (under the reader's own lock, quick) */
    pthread_mutex_unlock(&A->mu);
    if (!haveHeader || nfw <= 0) {
      pthread_mutex_lock(&A->mu);
      if (!A->dead) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200000000;
        if (ts.tv_nsec >= 1000000000) {
          ts.tv_sec++;
          ts.tv_nsec -= 1000000000;
        }
        pthread_cond_timedwait(&A->cv, &A->mu, &ts);
      }
      pthread_mutex_unlock(&A->mu);
      continue;
    }
    if (!fontsAsked) {
      fontsAsked = 1;
      own_font(lib, font, fam, ar);
      ass_set_fonts(rd, font, fam, ASS_FONTPROVIDER_NONE, NULL, 0); /* first lines in the bundled font at once */
      fonts.at = attach;
      fonts.on = attach >= 0 && !pthread_create(&fonts.th, NULL, font_thread, &fonts);
    }
    if (fontsIn ? fonts_end(&fonts, lib) : fontsGive ? fonts_take(&fonts, lib) : 0) {
      ass_set_fonts(rd, font, fam, ASS_FONTPROVIDER_NONE, NULL, 1);
      gen = ~0u;
    }
    int resized = nfw != fw || nfh != fh || nvw != vw || nvh != vh || nsc != scale || vx != lastX || vy != lastY ||
                  vww != lastW || vhh != lastH || nraise != lastRaise;
    if (resized) {
      fw = nfw;
      fh = nfh;
      vw = nvw;
      vh = nvh;
      scale = nsc;
      ass_set_frame_size(rd, fw, fh);
      if (vw > 0 && vh > 0)
        ass_set_storage_size(rd, vw, vh);
      /* the picture's own rectangle inside the frame: the script is laid out over it */
      lastX = vx;
      lastY = vy;
      lastW = vww;
      lastH = vhh;
      lastRaise = nraise;
      if (captions && (vx < 0 || vy < 0 || vx + vww > fw || vy + vhh > fh)) {
        /* closed captions that FFmpeg wrote as this format: every line has a place, and they are the words said. They
           go over what shows of the picture, or the lowest line would leave the screen with it */
        float r = fminf(vx + vww, fw), b = fminf(vy + vhh, fh);
        vx = fmaxf(vx, 0);
        vy = fmaxf(vy, 0);
        vww = r - vx;
        vhh = b - vy;
        ass_set_storage_size(rd, (int)vww, (int)vhh); /* (the letters in their own width) */
      }
      int l = (int)floorf(vx), tp = (int)floorf(vy), rr = fw - (int)floorf(vx + vww), bb = fh - (int)floorf(vy + vhh);
      ass_set_margins(rd, tp, bb, l, rr);
      /* Fill and Zoom: the picture is larger than the screen (margins below 0). What the script places goes with it,
         the words said stay on the screen, in the size they have with the whole picture */
      ass_set_use_margins(rd, tp < 0 || bb < 0 || l < 0 || rr < 0);
      ass_set_font_scale(rd, scale > 0 ? scale : 1);
      ass_set_line_position(rd, nraise); /* the viewer's subtitle position: lines the script does not place itself */
    }
    long long now = llround(t * 1000);
    int jumped = lastNow >= 0 && now < lastNow - 50; /* (seeks come as a new gen) */
    int force = g != gen || resized || jumped || lastNow < 0, need;
    if (fed && !force && !(nextAt >= 0 && now >= nextAt))
      nextAt = next_change(tr, now, &anim); /* (one that came may be the next to start) */
    if (force || events.shows)
      need = 1;
    else if (!playing)
      need = 0;
    else if (anim)
      need = now >= lastNow + ((long long)(1000 / fps) << level) - 2; /* an animation: the picture's rate */
    else
      need = nextAt >= 0 && now >= nextAt; /* the next start or end */
    if (need) {
      int changed = 0;
      double t0 = wall();
      ASS_Image *im = ass_render_frame(rd, tr, now, &changed);
      {
        static int slowDev = -1;
        if (slowDev < 0)
          slowDev = getenv("SB_ASS_SLOW") ? atoi(getenv("SB_ASS_SLOW")) : 0;
        if (slowDev) {
          struct timespec z = { 0, slowDev * 1000000L };
          nanosleep(&z, NULL);
        }
      } /* development: SB_ASS_SLOW=<ms> per render */
      double ms = (wall() - t0) * 1000;
      if (g != gen || resized)
        changed = 2;
      gen = g;
      lastNow = now;
      nextAt = next_change(tr, now, &anim);
      if (changed) {
        Frame *f = calloc(1, sizeof *f);
        int cnt = 0;
        if (assflat_px(im) > FLAT_PX && (f->flat = assflat(im, fw, fh)))
          im = NULL;
        for (ASS_Image *i = im; i; i = i->next)
          if (i->w > 0 && i->h > 0)
            cnt++;
        f->p = calloc(cnt ? cnt : 1, sizeof *f->p);
        f->posOnly = changed == 1 && !f->flat;
        f->fw = fw;
        f->fh = fh;
        for (ASS_Image *i = im; i; i = i->next) {
          if (i->w <= 0 || i->h <= 0)
            continue;
          Piece *p = &f->p[f->n++];
          p->x = i->dst_x;
          p->y = i->dst_y;
          p->w = i->w;
          p->h = i->h;
          p->color = i->color;
          if (!f->posOnly) {
            p->bm = malloc((size_t)i->w * i->h);
            if (p->bm)
              for (int y = 0; y < i->h; y++)
                memcpy(p->bm + (size_t)y * i->w, i->bitmap + (size_t)y * i->stride, i->w);
          }
        }
        pthread_mutex_lock(&A->mu);
        if (A->pending && A->pending->posOnly == 0 &&
            f->posOnly) { /* the last whole frame was not taken yet: its places move, it stays whole */
          if (A->pending->n == f->n)
            for (int i = 0; i < f->n; i++) {
              A->pending->p[i].x = f->p[i].x;
              A->pending->p[i].y = f->p[i].y;
            }
          frame_free(f);
        } else {
          frame_free(A->pending);
          A->pending = f;
        }
        pthread_mutex_unlock(&A->mu);
      }
      {
        double rm = (wall() - t0) * 1000;
        assRenderMs = assRenderMs > 0 ? assRenderMs * 0.9 + rm * 0.1 : rm;
      } /* (Stats for nerds) */
      stat.n++;
      stat.sum += (wall() - t0) * 1000;
      if ((wall() - t0) * 1000 > stat.max)
        stat.max = (wall() - t0) * 1000;
      if (changed)
        stat.frames++;
      if (wall() - stat.at > (getenv("SB_ASS_NOFAIL") ? 10 : 30) && stat.n) {
        fprintf(stderr,
                "[ass] %d renders (%d changed) in %.0f s: %.1f ms on average, %.1f at most, %d events, rate 1/%d\n",
                stat.n, stat.frames, wall() - stat.at, stat.sum / stat.n, stat.max, tr->n_events, 1 << level);
        stat.n = stat.frames = 0;
        stat.sum = stat.max = 0;
        stat.at = wall();
      }
      if (anim && ms > 20 && level < 2)
        level++;
      else if (!anim || ms < 8)
        level = 0; /* half the rate while renders are slow */
      {
        static int keep = -1;
        if (keep < 0)
          keep = getenv("SB_ASS_NOFAIL") != NULL;
        if (keep)
          ms = 0;
      } /* (development: measuring, never giving up) */
      if (g != warmGen) {
        warmGen = g;
        warmAt = wall();
      } /* (a seek or a new size: its caches warm up again) */
      /* (a still one is slow only when it is over, or another has begun, by the time it is drawn) */
      if (ms > 100 && (anim || (nextAt >= 0 && now + ms >= nextAt)) && wall() - warmAt > 5) {
        if (!slowSince)
          slowSince = wall();
        else if (wall() - slowSince > 3) {
          fprintf(stderr, "[ass] renders over 100 ms and too late for 3 s: plain lines from now on\n");
          pthread_mutex_lock(&A->mu);
          A->fail = 1;
          pthread_mutex_unlock(&A->mu);
          break;
        }
      } else
        slowSince = 0;
    }
    /* sleep until the next change (or the next animation step), a new event, or a nudge from the main thread */
    double wait = 0.25;
    if (playing) {
      long long due = anim ? lastNow + ((long long)(1000 / fps) << level) : nextAt;
      if (due >= 0) {
        double w = (due - now) / 1000.0 + 0.0005;
        if (w < wait)
          wait = w;
      }
    }
    if (!need && wait < 0.002)
      wait = 0.002; /* (never a spin while the moment comes) */
    if (wait > 0.001) {
      pthread_mutex_lock(&A->mu);
      if (!A->dead && A->gen == gen && !(fonts.on && fonts.in)) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        long long ns = ts.tv_nsec + (long long)(wait * 1e9);
        ts.tv_sec += ns / 1000000000;
        ts.tv_nsec = ns % 1000000000;
        pthread_cond_timedwait(&A->cv, &A->mu, &ts);
      }
      pthread_mutex_unlock(&A->mu);
    }
  }
out:
  fonts_end(&fonts, NULL);
  if (tr)
    ass_free_track(tr);
  if (rd)
    ass_renderer_done(rd);
  if (lib)
    ass_library_done(lib);
  pthread_mutex_lock(&A->mu);
  int gone = A->dead;
  pthread_mutex_unlock(&A->mu);
  if (gone) {
    frame_free(A->pending);
    pthread_mutex_destroy(&A->mu);
    pthread_cond_destroy(&A->cv);
    free(A);
  } /* (else the main thread frees it when it closes) */
  else {
    pthread_mutex_lock(&A->mu);
    A->dead = 2;
    pthread_mutex_unlock(&A->mu);
  }
  return NULL;
}

/* ---- the main thread ---- */
static void shown_clear(void) {
  for (int i = 0; i < shown.n; i++) {
    for (int k = 0; k < shown.ns[i]; k++)
      atlas_release(&shown.s[i * 4 + k]);
    free(shown.p[i].bm);
  }
  free(shown.p);
  free(shown.s);
  free(shown.ns);
  memset(&shown, 0, sizeof shown);
}
static void
upload(int i) { /* a piece into the atlas: whole, or as tiles of up to TILE px (at most 2x2: bigger is cut short) */
  Piece *p = &shown.p[i];
  shown.ns[i] = 0;
  if (!p->bm)
    return;
  int tx = (p->w + TILE - 1) / TILE, ty = (p->h + TILE - 1) / TILE;
  if (tx > 2)
    tx = 2;
  if (ty > 2)
    ty = 2;
  for (int y = 0; y < ty; y++)
    for (int x = 0; x < tx; x++) {
      int w = p->w - x * TILE, h = p->h - y * TILE;
      if (w > TILE)
        w = TILE;
      if (h > TILE)
        h = TILE;
      if (w <= 0 || h <= 0)
        continue;
      unsigned char *b = p->bm;
      unsigned char *tmp = NULL;
      if (tx > 1 || ty > 1) {
        tmp = malloc((size_t)w * h);
        if (!tmp)
          continue;
        for (int r = 0; r < h; r++)
          memcpy(tmp + (size_t)r * w, p->bm + (size_t)(y * TILE + r) * p->w + x * TILE, w);
        b = tmp;
      }
      AtlasSlot *s = &shown.s[i * 4 + shown.ns[i]];
      if (atlas_put(b, w, h, -1, 1, s))
        shown.ns[i]++;
      free(tmp);
    }
}
void asssubs_open(MkvSession *mkv, int n, const char *url, const char *lang) {
  asssubs_close();
  failSaid = 0;
  Inst *A = calloc(1, sizeof *A);
  if (!A)
    return;
  A->mkv = mkv;
  A->track = n;
  snprintf(A->url, sizeof A->url, "%s", url ? url : "");
  snprintf(A->lang, sizeof A->lang, "%s", lang ? lang : "");
  A->tAt = wall();
  A->scale = 1;
  pthread_mutex_init(&A->mu, NULL);
  pthread_cond_init(&A->cv, NULL);
  if (pthread_create(&A->th, NULL, run, A)) {
    pthread_mutex_destroy(&A->mu);
    pthread_cond_destroy(&A->cv);
    free(A);
    return;
  }
  pthread_detach(A->th);
  cur = A;
  fprintf(stderr, "[ass] styled: track %d (%s)\n", n, lang && *lang ? lang : "?");
}
void asssubs_close(void) {
  shown_clear();
  if (flatTex)
    gfx_tex_free(flatTex);
  flatTex = 0;
  if (!cur)
    return;
  Inst *A = cur;
  cur = NULL;
  pthread_mutex_lock(&A->mu);
  int ended = A->dead == 2;
  A->dead = 1;
  pthread_cond_signal(&A->cv);
  pthread_mutex_unlock(&A->mu); /* it never touches the reader after this */
  if (ended) {
    frame_free(A->pending);
    pthread_mutex_destroy(&A->mu);
    pthread_cond_destroy(&A->cv);
    free(A);
  }
}
int asssubs_on(void) {
  return cur != NULL;
}
int asssubs_too_slow(void) {
  if (!cur || failSaid)
    return 0;
  pthread_mutex_lock(&cur->mu);
  int f = cur->fail;
  pthread_mutex_unlock(&cur->mu);
  if (f)
    failSaid = 1;
  return f;
}
void asssubs_tick(double t, int playing, double fps, float vx, float vy, float vw, float vh, int videoW, int videoH,
                  float scale, float raise) {
  Inst *A = cur;
  if (!A)
    return;
  float k = gfx_scale();
  if (SB_W * k > 1920)
    k = 1920 / SB_W;
  if (SB_H * k > 1080)
    k = 1080 / SB_H;
  int fw = (int)(SB_W * k + 0.5f), fh = (int)(SB_H * k + 0.5f); /* drawable pixels, bounded by full HD */
  if (fw < 1)
    fw = 1;
  if (fh < 1)
    fh = 1;
  vx *= fw / SB_W;
  vw *= fw / SB_W;
  vy *= fh / SB_H;
  vh *= fh / SB_H;
  pthread_mutex_lock(&A->mu);
  double pred = A->t + (A->playing ? wall() - A->tAt : 0);
  int nudge = fabs(pred - t) > 0.3 || playing != A->playing || fw != A->fw || fh != A->fh || videoW != A->vw ||
              videoH != A->vh || scale != A->scale || vx != A->vx || vy != A->vy || vw != A->vww || vh != A->vhh ||
              raise != A->raise;
  if (fabs(pred - t) > 0.3)
    A->gen++; /* a seek (or a delay changed): everything again at once */
  A->t = t;
  A->tAt = wall();
  A->playing = playing;
  A->fps = fps;
  A->fw = fw;
  A->fh = fh;
  A->vw = videoW;
  A->vh = videoH;
  A->scale = scale;
  A->raise = raise;
  A->vx = vx;
  A->vy = vy;
  A->vww = vw;
  A->vhh = vh;
  if (nudge)
    pthread_cond_signal(&A->cv);
  Frame *f = A->pending;
  A->pending = NULL;
  pthread_mutex_unlock(&A->mu);
  if (!f)
    return;
  if (f->posOnly && f->n == shown.n) {
    for (int i = 0; i < f->n; i++) {
      shown.p[i].x = f->p[i].x;
      shown.p[i].y = f->p[i].y;
    }
    frame_free(f);
    return;
  } /* only the places moved */
  if (f->posOnly) {
    frame_free(f);
    return;
  } /* (a move for a frame that never came: the next whole one follows) */
  shown_clear();
  shown.n = f->n;
  shown.p = f->p;
  shown.fw = f->fw;
  shown.fh = f->fh;
  if (f->flat) {
    if (flatTex && flatW == f->fw && flatH == f->fh)
      gfx_tex_update(flatTex, f->flat, 0, 0, flatW, flatH, 4);
    else {
      if (flatTex)
        gfx_tex_free(flatTex);
      flatTex = gfx_tex_create(f->flat, flatW = f->fw, flatH = f->fh, 4, 1);
    }
    shown.flat = 1;
  }
  f->p = NULL;
  f->n = 0;
  frame_free(f);
  shown.s = calloc(shown.n ? shown.n * 4 : 1, sizeof *shown.s);
  shown.ns = calloc(shown.n ? shown.n : 1, sizeof *shown.ns);
  for (int i = 0; i < shown.n; i++)
    upload(i);
}
void asssubs_draw(void) {
  if (cur && shown.flat)
    gfx_image(flatTex, 0, 0, SB_W, SB_H, 0, 0xFFFFFFFF, 0, 0, 1, 1);
  if (!cur || !shown.n || shown.fw <= 0)
    return;
  float kx = SB_W / shown.fw, ky = SB_H / shown.fh;
  for (int i = 0; i < shown.n; i++) {
    Piece *p = &shown.p[i];
    uint32_t c = ((uint32_t)(255 - (p->color & 0xff)) << 24) | (p->color >> 8);
    if (!(c >> 24))
      continue;
    int tx = (p->w + TILE - 1) / TILE;
    if (tx > 2)
      tx = 2;
    for (int k = 0; k < shown.ns[i]; k++) {
      AtlasSlot *s = &shown.s[i * 4 + k];
      if (!atlas_valid(s)) {
        for (int j = 0; j < shown.ns[i]; j++)
          atlas_release(&shown.s[i * 4 + j]);
        upload(i);
        s = &shown.s[i * 4 + k];
        if (k >= shown.ns[i] || !atlas_valid(s))
          break;
      } /* its page was reused: in again */
      int ox = (k % tx) * TILE, oy = (k / tx) * TILE;
      float u0, v0, u1, v1;
      atlas_uv(s, &u0, &v0, &u1, &v1);
      atlas_touch(s);
      gfx_alpha_tex_uv(atlas_tex(s->page), (p->x + ox) * kx, (p->y + oy) * ky, s->w * kx, s->h * ky, c, u0, v0, u1, v1);
    }
  }
}
