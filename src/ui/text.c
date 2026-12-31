#include "core/file_read.h"
#include "platform/plat.h"
#include "ui/text.h"
#include "ui/textcase.h"
#include "ui/bidi.h"
#include <SDL2/SDL.h>
#include "ui/gfx.h"
#include "ui/atlas.h"
#include "core/i18n.h"
#include "core/sbthread.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_GLYPH_H
#include FT_OUTLINE_H
#include <hb.h>
#include <hb-ft.h>
#include <hb-ot.h>
#include "stb_image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

/* ---- fonts ---------------------------------------------------------------------------------
   One FT_Face per (family, weight): the variable fonts are set to that weight once, and glyph
   rendering never changes the coordinates again (changing them per glyph is what makes variable
   fonts slow). Sizes are set per line with FT_Set_Pixel_Sizes. */
/* FAM_USER: the subtitle font the viewer chose from the device's. fam >= FAM_FB: the fallback file fam - FAM_FB */
enum { FAM_LATIN = 0, FAM_ARABIC = 1, FAM_ATKINSON = 2, FAM_USER = 3, FAM_FB = 4 };
enum { FID_NONE = -1, FID_TAG = -2 }; /* a run's font: no font has it (dropped); a flag drawn as a tag */
/* bitmap: 1 = colour PNG glyphs only (drawn as a mask), -1 = FreeType could not open it; ftpx: the FT size of a
 * fallback face */
typedef struct {
  int fam, weight;
  FT_Face face;
  hb_font_t *hb;
  int px, ftpx, bitmap;
} Font;
#define MAX_FONTS 16
#define MAX_FB 64
#define CPC_N 1024
/* one font set per thread: the drawing thread's, and the text thread's (FreeType faces are not shared across threads).
   fb: this thread's fallback fonts (fbState 0 untried, 1 ready, -1 unusable); cpc: which font a lone codepoint takes */
typedef struct {
  FT_Library lib;
  Font f[MAX_FONTS];
  int n;
  Font fb[MAX_FB];
  signed char fbState[MAX_FB];
  Font *inter;
  uint32_t cpcKey[CPC_N];
  short cpcFont[CPC_N];
} FontSet;
static FontSet mainSet;
#if SB_TPK
/* The Samsung host's fallback loader cannot initialise static TLS for this library. */
static pthread_key_t fontSetKey, shapeRtlKey;
static pthread_once_t textKeys = PTHREAD_ONCE_INIT;
static void text_keys_init(void) {
  pthread_key_create(&fontSetKey, NULL);
  pthread_key_create(&shapeRtlKey, NULL);
}
static FontSet *thread_fonts(void) {
  pthread_once(&textKeys, text_keys_init);
  FontSet *set = pthread_getspecific(fontSetKey);
  return set ? set : &mainSet;
}
static int thread_rtl(void) {
  pthread_once(&textKeys, text_keys_init);
  return (intptr_t)pthread_getspecific(shapeRtlKey) != 0;
}
static void text_set_fonts(FontSet *set) {
  pthread_once(&textKeys, text_keys_init);
  pthread_setspecific(fontSetKey, set);
}
static void set_thread_rtl(int rtl) {
  pthread_once(&textKeys, text_keys_init);
  pthread_setspecific(shapeRtlKey, (void *)(intptr_t)!!rtl);
}
#define FS (thread_fonts())
#define shapeRtl (thread_rtl())
#define SET_FS(set) text_set_fonts(set)
#define SET_SHAPE_RTL(rtl) set_thread_rtl(rtl)
#else
static _Thread_local FontSet *FS;
static _Thread_local int shapeRtl;
#define SET_FS(set) (FS = (set))
#define SET_SHAPE_RTL(rtl) (shapeRtl = (rtl))
#endif
#define fonts (FS->f)
#define nfonts (FS->n)
#define ft (FS->lib)
static unsigned char *fontData[FAM_FB];
static long fontLen[FAM_FB];
static float sscale = 1.0f; /* surface pixels per layout unit: glyphs are rasterised at that resolution */
static int uiRtl;
static int budgetLines; /* lines rasterised this frame */
#define LINES_PER_FRAME 6
#define TEXT_MS 10.0
static double statLineMs, statWidthMs;
static int statRaster, statShape, statLookups;
void text_stats(double *lineMs, double *widthMs, int *raster, int *shape, int *lookups) {
  *lineMs = statLineMs;
  *widthMs = statWidthMs;
  *raster = statRaster;
  *shape = statShape;
  *lookups = statLookups;
  statLineMs = statWidthMs = 0;
  statRaster = statShape = statLookups = 0;
}

/* ---- the viewer's own subtitle font: a file the device has installed, mapped when it is chosen -------------------
   Never copied: the file is mapped read-only and the pages that are not drawn from cost nothing. A choice takes a slot
   and a code that is never given again, carried through the text caches as the weight (TEXT_USERFONT_BASE + code), as
   Atkinson's is; choosing the same font again takes the same slot. When the slots are full the oldest choice makes
   room: its code is no longer found (a line asked with it is Onest's), and its mapping is left, not undone, as a thread
   may still be shaping with it. What is left mapped that way is bounded (USER_MAP_BUDGET). */
#define MAX_USER 12
#define USER_FILE_MAX (64u << 20)
#define USER_MAP_BUDGET (512u << 20) /* the address space all the fonts chosen in one session may take */
typedef struct {
  char path[400];
  int index, code;
  const unsigned char *data;
  size_t len;
} UserFont;
static UserFont userFont[MAX_USER]; /* a ring: the newest MAX_USER choices */
static int nUser, nextCode; /* nextCode only grows */
static size_t userMapped; /* every mapping made, kept or left */
static pthread_mutex_t usermu = PTHREAD_MUTEX_INITIALIZER;
static int face_has_table(hb_face_t *f, hb_tag_t t);
int text_user_font(const char *path, int index) {
  if (!path || !path[0] || strlen(path) >= sizeof userFont[0].path || index < 0)
    return 0;
  int slot = 0;
  pthread_mutex_lock(&usermu);
  for (int i = 0; i < nUser; i++)
    if (userFont[i].index == index && !strcmp(userFont[i].path, path)) {
      slot = TEXT_USERFONT_BASE + userFont[i].code;
      break;
    }
  if (!slot) {
    int fd = open(path, O_RDONLY), over = 0;
    struct stat st;
    if (fd >= 0 && !fstat(fd, &st) && st.st_size > 64 && (uint64_t)st.st_size <= USER_FILE_MAX &&
        !(over = userMapped + (size_t)st.st_size > USER_MAP_BUDGET)) {
      void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
      if (m != MAP_FAILED) {
        hb_blob_t *b = hb_blob_create((const char *)m, (unsigned)st.st_size, HB_MEMORY_MODE_READONLY, NULL, NULL);
        hb_face_t *hf = (unsigned)index < hb_face_count(b) ? hb_face_create(b, (unsigned)index) : NULL;
        int outl = hf && (face_has_table(hf, HB_TAG('g', 'l', 'y', 'f')) ||
                          face_has_table(hf, HB_TAG('C', 'F', 'F', ' ')) ||
                          face_has_table(hf, HB_TAG('C', 'F', 'F', '2')));
        if (outl && hb_face_get_glyph_count(hf) > 1) {
          UserFont *u = &userFont[nUser < MAX_USER ? nUser++ : nextCode % MAX_USER]; /* (full: the oldest) */
          snprintf(u->path, sizeof u->path, "%s", path);
          u->index = index;
          u->code = nextCode++;
          u->data = m;
          u->len = (size_t)st.st_size;
          userMapped += u->len;
          slot = TEXT_USERFONT_BASE + u->code;
        } else
          munmap(m, (size_t)st.st_size);
        if (hf)
          hb_face_destroy(hf);
        hb_blob_destroy(b);
      }
    }
    if (fd >= 0)
      close(fd);
    const char *base = strrchr(path, '/'); /* (the file's name: a folder can hold the user's name) */
    fprintf(stderr, "[text] subtitle font %s (face %d)%s\n", base ? base + 1 : path, index,
            slot   ? ""
            : over ? ": not mapped, the fonts chosen this session take too much room"
                   : ": unusable");
  }
  pthread_mutex_unlock(&usermu);
  return slot;
}
static int user_slot(int weight) { /* the code a weight carries, or -1 */
  return weight >= TEXT_USERFONT_BASE ? weight - TEXT_USERFONT_BASE : -1;
}
static int user_map(int weight, const unsigned char **data, long *len, int *index) { /* a code's file, or 0 */
  int code = user_slot(weight), ok = 0;
  pthread_mutex_lock(&usermu);
  for (int i = 0; code >= 0 && i < nUser; i++)
    if (userFont[i].code == code) {
      *data = userFont[i].data;
      *len = (long)userFont[i].len;
      *index = userFont[i].index;
      ok = 1;
      break;
    }
  pthread_mutex_unlock(&usermu);
  return ok;
}
static Font *font_get(int fam, int weight) {
  int i;
  for (i = 0; i < nfonts; i++)
    if (fonts[i].fam == fam && fonts[i].weight == weight)
      return &fonts[i];
  const unsigned char *data = fontData[fam];
  long dlen = fontLen[fam];
  int index = 0, wght = weight, reuse = -1;
  if (fam == FAM_USER) { /* the weight is the slot's code; the face itself is set to semibold like the bundled ones */
    if (!user_map(weight, &data, &dlen, &index))
      return NULL;
    wght = 600;
    if (nfonts >= MAX_FONTS) /* full: a subtitle font this thread used before makes room */
      for (i = 0; i < nfonts; i++)
        if (fonts[i].fam == FAM_USER)
          reuse = i;
  }
  if ((nfonts >= MAX_FONTS && reuse < 0) || !data)
    return NULL;
  Font nf, *f = &nf;
  memset(f, 0, sizeof *f);
  if (FT_New_Memory_Face(ft, data, dlen, index, &f->face))
    return NULL;
  /* the weight axis of the variable font */
  FT_MM_Var *mm = NULL;
  if (!FT_Get_MM_Var(f->face, &mm) && mm) {
    FT_Fixed coords[8];
    unsigned a;
    for (a = 0; a < mm->num_axis && a < 8; a++) {
      coords[a] = mm->axis[a].def;
      if (mm->axis[a].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
        FT_Fixed w = (FT_Fixed)wght << 16;
        if (w < mm->axis[a].minimum)
          w = mm->axis[a].minimum;
        if (w > mm->axis[a].maximum)
          w = mm->axis[a].maximum;
        coords[a] = w;
      }
    }
    FT_Set_Var_Design_Coordinates(f->face, mm->num_axis < 8 ? mm->num_axis : 8, coords);
    FT_Done_MM_Var(ft, mm);
  }
  f->fam = fam;
  f->weight = weight;
  f->hb = hb_ft_font_create_referenced(f->face);
  hb_ft_font_set_load_flags(f->hb, FT_LOAD_DEFAULT | FT_LOAD_NO_HINTING);
  if (reuse >= 0) {
    hb_font_destroy(fonts[reuse].hb);
    FT_Done_Face(fonts[reuse].face);
    fonts[reuse] = nf;
    return &fonts[reuse];
  }
  fonts[nfonts] = nf;
  return &fonts[nfonts++];
}
static void font_size(Font *f, int px) { /* px in surface pixels */
  if (f->px == px)
    return;
  if (f->fam >= FAM_FB) {
    hb_font_set_scale(f->hb, px * 64, px * 64);
    hb_font_set_ppem(f->hb, (unsigned)px, (unsigned)px);
  } /* HarfBuzz's own metrics: positions in 26.6 pixels, as hb-ft gives */
  else {
    FT_Set_Pixel_Sizes(f->face, 0, px);
    hb_ft_font_changed(f->hb);
  }
  f->px = px;
}

/* ---- fallback fonts ------------------------------------------------------------------------
   What Inter and Noto Sans Arabic lack (emoji, symbols, CJK, Korean, Hebrew, Thai, Indic scripts...)
   comes from the system's fonts, found by name at start (a directory listing: nothing is opened) and
   mapped only when a character first needs one. The TV's wide fonts are 5-13 MB; mapped pages cost
   nothing until touched and are never copied into the heap. The mapping and the HarfBuzz face are
   shared by both threads (HarfBuzz faces are safe to read from several); each thread makes its own
   hb_font for shaping and coverage, and its own FT_Face only when it rasterises a glyph.
   Colour-only emoji fonts (CBDT, sbix) have no outlines: their PNGs are decoded and drawn as an alpha
   mask, so they stay in the one text batch, tinted like the text (outline emoji fonts come first). */
enum { C_EMOJI = 1, C_SYM = 2, C_HAN = 4, C_KANA = 8, C_HANGUL = 16, C_GEN = 32, C_COLOR = 64, C_TAIL = 128 };
typedef struct {
  const char *name;
  int cls;
  hb_script_t sc[3];
} FbSpec;
typedef struct {
  char path[320];
  int cls;
  hb_script_t sc[3];
  int state, bitmap, index;
  const unsigned char *data;
  size_t len;
  hb_face_t *face;
} FbFile;
static FbFile fbf[MAX_FB];
static int nfb;
static pthread_mutex_t fbmu = PTHREAD_MUTEX_INITIALIZER;
static hb_unicode_funcs_t *uf;
/* the TV's /usr/share/fonts, matched by name prefix; files not named here are tried last */
static const FbSpec TVFONTS[] = {
  { "NotoEmoji-Regular", C_EMOJI },
  { "DroidEmoji", C_EMOJI },
  { "NotoColorEmoji", C_EMOJI | C_COLOR },
  { "LG_Display_Dingbat", C_SYM },
  { "LG_Display-Regular", C_SYM | C_HANGUL | C_GEN, { HB_SCRIPT_HEBREW, HB_SCRIPT_GREEK, HB_SCRIPT_CYRILLIC } },
  { "LG_Display_JP", C_KANA | C_HAN },
  { "DroidSansFallback", C_HAN | C_KANA | C_HANGUL | C_SYM | C_GEN },
  { "NanumGothic", C_HANGUL },
  { "DroidSansThai", 0, { HB_SCRIPT_THAI } },
  { "NotoSansKhmer", 0, { HB_SCRIPT_KHMER } },
  { "NotoSansLao", 0, { HB_SCRIPT_LAO } },
  { "NotoSansMyanmar", 0, { HB_SCRIPT_MYANMAR } },
  { "NotoSansSinhala", 0, { HB_SCRIPT_SINHALA } },
  { "LG_Display_Devanagari", 0, { HB_SCRIPT_DEVANAGARI } },
  { "LG_Display_Bengali", 0, { HB_SCRIPT_BENGALI } },
  { "LG_Display_Tamil", 0, { HB_SCRIPT_TAMIL } },
  { "LG_Display_Telugu", 0, { HB_SCRIPT_TELUGU } },
  { "LG_Display_Gujarati", 0, { HB_SCRIPT_GUJARATI } },
  { "LG_Display_Gurmukhi", 0, { HB_SCRIPT_GURMUKHI } },
  { "LG_Display_Kannada", 0, { HB_SCRIPT_KANNADA } },
  { "LG_Display_Malayalam", 0, { HB_SCRIPT_MALAYALAM } },
  { "LG_Display_Oriya", 0, { HB_SCRIPT_ORIYA } },
  { "DroidSansArmenian", 0, { HB_SCRIPT_ARMENIAN } },
  { "DroidSansGeorgian", 0, { HB_SCRIPT_GEORGIAN } },
  { "DroidSansHebrew", 0, { HB_SCRIPT_HEBREW } },
  { "DroidSansEthiopic", 0, { HB_SCRIPT_ETHIOPIC } },
  { "DroidNaskh", 0, { HB_SCRIPT_ARABIC } },
  { "Tinos", C_GEN, { HB_SCRIPT_HEBREW, HB_SCRIPT_GREEK, HB_SCRIPT_CYRILLIC } },
  { "DroidSans.", C_GEN },
  { "LG_Display-Light", C_GEN },
};
/* the Mac preview: the equivalent macOS fonts, by exact name */
static const FbSpec MACFONTS[] = {
  { "Apple Symbols.ttf", C_SYM },
  { "Apple Color Emoji.ttc", C_EMOJI | C_COLOR },
  { "PingFang.ttc", C_HAN },
  { "Hiragino Sans GB.ttc", C_HAN },
  { "\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xae\xe3\x83\x8e\xe8\xa7\x92\xe3\x82\xb4\xe3\x82\xb7\xe3\x83\x83\xe3\x82\xaf W3.ttc",
    C_KANA | C_HAN },
  { "AppleSDGothicNeo.ttc", C_HANGUL },
  { "ThonburiUI.ttc", 0, { HB_SCRIPT_THAI } },
  { "SFHebrew.ttf", 0, { HB_SCRIPT_HEBREW } },
  { "Kohinoor.ttc", 0, { HB_SCRIPT_DEVANAGARI } },
  { "KohinoorBangla.ttc", 0, { HB_SCRIPT_BENGALI } },
  { "KohinoorTelugu.ttc", 0, { HB_SCRIPT_TELUGU } },
  { "NotoSansArmenian.ttc", 0, { HB_SCRIPT_ARMENIAN } },
  { "SFGeorgian.ttf", 0, { HB_SCRIPT_GEORGIAN } },
  { "NotoSansMyanmar.ttc", 0, { HB_SCRIPT_MYANMAR } },
  { "Supplemental/Tamil Sangam MN.ttc", 0, { HB_SCRIPT_TAMIL } },
  { "Supplemental/Khmer Sangam MN.ttf", 0, { HB_SCRIPT_KHMER } },
  { "Supplemental/Lao Sangam MN.ttf", 0, { HB_SCRIPT_LAO } },
  { "Supplemental/Sinhala Sangam MN.ttc", 0, { HB_SCRIPT_SINHALA } },
  { "Supplemental/Gujarati Sangam MN.ttc", 0, { HB_SCRIPT_GUJARATI } },
  { "Supplemental/Gurmukhi Sangam MN.ttc", 0, { HB_SCRIPT_GURMUKHI } },
  { "Supplemental/Kannada Sangam MN.ttc", 0, { HB_SCRIPT_KANNADA } },
  { "Supplemental/Malayalam Sangam MN.ttc", 0, { HB_SCRIPT_MALAYALAM } },
  { "Supplemental/Oriya Sangam MN.ttc", 0, { HB_SCRIPT_ORIYA } },
  { "Supplemental/Arial Unicode.ttf", C_SYM | C_GEN },
};
#if SB_FONTS_CORETEXT
/* iOS: the fonts are in folders of their own under /System/Library/Fonts, named otherwise than a Mac's, and they move
   between versions; CoreText says which file it draws a sample of each script with (platform/ios/fonts_ios.c). The
   order and the classes follow MACFONTS */
static const FbSpec CTFONTS[] = {
  { "\xe2\x98\x85\xe2\x8c\x98", C_SYM }, /* ★⌘ */
  { "\xf0\x9f\x98\x80", C_EMOJI | C_COLOR },
  { "\xe6\xbc\xa2\xe5\xad\x97", C_HAN },
  { "\xe3\x81\x8b\xe3\x81\xaa\xe6\xbc\xa2", C_KANA | C_HAN },
  { "\xed\x95\x9c\xea\xb8\x80", C_HANGUL },
  { "\xe0\xb9\x84\xe0\xb8\x97\xe0\xb8\xa2", 0, { HB_SCRIPT_THAI } },
  { "\xd7\xa2\xd7\x91\xd7\xa8\xd7\x99\xd7\xaa", 0, { HB_SCRIPT_HEBREW } },
  { "\xe0\xa4\xb9\xe0\xa4\xbf\xe0\xa4\xa8\xe0\xa5\x8d\xe0\xa4\xa6\xe0\xa5\x80", 0, { HB_SCRIPT_DEVANAGARI } },
  { "\xe0\xa6\xac\xe0\xa6\xbe\xe0\xa6\x82\xe0\xa6\xb2\xe0\xa6\xbe", 0, { HB_SCRIPT_BENGALI } },
  { "\xe0\xb0\xa4\xe0\xb1\x86\xe0\xb0\xb2\xe0\xb1\x81", 0, { HB_SCRIPT_TELUGU } },
  { "\xd5\x80\xd5\xa1\xd5\xb5", 0, { HB_SCRIPT_ARMENIAN } },
  { "\xe1\x83\xa5\xe1\x83\x90\xe1\x83\xa0", 0, { HB_SCRIPT_GEORGIAN } },
  { "\xe1\x80\x99\xe1\x80\xbc\xe1\x80\x94\xe1\x80\xba", 0, { HB_SCRIPT_MYANMAR } },
  { "\xe0\xae\xa4\xe0\xae\xae\xe0\xae\xbf", 0, { HB_SCRIPT_TAMIL } },
  { "\xe1\x9e\x81\xe1\x9f\x92\xe1\x9e\x98", 0, { HB_SCRIPT_KHMER } },
  { "\xe0\xba\xa5\xe0\xba\xb2\xe0\xba\xa7", 0, { HB_SCRIPT_LAO } },
  { "\xe0\xb7\x83\xe0\xb7\x92\xe0\xb6\x82", 0, { HB_SCRIPT_SINHALA } },
  { "\xe0\xaa\x97\xe0\xab\x81\xe0\xaa\x9c", 0, { HB_SCRIPT_GUJARATI } },
  { "\xe0\xa8\x97\xe0\xa9\x81\xe0\xa8\xb0", 0, { HB_SCRIPT_GURMUKHI } },
  { "\xe0\xb2\x95\xe0\xb2\xa8\xe0\xb3\x8d\xe0\xb2\xa8", 0, { HB_SCRIPT_KANNADA } },
  { "\xe0\xb4\xae\xe0\xb4\xb2\xe0\xb4\xaf", 0, { HB_SCRIPT_MALAYALAM } },
  { "\xe0\xac\x93\xe0\xac\xa1\xe0\xac\xbc\xe0\xac\xbf", 0, { HB_SCRIPT_ORIYA } },
  { "\xe2\x88\x91\xe2\x86\x92\xe2\x96\xb6", C_SYM | C_GEN }, /* ∑→▶ */
};
int ios_font_file(const char *sample, char *path, size_t cap);
#endif
#ifdef SB_FONT_TABLE
#include SB_FONT_TABLE /* the platform's own list (target.h), as PLATFONTS */
#define EXACTFONTS PLATFONTS
#else
#define EXACTFONTS MACFONTS
#endif
static void fb_add(const char *dir, const char *name, int cls, const hb_script_t *sc) {
  if (nfb >= MAX_FB)
    return;
  FbFile *f = &fbf[nfb++];
  snprintf(f->path, sizeof f->path, "%s/%s", dir, name);
  f->cls = cls;
  if (sc)
    memcpy(f->sc, sc, sizeof f->sc);
}
#if SB_FONTS_CORETEXT
static void fb_coretext(void) {
  for (unsigned i = 0; i < sizeof CTFONTS / sizeof *CTFONTS; i++) {
    char p[320];
    if (!ios_font_file(CTFONTS[i].name, p, sizeof p) || access(p, R_OK)) {
      fprintf(stderr, "[text] no readable system font for sample %u%s%s\n", i, p[0] ? ": " : "", p);
      continue;
    }
    int k = 0;
    while (k < nfb && strcmp(fbf[k].path, p))
      k++;
    if (k < nfb) { /* one file for several scripts (a CJK collection, the system font): the classes add up */
      fbf[k].cls |= CTFONTS[i].cls;
      for (int a = 0; a < 3 && CTFONTS[i].sc[a]; a++)
        for (int b = 0; b < 3; b++)
          if (fbf[k].sc[b] == CTFONTS[i].sc[a] || !fbf[k].sc[b]) {
            fbf[k].sc[b] = CTFONTS[i].sc[a];
            break;
          }
      continue;
    }
    const char *slash = strrchr(p, '/');
    if (!slash)
      continue;
    char dir[320];
    snprintf(dir, sizeof dir, "%.*s", (int)(slash - p), p);
    fb_add(dir, slash + 1, CTFONTS[i].cls, CTFONTS[i].sc);
  }
  fprintf(stderr, "[text] %d system fallback fonts from CoreText\n", nfb);
}
#endif
static int cmp_name(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}
static void fb_init(void) {
  const char *dir = getenv("SB_FONTDIR"); /* development: another folder laid out like the TV's */
  int exact = 0;
#ifdef SB_FONT_DIR
  if (!dir) {
    dir = SB_FONT_DIR;
    exact = SB_FONTS_EXACT;
  }
#endif
#if SB_FONTS_CORETEXT
  if (!dir) {
    fb_coretext();
    return;
  }
#endif
  if (!dir)
    dir = "/usr/share/fonts";
  if (exact) {
    for (unsigned i = 0; i < sizeof EXACTFONTS / sizeof *EXACTFONTS; i++) {
      char p[400];
      snprintf(p, sizeof p, "%s/%s", dir, EXACTFONTS[i].name);
      if (!access(p, R_OK))
        fb_add(dir, EXACTFONTS[i].name, EXACTFONTS[i].cls, EXACTFONTS[i].sc);
    }
    return;
  }
  static char names[96][96];
  int nn = 0;
  DIR *d = opendir(dir);
  struct dirent *e;
  /* LG's jails mount /usr/share/fonts read-only for every app; should a firmware leave it out, the bundled
     faces still cover Latin, Greek, Cyrillic and Arabic, and other scripts show as boxes */
  if (!d) {
    fprintf(stderr, "[text] system fonts %s not readable (%s): bundled fonts only\n", dir, strerror(errno));
    return;
  }
  while ((e = readdir(d)) && nn < 96) {
    const char *x = strrchr(e->d_name, '.');
    if (!x || (strcasecmp(x, ".ttf") && strcasecmp(x, ".otf") && strcasecmp(x, ".ttc")) ||
        strstr(e->d_name, "LastResort") || strlen(e->d_name) >= 96)
      continue;
#if SB_FONT_SKIP_STYLES
    {
      static const char *skip[] = { "Bold",   "Italic",    "Light",   "Thin",    "Medium",  "Black",
                                    "Semi",   "Condensed", "Roboto",  "Mono",    "Display", "Serif",
                                    "Cutive", "Coming",    "Dancing", "Carrois", "Clock",   NULL };
      int sk = 0;
      for (int q = 0; skip[q] && !sk; q++)
        if (strstr(e->d_name, skip[q]))
          sk = 1;
      if (sk)
        continue;
    }
#endif
    snprintf(names[nn++], 96, "%s", e->d_name);
  }
  closedir(d);
  qsort(names, nn, sizeof names[0], cmp_name);
  char used[96] = { 0 };
  for (unsigned i = 0; i < sizeof TVFONTS / sizeof *TVFONTS; i++) {
    size_t l = strlen(TVFONTS[i].name);
    for (int k = 0; k < nn; k++)
      if (!used[k] && !strncmp(names[k], TVFONTS[i].name, l)) {
        used[k] = 1;
        fb_add(dir, names[k], TVFONTS[i].cls, TVFONTS[i].sc);
        break;
      }
  }
  for (int k = 0; k < nn; k++)
    if (!used[k])
      fb_add(dir, names[k], C_TAIL, NULL);
}
static int face_has_table(hb_face_t *f, hb_tag_t t) {
  hb_blob_t *b = hb_face_reference_table(f, t);
  unsigned n = hb_blob_get_length(b);
  hb_blob_destroy(b);
  return n > 0;
}
static int
face_weight_off(hb_face_t *f) { /* how far from an upright regular this face is (collections hold several weights) */
  hb_blob_t *b = hb_face_reference_table(f, HB_TAG('O', 'S', '/', '2'));
  unsigned n;
  const unsigned char *d = (const unsigned char *)hb_blob_get_data(b, &n);
  int off = 1000;
  if (n >= 64) {
    int w = d[4] << 8 | d[5], sel = d[62] << 8 | d[63];
    off = abs(w - 400) + (sel & 1 ? 500 : 0);
  }
  hb_blob_destroy(b);
  return off;
}
static FbFile *fb_file(int i) { /* maps the file the first time any thread needs it */
  FbFile *f = &fbf[i];
  pthread_mutex_lock(&fbmu);
  if (!f->state) {
    f->state = -1;
    int fd = open(f->path, O_RDONLY);
    struct stat st;
    if (fd >= 0 && !fstat(fd, &st) && st.st_size > 64) {
      void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
      if (m != MAP_FAILED) {
        hb_blob_t *b = hb_blob_create((const char *)m, (unsigned)st.st_size, HB_MEMORY_MODE_READONLY, NULL, NULL);
        unsigned nf = hb_face_count(b), idx = 0;
        int bestOff = 1 << 30;
        for (unsigned k = 0; k < nf && k < 32 && nf > 1; k++) {
          hb_face_t *t = hb_face_create(b, k);
          int o = face_weight_off(t);
          hb_face_destroy(t);
          if (o < bestOff) {
            bestOff = o;
            idx = k;
          }
        }
        hb_face_t *hf = hb_face_create(b, idx);
        hb_blob_destroy(b);
        f->index = (int)idx;
        int outl = face_has_table(hf, HB_TAG('g', 'l', 'y', 'f')) || face_has_table(hf, HB_TAG('C', 'F', 'F', ' ')) ||
                   face_has_table(hf, HB_TAG('C', 'F', 'F', '2'));
        int bm = hb_ot_color_has_png(hf); /* Apple's emoji font carries empty outlines beside its PNGs */
        if (hb_face_get_glyph_count(hf) > 1 && (outl || bm)) {
          f->data = m;
          f->len = (size_t)st.st_size;
          f->face = hf;
          f->bitmap = bm;
          f->state = 1;
        } else {
          hb_face_destroy(hf);
          munmap(m, (size_t)st.st_size);
        }
      }
    }
    if (fd >= 0)
      close(fd);
    fprintf(stderr, "[text] fallback font %s%s\n", f->path,
            f->state > 0 ? (f->bitmap ? " (colour, as a mask)" : "") : ": unusable");
  }
  int ok = f->state > 0;
  pthread_mutex_unlock(&fbmu);
  return ok ? f : NULL;
}
static Font *fb_font(int i) { /* this thread's font on fallback file i */
  if (!FS->fbState[i]) {
    FS->fbState[i] = -1;
    FbFile *ff = fb_file(i);
    if (ff) {
      Font *f = &FS->fb[i];
      memset(f, 0, sizeof *f);
      f->fam = FAM_FB + i;
      f->bitmap = ff->bitmap;
      f->hb = hb_font_create(ff->face);
      FS->fbState[i] = 1;
    }
  }
  return FS->fbState[i] > 0 ? &FS->fb[i] : NULL;
}
static FT_Face ft_sized(Font *f, int px) { /* the FreeType face at px, for rasterising (NULL: no outlines) */
  if (f->fam < FAM_FB) {
    font_size(f, px);
    return f->face;
  }
  if (f->bitmap)
    return NULL;
  if (!f->face) {
    FbFile *ff = &fbf[f->fam - FAM_FB];
    if (FT_New_Memory_Face(FS->lib, (const FT_Byte *)ff->data, (FT_Long)ff->len, ff->index, &f->face)) {
      f->face = NULL;
      f->bitmap = -1;
      return NULL;
    }
    f->ftpx = 0;
  }
  if (f->ftpx != px) {
    FT_Set_Pixel_Sizes(f->face, 0, px);
    f->ftpx = px;
  }
  return f->face;
}
static int font_has(Font *f, uint32_t c) {
  if (f->fam >= FAM_FB) {
    hb_codepoint_t g = 0;
    return hb_font_get_nominal_glyph(f->hb, c, &g) && g;
  }
  return FT_Get_Char_Index(f->face, c) != 0;
}
static long read_file(const char *path, unsigned char **out) {
  size_t n;
  *out = (unsigned char *)file_read_all(path, 16 * 1024 * 1024, &n);
  return (long)n;
}
static void *text_worker(void *a);
static int textThread;
static double syncMs;
static void text_take(void);
int text_init(const char *assetDir, float surfaceScale) {
  char p[1024];
  SET_FS(&mainSet);
  SET_SHAPE_RTL(uiRtl);
  if (FT_Init_FreeType(&ft))
    return 0;
  sscale = surfaceScale;
  snprintf(p, sizeof p, "%s/fonts/OnestVariable.ttf", assetDir);
  fontLen[0] = read_file(p, &fontData[0]);
  if (!fontLen[0]) {
    fprintf(stderr, "[text] no font at %s\n", p);
    return 0;
  }
  snprintf(p, sizeof p, "%s/fonts/NotoSansArabic.ttf", assetDir);
  fontLen[1] = read_file(p, &fontData[1]);
  snprintf(p, sizeof p, "%s/fonts/AtkinsonHyperlegibleNext.ttf", assetDir);
  fontLen[FAM_ATKINSON] = read_file(p, &fontData[FAM_ATKINSON]);
  if (!(mainSet.inter = font_get(FAM_LATIN, 400)))
    return 0;
  uf = hb_unicode_funcs_get_default();
  fb_init();
  if (!getenv("SB_TEXT_SYNC")) {
    pthread_t th;
    if (!sb_thread_start(&th, text_worker, NULL)) {
      pthread_detach(th);
      textThread = 1;
    }
  } /* SB_TEXT_SYNC: everything on the drawing thread (for comparison) */
  return 1;
}
void text_set_rtl(int r) {
  uiRtl = !!r;
  SET_SHAPE_RTL(uiRtl);
}
int text_rtl(void) {
  return uiRtl;
}
static unsigned frameNo;
static Uint64 frameT0;
/* the surface's scale can change (a phone turning, a film's canvas on a phone, a desktop window resized): lines are
   kept per scale (it is in their key), so the old ones are simply not found and age out */
void text_scale_now(void) {
  float g = gfx_scale();
  if (g > 0.05f && g != sscale)
    sscale = g;
}
void text_frame_begin(void) {
  text_scale_now();
  budgetLines = 0;
  frameNo++;
  atlas_frame();
  frameT0 = SDL_GetPerformanceCounter();
  syncMs = 0;
  text_take();
}

/* Inter's metrics scaled: ascent .969, descent .242 of the em (so the line box is ~1.21 em);
   Arabic lines use the same box so mixed layouts don't jump. Line height in the CSS was set per
   element; the box here is just where the texture starts and ends. */
static int line_h(int px) {
  return (int)(px * 1.21f + 0.999f);
}
/* Text size (Settings > Appearance): the sizes of running text grow by zoomK, headings much less and the largest (48
   and up) not at all, so a page keeps its shape; held at 1 for subtitles, which have their own size */
static float zoomK = 1;
static int zoomHeld;
void text_set_zoom(float k) {
  zoomK = k >= 0.8f && k <= 1.5f ? k : 1;
}
void text_zoom_hold(int on) {
  zoomHeld += on ? 1 : -1;
}
static int zp(int px) {
  if (zoomK == 1 || zoomHeld > 0 || px <= 0 || px >= 48)
    return px;
  float w = px <= 24 ? 1 : (48 - px) / 24.0f;
  return (int)(px * (1 + (zoomK - 1) * w) + 0.5f);
}
int text_line_height(int px) {
  return line_h(zp(px));
}

/* ---- unicode helpers --------------------------------------------------------------------- */
static int is_arabic(int cp) {
  return (cp >= 0x0600 && cp <= 0x06ff) || (cp >= 0x0750 && cp <= 0x077f) || (cp >= 0x08a0 && cp <= 0x08ff) ||
         (cp >= 0xfb50 && cp <= 0xfdff) || (cp >= 0xfe70 && cp <= 0xfeff);
}
/* ---- clusters and the font each one takes --------------------------------------------------- */
static int is_ri(uint32_t c) {
  return c >= 0x1F1E6 && c <= 0x1F1FF;
} /* regional indicators: two make a flag */
static int is_vs(uint32_t c) {
  return (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
}
static int is_ign(uint32_t c) {
  return c == 0x200D || c == 0x200C || is_vs(c) || (c >= 0xE0020 && c <= 0xE007F) || (c >= 0x200B && c <= 0x200F) ||
         (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF || c == 0x034F || c == 0x061C;
}
static int is_mark(uint32_t c) {
  if (c < 0x300)
    return 0;
  hb_unicode_general_category_t g = hb_unicode_general_category(uf, c);
  return g == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK || g == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
         g == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK;
}
/* continues the cluster before it: variation selectors, skin tones, tag letters, the keycap, combining marks */
static int is_ext(uint32_t c) {
  return c >= 0x300 && (is_vs(c) || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F) || is_mark(c));
}
static int cluster_end(const uint32_t *c, int n,
                       int i) { /* ZWJ sequences, keycaps, flags and marks stay with their base */
  int j = i + 1;
  if (is_ri(c[i]))
    return j < n && is_ri(c[j]) ? j + 1 : j;
  while (j < n) {
    if (is_ext(c[j]))
      j++;
    else if (c[j] == 0x200D && j + 1 < n)
      j += 2;
    else
      break;
  }
  return j;
}
static int cluster_cont(const uint32_t *c, int i) { /* c[i] (i > 0) belongs to the cluster before it */
  if (is_ri(c[i])) {
    int k = 0;
    while (i - 1 - k >= 0 && is_ri(c[i - 1 - k]))
      k++;
    return k & 1;
  }
  return is_ext(c[i]) || c[i] == 0x200D || c[i - 1] == 0x200D;
}
static int vs_base(uint32_t b) {
  return b == '#' || b == '*' || (b >= '0' && b <= '9') || b == 0xA9 || b == 0xAE || b >= 0x203C;
} /* can take an emoji variation */
static int emoji_default(uint32_t c) { /* emoji presentation without U+FE0F (close to Unicode's Emoji_Presentation; the
                                          rest take text fonts first) */
  if (c < 0x231A)
    return 0;
  if ((c >= 0x1F300 && c <= 0x1F6FF) || (c >= 0x1F900 && c <= 0x1FAFF) || c == 0x1F004 || c == 0x1F0CF ||
      c == 0x1F18E || (c >= 0x1F191 && c <= 0x1F19A) || (c >= 0x1F201 && c <= 0x1F251))
    return 1;
  if (c >= 0x2648 && c <= 0x2653)
    return 1;
  static const unsigned short L[] = { 0x231A, 0x231B, 0x23E9, 0x23EA, 0x23EB, 0x23EC, 0x23F0, 0x23F3, 0x25FD, 0x25FE,
                                      0x2614, 0x2615, 0x267F, 0x2693, 0x26A1, 0x26AA, 0x26AB, 0x26BD, 0x26BE, 0x26C4,
                                      0x26C5, 0x26CE, 0x26D4, 0x26EA, 0x26F2, 0x26F3, 0x26F5, 0x26FA, 0x26FD, 0x2705,
                                      0x270A, 0x270B, 0x2728, 0x274C, 0x274E, 0x2753, 0x2754, 0x2755, 0x2757, 0x2795,
                                      0x2796, 0x2797, 0x27B0, 0x27BF, 0x2B1B, 0x2B1C, 0x2B50, 0x2B55 };
  for (unsigned i = 0; i < sizeof L / sizeof *L; i++)
    if (L[i] == c)
      return 1;
  return 0;
}
static int cp_class(uint32_t c, int emoji, hb_script_t *sc) {
  *sc = hb_unicode_script(uf, c);
  if (emoji)
    return C_EMOJI;
  if (*sc == HB_SCRIPT_HAN || *sc == HB_SCRIPT_BOPOMOFO)
    return C_HAN;
  if (*sc == HB_SCRIPT_HIRAGANA || *sc == HB_SCRIPT_KATAKANA)
    return C_KANA;
  if (*sc == HB_SCRIPT_HANGUL)
    return C_HANGUL;
  if ((c >= 0x3000 && c <= 0x303F) || (c >= 0x3200 && c <= 0x33FF) || (c >= 0xFE30 && c <= 0xFE4F) ||
      (c >= 0xFF00 && c <= 0xFFEF))
    return C_HAN; /* CJK punctuation, enclosed and full-width forms */
  if (*sc == HB_SCRIPT_COMMON || *sc == HB_SCRIPT_INHERITED || *sc == HB_SCRIPT_UNKNOWN)
    return C_SYM;
  return 0; /* a script: the fonts named for it, then the general ones */
}
/* the order fallback files are tried in for a class: 0 its own, 1 the other picture fonts, 2 general, 3 colour emoji (a
 * mask), 4 unnamed files */
static int fb_rank(const FbFile *f, int cls, hb_script_t sc) {
  if (f->cls & C_COLOR)
    return 3;
  if (f->cls & C_TAIL)
    return 4;
  if ((f->cls & cls) || (sc && (f->sc[0] == sc || f->sc[1] == sc || f->sc[2] == sc)))
    return 0;
  if ((cls & (C_EMOJI | C_SYM)) && (f->cls & (C_EMOJI | C_SYM)))
    return 1;
  return f->cls & C_GEN ? 2 : -1;
}
static int fb_pick(const uint32_t *req, int nreq, int cls,
                   hb_script_t sc) { /* the first font with the whole cluster, else the first with its base */
  int baseOnly = FID_NONE;
  for (int rank = 0; rank <= 4; rank++)
    for (int i = 0; i < nfb; i++) {
      if (FS->fbState[i] < 0 || fb_rank(&fbf[i], cls, sc) != rank)
        continue;
      Font *f = fb_font(i);
      if (!f || !font_has(f, req[0]))
        continue;
      int all = 1;
      for (int k = 1; k < nreq && all; k++)
        all = font_has(f, req[k]);
      if (all)
        return FAM_FB + i;
      if (baseOnly == FID_NONE)
        baseOnly = FAM_FB + i;
    }
  return baseOnly;
}
static int pick_font(const uint32_t *c, int i, int j) {
  uint32_t b = c[i];
  if (j == i + 1 && b < 0x80)
    return FAM_LATIN;
  if (is_ri(b))
    return FID_TAG;
  if (is_arabic((int)b))
    return FAM_ARABIC;
  uint32_t req[8];
  int nreq = 0, emoji = 0;
  req[nreq++] = b;
  for (int k = i + 1; k < j; k++) {
    uint32_t d = c[k];
    if (d == 0xFE0F || d == 0x200D || d == 0x20E3 || (d >= 0x1F3FB && d <= 0x1F3FF) || (d >= 0xE0020 && d <= 0xE007F))
      emoji = 1;
    if (!is_ign(d) && nreq < 8)
      req[nreq++] = d;
  }
  if (!emoji)
    emoji = emoji_default(b);
  if (j > i + 1 && c[i + 1] == 0xFE0E)
    emoji = 0;
  unsigned key = 0, slot = 0;
  if (nreq == 1 && j == i + 1) {
    key = (b << 1 | (unsigned)emoji) + 1;
    slot = (b * 2654435761u) >> 22 & (CPC_N - 1);
    if (FS->cpcKey[slot] == key)
      return FS->cpcFont[slot];
  }
  Font *in = FS->inter;
  int allIn = in != NULL;
  for (int k = 0; k < nreq && allIn; k++)
    allIn = font_has(in, req[k]);
  int fid;
  if (allIn && !emoji)
    fid = FAM_LATIN;
  else {
    hb_script_t sc;
    int cls = cp_class(b, emoji, &sc);
    fid = fb_pick(req, nreq, cls, sc);
    if (fid == FID_NONE && in && font_has(in, b))
      fid = FAM_LATIN;
  }
  if (key) {
    FS->cpcKey[slot] = key;
    FS->cpcFont[slot] = (short)fid;
  }
  return fid;
}

/* ---- shaping a line into glyph positions ---------------------------------------------------
   The text goes through FriBidi for the embedding levels, is split into clusters (a ZWJ emoji
   sequence, a keycap, a flag, a letter with its marks), each cluster takes the first font that has
   all of it, runs of one level, one font and one script are shaped by HarfBuzz, and the runs are
   placed in visual order. Characters no font has are dropped, never drawn as boxes. */
typedef struct {
  Font *font;
  unsigned gid;
  float x, y;
  short gpx;
  unsigned char bold;
} Glyph; /* x,y: surface px, pen position; gpx: its own size (0 = the line's) */
typedef struct {
  float x, y, w, h;
} Box; /* a flag's tag outline: x from the line start, y from the baseline (surface px) */
typedef struct {
  Glyph *g;
  int n, cap;
  float width;
  int cutAt;
  Box *box;
  int nbox;
} Shaped;
static void glyph_push(Shaped *s, Font *f, unsigned gid, float x, float y, int bold) {
  if (s->n == s->cap) {
    if (s->cap > INT_MAX / 2)
      return;
    int cap = s->cap ? s->cap * 2 : 64;
    if ((size_t)cap > SIZE_MAX / sizeof *s->g)
      return;
    Glyph *glyphs = realloc(s->g, (size_t)cap * sizeof *glyphs);
    if (!glyphs)
      return;
    s->g = glyphs;
    s->cap = cap;
  }
  Glyph *g = &s->g[s->n++];
  g->font = f;
  g->gid = gid;
  g->x = x;
  g->y = y;
  g->gpx = 0;
  g->bold = (unsigned char)bold;
}
static void shaped_free(Shaped *s) {
  free(s->g);
  free(s->box);
}
/* shapes cps[a..b) with one font in one direction, appending glyphs at pen x; returns the advance.
   bold: a fallback face drawn for a heavy weight (it has one weight only): its outlines are thickened */
static float shape_run(Shaped *out, Font *f, const uint32_t *cps, int a, int b, int rtl, int px, float tracking,
                       float penX, hb_script_t sc, int bold) {
  if (rtl)
    tracking = 0; /* Arabic letters join: apart they are broken, closer they overlap, and their marks stray */
  font_size(f, px);
  hb_buffer_t *buf = hb_buffer_create();
  hb_buffer_add_codepoints(buf, cps, b, a, b - a);
  hb_buffer_set_direction(buf, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  if (f->fam >= FAM_FB) {
    hb_buffer_set_script(buf, sc ? sc : HB_SCRIPT_COMMON);
    hb_buffer_set_flags(buf, HB_BUFFER_FLAG_REMOVE_DEFAULT_IGNORABLES);
  } else
    hb_buffer_set_script(buf, f->fam == FAM_ARABIC ? HB_SCRIPT_ARABIC : HB_SCRIPT_LATIN);
  hb_buffer_set_language(buf, hb_language_get_default());
  hb_shape(f->hb, buf, NULL, 0); /* Onest as drawn: no stylistic sets */
  unsigned n = hb_buffer_get_length(buf);
  hb_glyph_info_t *gi = hb_buffer_get_glyph_infos(buf, NULL);
  hb_glyph_position_t *gp = hb_buffer_get_glyph_positions(buf, NULL);
  float x = penX;
  for (unsigned i = 0; i < n; i++) {
    if (!gi[i].codepoint)
      continue; /* a character this font lacks: nothing (no box, no gap) */
    glyph_push(out, f, gi[i].codepoint, x + gp[i].x_offset / 64.0f, -gp[i].y_offset / 64.0f, bold);
    x += gp[i].x_advance / 64.0f + tracking;
  }
  hb_buffer_destroy(buf);
  return x - penX;
}
/* a flag (two regional indicators) as its country code in small capitals inside a thin rounded outline: the
   emoji fonts this TV has show flags as boxes or not at all, and a monochrome flag says nothing */
static float shape_tag(Shaped *out, const uint32_t *cps, int a, int b, int px, float tracking, float pen) {
  uint32_t l[2];
  int k = 0;
  for (int i = a; i < b && k < 2; i++)
    l[k++] = 'A' + (cps[i] - 0x1F1E6);
  Font *f = font_get(FAM_LATIN, 600);
  if (!f)
    f = font_get(FAM_LATIN, 400);
  if (!f)
    return 0;
  int tpx = (int)(px * 0.56f + 0.5f);
  if (tpx < 6)
    tpx = 6;
  float gap = px * 0.1f, pad = px * 0.17f, capH = tpx * 0.727f, h = capH + px * 0.3f,
        mid = -px * 0.36f; /* centred on the capitals of the text */
  int g0 = out->n;
  float tw = shape_run(out, f, l, 0, k, 0, tpx, tpx * 0.04f, pen + gap + pad, 0, 0) - tpx * 0.04f;
  for (int i = g0; i < out->n; i++) {
    out->g[i].gpx = (short)tpx;
    out->g[i].y = mid + capH / 2;
  }
  float advance = tw + 2 * pad + 2 * gap + tracking;
  if (out->nbox == INT_MAX || (size_t)out->nbox >= SIZE_MAX / sizeof *out->box)
    return advance;
  Box *boxes = realloc(out->box, (out->nbox + 1) * sizeof *boxes);
  if (!boxes)
    return advance;
  out->box = boxes;
  Box *bx = &out->box[out->nbox++];
  bx->x = pen + gap;
  bx->y = mid - h / 2;
  bx->w = tw + 2 * pad;
  bx->h = h;
  return advance;
}
static int strong_script(hb_script_t sc) {
  return sc && sc != HB_SCRIPT_COMMON && sc != HB_SCRIPT_INHERITED && sc != HB_SCRIPT_UNKNOWN;
}
/* the whole line: cps are logical order; returns total advance; fills `out` in visual order */
static float shape_line(Shaped *out, const uint32_t *cps, int n, int px, int weight, float tracking) {
  if (n <= 0)
    return 0;
  signed char *levels = malloc((size_t)n);
  if (!levels)
    return 0;
  bidi_levels(cps, n, shapeRtl, levels);
  Font *atkinson = NULL, *own = NULL; /* the subtitle font: Atkinson's, or one the viewer chose from the device's */
  if (weight == TEXT_ATKINSON_SEMIBOLD) {
    weight = 600;
    atkinson = font_get(FAM_ATKINSON, weight);
  } else if (user_slot(weight) >= 0) {
    own = font_get(FAM_USER, weight); /* NULL when it cannot be made: the line is Onest's */
    weight = 600;
  }
  /* runs: same level, same font, and (for fallback fonts) one script; a Latin line is one cluster per letter, all Inter
   */
  typedef struct {
    int a, b, fid;
    hb_script_t sc;
    signed char lv;
  } Run;
  Run *runs = malloc(n * sizeof *runs);
  if (!runs) {
    free(levels);
    return 0;
  }
  int nr = 0;
  for (int i = 0; i < n;) {
    int j = cluster_end(cps, n, i), fid = pick_font(cps, i, j);
    uint32_t c = cps[i];
    hb_script_t sc = 0;
    /* spaces and punctuation join the run before them, so words don't split fonts at every space (not after emoji or
     * flags) */
    if (nr && j == i + 1 && (c == ' ' || c == '.' || c == ',' || c == ':' || (c >= '0' && c <= '9')) &&
        runs[nr - 1].lv == levels[i] && runs[nr - 1].b == i) {
      int pf = runs[nr - 1].fid;
      if (pf == FAM_LATIN || pf == FAM_ARABIC)
        fid = pf;
      else if (pf >= FAM_FB && strong_script(runs[nr - 1].sc) && font_has(&FS->fb[pf - FAM_FB], c))
        fid = pf;
    }
    if (fid == FID_NONE) {
      i = j;
      continue;
    }
    if ((atkinson || own) && fid == FAM_LATIN) { /* what the alternative has all of; Onest keeps the rest */
      Font *alt = own ? own : atkinson;
      int covered = 1;
      for (int k = i; k < j && covered; k++)
        covered = is_ign(cps[k]) || font_has(alt, cps[k]);
      if (covered)
        fid = own ? FAM_USER : FAM_ATKINSON;
    }
    if (fid >= FAM_FB) {
      sc = hb_unicode_script(uf, c);
      if (!strong_script(sc))
        sc = HB_SCRIPT_COMMON;
    }
    Run *p = nr ? &runs[nr - 1] : NULL;
    if (p && p->lv == levels[i] && p->fid == fid && fid != FID_TAG && p->b == i) {
      if (fid < FAM_FB || sc == HB_SCRIPT_COMMON || p->sc == sc) {
        p->b = j;
        i = j;
        continue;
      }
      if (p->sc == HB_SCRIPT_COMMON) {
        p->sc = sc;
        p->b = j;
        i = j;
        continue;
      }
    }
    runs[nr].a = i;
    runs[nr].b = j;
    runs[nr].fid = fid;
    runs[nr].sc = sc;
    runs[nr].lv = levels[i];
    nr++;
    i = j;
  }
  /* visual order of the runs: reorder an index list by the runs' levels */
  signed char *rl = malloc((size_t)nr + 1);
  int *map = malloc((nr + 1) * sizeof *map);
  float pen = 0;
  if (!rl || !map)
    goto done;
  for (int r = 0; r < nr; r++)
    rl[r] = runs[r].lv;
  bidi_order(rl, nr, map);
  for (int k = 0; k < nr; k++) {
    Run *r = &runs[map[k]];
    if (r->fid == FID_TAG) {
      pen += shape_tag(out, cps, r->a, r->b, px, tracking, pen);
      continue;
    }
    Font *f = r->fid >= FAM_FB ? fb_font(r->fid - FAM_FB) : r->fid == FAM_USER ? own : font_get(r->fid, weight);
    if (!f)
      f = font_get(FAM_LATIN, weight);
    if (!f)
      continue;
    pen += shape_run(out, f, cps, r->a, r->b, r->lv & 1, px, tracking, pen, r->sc, weight >= 600 && f->fam >= FAM_FB);
  }
done:
  free(levels);
  free(runs);
  free(rl);
  free(map);
  out->width = pen;
  return pen;
}
/* clean: what is shaped. Tabs and newlines become spaces; control characters, zero-width spaces, BOMs, soft
   hyphens, lone surrogates, non-characters and the replacement character go (some addons send them), and a
   variation selector after plain text (which it cannot change) goes too */
static uint32_t *to_cps(const char *utf8, int *n, int clean) {
  int len = (int)strlen(utf8), i = 0, k = 0;
  uint32_t *c = malloc((len + 1) * sizeof *c);
  if (!c) {
    *n = 0;
    return NULL;
  }
  while (i < len) {
    int cp = text_utf8_decode((const unsigned char *)utf8, len, &i);
    if (cp < 0)
      continue;
    if (clean) {
      if (cp == '\t' || cp == '\n' || cp == '\r')
        cp = ' ';
      else if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || cp == 0xad || cp == 0x200b || cp == 0xfeff || cp == 0x2060 ||
               (cp >= 0xd800 && cp <= 0xdfff) || (cp >= 0xfff9 && cp <= 0xfffd) || (cp & 0xffff) >= 0xfffe)
        continue;
      else if ((cp == 0xfe0f || cp == 0xfe0e) && !(k && vs_base(c[k - 1])))
        continue;
    }
    c[k++] = (uint32_t)cp;
  }
  *n = k;
  return c;
}
static int cps_to_utf8(const uint32_t *c, int n, char *out, int cap) {
  int k = 0;
  for (int i = 0; i < n && k + 4 < cap; i++) {
    uint32_t cp = c[i];
    if (cp < 0x80)
      out[k++] = (char)cp;
    else if (cp < 0x800) {
      out[k++] = (char)(0xc0 | (cp >> 6));
      out[k++] = (char)(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
      out[k++] = (char)(0xe0 | (cp >> 12));
      out[k++] = (char)(0x80 | ((cp >> 6) & 63));
      out[k++] = (char)(0x80 | (cp & 63));
    } else {
      out[k++] = (char)(0xf0 | (cp >> 18));
      out[k++] = (char)(0x80 | ((cp >> 12) & 63));
      out[k++] = (char)(0x80 | ((cp >> 6) & 63));
      out[k++] = (char)(0x80 | (cp & 63));
    }
  }
  out[k] = 0;
  return k;
}

/* ---- the line cache ----------------------------------------------------------------------- */
typedef struct {
  char *key;
  unsigned hash;
  SbLine line;
  unsigned lastUse;
  int used;
  AtlasSlot slot; /* where the line sits in the shared pages (page -1: a texture of its own) */
} Entry;
#define CACHE_N 1024
#define CACHE_MAX (CACHE_N * 3 / 4) /* lines kept: fuller, a miss probed hundreds of slots (~390 at 1016) */
static Entry cache[CACHE_N];
static unsigned cacheCount;
static unsigned fnv(const char *s) {
  unsigned h = 2166136261u;
  while (*s) {
    h ^= (unsigned char)*s++;
    h *= 16777619u;
  }
  return h;
}
static Entry *cache_find(const char *key, unsigned h, int *slot) {
  unsigned i = h % CACHE_N;
  for (int n = 0; n < CACHE_N; n++, i = (i + 1) % CACHE_N) {
    if (!cache[i].used) {
      if (slot)
        *slot = (int)i;
      return NULL;
    }
    if (cache[i].hash == h && !strcmp(cache[i].key, key)) {
      cache[i].lastUse = frameNo;
      atlas_touch(&cache[i].slot);
      return &cache[i];
    }
  }
  if (slot)
    *slot = -1;
  return NULL;
}
static void cache_drop(int i) {
  Entry *e = &cache[i];
  if (!e->used)
    return;
  if (e->slot.page < 0)
    gfx_tex_free(e->line.tex);
  else
    atlas_release(&e->slot);
  free(e->key);
  memset(e, 0, sizeof *e);
  cacheCount--;
  /* close the gap so the entries probed past it stay reachable */
  int j = i;
  for (;;) {
    j = (j + 1) % CACHE_N;
    if (!cache[j].used)
      break;
    int k = (int)(cache[j].hash % CACHE_N);
    if ((j > i && (k <= i || k > j)) || (j < i && (k <= i && k > j))) {
      cache[i] = cache[j];
      memset(&cache[j], 0, sizeof cache[j]);
      i = j;
    }
  }
}
static void cache_evict(void) { /* the least recently drawn line goes */
  unsigned oldest = 0xffffffffu;
  int at = -1;
  for (int i = 0; i < CACHE_N; i++)
    if (cache[i].used && cache[i].lastUse < oldest) {
      oldest = cache[i].lastUse;
      at = i;
    }
  if (at >= 0)
    cache_drop(at);
}
void text_gc(void) {
  for (int i = 0; i < CACHE_N; i++)
    if (cache[i].used && frameNo - cache[i].lastUse > 600)
      cache_drop(i);
}

/* rasterises shaped glyphs into an alpha bitmap and uploads it */
/* a colour glyph (CBDT / sbix PNG) as an alpha mask: coverage times a little of its brightness, so the drawing
   inside an emoji survives when it is tinted like the text; box-filtered down to the glyph's size */
static void blit_png(unsigned char *bmp, int w, int hgt, Font *f, unsigned gid, int px, float x, float base) {
  font_size(f, px);
  hb_glyph_extents_t ex;
  if (!hb_font_get_glyph_extents(f->hb, gid, &ex) || ex.width <= 0 || ex.height >= 0)
    return;
  hb_blob_t *pb = hb_ot_color_glyph_reference_png(f->hb, gid);
  unsigned len = 0;
  const char *d = hb_blob_get_data(pb, &len);
  int pw = 0, ph = 0, ch;
  unsigned char *p = len ? stbi_load_from_memory((const unsigned char *)d, (int)len, &pw, &ph, &ch, 4) : NULL;
  hb_blob_destroy(pb);
  if (!p)
    return;
  /* bitmap strikes put their own origin anywhere (Apple's sit on the baseline, a full em tall): fit the picture to
     the line box instead, centred, so colour and outline emoji line up with the text alike */
  float gw = ex.width / 64.0f, gh = -ex.height / 64.0f, th = px * 1.0f, k = th / gh;
  if (gw * k > px * 1.3f)
    k = px * 1.3f / gw;
  float x0 = x + ex.x_bearing / 64.0f * k, y0 = base - px * 0.97f + (px * 1.21f - gh * k) / 2;
  gw *= k;
  gh *= k;
  float kx = pw / gw, ky = ph / gh;
  for (int y = (int)floorf(y0); y < (int)ceilf(y0 + gh); y++) {
    if (y < 0 || y >= hgt)
      continue;
    int sy0 = (int)((y - y0) * ky), sy1 = (int)ceilf((y + 1 - y0) * ky);
    if (sy0 < 0)
      sy0 = 0;
    if (sy1 > ph)
      sy1 = ph;
    if (sy1 <= sy0)
      continue;
    for (int xx = (int)floorf(x0); xx < (int)ceilf(x0 + gw); xx++) {
      if (xx < 0 || xx >= w)
        continue;
      int sx0 = (int)((xx - x0) * kx), sx1 = (int)ceilf((xx + 1 - x0) * kx);
      if (sx0 < 0)
        sx0 = 0;
      if (sx1 > pw)
        sx1 = pw;
      if (sx1 <= sx0)
        continue;
      unsigned acc = 0, cnt = 0;
      for (int sy = sy0; sy < sy1; sy++)
        for (int sx = sx0; sx < sx1; sx++) {
          const unsigned char *q = p + ((size_t)sy * pw + sx) * 4;
          unsigned lum = (q[0] * 54u + q[1] * 183u + q[2] * 19u) >> 8;
          acc += q[3] * (100u + lum * 155u / 255u) / 255u;
          cnt++;
        }
      unsigned v = acc / cnt + bmp[y * w + xx];
      bmp[y * w + xx] = v > 255 ? 255 : (unsigned char)v;
    }
  }
  stbi_image_free(p);
}
static void raster_box(unsigned char *bmp, int w, int hgt, const Box *b, float x0, float y0,
                       float stroke) { /* a rounded outline, anti-aliased */
  float r = b->h * 0.24f, cx = x0 + b->w / 2, cy = y0 + b->h / 2;
  for (int y = (int)floorf(y0); y < (int)ceilf(y0 + b->h); y++) {
    if (y < 0 || y >= hgt)
      continue;
    for (int x = (int)floorf(x0); x < (int)ceilf(x0 + b->w); x++) {
      if (x < 0 || x >= w)
        continue;
      float qx = fabsf(x + 0.5f - cx) - (b->w / 2 - r), qy = fabsf(y + 0.5f - cy) - (b->h / 2 - r);
      float d = sqrtf(fmaxf(qx, 0) * fmaxf(qx, 0) + fmaxf(qy, 0) * fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) -
                r; /* < 0 inside */
      float cov = 0.5f - (fabsf(d + stroke / 2) - stroke / 2);
      if (cov <= 0)
        continue;
      if (cov > 1)
        cov = 1;
      unsigned v = (unsigned)(cov * 225) + bmp[y * w + x];
      bmp[y * w + x] = v > 255 ? 255 : (unsigned char)v;
    }
  }
}
static unsigned char *raster_bitmap(Shaped *s, int px, int *ow, int *oh,
                                    int *oasc) { /* any thread: glyphs into an alpha bitmap */
  int asc = (int)(px * 0.97f + 0.5f), hgt = (int)(px * 1.21f + 0.999f);
  int w = (int)ceilf(s->width) + 4;
  if (w < 1)
    w = 1;
  if (w > 4096)
    w = 4096;
  unsigned char *bmp = calloc((size_t)w, (size_t)hgt);
  if (!bmp)
    return NULL;
  for (int i = 0; i < s->nbox; i++)
    raster_box(bmp, w, hgt, &s->box[i], s->box[i].x + 2, asc + s->box[i].y, px / 18.0f < 1 ? 1 : px / 18.0f);
  for (int i = 0; i < s->n; i++) {
    Glyph *g = &s->g[i];
    int gpx = g->gpx ? g->gpx : px;
    if (g->font->bitmap == 1) {
      blit_png(bmp, w, hgt, g->font, g->gid, gpx, g->x + 2, asc + g->y);
      continue;
    }
    FT_Face fc = ft_sized(g->font, gpx);
    if (!fc)
      continue;
    if (FT_Load_Glyph(fc, g->gid,
                      FT_LOAD_DEFAULT | FT_LOAD_NO_HINTING |
                          (g->font->fam >= FAM_FB || g->font->fam == FAM_USER ? FT_LOAD_NO_BITMAP : 0) |
                          (g->bold ? 0 : FT_LOAD_RENDER)))
      continue;
    if (g->bold) {
      if (fc->glyph->format == FT_GLYPH_FORMAT_OUTLINE)
        FT_Outline_Embolden(&fc->glyph->outline, gpx * 64 / 26);
      if (FT_Render_Glyph(fc->glyph, FT_RENDER_MODE_NORMAL))
        continue;
    }
    FT_Bitmap *b = &fc->glyph->bitmap;
    int gx = (int)floorf(g->x + 0.5f) + fc->glyph->bitmap_left + 2, gy = asc - fc->glyph->bitmap_top + (int)g->y;
    int below = gy + (int)b->rows; /* a deep tail (Arabic's final letters, Thai's lower vowels) under the line box */
    if (below > hgt && below <= hgt + px) {
      unsigned char *taller = realloc(bmp, (size_t)w * below);
      if (taller) { /* (no memory: the tail is cut at the box) */
        memset(taller + (size_t)w * hgt, 0, (size_t)w * (below - hgt));
        bmp = taller;
        hgt = below;
      }
    }
    for (unsigned r = 0; r < b->rows; r++) {
      int y = gy + (int)r;
      if (y < 0 || y >= hgt)
        continue;
      for (unsigned c = 0; c < b->width; c++) {
        int x = gx + (int)c;
        if (x < 0 || x >= w)
          continue;
        unsigned v = b->buffer[r * b->pitch + c] + bmp[y * w + x];
        bmp[y * w + x] = v > 255 ? 255 : (unsigned char)v;
      }
    }
  }
  *ow = w;
  *oh = hgt;
  *oasc = asc;
  return bmp;
}
static void upload_line(unsigned char *bmp, int w, int hgt, int asc, SbLine *out,
                        AtlasSlot *slot) { /* the drawing thread: into the shared pages */
  if (atlas_put(bmp, w, hgt, -1, 1, slot)) {
    out->tex = atlas_tex(slot->page);
    atlas_uv(slot, &out->u0, &out->v0, &out->u1, &out->v1);
  } else {
    slot->page = -1;
    out->tex = gfx_tex_create(bmp, w, hgt, 1, 1);
    out->u0 = out->v0 = 0;
    out->u1 = out->v1 = 1;
  }
  out->w = w;
  out->h = hgt;
  out->baseline = asc;
}
static int rasterise(Shaped *s, int px, SbLine *out, AtlasSlot *slot) {
  int w, h, asc;
  unsigned char *bmp = raster_bitmap(s, px, &w, &h, &asc);
  if (!bmp)
    return 0;
  upload_line(bmp, w, h, asc, out, slot);
  free(bmp);
  return 1;
}

/* cut with an ellipsis so the shaped width fits maxW (surface px); returns the new cps count */
static int fit_ellipsis(uint32_t *cps, int n, int px, int weight, float tracking, float maxW, Shaped *s) {
  const uint32_t ell = 0x2026;
  int lo = 0, hi = n, best = 0;
  while (lo <= hi) { /* binary search on the prefix length */
    int mid = (lo + hi) / 2;
    uint32_t save = cps[mid];
    cps[mid] = ell;
    Shaped t = { 0 };
    float w = shape_line(&t, cps, mid + 1, px, weight, tracking);
    shaped_free(&t);
    cps[mid] = save;
    if (w <= maxW) {
      best = mid;
      lo = mid + 1;
    } else
      hi = mid - 1;
  }
  while (best > 0 && cluster_cont(cps, best))
    best--; /* never inside a cluster (half a flag, a broken ZWJ sequence) */
  /* don't cut right after a space */
  while (best > 0 && cps[best - 1] == ' ')
    best--;
  cps[best] = ell;
  s->n = 0;
  s->nbox = 0;
  shape_line(s, cps, best + 1, px, weight, tracking);
  return best + 1;
}

/* ---- the text thread ---------------------------------------------------------------------------
   Bulk lines (a screen opening with dozens of labels) are shaped and rasterised here with its own fonts; the drawing
   thread only uploads the finished bitmaps. A line the frame can afford (the first two, or while under TEXT_SYNC_MS of
   text work) is still made at once, so a small change shows in the same frame. */
#define TEXT_SYNC_MS 2.5
#define TQ 256
typedef struct {
  char *key;
  unsigned hash;
  char *utf8;
  int px, weight, rtl;
  float tracking, maxW, scale;
} TReq;
typedef struct {
  char *key;
  unsigned hash;
  unsigned char *bmp;
  int w, h, asc, cut;
  float width, scale;
} TRes;
static TReq tq[TQ];
static int tqh, tqn;
static TRes tr[TQ];
static int trn;
static pthread_mutex_t tmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tcv = PTHREAD_COND_INITIALIZER;
static struct {
  char *key;
  unsigned hash;
} pend[TQ];
static int npend; /* asked of the thread, not back yet (drawing thread only) */
int text_pending(void) {
  return npend > 0;
}
static int pend_has(const char *k, unsigned h) {
  for (int i = 0; i < npend; i++)
    if (pend[i].hash == h && !strcmp(pend[i].key, k))
      return 1;
  return 0;
}
static void pend_del(const char *k, unsigned h) {
  for (int i = 0; i < npend; i++)
    if (pend[i].hash == h && !strcmp(pend[i].key, k)) {
      free(pend[i].key);
      pend[i] = pend[--npend];
      return;
    }
}
static int fit_ellipsis(uint32_t *cps, int n, int px, int weight, float tracking, float maxW, Shaped *s);
static void *text_worker(void *a) {
  plat_thread_background(4);
  (void)a;
  static FontSet ws;
  SET_FS(&ws);
  if (FT_Init_FreeType(&ws.lib))
    return NULL;
  ws.inter = font_get(FAM_LATIN, 400);
  for (;;) {
    pthread_mutex_lock(&tmu);
    while (!tqn)
      pthread_cond_wait(&tcv, &tmu);
    TReq q = tq[tqh];
    tqh = (tqh + 1) % TQ;
    tqn--;
    pthread_mutex_unlock(&tmu);
    SET_SHAPE_RTL(q.rtl);
    int n;
    uint32_t *cps = to_cps(q.utf8, &n, 1);
    float sc = q.scale;
    int spx = (int)(q.px * sc + 0.5f);
    float str = q.tracking * sc;
    Shaped sh = { 0 };
    if (cps) /* (no memory for the code points: no bitmap, so nothing is cached and the line is asked again) */
      shape_line(&sh, cps, n, spx, q.weight, str);
    int cut = 0;
    if (cps && q.maxW > 0 && sh.width > q.maxW * sc) {
      fit_ellipsis(cps, n, spx, q.weight, str, q.maxW * sc, &sh);
      cut = 1;
    }
    TRes r;
    memset(&r, 0, sizeof r);
    r.key = q.key;
    r.hash = q.hash;
    r.cut = cut;
    r.width = sh.width;
    r.scale = sc;
    r.bmp = cps ? raster_bitmap(&sh, spx, &r.w, &r.h, &r.asc) : NULL;
    shaped_free(&sh);
    free(cps);
    free(q.utf8);
    pthread_mutex_lock(&tmu);
    if (trn < TQ)
      tr[trn++] = r;
    else {
      free(r.key);
      free(r.bmp);
    }
    pthread_mutex_unlock(&tmu);
  }
  return NULL;
}
static int text_ask(const char *key, unsigned h, const char *utf8, int px, int weight, float tracking, float maxW) {
  if (npend >= TQ)
    return 0;
  pthread_mutex_lock(&tmu);
  if (tqn >= TQ) {
    pthread_mutex_unlock(&tmu);
    return 0;
  }
  TReq *q = &tq[(tqh + tqn) % TQ];
  q->key = strdup(key);
  q->hash = h;
  q->utf8 = strdup(utf8);
  char *pending = strdup(key);
  if (!q->key || !q->utf8 || !pending) {
    free(q->key);
    free(q->utf8);
    free(pending);
    pthread_mutex_unlock(&tmu);
    return 0;
  }
  q->px = px;
  q->weight = weight;
  q->rtl = uiRtl;
  q->tracking = tracking;
  q->maxW = maxW;
  q->scale = sscale;
  tqn++;
  pthread_cond_signal(&tcv);
  pthread_mutex_unlock(&tmu);
  pend[npend].key = pending;
  pend[npend].hash = h;
  npend++;
  return 1;
}
static void text_take(void) { /* the thread's finished lines into the cache (uploads are a few KB each) */
  TRes got[TQ];
  int n;
  pthread_mutex_lock(&tmu);
  n = trn;
  memcpy(got, tr, n * sizeof *got);
  trn = 0;
  pthread_mutex_unlock(&tmu);
  for (int i = 0; i < n; i++) {
    TRes *r = &got[i];
    pend_del(r->key, r->hash);
    int slot;
    if (r->bmp && !cache_find(r->key, r->hash, &slot) &&
        !(cacheCount >= CACHE_MAX || slot < 0 ? (cache_evict(), cache_find(r->key, r->hash, &slot), slot < 0) : 0)) {
      SbLine line = { 0 };
      AtlasSlot aslot;
      upload_line(r->bmp, r->w, r->h, r->asc, &line, &aslot);
      float sc = r->scale > 0 ? r->scale : sscale;
      line.width = r->width / sc;
      line.w = (int)ceilf(line.w / sc);
      line.h = (int)ceilf(line.h / sc);
      line.baseline = (int)(line.baseline / sc + 0.5f);
      line.ellipsis = r->cut;
      Entry *e = &cache[slot];
      e->key = r->key;
      r->key = NULL;
      e->hash = r->hash;
      e->line = line;
      e->lastUse = frameNo;
      e->used = 1;
      e->slot = aslot;
      cacheCount++;
      statRaster++;
    }
    free(r->key);
    free(r->bmp);
  }
}
/* cache keys are built for every label / picture in every frame: printf's float formatting was a tenth of the
   drawing thread's time on the TV */
static char *key_int(char *p, long v) {
  char t[24];
  int n = 0;
  unsigned long u = v < 0 ? (unsigned long)(-v) : (unsigned long)v;
  do {
    t[n++] = (char)('0' + u % 10);
    u /= 10;
  } while (u);
  if (v < 0)
    *p++ = '-';
  while (n)
    *p++ = t[--n];
  return p;
}
static long key_round(float f) {
  return (long)(f >= 0 ? f + 0.5f : f - 0.5f);
}
static char keybuf[4200];
static void build_key(char *b, size_t cap, const char *utf8, int px, int weight, float tracking, float maxW) {
  char *q = b;
  q = key_int(q, px);
  *q++ = '|';
  q = key_int(q, weight);
  *q++ = '|';
  q = key_int(q, key_round(tracking * 100));
  *q++ = '|';
  q = key_int(q, key_round(maxW));
  *q++ = '|';
  q = key_int(q, uiRtl);
  *q++ = '|';
  q = key_int(q, key_round(sscale * 256));
  *q++ = '|';
  size_t n = strlen(utf8), room = cap - (size_t)(q - b) - 1;
  if (n > room)
    n = room;
  memcpy(q, utf8, n);
  q[n] = 0;
}
static const SbLine *text_line_(const char *utf8, int px, int weight, float tracking, float maxW);
/* (the _at functions take the size as drawn, the Text size already applied) */
static const SbLine *line_at(const char *utf8, int px, int weight, float tracking, float maxW) {
  Uint32 t0 = SDL_GetTicks();
  const SbLine *l = text_line_(utf8, px, weight, tracking, maxW);
  statLineMs += SDL_GetTicks() - t0;
  statLookups++;
  return l;
}
const SbLine *text_line(const char *utf8, int px, int weight, float tracking, float maxW) {
  return line_at(utf8, zp(px), weight, tracking, maxW);
}
static const SbLine *text_line_(const char *utf8, int px, int weight, float tracking, float maxW) {
  if (!utf8)
    utf8 = "";
  build_key(keybuf, sizeof keybuf, utf8, px, weight, tracking, maxW);
  unsigned h = fnv(keybuf);
  int slot;
  Entry *e = cache_find(keybuf, h, &slot);
  if (e && e->slot.page >= 0 && !atlas_valid(&e->slot)) {
    int at = (int)(e - cache);
    cache_drop(at);
    e = cache_find(keybuf, h, &slot);
  } /* its page was wiped */
  if (e)
    return &e->line;
  if (pend_has(keybuf, h))
    return NULL; /* on its way from the text thread */
  if (textThread && budgetLines >= 2 && syncMs > TEXT_SYNC_MS) {
    text_ask(keybuf, h, utf8, px, weight, tracking, maxW);
    return NULL;
  } /* the rest goes to the text thread */
  if (!textThread && budgetLines >= LINES_PER_FRAME &&
      (double)(SDL_GetPerformanceCounter() - frameT0) * 1000.0 / (double)SDL_GetPerformanceFrequency() > TEXT_MS)
    return NULL;
  budgetLines++;
  Uint64 ts0 = SDL_GetPerformanceCounter();
  if (cacheCount >= CACHE_MAX || slot < 0) {
    cache_evict();
    cache_find(keybuf, h, &slot);
    if (slot < 0)
      return NULL;
  }
  int n;
  uint32_t *cps = to_cps(utf8, &n, 1);
  if (!cps) /* no memory: drawn on a later frame, never cached as an empty line */
    return NULL;
  int spx = (int)(px * sscale + 0.5f);
  float str = tracking * sscale;
  Shaped s = { 0 };
  shape_line(&s, cps, n, spx, weight, str);
  statShape++;
  statRaster++;
  int cut = 0;
  if (maxW > 0 && s.width > maxW * sscale) {
    fit_ellipsis(cps, n, spx, weight, str, maxW * sscale, &s);
    cut = 1;
  }
  SbLine line = { 0 };
  AtlasSlot aslot;
  char *key = strdup(keybuf);
  if (!key || !rasterise(&s, spx, &line, &aslot)) {
    free(key);
    shaped_free(&s);
    free(cps);
    return NULL;
  }
  line.width = s.width / sscale;
  line.w = (int)ceilf(line.w / sscale);
  line.h = (int)ceilf(line.h / sscale);
  line.baseline = (int)(line.baseline / sscale + 0.5f);
  line.ellipsis = cut;
  shaped_free(&s);
  free(cps);
  e = &cache[slot];
  e->key = key;
  e->hash = h;
  e->line = line;
  e->lastUse = frameNo;
  e->used = 1;
  e->slot = aslot;
  cacheCount++;
  syncMs += (double)(SDL_GetPerformanceCounter() - ts0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
  return &e->line;
}
/* widths alone: a drawn line already knows its own; anything else (the prefixes wrapping tries, labels measured for
   layout) is shaped once and kept here, never rasterised (asking for a line here used to rasterise every prefix) */
#define WC_N 4096
typedef struct {
  unsigned hash;
  char *key;
  float w;
} WEnt;
static WEnt wcache[WC_N];
static float width_at(const char *utf8, int px, int weight, float tracking) {
  if (!utf8 || !*utf8)
    return 0;
  static char wk[4200];
  build_key(wk, sizeof wk, utf8, px, weight, tracking, 0);
  unsigned h = fnv(wk);
  int slot;
  Entry *e = cache_find(wk, h, &slot);
  if (e)
    return e->line.width;
  WEnt *we = &wcache[h & (WC_N - 1)];
  if (we->key && we->hash == h && !strcmp(we->key, wk))
    return we->w;
  Uint32 t0 = SDL_GetTicks();
  int n;
  uint32_t *cps = to_cps(utf8, &n, 1);
  if (!cps) /* no memory: not measured, and not remembered as taking no space */
    return 0;
  Shaped s = { 0 };
  float w = shape_line(&s, cps, n, (int)(px * sscale + 0.5f), weight, tracking * sscale) / sscale;
  shaped_free(&s);
  free(cps);
  statShape++;
  statWidthMs += SDL_GetTicks() - t0;
  free(we->key);
  we->key = strdup(wk);
  we->hash = h;
  we->w = w;
  return w;
}
float text_width(const char *utf8, int px, int weight, float tracking) {
  return width_at(utf8, zp(px), weight, tracking);
}
static float draw_at(const char *utf8, float x, float y, int px, int weight, uint32_t color, float tracking, float maxW,
                     int align) {
  if (!utf8 || !*utf8)
    return 0;
  const SbLine *l = line_at(utf8, px, weight, tracking, maxW);
  if (!l)
    return 0;
  {
    int r = uiRtl && !gfx_mirrored();
    if (align == ALIGN_START)
      align = r ? ALIGN_RIGHT : ALIGN_LEFT;
    else if (align == ALIGN_END)
      align = r ? ALIGN_LEFT : ALIGN_RIGHT;
  } /* (mirrored: laid out left to right, the mirror turns it) */
  float dx = align == ALIGN_CENTER ? -l->width / 2 : align == ALIGN_RIGHT ? -l->width : 0;
  /* the bitmap is 2 px wider on the left (glyph overhang) */
  gfx_alpha_tex_uv(l->tex, x + dx - 2.0f / sscale, y, (float)l->w, (float)l->h, color, l->u0, l->v0, l->u1, l->v1);
  return l->width;
}
float text_draw(const char *utf8, float x, float y, int px, int weight, uint32_t color, float tracking, float maxW,
                int align) {
  return draw_at(utf8, x, y, zp(px), weight, color, tracking, maxW, align);
}

/* ---- wrapping ------------------------------------------------------------------------------- */
/* Chinese and Japanese break between characters (not before closing punctuation or small kana, not after opening
   punctuation); Korean breaks at spaces like Latin */
static int is_cjk_brk(uint32_t c) {
  return (c >= 0x2E80 && c <= 0x9FFF && !(c >= 0x3130 && c <= 0x318F)) || (c >= 0xF900 && c <= 0xFAFF) ||
         (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF);
}
static int no_brk_before(uint32_t c) {
  static const unsigned short L[] = { 0x3001, 0x3002, 0xFF0C, 0xFF0E, 0x30FB, 0xFF1A, 0xFF1B, 0xFF1F, 0xFF01,
                                      0x30FC, 0x300D, 0x300F, 0xFF09, 0x3011, 0x3009, 0x300B, 0x3015, 0x3041,
                                      0x3043, 0x3045, 0x3047, 0x3049, 0x3063, 0x3083, 0x3085, 0x3087, 0x30A1,
                                      0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30C3, 0x30E3, 0x30E5, 0x30E7, 0x2026 };
  for (unsigned i = 0; i < sizeof L / sizeof *L; i++)
    if (L[i] == c)
      return 1;
  return c == ')' || c == '.' || c == ',' || c == '!' || c == '?' || c == ':' || c == ';';
}
static int no_brk_after(uint32_t c) {
  return c == 0x300C || c == 0x300E || c == 0xFF08 || c == 0x3010 || c == 0x3008 || c == 0x300A || c == 0x3014 ||
         c == '(';
}
static int brk_cjk(const uint32_t *c, int at, int p) { /* a break between c[p-1] and c[p] inside CJK text */
  return p > at && (is_cjk_brk(c[p - 1]) || is_cjk_brk(c[p])) && c[p] != ' ' && !no_brk_before(c[p]) &&
         !no_brk_after(c[p - 1]) && !(c[p] < 0x80 && c[p - 1] < 0x80);
}
static int wrap_lines(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking,
                      char lines[][1024], int *ellipsisLast,
                      int *pageEnd) { /* pageEnd: a page, not a cut: no ellipsis;
                                         gets the code point the rest starts at */
  int n;
  uint32_t *cps = to_cps(utf8, &n, 0);
  int at = 0, nl = 0;
  *ellipsisLast = 0;
  int *cand = cps ? malloc((n + 1) * sizeof *cand) : NULL;
  if (!cand) {
    free(cps);
    if (pageEnd)
      *pageEnd = 0;
    return -1; /* no memory: not an empty text, so the caller does not keep it */
  }
  while (at < n && nl < maxLines) {
    while (at < n && cps[at] == ' ')
      at++;
    if (at >= n)
      break;
    if (cps[at] == '\n') { /* a blank line: no candidate to end it at */
      at++;
      continue;
    }
    /* where this line may end: spaces, the paragraph's end, and between CJK characters */
    int stop = at;
    while (stop < n && cps[stop] != '\n')
      stop++;
    int nc = 0, cjk = 0, cpLimit = ((int)sizeof lines[0] - 5) / 4; /* a line's buffer holds four bytes a code point */
    for (int p = at + 1; p <= stop && p - at <= cpLimit; p++) {
      if (p == stop || cps[p] == ' ')
        cand[nc++] = p;
      else if (brk_cjk(cps, at, p) && !cluster_cont(cps, p)) {
        cand[nc++] = p;
        cjk = 1;
      }
    }
    int fitEnd = -1;
    char tmp[1024];
    (void)cjk;
    { /* the longest prefix that fits, found by halving (widths grow with the prefix; each try is shaped once);
        a single word wider than the line is cut by the ellipsis */
      int lo = 0, hi = nc - 1, best = -1;
      while (lo <= hi) {
        int mid = (lo + hi) / 2;
        cps_to_utf8(cps + at, cand[mid] - at, tmp, sizeof tmp);
        if (width_at(tmp, px, weight, tracking) <= maxW) {
          best = mid;
          lo = mid + 1;
        } else
          hi = mid - 1;
      }
      fitEnd = nc == 0 ? at + cpLimit : best >= 0 ? cand[best] : cand[0];
    }
    if (fitEnd - at > cpLimit)
      fitEnd = at + cpLimit;
    if (fitEnd > stop)
      fitEnd = stop;
    if (fitEnd <= at)
      fitEnd = at + 1;
    cps_to_utf8(cps + at, fitEnd - at, tmp, sizeof tmp);
    if (fitEnd > at + 1 && width_at(tmp, px, weight, tracking) > maxW) { /* a word wider than the line is cut */
      int lo = at + 1, hi = fitEnd;
      while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        cps_to_utf8(cps + at, mid - at, tmp, sizeof tmp);
        if (width_at(tmp, px, weight, tracking) <= maxW)
          lo = mid;
        else
          hi = mid;
      }
      fitEnd = lo;
    }
    while (fitEnd > at + 1 && fitEnd < n && cluster_cont(cps, fitEnd))
      fitEnd--;
    while (fitEnd < n && fitEnd - at < cpLimit && cluster_cont(cps, fitEnd))
      fitEnd++;
    int lineAt = at;
    cps_to_utf8(cps + at, fitEnd - at, lines[nl], 1024);
    nl++;
    at = fitEnd;
    if (at < n && cps[at] == '\n')
      at++;
    if (nl == maxLines && at < n && !pageEnd) {
      *ellipsisLast = 1;
      if (stop > fitEnd) /* the last line carries the rest of its paragraph: drawn within maxW it ends in an ellipsis */
        cps_to_utf8(cps + lineAt, stop - lineAt, lines[nl - 1], 1024);
      else { /* it ended its paragraph exactly: the ellipsis added to it */
        size_t ln = strlen(lines[nl - 1]);
        if (ln + 4 < 1024)
          memcpy(lines[nl - 1] + ln, "\xe2\x80\xa6", 4);
      }
    }
  }
  if (pageEnd) {
    while (at < n && (cps[at] == ' ' || cps[at] == '\n'))
      at++;
    *pageEnd = at;
  }
  free(cand);
  free(cps);
  return nl;
}
/* a paragraph is laid out once: wrapped text is drawn (and its lines counted) every frame */
#define WR_N 512
typedef struct {
  unsigned hash;
  char *key;
  int nl, ell;
  char *buf;
} WrEnt;
static WrEnt wrcache[WR_N];
static int wrap_cached(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking,
                       const char **lines, int *ell) {
  static char k[4300];
  char *q = k;
  q = key_int(q, maxLines);
  *q++ = '/';
  build_key(q, sizeof k - (size_t)(q - k), utf8, px, weight, tracking, maxW);
  unsigned h = fnv(k);
  WrEnt *w = &wrcache[h & (WR_N - 1)];
  if (!(w->key && w->hash == h && !strcmp(w->key, k))) {
    static char tmp[12][1024];
    int e = 0, nl = wrap_lines(utf8, maxW, maxLines, px, weight, tracking, tmp, &e, NULL);
    if (nl < 0) { /* no memory: nothing to show this frame, and nothing cached */
      *ell = 0;
      return 0;
    }
    size_t total = 0;
    for (int i = 0; i < nl; i++)
      total += strlen(tmp[i]) + 1;
    char *key = strdup(k), *buf = malloc(total ? total : 1);
    if (!key || !buf) {
      free(key);
      free(buf);
      *ell = e;
      for (int i = 0; i < nl; i++)
        lines[i] = tmp[i];
      return nl;
    }
    free(w->key);
    free(w->buf);
    w->key = key;
    w->hash = h;
    w->nl = nl;
    w->ell = e;
    w->buf = buf;
    char *b = w->buf;
    for (int i = 0; i < nl; i++) {
      size_t L = strlen(tmp[i]) + 1;
      memcpy(b, tmp[i], L);
      b += L;
    }
  }
  const char *b = w->buf;
  for (int i = 0; i < w->nl; i++) {
    lines[i] = b;
    b += strlen(b) + 1;
  }
  *ell = w->ell;
  return w->nl;
}
int text_wrap_count(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking) {
  px = zp(px);
  const char *lines[12];
  int ell;
  if (!utf8 || !*utf8)
    return 0;
  return wrap_cached(utf8, maxW, maxLines > 12 ? 12 : maxLines, px, weight, tracking, lines, &ell);
}
int text_wrap_page(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking, size_t *next) {
  px = zp(px);
  static char tmp[12][1024], win[TEXT_PAGE_WINDOW + 1];
  int e = 0, at = 0;
  if (next)
    *next = 0;
  if (!utf8 || !*utf8)
    return 0;
  size_t skip = 0;
  while (utf8[skip] == ' ' || utf8[skip] == '\n')
    skip++;
  utf8 += skip;
  size_t len = strnlen(utf8, TEXT_PAGE_WINDOW);
  if (len == TEXT_PAGE_WINDOW)
    while (len > 0 && ((unsigned char)utf8[len] & 0xC0) == 0x80)
      len--;
  memcpy(win, utf8, len);
  win[len] = 0;
  int nl = wrap_lines(win, maxW, maxLines > 12 ? 12 : maxLines, px, weight, tracking, tmp, &e, &at);
  if (nl < 0)
    nl = 0;
  if (next) { /* the bytes of the first `at` code points (the same decoding as the wrap's) */
    int i = 0, k = 0;
    while (i < (int)len && k < at)
      if (text_utf8_decode((const unsigned char *)win, (int)len, &i) >= 0)
        k++;
    *next = skip + (size_t)i;
  }
  return nl;
}
int text_wrapped_ready(const char *utf8, float maxW, int maxLines, int px, int weight, float tracking) {
  px = zp(px);
  const char *lines[12];
  int ell, ok = 1;
  if (!utf8 || !*utf8)
    return 1;
  int nl = wrap_cached(utf8, maxW, maxLines > 12 ? 12 : maxLines, px, weight, tracking, lines, &ell);
  for (int i = 0; i < nl; i++)
    if (!line_at(lines[i], px, weight, tracking, (i == nl - 1 && ell) ? maxW : 0))
      ok = 0; /* asks for every missing one */
  return ok;
}
int text_draw_wrapped(const char *utf8, float x, float y, float maxW, int maxLines, int px, int weight, uint32_t color,
                      float tracking, int align, float lineHeight) {
  int zpx = zp(px);
  if (lineHeight > 0 && zpx != px && lineHeight < line_h(zpx))
    lineHeight = line_h(zpx); /* (a larger Text size: the page's own spacing while the lines fit in it) */
  px = zpx;
  const char *lines[12];
  int ell;
  if (!utf8 || !*utf8)
    return 0;
  int nl = wrap_cached(utf8, maxW, maxLines > 12 ? 12 : maxLines, px, weight, tracking, lines, &ell);
  /* a paragraph shows whole: lines past the frame's budget come from the text thread a frame or two later, and a
     first line drawn alone made the rest pop in under it; nothing is drawn until every line is in */
  int miss = 0;
  for (int i = 0; i < nl; i++)
    if (!line_at(lines[i], px, weight, tracking, (i == nl - 1 && ell) ? maxW : 0))
      miss = 1;
  if (miss)
    return nl;
  float lh = lineHeight > 0 ? lineHeight : line_h(px);
  int rr = uiRtl && !gfx_mirrored(), al = align == ALIGN_START ? (rr ? ALIGN_RIGHT : ALIGN_LEFT)
                                          : align == ALIGN_END ? (rr ? ALIGN_LEFT : ALIGN_RIGHT)
                                                               : align;
  for (int i = 0; i < nl; i++) /* x is the anchor, as in text_draw: the left edge, the centre or the right edge */
    draw_at(lines[i], x, y + i * lh, px, weight, color, tracking, (i == nl - 1 && ell) ? maxW : 0, al);
  return nl;
}

/* ---- upper case ------------------------------------------------------------------------------ */
void text_upper(char *s, size_t cap) {
  text_upper_utf8(s, cap, !strcmp(i18n_lang(), "tr"));
}
