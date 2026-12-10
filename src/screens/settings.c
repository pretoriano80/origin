/* Settings: one grid 1600 wide, the categories as plain rows on the left (grouped by task, Log out on its own at
   the end), the focused category's settings on a see-through panel beside them; one accent highlight glides from
   row to row; switches flip with OK, choices drill in (the settings slide out to the left, the choices come in
   from the right); the accent blobs drift behind (app.c, shared with Search); a key-hint bar at the bottom. */
#include "core/subpos.h"
#include "core/subsize.h"
#include "screens/settings.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#ifndef SB_PRECISE_POINTER_NAV
#define SB_PRECISE_POINTER_NAV 0
#endif
#include "screens/board.h"
#include "platform/plat.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/store.h"
#include "core/json.h"
#include "core/addons.h"
#include "core/best.h"
#include "core/subs.h"
#include "ui/glass.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include "ui/orbs.h"
#include "ui/osk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "core/hit.h"
#include "core/form.h"
#include "screens/saver.h"
#include "screens/phone.h"
#include "core/tmdb.h"
#include "core/trakt.h"
#include "screens/revpanel.h"
#include "core/httpd.h"
#include "ui/qrcard.h"
#include "core/update.h"
#include "screens/logcard.h"
#include "screens/confirmcard.h"
#include "screens/welcome.h"
#include "ui/qr.h"
#include "ui/support.h"
#define SET_FOCUS RGB(0xd9, 0xd9, 0xd9)
#define SET_FOCUS_TEXT RGB(0x14, 0x14, 0x14)
#define SET_GROUP WHITE_A(128)
#define SET_CATEGORY WHITE_A(217)
#define SET_CURRENT WHITE_A(255)
#define SET_ICON WHITE_A(179)
#define SET_LABEL WHITE_A(230)
#define SET_DESC WHITE_A(153)
#define SET_VALUE WHITE_A(153)
#define SET_LOGOUT RGB(0xef, 0x8f, 0x8a)
#define SET_LOGOUT_FOCUS RGB(0x72, 0x2a, 0x25)
#define SUP_H 420.0f
#define LOOK_H 156.0f
#define LOOK_PICK_H (LOOK_H + 12.0f)
#define ORD_HINT_H 64.0f /* the advanced ranking's page: its hint line above the rows */
#define KEYS_H 446.0f
#if SB_PRECISE_POINTER_NAV
enum { SCROLL_CATEGORIES = 1, SCROLL_OPTIONS = 2, SCROLL_CHOICES = 4 };
static unsigned pointerScroll;
#endif
static int wnBtn; /* About: What's new, beside the update pill, has the focus (Up from the first row) */
static Tween supK;
static int supWant; /* the support row: which code shows (0 the coffee, 1 GitHub); OK turns it over */
#include "ui/img.h"
#include "core/usb.h"
#include "core/hproxy.h"
#include "core/recs.h"
#include "core/recs_core.h"
#include "core/anime_addon.h"
#include "core/nuvio.h"
#include "screens/profiles.h"
#include "core/sync.h"

typedef struct {
  const char *v, *lb;
} Opt;
typedef struct {
  char k[160];
  char lb[96], ds[320];
  const Opt *opts;
  int nopts;
  const char *d;
  int action, info, raw, off, sub;
  Opt dyn[40];
  char dynS[40][64];
} Setting; /* off: greyed, not selectable */
typedef struct {
  const char *g, *lb, *ic, *ds;
  const char *prev;
  Setting *opts;
  int n;
  int out;
} Cat;
static const Opt OO[] = { { "true", "On" }, { "false", "Off" } };
static const Opt DEBRID_CACHE[] = { { "off", "Off" }, { "temporary", "Temporary" }, { "persistent", "Persistent" } };
static const Opt DEBRID_CACHE_EXPIRY[] = { { "0", "Never" }, { "1", "1 day" }, { "3", "3 days" },
                                           { "7", "7 days" }, { "14", "14 days" }, { "30", "30 days" } };
/* a desktop (#44): how far the player reads ahead, and the interface's size */
static const Opt BUFA[] = { { "0", "Standard" }, { "300", "Up to 5 minutes" }, { "600", "Up to 10 minutes" } };
static const Opt POSC[] = { { "original", "Original posters" }, { "wide", "Cropped wide picture" } };
#if SB_WINDOWED
static const Opt UISC[] = { { "100", "100%" }, { "90", "90%" }, { "80", "80%" }, { "70", "70%" } };
#else
static const Opt UISC[] = { { "100", "100%" }, { "90", "90%" }, { "80", "80%" }, { "70", "70%" } };
#endif
static const Opt SVOL[] = { { "10", "10%" }, { "20", "20%" }, { "30", "30%" }, { "40", "40%" }, { "50", "50%" },
                            { "60", "60%" }, { "70", "70%" }, { "80", "80%" }, { "90", "90%" }, { "100", "100%" } };
static const Opt COMMON_LANGUAGES[] = { { "", "Off" },         { "eng", "English" },    { "ara", "Arabic" },
                                 { "fre", "French" },   { "spa", "Spanish" },    { "ger", "German" },
                                 { "ita", "Italian" },  { "por", "Portuguese" }, { "pob", "Portuguese (Brazil)" }, { "rum", "Romanian" }, { "rus", "Russian" },
                                 { "tur", "Turkish" },  { "pol", "Polish" },     { "dut", "Dutch" },
                                 { "swe", "Swedish" },  { "heb", "Hebrew" },     { "hin", "Hindi" },
                                 { "tam", "Tamil" },    { "tel", "Telugu" },     { "mal", "Malayalam" },
                                 { "kan", "Kannada" },  { "ben", "Bengali" },    { "mar", "Marathi" },
                                 { "pan", "Punjabi" },
                                 { "jpn", "Japanese" }, { "kor", "Korean" },     { "chi", "Chinese" } };
static const char allLanguages[] = "All languages";
static const char searchLanguages[] = "Search languages";
static Opt *languageChoices;
static Setting languagePicker;
static Osk languageKeyboard;
static int languageEditing, languageAll;
static char languageQuery[96], languageDraft[96], savedLanguage[16];

/* the source types the viewer may play first: REMUX, Blu-ray, WEB, HDTV (the ticked ones are stored in this order) */
static const Opt QUALO[] = { { "remux", "REMUX" }, { "bluray", "Blu-ray" }, { "web", "WEB" }, { "hdtv", "HDTV" } };
#define QUAL_ALL "remux,bluray,web,hdtv"
static unsigned qual_mask(const char *list) { /* the ticked types as bits (QUALO's order); nothing stored: all four */
  unsigned m = 0;
  for (int i = 0; i < 4; i++) {
    size_t n = strlen(QUALO[i].v);
    for (const char *p = list; (p = strstr(p, QUALO[i].v)) != NULL; p += n)
      if ((p == list || p[-1] == ',') && (p[n] == ',' || !p[n])) {
        m |= 1u << i;
        break;
      }
  }
  return m ? m : 15u;
}
static int is_track_language(const Setting *o) {
  return !strcmp(o->k, "subsLang") || !strcmp(o->k, "subsLang2") || !strcmp(o->k, "defaultAudioTrack");
}
static int choice_selected(const Setting *o, int i, const char *value) {
  if (!strcmp(o->k, "prefQuality"))
    return (int)(qual_mask(value) >> i & 1u);
  const char *code = o->opts[i].v;
  return code != searchLanguages && code != allLanguages &&
         (!strcmp(code, value) || (is_track_language(o) && subs_lang_match(code, value)));
}
static int contains_folded(const char *text, const char *query) {
  for (; *text; text++) {
    size_t i = 0;
    while (query[i] && text[i] &&
           tolower((unsigned char)query[i]) == tolower((unsigned char)text[i]))
      i++;
    if (!query[i])
      return 1;
  }
  return !*query;
}
static int prepare_language_picker(const Setting *o, int all) {
  if (!languageChoices) {
    size_t capacity = subs_lang_count() + sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES + 2;
    languageChoices = malloc(capacity * sizeof *languageChoices);
  }
  if (!languageChoices)
    return 0;

  languagePicker = *o;
  languagePicker.opts = languageChoices;
  int n = 0;
  if (!all) {
    languageChoices[n++] = (Opt){ allLanguages, allLanguages };
    for (int i = 0; i < o->nopts; i++)
      languageChoices[n++] = o->opts[i];
    const char *saved = store_get(o->k, o->d);
    const char *name = subs_lang_name(saved);
    int listed = 0;
    for (int i = 0; i < o->nopts; i++)
      listed |= choice_selected(o, i, saved);
    if (!listed && name) {
      subs_lang_canon(saved, savedLanguage, sizeof savedLanguage);
      languageChoices[n++] = (Opt){ savedLanguage, name };
    }
  } else {
    languageChoices[n++] = (Opt){ searchLanguages, searchLanguages };
    char codeQuery[16];
    subs_lang_canon(languageQuery, codeQuery, sizeof codeQuery);
    for (int i = 0; i < subs_lang_count(); i++) {
      const char *name;
      const char *code = subs_lang_option(i, &name);
      if (!*languageQuery || contains_folded(T(name), languageQuery) || contains_folded(name, languageQuery) ||
          contains_folded(code, languageQuery) || !strcmp(code, codeQuery))
        languageChoices[n++] = (Opt){ code, name };
    }
    if (n == 1)
      languageChoices[0].lb = "No results. Search again";
  }
  languageAll = all;
  languagePicker.nopts = n;
  return 1;
}
static const Opt SEEK[] = { { "5", "5s" }, { "10", "10s" }, { "15", "15s" }, { "20", "20s" }, { "30", "30s" } };
static const Opt TR_QUAL[] = { { "mp4", "Auto (MP4 first)" }, { "hls", "High (HLS preferred)" } };
static const Opt DTSM[] = {
  { "auto", "Auto" }, { "convert", "Convert" }, { "off", "Off" }
}; /* DTS sound: found out by playing, always converted, or left to the TV */
static const Opt DVPM[] = {
  { "auto", "Auto" }, { "hdr10", "Prefer HDR10" }
}; /* Dolby Vision: its streams first on a TV that has it, or the HDR10 ones */
static const Opt BESTM[] = {
  { "best", "My preferences" }, { "first", "First in the addon's list" }
}; /* Pick: the app's own ranking by the preferences, or the first stream of the first addon (the addons sort and filter) */
static const Opt RESO[] = { { "auto", "Best this TV can show" }, { "2160", "4K" }, { "1080", "1080p" }, { "720", "720p" } };
static const Opt STYPEO[] = { { "both", "Debrid and P2P" }, { "debrid", "Debrid only" }, { "p2p", "Prefer P2P" } };
static const Opt NOLANGM[] = {
  { "play", "Play the best anyway" }, { "list", "Show the list" }
}; /* when no stream has the audio language: play the best of the rest, or show the list */
static const Opt ORDC_OPTS[] = { { "custom", "Advanced ranking" } }; /* (the order row's one value: its words come from val_text) */
/* the ranking's criteria (ids as core/best.c reads them from autoBestOrder, first = what matters most) */
typedef struct {
  const char *id, *lb, *sh;
} OrdC;
static const OrdC ORDC[6] = { { "lang", "Audio language", "Language" },
                              { "res", "Resolution", "Resolution" },
                              { "quality", "Source quality", "Quality" },
                              { "size", "Bitrate / size", "Size" },
                              { "direct", "Stream type", "Direct" },
                              { "addon", "Addon order", "Addon order" } };
#define ORD_DEFAULT "res,lang,quality,size,direct,addon"
#define BEST_FIRST_DS "Plays the first stream your addons return, in the order of your addons"
#define ORD_LANGFIRST "lang,res,quality,size,direct,addon"
static const Opt ASPECT[] = { { "fit", "Original" }, { "fill", "Fill the screen" }, { "zoom", "Zoom" } };
/* the subtitles' size, smallest first; the values are core/subsize.h's ids (0..6 the first sizes, 7.. 10 % steps) */
static const Opt SIZES[] = { { "0", "72%" },   { "1", "80%" },   { "7", "90%" },   { "2", "100%" }, { "8", "110%" },
                             { "3", "120%" },  { "9", "130%" },  { "4", "140%" },  { "10", "150%" }, { "5", "160%" },
                             { "11", "170%" }, { "6", "180%" },  { "12", "190%" }, { "13", "200%" } };
/* where the subtitles sit: percent of the picture's height from where they stand now (core/subpos.h's list) */
static const Opt SUBPOS[] = { { "-4", "-4%" },  { "-2", "-2%" },  { "0", "Default" }, { "3", "+3%" },  { "6", "+6%" },
                              { "10", "+10%" }, { "15", "+15%" }, { "20", "+20%" },   { "30", "+30%" } };
static const Opt COLORS[] = { { "#ffffff", "White" },       { "#d0d0d0", "Silver" }, { "#a0a0a0", "Grey" },
                              { "#f0e2a8", "Soft yellow" }, { "#ffe600", "Yellow" }, { "#00e5ff", "Cyan" } };
static const Opt SUBOP[] = { { "100", "100%" }, { "90", "90%" }, { "80", "80%" },
                             { "70", "70%" },   { "60", "60%" }, { "50", "50%" } };
#if SB_WEBOS
static const Opt HDRSUBOP[] = { { "sdr", "Same as SDR" }, { "100", "100%" }, { "90", "90%" }, { "80", "80%" },
                               { "70", "70%" }, { "60", "60%" }, { "50", "50%" } };
#endif
static const Opt OUTL[] = { { "#000000", "Black" }, { "#ffffff", "White" } };
/* the background's darkness, in tenths (core/subedge.h; "1" and ".6" are what Solid and Transparent saved) */
static const Opt BGS[] = { { "0", "None" }, { ".1", "10%" }, { ".2", "20%" }, { ".3", "30%" },
                           { ".4", "40%" }, { ".5", "50%" }, { ".6", "60%" }, { ".7", "70%" },
                           { ".8", "80%" }, { ".9", "90%" }, { "1", "100%" } };
static const Opt ASSO[] = { { "styled", "Styled" }, { "plain", "Plain" } };
static const Opt SS_OPTS[] = {
  { "0", "Off" }, { "1", "1 min" }, { "2", "2 min" }, { "5", "5 min" }, { "10", "10 min" }
};
/* Continue Watching's next-episode retention, in days (0 = Off; 36500 = Always). */
static const Opt CWN[] = { { "0", "Off" }, { "90", "3 months" }, { "365", "1 year" }, { "36500", "Always" } };
static const Opt IMG_DECODE[] = { { "auto", "Automatic" }, { "balanced", "Balanced (2 at a time)" },
                                  { "faster", "Faster (CPU-based limit)" } };
static const Opt ACCENT_OPTS[] = { { "logo", "From the logo" },
                                   { "adaptive", "From the artwork" },
                                   { "purple", "Purple" },
                                   { "violet", "Violet" },
                                   { "fuchsia", "Fuchsia" },
                                   { "pink", "Pink" },
                                   { "rose", "Rose" },
                                   { "red", "Red" },
                                   { "orange", "Orange" },
                                   { "amber", "Amber" },
                                   { "gold", "Gold" },
                                   { "lime", "Lime" },
                                   { "green", "Green" },
                                   { "emerald", "Emerald" },
                                   { "teal", "Teal" },
                                   { "cyan", "Cyan" },
                                   { "sky", "Sky" },
                                   { "blue", "Blue" },
                                   { "indigo", "Indigo" },
                                   { "graphite", "Graphite" } };
#if SB_WEBOS
#define NCAT 14
#else
#define NCAT 13
#endif
/* Preferences' and Autoplay's rows (the rows as built; prefS and autoS are the ones shown) */
enum { PB_AUTO, PB_LANG, PB_BEST, PB_ORIG, PB_SUBS, PB_RES, PB_QUAL, PB_TYPE, PB_N };
/* prefS needs extra space for sub-rows (Secondary Audio Language, Second Subtitle Language) */
#define PREF_S_MAX (PB_N + 2)
enum { AB_ON, AB_MODE, AB_NOLANG, AB_ORDER, AB_N };
static Setting recsS[12 + RECS_MAX_LANGS];
static Setting prefBase[PB_N], prefS[PREF_S_MAX], autoBase[AB_N], autoS[AB_N];
/* the addons' switches, and the "Sync addons now" row before them. It was 40, so an account with more than 39 addons
   had the rest left out of this list (they still ran); a Setting is about 4 KB, so these rows are half a megabyte of
   static memory: the sync row and a switch for each of the ADDONS_MAX addons an account can hold */
#define MAX_ADDON_ROWS (ADDONS_MAX + 1)
/* the rows the panel lays out, animates and scrolls (its position, height, animation and measure arrays): the longest
   list is the addons', so no other category can reach the cap */
#define MAXROWS MAX_ADDON_ROWS
/* one array per line: a change to one array's size touches only its own line, so pull requests that each add a row to a
   different category do not conflict here */
static Setting playBase[16], playS[16];
static Setting subsS[12];
static Setting audS[4];
static Setting lookS[9];
static Setting perfS[4];
static Setting langS[2];
static Setting keyS[5];
static Setting addonS[MAX_ADDON_ROWS];
static Setting acctS[1];
static Setting supS[7];
static Setting profS[4];
static Opt subProviderOpts[ADDONS_MAX + 1];
static char subProviderKeys[ADDONS_MAX][SUBS_PROVIDER_KEY_SIZE], subProviderNames[ADDONS_MAX][96];
static Cat cats[NCAT];
static int ncat; /* (Keys leaves when this build carries every key) */

/* the layout, in the web's pixels: the grid is centred, 1600 wide, 150 from the top */
#define WX 160.0f /* the grid's left edge */
#define WY 150.0f
#define CATW 500.0f /* the categories */
#define COLH 810.0f /* both columns end 120 above the bottom */
#define PNX (WX + 560) /* the panel */
#define PNW 1040.0f
#define CLX (PNX + 30) /* inside its padding */
#define CLY (WY + 34)
#define CLW 980.0f
#define CLH (COLH - 34)
#define PKY (WY + 98) /* the choices under their heading */
#define PKH (COLH - 98)
#define ROWGAP 4.0f
#define HEADH 46.0f /* the heading of the panel: 38 px on a 46 px line, 18 under it */

/* the focus highlight: one pill per column that glides between rows (rows of different heights) and fades its colour */
typedef struct {
  Tween y, h, a, in;
  int on;
  uint32_t from, to;
  Timer1 ct, pr;
} Hl;
/* what a row of settings animates by itself: a switch's knob and track, a value sliding in, its words fading in */
typedef struct {
  Tween swK, swC, dy;
  double vAt;
  int vDir;
  double txAt;
  unsigned hash, kh;
} RowA; /* kh: whose row it is (its key): the state follows the row when rows come and go; dy: its glide to a new place
         */
static struct {
  int zone; /* 0 cats, 1 opts, 2 pick */
  int cat, idx, pick, shown;
  char acct[200];
  Nudge nudge;
  Hl hc, ho, hp;
  Tween catsY, optsY, pickY, pkA, pkX, loA;
  double enterAt, optsAt, pickAt, keysAt;
  int optsDir, keysZone;
  /* the layout (measured when something changes, never per frame) */
  int dirty;
  float catY[NCAT], grpY[NCAT], catsH;
  int catK[NCAT], grpK[NCAT], gap[NCAT];
  float optY[MAXROWS], optH[MAXROWS], optTot, prevH;
  int optN, optN0;
  RowA ra[MAXROWS];
  int raShown;
} S;
static void set_s(Setting *s, const char *k, const char *lb, const char *ds, const Opt *o, int n, const char *d) {
  memset(s, 0, sizeof *s);
  snprintf(s->k, sizeof s->k, "%s", k);
  snprintf(s->lb, sizeof s->lb, "%s", lb);
  snprintf(s->ds, sizeof s->ds, "%s", ds ? ds : "");
  s->opts = o;
  s->nopts = n;
  s->d = d;
}
static void set_act(Setting *s, const char *k, const char *lb, const char *ds) {
  set_s(s, k, lb, ds, NULL, 0, "");
  s->action = 1;
}
static void subs_provider_opts(void) {
  const cJSON *ad;
  int n = 0;
  subProviderOpts[0] = (Opt){ "", "Automatic" };
  cJSON_ArrayForEach(ad, sb_addons_account()) {
    if (n >= ADDONS_MAX)
      break;
    if (!addon_serves_subs(ad, "movie", NULL) && !addon_serves_subs(ad, "series", NULL))
      continue;
    sb_addon_key(ad, subProviderKeys[n], sizeof subProviderKeys[n]);
    int same = 0;
    while (same < n && strcmp(subProviderKeys[same], subProviderKeys[n]))
      same++;
    if (same < n || !subProviderKeys[n][0])
      continue;
    snprintf(subProviderNames[n], sizeof subProviderNames[n], "%s", addon_name(ad));
    subProviderOpts[n + 1] = (Opt){ subProviderKeys[n], subProviderNames[n] };
    n++;
  }
  subsS[0].nopts = n + 1;
}
/* a switch per addon: on or off on this TV only */
static int addon_opts(void) {
  int n = 0;
  cJSON *l = sb_addons_account();
  const cJSON *a;
  set_act(&addonS[n++], "__sync", "Sync addons now",
          "Fetch your addon list from your account"); /* (either service's) */
  if (l)
    cJSON_ArrayForEach(a, l) {
      const cJSON *m = js_obj(a, "manifest");
      const char *nm = js_str(m, "name", "");
      if (!*nm || n >= 40)
        continue;
      char key[160], ak[150];
      sb_addon_key(a, ak, sizeof ak);
      snprintf(key, sizeof key, "adOn_%s", ak);
      Setting *s = &addonS[n++];
      set_s(s, key, nm, "", OO, 2, "true");
      s->raw = 1;
      char ds[200] = "";
      const char *ver = js_str(m, "version", "");
      if (*ver)
        snprintf(ds, sizeof ds, "v%s", ver);
      const cJSON *ts = js_arr(m, "types");
      const cJSON *t;
      int first = 1;
      cJSON_ArrayForEach(t, ts) {
        if (!cJSON_IsString(t))
          continue;
        const char *x = t->valuestring;
        char cap[32];
        snprintf(cap, sizeof cap, "%s", x);
        if (cap[0] >= 'a' && cap[0] <= 'z')
          cap[0] -= 32;
        const char *lb = !strcmp(x, "movie") ? T("Movies") : !strcmp(x, "series") ? T("Series") : T(cap);
        size_t L = strlen(ds);
        snprintf(ds + L, sizeof ds - L, "%s%s", first ? (L ? "   " : "") : " · ", lb);
        first = 0;
      }
      if (js_bool(js_obj(m, "behaviorHints"), "adult", 0)) {
        size_t L = strlen(ds);
        snprintf(ds + L, sizeof ds - L, "%s%s", L ? "   " : "", T("Adult content"));
      } /* the manifest's own warning */
      snprintf(s->ds, sizeof s->ds, "%s",
               sb_addon_on(a) ? ds : T(SB_PRECISE_POINTER_NAV ? "Off on this PC only" : "Off on this TV only"));
    }
  return n;
}
/* the user's own keys, added from the phone: TMDB (titles and descriptions in the app's language, its reviews) and
   Trakt (ratings, their spread, people's comments); Language points here */
static int tmdbOn, traktOn;
static int lang_opts(void) {
  tmdbOn = tmdb_has_key();
  if (tmdb_builtin())
    return 1; /* the app's own key: nothing to add, the row and its preview go */
  set_act(&langS[1], "__keys", "Titles and descriptions",
          tmdbOn ? "In the app\xe2\x80\x99s language, from TMDB (under Keys)"
                 : "Only in English. Add a TMDB key under Keys");
  return 2;
}
/* For You: recommendations on Home (core/recs.c); every row is a store key recs.c and Home watch, so a change applies
 * at once */
static const Opt PREV[] = {
  { "imdb", "Short clips" }, { "trailer", "Trailer" }, { "off", "Off" }, { "title", "The title itself" }
}; /* (The title itself last: flicking through the values does not stop on its warning) */
static const Opt HLAY[] = { { "cinematic", "Cinematic" }, { "classic", "Classic" } };
static const Opt CDLY[] = {
  { "120", "At once" }, { "250", "0.25 s" }, { "400", "0.4 s" },
  { "600", "0.6 s" },   { "1000", "1 s" },   { "1500", "1.5 s" }
}; /* the cinematic card's rest before it opens */
/* Main / Second language: every language the picks engine can name; the second list leaves out the main one */
static void lang_choices(Setting *s, const char *first, const char *skip) {
  int k = 0;
  snprintf(s->dynS[k], 64, "%s", "");
  s->dyn[k].v = s->dynS[k];
  s->dyn[k].lb = T(first);
  k++;
  for (int i = 0; i < recs_lang_count() && k < 40; i++) {
    const char *c = recs_lang_code(i);
    if (skip && skip[0] && !strcmp(c, skip))
      continue;
    snprintf(s->dynS[k], 64, "%s", c);
    s->dyn[k].v = s->dynS[k];
    s->dyn[k].lb = recs_lang_name(c);
    k++;
  }
  s->opts = s->dyn;
  s->nopts = k;
}
static int recs_opts(void) {
  int n = 0;
  char st[200];
  recs_status(st, sizeof st);
  set_s(&recsS[n++], "recsOn", T("Recommendations"), st, OO, 2, "true");
  recsS[0].raw = 1;
  if (!tmdb_builtin()) { /* the key the picks need: pasted on a computer, from the phone on a TV, or from the Nuvio
                            account by itself */
    int ck = tmdb_key_check_state() == TK_CHECKING, has = tmdb_has_key(), nv = tmdb_key_from_nuvio();
#if SB_WINDOWED
    const char *d =
        ck ? T("Checking the key with TMDB\xe2\x80\xa6")
        : nv
            ? T("Using the key from your Nuvio account. OK to use your own instead (Settings \xe2\x80\xba Keys can remove it)")
        : has ? T("Using your own key. OK to change it")
              : T("Needed for picks. OK to add your key");
#else
    const char *d = ck    ? T("Checking the key with TMDB\xe2\x80\xa6")
                    : nv  ? T("In use, from your Nuvio account. Nothing to do. OK to use a different key from your phone")
                    : has ? T("In use. OK to use a different key from your phone")
                          : T("Needed for picks. OK to add it from your phone");
#endif
    set_act(&recsS[n++], "__tmdbKey", T("TMDB key"), d);
  }
  set_s(&recsS[n++], "homeLayout", T("Home layout"), T("Cinematic: a billboard and cards that open, as on Netflix"), HLAY, 2,
        "cinematic");
  if (strcmp(store_get("homeLayout", "cinematic"), "classic"))
    set_s(&recsS[n++], "cardDelay", T("Card opens after"), T("How long a card waits once you stop on it"), CDLY,
          (int)(sizeof CDLY / sizeof CDLY[0]), "250");
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsRegion", T("Region"), T("Top 10 rows and where titles stream"), NULL, 0, "");
    int k = 0;
    snprintf(s->dynS[k], 64, "%s", "");
    s->dyn[k].v = s->dynS[k];
    s->dyn[k].lb = T("Automatic");
    k++;
    for (int i = 0; i < recs_region_count() && k < 40; i++) {
      snprintf(s->dynS[k], 64, "%s", recs_region_code(i));
      s->dyn[k].v = s->dynS[k];
      s->dyn[k].lb = recs_region_name(recs_region_code(i));
      k++;
    }
    s->opts = s->dyn;
    s->nopts = k;
  }
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsLang1", T("Main language"),
          T("Most of your picks lean toward it. Automatic: your region's languages and what you watch most"), NULL, 0, "");
    lang_choices(s, T("Automatic"), NULL);
  }
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsLang2", T("Second language"), T("Shown too, a little less often than the main one"), NULL, 0, "");
    lang_choices(s, T("None"), store_get("recsLang1", ""));
  }
  /* more languages (a main one chosen and a second one too): one row each, in order, then one empty row to add the
     next. Each gets a few rows of its own (new films and series, the best rated, a genre), mixed into Home, Shows and
     Movies by its place here */
  if (store_get("recsLang1", "")[0] && store_get("recsLang2", "")[0]) {
    static char keys[RECS_MAX_LANGS][16];
    for (int i = 2; i < RECS_MAX_LANGS; i++) {
      recs_lang_key(i, keys[i], sizeof keys[i]);
      int has = store_get(keys[i], "")[0] != 0;
      Setting *s = &recsS[n++];
      set_s(s, keys[i], has ? T("More languages") : T("Add a language"),
            has ? T("A few rows of its own, mixed in below the first two. None removes it")
                : T("Hindi, Tamil, Telugu, Malayalam...: each gets a few rows of its own"),
            NULL, 0, "");
      lang_choices(s, T("None"), NULL);
      if (!has)
        break;
    }
  }
  set_s(
      &recsS[n++], "bgPreview", T("Preview on focus"),
      T("Short clips and trailers come from IMDb and work with any addons. The title itself needs a self-hosted AIOStreams or another provider with no rate limit"),
      PREV, 4, strcmp(store_get("bgTrailer", "true"), "false") ? "imdb" : "off");
  set_s(&recsS[n++], "recsHideCinema", T("Hide films still in cinemas"), T("Leaves out films out less than 30 days ago"), OO,
        2, "false");
  set_s(&recsS[n++], "recsPaused", T("Pause history"), T("What you watch from now on is not used for picks"), OO, 2, "false");
  set_act(&recsS[n++], "__recsNow", T("Refresh picks now"), T("Ask TMDB again with your latest watching"));
  return n;
}
static void recs_rows_again(void);
static int keys_opts(void) {
  int n = 0;
  tmdbOn = tmdb_has_key();
  traktOn = trakt_has_key();
  set_act(&keyS[n++], "__coll", "Collections", "Rows of tiles on Home. OK to import or remove them from your phone");
  if (!tmdb_builtin()) { /* where the key comes from, said plainly, with each choice its own row: keep the Nuvio
       account's key, remove it and add your own, or go back to the account's */
    int nv = tmdbOn && tmdb_key_from_nuvio(), nvHas = acct_is_nuvio() && nv_has_tmdb_key();
#if SB_WINDOWED
#define ADD_HOW "paste"
#else
#define ADD_HOW "add from your phone"
#endif
    set_act(&keyS[n++], "__tmdb", "TMDB key",
            nv ? "Using the key from your Nuvio account, for For You picks and titles in your language. OK to " ADD_HOW
                 " your own key instead"
            : tmdbOn ? "Using your own key, for For You picks and titles in your language. OK to change it"
                     : "None. For You picks and titles in your language need one. OK to " ADD_HOW " your key");
#undef ADD_HOW
    if (nv)
      set_act(
          &keyS[n++], "__tmdbOff", "Stop using the Nuvio key",
          "For You stops and titles go back to English until you add your own key. It does not come back by itself");
    else if (tmdbOn)
      set_act(&keyS[n++], "__tmdbOff", "Remove your TMDB key",
              "For You stops and titles go back to English until you add one again");
    if (nvHas && !nv)
      set_act(&keyS[n++], "__tmdbNuvio", "Use the key from your Nuvio account",
              tmdbOn ? "Your Nuvio account has a TMDB key too. OK to use it instead of yours"
                     : "Your Nuvio account has a TMDB key. OK to use it");
  }
  if (!trakt_builtin())
    set_act(&keyS[n++], "__trakt", "Ratings and reviews",
            traktOn ? "The rating, its spread and people\xe2\x80\x99s comments, from Trakt. OK to change the id"
                    : "OK to add a Trakt client id from your phone");
  if (traktOn && !trakt_builtin())
    set_act(&keyS[n++], "__traktOff", "Remove the Trakt id", "Ratings and comments from the other sources alone");
  return n;
}
static void recs_rows_again(void) {
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == recsS) {
      cats[i].n = recs_opts();
      if (S.cat == i && S.idx >= cats[i].n)
        S.idx = cats[i].n - 1;
    }
  S.dirty = 1;
}
static int cat_of(const Setting *o) { /* where a page of settings is among the categories (they come and go) */
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == o)
      return i;
  return -1;
}
static void relang(void) {
  int lc = cat_of(langS);
  if (lc >= 0) {
    cats[lc].n = lang_opts();
    if (S.cat == lc && S.idx >= cats[lc].n)
      S.idx = cats[lc].n - 1;
  }
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == keyS) {
      cats[i].n = keys_opts();
      if (S.cat == i && S.idx >= cats[i].n)
        S.idx = cats[i].n - 1;
    }
  S.dirty = 1;
}
static unsigned collGen0;
static int coll_done(void *ud) {
  (void)ud;
  return board_col_gen() != collGen0;
}
static void coll_card(void) {
  char url[600];
  httpd_url("/collections", url, sizeof url);
  collGen0 = board_col_gen();
  QrCardOpts o;
  memset(&o, 0, sizeof o);
  o.title = T("Collections");
  o.sub = T("Scan with your phone, then pick or paste your export");
  o.url = url;
  o.check = coll_done;
  o.doneTitle = T("Collections updated");
  o.doneSub = T("They are on Discover now");
  o.doneHold = 1.6f;
  qrcard_show(&o);
}
static void on_tmdb_card(int on, void *ud) {
  (void)ud;
  recs_rows_again();
  if (on)
    recs_refresh(); /* (a key replacing another: the picks again with it) */
  if (on == tmdbOn) {
    relang();
    return;
  }
  relang();
  if (on)
    toast(T("Titles and descriptions in your language"), 2000, NULL);
}
static void on_trakt_card(int on, void *ud) {
  (void)ud;
  if (on == traktOn)
    return;
  relang();
  if (on)
    toast(T("Ratings and comments now come from Trakt too"), 2000, NULL);
}
/* About: the update rows (as the update stands now) and Share logs */
static unsigned aboutSeen;
static int about_opts(void) {
  int n = 0;
  const char *av = update_avail();
  int st = update_state();
  aboutSeen = update_serial();
  if (av) {
    Setting *s = &supS[n++];
#if SB_UPDATE_IN_BROWSER
    set_act(s, "__upd", T1("Download version {v}", "v", av),
            update_msg()[0] ? update_msg() : T("Opens the new version in your browser"));
#elif SB_MANUAL_UPDATE
    set_act(s, "__upd", T1("Version {v} is available", "v", av), T("Install the update with Apps2Samsung"));
#else
    set_act(s, "__upd",
            st == UPD_INSTALLING ? T1("Installing version {v}…", "v", av) : T1("Install version {v}", "v", av),
            update_msg()[0] ? update_msg() : T("Downloads, checks and installs it; the app opens again by itself"));
#endif
    s->raw = 1;
  }
  {
    Setting *s = &supS[n++];
    set_act(s, "__check", T("Check for updates"),
            st == UPD_CHECKING ? T("Checking for updates…")
            : st == UPD_ERROR  ? T("Could not check for updates")
            : av               ? T1("Version {v} is available", "v", av)
            : st == UPD_NONE   ? T("You have the latest version")
                               : "");
    s->raw = 1;
  }
  set_act(&supS[n++], "__logs", "Share logs", "Share the code and describe the issue");
  if (welcome_support_url()[0])
    set_act(&supS[n++], "__support", "Support the project",
            "A coffee keeps it going. A star helps others find it"); /* its codes in view (sized as if last) */
  set_s(&supS[n++], "nerdStats", "Stats for nerds", "Memory, storage and frame times in a corner of the screen", OO, 2,
        "false"); /* under it: the list scrolls to it */
  {
    Setting *s = &supS[n++];
    char u[300]; /* on: the address to open, right in the description (the row is rebuilt when it changes) */
    set_s(s, "netLogs", "Logs over the network",
          "For debugging: this TV's log can be read from your home network while this is on", OO, 2, "false");
    if (!strcmp(store_get("netLogs", "false"), "true") && httpd_url("/logs", u, sizeof u)) {
      s->raw = 1;
      snprintf(s->lb, sizeof s->lb, "%s", T("Logs over the network"));
      snprintf(s->ds, sizeof s->ds, "%s  %s",
               T("For debugging: this TV's log can be read from your home network while this is on"), u);
    }
  }
  return n;
}
/* Logs over the network: the server follows the switch, and About's rows are rebuilt (the address shows or goes) */
static void net_logs_set(const char *v) {
  httpd_net_logs(!strcmp(v, "true"));
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == supS) {
      cats[i].n = about_opts();
      if (S.cat == i && S.idx >= cats[i].n)
        S.idx = cats[i].n - 1;
    }
  S.dirty = 1;
}
/* Cache P2P streams on USB: a switch for the drive there (kept per drive), greyed with "No drive" when there is none */
static unsigned usbSeen;
/* Playback's rows as shown: the best stream first; the trailers' volume right under the trailers' switch while they are
   on, else not at all; Dolby Vision for Blu-ray copies only on a TV with Dolby Vision */
static int iUsb = 5;
/* Ranking order: the page of the six criteria (it takes the choices' place, zone 2): OK lifts a row, Up/Down move it,
   OK or Back drops it (saved), Back with none lifted closes it; a tap lifts or drops, the arrows move it */
static int ordMode, ordLift = -1, ordIdx[6], ordOpen[6];
static Opt ordOpts[8];
static Setting orderPicker;
static void close_pick(void);
static void play_layout(void);
static int rank_custom(void) {
  return !strcmp(store_get("autoBestRank", "picture"), "custom");
}
/* an order list into dst (core/best.c's own parser, so the ranker and this page read it alike; ORDC is in BEST_C_* order) */
static void ord_parse(const char *list, int *dst) {
  BestOrder bo;
  best_order_parse(list, &bo);
  for (int i = 0; i < 6; i++)
    dst[i] = i < bo.n ? bo.c[i] : i;
}
static void ord_save(void) {
  char b[96];
  size_t n = 0;
  b[0] = 0;
  for (int i = 0; i < 6; i++)
    n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", i ? "," : "", ORDC[ordIdx[i]].id);
  store_set("autoBestOrder", b);
  S.dirty = 1;
}
static void ord_fill(void) {
  for (int i = 0; i < 6; i++)
    ordOpts[i] = (Opt){ ORDC[ordIdx[i]].id, ORDC[ordIdx[i]].lb };
  ordOpts[6] = (Opt){ "__reset", "Reset to default order" };
  int n = 7;
  if (rank_custom())
    ordOpts[n++] = (Opt){ "__off", "Turn off advanced ranking" };
  set_s(&orderPicker, "__ordPick", "Advanced ranking", "", ordOpts, n, ordLift >= 0 ? ordOpts[ordLift].v : "");
}
/* the page opens on the saved order while Custom is on; else on the order the plain ranking amounts to (nothing is
   stored, nor is Custom turned on, until a row is moved) */
static void ord_open(void) {
  const char *rk = store_get("autoBestRank", "picture");
  ord_parse(!strcmp(rk, "custom") ? store_get("autoBestOrder", ORD_DEFAULT)
            : !strcmp(rk, "lang")  ? ORD_LANGFIRST
                                   : ORD_DEFAULT,
            ordIdx);
  memcpy(ordOpen, ordIdx, sizeof ordOpen);
  ordLift = -1;
  ord_fill();
}
/* a change of the order: saved, and Custom is on from the first one */
static void ord_commit(void) {
  if (!rank_custom()) {
    if (!memcmp(ordIdx, ordOpen, sizeof ordIdx))
      return;
    store_set("autoBestRank", "custom");
  }
  ord_save();
  play_layout();
}
static void ord_move(int dir) { /* the lifted row moves, wherever the pointer has put the focus */
  int t = ordLift + dir;
  if (ordLift < 0 || t < 0 || t > 5)
    return;
  int x = ordIdx[t];
  ordIdx[t] = ordIdx[ordLift];
  ordIdx[ordLift] = x;
  S.pick = ordLift = t;
  ord_fill();
  sound_play(SND_TOGGLE);
}
static void ord_arrow(int dir, int b) {
  (void)b;
  ord_move(dir);
}
static void ord_drop(void) {
  if (ordLift < 0)
    return;
  ordLift = -1;
  ord_commit();
  ord_fill();
}
static void ord_off(void) { /* the plain ranking again: the language first if the order had it first */
  ordLift = -1;
  store_set("autoBestRank", ordIdx[0] == BEST_C_LANG ? "lang" : "picture");
  S.dirty = 1;
  play_layout();
  sound_play(SND_TOGGLE);
  close_pick();
}
static int ord_key(int k) {
  if (k == K_UP) {
    if (ordLift >= 0 && S.pick > 0)
      ord_move(-1);
    else if (ordLift < 0 && S.pick > 0)
      S.pick--;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_DOWN) {
    if (ordLift >= 0 && S.pick < 5)
      ord_move(1);
    else if (ordLift < 0 && S.pick < orderPicker.nopts - 1)
      S.pick++;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_RIGHT)
    nudge_start(&S.nudge, k);
  else if (k == K_OK) {
    if (ordLift >= 0)
      ord_drop();
    else if (S.pick == 6) {
      ord_parse(ORD_DEFAULT, ordIdx);
      ord_commit();
      ord_fill();
      S.dirty = 1;
      sound_play(SND_TOGGLE);
    } else if (S.pick == 7)
      ord_off();
    else {
      ordLift = S.pick;
      ord_fill();
    }
  } else if (k == K_LEFT || k == K_BACK) {
    if (ordLift >= 0)
      ord_drop();
    else
      close_pick();
  }
  return 1;
}
/* the page's hint line (not a row: it is not selectable) */
static const char *ord_hint(void) {
  return T(SB_PRECISE_POINTER_NAV || form_touch() ? "Tap a row to pick it up, then use the arrows"
                                                  : "OK picks up a row \xc2\xb7 Up and Down move it \xc2\xb7 OK drops it");
}
/* a row's words with its place: "1   Resolution" */
static const char *ord_label(int j, char *b, size_t cap) {
  if (j < 6)
    snprintf(b, cap, "%d   %s", j + 1, T(ordOpts[j].lb));
  else
    snprintf(b, cap, "%s", T(ordOpts[j].lb));
  return b;
}
static const char *val_text(const Setting *o, char *buf, size_t cap);
/* ---- the ranking of the best stream: its rows say the audio language they work with (Settings > Preferences) ---- */
static int rank_lang_wanted(void) { /* a language is wanted: the auto audio track is on, with a language */
  return !strcmp(store_get("enableDefaultAudioTrack", "true"), "true") && *store_get("defaultAudioTrack", "eng");
}
static int rank_orig(void) {
  return !strcmp(store_get("forceOrigAudio", "false"), "true");
}
static int rank_by_lang(void) { /* the plain ranking is picture first: the language rows follow the other two */
  return strcmp(store_get("autoBestRank", "picture"), "picture") != 0;
}
static void rank_name(char *b, size_t cap) { /* the language the rows speak of, translated */
  char t[96];
  if (rank_orig())
    snprintf(b, cap, "%s", T("the original language"));
  else
    snprintf(b, cap, "%s", val_text(&prefBase[PB_LANG], t, sizeof t));
}
static void rank_set(Setting *s, const char *lb, const char *ds) {
  snprintf(s->lb, sizeof s->lb, "%s", lb);
  snprintf(s->ds, sizeof s->ds, "%s", ds);
  s->raw = 1; /* (said in the language already) */
}
/* the picture, source and stream-type preferences as words ("up to 1080p, Blu-ray or better, debrid only"); 0 when
   they are all at their defaults */
static int rank_clauses(char *out, size_t cap) {
  char one[160];
  size_t n = 0;
  out[0] = 0;
#define RANK_ADD() n += (size_t)snprintf(out + n, cap - n, "%s%s", n ? ", " : "", one)
  const char *r = store_get("prefRes", "auto");
  for (int i = 1; i < 4; i++)
    if (!strcmp(r, RESO[i].v)) {
      snprintf(one, sizeof one, "%s", T1("up to {res}", "res", T(RESO[i].lb)));
      RANK_ADD();
    }
  unsigned m = qual_mask(store_get("prefQuality", QUAL_ALL));
  if (m != 15u) {
    int c = 0;
    char l[120];
    size_t k = 0;
    l[0] = 0;
    for (int i = 0; i < 4; i++)
      if (m >> i & 1u) {
        c++;
        k += (size_t)snprintf(l + k, sizeof l - k, "%s%s", k ? ", " : "", T(QUALO[i].lb));
      }
    if ((m & (m + 1u)) == 0 && c >= 2) /* the top ones: "Blu-ray or better" */
      snprintf(one, sizeof one, "%s", T1("{q} or better", "q", T(QUALO[c - 1].lb)));
    else
      snprintf(one, sizeof one, "%s", T1("{q} first", "q", l));
    RANK_ADD();
  }
  const char *t = store_get("prefStreamType", "both");
  if (!strcmp(t, "debrid")) {
    snprintf(one, sizeof one, "%s", T("debrid only"));
    RANK_ADD();
  } else if (!strcmp(t, "p2p")) {
    snprintf(one, sizeof one, "%s", T("P2P first"));
    RANK_ADD();
  }
#undef RANK_ADD
  return n > 0;
}
static char rankSig[640];
/* the rows' words and the live summary, made again when a setting they come from (or the language) changed;
   returns 1 then */
static int rank_refresh(void) {
  char sig[640];
  snprintf(sig, sizeof sig, "%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%u", store_get("autoBestRank", "picture"),
           store_get("autoBestOrder", ""), store_get("autoBestNoLang", "play"),
           store_get("enableDefaultAudioTrack", "true"), store_get("defaultAudioTrack", "eng"),
           store_get("forceOrigAudio", "false"), store_get("autoBestMode", "best"), store_get("prefRes", "auto"),
           store_get("prefQuality", QUAL_ALL), store_get("prefStreamType", "both"), i18n_gen());
  if (!strcmp(sig, rankSig))
    return 0;
  snprintf(rankSig, sizeof rankSig, "%s", sig);
  char nm[96], a[200], b[200], c[200], sum[320], rest[240];
  rank_name(nm, sizeof nm);
  int orig = rank_orig();
  snprintf(a, sizeof a, "%s", orig ? T("Prefer the original language") : T1("Prefer {lang} audio", "lang", nm));
  snprintf(b, sizeof b, "%s",
           orig ? T1("Then {lang}, over a higher resolution", "lang", val_text(&prefBase[PB_LANG], c, sizeof c))
                : T("Over a higher resolution"));
  rank_set(&prefBase[PB_BEST], a, b);
  snprintf(a, sizeof a, "%s", orig ? T("No stream in the original language") : T1("No stream in {lang}", "lang", nm));
  rank_set(&autoBase[AB_NOLANG], a, "");
  /* the live summary under Pick */
  const char *rk = store_get("autoBestRank", "picture");
  int list = !strcmp(store_get("autoBestNoLang", "play"), "list"), lw = rank_lang_wanted();
  int more = rank_clauses(rest, sizeof rest);
  snprintf(c, sizeof c, "%s",
           list ? T1("Without {lang}, the list opens.", "lang", nm)
                : T1("Without {lang}, it plays the best one anyway.", "lang", nm));
  if (!strcmp(store_get("autoBestMode", "best"), "first"))
    snprintf(sum, sizeof sum, "%s", T(BEST_FIRST_DS));
  else if (!strcmp(rk, "custom")) {
    int o[6];
    ord_parse(store_get("autoBestOrder", ORD_DEFAULT), o);
    snprintf(a, sizeof a, "%s, %s, %s\xe2\x80\xa6", T(ORDC[o[0]].sh), T(ORDC[o[1]].sh), T(ORDC[o[2]].sh));
    snprintf(b, sizeof b, "%s", T1("Plays by your order: {order}.", "order", a));
    snprintf(sum, sizeof sum, "%s%s%s%s%s", b, more ? " " : "", more ? T1("Also: {rest}.", "rest", rest) : "",
             lw ? " " : "", lw ? c : "");
  } else if (!strcmp(rk, "lang") && lw) {
    if (more)
      snprintf(b, sizeof b, "%s", T2("Plays {lang} first, then {rest}.", "lang", nm, "rest", rest));
    else
      snprintf(b, sizeof b, "%s",
               T1("Plays {lang} first, then the highest resolution that streams smoothly.", "lang", nm));
    snprintf(sum, sizeof sum, "%s %s", b, c);
  } else if (more)
    snprintf(sum, sizeof sum, "%s", T1("Plays {rest}.", "rest", rest));
  else
    snprintf(sum, sizeof sum, "%s", T("Plays the highest resolution that streams smoothly"));
  rank_set(&autoBase[AB_MODE], T("Pick"), sum);
  return 1;
}
/* the rows of Playback, Preferences and Autoplay as shown (they come and go with the settings they depend on) */
static void play_layout(void) {
int on = strcmp(store_get("bgTrailer", "true"), "false") != 0, n = 0;
  char held[sizeof playS[0].k] = ""; /* (the row the focus is on, kept when a row above it goes or comes back) */
  if (ncat > 0 && S.cat >= 0 && S.cat < ncat && cats[S.cat].opts == playS && S.idx >= 0 && S.idx < cats[S.cat].n)
    snprintf(held, sizeof held, "%s", playS[S.idx].k);
  rank_refresh();
  for (int i = 0; i < 4; i++) {
    playS[n++] = playBase[i];
    if (i == 1)
      playS[n++] = playBase[8]; /* skip intro by itself: beside the next episode's */
#if SB_WINDOWED
    if (i == 2)
      playS[n++] = playBase[9]; /* buffer ahead: a desktop's player (the TVs' players keep their own) */
#endif
  }
  playS[n++] = playBase[4]; /* trailerQuality: always visible (manual trailers are independent of bgTrailer) */
  if (on)
    playS[n++] = playBase[6]; /* bgTrailerVol: only when Background trailers is on */
const TvCaps *tc = best_caps();
  if (tc && tc->dv) {
    if (!best_dv_prefer())
      playS[n++] = playBase[7]; /* (Prefer HDR10 leaves Blu-ray copies as they are: the switch would do nothing) */
    playS[n++] = playBase[11];
    playS[n++] = playBase[15];
  }
#if SB_HAS_USB
  iUsb = n;
  playS[n++] = playBase[5];
  playS[n++] = playBase[12];
  playS[n++] = playBase[13];
  playS[n++] = playBase[14];
#endif
  int lw = rank_lang_wanted(), np = 0, na = 0;
  prefS[np++] = prefBase[PB_AUTO];
  prefS[np++] = prefBase[PB_LANG];
  /* Second audio language - shown as sub-row under Preferred Audio Language */
  static Setting prefSecAudioLang;
  set_s(&prefSecAudioLang, "defaultAudioTrack2", "Secondary Audio Language",
        "Used when no matching audio is available in Preferred Audio Language or the original language",
        COMMON_LANGUAGES + 1, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES - 1, "");
  prefSecAudioLang.sub = 1;
  prefS[np++] = prefSecAudioLang;
  if (lw && !rank_custom())
    prefS[np++] = prefBase[PB_BEST]; /* (Custom has its own order: the Advanced ranking row says so) */
  for (int i = PB_ORIG; i < PB_N; i++) {
    prefS[np++] = prefBase[i];
    if (i == PB_SUBS) {
      /* Second subtitle language - shown as sub-row under Subtitles */
      static Setting prefSecSubsLang;
      set_s(&prefSecSubsLang, "subsLang2", "Second subtitle language",
            "Used only when no matching subtitles are available in Default subtitles",
            COMMON_LANGUAGES, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "");
      prefSecSubsLang.sub = 1;
      prefS[np++] = prefSecSubsLang;
    }
  }
  autoS[na++] = autoBase[AB_ON]; /* the best stream first */
  if (best_on()) {
    autoS[na++] = autoBase[AB_MODE]; /* how it is picked, right under it while it is on */
    if (strcmp(store_get("autoBestMode", "best"), "first")) { /* its ranking, only for the app's own pick */
      if (lw && rank_by_lang())
        autoS[na++] = autoBase[AB_NOLANG];
      autoS[na++] = autoBase[AB_ORDER];
    }
  }
  for (int i = 0; i < ncat; i++) {
    int *cnt = cats[i].opts == playS ? &n : cats[i].opts == prefS ? &np : cats[i].opts == autoS ? &na : NULL;
    if (cnt) {
      cats[i].n = *cnt;
      if (S.cat == i && cats[i].opts == playS && *held)
        for (int j = 0; j < *cnt; j++)
          if (!strcmp(playS[j].k, held)) {
            S.idx = j;
            break;
          }
      if (S.cat == i && S.idx >= *cnt)
        S.idx = *cnt - 1;
    }
  }
}
static void usb_row(void) {
  Setting *s = &playBase[5], *dc = &playBase[12];
  UsbDrive d;
  usbSeen = usb_serial();
  if (usb_drive(&d)) {
    char k[128], dk[128], gb[16];
    snprintf(k, sizeof k, "usbCache_%s", d.id);
    snprintf(dk, sizeof dk, "debridCache_%s", d.id);
    set_s(s, k, T("Cache P2P on USB"), "", OO, 2, "false");
    s->raw = 1;
    snprintf(gb, sizeof gb, "%.*f", d.freeMb >= 10240 ? 0 : 1, d.freeMb / 1024.0);
    snprintf(s->ds, sizeof s->ds, "%s · %s. %s", d.name[0] ? d.name : T("USB drive"), T1("{n} GB free", "n", gb),
             T("Faster seeks and less memory used"));
    set_s(dc, dk, T("Debrid/TorBox cache"),
          T("Temporary is removed after playback. Persistent keeps ranges for later plays. Off clears saved ranges"),
          DEBRID_CACHE, 3, "off");
    dc->raw = 1;
    snprintf(dk, sizeof dk, "debridCacheExpiry_%s", d.id);
    set_s(&playBase[13], dk, T("Expire cached content after"),
          T("Remove a title's cached ranges after they have not been used for this long"),
          DEBRID_CACHE_EXPIRY, sizeof DEBRID_CACHE_EXPIRY / sizeof *DEBRID_CACHE_EXPIRY, "7");
    playBase[13].raw = 1;
    snprintf(dk, sizeof dk, "__debridClear_%s", d.id);
    set_act(&playBase[14], dk, T("Clear Debrid/TorBox cache"),
            T("Remove all persistent Debrid/TorBox ranges stored on this USB drive"));
    playBase[14].raw = 1;
  } else {
    set_s(s, "__usbNone", T("Cache P2P on USB"),
          usb_unreachable(NULL, 0) ? T("USB drive plugged in after the app started: restart the TV to use it")
                                   : T("Plug in a USB drive to keep P2P data on it"),
          NULL, 0, "");
    s->raw = 1;
    s->off = 1;
    set_s(dc, "__debridCacheNone", T("Debrid/TorBox cache"), T("A writable USB drive is required"), NULL, 0, "");
    dc->raw = 1;
    dc->off = 1;
    set_s(&playBase[13], "__debridExpiryNone", T("Expire cached content after"),
          T("A writable USB drive is required"), NULL, 0, "");
    playBase[13].raw = 1;
    playBase[13].off = 1;
    set_act(&playBase[14], "__debridClearNone", T("Clear Debrid/TorBox cache"),
            T("A writable USB drive is required"));
    playBase[14].raw = 1;
    playBase[14].off = 1;
  }
}
static void caps_known(const TvCaps *c, void *ud) {
  (void)c;
  (void)ud;
  play_layout();
  S.dirty = 1;
}
#if SB_WEBOS
static const Opt PCACHE_MODE[] = { { "auto", "Auto (10%)" }, { "custom", "Custom" }, { "off", "Off" } };
static const Opt PCACHE_PCT[] = { { "20", "20%" }, { "30", "30%" }, { "40", "40%" }, { "50", "50%" } };
static void persistent_cache_changed(void) {
  const char *mode = store_get("persistentCache", "auto");
  int m = !strcmp(mode, "off") ? CACHE_LIMIT_OFF
          : !strcmp(mode, "custom") ? CACHE_LIMIT_CUSTOM
                                     : CACHE_LIMIT_AUTO;
  int pct = atoi(store_get("persistentCachePct", "30"));
  cache_prune_configure(m, pct);
  int off = m != CACHE_LIMIT_CUSTOM;
  if (perfS[3].off != off) {
    perfS[3].off = off;
    S.dirty = 1;
  }
}
static void persistent_cache_stats(void) {
  static Uint32 checked;
  Uint32 now = SDL_GetTicks();
  if (now - checked < 1500)
    return;
  checked = now;
  const char *mode = store_get("persistentCache", "auto");
  long long kept = cache_kept_bytes(), cap = cache_cap_bytes();
  char d[320];
  if (!strcmp(mode, "off")) {
    if (kept == 0)
      snprintf(d, sizeof d, "Persistent cache management is disabled.\nExisting cached files are not retained by the cache manager.");
    else
      snprintf(d, sizeof d, "Persistent cache management is disabled.\nClearing stored cache files…");
  } else if (kept < 0 || cap <= 0) {
    snprintf(d, sizeof d, "Calculating available storage and cache limit…");
  } else if (!strcmp(mode, "custom")) {
    int pct = atoi(store_get("persistentCachePct", "30"));
    snprintf(d, sizeof d, "Managed cache: %lld MB of %lld MB.\nCustom limit: %d%% of available storage, keeping at least 150 MB free.",
             (kept + 524288) / 1048576, (cap + 524288) / 1048576, pct);
  } else { /* auto */
    snprintf(d, sizeof d, "Managed cache: %lld MB of %lld MB.\nAuto uses 10%% of available storage, keeping at least 150 MB free.",
             (kept + 524288) / 1048576, (cap + 524288) / 1048576);
  }
  if (strcmp(perfS[2].ds, d)) {
    snprintf(perfS[2].ds, sizeof perfS[2].ds, "%s", d);
    S.dirty = 1;
  }
}
#endif

static void build(void) {
  set_s(&playBase[0], "seekStep", "Seek step", "How far Left / Right jumps in the player", SEEK, 5, "10");
  set_s(&playBase[1], "bingeWatch", "Auto-play next episode", "When an episode ends, the next one starts", OO, 2,
        "true");
  set_s(&playBase[8], "autoSkipIntro", "Skip intros by themselves",
        "Intro and recap: the button fills up and skips. Off, press it to skip", OO, 2, "false");
  set_s(&playBase[9], "bufferAhead", "Buffer ahead",
        "How much of the film is loaded ahead. Longer uses up to 1 or 2 GB of memory", BUFA, 3, "0");
  set_s(&playBase[2], "aspectMode", "Picture size", "Original, fill the screen or zoom", ASPECT, 3, "fit");
  set_s(&playBase[3], "bgTrailer", "Background trailers", "A trailer plays in the focused card after a few seconds", OO,
        2, "true");
  set_s(&playBase[4], "trailerQuality", "Trailer quality", "Auto prefers MP4 (faster start). High prefers HLS (better seek)",
        TR_QUAL, 2, "mp4");
  set_s(&autoBase[AB_ON], "autoBest", "Play automatically", "", OO, 2, "false");
  set_s(&autoBase[AB_MODE], "autoBestMode", "Pick", BEST_FIRST_DS, BESTM, 2, "best");
  autoBase[AB_MODE].sub = 1; /* (right under the best stream's switch while it is on: play_layout) */
  set_s(&autoBase[AB_NOLANG], "autoBestNoLang", "No stream in the language", "", NOLANGM, 2, "play");
  autoBase[AB_NOLANG].sub = 1;
  set_s(&autoBase[AB_ORDER], "autoBestOrder", "Advanced ranking", "Choose what matters most, in order", ORDC_OPTS, 1,
        ORD_DEFAULT);
  autoBase[AB_ORDER].sub = 1;
  rankSig[0] = 0;
  set_s(&playBase[7], "dv7Convert", "Dolby Vision for Blu-ray copies",
        "Their picture is converted on this TV so it shows in Dolby Vision, not HDR10", OO, 2, "true");
  set_s(&playBase[11], "dv5Convert", "Dolby Vision for profile 5", "Try remuxing when the TV does not report HDR", OO,
        2, "false");
set_s(&playBase[15], "dvPrefer", "Dolby Vision",
        "Auto ranks Dolby Vision streams first. Prefer HDR10 ranks HDR10 ones first and leaves Blu-ray copies as "
        "they are",
        DVPM, 2, "auto");
  set_s(&playBase[6], "bgTrailerVol", "Volume", "The sound comes up softly to this level", SVOL, 10, "70");
  playBase[6].sub = 1; /* (shown right under the trailers while they are on: play_layout; drawn as theirs, set in) */
  usb_row();
  set_s(&subsS[0], "subsProvider", "Preferred subtitle add-on",
        "A matching track from this add-on takes priority over subtitles in the file", subProviderOpts, 1, "");
  subs_provider_opts();
  set_s(&subsS[1], "subsNeeded", "Subtitles only if needed",
        "Not chosen by itself when the film has audio in your preferred language (Audio settings)", OO, 2, "false");
  set_s(&subsS[2], "subsOpenSubtitles", "OpenSubtitles v3",
        "Include Origin's built-in subtitle results and sync references", OO, 2, "true");
  set_s(&subsS[3], "subtitleSize", "Size", "Also in the player, under Subtitles", SIZES,
        sizeof SIZES / sizeof *SIZES, "2");
  set_s(&subsS[4], "subsColor", "Colour", "", COLORS, 6, "#ffffff");
  set_s(&subsS[5], "subsOpacity", "Opacity", "Lower lets the picture show through the words", SUBOP, 6, "100");
  set_s(&subsS[6], "subsOutlineColor", "Outline", "", OUTL, 2, "#000000");
  set_s(&subsS[7], "subsBgStyle", "Background", "", BGS, sizeof BGS / sizeof *BGS, "0");
  set_s(&subsS[8], "subsPos", "Position",
        "Moves the subtitles up or down. Also in the player. Not for a track the TV draws itself", SUBPOS,
        sizeof SUBPOS / sizeof *SUBPOS, "0");
  set_s(&subsS[9], "subsAssStyle", "Styled subtitles",
        "Signs, fonts and effects as the film\xe2\x80\x99s own ASS / SSA subtitles draw them", ASSO, 2, "styled");
  set_s(&subsS[10], "subsAutoSync", "Sync subtitles automatically",
        "Lines up a downloaded subtitle that is out of time with the film. Off keeps the timing it comes with, for "
        "add-ons that already sync theirs. You can still sync by hand in the player",
        OO, 2, "true");
#if SB_WEBOS
  set_s(&subsS[11], "subsHdrOpacity", "HDR subtitle opacity", "",
        HDRSUBOP, sizeof HDRSUBOP / sizeof *HDRSUBOP, "sdr");
#endif
  int naud = 0; /* (DTS: only where the app converts it; the startup sound: only where the package has one) */
  if (SB_HAS_DTS)
    set_s(&audS[naud++], "dtsMode", "DTS sound",
          "Auto converts DTS when this TV can’t play it. Convert always tries, and plays the original sound if that "
          "fails. Off leaves DTS to the TV (TrueHD is still converted)",
          DTSM, 3, "auto");
  set_s(&audS[naud++], "uiSound", "Interface sounds", "A soft click as you move between titles", OO, 2, "false");
  set_s(&audS[naud++], "uiSoundVol", "Interface sound level",
        SB_PRECISE_POINTER_NAV ? "Relative to system volume" : "Of the TV\xe2\x80\x99s volume", SVOL, 10, "30");
  set_s(&prefBase[PB_AUTO], "enableDefaultAudioTrack", "Auto audio track",
        "Pick the audio language below when a film has several", OO, 2, "true");
  set_s(&prefBase[PB_LANG], "defaultAudioTrack", "Preferred Audio Language", "Preferred language for audio tracks",
        COMMON_LANGUAGES + 1, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES - 1, "eng");
  set_s(&prefBase[PB_BEST], "__bestLang", "Prefer audio", "Over a higher resolution", OO, 2,
        "false"); /* (no stored key: it is autoBestRank lang / picture) */
  prefBase[PB_BEST].sub = 1;
  set_s(&prefBase[PB_ORIG], "forceOrigAudio", "Force original language",
        "A title in the language it was made in when a stream has it. Otherwise the default language", OO, 2, "false");
  set_s(&prefBase[PB_SUBS], "subsLang", "Subtitles", "Chosen by itself when a film starts", COMMON_LANGUAGES,
        sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "eng");
  /* Second subtitle language - shown as sub-row under Subtitles */
  static Setting prefSecSubsLang;
  set_s(&prefSecSubsLang, "subsLang2", "Second subtitle language",
        "Used only when no matching subtitles are available in Default subtitles",
        COMMON_LANGUAGES, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "");
  prefSecSubsLang.sub = 1;
  set_s(&prefBase[PB_RES], "prefRes", "Resolution", "The highest picture autoplay picks", RESO, 4, "auto");
  set_s(&prefBase[PB_QUAL], "prefQuality", "Source quality",
        "Unticked types are only played when nothing else is found", QUALO, 4, QUAL_ALL);
  set_s(&prefBase[PB_TYPE], "prefStreamType", "Stream type",
        "Debrid only never autoplays P2P. They stay in the list", STYPEO, 3, "both");
  /* Appearance, row by row: Screensaver only where there is one (a TV), Interface size only on a desktop */
  int nlook = 0;
  set_s(&lookS[nlook++], "accent", "Accent colour", "Dynamic: the colours of the title you open", ACCENT_OPTS, 20,
        "logo");
  set_s(&lookS[nlook++], "posterCards", "Poster cards",
        "The posters your addons give, or each title\xe2\x80\x99s wide picture cut to fit the card", POSC, 2,
        "original");
  set_s(&lookS[nlook++], "posterShine", "Card shine", "The light that sweeps across a focused card", OO, 2, "true");
  set_s(&lookS[nlook++], "catalogueTab", "Catalogue tab",
        "Collections and your addons\xe2\x80\x99 catalogues in their own tab", OO, 2, "true");
  set_s(&lookS[nlook++], "animeTab", "Anime tab", "Anime in its own tab. Uses Anime Kitsu on this device.", OO, 2,
        "false");
  if (saver_allowed())
    set_s(&lookS[nlook++], "ssDelay", "Screensaver",
          "After a while without a key, the titles of the moment fill the screen", SS_OPTS, 5, "5");
  set_s(&lookS[nlook++], "cwNext", "Next episodes in Continue Watching",
        "Series you started stay in Continue Watching with their next episode, for as long as you choose", CWN, 4,
        "365");
  static const Opt BROWSE_LAYOUT[] = { { "original", "Original" },
                                       { "filters", "Original + filters" },
                                       { "sidebar", "Left menu + filters" } };
  static const Opt FILTER_VISIBILITY[] = { { "auto", "Automatic" }, { "show", "Always show" },
                                           { "hide", "Always hide" } };
  set_s(&lookS[nlook++], "browseLayout", "Filter panel style", "Original + filters shows a bar on the Catalogue tab only. Left menu + filters opens a side panel on Catalogue, Series and Movies",
        BROWSE_LAYOUT, 3, "original");
  set_s(&lookS[nlook++], "browseFilters", "Browse filters", "Automatic shows filters on browsing pages only",
        FILTER_VISIBILITY, 3, "auto");
#if SB_WINDOWED
  set_s(&lookS[nlook++], "uiScale", "Interface size", "Smaller fits more on the screen", UISC, 4, "100");
#endif
  /* Performance settings (webOS: unified under Account and system → Performance) */
  set_s(&perfS[0], "imgDecode", "Image decoder concurrency",
        "Automatic keeps the device safeguards. Balanced limits decoding to two images. "
        "Faster uses the normal CPU-based limit. Restart Origin to apply.",
        IMG_DECODE, 3, "auto");
  set_s(&perfS[1], "imgMemoryGuard", "Decoded image memory guard",
        "Keeps speculative decoded images waiting for upload near a 96 MiB target. "
        "Restart Origin to apply.",
        OO, 2, "true");
  set_s(&perfS[2], "persistentCache", "Persistent Cache",
        "Off = no persistent cache. Auto = 10% of available storage, keeping 150 MB free. "
        "Custom = your percentage of available storage.",
        PCACHE_MODE, 3, "auto");
  set_s(&perfS[3], "persistentCachePct", "Custom percentage",
        "Percentage of available storage for persistent cache. Minimum 150 MB free is kept.",
        PCACHE_PCT, 4, "30");
  perfS[3].off = strcmp(store_get("persistentCache", "auto"), "custom") != 0;
  /* language names are shown in their own language, never translated */
  set_s(&langS[0], "uiLang", "Language", "The app restarts in the new language", NULL, 0, "auto");
  {
    Setting *s = &langS[0];
    int n = 0;
    s->dyn[n].v = "auto";
    s->dyn[n].lb = "Auto";
    n++;
    s->dyn[n].v = "en";
    s->dyn[n].lb = "English";
    n++;
    static const char *ORDER[] = { "fr", "es", "de", "it", "pt", "pt-BR", "nl", "pl", "tr", "ru", "ar" };
    for (size_t j = 0; j < sizeof ORDER / sizeof ORDER[0] && n < 40; j++) {
      int have = 0;
      for (int i = 0; i < i18n_lang_count(); i++)
        if (!strcmp(i18n_lang_code(i), ORDER[j]))
          have = 1;
      if (!have)
        continue;
      snprintf(s->dynS[n], 64, "%s", ORDER[j]);
      s->dyn[n].v = s->dynS[n];
      s->dyn[n].lb = i18n_lang_name(ORDER[j]);
      n++;
    }
    s->opts = s->dyn;
    s->nopts = n;
  }
  int nl = lang_opts(), nk = keys_opts(), na = addon_opts(), nr = recs_opts();
  set_act(&acctS[0], "__logout", "Log out", S.acct);
  acctS[0].raw = 1;
  int nprof = 0;
  {
    const char *svc = acct_is_nuvio() ? "Nuvio" : "Stremio",
               *other = acct_is_nuvio() ? "Stremio" : "Nuvio"; /* which account is in use, and the way to the other */
    set_act(&profS[nprof], "__acctinfo", T1("Using {s}", "s", svc), S.acct);
    profS[nprof++].raw = 1;
    if (nv_configured()) {
      int kept = acct_other_kept();
      set_act(&profS[nprof], kept ? "__acctswitch" : "__acctadd",
              T1(kept ? "Switch to {s}" : "Add a {s} account", "s", other),
              T(kept ? "Both stay signed in" : "This account stays signed in"));
      profS[nprof++].raw = 1;
    }
  }
  if (acct_is_nuvio()) {
    set_act(&profS[nprof++], "__profiles", "Switch profile", "See who\xe2\x80\x99s watching");
    set_s(&profS[nprof++], "askProfile", "Ask who\xe2\x80\x99s watching at start",
          "Off: straight into the last profile", OO, 2, "true");
  }
  int nab = about_opts();
  /* grouped by task: what you watch, what the screens look like, account and system; Log out on its own, last */
  Cat c[NCAT] = {
    { "Watch", "Preferences", "g_heart", "Audio, subtitles, resolution, source quality", NULL, prefS, 0,
      0 }, /* (count set in play_layout) */
    { "Watch", "Autoplay", "g_bolt", "Plays a stream by itself", NULL, autoS, AB_N, 0 },
    { "Watch", "Playback", "set_play", "Seek step, next episode, picture size", NULL, playS, 6, 0 },
{ "Watch", "Subtitles", "set_subs", "Size, colour, opacity, background, provider", "subs", subsS,
#if SB_WEBOS
      12,
#else
      11,
#endif
      0 },
    { "Watch", "Audio", "set_aud", "DTS, interface sounds", NULL, audS, naud, 0 },
    { "Watch", "For You", "g_spark", "Recommendations on Home, region, languages", NULL, recsS, nr, 0 },
    { "Screens", "Appearance", "set_look", "Accent colour, filter panel and appearance", "look", lookS, nlook, 0 },
    { "Screens", "Language", "set_lang", "The language of the app", NULL, langS, nl, 0 },
    { "Account and system", "Account", "set_acct", "Stremio or Nuvio, and your profiles", NULL, profS, nprof, 0 },
    { "Account and system", "Addons", "set_addon", "", NULL, addonS, na, 0 },
#if SB_WEBOS
    { "Account and system", "Performance", "p_speed", "Image decoding, memory guard, persistent cache", NULL, perfS, 4, 0 },
#endif
    { "Account and system", "Keys", "set_keys", "Titles in your language, ratings and reviews", "keys", keyS, nk, 0 },
    { "Account and system", "About", "info", "Version, updates, logs and support", "about", supS, nab, 0 },
    { "", "Log out", "set_out", "", NULL, acctS, 1, 1 }
  };
  ncat = 0;
  for (int i = 0; i < NCAT; i++)
    if (c[i].opts != keyS || nk)
      cats[ncat++] = c[i];
  play_layout();
  S.dirty = 1;
  best_caps_probe(caps_known, NULL); /* (the Dolby Vision row, once the TV has said) */
}
static const char *cur_val(const Setting *o) {
  if (!strcmp(o->k, "__bestLang"))
    return rank_by_lang() ? "true" : "false";
  const char *v = store_get(o->k, o->d);
  return o == &lookS[0] && !strcmp(v, "duo") ? "adaptive" : v;
}
static int is_switch(const Setting *o) {
  return !o->action && !o->info && o->nopts == 2 && !strcmp(o->opts[0].v, "true") && !strcmp(o->opts[1].v, "false");
}
static const char *val_text(const Setting *o, char *buf, size_t cap) {
  if (o->off)
    return T("No drive");
  if (!strcmp(o->k, "autoBestOrder")) {
    if (!rank_custom())
      return T("Off");
    int d[6];
    ord_parse(store_get("autoBestOrder", ORD_DEFAULT), d);
    snprintf(buf, cap, "%s, %s, %s\xe2\x80\xa6", T(ORDC[d[0]].sh), T(ORDC[d[1]].sh), T(ORDC[d[2]].sh));
    return buf;
  }
  const char *cur = cur_val(o);
  if (!strcmp(o->k, "prefQuality")) {
    unsigned m = qual_mask(cur);
    if (m == 15u)
      return T("All");
    size_t n = 0;
    buf[0] = 0;
    for (int i = 0; i < 4; i++)
      if (m >> i & 1u)
        n += (size_t)snprintf(buf + n, cap - n, "%s%s", n ? ", " : "", T(QUALO[i].lb));
    return buf;
  }
  if (!strcmp(o->k, "uiLang")) {
    if (!strcmp(cur, "auto")) {
      snprintf(buf, cap, "%s", T1("Auto ({lang})", "lang", i18n_lang_name(i18n_tv_lang())));
      return buf;
    }
    return i18n_lang_name(cur);
  }
  for (int i = 0; i < o->nopts; i++)
    if (!strcmp(o->opts[i].v, cur))
      return T(o->opts[i].lb);
  if (is_track_language(o) && *cur) {
    const char *name = subs_lang_name(cur);
    return name ? T(name) : cur;
  }
  return o->nopts ? T(o->opts[0].lb) : "";
}
/* a new category's settings come in from the side the focus moved to */
static void show_cat(int i, int dir) {
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~(SCROLL_OPTIONS | SCROLL_CHOICES);
  tween_set(&S.optsY, 0);
#endif
  S.shown = i;
  S.optsAt = app_now();
  S.optsDir = dir;
  S.dirty = 1;
  S.raShown = -1;
}
static void enter(const void *p) {
  (void)p;
  const char *email = sb_user_email();
  char prem[96] = ""; /* (a Premium account says until when; any other, nothing) */
  cJSON *u = store_node("user");
  const char *pe = js_str(u, "premium_expire", NULL);
  if (pe && strncmp(pe, "000", 3)) {
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    if (sscanf(pe, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
      tm.tm_year -= 1900;
      tm.tm_mon--;
      time_t t = timegm(&tm);
      if (t > time(NULL)) {
        char d[64];
        strftime(d, sizeof d, "%a %b %d %Y", &tm);
        snprintf(prem, sizeof prem, "%s", T1("Premium until {d}", "d", d));
      }
    }
  }
  if (acct_is_nuvio())
    snprintf(prem, sizeof prem, "Nuvio  \xc2\xb7  %s", nv_profile_name());
  snprintf(S.acct, sizeof S.acct, "%s%s%s", email && *email ? email : T("Signed in"), prem[0] ? "  ·  " : "", prem);
  build();
  ordMode = 0;
  ordLift = -1;
  S.zone = 0;
  S.cat = 0;
  S.idx = 0;
  S.pick = -1;
#if SB_PRECISE_POINTER_NAV
  pointerScroll = 0;
#endif
  show_cat(0, 1);
  tween_set(&S.catsY, 0);
  tween_set(&S.optsY, 0);
  tween_set(&S.pickY, 0);
  tween_set(&S.pkA, 0);
  tween_set(&S.pkX, 0);
  tween_set(&S.loA, 1);
  memset(&S.hc, 0, sizeof S.hc);
  memset(&S.ho, 0, sizeof S.ho);
  memset(&S.hp, 0, sizeof S.hp);
  S.enterAt = app_now();
  S.keysAt = -10;
  S.keysZone = 0;
}
static void acct_landed(void) {
  board_invalidate_all();
  topNav.idx = NAV_HOME;
  app_go(SCR_HOME, NULL, 1);
  sync_after_switch();
  profiles_at_start();
} /* another account is in use: its Home, its "Who's watching?" */
static void acct_swap(void) {
  acct_switch();
  acct_landed();
}
static void acct_add(void) {
  static char arg[8];
  snprintf(arg, sizeof arg, "add:%d", acct_is_nuvio() ? 0 : 1);
  acct_begin_add();
  board_invalidate_all();
  app_go(SCR_LOGIN, arg, 1);
}
static void logout(void) {
  toast(T("Signing out…"), 1500, NULL);
  sb_logout();
  board_invalidate();
  if (acct_restore_kept())
    acct_landed();
  else
    app_go(SCR_LOGIN, NULL, 1);
} /* (the other account, if one is kept, carries on) */
static void on_sync_addons(int changed, void *ud) {
  (void)ud;
  toast(T(changed ? "Addons updated" : "Addons up to date"), 2000, NULL);
  if (changed)
    board_invalidate();
  int ac = cat_of(addonS);
  if (ac >= 0) {
    cats[ac].n = addon_opts();
    if (S.cat == ac && S.idx >= cats[ac].n)
      S.idx = cats[ac].n - 1;
  }
  subs_provider_opts();
  S.dirty = 1;
}
static void on_logout_asked(int yes, void *ud) {
  (void)ud;
  if (yes)
    logout();
}
/* signing out takes the sign-in off this device: asked first, as the other things with a cost are (a press of OK on the
   row, or a tap on a phone, is easy to make by mistake) */
static void ask_logout(void) {
  confirm_show(T("Log out?"), T("You will need to sign in again on this device."), T("Log out"), T("Cancel"),
               on_logout_asked, NULL);
}
static void on_sync_lib(int changed, void *ud) {
  (void)ud;
  if (changed)
    board_invalidate();
}
static void sync_now(void) {
  if (acct_is_nuvio())
    nv_addons_force_next();
  toast(T("Syncing…"), 1500, NULL);
  sb_pull_library(on_sync_lib, NULL);
  sb_sync_addons(on_sync_addons, NULL);
}
/* the best stream: switched on only once the line is measured (once, kept); the row says why meanwhile */
static int ab_busy(const Setting *o) {
  return !strcmp(o->k, "autoBest") && best_speed_busy();
}
static void on_speed(int ok, double mbps, void *ud) {
  (void)mbps;
  (void)ud;
  if (!ok) {
    toast(T("Could not check the connection. Try again in a moment"), 2600, NULL);
    return;
  }
  store_set("autoBest", "true");
  toast(T1("Your connection: {n} Mbps. Play now starts the best stream", "n", store_get("netMbps", "0")), 3800, NULL);
}
/* the bar's words change; the tab's page, were it the one to go back to, becomes Shows */
static void catalogue_tab_changed(void) {
  topnav_relayout();
  if (!app_catalogue_on() && board_disc_type() == 3) {
    if (form_touch())
      phone_tab_gone(3);
    board_disc_type_set(1);
  }
}
/* the Anime tab: its word on the bar, the Kitsu addon kept on this device (not in the account), the recommendations
   leaving anime out of Shows and Movies */
static void anime_tab_changed(void) {
  int on = app_anime_on();
  topnav_relayout();
  anime_addon_set(on);
  recs_set_no_anime(on);
  board_anime_changed();
  if (!on) {
    if (board_disc_type() == 4) {
      if (form_touch())
        phone_tab_gone(4);
      board_disc_type_set(1);
    }
    board_anime_off();
  }
}
int settings_apply_pref(const char *k, const char *v) {
  if (!strcmp(store_get(k, ""), v))
    return 0;
  if (!strcmp(k, "autoBest") && !strcmp(v, "true") && !best_on()) {
    if (!best_speed_busy()) {
      best_caps_probe(NULL, NULL);
      best_speed_run(on_speed, NULL);
    }
    return 1;
  } /* (on only once this TV's line is measured, as here) */
  if (!strcmp(k, "uiLang")) {
    store_set("uiLang", v);
    i18n_init(plat_asset_dir(), v);
    text_set_rtl(i18n_rtl());
    text_gc();
    board_invalidate(); /* the whole app in the phone's language, at once */
    if (SCR == SCR_SET) {
      int c = S.cat, i = S.idx, z = S.zone;
      enter(NULL);
      S.cat = c;
      S.idx = i;
      S.zone = z == 2 ? 1 : z;
      show_cat(c, 0);
      S.enterAt = app_now() - 10;
    }
    return 1;
  }
  store_set(k, v);
  S.dirty = 1;
#if SB_WEBOS
  if (!strcmp(k, "persistentCache") || !strcmp(k, "persistentCachePct"))
    persistent_cache_changed();
#endif
#if SB_WINDOWED
  if (!strcmp(k, "uiScale")) {
    gfx_set_ui_zoom(atoi(v) / 100.0f); /* the canvas again, as a window resize does */
    img_set_draw_scale(gfx_scale());
    form_safe_refresh();
  }
#endif
  if (!strcmp(k, "catalogueTab"))
    catalogue_tab_changed();
  if (!strcmp(k, "animeTab"))
    anime_tab_changed();
  if (!strcmp(k, "cwNext"))
    board_invalidate(); /* Home's Continue Watching row follows */
  if (!strcmp(k, "browseLayout") || !strcmp(k, "browseFilters"))
    board_catalogue_filters_changed();
  if (!strcmp(k, "netLogs"))
    net_logs_set(v);
  if (!strncmp(k, "recsLang", 8) && k[8] >= '1' && k[8] <= '8' && !k[9]) {
    recs_langs_tidy(k[8] - '1', v);
    recs_rows_again();
  } /* no language twice; the rows for more languages come and go */
  if (!strcmp(k, "bingeWatch"))
    store_set("enableNextVideo", v);
  if (!strcmp(k, "bgTrailer") || !strcmp(k, "autoBestMode") || !strcmp(k, "autoBestRank") ||
      !strcmp(k, "autoBestNoLang") || !strcmp(k, "autoBestOrder") || !strcmp(k, "defaultAudioTrack") ||
      !strcmp(k, "forceOrigAudio") || !strcmp(k, "enableDefaultAudioTrack") || !strcmp(k, "prefRes") ||
      !strcmp(k, "prefQuality") || !strcmp(k, "prefStreamType") || !strcmp(k, "dvPrefer"))
    play_layout();
  if (!strcmp(k, "accent"))
    accent_apply();
  return 1;
}
static void ab_tick(void) {
  {
    const char *m = cur_val(&lookS[0]),
               *d = !strcmp(m, "logo")       ? "Dynamic: the colours of the logo of the title you open"
                    : !strcmp(m, "adaptive") ? "Dynamic: the colours of the poster of the title you open"
                                             : "One colour for highlights and playback controls";
    if (strcmp(lookS[0].ds, d)) {
      snprintf(lookS[0].ds, sizeof lookS[0].ds, "%s", d);
      S.dirty = 1;
    }
  }
  best_tick();
#if SB_WEBOS
  persistent_cache_stats();
#endif
  if (rank_refresh()) { /* (a setting changed from elsewhere: the casting, the Audio page) */
    play_layout();
    S.dirty = 1;
  }
  /* (the row's words are made here, translated, with the kept speed in them) */
  char d[192];
  if (best_speed_busy())
    snprintf(d, sizeof d, "%s", T("Testing your speed. Stay here a few seconds"));
  else if (best_on())
    snprintf(d, sizeof d, "%s",
             T1("Set for {n} Mbps. New network? Switch off and on again", "n", store_get("netMbps", "0")));
  else
    snprintf(d, sizeof d, "%s", T(SB_PRECISE_POINTER_NAV ? "Play picks a stream for this PC and your internet speed"
                                                        : "Play starts the best stream for this TV and your internet speed"));
  if (strcmp(autoBase[AB_ON].ds, d)) {
    snprintf(autoBase[AB_ON].ds, sizeof autoBase[AB_ON].ds, "%s", d);
    autoBase[AB_ON].raw = 0;
    play_layout();
    S.dirty = 1;
  }
}
static void set_val(Setting *o, const char *v, int dir);
static void qual_toggle(int i) { /* the source types: stored in QUALO's order, never none */
  unsigned t = qual_mask(store_get("prefQuality", QUAL_ALL)) ^ (1u << i);
  if (!t) {
    toast(T("Keep at least one type ticked"), 2000, NULL);
    return;
  }
  char b[48];
  size_t n = 0;
  b[0] = 0;
  for (int j = 0; j < 4; j++)
    if (t >> j & 1u)
      n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", n ? "," : "", QUALO[j].v);
  store_set("prefQuality", b);
  sound_play(SND_TOGGLE);
  S.dirty = 1;
  play_layout();
}
static struct {
  Setting *o;
  int dir, ok;
} titleAsk;
static void on_title_warned(int yes, void *ud) {
  (void)ud;
  if (!yes || !titleAsk.o)
    return;
  titleAsk.ok = 1;
  set_val(titleAsk.o, "title", titleAsk.dir);
  titleAsk.ok = 0;
}
typedef struct {
  char key[160], driveId[96];
} DebridConfirm;
static DebridConfirm debridOffAsk, debridClearAsk;
static const char *debrid_drive_id(const char *key, const char *prefix) {
  size_t n = strlen(prefix);
  return !strncmp(key, prefix, n) && key[n] ? key + n : NULL;
}
static void on_debrid_off_confirmed(int yes, void *ud) {
  DebridConfirm *ask = ud;
  if (!yes || !ask || !ask->key[0] || !ask->driveId[0])
    return;
  int cleared = hproxy_cache_clear_persistent(ask->driveId);
  store_set(ask->key, "off");
  S.dirty = 1;
  if (cleared)
    toast(T("Debrid/TorBox cache cleared"), 2500, NULL);
  else
    toast(T("Caching is off, but the USB cache could not be cleared"), 3000, NULL);
}
static void on_debrid_clear_confirmed(int yes, void *ud) {
  DebridConfirm *ask = ud;
  if (!yes || !ask || !ask->driveId[0])
    return;
  if (hproxy_cache_clear_persistent(ask->driveId))
    toast(T("Debrid/TorBox cache cleared"), 2500, NULL);
  else
    toast(T("Could not clear the Debrid/TorBox cache"), 3000, NULL);
}
static void set_val(Setting *o, const char *v, int dir) {
  if (!strncmp(o->k, "debridCache_", 12) && !strcmp(v, "off") && strcmp(cur_val(o), "off")) {
    const char *id = debrid_drive_id(o->k, "debridCache_");
    snprintf(debridOffAsk.key, sizeof debridOffAsk.key, "%s", o->k);
    snprintf(debridOffAsk.driveId, sizeof debridOffAsk.driveId, "%s", id ? id : "");
    confirm_show(T("Turn off and clear Debrid cache?"),
                 T("Persistent Debrid/TorBox ranges on this USB drive will be deleted. "
                   "Playback will continue, but those ranges may need to be downloaded again."),
                 T("Turn off and clear"), T("Cancel"), on_debrid_off_confirmed, &debridOffAsk);
    return;
  }
  if (!strcmp(o->k, "bgPreview") && !strcmp(v, "title") &&
      !titleAsk.ok) { /* its cost is said before it is on: the choice stays with the viewer */
    titleAsk.o = o;
    titleAsk.dir = dir;
    confirm_show(
        T("Use your addons for previews?"),
        T("Previews from your addons can use up your rate limit on public services, and films may stop playing until it refills. Use this only with a self-hosted AIOStreams or a provider with no limit."),
        T("Use it anyway"), T("Cancel"), on_title_warned, NULL);
    return;
  }
  if (strcmp(store_get(o->k, o->d ? o->d : ""), v)) {
    sound_play(SND_TOGGLE);
  } /* a switch or a choice: its own tone, and the glows feel it */
  if (!strcmp(o->k, "__bestLang")) { /* the switch: the ranking by picture, or by the audio language */
    store_set("autoBestRank", !strcmp(v, "true") ? "lang" : "picture");
    sound_play(SND_TOGGLE);
    S.dirty = 1;
    play_layout();
    return;
  }
  if (!strcmp(o->k, "autoBest") && !strcmp(v, "true") && !best_on()) {
    if (!best_speed_busy()) {
      best_caps_probe(NULL, NULL);
      best_speed_run(on_speed, NULL);
    }
    return;
  }
  if (!strcmp(o->k, "uiLang")) {
    if (strcmp(v, store_get("uiLang", "auto"))) {
      store_set("uiLang", v);
      i18n_init(plat_asset_dir(), v);
      text_set_rtl(i18n_rtl());
      text_gc();
      board_invalidate();
      int c = S.cat, i = S.idx, z = S.zone;
      enter(NULL);
      S.cat = c;
      S.idx = i;
      S.zone = z == 2 ? 1 : z;
      show_cat(c, 0);
      S.enterAt = app_now() - 10;
    }
    return;
  } /* the same place, in the new language */
  int changed = strcmp(store_get(o->k, o->d ? o->d : ""), v) != 0;
  store_set(o->k, v);
  S.dirty = 1;
#if SB_WEBOS
  if (changed && (!strcmp(o->k, "persistentCache") || !strcmp(o->k, "persistentCachePct")))
    persistent_cache_changed();
#endif
  if (!strcmp(o->k, "catalogueTab"))
    catalogue_tab_changed();
  if (!strcmp(o->k, "animeTab"))
    anime_tab_changed();
  if (!strcmp(o->k, "cwNext"))
    board_invalidate(); /* Home's Continue Watching row follows */
  if (!strcmp(o->k, "browseLayout") || !strcmp(o->k, "browseFilters"))
    board_catalogue_filters_changed();
  if (!strcmp(o->k, "netLogs"))
    net_logs_set(v);
  if (!strncmp(o->k, "recsLang", 8) && o->k[8] >= '1' && o->k[8] <= '8' && !o->k[9]) {
    recs_langs_tidy(o->k[8] - '1', v);
    recs_rows_again();
  } /* no language twice (the second list never offers the main one); the rows for more languages come and go */
  if (!strcmp(o->k, "autoBestMode") || !strcmp(o->k, "autoBestRank") || !strcmp(o->k, "autoBestNoLang") ||
      !strcmp(o->k, "defaultAudioTrack") || !strcmp(o->k, "forceOrigAudio") ||
      !strcmp(o->k, "enableDefaultAudioTrack") || !strcmp(o->k, "prefRes") || !strcmp(o->k, "prefQuality") ||
      !strcmp(o->k, "prefStreamType"))
    play_layout(); /* the ranking's rows and words come and go with the pick, the ranking and the audio language */
  if (!strcmp(o->k, "bgTrailer"))
    play_layout(); /* its volume row comes and goes with it, right under it */
  if (!strcmp(o->k, "homeLayout"))
    recs_rows_again(); /* "Card opens after" is there only with the cinematic Home */
  if (!strncmp(o->k, "adOn_", 5)) {
    board_invalidate();
    int ac = cat_of(addonS);
    if (ac >= 0)
      cats[ac].n = addon_opts();
    subs_provider_opts();
    return;
  } /* an addon on/off here: rows, metadata and streams follow */
  if (!strcmp(o->k, "bingeWatch"))
    store_set("enableNextVideo", v);
#if SB_WINDOWED
  if (!strcmp(o->k, "uiScale")) {
    gfx_set_ui_zoom(atoi(v) / 100.0f);
    img_set_draw_scale(gfx_scale());
    form_safe_refresh();
  }
#endif
  if (!strcmp(o->k, "accent"))
    accent_apply();
  /* only the row changes: a value slides in from the side pressed */
  if (S.idx < MAXROWS && !is_switch(o)) {
    RowA *r = &S.ra[S.idx];
    r->vAt = app_now();
    r->vDir = dir;
  }
  if (!strcmp(o->k, "dvPrefer"))
    play_layout(); /* last, the rows move: the Blu-ray copies switch goes with Prefer HDR10 and comes back with Auto */
}

/* ---- layout ---- */
static float about_h(void);
static float right_w(const Setting *o,
                     int focused) { /* what sits right of the words: a switch, a value with its arrows */
  if (ab_busy(o))
    return 24 + 300; /* the live speed and its ring */
  if (is_switch(o) && !o->action && !o->info)
    return 24 + 64;
  if (o->action || o->info)
    return 0;
  char vb[128];
  const char *vt = val_text(o, vb, sizeof vb);
  return 24 + text_width(vt, 26, 600, 0) + text_width(" \xe2\x80\xba", 26, 600, 0) +
         (focused ? text_width("\xe2\x80\xb9 ", 26, 600, 0) : 0);
}
#define DS_PX 24 /* a setting's description: 24 px on 32 px lines, at most 3 lines */
#define DS_LH 32.0f
/* the words under a row: only About's rows and the best stream's (its connection measured) keep them */
static int keep_ds(const Setting *o) {
  return (o >= supS && o < supS + sizeof supS / sizeof *supS) || !strcmp(o->k, "autoBest") ||
         !strcmp(o->k, "autoBestMode") || !strcmp(o->k, "__bestLang") || !strcmp(o->k, "autoBestOrder") ||
         !strcmp(o->k, "prefRes") || !strcmp(o->k, "prefQuality") || !strcmp(o->k, "prefStreamType") ||
         !strcmp(o->k, "browseLayout") || !strcmp(o->k, "browseFilters") ||
         !strcmp(o->k, "bgPreview") || !strcmp(o->k, "__tmdbKey") ||
         !strncmp(o->k, "__tmdb", 6) || !strcmp(o->k, "persistentCache") || !strcmp(o->k, "persistentCachePct");
} /* (bgPreview: its warning about rate limits has to be read; the TMDB key: how to add it) */
static int ds_lines(const Setting *o) {
  if (!o->ds[0] || !keep_ds(o))
    return 0;
  int n = text_wrap_count(o->raw ? o->ds : T(o->ds), CLW - 48 - right_w(o, 0), 3, DS_PX, 400, 0);
  return n < 1 ? 1 : n;
}
static unsigned hash_s(const char *s, unsigned h) {
  while (*s)
    h = h * 31 + (unsigned char)*s++;
  return h;
}
/* what a row draws beside its words, measured once: again when the layout is redone, its value or the language
   changes (a value set from elsewhere is caught by the comparison) */
typedef struct {
  const Setting *o;
  unsigned lay, lg;
  int busy, nl;
  char v[256], vt[128];
  float rw[2], aw, bw, vw;
} RowC;
static RowC rowC[MAXROWS];
static unsigned layVer;
static const RowC *row_c(const Setting *o, int i) {
  RowC *c = &rowC[i];
  const char *cur = cur_val(o);
  int busy = ab_busy(o);
  if (c->o == o && c->lay == layVer && c->lg == i18n_gen() && c->busy == busy && !strcmp(c->v, cur ? cur : ""))
    return c;
  c->o = o;
  c->lay = layVer;
  c->lg = i18n_gen();
  c->busy = busy;
  snprintf(c->v, sizeof c->v, "%s", cur ? cur : "");
  c->rw[0] = right_w(o, 0);
  c->rw[1] = right_w(o, 1);
  c->nl = ds_lines(o);
  char vb[128];
  snprintf(c->vt, sizeof c->vt, "%s", val_text(o, vb, sizeof vb));
  c->aw = text_width(" \xe2\x80\xba", 26, 600, 0);
  c->bw = text_width("\xe2\x80\xb9 ", 26, 600, 0);
  c->vw = text_width(c->vt, 26, 600, 0);
  return c;
}
static void layout(void) {
  S.dirty = 0;
  layVer++;
  /* the categories: a group's name (22 px on 28, 30 above, 10 below), rows of 64 with 4 between; Log out under a line
   */
  float y = 0;
  const char *g = NULL;
  int k = 2; /* child 1 is the highlight: the entrance delays count from there */
  for (int i = 0; i < ncat; i++) {
    S.grpY[i] = -1;
    S.gap[i] = 0;
    if (!g || strcmp(cats[i].g, g)) {
      if (g)
        y += cats[i].g[0] ? 30 - ROWGAP : 22 - ROWGAP;
      g = cats[i].g;
      if (g[0]) {
        S.grpY[i] = y;
        S.grpK[i] = k++;
        y += 28 + 10;
      } else {
        S.gap[i] = 1;
        S.grpY[i] = y;
        S.grpK[i] = k++;
        y += 1 + 18;
      }
    }
    S.catY[i] = y;
    S.catK[i] = k++;
    y += 64 + ROWGAP;
  }
  S.catsH = y - ROWGAP;
  /* the shown category's settings: the heading, a preview, then the rows (68 at least, 16 above and below the words) */
  const Cat *c = &cats[S.shown];
  S.prevH = !c->prev                    ? 0
            : !strcmp(c->prev, "about") ? about_h() + 14
            : !strcmp(c->prev, "look")  ? LOOK_H + 6
            : !strcmp(c->prev, "keys")  ? KEYS_H + 14
                                        : 210 + 14;
  y = HEADH + 18 + S.prevH;
  S.optN = c->n < MAXROWS ? c->n : MAXROWS;
  int same = S.raShown == S.shown;
  static RowA old[MAXROWS];
  static float oldY[MAXROWS];
  int oldN = S.optN0;
  memcpy(old, S.ra, sizeof old);
  memcpy(oldY, S.optY, sizeof oldY);
  for (int i = 0; i < S.optN; i++) {
    const Setting *o = &c->opts[i];
    int nl = ds_lines(o);
    float h = 16 + 34 + (nl ? 4 + nl * DS_LH : 0) + 16;
    if (h < 68)
      h = 68;
    if (!strcmp(o->k, "__support")) {
      h = CLH - 8 - y;
      if (h > SUP_H)
        h = SUP_H;
      if (h < 200)
        h = 200;
    } /* the support row: the panel's room left, so its codes are in view (a row after it is reached by scrolling) */
    S.optY[i] = y;
    S.optH[i] = h;
    y += h + ROWGAP;
    RowA *r = &S.ra[i];
    unsigned hs = hash_s(o->ds, hash_s(o->lb, 7)), kh = hash_s(o->k, 3);
    int on = is_switch(o) && !strcmp(cur_val(o), "true");
    if (!same) {
      memset(r, 0, sizeof *r);
      tween_set(&r->swK, on);
      tween_set(&r->swC, on);
      r->vAt = r->txAt = -10;
    } else {
      int j = -1;
      for (int q = 0; q < oldN && q < MAXROWS; q++)
        if (old[q].kh == kh) {
          j = q;
          break;
        } /* the same row, maybe moved */
      if (j >= 0) {
        *r = old[j];
        if (j != i || oldY[j] != S.optY[i]) {
          tween_set(&r->dy, oldY[j] + old[j].dy.v - S.optY[i]);
          tween_to(&r->dy, 0, 0.28f, GLIDE_EASE);
        }
      } /* it glides to its new place */
      else {
        memset(r, 0, sizeof *r);
        tween_set(&r->swK, on);
        tween_set(&r->swC, on);
        r->vAt = -10;
        r->txAt = app_now();
        tween_set(&r->dy, -14);
        tween_to(&r->dy, 0, 0.28f, GLIDE_EASE);
      } /* a new row: in from just above, its words fading in */
      if (r->hash != hs && j >= 0)
        r->txAt = app_now();
      tween_to(&r->swK, on, 0.26f, EASE_SNAP);
      tween_to(&r->swC, on, 0.22f, EASE_CSS_EASE);
    } /* changed words fade in, a knob glides */
    r->hash = hs;
    r->kh = kh;
  }
  S.optN0 = S.optN;
  S.optTot = y - ROWGAP + 28;
  S.raShown = S.shown;
}

/* ---- the highlight ---- */
#define SUBIN 52.0f /* a sub-setting: set in under the one it belongs to */
static float hlIn; /* the inset of the row the highlight goes to (set before hl_to) */
static uint32_t hl_col(const Hl *p) {
  return p->ct.on ? col_mix(p->from, p->to, ease_apply(EASE_CSS_EASE, timer_x(&p->ct))) : p->to;
}
static void hl_to(Hl *p, float y, float h, int on, uint32_t col) {
  int snap = on && !p->on;
  p->on = on; /* it appears in place, and glides from then on */
  tween_to(&p->a, on ? 1 : 0, 0.16f, EASE_CSS_EASE);
  if (on) {
    if (snap) {
      tween_set(&p->y, y);
      tween_set(&p->h, h);
      tween_set(&p->in, hlIn);
    } else {
      tween_to(&p->y, y, 0.24f, EASE_SNAP);
      tween_to(&p->h, h, 0.24f, EASE_SNAP);
      tween_to(&p->in, hlIn, 0.24f, EASE_SNAP);
    }
  }
  if (col != p->to) {
    p->from = snap || p->a.v <= 0.001f ? col : hl_col(p);
    p->to = col;
    if (p->from != col)
      timer_start(&p->ct, 0.2f);
  }
}
static void hl_tick(Hl *p, float dt) {
  tween_tick(&p->in, dt);
  tween_tick(&p->y, dt);
  tween_tick(&p->h, dt);
  tween_tick(&p->a, dt);
  timer_tick(&p->ct, dt);
  timer_tick(&p->pr, dt);
}
static void hl_press(Hl *p) {
  timer_start(&p->pr, 0.25f);
} /* OK: the highlight gives under the press */
static void hl_draw(const Hl *p, float x, float w, float oy) {
  if (p->a.v <= 0.001f)
    return;
  float s = 1;
  if (p->pr.on) {
    float t = p->pr.t;
    s = t < 0.09f ? 1 - 0.03f * ease_apply(EASE_SNAP, t / 0.09f)
                  : 0.97f + 0.03f * ease_apply(EASE_SNAP, (t - 0.09f) / 0.16f);
  }
  float y = oy + p->y.v, h = p->h.v;
  if (s != 1)
    gfx_scale_push(s, s, x + w / 2, y + h / 2);
  gfx_rrect(x, y, w, h, 16, col_alpha(hl_col(p), p->a.v));
  if (s != 1)
    gfx_scale_pop();
}

/* ---- the drill-in choice list ---- */
static Scroller phS[3];

static const Setting *pick_setting(void) {
  if (ordMode)
    return &orderPicker;
  const Setting *o = &cats[S.cat].opts[S.idx];
  return is_track_language(o) && languagePicker.nopts ? &languagePicker : o;
}
static void language_text(const char *text);

static void start_language_search(void) {
  snprintf(languageDraft, sizeof languageDraft, "%s", languageQuery);
  languageEditing = 1;
  setScreen.text = language_text;
  if (form_touch())
    SDL_StartTextInput();
  else
    osk_open(&languageKeyboard);
}
static void show_language_choices(int all, int first) {
  if (!prepare_language_picker(&cats[S.cat].opts[S.idx], all))
    return;
  S.pick = first < languagePicker.nopts ? first : 0;
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES;
#endif
  tween_set(&S.pickY, 0);
  memset(&S.hp, 0, sizeof S.hp);
  scroller_set(&phS[2], 0);
}
static void stop_language_search(int apply) {
  languageEditing = 0;
  setScreen.text = NULL;
  if (form_touch())
    SDL_StopTextInput();
  else
    osk_close(&languageKeyboard);
  if (apply) {
    snprintf(languageQuery, sizeof languageQuery, "%s", languageDraft);
    show_language_choices(1, 1);
  }
}
static void leave(void) {
  ord_drop(); /* a lifted row is saved on every way out */
  ordMode = 0;
  if (languageEditing)
    stop_language_search(0);
}
static void language_text(const char *text) {
  if (!languageEditing)
    return;
  size_t len = strlen(languageDraft);
  if (!strcmp(text, "\b")) {
    if (len) {
      do {
        len--;
      } while (len && ((unsigned char)languageDraft[len] & 0xc0) == 0x80);
      languageDraft[len] = 0;
    }
  } else if (strlen(text) < sizeof languageDraft - len)
    strcpy(languageDraft + len, text);
}
static void open_pick(void) {
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES;
#endif
  const Setting *o = &cats[S.cat].opts[S.idx];
  if (o == &subsS[0])
    subs_provider_opts();
  ordMode = !strcmp(o->k, "autoBestOrder");
  if (ordMode)
    ord_open();
  languagePicker.nopts = 0;
  languageAll = 0;
  languageQuery[0] = 0;
  if (is_track_language(o))
    prepare_language_picker(o, 0);
  o = pick_setting();
  const char *cur = cur_val(o);
  S.pick = 0;
  for (int j = 0; j < o->nopts; j++)
    if (choice_selected(o, j, cur))
      S.pick = j;
  S.zone = 2;
  tween_to(&S.pkA, 1, 0.22f, EASE_CSS_EASE);
  tween_to(&S.pkX, 1, 0.26f, EASE_SNAP);
  tween_set(&S.pickY, 0);
  S.pickAt = app_now();
  memset(&S.hp, 0, sizeof S.hp);
}
static void close_pick(void) {
  if (ordMode) {
    ord_drop();
    S.dirty = 1;
  } /* (the page stays set while it fades out) */
  S.zone = 1;
  S.pick = -1;
  tween_to(&S.pkA, 0, 0.22f, EASE_CSS_EASE);
  tween_to(&S.pkX, 0, 0.26f, EASE_SNAP);
}
static void back_from_pick(void) {
  if (languageAll)
    show_language_choices(0, 0);
  else
    close_pick();
}
static int key(int k) {
  if (languageEditing) {
    if (k == K_BACK) {
      stop_language_search(0);
    } else if ((form_touch() || (plat_text_input() && !app_ptr_pressing())) && k == K_OK) {
      stop_language_search(1);
    } else if (!form_touch() && osk_key(&languageKeyboard, k, languageDraft, sizeof languageDraft) == 2) {
      stop_language_search(1);
    }
    return 1;
  }
#if SB_PRECISE_POINTER_NAV
  if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT)
    pointerScroll = 0;
#endif
  if (form_touch() && k == K_BACK) {
    if (S.zone == 2) {
      back_from_pick();
      return 1;
    }
    if (S.zone == 1) {
      S.zone = 0;
      return 1;
    }
    return 0;
  }
  if (k == K_OK)
    hl_press(S.zone == 0 ? &S.hc : S.zone == 2 ? &S.hp : &S.ho);
  if (S.zone == 2 && ordMode)
    return ord_key(k);
  if (S.zone == 2) {
    const Setting *o = pick_setting();
    if (k == K_UP) {
      if (S.pick > 0)
        S.pick--;
      else
        nudge_start(&S.nudge, k);
    } else if (k == K_DOWN) {
      if (S.pick < o->nopts - 1)
        S.pick++;
      else
        nudge_start(&S.nudge, k);
    } else if (k == K_RIGHT)
      nudge_start(&S.nudge, k);
    else if (k == K_OK) {
      const char *v = o->opts[S.pick].v;
      if (v == allLanguages) {
        languageQuery[0] = 0;
        show_language_choices(1, 0);
        return 1;
      }
      if (v == searchLanguages) {
        start_language_search();
        return 1;
      }
      if (!strcmp(o->k, "prefQuality")) { /* ticks: the page stays; the last tick cannot be taken off */
        qual_toggle(S.pick);
        return 1;
      }
      close_pick();
      set_val(&cats[S.cat].opts[S.idx], v, 0);
      return 1;
    } else if (k == K_LEFT || k == K_BACK) {
      back_from_pick();
      return 1;
    }
    return 1;
  }
  if (S.zone == 0) {
    int c = S.cat;
    if (cats[c].out && (k == K_OK || k == K_RIGHT)) {
      if (k == K_OK)
        ask_logout();
      else
        nudge_start(&S.nudge, k);
      return 1;
    } /* Log out: OK signs out, nothing to open */
    if (k == K_DOWN) {
      if (c < ncat - 1)
        S.cat++;
      else
        nudge_start(&S.nudge, k);
    } else if (k == K_LEFT)
      nudge_start(&S.nudge, k);
    else if (k == K_UP) {
      if (c > 0)
        S.cat--;
      else {
        topnav_focus();
        return 1;
      }
    } else if (k == K_RIGHT || k == K_OK) {
      S.zone = 1;
      S.idx = 0;
    } else if (k == K_BACK)
      return 0;
    if (S.cat != c && !cats[S.cat].out) {
      S.idx = 0;
      show_cat(S.cat, S.cat > c ? 1 : -1);
    } /* on Log out the last settings stay, dimmed */
    return 1;
  }
  Cat *cat = &cats[S.cat];
  Setting *op = S.idx < cat->n ? &cat->opts[S.idx] : NULL;
  if (best_speed_busy()) {
    if (k == K_BACK) {
      best_speed_cancel();
      toast(T("Speed test stopped"), 1800, NULL);
    } else
      nudge_start(&S.nudge, k);
    return 1;
  } /* the test: held on its row, in view, till it lands; Back stops it */
  if (wnBtn) {
    if (cat->opts != supS)
      wnBtn = 0;
    else {
      if (k == K_OK)
        welcome_show_whatsnew();
      else if (k == K_DOWN)
        wnBtn = 0;
      else if (k == K_LEFT || k == K_BACK) {
        wnBtn = 0;
        S.zone = 0;
      } else
        nudge_start(&S.nudge, k);
      return 1;
    }
  }
  if (k == K_UP && S.idx == 0 && cat->opts == supS) {
    wnBtn = 1;
    return 1;
  } /* up from About's first row: What's new */
  if (op && op->off && (k == K_OK || k == K_RIGHT)) {
    nudge_start(&S.nudge, k);
    return 1;
  } /* a greyed row: read, not changed */
  if (op && op->off && k == K_LEFT) {
    S.zone = 0;
    return 1;
  } /* (and Left goes back to the list: it has no values to flick through) */
  if (k == K_DOWN) {
    int j = S.idx + 1;
    if (j < cat->n)
      S.idx = j;
    else
      nudge_start(&S.nudge, k);
  } /* greyed rows can be reached (and read), they just do nothing */
  else if (k == K_UP) {
    int j = S.idx - 1;
    if (j >= 0)
      S.idx = j;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_BACK) {
    S.zone = 0;
    return 1;
  } else if ((k == K_LEFT || k == K_RIGHT) && op && (!strcmp(op->k, "autoBestOrder") || !strcmp(op->k, "prefQuality"))) {
    if (k == K_RIGHT)
      open_pick();
    else
      S.zone = 0;
    return 1;
  } else if ((k == K_LEFT || k == K_RIGHT) && op && op->info) {
    if (k == K_LEFT)
      S.zone = 0;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_RIGHT && op && op->action)
    nudge_start(&S.nudge, k);
  else if ((k == K_LEFT || k == K_RIGHT) && op && !op->action &&
           op->nopts > 0) { /* flick through the values: applied at once */
    if (!strcmp(op->k, "uiLang") || is_track_language(op)) {
      open_pick();
      return 1;
    } /* language preferences use the full picker */
    if (is_switch(op)) {
      set_val(op, k == K_RIGHT ? "true" : "false", 0);
      return 1;
    }
    const char *cur = cur_val(op);
    int ci = 0;
    for (int i = 0; i < op->nopts; i++)
      if (!strcmp(op->opts[i].v, cur))
        ci = i;
    ci = (ci + (k == K_RIGHT ? 1 : -1) + op->nopts) % op->nopts;
    set_val(op, op->opts[ci].v, app_mirror_key(k) == K_RIGHT ? 1 : -1);
    return 1;
  } else if (k == K_LEFT)
    S.zone = 0;
  else if (k == K_OK && op) {
    if (op->info)
      return 1;
    if (op->action) {
      if (!strcmp(op->k, "__coll")) {
        coll_card();
        return 1;
      }
      if (!strcmp(op->k, "__tmdb")) {
        qrcard_show_tmdb(on_tmdb_card, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__recsNow")) {
        recs_refresh();
        toast(T("Getting new picks"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__tmdbKey")) {
        qrcard_show_tmdb(on_tmdb_card, NULL);
        return 1;
      } /* the same card as Settings > Keys (a paste card on a computer, the code on a TV) */
      if (!strcmp(op->k, "__tmdbOff")) {
        tmdb_key_clear();
        relang();
        recs_rows_again();
        toast(T("TMDB key removed"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__tmdbNuvio")) {
        nv_use_tmdb_key();
        relang();
        recs_rows_again();
        toast(T("Getting the key from your Nuvio account\xe2\x80\xa6"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__trakt")) {
        qrcard_show_trakt(on_trakt_card, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__traktOff")) {
        trakt_key_clear();
        relang();
        toast(T("The Trakt id is gone"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__keys")) {
        settings_open_keys();
        return 1;
      }
      if (!strncmp(op->k, "__debridClear_", 14)) {
        const char *id = debrid_drive_id(op->k, "__debridClear_");
        snprintf(debridClearAsk.driveId, sizeof debridClearAsk.driveId, "%s", id ? id : "");
        confirm_show(T("Clear Debrid/TorBox cache?"),
                     T("All persistent Debrid/TorBox ranges stored on this USB drive will be removed. "
                       "Active playback continues, but data may need to be downloaded again."),
                     T("Clear cache"), T("Cancel"), on_debrid_clear_confirmed, &debridClearAsk);
        return 1;
      }
      if (!strcmp(op->k, "__acctswitch"))
        acct_swap();
      else if (!strcmp(op->k, "__acctadd"))
        acct_add();
      else if (!strcmp(op->k, "__sync"))
        sync_now();
      else if (!strcmp(op->k, "__profiles"))
        profiles_open(PF_SWITCH);
      else if (!strcmp(op->k, "__logs"))
        logcard_show();
      else if (!strcmp(op->k, "__guide"))
        welcome_show_guide();
      else if (!strcmp(op->k, "__support")) {
        if (welcome_github_url()[0]) {
          supWant = !supWant;
          tween_to(&supK, (float)supWant, 0.5f, EASE_IN_OUT);
        }
      } /* the other code, turned over */ else if (!strcmp(op->k, "__upd"))
        update_install();
      else if (!strcmp(op->k, "__check"))
        update_check(1);
      else if (!strcmp(op->k, "__logout"))
        ask_logout();
      return 1;
    } /* (only Log out signs out: a row with no action of its own does nothing) */
    if (is_switch(op)) {
      set_val(op, !strcmp(cur_val(op), "true") ? "false" : "true", 0);
      return 1;
    } /* a switch: OK flips it */
    open_pick();
    return 1;
  }
  return 1;
}
static void tick_phone(float dt);
static void tick(float dt) {
  osk_tick(&languageKeyboard, dt);
  if (form_touch())
    tick_phone(dt);
  ab_tick();
  {
    static int ck;
    int c = tmdb_key_check_state();
    if (c != ck) {
      int was = ck;
      ck = c; /* a pasted or Nuvio key checked: say how it went, the row follows */
      if (was == TK_CHECKING)
        toast(c == TK_KEPT  ? T("TMDB key added: getting your picks")
              : c == TK_BAD ? T("TMDB did not accept that key")
                            : T("TMDB did not answer: try again in a moment"),
              2500, NULL);
      recs_rows_again();
      relang();
    }
  } /* (Settings > Keys says where the key comes from) */
  if (usb_serial() != usbSeen) {
    usb_row();
    play_layout();
    S.dirty = 1;
  } /* a drive came or went, or its switch moved */
  if (update_serial() != aboutSeen) {
    for (int i = 0; i < ncat; i++)
      if (cats[i].opts == supS) {
        cats[i].n = about_opts();
        if (S.cat == i && S.idx >= cats[i].n)
          S.idx = cats[i].n - 1;
      }
    S.dirty = 1;
  } /* the update moved on: its rows follow */
  if (S.dirty)
    layout();
  nudge_tick(&S.nudge, dt);
  tween_tick(&S.catsY, dt);
  tween_tick(&S.optsY, dt);
  tween_tick(&S.pickY, dt);
  tween_tick(&S.pkA, dt);
  if (ordMode && (S.idx >= cats[S.cat].n || strcmp(cats[S.cat].opts[S.idx].k, "autoBestOrder"))) {
    ord_drop(); /* its row went (the ranking is no longer Custom): save a lifted row, close */
    ordMode = 0;
    if (S.zone == 2)
      close_pick();
  } else if (ordMode && S.zone != 2 && S.pkA.v < 0.001f) {
    ord_drop();
    ordMode = 0; /* the page has faded out */
  }
  tween_tick(&S.pkX, dt);
  tween_tick(&S.loA, dt);
  hl_tick(&S.hc, dt);
  hl_tick(&S.ho, dt);
  hl_tick(&S.hp, dt);
  for (int i = 0; i < S.optN; i++) {
    tween_tick(&S.ra[i].swK, dt);
    tween_tick(&S.ra[i].swC, dt);
    tween_tick(&S.ra[i].dy, dt);
  }
  {
    int kz = S.zone + (best_speed_busy() ? 10 : 0);
    if (kz != S.keysZone) {
      S.keysZone = kz;
      S.keysAt = app_now();
    }
  } /* each new set of key hints fades in */
  /* the categories scroll only as far as the focus needs; the panel keeps the focused row clear of its bottom edge */
  float cb = S.catY[S.cat] + 64, cy = cb > COLH - 60 ? cb - COLH + 60 : 0;
#if SB_PRECISE_POINTER_NAV
  if (!(pointerScroll & SCROLL_CATEGORIES))
#endif
    tween_to(&S.catsY, -cy, 0.22f, EASE_CSS_EASE);
  hl_to(&S.hc, S.catY[S.cat], 64, 1, S.zone == 0 ? SET_FOCUS : WHITE_A(46));
  tween_to(&S.loA, S.zone == 0 && cats[S.cat].out ? 0.25f : 1, 0.22f, EASE_CSS_EASE);
  int oz = S.zone != 0 && S.cat == S.shown && S.idx < S.optN;
  float oy = 0;
  if (oz) {
    float b = S.optY[S.idx] + S.optH[S.idx];
    if (b > CLH - 72) {
      oy = b - CLH + 72;
      float mx = S.optTot - CLH;
      if (mx < 0)
        mx = 0;
      if (oy > mx)
        oy = mx;
    }
  }
#if SB_PRECISE_POINTER_NAV
  if (pointerScroll & SCROLL_OPTIONS)
    oy = fminf(-S.optsY.v, fmaxf(0, S.optTot - CLH));
#endif
  tween_to(&S.optsY, -oy, 0.22f, EASE_CSS_EASE);
  if (S.zone != 1)
    wnBtn = 0;
  hlIn = oz && S.idx < cats[S.cat].n && cats[S.cat].opts[S.idx].sub ? SUBIN : 0;
  hl_to(&S.ho, oz ? S.optY[S.idx] : 0, oz ? S.optH[S.idx] : 68, oz && !wnBtn,
        oz && S.idx < cats[S.cat].n && cats[S.cat].opts[S.idx].off ? WHITE_A(46) : SET_FOCUS);
  if (S.zone == 2) {
    const Setting *o = pick_setting();
    float height = PKH - (o == &lookS[0] ? LOOK_PICK_H : ordMode ? ORD_HINT_H : 0);
    float pb = S.pick * 72.0f + 68, pt = o->nopts * 72.0f - ROWGAP + 28, py = 0;
    if (pb > height - 72) {
      py = pb - height + 72;
      float mx = pt - height;
      if (mx < 0)
        mx = 0;
      if (py > mx)
        py = mx;
    }
#if SB_PRECISE_POINTER_NAV
    if (!(pointerScroll & SCROLL_CHOICES))
#endif
      tween_to(&S.pickY, -py, 0.22f, EASE_SNAP);
    hl_to(&S.hp, S.pick * 72.0f, 68, 1, SET_FOCUS);
  }
}
/* ---- drawing ---- */
static float stag(int k) {
  return k <= 2 ? 0 : k <= 7 ? (k - 2) * 0.03f : k <= 10 ? 0.18f : 0.21f;
} /* the entrance stagger by child */
static float since(double at) {
  return (float)(app_now() - at);
}
static float MX(float x, float w) {
  return app_rtl() ? SB_W - x - w : x;
} /* mirrored for right-to-left */
static uint32_t hexcol(const char *h) {
  unsigned v = (unsigned)strtoul(h + 1, NULL, 16);
  return 0xff000000u | v;
}
/* Bundled preview artwork, with a Home backdrop as a fallback. */
static const char *demo_art(const char *file) {
  static char b[4][640];
  static int k;
  k = (k + 1) & 3;
  snprintf(b[k], sizeof b[k], "file://%s/guide/%s", plat_asset_dir(), file);
  return b[k];
}
#define PREV_BG demo_art("demo1.bg.webp")
static GLuint prev_backdrop(float w, float h, float *u0, float *v0, float *u1, float *v1) {
  float asp = 0;
  GLuint t = img_get(PREV_BG, 1280, 720, &asp);
  if (!t && img_failed(PREV_BG)) {
    static Item it;
    static int have = -1;
    static double triedAt;
    if (have <= 0 && app_now() - triedAt > 2) {
      char rn[8];
      triedAt = app_now();
      have = board_sample(&it, 1, rn, 0) > 0;
    }
    char b[512];
    if (have > 0 && sb_bg_mid(&it, b, sizeof b)[0])
      t = img_get(b, 1280, 720, &asp);
  }
  if (!t || asp <= 0)
    return 0;
  img_cover_uv(asp, w / h, 0, u0, v0, u1, v1);
  return t;
}
static void prev_frame(float x, float y, float w, float h,
                       float dim) { /* the picture, or the page's own dark when it has none */
  float u0, v0, u1, v1;
  GLuint t = prev_backdrop(w, h, &u0, &v0, &u1, &v1);
  if (t)
    gfx_image(t, x, y, w, h, 18, WHITE_A(255), u0, v0, u1, v1);
  else
    gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
  if (dim > 0)
    gfx_rrect(x, y, w, h, 18, col_alpha(PAGE, dim));
}
/* Subtitles: the demo still, with the line drawn as the player draws it, in the chosen size, colour, edge and
   background. A change settles the line into its new look. */
static unsigned subSig;
static double subAt;
static GfxLayer subLayer;
static void preview_subs(float x, float y, float w, float h) {
  prev_frame(x, y, w, h, 0.25f);
  int px = (int)(34 * SUBSIZE_PCT[subsize_id(store_get("subtitleSize", "2"))] / 100.0f + 0.5f);
  uint32_t col = hexcol(store_get("subsColor", "#ffffff")), ol = hexcol(store_get("subsOutlineColor", "#000000"));
  float bo = (float)atof(store_get("subsBgStyle", "0"));
  int opc = atoi(store_get("subsOpacity", "100"));
  float op = opc >= 50 && opc < 100 ? opc / 100.0f : 1;
  int pos = SUBPOS_PCT[subpos_id(store_get("subsPos", "0"))];
  unsigned sig = (unsigned)px * 2654435761u ^ col ^ (ol << 1) ^ (unsigned)(bo * 1000) ^ (unsigned)opc << 20 ^
                 (unsigned)(pos + 8) << 26;
  if (sig != subSig) {
    if (subSig)
      subAt = app_now();
    subSig = sig;
  }
  gfx_rrect_v(x, y, w, h, 18, BLACK_A(0), BLACK_A(170)); /* the player's shade at the foot */
  const char *line = T("I came back to tell you something.");
  float maxW = w - 80, lh = text_line_height(px) * 1.1f;
  static int cPx, cN;
  static float cW, cMax;
  static unsigned cLg; /* measured once per size and language */
  if (cPx != px || cLg != i18n_gen() || cMax != maxW) {
    cPx = px;
    cLg = i18n_gen();
    cMax = maxW;
    cN = text_wrap_count(line, maxW, 2, px, 600, 0);
    cW = text_width(line, px, 600, 0);
  }
  int n = cN;
  float ty = fmaxf(y + 8.0f, y + h - 24 - h * pos / 100.0f - n * lh); /* (the position, as a share of the picture) */
  float ch =
      subAt > 0 ? ease_apply(EASE_OUT, (float)(app_now() - subAt) / 0.35f) : 1; /* a change: the line settles in */
  gfx_clip_push(x, y, w, h);
  gfx_opacity_push(0.4f + 0.6f * ch);
  gfx_offset_push(0, 8 * (1 - ch));
  /* below 100 % the line is drawn as the player draws it: once into a picture (at the top left, so a scroll of the
     page does not make it again), shown see-through where it goes */
  int lr = op < 1 ? gfx_layer_begin(&subLayer, sig ^ (unsigned)(maxW * 8) ^ (unsigned)n << 28 ^ i18n_gen() * 7919u)
                  : -2; /* -2 full opacity: drawn straight */
  if (lr == -1)
    gfx_opacity_push(op); /* (no offscreen drawing here: a plain fade) */
  float dx = lr == 1 ? -x : 0, dy = lr == 1 ? -(ty - 8) : 0;
  if (lr) {
    if (bo > 0) {
      float tw = cW > maxW ? maxW : cW;
      gfx_rrect(x + dx + w / 2 - tw / 2 - 18, ty + dy - 4, tw + 36, n * lh + 8, 10, BLACK_A((int)(bo * 220)));
    }
    for (int d = 0; d < 8; d++) {
      float an = d * 0.785f, ox = cosf(an) * 2.2f, oy = sinf(an) * 2.2f;
      text_draw_wrapped(line, x + dx + w / 2 + ox, ty + dy + oy, maxW, 2, px, 600, col_alpha(ol, 0.9f), 0, ALIGN_CENTER,
                        lh);
    }
    text_draw_wrapped(line, x + dx + w / 2, ty + dy, maxW, 2, px, 600, col, 0, ALIGN_CENTER, lh);
  }
  if (lr == -1)
    gfx_opacity_pop();
  if (lr >= 0) {
    gfx_offset_push(x, ty - 8);
    gfx_layer_end(&subLayer, op);
    gfx_offset_pop();
  }
  gfx_offset_pop();
  gfx_opacity_pop();
  gfx_clip_pop();
  gfx_ring(x, y, w, h, 18, 1.5f, WHITE_A(40));
}
/* Language: what a TMDB key brings, at a glance. One film as the app shows it without a key (English) and with
   one (the app's language; French shows the idea when the app is in English); every few seconds the right card's
   words sweep from English into the language, an accent line running ahead of them */
static void tmdb_card(float x, float y, float w, float h, const char *tag, const char *ti, const char *ds, int lit,
                      float a) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float pw = 104, ph = 156, px = rtl ? x + w - 16 - pw : x + 16, tx = rtl ? px - 18 : px + pw + 18, tw = w - pw - 50;
  gfx_rrect(x, y, w, h, 16, lit ? RGBA(16, 14, 24, 214) : RGBA(16, 14, 24, 170));
  gfx_ring(x, y, w, h, 16, lit ? 2 : 1, lit ? col_alpha(ACC, 0.85f) : WHITE_A(36));
  const char *pu = demo_art("demo3.poster.webp");
  GLuint pt = img_get_shaped(pu, (int)pw, (int)ph, 10, 0);
  if (!ph_picture(pt, px, y + (h - ph) / 2, pw, ph, 10, WHITE_A(lit ? 255 : 150)))
    ph_box(px, y + (h - ph) / 2, pw, ph, 10);
  float ty = y + 16;
  text_draw(tag, tx, ty, 18, 700, lit ? ACC3 : WHITE_A(150), 1.0f, tw, al);
  ty += text_line_height(18) + 8;
  gfx_opacity_push(a);
  int tn = text_draw_wrapped(ti, tx, ty, tw, 2, 24, 800, WHITE_A(lit ? 255 : 190), -0.3f, al, 29);
  ty += tn * 29 + 2; /* a long title: two lines, the words give one */
  {
    char m[64];
    snprintf(m, sizeof m, "2001 \xc2\xb7 %s", lit ? T("Animation") : "Animation");
    text_draw(m, tx, ty, 20, 600, WHITE_A(lit ? 170 : 120), 0, tw, al);
  }
  ty += text_line_height(20) + 8;
  text_draw_wrapped(ds, tx, ty, tw, tn > 1 ? 2 : 3, 19, 400, WHITE_A(lit ? 215 : 140), 0, al, 25);
  gfx_opacity_pop();
}
static void preview_keys(float x, float y, float w, float h) {
  float u0, v0, u1, v1, t = (float)app_now();
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  {
    float asp = 0;
    GLuint bt = img_get(demo_art("demo3.bg.webp"), 1280, 720, &asp); /* the demo film's own still */
    if (bt && asp > 0) {
      img_cover_uv(asp, w / h, 0, &u0, &v0, &u1, &v1);
      gfx_image(bt, x, y, w, h, 18, WHITE_A(255), u0, v0, u1, v1);
    } else
      gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
    gfx_rrect(x, y, w, h, 18, col_alpha(PAGE, 0.78f));
  }
  const char *EN_T = "Spirited Away",
             *EN_D = "A girl wanders into a world of spirits and must work in a bathhouse to save her parents.";
  int en = !strcmp(i18n_lang(), "en");
  const char *LT = en ? "Le Voyage de Chihiro" : T(EN_T),
             *LD = en ? "Une fillette s\xe2\x80\x99\xc3\xa9gare dans un monde d\xe2\x80\x99"
                        "esprits et doit travailler dans des bains pour sauver ses parents."
                      : T(EN_D);
  float cw = (w - 28 * 2 - 40) / 2, lx = rtl ? x + w - 28 - cw : x + 28, rx = rtl ? x + 28 : x + w - 28 - cw,
        ty = y + 22; /* two halves: TMDB, Trakt */
  for (int k = 0; k < 2; k++) {
    float cx = k ? rx : lx, tx = rtl ? cx + cw : cx;
    const char *nm = k ? "Trakt" : "TMDB";
    float nw = text_width(nm, 18, 700, 1.0f) + 20;
    gfx_rrect(rtl ? tx - nw : tx, ty, nw, 28, 14, k ? acc_a(0.3f) : RGBA(0x0d, 0x25, 0x3f, 220));
    text_draw(nm, rtl ? tx - nw / 2 : tx + nw / 2, ty + 14 - text_line_height(18) / 2.0f, 18, 700,
              k ? ACC3 : RGB(0x1e, 0xd5, 0xa3), 1.0f, 0, ALIGN_CENTER);
    text_draw(T(k ? "Ratings and comments" : "Titles in your language, reviews"), rtl ? tx - nw - 14 : tx + nw + 14,
              ty + 14 - text_line_height(20) / 2.0f, 20, 600, WHITE_A(200), 0, cw - nw - 14, al);
  }
  float by = ty + 28 + 14;
  /* TMDB: the card in English, then the language sweeping in (5 s loop); its review under it */
  float ph = fmodf(t, 5.0f) / 5.0f,
        k = ph < 0.18f   ? 0
            : ph < 0.42f ? ease_apply(EASE_IN_OUT, (ph - 0.18f) / 0.24f)
            : ph < 0.92f ? 1
                         : 1 - ease_apply(EASE_IN_OUT, (ph - 0.92f) / 0.08f),
        ch = 192;
  if (k < 1) {
    gfx_clip_push(rtl ? lx : lx + cw * k, by, cw * (1 - k), ch);
    tmdb_card(lx, by, cw, ch, T("Without a key"), EN_T, EN_D, 0, ph > 0.92f ? 1 - (ph - 0.92f) / 0.08f : 1);
    gfx_clip_pop();
  }
  if (k > 0) {
    gfx_clip_push(rtl ? lx + cw * (1 - k) : lx, by, cw * k, ch);
    tmdb_card(lx, by, cw, ch, T("With your key"), LT, LD, 1, 1);
    gfx_clip_pop();
  }
  if (k > 0.01f && k < 0.99f) {
    float sx = rtl ? lx + cw * (1 - k) : lx + cw * k;
    gfx_rrect(sx - 1.5f, by + 10, 3, ch - 20, 1.5f, ACC);
    gfx_glow_round(sx - 40, by, 80, ch, col_alpha(ACC, 0.5f), lx, by, cw, ch, 16);
  } /* the line running ahead */
  revpanel_draw_comment(lx, by + ch + 12, cw, revpanel_sample(1), 0, revpanel_comment_lines(revpanel_sample(1), cw, 2),
                        1);
  /* Trakt: the score with its spread, a comment; the bars grow in as the loop starts */
  float g = ease_apply(EASE_OUT, fmodf(t, 5.0f) / 0.9f);
  int d[10];
  const int *sd = revpanel_sample_dist();
  for (int i = 0; i < 10; i++)
    d[i] = (int)(sd[i] * (0.05f + 0.95f * g) + 0.5f);
  float sh = revpanel_draw_score(rx, by + 2, cw, 8.2f, "Trakt", 23140, d, 0);
  revpanel_draw_comment(rx, by + sh + 14, cw, revpanel_sample(0), 0, revpanel_comment_lines(revpanel_sample(0), cw, 2),
                        1);
  {
    const char *pv = T("Preview");
    float tw2 = text_width(pv, 16, 700, 1.2f) + 22, tx2 = rtl ? x + 12 : x + w - 12 - tw2;
    gfx_rrect(tx2, y + 8, tw2, 26, 13, BLACK_A(130));
    gfx_ring(tx2, y + 8, tw2, 26, 13, 1, WHITE_A(50));
    text_draw(pv, tx2 + tw2 / 2, y + 21 - text_line_height(16) / 2.0f, 16, 700, WHITE_A(220), 1.2f, 0, ALIGN_CENTER);
  }
  gfx_ring(x, y, w, h, 18, 1.5f, WHITE_A(40));
}
/* A still example of the title-page Play button and the player's progress bar. */
static void preview_look(float x, float y, float w, const char *mode) {
  int rtl = app_rtl(), artwork = !strcmp(mode, "adaptive");
  uint32_t logo = !strcmp(mode, "logo") ? RGB(0xf3, 0xb5, 0x5e) : WHITE_A(255), colors[2];
  uint32_t ink = accent_preview(mode, demo_art("demo1.poster.webp"), logo, colors);
  float half = w / 2, details = rtl ? x + half : x, playback = rtl ? x : x + half;
  prev_frame(x, y, w, LOOK_H, 0.74f);
  gfx_ring(x, y, w, LOOK_H, 18, 1.5f, WHITE_A(40));
  gfx_rect(x + half, y + 18, 1, LOOK_H - 36, WHITE_A(36));
  text_draw(T("Details"), details + half / 2, y + 14, 22, 600, WHITE_A(230), 0, half - 48, ALIGN_CENTER);
  text_draw(T("Playback"), playback + half / 2, y + 14, 22, 600, WHITE_A(230), 0, half - 48, ALIGN_CENTER);

  const char *play = T("Play");
  float pw = fminf(text_width(play, 23, 600, 0) + 66, half * 0.46f);
  float aw = artwork ? 60 : 136, ah = artwork ? 90 : aw * 0.4f, gap = 24;
  float left = details + (half - aw - gap - pw) / 2, cy = y + 93;
  float ax = rtl ? left + pw + gap : left, bx = rtl ? left : left + aw + gap;
  GLuint art = img_get(demo_art(artwork ? "demo1.poster.webp" : "demo1.logo.webp"), (int)aw, (int)ah, NULL);
  if (art)
    gfx_image(art, ax, cy - ah / 2, aw, ah, artwork ? 6 : 0, logo, 0, 0, 1, 1);
  else if (artwork)
    ph_box(ax, cy - ah / 2, aw, ah, 6);
  else
    text_draw("Northern Drift", ax + aw / 2, cy - text_line_height(20) / 2, 20, 700, logo, 0, aw, ALIGN_CENTER);
  gfx_rrect(bx, cy - 24, pw, 48, 24, colors[0]);
  icon_draw("play", rtl ? bx + pw - 40 : bx + 18, cy - 11, 22, ink);
  text_draw(play, rtl ? bx + pw - 49 : bx + 49, cy - text_line_height(23) / 2, 23, 600, ink, 0, pw - 62,
            rtl ? ALIGN_RIGHT : ALIGN_LEFT);

  float start = playback + 36, track = half - 72, progress = track * 0.36f;
  text_draw("12:48", start, y + 67, 19, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
  text_draw("-23:16", start + track, y + 67, 19, 600, WHITE_A(184), 0, 0, ALIGN_RIGHT);
  gfx_rrect(start, y + 103, track, 6, 3, WHITE_A(51));
  gfx_rrect_h(start, y + 103, progress, 6, 3, colors[0], colors[1]);
  gfx_circle(start + progress, y + 106, 7, WHITE_A(255));
}
/* About: the app's icon, name, version and update state, then what the new version brings */
#define AB_ICO 140.0f
static float about_hd(void) {
  float b = text_line_height(46) + 4 + text_line_height(28) + 14 + 16 + text_line_height(26);
  return b > AB_ICO ? b : AB_ICO;
} /* the head: icon and words, centred */
static float about_h(void) {
  static float h;
  static unsigned ser = ~0u;
  static const char *lang;
  if (ser == update_serial() && lang == i18n_lang())
    return h; /* measured once per change, not per frame */
  ser = update_serial();
  lang = i18n_lang();
  int n = update_note_count();
  h = 28 + about_hd() + 28;
  if (n) {
    h += 22 + 20 + text_line_height(26) + 12;
    for (int i = 0; i < n; i++)
      h += text_wrap_count(update_note(i), CLW - 60 - 24, 3, 26, 400, 0) * 34 + 8;
  }
  return h;
}
static void wn_focus(int a, int b) {
  (void)a;
  (void)b;
  S.zone = 1;
  wnBtn = 1;
}
static void wn_act(int a, int b) {
  (void)a;
  (void)b;
  welcome_show_whatsnew();
}
static void preview_about(float x, float y, float w) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float h = about_h();
  const char *av = update_avail();
  int st = update_state();
  gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
  static char icon[1100];
  if (!icon[0])
    snprintf(icon, sizeof icon, "file://%s/icon.png", plat_asset_dir());
  float ix = rtl ? x + w - 30 - AB_ICO : x + 30, asp;
  GLuint t = img_get(icon, 256, 256, &asp);
  if (t)
    gfx_image(t, ix, y + 28 + (about_hd() - AB_ICO) / 2, AB_ICO, AB_ICO, 0, WHITE_A(255), 0, 0, 1, 1);
  const char *stt = av                   ? T1("Version {v} is available", "v", av)
                    : st == UPD_CHECKING ? T("Checking for updates…")
                    : st == UPD_ERROR    ? T("Could not check for updates")
                                         : T("Up to date");
  float sh = 16 + text_line_height(26), bh = text_line_height(46) + 4 + text_line_height(28) + 14 + sh, hd = about_hd(),
        ty = y + 28 + hd / 2 - bh / 2, tx = rtl ? ix - 30 : ix + AB_ICO + 30;
  text_draw("Origin", tx, ty, 46, 800, WHITE_A(255), -0.8f, 0, al);
  ty += text_line_height(46) + 4;
  text_draw(T1("Version {v}", "v", update_current()[0] ? update_current() : "…"), tx, ty, 28, 500, WHITE_A(200), 0, 0,
            al);
  ty += text_line_height(28) + 14;
  float sw = 40 + text_width(stt, 26, 700, 0), sx = rtl ? tx - sw : tx;
  gfx_rrect(sx, ty, sw, sh, sh / 2, av ? ACC : WHITE_A(24));
  text_draw(stt, sx + 20, ty + sh / 2 - text_line_height(26) / 2.0f, 26, 700, av ? ACC_FG : WHITE_A(230), 0, 0,
            ALIGN_LEFT);
  {
    const char *wl = T("What\xe2\x80\x99s new");
    float ww = 40 + 26 + 10 + text_width(wl, 26, 700, 0), wx = rtl ? sx - 14 - ww : sx + sw + 14;
    int f = wnBtn; /* the version's page again */
    if (f) {
      gfx_rrect(wx, ty, ww, sh, sh / 2, ACC);
      gfx_ring_out(wx, ty, ww, sh, sh / 2, 3, acc_a(0.35f));
    } else {
      gfx_rrect(wx, ty, ww, sh, sh / 2, WHITE_A(14));
      gfx_ring(wx, ty, ww, sh, sh / 2, 1, WHITE_A(46));
    }
    icon_draw("g_spark", wx + 18, ty + sh / 2 - 13, 26, f ? ACC_FG : ACC2);
    text_draw(wl, wx + 18 + 26 + 10, ty + sh / 2 - text_line_height(26) / 2.0f, 26, 700, f ? ACC_FG : WHITE_A(240), 0,
              0, ALIGN_LEFT);
    hit_add(wx, ty, ww, sh, wn_focus, wn_act, 0, 0);
  }
  int n = update_note_count();
  if (!n)
    return;
  float ny = y + 28 + about_hd() + 22;
  gfx_rect(x + 30, ny, w - 60, 1, WHITE_A(20));
  ny += 20;
  text_draw(T1("What’s new in {v}", "v", av), rtl ? x + w - 30 : x + 30, ny, 26, 600, WHITE_A(230), 0, w - 60, al);
  ny += text_line_height(26) + 12;
  for (int i = 0; i < n; i++) {
    const char *nt = update_note(i);
    float lw = w - 60 - 24;
    int k = text_wrap_count(nt, lw, 3, 26, 400, 0);
    gfx_circle(rtl ? x + w - 30 - 6 : x + 30 + 6, ny + 17, 3.5f, WHITE_A(140));
    text_draw_wrapped(nt, rtl ? x + w - 30 - 24 : x + 30 + 24, ny + (34 - text_line_height(26)) / 2, lw, 3, 26, 400,
                      WHITE_A(204), 0, al, 34);
    ny += k * 34 + 8;
  }
}
/* a USB notice: Playback, on the USB drive's row (there it is switched on) */
void settings_open_usb(void) {
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == playS) {
      int c = S.cat;
      S.cat = i;
      S.zone = 1;
      S.idx = iUsb;
      if (S.idx >= cats[i].n)
        S.idx = cats[i].n - 1;
      show_cat(i, i >= c ? 1 : -1);
      return;
    }
}
void settings_open_keys(void) {
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == keyS) {
      int c = S.cat;
      S.cat = i;
      S.zone = 1;
      S.idx = 0;
      show_cat(i, i >= c ? 1 : -1);
      return;
    }
}
void settings_open_about(void) {
  for (int i = 0; i < ncat; i++)
    if (cats[i].opts == supS) {
      int c = S.cat;
      S.cat = i;
      S.zone = 1;
      S.idx = 0;
      show_cat(i, i >= c ? 1 : -1);
      return;
    }
}
static void cat_focus(int i, int b) {
  (void)b;
#if !SB_PRECISE_POINTER_NAV
  if (app_scroll_hold()) {
    topnav_leave();
    return;
  }
#endif
  int w = topNav.active;
  topnav_leave();
  if (S.cat != i) {
    int c = S.cat;
    S.cat = i;
    S.idx = 0;
    if (!cats[i].out)
      show_cat(i, i > c ? 1 : -1);
    w = 1;
  }
  if (w || S.zone != 0)
    S.zone = 0;
}
static void opt_focus(int i, int b) {
  (void)b;
  int w = topNav.active;
  topnav_leave();
  if (S.cat != S.shown)
    return;
  if (w || S.zone != 1 || S.idx != i) {
    S.zone = 1;
    S.idx = i;
  }
}
static void pick_focus(int i, int b) {
  (void)b;
  if (ordMode && ordLift >= 0)
    return; /* a lifted row keeps the focus (the pointer only reaches its arrows) */
  if (S.pick != i)
    S.pick = i;
}
#if SB_PRECISE_POINTER_NAV
static void settings_back(int a, int b) {
  (void)a;
  (void)b;
  app_back();
}

static void settings_hover(int i, int pane) {
  (void)i;
  (void)pane;
}

static void settings_click(int i, int pane) {
  if (pane == SCROLL_CATEGORIES)
    cat_focus(i, 0);
  else if (pane == SCROLL_OPTIONS) {
    wnBtn = 0;
    opt_focus(i, 0);
  } else
    pick_focus(i, 0);
  key(K_OK);
}

static float categories_height(void) {
  return S.catY[ncat - 1] + 64 + 60;
}

static float choices_height(const Setting *o) {
  return o->nopts * 72.0f - ROWGAP + 28;
}

#define SCROLLBAR_GUTTER 24.0f

static int over_scroll_pane(float x, float left, float width) {
  return app_rtl() ? x >= left - SCROLLBAR_GUTTER && x < left + width
                   : x >= left && x < left + width + SCROLLBAR_GUTTER;
}

static void draw_scrollbar(float x, float y, float w, float h, float total, float offset) {
  if (total <= h + 0.5f)
    return;
  float track = h - 16;
  float thumb = fmaxf(40, track * h / total);
  float position = fmaxf(0, fminf(1, -offset / (total - h)));
  float barX = app_rtl() ? x - 20 : x + w + 10;
  gfx_rrect(barX, y + 8, 10, track, 5, WHITE_A(38));
  gfx_rrect(barX, y + 8 + (track - thumb) * position, 10, thumb, 5, WHITE_A(180));
}

static void scroll_pane(Tween *offset, unsigned pane, float total, float height, float dy) {
  float limit = fmaxf(0, total - height);
  if (limit == 0)
    return;
  pointerScroll |= pane;
  tween_set(offset, fmaxf(-limit, fminf(0, offset->v + dy * 100)));
}

void settings_pointer_wheel(float x, float y, float dy) {
  if (!dy)
    return;
  float panel = MX(CLX, CLW), categories = MX(WX, CATW);
  if (S.zone == 2) {
    const Setting *o = pick_setting();
    float preview = o == &lookS[0] ? LOOK_PICK_H : ordMode ? ORD_HINT_H : 0;
    if (over_scroll_pane(x, panel, CLW) && y >= PKY + preview && y < PKY + PKH)
      scroll_pane(&S.pickY, SCROLL_CHOICES, choices_height(o), PKH - preview, dy);
  } else if (over_scroll_pane(x, panel, CLW) && y >= CLY && y < CLY + CLH) {
    scroll_pane(&S.optsY, SCROLL_OPTIONS, S.optTot, CLH, dy);
  } else if (over_scroll_pane(x, categories, CATW) && y >= WY && y < WY + COLH) {
    scroll_pane(&S.catsY, SCROLL_CATEGORIES, categories_height(), COLH, dy);
  }
}
#endif

static void pick_outside(int a, int b) {
  (void)a;
  (void)b;
  close_pick();
}
/* text centred on a CSS line box of height L */
static void line(const char *s, float x, float y, float L, int px, int wt, uint32_t c, float tr, float maxW, int al) {
  text_draw(s, x, y + (L - text_line_height(px)) / 2, px, wt, c, tr, maxW, al);
}
/* the edges of a scrolled list fade where there is more to see: the panel's own colour laid over them */
static void edge_fades(float x, float y, float w, float h, int top, int bottom) {
  if (top)
    gfx_rrect_v(x, y, w, 40, 0, RGBA(21, 19, 28, 170), RGBA(21, 19, 28, 0));
  if (bottom)
    gfx_rrect_v(x, y + h - 72, w, 72, 0, RGBA(21, 19, 28, 0), RGBA(21, 19, 28, 170));
}
/* the support row: its words on the start side, larger, and the code to scan on a white tile on the other, always
   there (OK shows it bigger, on a card) */
static void draw_support(const Setting *o, float x, float y, float h, int f, float nx, float ny) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  const char *gh = welcome_github_url();
  tween_tick(&supK, app_dt());
  float Q = (h - 48 - 56 - 10) / 1.06f;
  if (Q > 280)
    Q = 280; /* (no address under it here) */
  float PW = support_w(Q);
  float qx = rtl ? x + 24 : x + CLW - 24 - PW, qy = y + 24, tw = CLW - 48 - PW - 40, L = rtl ? x + CLW - 24 : x + 24;
  x += nx;
  y += ny;
  qx += nx;
  qy += ny;
  L += nx;
  float hd = text_line_height(30) + 10 + 3 * DS_LH + (gh[0] ? 16 + 40 : 0), ty = y + h / 2 - hd / 2;
  icon_draw("g_heart", rtl ? L - 30 : L, ty + 2, 30, f ? ACC_FG : ACC2);
  text_draw(T(o->lb), rtl ? L - 42 : L + 42, ty, 30, 800, f ? ACC_FG : WHITE_A(255), -0.4f, tw - 42, al);
  int nl = text_draw_wrapped(T(o->ds), L, ty + text_line_height(30) + 10, tw, 3, DS_PX, 500,
                             f ? col_alpha(ACC_FG, 0.9f) : WHITE_A(210), 0, al, DS_LH);
  if (gh[0])
    key_hint(L, ty + text_line_height(30) + 10 + nl * DS_LH + 16 + 20, K_OK,
             supWant ? T("Buy me a coffee") : T("Star on GitHub"), f ? ACC_FG : WHITE_A(200), rtl);
  support_glass(0);
  support_draw(qx, qy, Q, gh[0] ? supK.v : 0, f, welcome_support_url(), NULL, gh, NULL);
}
static void draw_row(const Setting *o, int i, float x, float y, float h, int f, float nx, float ny) {
  if (!strcmp(o->k, "__support")) {
    draw_support(o, x, y, h, f, nx, ny);
    return;
  }
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, ar = rtl ? ALIGN_LEFT : ALIGN_RIGHT;
  RowA *r = &S.ra[i];
  float L = rtl ? x + CLW - 24 : x + 24, R = rtl ? x + 24 : x + CLW - 24;
  L += nx;
  R += nx;
  y += ny;
  const RowC *rc = i < MAXROWS ? row_c(o, i) : NULL;
  if (!rc)
    return;
  int busy = rc->busy, sw = is_switch(o) && !busy;
  float rw = rc->rw[f ? 1 : 0], tw = CLW - 48 - rw;
  int logout = !strcmp(o->k, "__logout");
  int light = f && !o->off;
  if (o->off)
    gfx_opacity_push(0.4f);
  uint32_t lc = logout ? (f ? SET_LOGOUT_FOCUS : SET_LOGOUT) : light ? SET_FOCUS_TEXT : SET_LABEL;
  uint32_t dc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_DESC;
  /* the words: changed ones fade in where they stand */
  float tk = since(r->txAt) < 0.3f ? ease_apply(EASE_SNAP, since(r->txAt) / 0.3f) : 1;
  if (tk < 1) {
    gfx_opacity_push(tk);
    gfx_offset_push(0, 5 * (1 - tk));
  }
  if (o->sub) { /* joined to the row above: a thin line down from it that turns in towards the words */
    float d = rtl ? -1 : 1, gx = L + d * 12, ey = y + 16 + 17, rr = 12, top = y - 2, ex = L + d * (SUBIN - 10);
    uint32_t jc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_DESC;
    gfx_rrect(gx - 1, top, 2, ey - rr - top, 1, jc);
    for (int k = 0; k <= 14; k++) {
      float t = k * 1.5708f / 14;
      gfx_circle(gx + d * (rr - rr * cosf(t)), ey - rr + rr * sinf(t), 1, jc);
    } /* the turn */
    gfx_rrect(rtl ? ex : gx + rr, ey - 1, fabsf(ex - (gx + d * rr)), 2, 1, jc);
    L += rtl ? -SUBIN : SUBIN;
    tw -= SUBIN;
  }
  line(o->raw ? o->lb : T(o->lb), L, y + 16, 34, o->sub ? 26 : 30, o->sub ? 500 : 500, lc, -0.2f, tw, al);
  if (o->ds[0] && keep_ds(o)) {
    text_draw_wrapped(o->raw ? o->ds : T(o->ds), L, y + 16 + 34 + 4 + (DS_LH - text_line_height(DS_PX)) / 2, tw, 3,
                      DS_PX, 400, dc, 0, al, DS_LH);
  }
  if (tk < 1) {
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  if (busy) { /* testing: the speed so far, large, counting as it comes, and a ring filling over the ~7.6 s with a
                 bright head */
    static float shown;
    float live = (float)best_speed_live(), k = clampf((float)best_speed_since() / 7.6f, 0, 1);
    if (live <= 0)
      shown = 0;
    else
      shown += (live - shown) * fminf(1, app_dt() * 5);
    uint32_t ac = f ? ACC_FG : ACC3, dim = f ? col_alpha(ACC_FG, 0.25f) : WHITE_A(36);
    float r = 22, cx = rtl ? R + r : R - r, cy = y + h / 2;
    for (int d = 0; d < 48; d++) {
      float an = -1.5708f + d * 6.2832f / 48;
      gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 2.2f, dim);
    } /* the track */
    float ke = ease_apply(EASE_IN_OUT, k);
    int nd = (int)(ke * 96);
    for (int d = 0; d <= nd; d++) {
      float an = -1.5708f + d * 6.2832f / 96;
      gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 2.6f, ac);
    }
    {
      float an = -1.5708f + ke * 6.2832f, pu = 0.5f + 0.5f * sinf((float)app_now() * 7);
      gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 4.5f + 1.5f * pu, ac);
    } /* its head, breathing */
    float ux = rtl ? cx + r + 18 : cx - r - 18;
    const char *un = T("Mbps");
    float uw = text_width(un, 22, 600, 0);
    text_draw(un, ux, cy + 4, 22, 600, f ? col_alpha(ACC_FG, 0.75f) : WHITE_A(160), 0, 0,
              rtl ? ALIGN_LEFT : ALIGN_RIGHT);
    char nb[16];
    if (shown > 0)
      snprintf(nb, sizeof nb, shown < 10 ? "%.1f" : "%.0f", shown);
    else
      snprintf(nb, sizeof nb, "%s",
               (int)(app_now() * 3) % 3 == 0   ? "\xc2\xb7"
               : (int)(app_now() * 3) % 3 == 1 ? "\xc2\xb7\xc2\xb7"
                                               : "\xc2\xb7\xc2\xb7\xc2\xb7");
    float nx2 = rtl ? ux + uw + 8 : ux - uw - 8;
    text_draw(nb, nx2, cy - text_line_height(44) / 2 - 2, 44, 800, f ? ACC_FG : WHITE_A(255), -0.5f, 0,
              rtl ? ALIGN_LEFT : ALIGN_RIGHT);
  } else if (sw) {
    float sx = rtl ? R : R - 64, sy = y + h / 2 - 18, kk = r->swK.v,
          kc = r->swC.v;
    uint32_t trackOff = light ? BLACK_A(46) : WHITE_A(46), trackOn = light ? SET_FOCUS_TEXT : SET_CURRENT;
    uint32_t knobOff = light ? SET_CURRENT : SET_ICON, knobOn = light ? SET_CURRENT : SET_FOCUS_TEXT;
    uint32_t track = col_mix(trackOff, trackOn, kc), knob = col_mix(knobOff, knobOn, kc);
    gfx_rrect(sx, sy, 64, 36, 18, track);
    gfx_circle(sx + 18 + 28 * kk, sy + 18, 14, knob);
  } else if (!o->action && !o->info) { /* the value; one changed with Left / Right slides in from that side */
    const char *vt = rc->vt;
    float vy = y + h / 2 - 17, ve = since(r->vAt);
    float aw = rc->aw, bw = f ? rc->bw : 0, vw = rc->vw;
    uint32_t vc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_VALUE, cc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_VALUE;
    if (!o->off)
      line(" \xe2\x80\xba", R, vy, 34, 26, 600, cc, 0, 0, ar);
    float vx = rtl ? R + aw : R - aw;
    float va = 1, vd = 0;
    if (r->vDir && ve < 0.18f) {
      float e = ease_apply(EASE_SNAP, ve / 0.18f);
      va = e;
      vd = 16 * r->vDir * (1 - e) * (rtl ? -1 : 1);
    } else if (!r->vDir && ve < 0.2f)
      va = ease_apply(EASE_CSS_EASE, ve / 0.2f);
    if (va < 1)
      gfx_opacity_push(va);
    line(vt, vx + vd, vy, 34, 26, 600, vc, 0, 0, ar);
    if (va < 1)
      gfx_opacity_pop();
    if (light)
      line("\xe2\x80\xb9 ", rtl ? vx + vw : vx - vw, vy, 34, 26, 600, cc, 0, 0, ar);
    (void)bw;
  }
  if (o->off)
    gfx_opacity_pop();
}

/* ---- a phone (core/form.h): the categories as a list, a tap opens one, its settings as rows (a switch flips where it
   is, a choice opens its list, an action runs), Back steps out. The rows are the TV's own (build(), set_val(), and
   key() applies them: a tap points the TV's selection at the row and presses OK) ---- */
static int phLevel = -1;
static void ph_cat(int i, int b) {
  (void)b;
  if (i < 0 || i >= ncat)
    return;
  if (cats[i].out) {
    ask_logout();
    return;
  }
  S.cat = i;
  S.zone = 1;
  S.idx = 0;
  show_cat(i, 1);
  scroller_set(&phS[1], 0);
}
static void ph_row(int j, int b) {
  (void)b;
  Cat *c = &cats[S.cat];
  if (j < 0 || j >= c->n)
    return;
  Setting *o = &c->opts[j];
  if (o->off || o->info)
    return;
  S.zone = 1;
  S.idx = j;
  key(K_OK);
  if (S.zone == 2)
    scroller_set(&phS[2], 0);
}
static void ph_pick(int j, int b) {
  (void)b;
  if (S.zone != 2)
    return;
  S.pick = j;
  key(K_OK);
}
static void ph_back(int a, int b) {
  (void)a;
  (void)b;
  app_back();
}
static void ph_head(const char *t, int back) {
  float top = phone_content_top();
  gfx_rect(0, 0, SB_W, top + PH_TOPBAR, PAGE);
  gfx_rect(0, top + PH_TOPBAR - 1, SB_W, 1, WHITE_A(14));
  hit_shield(0, top, SB_W, PH_TOPBAR);
  float x = PH_M;
  if (back) {
    int pr = touch_pressed(NULL, ph_back, 0, 0);
    gfx_circle(PH_M + 18, top + PH_TOPBAR / 2, 18, pr ? WHITE_A(60) : WHITE_A(0));
    icon_draw("ph_back", PH_M + 6, top + PH_TOPBAR / 2 - 12, 24, PH_TXT);
    hit_act(0, top, 64, PH_TOPBAR, ph_back, 0, 0);
    x = 60;
  }
  text_draw(t, x, top + PH_TOPBAR / 2 - text_line_height(back ? 19 : 22) / 2.0f, back ? 19 : 22, 800, PH_TXT, -0.3f,
            SB_W - x - PH_M, ALIGN_LEFT);
}
static void ph_switch(float x, float cy, int on) {
  gfx_rrect(x, cy - 14, 48, 28, 14, on ? SET_CURRENT : WHITE_A(46));
  gfx_circle(on ? x + 34 : x + 14, cy, 11, on ? SET_FOCUS_TEXT : SET_ICON);
}
static void draw_phone(void) {
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  int lv = S.zone == 2 ? 2 : S.zone == 1 ? 1 : 0;
  if (lv != phLevel) {
    phLevel = lv;
  }
  float top = phone_content_top() + PH_TOPBAR, bottom = phone_bottom(), W = SB_W - 2 * PH_M;
  Scroller *sc = &phS[lv];
  touch_region(0, top, SB_W, bottom - top, NULL, sc);
  gfx_clip_push(0, top, SB_W, bottom - top);
  float y = top + 8 - sc->off;
  if (lv == 0) {
    if (S.acct[0]) {
      text_draw(S.acct, PH_M, y + 4, PH_TX_SMALL + 1, 600, PH_TXT2, 0, W, ALIGN_LEFT);
      y += 32;
    }
    for (int i = 0; i < ncat; i++) {
      const Cat *c = &cats[i];
      float h = c->ds && *c->ds ? 64 : 52;
      int pr = touch_pressed(NULL, ph_cat, i, 0);
      if (pr)
        gfx_rrect(PH_M - 8, y, W + 16, h, 10, WHITE_A(18));
      if (c->ic)
        icon_draw(c->ic, PH_M, y + h / 2 - 12, 24, c->out ? RGB(0xff, 0x8a, 0x8a) : PH_TXT2);
      float tx = PH_M + 40;
      text_draw(T(c->lb), tx, y + (h > 52 ? 11 : h / 2 - text_line_height(PH_TX_BODY + 2) / 2.0f), PH_TX_BODY + 2, 600,
                c->out ? RGB(0xff, 0x8a, 0x8a) : PH_TXT, 0, W - 60, ALIGN_LEFT);
      if (h > 52)
        text_draw(T(c->ds), tx, y + 35, PH_TX_SMALL, 500, PH_TXT2, 0, W - 60, ALIGN_LEFT);
      if (!c->out)
        icon_draw_rot("ph_back", PH_M + W - 14, y + h / 2 - 9, 18, WHITE_A(70), 180); /* (turned: pointing on) */
      hit_act(PH_M - 8, y, W + 16, h, ph_cat, i, 0);
      y += h;
    }
  } else if (lv == 1) {
    Cat *c = &cats[S.cat];
    for (int j = 0; j < c->n; j++) {
      Setting *o = &c->opts[j];
      const char *lb = o->raw ? o->lb : T(o->lb), *ds = o->ds[0] ? (o->raw ? o->ds : T(o->ds)) : NULL;
      int sw = is_switch(o);
      char vb[160];
      const char *v = !sw && !o->action && (o->nopts || o->info) ? val_text(o, vb, sizeof vb) : NULL;
      float rw = sw  ? 60
                 : v ? (text_width(v, PH_TX_SMALL + 1, 600, 0) > W * 0.4f ? W * 0.4f
                                                                          : text_width(v, PH_TX_SMALL + 1, 600, 0)) +
                           12
                     : 0;
      int dl = ds ? text_wrap_count(ds, W - rw - 8, 3, PH_TX_SMALL, 400, 0) : 0;
      float h = 22 + 20 + (dl ? 4 + dl * 17 : 0);
      if (h < 56)
        h = 56;
      if (y + h > top && y < bottom) {
        int pr = touch_pressed(NULL, ph_row, j, 0);
        if (pr)
          gfx_rrect(PH_M - 8, y, W + 16, h, 10, WHITE_A(18));
        if (o->off)
          gfx_opacity_push(0.4f);
        text_draw(lb, PH_M, y + 11, PH_TX_BODY + 1, 600, PH_TXT, 0, W - rw - 8, ALIGN_LEFT);
        if (dl)
          text_draw_wrapped(ds, PH_M, y + 34, W - rw - 8, 3, PH_TX_SMALL, 400, PH_TXT2, 0, ALIGN_LEFT, 17);
        if (sw)
          ph_switch(PH_M + W - 48, y + h / 2, !strcmp(cur_val(o), "true"));
        else if (v)
          text_draw(v, PH_M + W, y + h / 2 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 600,
                    SET_VALUE, 0, W * 0.4f, ALIGN_RIGHT);
        if (o->off)
          gfx_opacity_pop();
        gfx_rect(PH_M, y + h - 1, W, 1, WHITE_A(10));
        hit_act(PH_M - 8, y, W + 16, h, ph_row, j, 0);
      }
      y += h;
    }
  } else {
    const Setting *o = pick_setting();
    const char *cur = cur_val(o);
    if (ordMode) {
      int hl = text_wrap_count(ord_hint(), W, 3, PH_TX_SMALL, 400, 0);
      text_draw_wrapped(ord_hint(), PH_M, y + 6, W, 3, PH_TX_SMALL, 400, PH_TXT2, 0, ALIGN_LEFT, 17);
      y += 12 + hl * 17 + 8;
    }
    for (int j = 0; j < o->nopts; j++) {
      float h = 52;
      if (y + h < top || y > bottom) {
        y += h;
        continue;
      }
      int on = choice_selected(o, j, cur), pr = touch_pressed(NULL, ph_pick, j, 0);
      if (pr)
        gfx_rrect(PH_M - 8, y, W + 16, h, 10, WHITE_A(18));
      char ob[160];
      const char *lb = ordMode ? ord_label(j, ob, sizeof ob)
                       : !strcmp(o->k, "uiLang") ? i18n_lang_name(o->opts[j].v) : T(o->opts[j].lb);
      text_draw(lb, PH_M, y + h / 2 - text_line_height(PH_TX_BODY + 1) / 2.0f, PH_TX_BODY + 1, on ? 700 : 500,
                on ? PH_TXT : PH_TXT2, 0, W - (ordMode && on ? 100 : 40), ALIGN_LEFT);
      hit_act(PH_M - 8, y, W + 16, h, ph_pick, j, 0);
      if (ordMode && on) { /* lifted: the arrows move it */
        gfx_rrect(PH_M - 8, y, W + 16, h, 10, WHITE_A(30));
        icon_draw("k_up", PH_M + W - 80, y + h / 2 - 12, 24, j > 0 ? SET_CURRENT : WHITE_A(70));
        icon_draw("k_down", PH_M + W - 36, y + h / 2 - 12, 24, j < 5 ? SET_CURRENT : WHITE_A(70));
        hit_act(PH_M + W - 92, y, 48, h, ord_arrow, -1, 0);
        hit_act(PH_M + W - 48, y, 56, h, ord_arrow, 1, 0);
      } else if (on)
        icon_draw("check", PH_M + W - 22, y + h / 2 - 11, 22, SET_CURRENT);
      y += h;
    }
  }
  gfx_clip_pop();
  scroller_limits(sc, 0, y + sc->off - top + 24 - (bottom - top));
  ph_head(lv == 0   ? T("Settings")
          : lv == 1 ? T(cats[S.cat].lb)
                    : (cats[S.cat].opts[S.idx].raw ? cats[S.cat].opts[S.idx].lb : T(cats[S.cat].opts[S.idx].lb)),
          lv > 0 || SCR == SCR_SET);
}
static void tick_phone(float dt) {
  for (int i = 0; i < 3; i++)
    scroller_tick(&phS[i], dt);
}
static void language_search_button(int apply, int unused) {
  (void)unused;
  stop_language_search(apply);
}
static void draw_language_search(void) {
  int phone = form_touch();
  float width = phone ? SB_W - 32 : 880;
  float x = (SB_W - width) / 2;
  float y = phone ? phone_content_top() + 16 : (SB_H - osk_height() - 180) / 2;
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  line(T(searchLanguages), x, y, 56, phone ? 22 : 38, 700, SET_CURRENT, 0, width, ALIGN_LEFT);
  gfx_rrect(x, y + 62, width, 56, 12, WHITE_A(26));
  line(languageDraft[0] ? languageDraft : T("Language name or code"), x + 16, y + 62, 56, phone ? 17 : 26,
       500, languageDraft[0] ? SET_CURRENT : SET_VALUE, 0, width - 32, ALIGN_LEFT);
  if (phone) {
    line(T("Cancel"), x, y + 130, 48, 17, 600, SET_CURRENT, 0, width / 2, ALIGN_LEFT);
    hit_act(x, y + 130, width / 2, 48, language_search_button, 0, 0);
    line(T("Search"), x + width, y + 130, 48, 17, 600, SET_CURRENT, 0, width / 2, ALIGN_RIGHT);
    hit_act(x + width / 2, y + 130, width / 2, 48, language_search_button, 1, 0);
  } else
    osk_draw(&languageKeyboard, (SB_W - 832) / 2, y + 142, 832);
}
static void draw(void) {
  if (languageEditing) {
    draw_language_search();
    return;
  }
  if (form_touch()) {
    draw_phone();
    return;
  }
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  double now = app_now();
  /* the entrance: the pieces rise in once the screen is up (the panel itself stays) */
  float et = (float)(now - S.enterAt), fa = et < 0.42f ? ease_apply(EASE_CSS_EASE, et / 0.42f) : 1, fy = 22 * (1 - fa);
  /* ---- the categories ---- */
  float cx = MX(WX, CATW);
  gfx_offset_push(0, fy);
  gfx_clip_push(cx, WY, CATW, COLH);
  gfx_opacity_push(fa);
  gfx_offset_push(0, WY + S.catsY.v);
  hl_draw(&S.hc, cx, CATW, 0);
  for (int i = 0; i < ncat; i++) {
    const Cat *c = &cats[i];
    if (S.grpY[i] >= 0) {
      float d = et - stag(S.grpK[i]), e = d < 0.3f ? ease_apply(EASE_SNAP, d / 0.3f) : 1;
      if (e > 0.001f) {
        gfx_opacity_push(e);
        if (S.gap[i])
          gfx_rect(cx + 20, S.grpY[i] + 10 * (1 - e), CATW - 40, 1, WHITE_A(26));
        else
          line(T(c->g), rtl ? cx + CATW - 20 : cx + 20, S.grpY[i] + 10 * (1 - e), 28, 22, 600, SET_GROUP, 0,
               CATW - 40, al);
        gfx_opacity_pop();
      }
    }
    float d = et - stag(S.catK[i]), e = d < 0.3f ? ease_apply(EASE_SNAP, d / 0.3f) : 1;
    if (e <= 0.001f)
      continue;
    int f = S.zone == 0 && i == S.cat, cur = i == S.cat && !f;
    float y = S.catY[i] + 10 * (1 - e), nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    if (S.zone != 2)
#if SB_PRECISE_POINTER_NAV
      hit_add(cx, S.catY[i], CATW, 64, settings_hover, settings_click, i, SCROLL_CATEGORIES);
#else
      hit_add(cx, S.catY[i], CATW, 64, cat_focus, NULL, i, 0);
#endif
#if SB_PRECISE_POINTER_NAV
    if (S.zone != 2 && i != S.cat && app_ptr_hovers(settings_hover, i))
      gfx_rrect(cx, S.catY[i], CATW, 64, 18, WHITE_A(16)); /* under the pointer: a faint glass, the click opens it */
#endif
    uint32_t tc = c->out ? (f ? SET_LOGOUT_FOCUS : SET_LOGOUT) : f ? SET_FOCUS_TEXT : cur ? SET_CURRENT : SET_CATEGORY;
    uint32_t ic = c->out ? tc : f ? SET_FOCUS_TEXT : cur ? SET_CURRENT : SET_ICON;
    gfx_opacity_push(e);
    icon_draw(c->ic, (rtl ? cx + CATW - 20 - 30 : cx + 20) + nx, y + 17 + ny, 30, ic);
    line(T(c->lb), (rtl ? cx + CATW - 70 : cx + 70) + nx, y + ny, 64, 30, 500, tc, -0.2f,
         CATW - 90 - (c->opts == supS && update_avail() ? 30 : 0), al);
    if (c->opts == supS && update_avail())
      gfx_circle((rtl ? cx + 22 + 5 : cx + CATW - 22 - 5) + nx, y + 32 + ny, 5, SET_CURRENT); /* an update is waiting */
    gfx_opacity_pop();
  }
  gfx_offset_pop();
  gfx_clip_pop();
#if SB_PRECISE_POINTER_NAV
  if (S.zone != 2)
    draw_scrollbar(cx, WY, CATW, COLH, categories_height(), S.catsY.v);
#endif
  gfx_opacity_pop();
  gfx_offset_pop();
  /* ---- the panel: the rows sit directly on the page ---- */
  float px = MX(PNX, PNW), clx = MX(CLX, CLW);
  float oa = fa * S.loA.v * (1 - S.pkA.v), ox = -56 * S.pkX.v * (rtl ? -1 : 1);
  if (oa > 0.001f) {
    const Cat *c = &cats[S.shown];
    int inZ = S.zone != 0 && S.cat == S.shown;
    gfx_offset_push(ox, fy);
    gfx_clip_push(clx, CLY, CLW, CLH);
    gfx_opacity_push(oa);
    gfx_offset_push(0, CLY + S.optsY.v);
    {
      float in = S.ho.in.v;
      hl_draw(&S.ho, app_rtl() ? clx : clx + in, CLW - in, 0);
    }
    float ot = since(S.optsAt), oe = ot < 0.24f ? ease_apply(EASE_SNAP, ot / 0.24f)
                                                : 1; /* the settings come in from the side the focus moved to */
    if (oe < 1) {
      gfx_opacity_push(oe);
      gfx_offset_push(0, 14 * S.optsDir * (1 - oe));
    }
    line(T(c->lb), rtl ? clx + CLW - 24 : clx + 24, 0, HEADH, 40, 700, SET_CURRENT, -0.5f, CLW - 48, al);
    float y = HEADH + 18;
    if (c->prev) {
      if (!strcmp(c->prev, "about"))
        preview_about(clx, y, CLW);
      else if (!strcmp(c->prev, "subs"))
        preview_subs(clx, y, CLW, 210);
      else if (!strcmp(c->prev, "keys"))
        preview_keys(clx, y, CLW, KEYS_H);
      else
        preview_look(clx, y, CLW, cur_val(&lookS[0]));
    }
    float vis0 = -S.optsY.v - 120, vis1 = -S.optsY.v + CLH + 20;
    for (int i = 0; i < S.optN; i++) {
      if (S.optY[i] + S.optH[i] < vis0 || S.optY[i] > vis1)
        continue; /* only what can be seen */
      float ry = S.optY[i] + S.ra[i].dy.v;
      int f = inZ && i == S.idx;
      if (S.zone != 2 && S.cat == S.shown)
#if SB_PRECISE_POINTER_NAV
        hit_act(clx, ry, CLW, S.optH[i], settings_click, i, SCROLL_OPTIONS);
#else
        hit_add(clx, ry, CLW, S.optH[i], opt_focus, NULL, i, 0);
#endif
      float nx = f && S.zone == 1 ? nudge_x(&S.nudge) : 0, ny = f && S.zone == 1 ? nudge_y(&S.nudge) : 0;
      draw_row(&c->opts[i], i, clx, ry, S.optH[i], f, nx, ny);
    }
    if (oe < 1) {
      gfx_offset_pop();
      gfx_opacity_pop();
    }
    gfx_offset_pop();
    edge_fades(clx, CLY, CLW, CLH, S.optsY.v<-0.5f, S.optTot + S.optsY.v> CLH + 2);
    gfx_clip_pop();
#if SB_PRECISE_POINTER_NAV
    draw_scrollbar(clx, CLY, CLW, CLH, S.optTot, S.optsY.v);
#endif
    gfx_opacity_pop();
    gfx_offset_pop();
  }
  /* ---- the choices of one setting: drilled into, in the panel's place ---- */
  if (S.pkA.v > 0.001f && S.idx < cats[S.cat].n) {
    const Setting *o = pick_setting();
    float previewH = o == &lookS[0] ? LOOK_PICK_H : ordMode ? ORD_HINT_H : 0, listY = PKY + previewH, listH = PKH - previewH;
    float a = S.pkA.v, dx = 56 * (1 - S.pkX.v) * (rtl ? -1 : 1);
    if (S.zone == 2) {
      hit_act(0, 0, SB_W, SB_H, pick_outside, 0, 0);
      hit_shield(px, WY, PNW, COLH);
    }
    gfx_opacity_push(a * fa);
    gfx_offset_push(dx, 0);
    line(o->raw ? o->lb : T(o->lb), rtl ? clx + CLW - 24 : clx + 24, CLY, HEADH, 40, 700, SET_CURRENT, -0.5f, CLW - 48,
         al);
    const char *cur = cur_val(o);
    if (o == &lookS[0])
      preview_look(clx, PKY, CLW, S.pick >= 0 ? o->opts[S.pick].v : cur);
    else if (ordMode)
      text_draw_wrapped(ord_hint(), rtl ? clx + CLW - 24 : clx + 24, PKY + 4, CLW - 48, 2, DS_PX, 400, SET_DESC, 0, al,
                        DS_LH);
    gfx_clip_push(clx, listY, CLW, listH);
    gfx_offset_push(0, listY + S.pickY.v);
    hl_draw(&S.hp, clx, CLW, 0);
    float pt = since(S.pickAt);
    for (int j = 0; j < o->nopts; j++) {
      float y = j * 72.0f;
      if (y + 68 < -S.pickY.v - 10 || y > -S.pickY.v + listH + 10)
        continue;
      float d = pt - stag(j + 2), e = d < 0.26f ? ease_apply(EASE_SNAP, d / 0.26f) : 1;
      if (e <= 0.001f)
        continue; /* each opening: they come in from the right, one after another */
      int f = j == S.pick, on = choice_selected(o, j, cur);
      float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0, ex = 18 * (1 - e) * (rtl ? -1 : 1);
      if (S.zone == 2)
#if SB_PRECISE_POINTER_NAV
        hit_act(clx, y, CLW, 68, settings_click, j, SCROLL_CHOICES);
#else
        hit_add(clx, y, CLW, 68, pick_focus, NULL, j, 0);
#endif
      gfx_opacity_push(e);
      char ob[160];
      const char *lb = ordMode ? ord_label(j, ob, sizeof ob) : !strcmp(o->k, "uiLang") ? o->opts[j].lb : T(o->opts[j].lb);
      line(lb, (rtl ? clx + CLW - 24 : clx + 24) + nx + ex, y + ny, 68, 30, on ? 600 : 500,
           f    ? col_alpha(SET_FOCUS_TEXT, 0.7f)
           : on ? SET_CURRENT
                : SET_VALUE,
           0, CLW - 48 - (ordMode && on ? 120 : 40), al);
      if (ordMode && on) { /* lifted: the arrows (a pointer taps them) show where it can go */
        uint32_t ac = f ? SET_FOCUS_TEXT : SET_CURRENT;
        float ax = rtl ? clx + 24 : clx + CLW - 24 - 84;
        icon_draw("k_up", ax + nx, y + 20 + ny, 28, j > 0 ? ac : col_alpha(ac, 0.3f));
        icon_draw("k_down", ax + 44 + nx, y + 20 + ny, 28, j < 5 ? ac : col_alpha(ac, 0.3f));
        hit_act(ax - 8, y, 52, 68, ord_arrow, -1, 0);
        hit_act(ax + 36, y, 52, 68, ord_arrow, 1, 0);
      } else if (on)
        icon_draw("check", (rtl ? clx + 24 + 2 : clx + CLW - 24 - 2 - 28) + nx + ex, y + 20 + ny, 28,
                  SET_CURRENT);
      gfx_opacity_pop();
    }
    gfx_offset_pop();
    edge_fades(clx, listY, CLW, listH, S.pickY.v<-0.5f, o->nopts * 72.0f - ROWGAP + 28 + S.pickY.v> listH + 2);
    gfx_clip_pop();
#if SB_PRECISE_POINTER_NAV
    draw_scrollbar(clx, listY, CLW, listH, choices_height(o), S.pickY.v);
#endif
    gfx_offset_pop();
    gfx_opacity_pop();
  }
#if SB_PRECISE_POINTER_NAV
  const char *back = best_speed_busy() ? T("Stop the test") : T("Back");
  float width = text_width(back, 25, 600, 0) + 82;
  float x = MX(WX, width), y = WY - 63;
  int hovered = app_ptr_over(x, y, width, 54);
  gfx_rrect(x, y, width, 54, 14, WHITE_A(hovered ? 38 : 20));
  icon_draw(rtl ? "k_right" : "k_left", rtl ? x + width - 45 : x + 17, y + 15, 24, WHITE_A(235));
  line(back, rtl ? x + width - 55 : x + 55, y, 54, 25, 600, WHITE_A(250), 0, width - 70, al);
  hit_act(x, y, width, 54, settings_back, 0, 0);
#else
  /* ---- the key hints: each new set fades in ---- */
  {
    struct {
      int k, k2;
      const char *l;
    } ks[3];
    int n = 0; /* the remote's keys, as everywhere */
    if (S.zone == 0) {
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = T("Open");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T("Leave settings");
    } else if (S.zone == 1 && best_speed_busy()) {
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T("Stop the test");
    } else if (S.zone == 1) {
      ks[n].k = K_LEFT;
      ks[n].k2 = K_RIGHT;
      ks[n++].l = T("Change");
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = T("All choices");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T("Go to the categories");
    } else if (ordMode) {
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = ordLift >= 0 ? T("Drop here") : T("Pick up");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = ordLift >= 0 ? T("Drop here") : T("Back");
    } else {
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = T("Confirm");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T("Cancel");
    }
    float kt = since(S.keysAt), ka = kt < 0.2f ? ease_apply(EASE_CSS_EASE, kt / 0.2f) : 1;
    gfx_opacity_push(fa * ka);
    gfx_offset_push(0, fy);
    float x = rtl ? SB_W - WX - 20 : WX + 20, cy = (form_touch() ? phone_bottom() : SB_H) - 44 - 20;
    for (int i = 0; i < n; i++) {
      if (ks[i].k2)
        x += (rtl ? -1 : 1) * (key_hint(x, cy, ks[i].k, NULL, WHITE_A(220), rtl) + 8);
      x += (rtl ? -1 : 1) * (key_hint(x, cy, ks[i].k2 ? ks[i].k2 : ks[i].k, ks[i].l, WHITE_A(220), rtl) + 40);
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
#endif
}
Screen setScreen = { enter, leave, key, tick, draw, NULL, NULL, NULL };
