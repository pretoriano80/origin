/* Settings: one grid 1600 wide, the categories as plain rows on the left (grouped by task, Log out on its own at
   the end), the focused category's settings on a see-through panel beside them; one accent highlight glides from
   row to row; switches flip with OK, choices drill in (the settings slide out to the left, the choices come in
   from the right); the accent blobs drift behind (app.c, shared with Search); a key-hint bar at the bottom. */
#include "core/colrows.h"
#include "core/colstore.h"
#include "core/partyapp.h"
#include "core/a11y.h"
#include "core/seekpreview.h"
#include "core/services.h"
#include "core/subedge.h"
#include "core/subpos.h"
#include "core/subsize.h"
#include "screens/search.h"
#include "screens/settings.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#ifndef SB_PRECISE_POINTER_NAV
#define SB_PRECISE_POINTER_NAV 0
#endif
#include "screens/board.h"
#include "platform/plat.h"
#include "ui/img_policy.h"
#if SB_MATCH_RATE
#include "platform/tvos/displayrate.h"
#endif
#include "core/keys.h"
#include "core/i18n.h"
#include "core/bgtrailer.h"
#include "core/discord.h"
#include "core/store.h"
#if SB_WATCH_NEXT
#include "core/watchnext.h"
#endif
#include "core/lanstream.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/video.h"
#include "core/json.h"
#include "core/addons.h"
#include "core/best.h"
#include "core/subs.h"
#include "ui/glass.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/subfont.h"
#include "ui/sysfont.h"
#include <strings.h>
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
#include "core/usenet.h"
#include "core/nntp.h"
#include "core/trakt.h"
#include "core/history.h"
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
#define SUBS_H 210.0f
#define SUBIN 52.0f /* a sub-setting: set in under the one it belongs to */
#define ORD_HINT_H 64.0f /* the advanced ranking's page: its hint line above the rows */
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
#include "core/prof.h"
#include "core/stprof.h"
#include "screens/profiles.h"
#include "core/sync.h"
#include "core/torbox.h"
#include "core/wetrakr.h"
#include "core/debuglog.h"
#include "core/setbackup.h"
#include "core/findtext.h"
#include "screens/setmap.h"

typedef struct {
  const char *v, *lb;
} Opt;
typedef struct {
  char k[328]; /* (an addon's switch: a prefix and OWN_KEY_MAX) */
  char lb[96], ds[320];
  const Opt *opts;
  int nopts;
  const char *d;
  int action, info, raw, off, sub;
  const char *nlb; /* its name on the page it is shown on (setmap.c), NULL: lb */
  short pg, at, say; /* that page, 1 on, 0 while not placed; its place there; its explanation is shown */
  Opt dyn[40];
  char dynS[40][64];
} Setting; /* off: greyed, not selectable */
typedef struct {
  Setting *o; /* in one of the lists below */
  const char *h; /* the heading over it, or NULL; "": only a little room */
  const char *grp; /* the heading it is under */
  unsigned kh; /* its key, hashed: the focus finds it again when rows came or went */
} PgRow;
typedef struct { /* a page, as setmap.c has it, with the rows there are now */
  const char *lb, *ic, *ds, *prev;
  int id, sec, up;
  PgRow *row;
  int n, all; /* n: shown; all: with the ones under a closed Advanced */
} Cat;
static const Opt OO[] = { { "true", "On" }, { "false", "Off" } };
static int motion_reduced(void) { /* Appearance > Reduce motion (unset: the system's own setting) */
  return app_motion_reduced();
}
static const Opt SHOWO[] = { { "all", "All languages" }, { "mine", "My languages" } };
static const Opt ONLYO[] = { { "all", "Off" } }; /* Sources in these languages only: off, or the languages ticked */
static const Opt DEBRID_CACHE[] = { { "off", "Off" }, { "temporary", "Temporary" }, { "persistent", "Persistent" } };
static const Opt TORBOX_DELETE[] = {
  { "off", "Never" }, { "now", "Right after" }, { "1", "1 day" }, { "3", "3 days" }, { "7", "7 days" }
};
static const Opt DEBRID_CACHE_EXPIRY[] = { { "0", "Never" }, { "1", "1 day" }, { "3", "3 days" },
                                           { "7", "7 days" }, { "14", "14 days" }, { "30", "30 days" } };
static const Opt DEBRID_CACHE_MAX[] = { { "10", "10 GB" }, { "20", "20 GB" },   { "40", "40 GB" },
                                        { "80", "80 GB" }, { "160", "160 GB" }, { "0", "Unlimited" } };
/* a desktop (#44): how far the player reads ahead, and the interface's size */
static const Opt BUFA[] = { { "0", "Standard" }, { "300", "Up to 5 minutes" }, { "600", "Up to 10 minutes" } };
static const Opt POSC[] = { { "original", "Original posters" }, { "wide", "Cropped wide picture" } };
static const Opt CWC[] = { { "wide", "Wide cards" }, { "poster", "Vertical posters" } };
static const Opt TVOL[] = { { "0", "Muted" }, { "10", "10%" }, { "20", "20%" },  { "30", "30%" },
                            { "40", "40%" },  { "50", "50%" }, { "60", "60%" },  { "70", "70%" },
                            { "80", "80%" },  { "90", "90%" }, { "100", "100%" } };
#if SB_WINDOWED
static const Opt UISC[] = { { "125", "125%" }, { "110", "110%" }, { "100", "100%" },
                            { "90", "90%" },   { "80", "80%" },   { "70", "70%" } };
#else
static const Opt UITV[] = { { "100", "100%" }, { "110", "110%" }, { "125", "125%" } }; /* a TV: Text size */
#endif
/* a TV that cuts the edges off (overscan): how far in from each side the app is drawn */
static const Opt FITO[] = { { "0", "Off" }, { "1", "1%" }, { "2", "2%" }, { "3", "3%" }, { "4", "4%" }, { "5", "5%" } };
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
static int languageAll;
static char languageQuery[96], savedLanguage[16];
/* Subtitle font: Onest, Atkinson, then the families the device has installed (ui/sysfont.h; scanned the first time the
   list opens). Where the system's fonts are not files (iOS, tvOS) the row is the two bundled ones. */
static Opt *fontChoices;
static Setting fontPicker;
typedef struct {
  const char *title, *placeholder, *accept;
  int kind; /* KB_* (platform/plat.h): the system keyboard's keys */
  int reopenOnEmpty;
  int (*apply)(const char *draft);
} TextField;
static struct {
  const TextField *field;
  Osk keyboard;
  char draft[IPTV_URL_MAX + 1]; /* (a playlist link is long; a Usenet provider's address holds its sign-in) */
} editor;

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
/* what a film's or series' page shows (screens/detail.c): stored as the ones taken off, so one added later is there */
static const Opt PAGEO[] = {
  { "facts", "Awards and country" }, { "synopsis", "Synopsis" }, { "people", "Cast and crew" }, { "poster", "Poster" }
};
static unsigned page_mask(const char *hidden) {
  unsigned m = 0;
  for (int i = 0; i < 4; i++)
    if (!strstr(hidden, PAGEO[i].v))
      m |= 1u << i;
  return m;
}
/* a list of ticks: OK ticks and unticks, the page stays */
static int is_ticks(const Setting *o) {
  return !strcmp(o->k, "prefQuality") || !strcmp(o->k, "titleHide");
}
static unsigned tick_mask(const Setting *o, const char *value) {
  return !strcmp(o->k, "titleHide") ? page_mask(value) : qual_mask(value);
}
static int is_sub_filter(const Setting *o) {
  return !strcmp(o->k, "subsShown");
}
static int is_only_filter(const Setting *o) { /* Sources in these languages only */
  return !strcmp(o->k, "streamOnly");
}
static int is_lang_filter(const Setting *o) { /* a row ticking languages: the subtitles shown, the sources kept */
  return is_sub_filter(o) || is_only_filter(o);
}
static const char *filter_list_key(const Setting *o) {
  return is_only_filter(o) ? "streamOnlyLangs" : "subsShownLanguages";
}
static void toggle_filter_language(const Setting *o, const char *code) {
  const cJSON *saved = store_node(filter_list_key(o)), *entry;
  cJSON *list = cJSON_CreateArray();
  if (!list)
    return;
  int removed = 0;
  cJSON_ArrayForEach(entry, (cJSON_IsArray(saved) ? saved : NULL)) {
    if (!cJSON_IsString(entry))
      continue;
    if (subs_lang_match(code, entry->valuestring)) {
      removed = 1;
    } else if (!cJSON_AddItemToArray(list, cJSON_CreateString(entry->valuestring))) {
      cJSON_Delete(list);
      return;
    }
  }
  if (!removed && !cJSON_AddItemToArray(list, cJSON_CreateString(code))) {
    cJSON_Delete(list);
    return;
  }
  int count = cJSON_GetArraySize(list);
  if (store_set_node(filter_list_key(o), list))
    store_set(o->k, count ? "custom" : "all");
}
static int language_offered(const Setting *o, const char *code) { /* Sources only: just the languages the audio reader knows, so a ticked one always filters */
  if (!is_only_filter(o))
    return 1;
  char canon[8];
  subs_lang_canon(code, canon, sizeof canon);
  return strlen(canon) == 3 && best_lang_known(canon);
}
static int is_font_row(const Setting *o) { /* Subtitle font: its list holds the device's fonts where it has them */
  return !strcmp(o->k, "subsFont") && sysfont_supported();
}
static int is_track_language(const Setting *o) {
  return !strcmp(o->k, "subsLang") || !strcmp(o->k, "subsLang2") || !strcmp(o->k, "defaultAudioTrack") ||
         !strcmp(o->k, "defaultAudioTrack2") || !strcmp(o->k, "trailerLang") ||
         is_lang_filter(o);
}
static int filter_language_selected(const Setting *o, const char *code) {
  const cJSON *list = store_node(filter_list_key(o)), *entry;
  if (!cJSON_IsArray(list))
    return 0;
  cJSON_ArrayForEach(entry, list)
    if (cJSON_IsString(entry) && subs_lang_match(code, entry->valuestring))
      return 1;
  return 0;
}
static int home_ticked(int i);
static int from_ticked(int i);
#if SB_WEBOS
static int card_ticked(int i);
#endif
static int svc_ticked(int i);
static int ordLift = -1; /* the lifted row of an order's page (orderPicker) */
static int choice_selected(const Setting *o, int i, const char *value) {
  if (!strcmp(o->k, "__ordPick"))
    return i == ordLift;
  if (!strcmp(o->k, "__homeTicks"))
    return i > 0 && home_ticked(i - 1);
  if (!strcmp(o->k, "__fromTicks"))
    return from_ticked(i);
#if SB_WEBOS
  if (!strcmp(o->k, "__cardTicks"))
    return card_ticked(i);
#endif
  if (!strcmp(o->k, "__svcTicks"))
    return svc_ticked(i);
  if (!strcmp(o->k, "subsFont")) { /* value: onest, atkinson, or system:<family> (cur_val) */
    if (!strncmp(value, "system:", 7))
      return i >= 2 && o->opts == fontChoices && !strcasecmp(o->opts[i].v, value + 7);
    return i < 2 && !strcmp(o->opts[i].v, value);
  }
  if (is_ticks(o))
    return (int)(tick_mask(o, value) >> i & 1u);
  const char *code = o->opts[i].v;
  if (is_lang_filter(o) && !strcmp(value, "custom"))
    return filter_language_selected(o, code);
  return code != searchLanguages && code != allLanguages &&
         (!strcmp(code, value) ||
          (is_track_language(o) && strcmp(o->k, "trailerLang") && /* (Spanish and Spanish (Spain) are two choices) */
           subs_lang_match(code, value)));
}
static int prepare_language_picker(const Setting *o, int all) {
  if (!languageChoices) {
    size_t capacity = subs_lang_count() + sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES + 4;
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
    if (is_lang_filter(o)) {
      for (size_t i = 1; i < sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES; i++)
        if (language_offered(o, COMMON_LANGUAGES[i].v))
          languageChoices[n++] = COMMON_LANGUAGES[i];
      if (!strcmp(store_get(o->k, o->d), "custom")) {
        for (int i = 0; i < subs_lang_count(); i++) {
          const char *name;
          const char *code = subs_lang_option(i, &name);
          if (!filter_language_selected(o, code) || !language_offered(o, code))
            continue;
          int listed = 0;
          for (int j = 0; j < n && !listed; j++)
            listed = subs_lang_match(code, languageChoices[j].v);
          if (!listed)
            languageChoices[n++] = (Opt){ code, name };
        }
      }
    }
    const char *saved = store_get(o->k, o->d);
    const char *name = is_lang_filter(o) ? NULL : subs_lang_name(saved);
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
      if (!language_offered(o, code))
        continue;
      if (!*languageQuery || find_in(T(name), languageQuery) || find_in(name, languageQuery) ||
          find_in(code, languageQuery) || !strcmp(code, codeQuery))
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
static const Opt DTSM[] = {
  { "auto", "Auto" }, { "convert", "Convert" }, { "off", "Off" }
}; /* DTS sound: found out by playing, always converted, or left to the TV */
static const Opt EXTP[] = {
  { "origin", "Origin" }, { "other", "Another app" }
}; /* who plays a stream (Android): this app, or a video player picked each time */
static const Opt THDM[] = {
  { "convert", "Convert" }, { "off", "Off" }
}; /* TrueHD sound: always converted, or left to the TV */
static const Opt DVPM[] = {
  { "auto", "Auto" }, { "hdr10", "Prefer HDR10" }
}; /* Dolby Vision: its streams first on a TV that has it, or the HDR10 ones */
static const Opt BESTM[] = {
  { "best", "My preferences" }, { "first", "First in the addon's list" }
}; /* Pick: the app's own ranking by the preferences, or the first stream of the first addon (the addons sort and filter) */
/* (the picker also finds any other language of the catalog, as for the Audio language) */
static const Opt TRAILL[] = { { "auto", "Same as audio language" },
                              { "eng", "English" },
                              { "ara", "Arabic" },
                              { "fre", "French" },
                              { "spa", "Spanish" },
                              { "es-ES", "Spanish (Spain)" },
                              { "ger", "German" },
                              { "ita", "Italian" },
                              { "por", "Portuguese" },
                              { "pob", "Portuguese (Brazil)" },
                              { "rus", "Russian" },
                              { "tur", "Turkish" },
                              { "pol", "Polish" },
                              { "dut", "Dutch" },
                              { "swe", "Swedish" },
                              { "heb", "Hebrew" },
                              { "hin", "Hindi" },
                              { "jpn", "Japanese" },
                              { "kor", "Korean" },
                              { "chi", "Chinese" } }; /* Trailer language: TMDB's trailers in these (trailer.c) */
static Setting trailBase; /* its row: not in playBase, whose size another row changes too */
static Setting trailQual; /* Trailer quality, under it */
static const Opt TR_QUAL[] = { { "mp4", "Auto (MP4 first)" }, { "hls", "High (HLS preferred)" } };
static const Opt STILLO[] = { { "0", "Off" }, { "3", "3 episodes" }, { "4", "4 episodes" }, { "6", "6 episodes" } };
static Setting stillBase; /* (the same) */
static Setting pipBase; /* Picture in Picture's: the same */
static const Opt RESO[] = { { "auto", "Best this TV can show" }, { "2160", "4K" }, { "1080", "1080p" }, { "720", "720p" } };
#if SB_PIP
static Setting pipAutoBase; /* Picture in picture (iPhone, iPad) */
#endif
static const Opt MAXGBO[] = { { "0", "No limit" }, { "2", "2 GB" },   { "4", "4 GB" },   { "6", "6 GB" },
                              { "10", "10 GB" },   { "15", "15 GB" }, { "20", "20 GB" }, { "30", "30 GB" },
                              { "40", "40 GB" },   { "60", "60 GB" } };
#define NMAXGB (int)(sizeof MAXGBO / sizeof *MAXGBO)
static const Opt STYPEO[] = {
  { "both", "Debrid, Direct, P2P" },         { "direct", "Direct, Debrid, P2P" },
  { "debridp2p", "Debrid, P2P, Direct" },    { "directp2p", "Direct, P2P, Debrid" },
  { "p2p", "P2P, Debrid, Direct" },          { "p2pdirect", "P2P, Direct, Debrid" },
  { "debrid", "Debrid, Direct, never P2P" }, { "nop2pdirect", "Direct, Debrid, never P2P" }
};
/* Stream type: Debrid (cached links), Direct (other http(s) links) and P2P, first to last. The default order only
   counts at the place of "Stream type" in the advanced ranking; any other order also puts the kind before the
   resolution */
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
                              { "addon", "Addon priority", "Addon priority" } };
#define ORD_DEFAULT "res,lang,quality,size,direct,addon"
#define BEST_FIRST_DS "Plays the first stream your addons return, in the order of your addons"
#define ADDONS_FIRST_DS "The addon on top goes first"
#define ADDONS_LATER_DS "Counts first when it is on top in Advanced ranking"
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
static const Opt EDGE[] = {
  { "outline", "Outline" }, { "shadow", "Drop shadow" }, { "both", "Outline and shadow" }, { "none", "None" }
};
static const Opt SUBFONT[] = { { "onest", "Onest" }, { "atkinson", "Atkinson Hyperlegible Next" } };
static int prepare_font_picker(const Setting *o) {
  int n = 0;
  const SysFont *l = sysfont_list(&n);
  if (!fontChoices)
    fontChoices = malloc((2 + SYSFONT_MAX) * sizeof *fontChoices);
  if (!fontChoices)
    return 0;
  fontPicker = *o;
  fontPicker.opts = fontChoices;
  fontChoices[0] = SUBFONT[0];
  fontChoices[1] = SUBFONT[1];
  for (int i = 0; i < n; i++)
    fontChoices[2 + i] = (Opt){ l[i].family, l[i].family };
  fontPicker.nopts = 2 + n;
  return 1;
}
static const Opt ASSO[] = { { "styled", "Styled" }, { "plain", "Plain" } };
/* how long a series' next episode stays in Continue Watching, in days (0: off, 36500: always) */
static const Opt CWN[] = { { "0", "Off" }, { "90", "3 months" }, { "365", "1 year" }, { "36500", "Always" } };
static const Opt SS_OPTS[] = {
  { "0", "Off" }, { "1", "1 min" }, { "2", "2 min" }, { "5", "5 min" }, { "10", "10 min" }
};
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
#define NCAT PG_N
/* Preferences' and Autoplay's rows (the rows as built; prefS and autoS are the ones shown) */
enum {
  PB_AUTO,
  PB_LANG,
  PB_LANG2,
  PB_BEST,
  PB_ORIG,
  PB_SUBS,
  PB_SUBS2,
  PB_RES,
  PB_QUAL,
  PB_SIZE,
  PB_WORDS,
  PB_TYPE,
  PB_ONLY,
  PB_N
};
enum { AB_ON, AB_MODE, AB_WAIT, AB_NOLANG, AB_ORDER, AB_ADDONS, AB_N };
static Setting recsS[13 + RECS_MAX_LANGS];
static Setting prefBase[PB_N], prefS[PB_N], autoBase[AB_N], autoS[AB_N];
/* the addons' switches, and the "Sync addons now" row before them. It was 40, so an account with more than 39 addons
   had the rest left out of this list (they still ran); a Setting is about 4 KB, so these rows are half a megabyte of
   static memory: the sync row, whose details go first and a switch for each of the ADDONS_MAX addons an account can
   hold */
#define MAX_ADDON_ROWS (ADDONS_MAX + 2)
/* the rows the panel lays out, animates and scrolls (its position, height, animation and measure arrays): the longest
   list is the addons', so no other category can reach the cap */
#define MAXROWS (MAX_ADDON_ROWS + 8)
/* one array per line: a change to one array's size touches only its own line, so pull requests that each add a row to a
   different category do not conflict here */
static Setting playBase[22], playS[33]; /* (and the two Trailer rows, and the USB drive's Debrid cache) */
static Setting usbBase[7]; /* the cache, its expiry, emptying it, its size; reading ahead in memory, before playing;
                              an EXT4 drive */
static Setting subsS[17];
static Setting audS[5];
static Setting
    lookS[21]; /* (7 everywhere, a TV's Title page, Cards grow, Screensaver, Text size, Screen fit, launcher
                  row: 13, the next episodes' time and row, My List, the two browse filter rows, Pick for me) */
enum {
#if SB_WEBOS
  PERF_CACHE,
  PERF_CACHE_PCT,
#endif
  PERF_DECODE,
  PERF_PICS,
  PERF_N
};
static Setting perfS[PERF_N];
static int perfN = PERF_N;
static Setting upcomingBase; /* Upcoming episodes' row */
static Setting videosBase; /* the Videos tab's switch */
static Setting tabS[9]; /* (after the six switches: what a channel opens, not on a phone, and the Live TV addon, with
                          two addons or more; My files) */
static int ntabs = 6;
#define HOME_ADDON_MAX 64 /* the addons with catalogues Home rows lists */
static Setting homeS[4 + HOME_ADDON_MAX]; /* (whose rows, the collections, the addon, the order; then the collections'
                                             ticks and each addon's) */
static Setting catalogueS[2 + HOME_ADDON_MAX]; /* (the same of the Catalogue tab: the addon, the order; then each) */
#if SB_WEBOS
static Setting cardS[7]; /* TV's home screen: the switch, what a card does, and the rows that give cards */
#endif
static Setting searchS[2]; /* where the results come from (with two sources or more), and their language */
static Setting langS[2];
/* (collections, TMDB key, remove it, the Nuvio key, Trakt, remove it, streaming server, the Usenet provider, remove it;
   then the Live TV playlists, and the rows that add one, fetch them again) */
static Setting keyS[9 + 5 + 4 + 2 * IPTV_MAX_LISTS + 4]; /* (5: WeTrakr's, 4: TorBox's) */
static Setting addonS[MAX_ADDON_ROWS];
static Setting acctS[1];
static Setting supS[12]; /* (8, and the two of the settings kept on a USB drive) */
#define FIND_MAX 20
static Setting findS[1 + FIND_MAX]; /* Find a setting: the row that opens the keyboard, then what was found */
static Setting profS[24];
static const Opt KIDS_AGES[] = {{"0", "0+"}, {"6", "6+"}, {"7", "7+"}, {"10", "10+"},
                                {"12", "12+"}, {"13", "13+"}, {"14", "14+"}, {"16", "16+"}};
static Opt liveOpts[ADDONS_MAX + 1];
static char liveIds[ADDONS_MAX][LIVE_ID_MAX + 12], liveNames[ADDONS_MAX][96];
static Opt heroOpts[SB_PICK_MAX + 1];
static char heroIds[SB_PICK_MAX][16], heroNames[SB_PICK_MAX][200];
static Opt subProviderOpts[ADDONS_MAX + 1];
static char subProviderKeys[ADDONS_MAX][SUBS_PROVIDER_KEY_SIZE], subProviderNames[ADDONS_MAX][96];
static Cat cats[NCAT];
static int ncat; /* (a page without a row is not there) */
static Setting linkS[2], advS; /* the rows that open Home rows and Catalogue rows; the one that opens Advanced */
static unsigned char advOpen[PG_N]; /* Advanced is open there (until Settings are left) */
static int nprefs, nautos, nplays, nsubs, naud, nrecs, nlook, nlang, nprofs, naddons, nkeys, nabout;

/* the layout, in the web's pixels: the grid is centred, 1600 wide, 150 from the top */
#define WX 160.0f /* the grid's left edge */
#define TABY 122.0f /* the sections */
#define TABH 60.0f
#define WY 212.0f
#define CATW 500.0f /* the categories */
#define COLH 748.0f /* both columns end 120 above the bottom */
#define PNX (WX + 560) /* the panel */
#define PNW 1040.0f
#define CLX (PNX + 30) /* inside its padding */
#define CLY (WY + 34)
#define CLW 980.0f
#define CLH (COLH - 34)
#define PKY (WY + 98) /* the choices under their heading */
#define PKH (COLH - 98)
#define ROWGAP 4.0f
#define GRPH 36.0f /* a group's heading among the rows: 28, and 8 under it */
#define GRPGAP 22.0f /* above it */
#define SYNC_H 232.0f /* WeTrakr's card */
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
  int zone; /* 0 cats, 1 opts, 2 pick, 3 the sections */
  int tab, sec; /* the section's tab that is lit (SEC_FIND: Find a setting); the section whose pages are listed */
  int was[SEC_N]; /* the page each section was left on */
  int quick; /* the pick was opened from the phone's root (Language): Back and a choice return there */
  int cat, idx, pick, shown;
  char acct[200];
  Nudge nudge;
  Hl hc, ho, hp;
  Tween catsY, optsY, pickY, pkA, pkX, tabX, tabW;
  double enterAt, optsAt, pickAt, keysAt;
  int optsDir, keysZone;
  int keysHint; /* HINT_*: what the keys do on the row in focus */
  /* the layout (measured when something changes, never per frame) */
  int dirty;
  float catY[NCAT], catsH;
  float tx[SEC_N + 1], tw[SEC_N + 1];
  float optY[MAXROWS], optH[MAXROWS], grpY[MAXROWS], optTot, prevH;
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
  int n = 0, wasSeen = 0;
  subProviderOpts[0] = (Opt){ "", "Automatic" };
  cJSON_ArrayForEach(ad, sb_addons_account()) {
    if (n >= ADDONS_MAX)
      break;
    if (!addon_serves_subs(ad, "movie", NULL) && !addon_serves_subs(ad, "series", NULL))
      continue;
    const char *was = store_get("subsProvider", "");
    sb_addon_own_key(ad, subProviderKeys[n], sizeof subProviderKeys[n]);
    if (*was && !wasSeen && sb_addon_is(ad, was)) { /* (the choice made before the addon was installed twice) */
      snprintf(subProviderKeys[n], sizeof subProviderKeys[n], "%s", was);
      wasSeen = 1;
    }
    int same = 0;
    while (same < n && strcmp(subProviderKeys[same], subProviderKeys[n]))
      same++;
    if (same < n || !subProviderKeys[n][0])
      continue;
    sb_addon_label(ad, subProviderNames[n], sizeof subProviderNames[n]);
    subProviderOpts[n + 1] = (Opt){ subProviderKeys[n], subProviderNames[n] };
    n++;
  }
  subsS[0].nopts = n + 1;
}
/* Tabs > Live TV addon: every addon, or the one whose channels (and all their categories) the tab shows. With one addon
   offering channels there is nothing to choose */
static void live_addon_opts(void) {
  static const cJSON *ads[ADDONS_MAX];
  int n = sb_live_addons(ads, ADDONS_MAX), k = 0, wasAt = -1;
  const char *was = store_get("liveAddon", "");
  if (n > ADDONS_MAX)
    n = ADDONS_MAX;
  liveOpts[0] = (Opt){ "", "All addons" };
  for (int i = 0; *was && i < n; i++)
    if (sb_live_addon_is(ads[i], was))
      wasAt = i; /* (a choice made before the installations were told apart: the last one's channels show) */
  for (int i = 0; i < n; i++) {
    sb_live_addon_id(ads[i], liveIds[k], sizeof liveIds[k]);
    if (i == wasAt)
      snprintf(liveIds[k], sizeof liveIds[k], "%s", was);
    int same = 0;
    while (same < k && strcmp(liveIds[same], liveIds[k]))
      same++;
    if (same < k)
      continue;
    sb_addon_label(ads[i], liveNames[k], sizeof liveNames[k]);
    liveOpts[k + 1] = (Opt){ liveIds[k], liveNames[k] };
    k++;
  }
  IptvInfo pl;
  for (int i = 0; k < ADDONS_MAX && iptv_info(i, &pl); i++) { /* the playlists added for Live TV are sources too */
    snprintf(liveIds[k], sizeof liveIds[k], "iptv:%s", pl.id);
    snprintf(liveNames[k], sizeof liveNames[k], "%s", pl.name);
    liveOpts[k + 1] = (Opt){ liveIds[k], liveNames[k] };
    k++;
  }
  ntabs = 6;
  if (app_files_can())
    set_s(&tabS[ntabs++], "filesTab", "My files",
          "Videos on a USB drive or on this device, in their own tab. Nothing about them leaves it", OO, 2, "false");
  static const Opt OPENS[] = { { "play", "Plays at once" }, { "page", "Its page" } };
  if (!form_touch())
    set_s(&tabS[ntabs++], "liveOpen", "Opening a Live TV channel",
          "Its page has the programme guide. Hold OK on a channel for the other choice", OPENS, 2, "play");
  if (k < 2)
    return;
  set_s(&tabS[ntabs++], "liveAddon", "Live TV addon",
        "Which addon's or playlist's channels the Live TV tab shows, with all its categories", liveOpts, k + 1, "");
}
static int cat_of(int id);
static void pages_again(void);
static void tabs_refresh(void) { /* the addons changed: the Live TV choice comes or goes */
  live_addon_opts();
  pages_again();
}
/* Home rows: whether the collections are rows of Home, which addon's catalogues it shows (every one's, or one's), their
   order, and for each addon a page where its catalogues are ticked. A Nuvio account with Home settings of its own first
   says whether they rule: while they do, there is nothing else to choose here. Catalogue rows is the same page for that
   tab. cat: every catalogue, ord: the ones shown, in their order, both read again when the store changed; gen moves
   when they did */
#define HOME_CAT_MAX 256
#define HOME_ORD_MAX 64 /* (as many as Home can hold) */
typedef struct {
  int at; /* ROWS_HOME, ROWS_CATALOGUE */
  const char *addon, *order, *ticks; /* its rows' keys: ticks begins an addon's, its id follows */
  const char *orderSays;
  Setting *s;
  int n;
  HomeRow cat[HOME_CAT_MAX], ord[HOME_ORD_MAX];
  int catN, ordN, from;
  unsigned gen, serial, cols;
} RowsPage;
static RowsPage rowsPg[2] = { { ROWS_HOME, "homeAddon", "homeOrder", "homeOf_", "Put Home's rows in the order you want",
                                .s = homeS, .n = 1 },
                              { ROWS_CATALOGUE, "catalogueAddon", "catalogueOrder", "catalogueOf_",
                                "Put the Catalogue's rows in the order you want", .s = catalogueS, .n = 1 } };
#define ROWS_PAGES(p) for (RowsPage *p = rowsPg; p < rowsPg + 2; p++)
static RowsPage *rows_page(int id) { /* the page whose rows these are, or NULL */
  return id == PG_HOMEROWS ? &rowsPg[ROWS_HOME] : id == PG_CATROWS ? &rowsPg[ROWS_CATALOGUE] : NULL;
}
static RowsPage *rows_addon_row(const Setting *o) {
  ROWS_PAGES(p) if (!strcmp(o->k, p->addon)) return p;
  return NULL;
}
static RowsPage *rows_order_row(const Setting *o) {
  ROWS_PAGES(p) if (!strcmp(o->k, p->order)) return p;
  return NULL;
}
static RowsPage *rows_ticks_row(const Setting *o) {
  ROWS_PAGES(p) if (!strncmp(o->k, p->ticks, strlen(p->ticks))) return p;
  return NULL;
}
static void rows_read(RowsPage *p) {
  static HomeRow now[HOME_CAT_MAX], ord[HOME_ORD_MAX];
  static ColRow cols[COLROWS_MAX];
  if (p->gen && p->serial == store_serial() && p->cols == colstore_gen())
    return;
  colrows_check(p->at);
  p->serial = store_serial();
  p->cols = colstore_gen();
  int n = colrows(p->at, cols, COLROWS_MAX), no = colrows_order(p->at, ord, HOME_ORD_MAX), f = sb_home_from();
  for (int i = 0; i < n; i++)
    colrow_home(&cols[i], &now[i]);
  n += sb_home_rows(p->at, now + n, HOME_CAT_MAX - n);
  if (p->gen && f == p->from && n == p->catN && no == p->ordN && !memcmp(now, p->cat, (size_t)n * sizeof *now) &&
      !memcmp(ord, p->ord, (size_t)no * sizeof *ord))
    return;
  p->from = f;
  p->catN = n;
  p->ordN = no;
  memcpy(p->cat, now, (size_t)n * sizeof *now);
  memcpy(p->ord, ord, (size_t)no * sizeof *ord);
  p->gen++;
}
static const Opt HFROM[] = { { "account", "Nuvio" }, { "here", "This device" } };
static const Opt HMORE[] = { { "", "" } }; /* (a row that opens a page: its words are val_text's) */
static void rows_opts(RowsPage *p) {
  static Opt from[2][2 + HOME_ADDON_MAX];
  static char ids[2][HOME_ADDON_MAX][LIVE_ID_MAX], names[2][HOME_ADDON_MAX][96];
  Opt *fr = from[p->at];
  char (*id)[LIVE_ID_MAX] = ids[p->at], (*nm)[96] = names[p->at];
  int na = 0, nf = 0, hasCols = 0;
  rows_read(p);
  p->n = 0;
  if (p->at == ROWS_HOME) {
    int src = sb_home_from();
    if (src != HOME_FROM_ONLY_HERE)
      set_s(&p->s[p->n++], "homeFrom", "Home rows follow",
            "The catalogues and the order set in Nuvio, or your own choice here", HFROM, 2, "account");
    set_s(&p->s[p->n++], "homeCollections", "Collections on Home",
          "Your lists and imported collections as rows on Home, as on the Catalogue tab", OO, 2, "false");
    if (src == HOME_FROM_ACCOUNT)
      return;
  }
  fr[0] = (Opt){ "", "All addons" };
  char only[LIVE_ID_MAX];
  snprintf(only, sizeof only, "%s", sb_home_addon(p->at));
  for (int i = 0; i < p->catN && na < HOME_ADDON_MAX; i++) {
    int k = 0;
    while (k < na && strcmp(id[k], p->cat[i].addonId))
      k++;
    if (k < na)
      continue;
    snprintf(id[na], sizeof id[na], "%s", p->cat[i].addonId);
    snprintf(nm[na], sizeof nm[na], "%s", p->cat[i].addon);
    if (!strcmp(id[na], COLROWS_ADDON))
      hasCols = 1; /* (the collections: a page of ticks like an addon's, not one to take catalogues from) */
    else
      fr[++nf] = (Opt){ id[na], nm[na] };
    na++;
  }
  if (hasCols && nf)
    fr[++nf] = (Opt){ HOME_NO_ADDON, "None, only the collections" };
  if (nf > 1)
    set_s(&p->s[p->n++], p->addon, "Catalogues from", "The rows of every addon, or only one addon's", fr, nf + 1, "");
  if (p->ordN > 1)
    set_s(&p->s[p->n++], p->order, "Order of the rows", p->orderSays, HMORE, 1, "");
  for (int i = 0; i < na; i++) {
    if (*only && !sb_home_addon_is(p->at, id[i]) && strcmp(id[i], COLROWS_ADDON))
      continue;
    Setting *s = &p->s[p->n++];
    char k[sizeof s->k];
    snprintf(k, sizeof k, "%s%s", p->ticks, id[i]);
    set_s(s, k, nm[i], "", HMORE, 1, "");
    s->raw = 1;
  }
}
/* the page of an addon's row: its catalogues, a tick on each one shown, under a row that ticks or unticks all */
static Setting tickPicker;
static Opt tickOpts[1 + HOME_CAT_MAX];
static HomeRow tickRows[HOME_CAT_MAX];
static RowsPage *tickPg = rowsPg;
static int tickN;
static int rows_shown_of(const RowsPage *p, const char *addonId, int *all) {
  int n = 0, on = 0;
  for (int i = 0; i < p->catN; i++)
    if (!strcmp(p->cat[i].addonId, addonId)) {
      n++;
      on += !p->cat[i].hidden;
    }
  *all = n;
  return on;
}
static int home_ticked(int i) {
  return !tickRows[i].hidden;
}
static void tick_fill(const Setting *o) {
  RowsPage *p = rows_ticks_row(o);
  int on = 0;
  tickN = 0;
  if (p) {
    tickPg = p;
    rows_read(p);
    for (int i = 0; i < p->catN; i++)
      if (!strcmp(p->cat[i].addonId, o->k + strlen(p->ticks))) {
        tickRows[tickN] = p->cat[i];
        on += !p->cat[i].hidden;
        tickN++;
        tickOpts[tickN] = (Opt){ tickRows[tickN - 1].id, tickRows[tickN - 1].title };
      }
  }
  tickOpts[0] = (Opt){ "", on < tickN ? "Show all" : "Hide all" };
  set_s(&tickPicker, "__homeTicks", o->lb, "", tickOpts, tickN + 1, "");
  tickPicker.raw = 1;
}
static void rows_changed(const RowsPage *p) {
  if (p->at == ROWS_HOME) { /* Home's rows again (and the Shows and Movies rows that leave out Home's) */
    board_invalidate();
    board_kinds_stale();
  } else
    board_catalogue_stale();
  S.dirty = 1;
}
static void rows_refresh(void);
static void tick_toggle(int i) {
  int hide = i ? !tickRows[i - 1].hidden : 1;
  for (int j = 0; !i && j < tickN; j++)
    hide &= !tickRows[j].hidden;
  sb_home_hide(tickPg->at, i ? &tickRows[i - 1] : tickRows, i ? 1 : tickN, hide);
  sound_play(SND_TOGGLE);
  rows_changed(tickPg);
  rows_refresh();
  tick_fill(cats[S.cat].row[S.idx].o);
}
/* Settings > Search: where the results come from (a tick each, as the catalogues of Home rows), and the language */
static SearchFrom searchFrom[HOME_ADDON_MAX];
static int nsearchFrom, nsearch;
static int is_from_ticks(const Setting *o) {
  return !strcmp(o->k, "searchFrom");
}
static int is_svc_ticks(const Setting *o) { /* Settings > For You > Streaming services */
  return !strcmp(o->k, "svcTicks");
}
static int is_card_ticks(const Setting *o) { /* Settings > TV's home screen > Home rows */
  return !strcmp(o->k, "watchNextCats");
}
static int is_own_ticks(const Setting *o) { /* a row of these that opens a page of ticks */
  return is_from_ticks(o) || is_card_ticks(o) || is_svc_ticks(o);
}
static int from_ticked(int i) {
  return searchFrom[i].on;
}
/* Settings > For You > Streaming services: a tick for each one of the region (core/services.c) */
static Service svcs[SERVICES_LIST];
static int nsvcs;
static unsigned svcsGen;
static int svc_ticked(int i) {
  return svcs[i].on;
}
static void svc_fill(const Setting *o) {
  nsvcs = services_list(svcs, SERVICES_LIST);
  svcsGen = services_gen();
  for (int i = 0; i < nsvcs; i++)
    tickOpts[i] = (Opt){ "", svcs[i].name };
  set_s(&tickPicker, "__svcTicks", T(o->lb), "", tickOpts, nsvcs, "");
  tickPicker.raw = 1;
}
static void svc_toggle(int i) {
  if (!services_set(&svcs[i], !svcs[i].on)) {
    toast(T("No more than 12 services"), 2000, NULL); /* (SERVICES_MAX) */
    return;
  }
  sound_play(SND_TOGGLE);
  ROWS_PAGES(p) rows_changed(p);
  rows_refresh();
  int on = !svcs[i].on;
  svcs[i].on = on; /* (the list keeps its order while it is open) */
}
static void from_fill(const Setting *o) {
  nsearchFrom = sb_search_from(searchFrom, HOME_ADDON_MAX);
  for (int i = 0; i < nsearchFrom; i++)
    tickOpts[i] = (Opt){ searchFrom[i].key, searchFrom[i].name };
  set_s(&tickPicker, "__fromTicks", o->lb, "", tickOpts, nsearchFrom, "");
}
static void from_toggle(int i) {
  if (!sb_search_from_set(searchFrom, nsearchFrom, i, !searchFrom[i].on)) {
    toast(T("Keep at least one ticked"), 2000, NULL);
    return;
  }
  sound_play(SND_TOGGLE);
  search_forget();
  S.dirty = 1;
  from_fill(cats[S.cat].row[S.idx].o);
}
static void search_opts(void) {
  static char autoName[96];
  nsearch = 0;
  nsearchFrom = sb_search_from(searchFrom, HOME_ADDON_MAX);
  if (nsearchFrom > 1)
    set_s(&searchS[nsearch++], "searchFrom", "Results from", "Only the ones ticked are asked when you search", HMORE, 1,
          "");
  Setting *s = &searchS[nsearch++];
  set_s(s, "sugLang", "Language of the suggestions", "The words shown while you type, and the titles IMDb finds",
        langS[0].opts, langS[0].nopts, "auto");
  for (int i = 0; i < langS[0].nopts && i < 40; i++)
    s->dyn[i] = langS[0].opts[i];
  snprintf(autoName, sizeof autoName, "%s", T1("Auto ({lang})", "lang", i18n_lang_name(i18n_lang())));
  s->dyn[0].lb = autoName;
  s->opts = s->dyn;
  pages_again();
  if (ncat && S.zone == 2 && is_from_ticks(cats[S.cat].row[S.idx].o)) {
    from_fill(cats[S.cat].row[S.idx].o);
    S.pick = S.pick < nsearchFrom ? S.pick : nsearchFrom - 1;
  }
}
static void close_pick(void);
#if SB_WEBOS
/* Settings > TV's home screen: the rows of Home whose catalogues give cards, a tick each */
static HomeRow cardRows[HOME_ORD_MAX];
static int ncardRows, ncards;
static int card_ticked(int i) {
  return watchnext_catalogue_on(cardRows[i].id);
}
static int cards_ticked(void) {
  int n = 0;
  for (int i = 0; i < ncardRows; i++)
    n += card_ticked(i);
  return n;
}
static void card_fill(const Setting *o) {
  static char names[HOME_ORD_MAX][200];
  for (int i = 0; i < ncardRows; i++) {
    int twin = 0;
    for (int j = 0; j < ncardRows && !twin; j++)
      twin = j != i && !strcmp(cardRows[i].title, cardRows[j].title);
    snprintf(names[i], sizeof names[i], "%s%s%s", T(cardRows[i].title), twin ? "  \xc2\xb7  " : "",
             twin ? cardRows[i].addon : ""); /* (two addons' rows of one name) */
    tickOpts[i] = (Opt){ cardRows[i].id, names[i] };
  }
  set_s(&tickPicker, "__cardTicks", o->lb, "", tickOpts, ncardRows, "");
}
static void card_toggle(int i) {
  int on = !card_ticked(i);
  char n[12];
  if (on && cards_ticked() >= WATCHNEXT_CATS) {
    snprintf(n, sizeof n, "%d", WATCHNEXT_CATS);
    toast(T1("Up to {n} rows can be chosen", "n", n), 2500, NULL);
    return;
  }
  watchnext_catalogue_set(cardRows[i].id, on);
  sound_play(SND_TOGGLE);
  S.dirty = 1;
}
static void card_opts(void) {
  static const Opt OPENS[] = { { "page", "Open the title's page" }, { "play", "Play right away" } };
  ncards = 0;
  set_s(&cardS[ncards++], "watchNextRow", "Cards on the TV's home screen",
        "Titles as cards, for LG's Home or a launcher such as Glasshouse. Anyone at the TV can see them. Not shown "
        "while a profile or a PIN is asked for",
        OO, 2, "false");
  set_s(&cardS[ncards++], "watchNextOpen", "When a card is chosen",
        "Only Continue Watching and Next episodes can play right away. Other cards open the title's page", OPENS, 2,
        "page");
  set_s(&cardS[ncards++], "watchNextCw", "Continue Watching",
        "What you stopped in the middle of. The rows that are on share the 12 cards a launcher shows", OO, 2, "true");
  set_s(&cardS[ncards++], "watchNextEp", "Next episodes", "The next episode of each series you started", OO, 2, "true");
  set_s(&cardS[ncards++], "watchNextRecs", "For You", "Top picks and the other suggestions made for you", OO, 2,
        "false");
  set_s(&cardS[ncards++], "watchNextList", "My List", "What you saved and have not started yet", OO, 2, "false");
  ncardRows = watchnext_catalogues(cardRows, HOME_ORD_MAX);
  if (ncardRows)
    set_s(&cardS[ncards++], "watchNextCats", "Home rows", "The rows of Home whose titles become cards too", HMORE, 1,
          "");
  pages_again();
  if (ncat && S.zone == 2 && is_card_ticks(cats[S.cat].row[S.idx].o)) {
    card_fill(cats[S.cat].row[S.idx].o);
    S.pick = S.pick < ncardRows ? S.pick : ncardRows - 1;
  }
}
#endif
/* the addons or the choices changed: both pages' rows, the focus kept on the one it is on */
static void rows_refresh(void) {
  ROWS_PAGES(p) rows_opts(p);
  search_opts();
#if SB_WEBOS
  card_opts();
#endif
}
/* a switch per addon: on or off on this TV only */
static int addon_opts(void) {
  int n = 0;
  cJSON *l = sb_addons_account();
  const cJSON *a;
  set_act(&addonS[n++], "__sync", "Sync addons now",
          "Fetch your addon list from your account"); /* (either service's) */
  if (sb_meta_choice())
    set_s(
        &addonS[n++], "addonMeta", "Details from my addons first",
        "Titles, posters and descriptions come from your addons. Cinemeta, in English, only fills in what they do not "
        "have",
        OO, 2, "false");
  if (l)
    cJSON_ArrayForEach(a, l) {
      const cJSON *m = js_obj(a, "manifest");
      const char *nm = js_str(m, "name", "");
      if (!*nm || n >= MAX_ADDON_ROWS)
        continue;
      char key[sizeof addonS->k], lb[sizeof addonS->lb];
      sb_addon_switch(a, key, sizeof key);
      sb_addon_label(a, lb, sizeof lb);
      Setting *s = &addonS[n++];
      set_s(s, key, lb, "", OO, 2, sb_addon_on(a) ? "true" : "false");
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
               sb_addon_on(a) ? ds
               : prof_count() > 1
                   ? T("Off in this profile, on this device")
                   : FORM_SAYS(T("Off on this TV only"), T("Off on this computer only"), T("Off on this device only")));
    }
  return n;
}
/* the user's own keys, added from the phone: TMDB (titles and descriptions in the app's language, its reviews) and
   Trakt (ratings, their spread, people's comments); Language points here */
static int tmdbOn, traktOn, torboxOn, wetrakrOn, wetrakrImport; /* the last: what its import's rows were made for */
static int wetrakr_import_rows(void) {
  return !wetrakr_connected() ? 0 : 1 + lib_wetrakr_import_state(NULL) * 2 + (lib_wetrakr_imported() > 0);
}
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
static const Opt HLAY[] = { { "cinematic", "Cinematic" }, { "combined", "Combined" }, { "classic", "Classic" } };
static const Opt CDLY[] = {
  { "120", "At once" }, { "250", "0.25 s" }, { "400", "0.4 s" },
  { "600", "0.6 s" },   { "1000", "1 s" },   { "1500", "1.5 s" }
}; /* the cinematic card's rest before it opens */
/* Main / Second language: every language the picks engine can name; the second list leaves out the main one */
static void lang_choices(Setting *s, const char *first, const char *skip) {
  int k = 0;
  snprintf(s->dynS[k], 64, "%s", "");
  s->dyn[k].v = s->dynS[k];
  s->dyn[k].lb = first;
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
/* Hero source: the titles of Home's billboard (and a phone's hero) come from the Top picks, or from the first titles of
   one of the addons' catalogues. No row when no catalogue is installed */
static void hero_opts(Setting *s, int *n) {
  static CatPick picks[SB_PICK_MAX];
  int k = sb_catalog_picks(picks, SB_PICK_MAX);
  if (k <= 0)
    return;
  heroOpts[0] = (Opt){ "", "Top picks" };
  for (int i = 0; i < k; i++) {
    snprintf(heroIds[i], sizeof heroIds[i], "%s", picks[i].id);
    snprintf(heroNames[i], sizeof heroNames[i], "%s (%s)", picks[i].title, picks[i].addon);
    heroOpts[i + 1] = (Opt){ heroIds[i], heroNames[i] };
  }
  set_s(s, "heroSource", "Hero source",
        "Top picks, chosen for you, or the first titles of a catalogue of your addons. Top picks come back when the "
        "catalogue has none with a picture",
        heroOpts, k + 1, "");
  (*n)++;
}
static int recs_opts(void) {
  int n = 0;
  char st[320];
  recs_status(st, sizeof st);
  set_s(&recsS[n++], "recsOn", T("Recommendations"), st, OO, 2, "true");
  recsS[0].raw = 1; /* (the status is said in the language already, so the title is translated here) */
  if (!tmdb_builtin()) { /* the key the picks need: pasted on a computer, from the phone on a TV, or from the Nuvio
                            account by itself */
    int ck = tmdb_key_check_state() == TK_CHECKING, has = tmdb_has_key(), nv = tmdb_key_from_nuvio();
    /* the TV's words, or where the key is added on the device itself (a computer pastes it, a phone opens the page) */
#define HERE(tv, here) FORM_SAYS(tv, here, here)
    const char *d =
        ck    ? "Checking the key with TMDB\xe2\x80\xa6"
        : nv  ? HERE("In use, from your Nuvio account. Nothing to do. OK to use a different key from your phone",
                     "Using the key from your Nuvio account. OK to use your own instead (Settings \xe2\x80\xba Keys can "
                      "remove it)")
        : has ? HERE("In use. OK to use a different key from your phone", "Using your own key. OK to change it")
              : HERE("Needed for picks. OK to add it from your phone", "Needed for picks. OK to add your key");
#undef HERE
    set_act(&recsS[n++], "__tmdbKey", "TMDB key", d);
  }
  if (!form_touch()) { /* (a phone's Home is one layout, and no card opens by itself there) */
    const char *hl = store_get("homeLayout", "cinematic");
    set_s(&recsS[n++], "homeLayout", "Home layout",
          !strcmp(hl, "combined")  ? "Combined: the billboard, then the selected title stays at the top over the rows"
          : !strcmp(hl, "classic") ? "Classic: the selected title at the top, over the rows"
                                   : "Cinematic: a billboard and cards that open, as on Netflix",
          HLAY, (int)(sizeof HLAY / sizeof HLAY[0]), "cinematic");
    if (strcmp(hl, "classic") && strcmp(hl, "combined"))
      set_s(&recsS[n++], "cardDelay", "Trailer in the card waits",
            "How much longer you stay on a card before its trailer plays", CDLY, (int)(sizeof CDLY / sizeof CDLY[0]),
            "250");
  }
  hero_opts(&recsS[n], &n);
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsRegion", "Region", "Top 10 rows and where titles stream", NULL, 0, "");
    int k = 0;
    snprintf(s->dynS[k], 64, "%s", "");
    s->dyn[k].v = s->dynS[k];
    s->dyn[k].lb = "Automatic";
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
  if (tmdb_has_key())
    set_s(
        &recsS[n++], "svcTicks", "Streaming services",
        "Rows of what each one has now in your region, on Home and in the Catalogue. Where a title streams comes from "
        "JustWatch, through TMDB",
        HMORE, 1, "");
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsLang1", "Main language",
          "Most of your picks lean toward it. Automatic: your region's languages and what you watch most", NULL, 0, "");
    lang_choices(s, "Automatic", NULL);
  }
  {
    Setting *s = &recsS[n++];
    set_s(s, "recsLang2", "Second language", "Shown too, a little less often than the main one", NULL, 0, "");
    lang_choices(s, "None", store_get("recsLang1", ""));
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
      set_s(s, keys[i], has ? "More languages" : "Add a language",
            has ? "A few rows of its own, mixed in below the first two. None removes it"
                : "Hindi, Tamil, Telugu, Malayalam...: each gets a few rows of its own",
            NULL, 0, "");
      lang_choices(s, "None", NULL);
      if (!has)
        break;
    }
  }
  set_s(
      &recsS[n++], "bgPreview", "Preview on focus",
      "Short clips and trailers come from IMDb and work with any addons. The title itself needs a self-hosted AIOStreams or another provider with no rate limit",
      PREV, 4, strcmp(store_get("bgTrailer", bgt_default_on()), "false") ? "imdb" : "off");
  set_s(&recsS[n++], "recsHideCinema", "Hide films still in cinemas", "Leaves out films out less than 30 days ago", OO,
        2, "false");
  set_s(&recsS[n++], "recsPaused", "Pause history", "What you watch from now on is not used for picks", OO, 2, "false");
  set_act(&recsS[n++], "__recsNow", "Refresh picks now", "Ask TMDB again with your latest watching");
  return n;
}
static void recs_rows_again(void);
/* Live TV playlists (core/iptv_lists.c): a row for each (OK removes it), and the rows that add one or fetch them again.
   An address typed here needs a keyboard with a slash: a TV's drawn keys have none, so it comes from the phone there */
static int iptv_can_type(void) {
  return osk_system() || plat_text_input();
}
static void iptv_status(const IptvInfo *in, char *out, size_t cap) {
  const char *st = in->refreshing                 ? T("Updating\xe2\x80\xa6")
                   : in->state == IPTV_NO_ANSWER  ? T("Could not reach it")
                   : in->state == IPTV_NOT_A_LIST ? T("That link is not a playlist")
                   : in->state == IPTV_NO_ADDRESS ? T("Origin can't play its addresses (udp, rtp, rtsp)")
                   : in->state == IPTV_NEW        ? T("Getting its channels\xe2\x80\xa6")
                                                  : "";
  char n[192] = "", num[16];
  if (in->channels > 0) {
    snprintf(num, sizeof num, "%d", in->channels);
    snprintf(n, sizeof n, "%s", T1("Channels: {n}", "n", num));
    if (in->truncated) /* (over 16 MiB or 20,000 channels: the first ones are kept) */
      snprintf(n + strlen(n), sizeof n - strlen(n), ". %s", T("Too large: only the first channels are kept"));
    if (in->skipped) {
      snprintf(num, sizeof num, "%d", in->skipped);
      snprintf(n + strlen(n), sizeof n - strlen(n), ". %s", T1("Left out, no web address: {n}", "n", num));
    }
  }
  if (form_touch()) /* (no OK key there: a tap asks) */
    snprintf(out, cap, "%s%s%s", n, n[0] && st[0] ? ". " : "", st);
  else
    snprintf(out, cap, "%s%s%s%s%s", n, n[0] && st[0] ? ". " : "", st, n[0] || st[0] ? ". " : "", T("OK to remove it"));
}
static int iptv_opts(Setting *s) {
  int n = 0, np = iptv_count();
  IptvInfo in;
  for (int i = 0; i < np && iptv_info(i, &in); i++) {
    char k[48], ds[320];
    if (in.locked) {
      snprintf(k, sizeof k, "__tvUnlock%s", in.id);
      set_act(&s[n++], k, T("Unlock playlist"), in.name);
      s[n - 1].raw = 1;
      continue;
    }
    snprintf(k, sizeof k, "__iptvdel%s", in.id);
    iptv_status(&in, ds, sizeof ds);
    set_act(&s[n++], k, in.name, ds);
    if (in.channels) {
      snprintf(k, sizeof k, "__tvSort%s", in.id);
      set_act(&s[n++], k, T("Organize channels"), in.name);
      s[n - 1].raw = 1;
    }
  }
  if (np < IPTV_MAX_LISTS) {
    if (iptv_can_type())
      set_act(&s[n++], "__iptvAdd", "Add a playlist link", "An M3U link, typed here");
    if (form_touch()) /* (the same page, opened on the phone itself) */
      set_act(&s[n++], "__iptvPhone", "Live TV playlists",
              "Open the page and paste your M3U link, or type your Xtream login");
    else
      set_act(&s[n++], "__iptvPhone", "Add a playlist from your phone",
              "Paste an M3U link or type an Xtream login on your phone");
    set_act(&s[n++], "__iptvXt", "Add an Xtream login", "Server, username and password, typed here");
  }
  if (np)
    set_act(&s[n++], "__iptvNow", "Refresh playlists now", "Get every playlist again");
  return n;
}
static int keys_opts(void) {
  int n = 0;
  tmdbOn = tmdb_has_key();
  traktOn = trakt_has_key();
  set_act(
      &keyS[n++], "__coll", "Collections",
      FORM_SAYS(
          "Rows of tiles in the Catalogue tab, and on Home if you choose. OK to import or remove them from your phone",
          "Rows of tiles in the Catalogue tab, and on Home if you choose. OK to import or remove them from your phone",
          "Rows of tiles in the Catalogue tab, and on Home if you choose. OK to import or remove them"));
  if (!tmdb_builtin()) { /* where the key comes from, said plainly, with each choice its own row: keep the Nuvio
       account's key, remove it and add your own, or go back to the account's */
    int nv = tmdbOn && tmdb_key_from_nuvio(), nvHas = acct_is_nuvio() && nv_has_tmdb_key();
#define TMDB_ROW(how, own) /* (a computer pastes the key; a phone opens the page, where it is pasted) */              \
  (nv ? "Using the key from your Nuvio account, for For You picks and titles in your language. OK to " own " instead" \
   : tmdbOn ? "Using your own key, for For You picks and titles in your language. OK to change it"                    \
            : "None. For You picks and titles in your language need one. OK to " how)
    set_act(&keyS[n++], "__tmdb", "TMDB key",
            FORM_SAYS(TMDB_ROW("add your key from your phone", "add your own from your phone"),
                      TMDB_ROW("paste your key", "paste your own key"),
                      TMDB_ROW("paste your key", "paste your own key")));
#undef TMDB_ROW
    if (nv)
      set_act(
          &keyS[n++], "__tmdbOff", "Stop using the Nuvio key",
          "For You stops and titles go back to English until you add your own key. It does not come back by itself");
    else if (tmdbOn)
      set_act(&keyS[n++], "__tmdbOff", "Remove your TMDB key",
              "For You stops and titles go back to English until you add one again");
    /* (with no key here it is offered before a sync has seen the account's: asked for when chosen) */
    if ((nvHas || (!tmdbOn && acct_is_nuvio())) && !nv)
      set_act(&keyS[n++], "__tmdbNuvio", "Use the key from your Nuvio account",
              tmdbOn  ? "Your Nuvio account has a TMDB key too. OK to use it instead of yours"
              : nvHas ? "Your Nuvio account has a TMDB key. OK to use it"
                      : "OK to get the TMDB key from your Nuvio account");
  }
  if (!trakt_builtin() && !form_touch()) /* (a phone's title page has no reviews yet) */
    set_act(&keyS[n++], "__trakt", "Ratings and reviews",
            traktOn ? "The rating, its spread and people\xe2\x80\x99s comments, from Trakt. OK to change the id"
                    : FORM_SAYS("OK to add a Trakt client id from your phone",
                                "OK to add a Trakt client id from your phone", "OK to add a Trakt client id"));
  if (traktOn && !trakt_builtin())
    set_act(&keyS[n++], "__traktOff", "Remove the Trakt id", "Ratings and comments from the other sources alone");
  wetrakrOn = wetrakr_connected();
  wetrakrImport = wetrakr_import_rows();
  if (!wetrakrOn) /* (another account: once this one is disconnected) */
    set_act(&keyS[n++], "__wetrakr", "WeTrakr",
            wetrakr_configured() ? "Connect your WeTrakr account"
                                 : "Add WETRAKR_CLIENT_ID to your private build keys first");
  if (wetrakrOn) {
    set_act(&keyS[n++], "__wetrakrOff", "Disconnect WeTrakr", "Remove WeTrakr authorization from this device");
    set_act(&keyS[n++], "__wetrakrSync", "Sync WeTrakr now", "Sync watched history and Planning lists with WeTrakr");
    int importing = lib_wetrakr_import_state(NULL);
    set_act(&keyS[n++], "__wetrakrImport", "Import from WeTrakr",
            importing == WETRAKR_IMPORT_ADDING    ? "Adding your titles to My List. OK to stop"
            : importing == WETRAKR_IMPORT_UNDOING ? "Removing the imported titles. OK to stop"
                                                  : "Add the titles you watched or started to My List");
    set_s(&keyS[n++], "wetrakrAutoImport", "Import automatically",
          "After each sync, what you watched or started is added to My List", OO, 2, "false");
    if (!importing && lib_wetrakr_imported() > 0)
      set_act(&keyS[n++], "__wetrakrUnimport", "Remove imported titles",
              "Take them out of My List again. Your watched marks stay");
  }
  torboxOn = torbox_connected();
  set_act(&keyS[n++], "__torbox", "TorBox",
          torboxOn ? "Connected. OK to connect another account"
                   : "Connect your account to delete from it what you have watched");
  if (torboxOn) {
    set_s(
        &keyS[n++], "torboxDelete", "Delete from TorBox after watching",
        "What you play from TorBox leaves your account once it is watched or removed from Continue Watching. A season "
        "waits until you finish or remove it",
        TORBOX_DELETE, sizeof TORBOX_DELETE / sizeof *TORBOX_DELETE, "off");
    set_act(&keyS[n++], "__torboxAll", "Delete all TorBox downloads",
            "Empties your TorBox account, also of what you added outside Origin. You are asked first");
    set_act(&keyS[n++], "__torboxOff", "Disconnect TorBox", "Nothing more is deleted from your account");
  }
  const char *server = store_get("lanStream", "");
  set_act(&keyS[n++], "__lanStream", "Streaming server",
          *server ? server : "Use a Stremio server on your local network for torrents");
  static char usenetDs[300]; /* the provider's host, never its sign-in */
  char host[160];
  int un = usenet_provider_label(host, sizeof host);
  if (un)
    snprintf(usenetDs, sizeof usenetDs, "%s", T1("{host}. OK to change it", "host", host));
  set_act(&keyS[n++], "__usenet", "Usenet provider",
          un ? usenetDs : "None. NZB sources from addons play through it. OK to add one");
  if (un)
    set_act(&keyS[n++], "__usenetOff", "Remove the Usenet provider",
            "NZB sources then play only through an addon\xe2\x80\x99s own server");
  return n + iptv_opts(&keyS[n]);
}
static void recs_rows_again(void) {
  nrecs = recs_opts();
  pages_again();
}
static int cat_of(int id) { /* where a page is among those there are now (they come and go) */
  for (int i = 0; i < ncat; i++)
    if (cats[i].id == id)
      return i;
  return -1;
}
static void relang(void) {
  nlang = lang_opts();
  nkeys = keys_opts();
  pages_again();
}
/* a playlist came, went or changed: the rows that show them, and the tab's choice of source */
static void iptv_rows_again(void) {
  relang();
  tabs_refresh();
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
  o.sub = form_touch() ? T("Open the page, then pick or paste your export")
                       : T("Scan with your phone, then pick or paste your export");
  o.url = url;
  o.check = coll_done;
  o.doneTitle = T("Collections updated");
  o.doneSub = T("They are in the Catalogue tab now");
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
/* the settings kept on a USB drive: how the thread that writes or reads them ended */
static void on_settings_restore(int yes, void *ud) {
  (void)ud;
  if (!yes) {
    setbackup_drop();
    return;
  }
  if (setbackup_restore())
    app_quit(); /* (most of them are read as the app starts) */
  else
    toast(T("Could not restore the settings"), 3000, NULL);
}
static void setbackup_tick(void) {
  double at;
  SetBackupState st = setbackup_poll(&at);
  if (st == SETBACKUP_NONE || st == SETBACKUP_BUSY)
    return;
  if (st == SETBACKUP_LOADED) {
    char day[24] = "?", body[600];
    time_t t = (time_t)at;
    struct tm *tm = at > 0 && at < 4e9 ? localtime(&t) : NULL;
    if (tm)
      strftime(day, sizeof day, "%Y-%m-%d %H:%M", tm);
    snprintf(body, sizeof body, "%s %s", T1("They were saved on {d} and replace the ones in use.", "d", day),
             T("Origin closes to apply them: open it again after."));
    confirm_show(T("Restore the settings?"), body, T("Restore"), T("Cancel"), on_settings_restore, NULL);
    return;
  }
  toast(st == SETBACKUP_SAVED         ? T("Settings saved on the USB drive")
        : st == SETBACKUP_SAVE_FAILED ? T("Could not save the settings on the USB drive")
        : st == SETBACKUP_NO_FILE     ? T("No saved settings on this USB drive")
                                      : T("The settings on this USB drive cannot be read"),
        3000, NULL);
}
/* About: the update rows (as the update stands now), the settings on a USB drive and Share logs */
static unsigned aboutSeen;
static int about_opts(void) {
  int n = 0;
  const char *av = update_avail();
  int st = update_state();
  aboutSeen = update_serial();
  if (av) {
    Setting *s = &supS[n++];
#if SB_UPDATE_HANDOFF
    set_act(s, "__upd", T1("Install version {v}", "v", av),
            update_msg()[0] ? update_msg() : T("Opens it in AltStore or SideStore, or in your browser"));
#elif SB_UPDATE_BY_SIDELOAD
    set_act(s, "__upd", T1("Version {v} is available", "v", av),
            T("Install the new version the same way you installed this one"));
#elif SB_MANUAL_UPDATE
    set_act(s, "__upd", T1("Version {v} is available", "v", av), T("Install the update with Apps2Samsung"));
#else
    set_act(s, "__upd",
            st == UPD_INSTALLING ? T1("Installing version {v}…", "v", av) : T1("Install version {v}", "v", av),
            update_msg()[0] ? update_msg() : T("Downloads, checks and installs it; the app opens again by itself"));
#endif
    s->raw = 1;
  }
  if (SB_UPDATES) {
    Setting *s = &supS[n++];
    set_act(s, "__check", T("Check for updates"),
            st == UPD_CHECKING ? T("Checking for updates…")
            : st == UPD_ERROR  ? T("Could not check for updates")
            : av               ? T1("Version {v} is available", "v", av)
            : st == UPD_NONE   ? T("You have the latest version")
                               : "");
    s->raw = 1;
  }
  if (SB_UPDATES)
    set_s(&supS[n++], "updAuto", "Check for updates automatically",
          "When the app starts and every 6 hours. Off: only when you choose Check for updates", OO, 2, "true");
#if SB_HAS_USB
  {
    UsbDrive d;
    int here = usb_drive(&d);
    Setting *s = &supS[n++];
    set_act(s, "__setSave", "Save the settings on USB",
            here ? "Your choices in Settings, for the profile in use. Sign-ins, keys and lists are not saved"
                 : "A writable USB drive is required");
    s->off = !here;
    s = &supS[n++];
    set_act(s, "__setLoad", "Restore the settings from USB",
            here ? "After installing Origin again: sign in first, then restore them"
                 : "A writable USB drive is required");
    s->off = !here;
  }
#endif
  set_act(&supS[n++], "__logs", "Share logs", "Share the code and describe the issue");
#if !SB_PRECISE_POINTER_NAV /* (a computer has no first-start guide) */
  set_act(&supS[n++], "__guide", "Show the welcome guide again", "The pages shown the first time the app opened");
#endif
  if (welcome_support_url()[0])
    set_act(&supS[n++], "__support", "Support the project", "A coffee keeps it going. A star helps others find it");
  set_s(&supS[n++], "nerdStats", "Stats for nerds", "Memory, storage and frame times in a corner of the screen", OO, 2,
        "false"); /* under it: the list scrolls to it */
  set_s(&supS[n++], "debugLogs", "Debug logs", "Enable detailed diagnostic logging for troubleshooting", OO, 2, "false");
  {
    Setting *s = &supS[n++];
    char u[300]; /* on: the address to open, right in the description (the row is rebuilt when it changes) */
    set_s(s, "netLogs", "Logs over the network",
          FORM_SAYS("For debugging: this TV's log can be read from your home network while this is on",
                    "For debugging: this computer's log can be read from your home network while this is on",
                    "For debugging: this device's log can be read from your home network while this is on"),
          OO, 2, "false");
    if (!strcmp(store_get("netLogs", "false"), "true") && httpd_url("/logs", u, sizeof u)) {
      s->raw = 1;
      snprintf(s->lb, sizeof s->lb, "%s", T("Logs over the network"));
      snprintf(s->ds, sizeof s->ds, "%s  %s",
               FORM_SAYS(T("For debugging: this TV's log can be read from your home network while this is on"),
                         T("For debugging: this computer's log can be read from your home network while this is on"),
                         T("For debugging: this device's log can be read from your home network while this is on")),
               u);
    }
  }
  return n;
}
/* Logs over the network: the server follows the switch, and About's rows are rebuilt (the address shows or goes) */
static void net_logs_set(const char *v) {
  httpd_net_logs(!strcmp(v, "true"));
  nabout = about_opts();
  pages_again();
}
/* Check for updates automatically: update_tick reads it when a check is due; on Windows the setup shows the same
   box, so the choice is kept where the setup reads it too */
static void upd_auto_set(void) {
#if SB_SETUP_PREFS
  plat_setup_prefs_save();
#endif
}
/* Cache P2P streams on USB: a switch for the drive there (kept per drive), greyed with "No drive" when there is none */
static unsigned usbSeen;
/* Playback's rows as shown: the best stream first; the trailers' volume right under the trailers' switch while they are
   on, else not at all; Dolby Vision for Blu-ray copies only on a TV with Dolby Vision */
/* An order's page (it takes the choices' place, zone 2): the ranking's six criteria, the addons of Addon priority, or
   the rows of Home or of the Catalogue. OK
   lifts a row, Up/Down move it, OK or Back drops it (saved), Back with none lifted closes it; a tap lifts or drops, the
   arrows move it */
static char tvList[9];
enum { ORD_NONE, ORD_CRITERIA, ORD_ADDONS, ORD_HOME };
static int ordMode, ordN, ordIdx[ADDONS_MAX], ordOpen[ADDONS_MAX]; /* ordOpen: the order as last saved */
static StreamAddon ordAds[ADDONS_MAX]; /* the page's own copy of the addons, as they were when it opened */
static HomeRow ordHome[HOME_ORD_MAX]; /* (and of the rows of Home or of the Catalogue: ordPg) */
static RowsPage *ordPg = rowsPg;
static unsigned ordGen;
static Opt ordOpts[ADDONS_MAX + 2];
static Setting orderPicker;
/* the viewer's addon order as it is now, read again when the store changed; prioGen moves when the list did */
static StreamAddon prioAds[ADDONS_MAX];
static int prioN;
static unsigned prioGen;
static void prio_refresh(void) {
  static StreamAddon now[ADDONS_MAX];
  static unsigned serial;
  if (prioGen && serial == store_serial())
    return;
  serial = store_serial();
  memset(now, 0, sizeof now);
  int n = sb_addon_prio(now, ADDONS_MAX);
  if (prioGen && n == prioN && !memcmp(now, prioAds, sizeof now))
    return;
  prioN = n;
  memcpy(prioAds, now, sizeof now);
  prioGen++;
}
static const char *ord_key_of(int mode) {
  return mode == ORD_ADDONS ? "autoAddonOrder" : mode == ORD_HOME ? ordPg->order : "autoBestOrder";
}
static void play_layout(void);
static const char WAIT_DS[] = "Choose after every addon has answered, so a slower one can still win. Off starts as "
                              "soon as a stream that suits is in. Waits 12 seconds at most";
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
  if (ordMode == ORD_HOME) {
    static HomeRow l[HOME_ORD_MAX];
    for (int i = 0; i < ordN; i++)
      l[i] = ordHome[ordIdx[i]];
    sb_home_order_set(ordPg->at, l, ordN);
    rows_changed(ordPg);
    rows_refresh();
    ordGen = ordPg->gen;
    return;
  }
  if (ordMode == ORD_ADDONS) {
    StreamAddon l[ADDONS_MAX];
    for (int i = 0; i < ordN; i++)
      l[i] = ordAds[ordIdx[i]];
    sb_addon_prio_set(l, ordN);
    prio_refresh();
    ordGen = prioGen;
    S.dirty = 1;
    return;
  }
  char b[96];
  size_t n = 0;
  b[0] = 0;
  for (int i = 0; i < 6; i++)
    n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", i ? "," : "", ORDC[ordIdx[i]].id);
  store_set("autoBestOrder", b);
  S.dirty = 1;
}
static void ord_fill(void) {
  int n = 0, ads = ordMode == ORD_ADDONS, home = ordMode == ORD_HOME;
  for (; n < ordN; n++)
    ordOpts[n] = ads    ? (Opt){ "", ordAds[ordIdx[n]].name }
                 : home ? (Opt){ "", ordHome[ordIdx[n]].title }
                        : (Opt){ ORDC[ordIdx[n]].id, ORDC[ordIdx[n]].lb };
  ordOpts[n++] = (Opt){ "__reset", "Reset to default order" };
  if (!ads && !home && rank_custom())
    ordOpts[n++] = (Opt){ "__off", "Turn off advanced ranking" };
  set_s(&orderPicker, "__ordPick",
        ads    ? "Addon priority"
        : home ? "Order of the rows"
               : "Advanced ranking",
        "", ordOpts, n, "");
}
/* the page opens on the saved order while Custom is on; else on the order the plain ranking amounts to (nothing is
   stored, nor is Custom turned on, until a row is moved) */
static void ord_open(int mode) {
  ordMode = mode;
  if (mode == ORD_ADDONS) {
    prio_refresh();
    ordGen = prioGen;
    ordN = prioN;
    memcpy(ordAds, prioAds, sizeof ordAds);
    for (int i = 0; i < ordN; i++)
      ordIdx[i] = i;
  } else if (mode == ORD_HOME) {
    rows_read(ordPg);
    ordGen = ordPg->gen;
    ordN = ordPg->ordN;
    memcpy(ordHome, ordPg->ord, sizeof ordHome);
    for (int i = 0; i < ordN; i++)
      ordIdx[i] = i;
  } else {
    const char *rk = store_get("autoBestRank", "picture");
    ordN = 6;
    ord_parse(!strcmp(rk, "custom") ? store_get("autoBestOrder", ORD_DEFAULT)
              : !strcmp(rk, "lang")  ? ORD_LANGFIRST
                                     : ORD_DEFAULT,
              ordIdx);
  }
  memcpy(ordOpen, ordIdx, sizeof ordOpen);
  ordLift = -1;
  ord_fill();
}
/* the addons changed under the page (a sync, one switched off, another account): what it shows is not saved */
static int ord_stale(void) {
  if (ordMode == ORD_HOME) {
    rows_read(ordPg);
    return ordGen != ordPg->gen;
  }
  if (ordMode != ORD_ADDONS)
    return 0;
  prio_refresh();
  return ordGen != prioGen;
}
/* a change of the order: saved, and Custom is on from the criteria's first one */
static void ord_commit(void) {
  if (ord_stale())
    return;
  if (ordMode != ORD_CRITERIA || !rank_custom()) {
    if (!memcmp(ordIdx, ordOpen, (size_t)ordN * sizeof *ordIdx))
      return;
    if (ordMode == ORD_CRITERIA)
      store_set("autoBestRank", "custom");
  }
  ord_save();
  memcpy(ordOpen, ordIdx, sizeof ordOpen);
  play_layout();
}
static void ord_follow(void);
static void ord_move(int dir) { /* the lifted row moves, wherever the pointer has put the focus */
  int t = ordLift + dir;
  if (ordLift < 0 || t < 0 || t >= ordN)
    return;
  int x = ordIdx[t];
  ordIdx[t] = ordIdx[ordLift];
  ordIdx[ordLift] = x;
  S.pick = ordLift = t;
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES; /* (the list follows the lifted row again) */
#endif
  ord_follow();
  ord_fill();
  sound_play(SND_TOGGLE);
}
static void ord_drop(void);
/* a tap: with a row lifted, one on another row puts it there; else as OK. 0: not an order's row */
static int ord_tap(int j) {
  if (!ordMode || ordLift < 0 || j == ordLift || j >= ordN || ord_stale())
    return 0;
  int x = ordIdx[ordLift], d = j > ordLift ? 1 : -1;
  for (int i = ordLift; i != j; i += d)
    ordIdx[i] = ordIdx[i + d];
  ordIdx[j] = x;
  S.pick = ordLift = j;
  sound_play(SND_TOGGLE);
  ord_drop();
  return 1;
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
  if (ord_stale()) { /* (the rows on screen are not the addons there are now: none of them is acted on) */
    close_pick();
    return 1;
  }
  if (k == K_UP) {
    if (ordLift >= 0 && S.pick > 0)
      ord_move(-1);
    else if (ordLift < 0 && S.pick > 0)
      S.pick--;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_DOWN) {
    if (ordLift >= 0 && S.pick < ordN - 1)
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
    else if (S.pick == ordN) {
      if (ordMode == ORD_HOME) {
        sb_home_order_set(ordPg->at, NULL, 0);
        rows_changed(ordPg);
        rows_refresh();
        ord_open(ORD_HOME);
      } else if (ordMode == ORD_ADDONS) {
        sb_addon_prio_set(NULL, 0);
        ord_open(ORD_ADDONS);
        play_layout();
      } else {
        ord_parse(ORD_DEFAULT, ordIdx);
        ord_commit();
        ord_fill();
      }
      S.dirty = 1;
      sound_play(SND_TOGGLE);
    } else if (S.pick == ordN + 1)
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
  return T(SB_PRECISE_POINTER_NAV || form_touch()
               ? "Tap a row to pick it up, then tap its new place or use the arrows"
               : "OK picks up a row \xc2\xb7 Up and Down move it \xc2\xb7 OK drops it");
}
/* a row's words with its place: "1   Resolution" */
static const char *ord_label(int j, char *b, size_t cap) {
  if (j < ordN)
    snprintf(b, cap, "%d   %s%s%s%s", j + 1,
             ordMode == ORD_CRITERIA ? T(ordOpts[j].lb) : ordOpts[j].lb, /* (else a name) */
             ordMode == ORD_HOME ? " (" : "", ordMode == ORD_HOME ? ordHome[ordIdx[j]].addon : "",
             ordMode == ORD_HOME ? ")" : "");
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
    snprintf(b, cap, "%s", i18n_lang_said(val_text(&prefBase[PB_LANG], t, sizeof t)));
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
  const char *gb = store_get("prefMaxGB", "0");
  for (int i = 1; i < NMAXGB; i++)
    if (!strcmp(gb, MAXGBO[i].v)) {
      snprintf(one, sizeof one, "%s", T1("up to {res}", "res", MAXGBO[i].lb));
      RANK_ADD();
    }
  const char *t = store_get("prefStreamType", "both");
  for (int i = 1; i < (int)(sizeof STYPEO / sizeof *STYPEO); i++)
    if (!strcmp(t, STYPEO[i].v)) {
      snprintf(one, sizeof one, "%s", T1("stream types: {order}", "order", T(STYPEO[i].lb)));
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
  prio_refresh();
  snprintf(sig, sizeof sig, "%u|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%u|%d", prioGen,
           store_get("autoBestRank", "picture"), store_get("autoBestOrder", ""), store_get("autoBestNoLang", "play"),
           store_get("enableDefaultAudioTrack", "true"), store_get("defaultAudioTrack", "eng"),
           store_get("forceOrigAudio", "false"), store_get("autoBestMode", "best"), store_get("prefRes", "auto"),
           store_get("prefQuality", QUAL_ALL), store_get("prefStreamType", "both"), store_get("prefMaxGB", "0"),
           store_get("prefAvoid", ""), i18n_gen(), best_switch_on()); /* (autoplay on or off: its rows come and go) */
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
  BestOrder own;
  best_order_load(&own);
  snprintf(autoBase[AB_WAIT].ds, sizeof autoBase[AB_WAIT].ds, "%s", /* (the order needs every answer: core/best.c) */
           !best_order_early(&own) ? "With your own ranking, Play always waits for all of them" : WAIT_DS);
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
  int top[6];
  ord_parse(store_get("autoBestOrder", ORD_DEFAULT), top);
  rank_set(&autoBase[AB_ADDONS], T("Addon priority"),
           T(!strcmp(store_get("autoBestMode", "best"), "first") || (rank_custom() && top[0] == BEST_C_ADDON)
                 ? ADDONS_FIRST_DS
                 : ADDONS_LATER_DS));
  return 1;
}
/* the rows of Playback, Preferences and Autoplay as shown (they come and go with the settings they depend on) */
static void play_layout(void) {
  int on = strcmp(store_get("bgTrailer", bgt_default_on()), "false") != 0, n = 0;
  rank_refresh();
#if defined(__ANDROID__)
  playS[n++] = playBase[19]; /* the player: this app's or another app's */
#endif
  for (int i = 0; i < 4; i++) {
    playS[n++] = playBase[i];
    if (i == 0)
      playS[n++] = playBase[10];
    if (i == 0 && seek_preview_available())
      playS[n++] = playBase[16];
    if (i == 1 && strcmp(store_get("bingeWatch", "true"), "false"))
      playS[n++] = stillBase; /* right under the next episode's switch while it is on */
    if (i == 1)
      playS[n++] = playBase[8]; /* skip intro by itself: beside the next episode's */
    if (i == 2 && !form_touch())
      playS[n++] = playBase[21]; /* the sleep timer's button (a phone has it in the player's menu) */
    if (i == 2 && video_rate_supported() && !form_touch()) /* (a finger held on the film always does it) */
      playS[n++] = playBase[13];
#if defined(__ANDROID__)
    if (i == 2 && !form_touch())
      playS[n++] = playBase[14]; /* match the frame rate: TVs only (a phone's screen does not switch) */
#elif SB_MATCH_RATE
    if (i == 2 && tv_rate_supported())
      playS[n++] = playBase[14];
#endif
#if SB_WEBOS
    if (i == 2)
      playS[n++] = playBase[17]; /* the app's own connection first: webOS, where the TV's player reads the link itself */
#endif
#if SB_WINDOWED
    if (i == 2)
      playS[n++] = playBase[9]; /* buffer ahead: a desktop's player (the TVs' players keep their own) */
#endif
#if SB_PIP_APP
    if (i == 2 && plat_pip_ok())
      playS[n++] = pipBase; /* (in the room of the rows only other devices have) */
#endif
#if SB_BG_AUDIO
    if (i == 2)
      playS[n++] = playBase[18]; /* the sound on with the app away: a phone's (UIBackgroundModes audio) */
#endif
#if SB_PIP
    if (i == 2 && video_pip_supported())
      playS[n++] = pipAutoBase; /* the film in the system's small window over the other apps */
#endif
  }
  if (on)
    playS[n++] = playBase[6];
  playS[n++] = trailBase; /* the manual Trailer button too, so it stays when the previews are off */
  playS[n++] = trailQual;
#if SB_DISCORD
  if (discord_available())
    playS[n++] = playBase[20]; /* the Discord status: a computer's, with the Discord app beside it */
#endif
  const TvCaps *tc = best_caps();
  if (tc && tc->dv) {
    if (!best_dv_prefer())
      playS[n++] = playBase[7]; /* (Prefer HDR10 leaves Blu-ray copies as they are: the switch would do nothing) */
    playS[n++] = playBase[11];
    playS[n++] = playBase[12];
  }
  playS[n++] = playBase[15];
#if SB_HAS_USB
#if SB_WEBOS
  if (plat_ext4_can())
    playS[n++] = usbBase[6];
#endif
  playS[n++] = playBase[5];
  playS[n++] = usbBase[0];
  playS[n++] = usbBase[3];
  playS[n++] = usbBase[1];
  playS[n++] = usbBase[2];
  playS[n++] = usbBase[4];
  playS[n++] = usbBase[5];
#endif
  int lw = rank_lang_wanted(), np = 0, na = 0;
  prefS[np++] = prefBase[PB_AUTO];
  prefS[np++] = prefBase[PB_LANG];
  prefS[np++] = prefBase[PB_LANG2];
  if (lw && !rank_custom())
    prefS[np++] = prefBase[PB_BEST]; /* (Custom has its own order: the Advanced ranking row says so) */
  for (int i = PB_ORIG; i < PB_N; i++)
    prefS[np++] = prefBase[i];
  autoS[na++] = autoBase[AB_ON]; /* the best stream first */
  if (best_switch_on()) {
    autoS[na++] = autoBase[AB_MODE]; /* how it is picked, right under it while it is on */
    if (strcmp(store_get("autoBestMode", "best"), "first")) { /* its ranking, only for the app's own pick */
      autoS[na++] = autoBase[AB_WAIT];
      if (lw && rank_by_lang())
        autoS[na++] = autoBase[AB_NOLANG];
      autoS[na++] = autoBase[AB_ORDER];
    }
    if (prioN > 1)
      autoS[na++] = autoBase[AB_ADDONS];
  }
  nplays = n;
  nprefs = np;
  nautos = na;
  pages_again();
}
#if SB_WEBOS
static unsigned ext4Seen;
static void ext4_row(void) {
  static const char *const HOW[] = {
    [EXT4_OFF] = "webOS does not give apps an EXT4 drive. On a rooted TV Origin can, with the Homebrew Channel",
    [EXT4_WAIT] = "Connecting the drive…",
    [EXT4_OK] = "Connected. Origin uses only its own folder on the drive",
    [EXT4_NONE] = "No EXT4 drive found",
    [EXT4_MANY] = "More than one EXT4 partition is connected: leave only one",
    [EXT4_TAKEN] = "The drive is already in use by another app",
    [EXT4_NOROOT] = "The TV is not rooted, or the Homebrew Channel has no root access",
    [EXT4_NOWRITE] = "The drive cannot be written to",
    [EXT4_FAILED] = "The drive could not be connected. The log says why",
  };
  ext4Seen = plat_ext4_serial();
  set_s(&usbBase[6], "ext4Drive", T("EXT4 drive"), T(HOW[plat_ext4_state()]), OO, 2, "false");
  usbBase[6].raw = 1;
}
#endif
static void usb_row(void) {
#if SB_WEBOS
  ext4_row();
#endif
  Setting *s = &playBase[5], *dc = &usbBase[0];
  UsbDrive d;
  usbSeen = usb_serial();
  set_s(
      &usbBase[4], "debridAhead", T("Read ahead in memory"),
      T("Debrid/TorBox films keep loading while you watch and while paused. With a USB cache they always do, and much "
        "further"),
      OO, 2, "false");
  usbBase[4].raw = 1;
  static const Opt START[] = {
    { "0", "Off" }, { "10", "10 s" }, { "30", "30 s" }, { "60", "1 min" }, { "120", "2 min" }
  };
  set_s(&usbBase[5], "startBuffer", T("Load before playing"),
        T("How much of a Debrid/TorBox film must be ready before it starts. In memory a large file fits only a few "
          "seconds: use a USB cache for more. OK starts it at once"),
        START, 5, "0");
  usbBase[5].raw = 1;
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
    set_s(&usbBase[1], dk, T("Expire cached content after"),
          T("Remove a title's cached ranges after they have not been used for this long"),
          DEBRID_CACHE_EXPIRY, sizeof DEBRID_CACHE_EXPIRY / sizeof *DEBRID_CACHE_EXPIRY, "7");
    usbBase[1].raw = 1;
    snprintf(dk, sizeof dk, "debridCacheMax_%s", d.id);
    set_s(&usbBase[3], dk, T("Space for the Debrid/TorBox cache"),
          T("The most that kept films may take on this drive. Finished ones make room first"), DEBRID_CACHE_MAX,
          sizeof DEBRID_CACHE_MAX / sizeof *DEBRID_CACHE_MAX, "20");
    usbBase[3].raw = 1;
    snprintf(dk, sizeof dk, "__debridClear_%s", d.id);
    set_act(&usbBase[2], dk, T("Clear Debrid/TorBox cache"),
            T("Remove all persistent Debrid/TorBox ranges stored on this USB drive"));
    usbBase[2].raw = 1;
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
    set_s(&usbBase[1], "__debridExpiryNone", T("Expire cached content after"),
          T("A writable USB drive is required"), NULL, 0, "");
    usbBase[1].raw = 1;
    usbBase[1].off = 1;
    set_s(&usbBase[3], "__debridMaxNone", T("Space for the Debrid/TorBox cache"), T("A writable USB drive is required"),
          NULL, 0, "");
    usbBase[3].raw = 1;
    usbBase[3].off = 1;
    set_act(&usbBase[2], "__debridClearNone", T("Clear Debrid/TorBox cache"),
            T("A writable USB drive is required"));
    usbBase[2].raw = 1;
    usbBase[2].off = 1;
  }
}
static void caps_known(const TvCaps *c, void *ud) {
  (void)c;
  (void)ud;
  play_layout();
  S.dirty = 1;
}
/* the Account page: which service is in use, and the profiles (a Nuvio account's, or this device's for a Stremio one)
 */
static char profKeys[SP_MAX][16];
static const Opt PROFCOL[] = { { "1E88E5", "Blue" },   { "E53935", "Red" },    { "43A047", "Green" },
                               { "FB8C00", "Orange" }, { "8E24AA", "Purple" }, { "00ACC1", "Teal" } };
static int kids_options(int n, int nuvio) {
  set_s(&profS[n++], "kidsAgeSetup", "Kids maximum age", "Only rated titles at or below this age", KIDS_AGES, 8, "7");
  set_s(&profS[n++], "kidsLiveSetup", "Allow unrated Live TV in Kids", "All channels will be available", OO, 2, "false");
  set_act(&profS[n++], "__kids", "Start Kids mode",
          nuvio ? "Choose a parent PIN for this TV. Your Nuvio PIN stays unchanged." : "Use this profile's PIN to start or leave");
  return n;
}
/* Kids mode while it cannot start yet: what comes first, and OK goes there */
static int kids_first(int n, const char *k, const char *ds) {
  set_act(&profS[n++], k, "Kids mode", ds);
  return n;
}
static int prof_opts(void) {
  int nprof = 0;
  {
    const char *svc = acct_is_nuvio() ? "Nuvio" : "Stremio",
               *other = acct_is_nuvio() ? "Stremio" : "Nuvio"; /* which account is in use, and the way to the other */
    set_act(&profS[nprof], "__acctinfo", T1("Using {s}", "s", svc), S.acct);
    profS[nprof++].raw = 1;
    if (sb_session_lost())
      set_act(&profS[nprof++], "__stagain", "Sign in", "Your Stremio session ended. Sign in again");
    if (nv_configured()) {
      int kept = acct_other_kept();
      set_act(&profS[nprof], kept ? "__acctswitch" : "__acctadd",
              T1(kept ? "Switch to {s}" : "Add a {s} account", "s", other),
              T(kept ? "Both stay signed in" : "This account stays signed in"));
      profS[nprof++].raw = 1;
    }
  }
  if (acct_is_nuvio()) {
    set_s(&profS[nprof++], "partyOn", "Watch Together", "Start a party from the player or join with a code", OO, 2, "false");
    if (partyapp_enabled())
      set_act(&profS[nprof++], "__party", partyapp_active() ? "Leave party" : "Join party", "Watch Together");
    set_act(&profS[nprof++], "__profiles", "Switch profile", "See who\xe2\x80\x99s watching");
    set_s(&profS[nprof++], "askProfile", "Ask who\xe2\x80\x99s watching at start",
          "Off: straight into the last profile", OO, 2, "true");
    if (prof_current() > 0 && !form_touch())
      nprof = kids_options(nprof, 1);
  } else if (sb_signed_in()) { /* Stremio has no profiles of its own: these are kept on this device */
    int np = prof_count(), cur = prof_current();
    if (np < SP_MAX)
      set_act(&profS[nprof++], "__profadd", "Add a profile",
              "Its own list, progress and remembered streams, kept on this device");
    if (!np && !form_touch())
      nprof = kids_first(nprof, "__kidsAdd", "Add a profile for the child first");
    if (np) {
      set_act(&profS[nprof++], "__profiles", "Switch profile", "See who\xe2\x80\x99s watching");
      set_s(&profS[nprof++], "askProfile", "Ask who\xe2\x80\x99s watching at start",
            "Off: straight into the last profile", OO, 2, "true");
      NvProfile p;
      int locked = 0;
      for (int i = 0; i < np; i++)
        if (prof_get(i, &p) && p.index == cur)
          locked = p.pin;
      set_act(&profS[nprof++], "__profrename", "Rename profile", "");
      set_s(&profS[nprof++], "__profcolor", "Profile colour", "", PROFCOL, 6, "1E88E5");
      set_act(&profS[nprof++], "__profpin", T(locked ? "Change PIN" : "Set a PIN"),
              T1("For {s}: asked before it opens", "s", prof_name()));
      profS[nprof - 1].raw = 1;
      if (locked && !form_touch())
        nprof = kids_options(nprof, 0);
      else if (!form_touch())
        nprof = cur == SP_MAIN ? kids_first(nprof, "__kidsSwitch", "Switch to the child\xe2\x80\x99s profile first")
                               : kids_first(nprof, "__kidsPin", "Set a PIN for this profile first");
      if (locked)
        set_act(&profS[nprof++], "__profpinoff", "Remove PIN", "");
      for (int i = 0; i < np; i++)
        if (prof_get(i, &p) && p.index != SP_MAIN && p.index != cur) {
          snprintf(profKeys[p.index - 1], sizeof profKeys[0], "__profrm%d", p.index);
          set_act(&profS[nprof++], profKeys[p.index - 1], T1("Remove {s}", "s", p.name),
                  T("Its list, progress and remembered streams go"));
          profS[nprof - 1].raw = 1;
        }
    }
  }
  int sync = history_service();
  if (sync)
    set_act(&profS[nprof++], "__historyOff", "Disconnect watch history", sync == HISTORY_TRAKT ? "Trakt" : "Simkl");
  else {
    if (history_registered(HISTORY_TRAKT)) /* (needs the user's own registration: docs/watch-history.md) */
      set_act(&profS[nprof++], "__historyTrakt", "Connect Trakt", "Share new movie and episode completions");
    if (history_registered(HISTORY_SIMKL))
      set_act(&profS[nprof++], "__historySimkl", "Connect Simkl", "Share new movie and episode completions");
  }
  return nprof;
}
static void kids_anyway(int yes, void *ud) {
  (void)ud;
  if (yes)
    kids_request();
}
/* the ages come from TMDB: without its key the Kids page has no films or series, said before the PIN */
static void kids_ask(void) {
  if (tmdb_has_key())
    kids_request();
  else
    confirm_show(
        T("Kids mode needs a TMDB key"),
        T("The age ratings come from TMDB. Without a key the child finds no films or series. Add it in Settings "
          "\xe2\x80\xba Keys."),
        T("Continue"), T("Cancel"), kids_anyway, NULL);
}
static void prof_refresh(void) { /* the profiles changed: the Account page's rows again */
  nprofs = prof_opts();
  pages_again();
}
static void prof_remove_asked(int yes, void *ud) {
  if (yes)
    prof_remove((int)(intptr_t)ud);
  prof_refresh();
}
static void prof_remove_confirm(int id) {
  NvProfile p;
  for (int i = 0; i < prof_count(); i++)
    if (prof_get(i, &p) && p.index == id)
      confirm_show(T1("Remove {s}?", "s", p.name),
                   T("Its list, watch progress and remembered streams on this device are deleted. The Stremio "
                     "account and the other profiles are not touched."),
                   T("Remove"), T("Cancel"), prof_remove_asked, (void *)(intptr_t)id);
}
static const char *avoid_said(void) { /* the row says the words, or what they are for */
  const char *w = store_get("prefAvoid", "");
  return *w ? w : "Sources with one of them in their text are only played when nothing else is found";
}
/* Find a setting: a word typed, and the rows of every other page whose name, explanation or choices have it, the
   closest first. OK on one goes to it where it is; Back from there returns to what was found */
static char findQuery[160];
static struct {
  int page; /* (a page's rows are made again now and then: the row is looked for by its key) */
  char k[sizeof findS[0].k];
} findTo[FIND_MAX];
static int nfind = 1, findFrom; /* findFrom: the row of findS that led to the page now open (0: none did) */
static int phGo = -1, phGoRow; /* a phone's page scrolls to this row once, and shows it for a moment */
static double phGoAt = -10;
static const char *val_text(const Setting *o, char *buf, size_t cap);
static int is_switch(const Setting *o);
static const char *o_lb(const Setting *o) { /* its name, in the language */
  return o->nlb ? T(o->nlb) : o->raw ? o->lb : T(o->lb);
}
static const char *o_ds(const Setting *o) { /* what it does */
  return o->raw || !o->ds[0] ? o->ds : T(o->ds);
}
static int is_adv(const Setting *o) {
  return o == &advS;
}
static int is_link(const Setting *o) { /* a row that opens another page */
  return o >= linkS && o < linkS + 2;
}
static int find_row(const Setting *o, const char *grp, const Cat *c,
                    const char *q) { /* how well a row answers (0: not at all) */
  static char more[2400], name[2 * sizeof o->lb], all[4000];
  size_t n = 0;
  if (o->info || o->off || !o->lb[0] || is_adv(o))
    return 0;
  find_fold(o_lb(o), name, sizeof name);
  /* the English name too: a help page or a friend may use it, and a TV's own keyboard has only Latin letters */
  n += (size_t)snprintf(all + n, sizeof all - n, "%s %s %s %s %s %s", o->raw ? "" : o->lb, o->nlb ? o->nlb : "",
                        o->nlb ? o->raw ? o->lb : T(o->lb) : "", grp && *grp ? T(grp) : "", o_ds(o), T(c->lb));
  for (int i = 0; i < o->nopts && !is_switch(o) && n < sizeof all - 200; i++)
    n += (size_t)snprintf(all + n, 200, " %.180s", !strcmp(o->k, "uiLang") ? o->opts[i].lb : T(o->opts[i].lb));
  find_fold(all, more, sizeof more);
  return find_score(q, name, more);
}
static void find_rows(void) {
  char q[sizeof findQuery * 2], v[160];
  int score[FIND_MAX], n = 0;
  find_fold(findQuery, q, sizeof q);
  for (int i = 0; i < ncat; i++) {
    const Cat *c = &cats[i];
    if (c->id == PG_FIND)
      continue;
    for (int j = 0; j < c->all; j++) {
      const Setting *o = c->row[j].o;
      int s = find_row(o, c->row[j].grp, c, q), at = n;
      if (!s)
        continue;
      while (at && score[at - 1] < s) /* (as good as another: the pages' own order) */
        at--;
      if (at == FIND_MAX)
        continue;
      if (n < FIND_MAX)
        n++;
      memmove(&score[at + 1], &score[at], (size_t)(n - 1 - at) * sizeof *score);
      memmove(&findTo[at + 1], &findTo[at], (size_t)(n - 1 - at) * sizeof *findTo);
      memmove(&findS[at + 2], &findS[at + 1], (size_t)(n - 1 - at) * sizeof *findS);
      score[at] = s;
      findTo[at].page = c->id;
      snprintf(findTo[at].k, sizeof findTo[at].k, "%s", o->k);
      const char *val = o->action ? "" : val_text(o, v, sizeof v);
      char ds[320];
      snprintf(ds, sizeof ds, "%s%s%.200s", T(c->lb), *val ? "  \xc2\xb7  " : "", val);
      set_act(&findS[at + 1], "__go", o_lb(o), ds);
      findS[at + 1].raw = 1;
    }
  }
  for (int i = 0; i < n; i++) /* (numbered once their order is settled: a better match pushes the others down) */
    snprintf(findS[i + 1].k, sizeof findS[0].k, "__go%d", i);
  nfind = 1 + n;
  if (*q) {
    const char *said = n ? "Results for \xe2\x80\x9c{q}\xe2\x80\x9d" : "No results for \xe2\x80\x9c{q}\xe2\x80\x9d";
    char shown[sizeof findS[0].lb]; /* (the row's name has room for so much of a long query) */
    size_t used = strlen(T(said)) + 1, room = used < sizeof shown ? sizeof shown - used : 0, len = strlen(findQuery);
    if (len > room) {
      len = room > 3 ? room - 3 : 0;
      while (len && (findQuery[len] & 0xC0) == 0x80)
        len--;
      snprintf(shown, sizeof shown, "%.*s\xe2\x80\xa6", (int)len, findQuery);
    } else
      snprintf(shown, sizeof shown, "%s", findQuery);
    set_act(&findS[0], "__find", T1(said, "q", shown), "");
    findS[0].raw = 1;
  } else
    set_act(&findS[0], "__find", "Find a setting", "");
}
static void find_again(void) { /* what was found, as the rows are now */
  find_rows();
  pages_again();
}
/* ---- Performance: the pictures' loading and, on webOS, how much of the TV's storage the cache may take ---- */
static const Opt IMG_DECODE[] = { { "auto", "Automatic" },
                                  { "balanced", "Balanced (2 at a time)" },
                                  { "faster", "Faster (CPU-based limit)" } };
static const Opt IMG_MEMORY[] = { { "auto", "Automatic" }, { "64", "64 MB" },   { "96", "96 MB" },  { "128", "128 MB" },
                                  { "192", "192 MB" },     { "256", "256 MB" }, { "384", "384 MB" } };
#if SB_WEBOS
static const Opt PCACHE_MODE[] = { { "auto", "Auto (10%)" }, { "custom", "Custom" }, { "off", "Off" } };
static const Opt PCACHE_PCT[] = { { "20", "20%" }, { "30", "30%" }, { "40", "40%" }, { "50", "50%" } };
void settings_cache_limit(void (*apply)(int mode, int value)) {
  const char *m = store_get("persistentCache", "auto");
  apply(!strcmp(m, "off")      ? CACHE_LIMIT_OFF
        : !strcmp(m, "custom") ? CACHE_LIMIT_CUSTOM
                               : CACHE_LIMIT_AUTO,
        atoi(store_get("persistentCachePct", "30")));
}
static void perf_cache_opts(void) {
  set_s(&perfS[PERF_CACHE], "persistentCache", T("Persistent Cache"),
        T("Auto uses a tenth of the available storage, Custom your own share. Off keeps nothing on the TV"), PCACHE_MODE, 3,
        "auto");
  perfS[PERF_CACHE].raw = 1; /* (perf_tick writes its words with numbers in them) */
  set_s(&perfS[PERF_CACHE_PCT], "persistentCachePct", "Custom percentage",
        "Percentage of available storage for persistent cache. Minimum 150 MB free is kept.", PCACHE_PCT, 4, "30");
  perfS[PERF_CACHE_PCT].sub = 1;
  perfS[PERF_CACHE_PCT].off = strcmp(store_get("persistentCache", "auto"), "custom") != 0;
}
static void perf_changed(const char *k) {
  if (strcmp(k, "persistentCache") && strcmp(k, "persistentCachePct"))
    return;
  settings_cache_limit(cache_prune_configure);
  perfS[PERF_CACHE_PCT].off = strcmp(store_get("persistentCache", "auto"), "custom") != 0;
  S.dirty = 1;
}
static void perf_tick(void) { /* the row's words: how much is kept, of how much */
  static Uint32 at;
  Uint32 now = SDL_GetTicks();
  if (now - at < 1500)
    return;
  at = now;
  const char *mode = store_get("persistentCache", "auto");
  long long kept = cache_kept_bytes(), cap = cache_cap_bytes();
  char d[sizeof perfS[0].ds], a[24], b[24];
  if (!strcmp(mode, "off"))
    snprintf(d, sizeof d, "%s",
             kept ? T("Persistent cache is off. Clearing the stored files") : T("Persistent cache is off"));
  else if (kept < 0)
    snprintf(d, sizeof d, "%s", T("Calculating available storage and cache limit..."));
  else {
    snprintf(a, sizeof a, "%lld", (kept + 524288) / 1048576);
    snprintf(b, sizeof b, "%lld", (cap + 524288) / 1048576);
    size_t n = (size_t)snprintf(d, sizeof d, "%s\n", T2("Managed cache: {a} MB of {b} MB.", "a", a, "b", b));
    if (n < sizeof d)
      snprintf(d + n, sizeof d - n, "%s",
               T1("Share of the available storage: {n}%. At least 150 MB stays free.", "n",
                  !strcmp(mode, "custom") ? store_get("persistentCachePct", "30") : "10"));
  }
  if (strcmp(perfS[PERF_CACHE].ds, d)) {
    snprintf(perfS[PERF_CACHE].ds, sizeof perfS[PERF_CACHE].ds, "%s", d);
    S.dirty = 1;
  }
}
#endif
static void perf_opts(void) {
#if SB_WEBOS
  perf_cache_opts();
#endif
  set_s(&perfS[PERF_DECODE], "imgDecode", "Image decoder concurrency",
        "Automatic keeps the device safeguards. Balanced limits decoding to two images. "
        "Faster uses the normal CPU-based limit. Restart Origin to apply.",
        IMG_DECODE, 3, "auto");
  char n[12];
  int mem = plat_mem_total_mb(), nc = 1;
  while (nc < (int)(sizeof IMG_MEMORY / sizeof *IMG_MEMORY) && atoi(IMG_MEMORY[nc].v) <= img_budget_most(mem))
    nc++; /* (only what this device has room for) */
  snprintf(n, sizeof n, "%d", img_budget_for(mem, 0));
  set_s(
      &perfS[PERF_PICS], "imgMemory", T("Memory for pictures"),
      T1("More keeps more posters ready, so the rows come back at once. Automatic goes by this device's memory: {n} MB",
         "n", n),
      IMG_MEMORY, nc, "auto");
  perfS[PERF_PICS].raw = 1;
  perfN = mem > 0 ? PERF_N : PERF_PICS; /* (the last one: gone where the RAM cannot be read) */
}
static void pictures_room(void) {
  int mb = img_budget_for(plat_mem_total_mb(), atoi(store_get("imgMemory", "auto")));
  if (mb)
    img_set_budget_mb(mb);
}
static int building, built; /* (the pages are put together at its end) */
static void build(void) {
  building = 1;
  perf_opts();
  set_s(&playBase[15], "preserveAddonOrder", "Preserve addon order",
        "Keep each addon's order when browsing sources manually", OO, 2, "false");
  set_s(&playBase[0], "seekStep", "Seek step", form_touch() ? "" : "How far Left / Right jumps in the player", SEEK, 5,
        "10");
  set_s(&playBase[10], "instantSeek", "Instant seeking", "Seek on each press instead of waiting for more presses", OO,
        2, "false");
  set_s(&playBase[16], "seekPreview", "Seek previews",
        "Show frames while seeking in supported files. Uses extra data and memory.", OO, 2, "false");
  set_s(&playBase[1], "bingeWatch", "Auto-play next episode", "When an episode ends, the next one starts", OO, 2,
        "true");
  set_s(&stillBase, "stillWatching", "Ask if you are still watching",
        "After this many episodes in a row with no button pressed, the next one waits for you", STILLO, 4, "0");
  stillBase.sub = 1;
  set_s(&playBase[8], "autoSkipIntro", "Skip intros by themselves",
        "Intro and recap: the button fills up and skips. Off, press it to skip", OO, 2, "false");
  set_s(&playBase[9], "bufferAhead", "Buffer ahead",
        "How much of the film is loaded ahead. Longer uses up to 1 or 2 GB of memory", BUFA, 3, "0");
  set_s(&playBase[2], "aspectMode", "Picture size", "Original, fill the screen or zoom", ASPECT, 3, "fit");
  set_s(&playBase[17], "ownConnectionFirst", "Open streams with the app\xe2\x80\x99s connection",
        "Skip the TV\xe2\x80\x99s own connection, which can take 30 seconds to give up on some links. Streams the TV "
        "opens by itself may start a little slower",
        OO, 2, "false");
  set_s(&playBase[20], "discordStatus", "Show what you watch on Discord",
        "Your Discord status names the film or episode, with its poster and how far along it is. Discord must be open "
        "on this computer",
        OO, 2, "false");
  set_s(
      &playBase[14], "matchFrameRate", "Match the film's frame rate",
#if SB_MATCH_RATE
      "The TV switches to the film's refresh rate; the screen goes black for a moment. Frame rate matching must be on "
      "in the Apple TV's own settings too (Video and Audio)",
      OO, 2, "true");
#else
      "The TV switches to the film's refresh rate; the screen goes black for a moment", OO, 2, "false");
#endif
  set_s(&playBase[21], "sleepTimer", "Sleep timer",
        "A button in the player: pause after 15 to 90 minutes, or stop at the end of the episode", OO, 2, "false");
  set_s(&playBase[13], "holdToBoost", "Hold Play/Pause for 2x",
        "Hold while playing; release to restore the previous speed", OO, 2, "false");
  set_s(&playBase[18], "bgAudio", "Play in the background",
        "The film's sound goes on when the screen locks or you leave the app", OO, 2, "false");
  set_s(&pipBase, "pictureInPicture", "Picture in Picture",
        "A film that plays goes on in a small window when you leave the app", OO, 2, "true");
  set_s(&playBase[19], "externalPlayer", "Player",
        "Another app: each stream opens in a video player you pick, such as VLC, MX Player, Nova or Vimu", EXTP, 2,
        "origin");
#if SB_PIP
  set_s(&pipAutoBase, "pipAuto", "Picture in Picture",
        "When you leave the app, the film goes on in a small window over the other apps", OO, 2, "false");
#endif
  set_s(&playBase[3], "bgTrailer", "Background trailers",
        form_touch() ? "Hold a poster: its trailer plays in the card"
                     : "A trailer plays in the focused card after a few seconds",
        OO, 2, bgt_default_on());
  set_s(&autoBase[AB_ON], "autoBest", "Play automatically", "", OO, 2, SB_BEST_ON_BY_DEFAULT ? "true" : "false");
  set_s(&autoBase[AB_MODE], "autoBestMode", "Pick", BEST_FIRST_DS, BESTM, 2, "best");
  autoBase[AB_MODE].sub = 1; /* (right under the best stream's switch while it is on: play_layout) */
  set_s(&autoBase[AB_WAIT], "autoBestWait", "Wait for all addons", WAIT_DS, OO, 2, "false");
  autoBase[AB_WAIT].sub = 1;
  set_s(&autoBase[AB_NOLANG], "autoBestNoLang", "No stream in the language", "", NOLANGM, 2, "play");
  autoBase[AB_NOLANG].sub = 1;
  set_s(&autoBase[AB_ORDER], "autoBestOrder", "Advanced ranking", "Choose what matters most, in order", ORDC_OPTS, 1,
        ORD_DEFAULT);
  autoBase[AB_ORDER].sub = 1;
  set_s(&autoBase[AB_ADDONS], "autoAddonOrder", "Addon priority", ADDONS_LATER_DS, ORDC_OPTS, 1, "");
  autoBase[AB_ADDONS].sub = 1;
  rankSig[0] = 0;
  set_s(&playBase[7], "dv7Convert", "Dolby Vision for Blu-ray copies",
#if SB_WEBOS
        "Shown in Dolby Vision, not HDR10: converted on this TV, unless the TV does it by itself",
#else
        FORM_SAYS("Their picture is converted on this TV so it shows in Dolby Vision, not HDR10",
                  "Their picture is converted on this computer so it shows in Dolby Vision, not HDR10",
                  "Their picture is converted on this device so it shows in Dolby Vision, not HDR10"),
#endif
        OO, 2, "true");
  set_s(&playBase[11], "dv5Convert", "Dolby Vision for profile 5",
        FORM_SAYS("Try remuxing when the TV does not report HDR", "Try remuxing when the screen does not report HDR",
                  "Try remuxing when the screen does not report HDR"),
        OO, 2, "false");
  set_s(&playBase[12], "dvPrefer", "Dolby Vision",
        "Auto ranks Dolby Vision streams first. Prefer HDR10 ranks HDR10 ones first and leaves Blu-ray copies as "
        "they are",
        DVPM, 2, "auto");
  set_s(&playBase[6], "bgTrailerVol", "Volume", "The sound comes up softly to this level", TVOL, 11,
        bgt_default_volume());
  set_s(&trailBase, "trailerLang", "Trailer language",
        tmdb_has_key() ? "Trailers and previews play in this language when one exists, and in English when not"
                       : "Needs a TMDB key (under Keys) or an addon whose trailers are in this language. In English when "
                         "there is none",
        TRAILL,
        sizeof TRAILL / sizeof *TRAILL, "auto");
  set_s(&trailQual, "trailerQuality", "Trailer quality",
        "Auto prefers MP4 (faster start). High prefers HLS (better seek)", TR_QUAL, 2, "mp4");
  playBase[6].sub = 1; /* (shown right under the trailers while they are on: play_layout; drawn as theirs, set in) */
  usb_row();
  set_s(&subsS[0], "subsProvider", "Preferred subtitle add-on",
        "A matching track from this add-on takes priority over subtitles in the file", subProviderOpts, 1, "");
  subs_provider_opts();
  set_s(&subsS[1], "subsOpenSubtitles", "OpenSubtitles v3",
        "Include Origin's built-in subtitle results and sync references", OO, 2, "true");
  set_s(&subsS[2], "subtitleSize", "Size", "Also in the player, under Subtitles", SIZES,
        sizeof SIZES / sizeof *SIZES, "2");
  set_s(&subsS[3], "subsColor", "Colour", "", COLORS, 6, "#ffffff");
  set_s(&subsS[4], "subsOpacity", "Opacity", "Lower lets the picture show through the words", SUBOP, 6, "100");
  set_s(&subsS[5], "subsOutlineColor", "Outline", "", OUTL, 2, "#000000");
  set_s(&subsS[6], "subsBgStyle", "Background", "How dark the box behind the words is", BGS, sizeof BGS / sizeof *BGS,
        "0");
  set_s(&subsS[7], "subsPos", "Position",
        "Moves the subtitles up or down. Also in the player. Not for a track the TV draws itself", SUBPOS,
        sizeof SUBPOS / sizeof *SUBPOS, "0");
  set_s(&subsS[8], "subsAssStyle", "Styled subtitles",
        "Signs, fonts and effects as the film\xe2\x80\x99s own ASS / SSA subtitles draw them", ASSO, 2, "styled");
  set_s(&subsS[9], "subsAutoSync", "Sync subtitles automatically",
        "Lines up a downloaded subtitle that is out of time with the film. Off keeps the timing it comes with, for "
        "add-ons that already sync theirs. You can still sync by hand in the player",
        OO, 2, "true");
  set_s(&subsS[10], "subsShown", "Subtitles shown",
        "Choose My languages or tick the languages to show. The one playing is always listed",
        SHOWO, 2, "all");
  set_s(&subsS[11], "subsEdge", "Text edge", "Outline and drop shadow are drawn in the Outline colour", EDGE,
        sizeof EDGE / sizeof *EDGE, "outline");
  set_s(&subsS[12], "subsFileFirst", "Subtitles in the file first",
        "Use a matching subtitle in the file before any add-on", OO, 2,
        "false");
  set_s(&subsS[13], "subsForced", "Forced subtitles",
        "When no other subtitle is chosen, the file\xe2\x80\x99s forced track in the language you hear", OO, 2, "true");
  set_s(&subsS[14], "subsFont", "Subtitle font", "", SUBFONT, 2, "onest");
  set_s(&subsS[15], "subsNeeded", "Subtitles only if needed",
        "Not chosen by itself when the film has audio in your preferred language (Audio settings)", OO, 2, "false");
  nsubs = 16;
#if SB_WEBOS
  set_s(&subsS[nsubs++], "subsHdrOpacity", "HDR subtitle opacity", "",
        HDRSUBOP, sizeof HDRSUBOP / sizeof *HDRSUBOP, "sdr");
#endif
  naud = 0; /* (DTS: only where the app converts it; the startup sound: only where the package has one) */
  if (SB_HAS_DTS)
    set_s(&audS[naud++], "dtsMode", "DTS sound",
          "Auto converts DTS when this TV can’t play it. Convert always tries, and plays the original sound if that "
          "fails. Off leaves DTS to the TV",
          DTSM, 3, "auto");
  if (SB_HAS_DTS)
    set_s(&audS[naud++], "truehdMode", "TrueHD sound",
          "Convert plays TrueHD as Dolby Digital 5.1. Off leaves TrueHD to the TV, for one that decodes it or passes "
          "it to a receiver",
          THDM, 2, "convert");
#if defined(__ANDROID__)
  if (!form_touch()) /* (TVs and boxes: a phone's own sound system folds surround down for its speaker and headphones;
                        the Mac and Windows fold down to the device's stereo already) */
    set_s(&audS[naud++], "audioStereo", "Stereo sound",
          "For a TV or speakers that play nothing from 5.1 or 7.1 sound: it is mixed down to two channels here. From "
          "the next film",
          OO, 2, "false");
#endif
#if SB_HAS_VOICES
  set_s(&audS[naud++], "audioVoices", "Clearer voices",
        "For a film in surround on two speakers or headphones: voices louder, effects softer. From the next film", OO,
        2, "false");
#endif
  set_s(&audS[naud++], "uiSound", "Interface sounds", "A soft click as you move between titles", OO, 2, "false");
  set_s(&audS[naud++], "uiSoundVol", "Interface sound level",
        SB_PRECISE_POINTER_NAV || form_touch() ? "Relative to system volume" : "Of the TV\xe2\x80\x99s volume", SVOL,
        10, "30");
  set_s(&prefBase[PB_AUTO], "enableDefaultAudioTrack", "Auto audio track",
        "Pick the audio language below when a film has several", OO, 2, "true");
  set_s(&prefBase[PB_LANG2], "defaultAudioTrack2", "Secondary Audio Language",
        "Used when no matching audio is available in Preferred Audio Language or the original language",
        COMMON_LANGUAGES, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "");
  prefBase[PB_LANG2].sub = 1;
  set_s(&prefBase[PB_SUBS2], "subsLang2", "Second subtitle language",
        "Used only when no matching subtitles are available in Default subtitles", COMMON_LANGUAGES,
        sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "");
  prefBase[PB_SUBS2].sub = 1;
  set_s(&prefBase[PB_LANG], "defaultAudioTrack", "Preferred Audio Language", "Preferred language for audio tracks",
        COMMON_LANGUAGES + 1, sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES - 1, "eng");
  set_s(&prefBase[PB_BEST], "__bestLang", "Prefer audio", "Over a higher resolution", OO, 2,
        "false"); /* (no stored key: it is autoBestRank lang / picture) */
  prefBase[PB_BEST].sub = 1;
  set_s(&prefBase[PB_ORIG], "forceOrigAudio", "Force original language",
        "A title in the language it was made in when a stream has it. Otherwise the default language", OO, 2, "false");
  set_s(&prefBase[PB_SUBS], "subsLang", "Subtitles", "Chosen by itself when a film starts", COMMON_LANGUAGES,
        sizeof COMMON_LANGUAGES / sizeof *COMMON_LANGUAGES, "eng");
  static Opt reso[sizeof RESO / sizeof *RESO]; /* (its first choice names what the app runs on) */
  memcpy(reso, RESO, sizeof reso);
  reso[0].lb = FORM_SAYS("Best this TV can show", "Best fit for this computer", "Best for this device");
  set_s(&prefBase[PB_RES], "prefRes", "Resolution", "The highest picture autoplay picks", reso, 4, "auto");
  set_s(&prefBase[PB_QUAL], "prefQuality", "Source quality",
        "Unticked types are only played when nothing else is found", QUALO, 4, QUAL_ALL);
  set_s(&prefBase[PB_SIZE], "prefMaxGB", "Largest file",
        "Larger files are only played when nothing else is found. For a slow line or limited data", MAXGBO, NMAXGB,
        "0");
  set_act(&prefBase[PB_WORDS], "__avoid", "Words to avoid", avoid_said());
  set_s(&prefBase[PB_TYPE], "prefStreamType", "Stream type",
        "The order Autoplay prefers Debrid, Direct and P2P streams in. Never P2P keeps P2P out of autoplay, "
        "not out of the list",
        STYPEO, sizeof STYPEO / sizeof *STYPEO, "both");
  set_s(&prefBase[PB_ONLY], "streamOnly", "Sources in these languages only",
        "Tick the languages to list and play. Sources that name no language, or are multi-audio, stay", ONLYO, 1, "all");
  /* Appearance, row by row: Screensaver only where there is one (a TV), Interface size on a desktop, Text size on a
     TV (a phone follows the system's text size) */
  nlook = 0;
  set_s(&lookS[nlook++], "accent", "Accent colour", "Dynamic: the colours of the title you open", ACCENT_OPTS, 20,
        "logo");
  if (!form_touch()) /* (a phone's cards are the addons' posters) */
    set_s(&lookS[nlook++], "posterCards", "Poster cards",
          "The posters your addons give, or each title\xe2\x80\x99s wide picture cut to fit the card", POSC, 2,
          "original");
  set_s(&lookS[nlook++], "cwCards", "Continue Watching cards",
        "Wide pictures, or vertical posters as in the other rows. The episode that plays shows on both", CWC, 2,
        "wide");
  set_s(&lookS[nlook++], "cwNext", "Next episodes in Continue Watching",
        "Series you started stay in Continue Watching with their next episode, for as long as you choose", CWN, 4,
        "365");
  set_s(&upcomingBase, "cwUpcoming", "Upcoming episodes",
        "A series you are up to date with stays in Continue Watching, counting down to its next episode", OO, 2,
        "true");
  lookS[nlook++] = upcomingBase;
  set_s(&lookS[nlook++], "homeNext", "Next episodes row",
        "The next episodes to watch get a row of their own on Home. Continue Watching keeps what you paused", OO, 2,
        "false");
  set_s(&lookS[nlook++], "homeMyList", "My List on Home",
        "A row of the films and series you saved, right under Continue Watching", OO, 2, "false");
  if (!form_touch()) {
    static const Opt BROWSE[] = { { "original", "Original" },
                                  { "filters", "Original + filters" },
                                  { "sidebar", "Left menu + filters" } };
    static const Opt FILTERS[] = { { "auto", "Automatic" }, { "show", "Always show" }, { "hide", "Always hide" } };
    set_s(&lookS[nlook++], "browseLayout", "Filter panel style",
          "Original + filters shows a bar on the Catalogue tab only. Left menu + filters opens a side panel on "
          "Catalogue, Series and Movies",
          BROWSE, 3, "original");
    set_s(&lookS[nlook++], "browseFilters", "Browse filters", "Automatic shows filters on browsing pages only", FILTERS,
          3, "auto");
  }
  set_s(&lookS[nlook++], "libPick", "Pick for me in My List", "A button that opens one of your titles at random", OO, 2,
        "true");
#if SB_WATCH_NEXT && !SB_WEBOS /* (there it is a page of its own: card_opts) */
  if (plat_watch_next_ok())
    set_s(&lookS[nlook++], "watchNextRow", "Continue Watching on the TV's home screen",
          "What you are watching, in the launcher's own row. Not shown while a profile or a PIN is asked for", OO, 2,
          "false");
#endif
#if SB_SHORTCUTS
  if (form_touch())
    set_s(&lookS[nlook++], "iconTitle", "Name the title on the app's icon",
          "Holding the app's icon shows what you were watching. Anyone with the phone in hand can see it", OO, 2,
          "false");
#endif
  if (!form_touch()) /* (a phone's page is another) */
    set_s(&lookS[nlook++], "titleHide", "Title page shows",
          "Untick what you do not want on the page of a film or series", PAGEO, 4, "");
  set_s(&lookS[nlook++], "reduceMotion", "Reduce motion", "Stop automatic slides and card shine", OO, 2, "false");
  if (!form_touch()) /* (no card has the focus under a finger) */
    set_s(&lookS[nlook++], "cardGrow", "Cards grow",
          "The selected card gets larger, or opens. Off: it keeps its size, with an outline", OO, 2, "true");
  set_s(&lookS[nlook++], "posterShine", "Card shine", "The light that sweeps across a focused card", OO, 2, "true");
  lookS[nlook - 1].off = motion_reduced(); /* (Reduce motion stops it: greyed, and shown Off) */
  if (form_touch())
    nlook--; /* (no card has the focus on a phone: no such row) */
  if (saver_allowed())
    set_s(&lookS[nlook++], "ssDelay", "Screensaver",
          "After a while without a key, the titles of the moment fill the screen", SS_OPTS, 5, "5");
#if SB_WINDOWED
  set_s(&lookS[nlook++], "uiScale", "Interface size", "Smaller fits more on the screen, larger is easier to read", UISC,
        6, "100");
#else
  if (!form_touch())
    set_s(&lookS[nlook++], "uiScale", "Text size", "Larger is easier to read from across the room", UITV, 3, "100");
#endif
#if SB_SCREEN_FIT
  if (!form_touch())
    set_s(&lookS[nlook++], "screenFit", "Screen fit",
          "For a TV that cuts the edges off: bring the app in until the white frame shows on all four sides", FITO, 6,
          "0");
#endif
  /* Tabs: each Discover tab, in the bar's order (Home, Search and My List are always there). Catalogue and Anime keep
     the keys they had under Appearance, so a choice made there stays */
  set_s(&tabS[0], "showsTab", "Shows", "", OO, 2, "true");
  set_s(&tabS[1], "moviesTab", "Movies", "", OO, 2, "true");
  set_s(&tabS[2], "animeTab", "Anime", "Anime in its own tab. Uses Anime Kitsu on this device.", OO, 2, "false");
  set_s(&tabS[3], "catalogueTab", "Catalogue", "Collections and your addons\xe2\x80\x99 catalogues in their own tab",
        OO, 2, "true");
  set_s(&tabS[4], "liveTab", "Live TV", "Shown when an addon offers a Live TV catalogue, or you add a playlist", OO, 2,
        "false");
  set_s(&videosBase, "videosTab", "Videos", "Shown when an addon brings YouTube videos and channels", OO, 2, "true");
  tabS[5] = videosBase;
  live_addon_opts();
  /* language names are shown in their own language, never translated */
  set_s(&langS[0], "uiLang", "Language", "The app changes to it at once", NULL, 0, "auto");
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
  ROWS_PAGES(p) rows_opts(p);
  search_opts();
#if SB_WEBOS
  card_opts();
#endif
  nlang = lang_opts();
  nkeys = keys_opts();
  naddons = addon_opts();
  nrecs = recs_opts();
  set_act(&acctS[0], "__logout", "Log out", "");
  nprofs = prof_opts();
  nabout = about_opts();
  set_act(&linkS[0], "__pageHome", "Home rows", "Choose the addons, their catalogues and the order");
  set_act(&linkS[1], "__pageCatalogue", "Catalogue rows", "Choose the addons, their catalogues and the order");
  set_act(&advS, "__adv", "Advanced", "Rarely needed");
  advS.say = 1;
  find_rows();
  play_layout();
  building = 0;
  built = 1;
  pages_again();
  find_again();
  best_caps_probe(caps_known, NULL); /* (the Dolby Vision row, once the TV has said) */
}
/* ---- the pages: the rows made above, each in the place setmap.c gives it ---- */
static int oneN = 1, linkN = 2;
static const struct {
  Setting *s;
  int *n;
  int pg; /* where a row without a place goes, last, under Other */
} LISTS[] = { { prefS, &nprefs, PG_SOURCE },
              { autoS, &nautos, PG_SOURCE },
              { playS, &nplays, PG_PLAY },
              { subsS, &nsubs, PG_SUBS },
              { audS, &naud, PG_AUDIO },
              { recsS, &nrecs, PG_HOME },
              { lookS, &nlook, PG_LOOK },
              { tabS, &ntabs, PG_TABS },
              { homeS, &rowsPg[ROWS_HOME].n, PG_HOMEROWS },
              { catalogueS, &rowsPg[ROWS_CATALOGUE].n, PG_CATROWS },
#if SB_WEBOS
              { cardS, &ncards, PG_CARDS },
#endif
              { searchS, &nsearch, PG_TABS },
              { langS, &nlang, PG_LOOK },
              { profS, &nprofs, PG_PROFILE },
              { acctS, &oneN, PG_PROFILE },
              { addonS, &naddons, PG_ADDONS },
              { perfS, &perfN, PG_ABOUT },
              { keyS, &nkeys, PG_KEYS },
              { supS, &nabout, PG_ABOUT },
              { linkS, &linkN, PG_HOME },
              { findS, &nfind, PG_FIND } };
#define POOL_MAX (MAX_ADDON_ROWS + 2 * HOME_ADDON_MAX + 400)
static PgRow rowPool[POOL_MAX];
static unsigned hash_s(const char *s, unsigned h);
static void close_pick(void);
#define PLACE(at) ((at) * 2 + 1) /* (even ones are between two places) */
static void row_place(Setting *o, int fallback) {
  for (int p = 0; p < PG_N; p++) {
    const MapPage *m = setmap_page(p);
    for (int i = 0; i < m->n; i++)
      if (m->row[i].k && setmap_match(m->row[i].k, o->k)) {
        o->pg = (short)(p + 1);
        o->at = (short)PLACE(i);
        o->nlb = m->row[i].lb;
        o->say = (short)m->row[i].say;
        if (m->row[i].sub)
          o->sub = m->row[i].sub > 0;
        return;
      }
  }
  const MapPage *m = setmap_page(fallback);
  int i = 0;
  while (i < m->n && (m->row[i].k || m->row[i].lb))
    i++; /* (before Advanced) */
  o->pg = (short)(fallback + 1);
  o->at = (short)(PLACE(i) - 1);
}
static const char *row_group(const MapPage *m, int at,
                             int *adv) { /* the heading over a place; adv: it is in Advanced */
  const char *g = NULL;
  *adv = 0;
  for (int i = 0; i < m->n && PLACE(i) < at; i++)
    if (!m->row[i].k) {
      g = m->row[i].lb;
      *adv = !g;
    }
  return at & 1 ? g : g ? "Other" : NULL;
}
static int sec_step(int sec, int from, int dir) { /* the next page in a section's list, or -1 */
  for (int i = from + dir; i >= 0 && i < ncat; i += dir)
    if (cats[i].sec == sec && cats[i].up < 0)
      return i;
  return -1;
}
static int cat_listed(int c) { /* the page of the list this one belongs to: itself, or the one it opens from */
  int up = cats[c].up < 0 ? -1 : cat_of(cats[c].up);
  return up < 0 ? c : up;
}
/* the lists of rows changed: every page again, the focus kept on its page and its row */
static void pages_again(void) {
  if (building || !built) /* (an answer before Settings were ever open) */
    return;
  int had = ncat > 0, id = had ? cats[S.cat].id : PG_PLAY, shown = had ? cats[S.shown].id : PG_PLAY, used = 0;
  int held = had && S.idx >= 0 && S.idx < cats[S.cat].n;
  unsigned kh = held ? cats[S.cat].row[S.idx].kh : 0;
  for (int l = 0; l < (int)(sizeof LISTS / sizeof *LISTS); l++)
    for (int i = 0; i < *LISTS[l].n; i++)
      if (!LISTS[l].s[i].pg)
        row_place(&LISTS[l].s[i], LISTS[l].pg);
  ncat = 0;
  for (int p = 0; p < PG_N; p++) {
    const MapPage *m = setmap_page(p);
    Cat *c = &cats[ncat];
    const char *last = NULL;
    PgRow *row = rowPool + used;
    int n = 0, main = -1;
    for (int l = 0; l < (int)(sizeof LISTS / sizeof *LISTS); l++) /* this page's, by their places */
      for (int i = 0; i < *LISTS[l].n && used + n < POOL_MAX - 1; i++) {
        Setting *o = &LISTS[l].s[i];
        if (o->pg != p + 1)
          continue;
        int j = n++;
        for (; j && row[j - 1].o->at > o->at; j--)
          row[j] = row[j - 1];
        row[j] = (PgRow){ .o = o, .kh = hash_s(o->k, 3) };
      }
    if (!n)
      continue;
    for (int i = 0; i < n; i++) {
      int adv;
      const char *g = row_group(m, row[i].o->at, &adv);
      if (adv && main < 0) { /* the row that opens the rest */
        main = i;
        memmove(&row[i + 1], &row[i], (size_t)(n++ - i) * sizeof *row);
        row[i] = (PgRow){ .o = &advS, .h = "", .kh = 1 };
        continue;
      }
      row[i].grp = g;
      if (g && g != last)
        row[i].h = last = g;
    }
    *c = (Cat){
      .lb = m->lb, .ic = m->ic, .ds = m->ds, .prev = m->prev, .id = p, .sec = m->sec, .up = m->up, .row = row
    };
    c->all = n;
    c->n = main < 0 || advOpen[p] ? n : main + 1;
    if (p == PG_WETRAKR && !wetrakr_connected())
      c->prev = NULL;
    used += n;
    ncat++;
  }
  S.dirty = 1;
  int c = cat_of(id), sh = cat_of(shown);
  if (c < 0) { /* its page went: the first of its section */
    c = sec_step(setmap_page(id)->sec, -1, 1);
    c = c < 0 ? 0 : c;
    if (S.zone == 2)
      close_pick();
    if (S.zone == 1)
      S.zone = 0;
    held = 0;
    S.idx = 0;
  }
  S.cat = c;
  S.shown = sh < 0 ? c : sh;
  if (!held)
    return;
  for (int i = 0; i < cats[c].n; i++)
    if (cats[c].row[i].kh == kh) {
      S.idx = i;
      return;
    }
  if (S.idx >= cats[c].n)
    S.idx = cats[c].n - 1;
  if (S.zone == 2)
    close_pick(); /* (the row whose choices were open) */
}
static const char *cur_val(const Setting *o) {
  if (is_adv(o))
    return ncat && advOpen[cats[S.shown].id] ? "1" : "0";
  if (!strcmp(o->k, "__profcolor")) { /* the colour of the profile in use: kept with the profile, not in the settings */
    static char c[8];
    NvProfile p;
    snprintf(c, sizeof c, "%s", o->d);
    for (int i = 0; i < prof_count(); i++)
      if (prof_get(i, &p) && p.index == prof_current())
        snprintf(c, sizeof c, "%06X", p.color & 0xFFFFFFu);
    return c;
  }
  if (!strcmp(o->k, "__bestLang"))
    return rank_by_lang() ? "true" : "false";
  if (!strcmp(o->k, "homeFrom"))
    return sb_home_from() == HOME_FROM_ACCOUNT ? "account" : "here";
  const RowsPage *rp = rows_addon_row(o);
  if (rp) { /* (a choice made before an addon's installations were told apart is for all of them: the first one's) */
    const char *saved = sb_home_addon(rp->at);
    for (int i = 1; *saved && i < o->nopts; i++)
      if (sb_home_addon_is(rp->at, o->opts[i].v))
        return o->opts[i].v;
    return saved;
  }
  if (rows_order_row(o) || rows_ticks_row(o) || is_own_ticks(o))
    return "";
  if (!strcmp(o->k, "autoAddonOrder"))
    return ""; /* (its words are val_text's, made again with prioGen; the stored list is long to compare every frame) */
  if (!strcmp(o->k, "autoBest"))
    return best_switch_on() ? "true" : "false"; /* (what Play uses: unset or "" is the platform's default) */
  if (!strcmp(o->k, "posterShine") && motion_reduced())
    return "false"; /* (Reduce motion stops it, whatever the switch held) */
  if (!strcmp(o->k, "reduceMotion"))
    return motion_reduced() ? "true" : "false"; /* (never set: what the system says) */
  const char *v = store_get(o->k, o->d);
  if (!strcmp(o->k, "subsFont") && !strcmp(v, "system")) { /* the family is part of the value: a new one is a change */
    static char sys[96];
    char fam[72];
    if (!subfont_system_ok(fam, sizeof fam))
      return "onest"; /* its file is gone: Onest, as the player draws it */
    snprintf(sys, sizeof sys, "system:%s", fam);
    return sys;
  }
  return o == &lookS[0] && !strcmp(v, "duo") ? "adaptive" : v;
}
static int is_switch(const Setting *o) {
  return !o->action && !o->info && o->nopts == 2 && !strcmp(o->opts[0].v, "true") && !strcmp(o->opts[1].v, "false");
}
static int is_sub_look(const Setting *o) { /* one the subtitles' preview shows */
  static const char *const K[] = { "subtitleSize", "subsColor",   "subsEdge", "subsOutlineColor",
                                   "subsBgStyle",  "subsOpacity", "subsPos" };
  for (size_t i = 0; i < sizeof K / sizeof *K; i++)
    if (!strcmp(o->k, K[i]))
      return 1;
  return 0;
}
static float pick_top(const Setting *o) { /* what stands over the choices of a setting */
  return o == &lookS[0] ? LOOK_PICK_H : is_sub_look(o) ? SUBS_H + 12 : ordMode ? ORD_HINT_H : 0;
}
/* what the keys do on the row in focus: the hints at the bottom say no more than that */
enum { HINT_LIST, HINT_SWITCH, HINT_OPEN, HINT_DO, HINT_NONE };
static int row_hint(void) {
  if (wnBtn && cats[S.cat].id == PG_ABOUT)
    return HINT_OPEN; /* What's new */
  if (S.idx < 0 || S.idx >= cats[S.cat].n)
    return HINT_NONE;
  const Setting *o = cats[S.cat].row[S.idx].o;
  if (o->off || o->info)
    return HINT_NONE;
  if (!strcmp(o->k, "autoBestOrder") || !strcmp(o->k, "autoAddonOrder") || rows_order_row(o) || is_ticks(o) ||
      rows_ticks_row(o) || is_own_ticks(o) || !strcmp(o->k, "uiLang") || is_track_language(o) || is_font_row(o))
    return HINT_LIST;
  return is_adv(o) || is_link(o) ? HINT_OPEN : o->action ? HINT_DO : is_switch(o) ? HINT_SWITCH : HINT_LIST;
}
static const char *tail(const Setting *o) { /* an action's words on the right: a page to open has only the arrow */
  return is_adv(o) ? T(cur_val(o)[0] == '1' ? "Hide" : "Show") : is_link(o) ? "" : NULL;
}
static const char *val_text(const Setting *o, char *buf, size_t cap) {
  if (tail(o))
    return tail(o);
  if (o->off)
    return !strcmp(o->k, "posterShine") || !strcmp(o->k, "persistentCachePct") ? T("Off") : T("No drive");
  if (!strcmp(o->k, "autoBestOrder")) {
    if (!rank_custom())
      return T("Off");
    int d[6];
    ord_parse(store_get("autoBestOrder", ORD_DEFAULT), d);
    snprintf(buf, cap, "%s, %s, %s\xe2\x80\xa6", T(ORDC[d[0]].sh), T(ORDC[d[1]].sh), T(ORDC[d[2]].sh));
    return buf;
  }
  const RowsPage *rp = rows_order_row(o);
  if (rp) {
    snprintf(buf, cap, "%d", rp->ordN);
    return buf;
  }
  if (is_svc_ticks(o)) {
    snprintf(buf, cap, "%s", T("Off"));
    int n = cJSON_GetArraySize(store_node(SERVICES_KEY));
    if (n)
      snprintf(buf, cap, "%d", n);
    return buf;
  }
  if ((rp = rows_ticks_row(o)) || is_own_ticks(o)) {
    char a[12], b[12];
    int all = nsearchFrom, on = 0;
    if (rp)
      on = rows_shown_of(rp, o->k + strlen(rp->ticks), &all);
#if SB_WEBOS
    else if (is_card_ticks(o)) {
      on = cards_ticked();
      all = ncardRows;
    }
#endif
    else
      for (int i = 0; i < nsearchFrom; i++)
        on += from_ticked(i);
    snprintf(a, sizeof a, "%d", on);
    snprintf(b, sizeof b, "%d", all);
    snprintf(buf, cap, "%s", on ? T2("{a} of {n} on", "a", a, "n", b) : T("Off"));
    return buf;
  }
  if (!strcmp(o->k, "autoAddonOrder")) { /* the first ones, as many as fit beside the row's words */
    char b[400], t[404];
    size_t n = 0;
    buf[0] = 0;
    for (int i = 0; i < prioN && i < 3; i++) {
      n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", i ? ", " : "", prioAds[i].name);
      snprintf(t, sizeof t, "%s%s", b, i + 1 < prioN ? "\xe2\x80\xa6" : "");
      if (i && (strlen(t) >= cap || text_width(t, 26, 600, 0) > 400))
        break;
      snprintf(buf, cap, "%s", t);
    }
    for (n = strlen(prioAds[0].name); n > 1 && text_width(buf, 26, 600, 0) > 400;) { /* one long name: cut */
      do
        n--;
      while ((prioAds[0].name[n] & 0xC0) == 0x80);
      snprintf(buf, cap, "%.*s\xe2\x80\xa6", (int)n, prioAds[0].name);
    }
    return buf;
  }
  const char *cur = cur_val(o);
  if (!strcmp(o->k, "subsFont") && !strncmp(cur, "system:", 7)) {
    snprintf(buf, cap, "%s", cur + 7); /* a family's own name: not translated */
    return buf;
  }
  if (is_only_filter(o) && !strcmp(cur, "custom")) { /* the languages chosen, by name */
    const cJSON *list = store_node("streamOnlyLangs"), *e;
    size_t n = 0;
    buf[0] = 0;
    cJSON_ArrayForEach(e, (cJSON_IsArray(list) ? list : NULL)) {
      const char *nm = cJSON_IsString(e) ? subs_lang_name(e->valuestring) : NULL;
      if (cJSON_IsString(e) && language_offered(o, e->valuestring) && n + 8 < cap)
        n += (size_t)snprintf(buf + n, cap - n, "%s%s", n ? ", " : "", nm ? T(nm) : e->valuestring);
    }
    return buf[0] ? buf : T("Custom");
  }
  if (is_sub_filter(o) && !strcmp(cur, "custom"))
    return T("Custom");
  if (is_ticks(o)) {
    unsigned m = tick_mask(o, cur);
    if (m == 15u)
      return T("All");
    if (!m)
      return T("None");
    size_t n = 0;
    buf[0] = 0;
    if (o->opts == PAGEO) { /* (their names are too long for the row) */
      for (int i = 0; i < 4; i++)
        n += m >> i & 1u;
      snprintf(buf, cap, "%d/4", (int)n);
      return buf;
    }
    for (int i = 0; i < 4; i++)
      if (m >> i & 1u)
        n += (size_t)snprintf(buf + n, cap - n, "%s%s", n ? ", " : "", T(o->opts[i].lb));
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
static int find_edit(void);
/* a new category's settings come in from the side the focus moved to */
static void show_cat(int i, int dir) {
  if (cats[i].id == PG_FIND)
    find_again(); /* (each with its value as it is now) */
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~(SCROLL_OPTIONS | SCROLL_CHOICES);
  tween_set(&S.optsY, 0);
#endif
  i = S.cat;
  S.tab = cats[i].sec;
  if (S.tab < SEC_N) {
    S.sec = S.tab;
    S.was[S.sec] = cats[cat_listed(i)].id;
  }
  S.shown = i;
  S.optsAt = app_now();
  S.optsDir = dir;
  S.dirty = 1;
  S.raShown = -1;
}
static Scroller phS[3];
/* to a page: zone 0 its name in the list, 1 a row of it */
static void go_page(int i, int zone, int idx, int dir) {
  if (i < 0)
    return;
  S.cat = i;
  S.zone = zone;
  S.idx = idx < cats[i].n ? idx : cats[i].n - 1;
  show_cat(i, dir);
}
static void go_tab(int t) { /* a section, on the page it was left on; or Find a setting */
  int c = cat_of(t < SEC_N ? S.was[t] : PG_FIND), dir = t > S.tab ? 1 : -1;
  if (c < 0 || cats[c].sec != t)
    c = sec_step(t, -1, 1);
  go_page(c, 3, 0, dir);
}
/* out of a page's rows: to its name in the list, to the row that opened it, or to the sections */
static void rows_back(void) {
  const Cat *c = &cats[S.cat];
  if (c->id == PG_FIND)
    S.zone = 3;
  else if (c->up < 0 || cat_of(c->up) < 0)
    S.zone = 0;
  else {
    int id = c->id, up = cat_of(c->up), j = 0;
    while (j < cats[up].n - 1 && cats[up].row[j].o != &linkS[id == PG_CATROWS])
      j++;
    go_page(up, 1, j, -1);
  }
}
/* the rows that open something in place: Advanced, and a page of its own. 1: it was one */
static int row_opens(const Setting *o) {
  if (is_adv(o)) {
    advOpen[cats[S.cat].id] ^= 1;
    sound_play(SND_TOGGLE);
    pages_again();
    return 1;
  }
  if (!is_link(o))
    return 0;
  go_page(cat_of(o == linkS ? PG_HOMEROWS : PG_CATROWS), 1, 0, 1);
  scroller_set(&phS[1], 0);
  return 1;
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
        sb_fmt_date(pe, d, sizeof d);
        snprintf(prem, sizeof prem, "%s", T1("Premium until {d}", "d", d));
      }
    }
  }
  if (acct_is_nuvio())
    snprintf(prem, sizeof prem, "Nuvio  \xc2\xb7  %s", prof_name());
  else if (prof_current()) {
    size_t l = strlen(prem);
    snprintf(prem + l, sizeof prem - l, "%s%s", l ? "  \xc2\xb7  " : "", prof_name());
  } /* (a Stremio account's profile, after its Premium date) */
  snprintf(S.acct, sizeof S.acct, "%s%s%s", email && *email ? email : T("Signed in"), prem[0] ? "  ·  " : "", prem);
  findQuery[0] = 0;
  findFrom = 0;
  phGo = -1;
  ncat = 0;
  S.cat = S.shown = S.idx = S.zone = 0;
  memset(advOpen, 0, sizeof advOpen);
  for (int i = 0; i < SEC_N; i++)
    S.was[i] = -1;
  build();
  *tvList = 0;
  ordMode = 0;
  ordLift = -1;
  S.zone = 0;
  S.quick = 0;
  S.cat = cat_of(PG_PLAY);
  S.idx = 0;
  S.pick = -1;
#if SB_PRECISE_POINTER_NAV
  pointerScroll = 0;
#endif
  show_cat(S.cat, 1);
  tween_set(&S.catsY, 0);
  tween_set(&S.optsY, 0);
  tween_set(&S.pickY, 0);
  tween_set(&S.pkA, 0);
  tween_set(&S.pkX, 0);
  tween_set(&S.tabW, 0);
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
  int saved = sb_logout();
  board_invalidate_all();
  if (acct_restore_kept())
    acct_landed();
  else
    app_go(SCR_LOGIN, NULL, 1);
  if (!saved)
    toast(T("Sign-out could not be saved. Retrying…"), 6000, NULL);
} /* (the other account, if one is kept, carries on) */
static void addon_rows_again(void) { /* the focus stays on its addon, or on the row that takes its place */
  naddons = addon_opts();
  subs_provider_opts();
  tabs_refresh();
  rows_refresh();
}
void settings_addons_changed(void) {
  if (SCR != SCR_SET)
    return; /* (made when it opens) */
  addon_rows_again();
  S.dirty = 1;
}
static void on_sync_addons(int changed, void *ud) {
  (void)ud;
  toast(T(changed > 0       ? "Addons updated"
          : !changed        ? "Addons up to date"
          : acct_is_nuvio() ? "Couldn\xe2\x80\x99t reach Nuvio"
                            : "Couldn\xe2\x80\x99t reach Stremio"),
        changed < 0 ? 3000 : 2000, NULL);
  if (changed > 0)
    board_addons_changed();
  addon_rows_again();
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
  char body[800];
  snprintf(body, sizeof body, "%s", T("You will need to sign in again on this device."));
  if (!acct_is_nuvio() && sp_count() > 1) { /* (nothing else has these: Stremio knows only the account's own profile) */
    size_t n = strlen(body);
    snprintf(body + n, sizeof body - n, " %s",
             T("The other profiles made on this device are deleted, with their lists and watch progress. Signing in "
               "again does not bring them back."));
  }
  confirm_show(T("Log out?"), body, T("Log out"), T("Cancel"), on_logout_asked, NULL);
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
/* Settings > Tabs: the bar's words come and go (a tab's page that was open, or that Back returns to, is left by
   app_go). The Anime tab also keeps the Kitsu addon on this device (not in the account), and the recommendations
   leave anime out of Shows and Movies */
static void tabs_changed(const char *k) {
  if (strcmp(k, "showsTab") && strcmp(k, "moviesTab") && strcmp(k, "animeTab") && strcmp(k, "catalogueTab") &&
      strcmp(k, "liveTab") && strcmp(k, "videosTab") && strcmp(k, "filesTab"))
    return;
  topnav_relayout();
  if (!strcmp(k, "videosTab"))
    board_live_changed(); /* (Live TV has their channels while the tab is off) */
  if (strcmp(k, "animeTab"))
    return;
  int on = app_anime_on();
  anime_addon_set(on);
  recs_set_no_anime(on);
  board_anime_changed();
  if (!on)
    board_anime_off();
}
/* A language choice and a late Auto locale both refresh text and rebuild the current Settings page. */
/* The app's language was changed by hand. The sound and the subtitles keep theirs: the first start took them from the
   device, so an English TV set to Spanish goes on in English. Told when both are still in one language that is not the
   app's (Portuguese is one language here: sound has no code of Brazil's) */
static int same_lang(const char *a, const char *b) {
  char x[8];
  const char *kin = subs_lang_fallback(subs_lang_canon(a, x, sizeof x));
  return subs_lang_match(a, b) || (kin && subs_lang_match(kin, b));
}
static void media_langs_note(void) {
  const char *audio = store_get("defaultAudioTrack", ""), *subs = store_get("subsLang", ""), *name;
  char ui[8];
  subs_lang_canon(i18n_lang(), ui, sizeof ui);
  if (!*audio || strcmp(store_get("enableDefaultAudioTrack", "true"), "true") || !same_lang(audio, subs) ||
      same_lang(audio, ui) || !(name = subs_lang_name(audio)))
    return;
  toast(T1("Sound and subtitles are still in {lang}: Settings \xe2\x80\xba Audio", "lang", i18n_lang_said(name)), 7000,
        NULL);
}
void settings_reload_language(const char *lang) {
  i18n_init(plat_asset_dir(), lang);
  text_set_rtl(i18n_rtl());
  text_gc();
  board_invalidate(); /* (the rows' titles are made in the language: every page of rows) */
  board_kinds_stale();
  board_catalogue_stale();
  board_live_changed();
  if (SCR == SCR_SET) {
    int id = cats[S.cat].id, i = S.idx, z = S.zone;
    unsigned char adv[PG_N];
    memcpy(adv, advOpen, sizeof adv);
    enter(NULL);
    memcpy(advOpen, adv, sizeof advOpen);
    pages_again();
    go_page(cat_of(id), z == 2 ? 1 : z, i, 0);
    S.enterAt = app_now() - 10;
  }
}
/* Interface size (#44) and a TV's Text size: below 100 % a desktop's canvas grows by 1/z (everything smaller, more
   room); above it running text grows (ui/text.c) and the page keeps its layout */
void settings_ui_size_apply(int pct) {
  if (pct < 50 || pct > 150)
    pct = 100;
#if SB_ADAPTIVE_LAYOUT
  gfx_set_ui_zoom(pct < 100 ? pct / 100.0f : 1); /* the canvas again, as a window resize does */
  img_set_draw_scale(gfx_scale());
  form_safe_refresh();
#endif
  text_set_zoom(pct > 100 ? pct / 100.0f : 1);
  text_gc();
  i18n_bump_gen(); /* the screens' own measurements (kept per language generation) are made again */
  board_invalidate(); /* Home and Library laid out again at the new size */
  topnav_relayout(); /* the tabs' words measured again */
}
#if SB_WINDOWED
/* Command (a Mac) or Control (a PC) with + and -: Interface size a step larger or smaller; with 0, as designed */
void settings_ui_size_step(int dir) {
  int n = sizeof UISC / sizeof *UISC, cur = atoi(store_get("uiScale", "100")), at = -1, to = -1;
  for (int i = 0; i < n; i++)
    if (atoi(UISC[i].v) == cur)
      at = i;
  for (int i = 0; i < n; i++)
    if (!strcmp(UISC[i].v, "100"))
      to = i;
  if (dir && at >= 0) /* (the list runs from the largest down) */
    to = dir > 0 ? (at > 0 ? at - 1 : at) : (at < n - 1 ? at + 1 : at);
  if (to == at)
    return;
  store_set("uiScale", UISC[to].v);
  S.dirty = 1;
  settings_ui_size_apply(atoi(UISC[to].v));
  char msg[96];
  snprintf(msg, sizeof msg, "%s %s", T("Interface size"), UISC[to].lb);
  toast(msg, 1500, NULL);
}
#endif
/* Screen fit: the drawing comes in at once, and the pictures are made again at their new size */
static void screen_fit_set(const char *v) {
  if (form_touch())
    return;
  gfx_set_screen_fit(atoi(v) / 100.0f);
  img_set_draw_scale(gfx_scale());
}
/* The choices a log is read against, said at the start and when the debug logs are switched on. Named one by one: an
   address, a key or a PIN must never get into a log that is shared */
void settings_log(void) {
  static const char *const K[] = { "uiLang",       "autoBest",          "resumeLast",
                                   "bingeWatch",   "defaultAudioTrack", "defaultAudioTrack2",
                                   "subsLang",     "subsLang2",         "subsNeeded",
                                   "subsAutoSync", "trailerQuality",    "dvPrefer" };
  if (!debug_logs_on())
    return;
  fprintf(stderr, "[setup] Origin %s; settings changed from the usual:", update_current());
  int n = 0;
  for (size_t i = 0; i < sizeof K / sizeof *K; i++) {
    const char *v = store_get(K[i], NULL);
    if (v && *v)
      fprintf(stderr, "%s %s=%.24s", n++ ? "," : "", K[i], v);
  }
  fprintf(stderr, "%s\n", n ? "" : " none");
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
    settings_reload_language(v);
    return 1;
  }
  store_set(k, v);
  S.dirty = 1;
  if (!strcmp(k, "uiScale"))
    settings_ui_size_apply(atoi(v));
  if (!strcmp(k, "screenFit"))
    screen_fit_set(v);
  tabs_changed(k);
#if SB_WEBOS
  perf_changed(k);
#endif
  if (!strcmp(k, "cwCards") || !strcmp(k, "cwUpcoming") || !strcmp(k, "cwNext"))
    board_cw_stale(); /* the row's cards take the new shape */
  if (!strcmp(k, "homeMyList") || !strcmp(k, "homeNext"))
    board_invalidate(); /* Home's rows again, with My List or without it */
  if (!strncmp(k, "browse", 6))
    board_filters_changed();
  if (!strcmp(k, "netLogs"))
    net_logs_set(v);
  if (!strcmp(k, "debugLogs")) {
    debug_logs_set(v);
    settings_log();
    acct_log("debug logs switched");
  }
  if (!strcmp(k, "updAuto"))
    upd_auto_set();
  if (!strncmp(k, "recsLang", 8) && k[8] >= '1' && k[8] <= '8' && !k[9]) {
    recs_langs_tidy(k[8] - '1', v);
    recs_rows_again();
  } /* no language twice; the rows for more languages come and go */
  if (!strcmp(k, "bingeWatch"))
    store_set("enableNextVideo", v);
  if (!strcmp(k, "bgTrailer") || !strcmp(k, "bingeWatch") || !strcmp(k, "autoBestMode") || !strcmp(k, "autoBestRank") ||
      !strcmp(k, "autoBestNoLang") || !strcmp(k, "autoBestOrder") || !strcmp(k, "defaultAudioTrack") ||
      !strcmp(k, "forceOrigAudio") || !strcmp(k, "enableDefaultAudioTrack") || !strcmp(k, "prefRes") ||
      !strcmp(k, "prefQuality") || !strcmp(k, "prefMaxGB") || !strcmp(k, "prefStreamType") || !strcmp(k, "dvPrefer"))
    play_layout();
  if (!strcmp(k, "accent"))
    accent_apply();
  if (!strcmp(k, "imgMemory"))
    pictures_room();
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
  perf_tick();
#endif
  if (rank_refresh()) { /* (a setting changed from elsewhere: the casting, the Audio page) */
    play_layout();
    S.dirty = 1;
  }
  /* (the row's words are made here, translated, with the kept speed in them) */
  char d[192];
  if (best_speed_busy())
    snprintf(d, sizeof d, "%s", T("Testing your speed. Stay here a few seconds"));
  else if (best_switch_on() && best_net_mbps() > 0) /* (on but never measured: the words of the switch alone) */
    snprintf(d, sizeof d, "%s",
             T1("Set for {n} Mbps. New network? Switch off and on again", "n", store_get("netMbps", "0")));
  else
    snprintf(d, sizeof d, "%s",
             FORM_SAYS(T("Play starts the best stream for this TV and your internet speed"),
                       T("Play picks a stream for this computer and your internet speed"),
                       T("Play starts the best stream for this device and your internet speed")));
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
static void page_toggle(int i) {
  unsigned t = page_mask(store_get("titleHide", "")) ^ (1u << i);
  char b[48];
  size_t n = 0;
  b[0] = 0;
  for (int j = 0; j < 4; j++)
    if (!(t >> j & 1u))
      n += (size_t)snprintf(b + n, sizeof b - n, "%s%s", n ? "," : "", PAGEO[j].v);
  store_set("titleHide", b);
  sound_play(SND_TOGGLE);
  S.dirty = 1;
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
static void wetrakr_import_yes(int yes, void *ud) {
  (void)ud;
  if (!yes)
    return;
  lib_wetrakr_import_start(WETRAKR_IMPORT_ADDING);
  toast(T("Importing in the background\xe2\x80\xa6"), 2500, NULL);
}
static void wetrakr_import_undo(int yes, void *ud) {
  (void)ud;
  if (!yes)
    return;
  store_set("wetrakrAutoImport", "false"); /* (it would bring them back) */
  lib_wetrakr_import_start(WETRAKR_IMPORT_UNDOING);
  S.dirty = 1;
}
/* emptying the TorBox account: the question comes when the count does, so an OK meant for the row can fall on it. One
   that comes too soon to have read it asks again */
static double torboxAskAt;
static int torboxAskN;
static void torbox_all_ask(int n);
static void on_torbox_all(int yes, void *ud) {
  (void)ud;
  if (yes && app_now() - torboxAskAt < 1)
    torbox_all_ask(torboxAskN);
  else if (yes)
    torbox_delete_all();
}
static void torbox_all_ask(int n) {
  char num[24], body[700];
  if (!n) {
    toast(T("There are no downloads in your TorBox account"), 3000, NULL);
    return;
  }
  torboxAskAt = app_now();
  torboxAskN = n;
  snprintf(num, sizeof num, n >= 1000 ? "%d+" : "%d", n);
  snprintf(body, sizeof body, "%s\n%s", T1("Downloads in your account: {n}", "n", num),
           T("All of them go for good, also what you added outside Origin and what is still downloading. To watch "
             "something again you have to add it again."));
  confirm_show(T("Delete all TorBox downloads?"), body, T("Delete all"), T("Cancel"), on_torbox_all, NULL);
}
static void wetrakr_import_ask(void) {
  int done = 0;
  if (lib_wetrakr_import_state(&done)) {
    lib_wetrakr_import_start(WETRAKR_IMPORT_NONE);
    toast(Tn("Import stopped. Titles done: {n}", done), 3000, NULL);
    return;
  }
  int n = lib_wetrakr_import_count();
  if (n < 0)
    toast(T("WeTrakr is still syncing. Try again in a moment"), 3000, NULL);
  else if (!n)
    toast(T("Nothing to import: My List has it all"), 3000, NULL);
  else {
    char body[600];
    snprintf(body, sizeof body, "%s %s", Tn("Titles to add to My List: {n}.", n),
             T("They are the ones you watched or started on WeTrakr, and go to your account too. What you already have, "
               "removed or dropped is left out."));
    confirm_show(T("Import from WeTrakr"), body, T("Import"), T("Cancel"), wetrakr_import_yes, NULL);
  }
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
#if SB_WEBOS
static void ext4_set(const char *v) {
  store_set("ext4Drive", v);
  sound_play(SND_TOGGLE);
  S.dirty = 1;
}
static void on_ext4_on(int yes, void *ud) {
  (void)ud;
  if (yes)
    ext4_set("true");
}
static void on_ext4_off(int yes, void *ud) {
  (void)ud;
  ext4_set("false");
  plat_ext4_remove(yes);
}
#endif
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
#if SB_WEBOS
  if (!strcmp(o->k, "ext4Drive")) { /* root is asked for here: an app installed by hand says nothing of it before */
    if (!strcmp(v, cur_val(o)))
      return;
    if (!strcmp(v, "true"))
      confirm_show(T("Use an EXT4 drive?"),
                   T("This needs a rooted TV with the Homebrew Channel. Origin asks it, as root, to connect the drive "
                     "while Origin is open. Nothing is installed on the TV, the drive is not formatted, and only "
                     "Origin's own folder on it is used."),
                   T("Turn on"), T("Cancel"), on_ext4_on, NULL);
    else
      confirm_show(T("Delete the cache on the drive too?"),
                   T("The EXT4 drive is no longer used. The films kept in its cache can be deleted now, or left on it. "
                     "Settings you saved on the drive always stay."),
                   T("Delete"), T("Keep"), on_ext4_off, NULL);
    return;
  }
#endif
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
  if (!strcmp(o->k, "autoBest") && !strcmp(v, cur_val(o)))
    return; /* already so (Right on a switch on by default): nothing stored, so the line is still measured later */
  if (strcmp(store_get(o->k, o->d ? o->d : ""), v)) {
    sound_play(SND_TOGGLE);
  } /* a switch or a choice: its own tone, and the glows feel it */
  if (!strcmp(o->k, "__profcolor")) {
    prof_color_set(prof_current(), (unsigned)strtoul(v, NULL, 16));
    S.dirty = 1;
    return;
  }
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
      settings_reload_language(v);
      media_langs_note();
    }
    return;
  } /* the same place, in the new language */
  const RowsPage *rp = !strcmp(o->k, "homeFrom") ? &rowsPg[ROWS_HOME] : rows_addon_row(o);
  if (rp) {
    if (!strcmp(v, rows_addon_row(o) ? sb_home_addon(rp->at) : cur_val(o)))
      return;
    if (!strcmp(o->k, "homeFrom"))
      sb_home_from_set(!strcmp(v, "account") ? HOME_FROM_ACCOUNT : HOME_FROM_HERE);
    else
      sb_home_addon_set(rp->at, v);
    rows_changed(rp);
    rows_refresh();
    return;
  }
  if (!strcmp(o->k, "partyOn") && !strcmp(v, "true") && *partyapp_unavailable()) {
    toast(partyapp_unavailable(), 4000, NULL);
    return;
  }
  store_scope_note(o->k);
  store_set(o->k, v);
  SB_DEBUG_LOG("[setup] %.*s set to %.24s\n", (int)strcspn(o->k, "_"), o->k,
               v); /* (what follows "_" may name an addon) */
  if (!strcmp(o->k, "partyOn")) {
    if (!partyapp_enabled())
      partyapp_stop();
    prof_refresh();
  }
  S.dirty = 1;
  if (!strcmp(o->k, "torboxDelete"))
    torbox_option_changed();
  if (!strcmp(o->k, "dv7Convert"))
    best_forget("dv7Native"); /* (switched off and on: the TV is asked again, as after installing DTS Enabler) */
  if (!strcmp(o->k, "wetrakrAutoImport"))
    wetrakr_import_auto_changed();
  tabs_changed(o->k);
#if SB_WEBOS
  perf_changed(o->k);
#endif
  if (!strcmp(o->k, "cwCards") || !strcmp(o->k, "cwUpcoming") || !strcmp(o->k, "cwNext"))
    board_cw_stale();
  if (!strcmp(o->k, "homeMyList") || !strcmp(o->k, "homeNext"))
    board_invalidate();
  if (!strncmp(o->k, "browse", 6))
    board_filters_changed();
  if (!strcmp(o->k, "reduceMotion") && !strcmp(v, app_system_motion_reduced() ? "true" : "false"))
    store_set("reduceMotion", NULL); /* (the same as the system's: it follows the system again) */
  if (!strcmp(o->k, "reduceMotion"))
    for (int i = 0; i < (int)(sizeof lookS / sizeof *lookS); i++)
      if (!strcmp(lookS[i].k, "posterShine"))
        lookS[i].off = motion_reduced(); /* Card shine greyed (and Off) while motion is reduced */
  if (!strcmp(o->k, "netLogs"))
    net_logs_set(v);
  if (!strcmp(o->k, "debugLogs")) {
    debug_logs_set(v);
    settings_log();
    acct_log("debug logs switched");
  }
  if (!strcmp(o->k, "updAuto"))
    upd_auto_set();
  if (!strncmp(o->k, "recsLang", 8) && o->k[8] >= '1' && o->k[8] <= '8' && !o->k[9]) {
    recs_langs_tidy(o->k[8] - '1', v);
    recs_rows_again();
  } /* no language twice (the second list never offers the main one); the rows for more languages come and go */
  if (!strcmp(o->k, "autoBestMode") || !strcmp(o->k, "autoBestRank") || !strcmp(o->k, "autoBestNoLang") ||
      !strcmp(o->k, "defaultAudioTrack") || !strcmp(o->k, "forceOrigAudio") ||
      !strcmp(o->k, "enableDefaultAudioTrack") || !strcmp(o->k, "prefRes") || !strcmp(o->k, "prefQuality") ||
      !strcmp(o->k, "prefMaxGB") || !strcmp(o->k, "prefStreamType"))
    play_layout(); /* the ranking's rows and words come and go with the pick, the ranking and the audio language */
  if (!strcmp(o->k, "bgTrailer") || !strcmp(o->k, "bingeWatch"))
    play_layout(); /* the row right under it (its volume, "still watching") comes and goes with it */
  if (!strcmp(o->k, "addonMeta"))
    sb_meta_addons_changed();
  if (!strcmp(o->k, "recsRegion") && cJSON_GetArraySize(store_node(SERVICES_KEY))) {
    ROWS_PAGES(p) rows_changed(p); /* (what the streaming services have there) */
    svcsGen = services_gen();
    nsvcs =
        services_list(svcs, SERVICES_LIST); /* (the region's own, asked now: a service can have another number there) */
  }
  if (!strcmp(o->k, "heroSource"))
    board_hero_changed(); /* Home's billboard from the catalogue chosen (or the Top picks) */
  if (!strcmp(o->k, "homeLayout"))
    recs_rows_again(); /* "Card opens after" is there only with the cinematic Home */
  if (!strcmp(o->k, "sugLang"))
    search_forget(); /* the titles found so far are in the other language */
  if (!strcmp(o->k, "homeCollections")) {
    rows_changed(&rowsPg[ROWS_HOME]);
    rows_refresh(); /* (their ticks and places come or go) */
    return;
  }
  if (!strncmp(o->k, "adOn_", 5)) {
    board_addons_changed();
    board_hero_changed(); /* (the catalogue chosen may be the one gone, or back) */
    addon_rows_again();
    return;
  } /* an addon on/off here: rows, metadata and streams follow */
  if (!strcmp(o->k, "liveAddon"))
    board_live_changed(); /* the Live TV tab's rows again, from the addon chosen */
  if (!strcmp(o->k, "bingeWatch"))
    store_set("enableNextVideo", v);
  if (!strcmp(o->k, "uiScale"))
    settings_ui_size_apply(atoi(v));
  if (!strcmp(o->k, "screenFit"))
    screen_fit_set(v);
  if (!strcmp(o->k, "accent"))
    accent_apply();
  if (!strcmp(o->k, "imgMemory"))
    pictures_room();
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
static float right_w(const Setting *o) { /* what sits right of the words: a switch, a value with its arrow */
  if (ab_busy(o))
    return 24 + 300; /* the live speed and its ring */
  if (is_switch(o) && !o->action && !o->info)
    return 24 + 64;
  if (is_link(o))
    return 24 + text_width(" \xe2\x80\xba", 26, 600, 0);
  if ((o->action && !is_adv(o)) || o->info)
    return 0;
  char vb[128];
  const char *vt = val_text(o, vb, sizeof vb);
  return 24 + text_width(vt, 26, 600, 0) + text_width(" \xe2\x80\xba", 26, 600, 0);
}
#define DS_PX \
  24 /* a setting's description: 24 px on 32 px lines, at most DS_MAX of them (three hold the English ones) */
#define DS_MAX 6
#define DS_LH 32.0f
/* the words under a row: only About's rows and the best stream's (its connection measured) keep them */
static int keep_ds(const Setting *o) {
  if (o->say)
    return 1;
  if (o >= perfS && o < perfS + PERF_N)
    return 1;
  if (o >= findS && o < findS + sizeof findS / sizeof *findS)
    return 1;
  if (o >= searchS && o < searchS + nsearch)
    return 1;
#if SB_WEBOS
  if (o >= cardS && o < cardS + ncards) /* (who can see them, and which cards play) */
    return 1;
#endif
  if (!strncmp(o->k, "__kids", 6) && o->k[6])
    return 1; /* (Kids mode: what comes first) */
  return (o >= supS && o < supS + sizeof supS / sizeof *supS) || (o >= homeS && o < homeS + rowsPg[ROWS_HOME].n) ||
         (o >= catalogueS && o < catalogueS + rowsPg[ROWS_CATALOGUE].n) || !strcmp(o->k, "autoBest") ||
         !strcmp(o->k, "autoBestMode") || !strcmp(o->k, "autoBestWait") || !strcmp(o->k, "__bestLang") ||
         !strcmp(o->k, "autoBestOrder") || !strcmp(o->k, "autoAddonOrder") || !strcmp(o->k, "prefRes") ||
         !strcmp(o->k, "prefQuality") || !strcmp(o->k, "prefMaxGB") || !strcmp(o->k, "__avoid") ||
         !strcmp(o->k, "prefStreamType") || !strcmp(o->k, "bgPreview") ||
         (!strcmp(o->k, "liveTab") && !app_disc_tab_on(5)) || (!strcmp(o->k, "videosTab") && !app_disc_tab_on(6)) ||
         (!strcmp(o->k, "__lanStream") && *store_get("lanStream", "")) || !strncmp(o->k, "__wetrakr", 9) ||
         !strcmp(o->k, "wetrakrAutoImport") || !strncmp(o->k, "__torbox", 8) || !strcmp(o->k, "ext4Drive") ||
         !strcmp(o->k, "torboxDelete") || !strncmp(o->k, "__tmdb", 6) || !strncmp(o->k, "browse", 6) ||
         (!strcmp(o->k, "homeLayout") && !strcmp(store_get("homeLayout", "cinematic"), "combined"));
} /* (bgPreview: its warning about rate limits has to be read; the TMDB key: how to add it; the combined Home: its name
     does not say what it does; the EXT4 drive: connected or why not) */
static int ds_lines(const Setting *o) {
  if (!o->ds[0] || !keep_ds(o))
    return 0;
  /* the width draw_row has for them, at its narrowest: with the focus's arrow, and set in */
  float w = CLW - 48 - right_w(o) - (o->sub ? SUBIN : 0);
  int n = text_wrap_count(o_ds(o), w, DS_MAX, DS_PX, 400, 0);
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
  float rw, aw;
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
  c->rw = right_w(o);
  c->nl = ds_lines(o);
  char vb[128];
  snprintf(c->vt, sizeof c->vt, "%s", val_text(o, vb, sizeof vb));
  c->aw = text_width(" \xe2\x80\xba", 26, 600, 0);
  return c;
}
static void layout(void) {
  S.dirty = 0;
  layVer++;
  /* the section's pages: rows of 64 with 4 between (a page opened from another is not listed) */
  float y = 0;
  for (int i = 0; i < ncat; i++) {
    S.catY[i] = -1;
    if (cats[i].sec != S.sec || cats[i].up >= 0)
      continue;
    S.catY[i] = y;
    y += 64 + ROWGAP;
  }
  S.catsH = y - ROWGAP;
  /* the sections, and Find a setting at the end of their line */
  float tx = SB_PRECISE_POINTER_NAV ? text_width(T("Back"), 25, 600, 0) + 82 + 20 : 0;
  for (int i = 0; i <= SEC_N; i++) {
    S.tw[i] = text_width(T(i < SEC_N ? SETMAP_SEC[i] : "Find a setting"), 28, 600, 0) + (i < SEC_N ? 56 : 56 + 40);
    S.tx[i] = i < SEC_N ? tx : 1600 - S.tw[i];
    tx += S.tw[i] + 12;
  }
  /* the shown category's settings: the heading, a preview, then the rows (68 at least, 16 above and below the words) */
  const Cat *c = &cats[S.shown];
  S.prevH = !c->prev                    ? 0
            : !strcmp(c->prev, "about") ? about_h() + 14
            : !strcmp(c->prev, "sync")  ? SYNC_H + 14
            : !strcmp(c->prev, "look")  ? LOOK_H + 14
                                        : SUBS_H + 14;
  y = HEADH + 18 + S.prevH;
  S.optN = c->n < MAXROWS ? c->n : MAXROWS;
  int same = S.raShown == c->id;
  static RowA old[MAXROWS];
  static float oldY[MAXROWS];
  int oldN = S.optN0;
  memcpy(old, S.ra, sizeof old);
  memcpy(oldY, S.optY, sizeof oldY);
  for (int i = 0; i < S.optN; i++) {
    const Setting *o = c->row[i].o;
    int nl = ds_lines(o);
    S.grpY[i] = -1;
    if (c->row[i].h) {
      y += i || S.prevH > 0 ? c->row[i].h[0] ? GRPGAP : GRPGAP / 2 : 0;
      S.grpY[i] = y;
      y += c->row[i].h[0] ? GRPH : 0;
    }
    float h = 16 + 34 + (nl ? 4 + nl * DS_LH : 0) + 16;
    if (h < 68)
      h = 68;
    if (!strcmp(o->k, "__support"))
      h = SUP_H; /* never squeezed: its codes are scanned from across the room */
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
  S.raShown = c->id;
}

/* ---- the highlight ---- */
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

/* A picker shared by remote, pointer and touch. Positions expire with the playlist. */
enum { TV_SCHEDULE = -5, TV_RESULTS, TV_ACTIONS, TV_GROUP_MENU, TV_GROUP_ORDER };
enum { TV_SEARCH, TV_SORT, TV_GUIDE, TV_PIN, TV_RELOCK, TV_FIRST_GROUP };
enum { TV_OPEN, TV_MOVE, TV_FAV, TV_HIDE, TV_FOLDER, TV_NUMBER, TV_SHOWS, TV_ACTION_COUNT };
static Setting tvPicker;
static int tvGroup, tvSource, tvCategory, tvPos, tvResult, tvCount, tvPinAction;
static char tvPinList[9];
static struct { unsigned short group, pos; } tvMatches[IPTV_MAX_CHANNELS];
static unsigned tvGeneration;
static IptvChoice tvChoice;
static Item tvItem;
static void editor_open(const TextField *field, const char *value);

static IptvInfo tv_info(void) {
  IptvInfo info;
  for (int i = 0; iptv_info(i, &info); i++)
    if (!strcmp(info.id, tvList))
      return info;
  return (IptvInfo){0};
}
static int tv_first(void) {
  return tvGroup == TV_GROUP_MENU ? (tv_info().protectedList ? TV_FIRST_GROUP : TV_RELOCK)
       : tvGroup == TV_GROUP_ORDER ? 1 : tvGroup >= 0 ? 2 : 0;
}
static void tv_title(void) {
  const char *title = tvGroup == TV_GROUP_MENU ? "Organize channels"
                    : tvGroup == TV_RESULTS ? "Channel search"
                    : tvSource > 0 ? "Choose the new position"
                    : tvGroup == TV_GROUP_ORDER ? "Choose a category to move" : "Channels";
  tvPicker.raw = tvGroup == TV_ACTIONS || tvGroup == TV_SCHEDULE;
  snprintf(tvPicker.lb, sizeof tvPicker.lb, "%s", tvPicker.raw ? tvItem.name : title);
}
static void tv_page(int group) {
  tvGroup = group;
  tvSource = 0;
  tvGeneration = iptv_position_revision();
  tvPicker.nopts = group == TV_ACTIONS ? TV_ACTION_COUNT : group == TV_RESULTS ? tvCount
                    : tv_first() + iptv_order_count(tvList, group < 0 ? -1 : group);
  if (group == TV_SCHEDULE) {
    char text[160];
    int n = 0;
    while (n < 96 && iptv_programme(tvList, tvCategory, tvPos, n, text, sizeof text))
      n++;
    tvPicker.nopts = n ? n : 1;
  }
  tv_title();
  S.pick = group != TV_GROUP_MENU && tvPicker.nopts > tv_first() ? tv_first() : 0;
  tween_set(&S.pickY, 0);
  scroller_set(&phS[2], 0);
  memset(&S.hp, 0, sizeof S.hp);
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES;
#endif
}
static const char *tv_label(int j, char *out, size_t cap) {
  int first = tv_first();
  if (tvGroup == TV_GROUP_MENU && j < first) {
    IptvInfo info = tv_info();
    if (j == TV_SEARCH)
      return T("Search by channel or number");
    if (j == TV_SORT)
      return T("Reorder categories");
    if (j == TV_GUIDE)
      return T(info.guideState == 2 ? "TV guide · XMLTV connected" : info.guideState < 0 ? "TV guide · unavailable"
               : info.guideState ? "TV guide · loading" : "Add XMLTV guide");
    if (j == TV_PIN)
      return T(info.protectedList ? "Remove PIN" : "Lock playlist with PIN");
    return T("Lock again");
  }
  if (tvGroup == TV_SCHEDULE)
    return iptv_programme(tvList, tvCategory, tvPos, j, out, cap) ? out : T("No guide for this channel");
  if (tvGroup == TV_ACTIONS) {
    switch (j) {
    case TV_OPEN: return T("Open channel");
    case TV_MOVE: return T("Move channel");
    case TV_FAV: return T(tvChoice.favorite ? "Remove from favorites" : "Add to favorites");
    case TV_HIDE: return T(tvChoice.hidden ? "Show channel" : "Hide channel");
    case TV_FOLDER:
      snprintf(out, cap, "%s  %s", T("Custom category"), tvChoice.folder);
      return out;
    case TV_NUMBER: return T("Channel number");
    default: return T("Programme guide");
    }
  }
  if (j < first) {
    if (!j)
      return tvSource ? T("Cancel") : T("Reset to default order");
    IptvChoice c;
    iptv_choice(tvList, -1, tvGroup, &c);
    return T(c.hidden ? "Show category" : "Hide category");
  }
  int group = tvGroup == TV_RESULTS ? tvMatches[j].group : tvGroup < 0 ? -1 : tvGroup;
  int pos = tvGroup == TV_RESULTS ? tvMatches[j].pos : j - first;
  const char *name = iptv_order_label(tvList, group, pos);
  IptvChoice c;
  iptv_choice(tvList, group, pos, &c);
  snprintf(out, cap, "%d%s %s%s%s", c.number ? c.number : pos + 1, c.number ? " ·" : ".",
           c.favorite ? "★ " : "", c.hidden ? T("(Hidden) ") : "", *name ? name : T("Channels"));
  return out;
}
static int tv_search(const char *query) {
  tvCount = 0;
  int groups = iptv_order_count(tvList, -1);
  for (int g = 0; g < groups; g++) {
    int count = iptv_order_count(tvList, g);
    for (int i = 0; i < count && tvCount < IPTV_MAX_CHANNELS; i++) {
      IptvChoice c;
      iptv_choice(tvList, g, i, &c);
      char number[16];
      snprintf(number, sizeof number, "%d", c.number);
      if (!find_in(iptv_order_label(tvList, g, i), query) &&
          !(c.number && find_in(number, query) && find_in(query, number)))
        continue;
      tvMatches[tvCount].group = g;
      tvMatches[tvCount++].pos = i;
    }
  }
  if (!tvCount) {
    toast(T("No channels found"), 2000, NULL);
    return 0;
  }
  tv_page(TV_RESULTS);
  return 1;
}
static int tv_save(IptvChoice c) {
  if (tvGroup != TV_ACTIONS || tvGeneration != iptv_position_revision() || !iptv_customize(tvList, tvCategory, tvPos, &c)) {
    toast(T("Could not save. Check the channel number."), 2500, NULL);
    return 0;
  }
  tvChoice = c;
  tvGeneration = iptv_position_revision();
  iptv_item(tvList, tvCategory, tvPos, &tvItem);
  tv_title();
  sound_play(SND_TOGGLE);
  return 1;
}
static int tv_folder(const char *value) {
  IptvChoice c = tvChoice;
  if (strlen(value) >= sizeof c.folder) {
    toast(T("Category name too long"), 2000, NULL);
    return 0;
  }
  snprintf(c.folder, sizeof c.folder, "%s", value);
  return tv_save(c);
}
static int tv_number(const char *value) {
  if (strlen(value) > 5 || strspn(value, "0123456789") != strlen(value) || (*value && !atoi(value))) {
    toast(T("Use a number from 1 to 99999"), 2000, NULL);
    return 0;
  }
  IptvChoice c = tvChoice;
  c.number = atoi(value);
  return tv_save(c);
}
static int tv_guide(const char *value) {
  if (!iptv_guide_set(tvList, value)) {
    toast(T("Check the XMLTV link"), 2000, NULL);
    return 0;
  }
  tvGeneration = iptv_position_revision();
  return 1;
}
static char tvNewPin[9];
static int tv_pin_apply(const char *value) {
  if (tvPinAction == IPTV_PIN_SET && strcmp(tvNewPin, value)) {
    toast(T("PINs do not match"), 2000, NULL);
    return 0;
  }
  if (!iptv_pin(tvPinList, tvPinAction, value)) {
    toast(T("Check the PIN or wait 30 seconds"), 2500, NULL);
    return 0;
  }
  if (S.zone == 2)
    close_pick();
  iptv_rows_again();
  return 1;
}
static const TextField tvSearchField = { "Search by channel or number", "", "Search", KB_SEARCH, 0, tv_search };
static const TextField tvFolderField = { "Custom category", "Clear to remove", "Save", KB_NAME, 0, tv_folder };
static const TextField tvNumberField = { "Channel number", "Clear to remove", "Save", KB_TEXT, 0, tv_number };
static const TextField tvGuideField = { "XMLTV link", "Clear to remove", "Save", KB_TEXT, 0, tv_guide };
static const TextField tvPinField = { "Playlist PIN (4–8 digits)", "", "OK", KB_SECRET, 0, tv_pin_apply };
static const TextField *editorNext;
static const TextField tvConfirmField = { "Confirm playlist PIN", "", "OK", KB_SECRET, 0, tv_pin_apply };
static int tv_pin_new(const char *value) {
  if (strlen(value) < 4 || strlen(value) > 8 || strspn(value, "0123456789") != strlen(value)) {
    toast(T("Playlist PIN (4–8 digits)"), 2000, NULL);
    return 0;
  }
  snprintf(tvNewPin, sizeof tvNewPin, "%s", value);
  editorNext = &tvConfirmField;
  return 1;
}
static const TextField tvNewPinField = { "Playlist PIN (4–8 digits)", "", "Next", KB_SECRET, 0, tv_pin_new };
static void tv_pin_open(const char *id, int action) {
  snprintf(tvPinList, sizeof tvPinList, "%.8s", id);
  tvPinAction = action;
  editor_open(action == IPTV_PIN_SET ? &tvNewPinField : &tvPinField, "");
}
static void tv_action(int j) {
  IptvChoice c = tvChoice;
  if (j == TV_OPEN) {
    close_pick();
    app_open_item(&tvItem);
  } else if (j == TV_MOVE) {
    tv_page(tvCategory);
    tvSource = S.pick = tvPos + tv_first();
    tv_title();
  } else if (j == TV_FAV) {
    c.favorite = !c.favorite;
    tv_save(c);
  } else if (j == TV_HIDE) {
    c.hidden = !c.hidden;
    tv_save(c);
  } else if (j == TV_FOLDER)
    editor_open(&tvFolderField, c.folder);
  else if (j == TV_NUMBER) {
    char value[16] = "";
    if (c.number)
      snprintf(value, sizeof value, "%d", c.number);
    editor_open(&tvNumberField, value);
  } else if (j == TV_SHOWS)
    tv_page(TV_SCHEDULE);
}
static void tv_menu(int j) {
  if (j >= tv_first())
    tv_page(j - tv_first());
  else if (j == TV_SEARCH)
    editor_open(&tvSearchField, "");
  else if (j == TV_SORT)
    tv_page(TV_GROUP_ORDER);
  else if (j == TV_GUIDE)
    editor_open(&tvGuideField, "");
  else if (j == TV_PIN)
    tv_pin_open(tvList, tv_info().protectedList ? IPTV_PIN_REMOVE : IPTV_PIN_SET);
  else if (iptv_pin(tvList, IPTV_PIN_LOCK, NULL))
    close_pick();
}
static int tv_key(int k) {
  if (tvGeneration != iptv_position_revision()) {
    tv_page(TV_GROUP_MENU);
    return 1;
  }
  int first = tv_first();
  if (tvGroup == TV_SCHEDULE && (k == K_LEFT || k == K_BACK || k == K_OK)) {
    tv_page(TV_ACTIONS);
    S.pick = TV_SHOWS;
    return 1;
  }
  if (k == K_UP || k == K_DOWN) {
    int pos = S.pick + (k == K_UP ? -1 : 1);
    if (pos >= 0 && pos < tvPicker.nopts)
      S.pick = pos;
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_BACK || k == K_LEFT || (k == K_OK && S.pick < first && tvSource)) {
    if (tvSource) {
      tvSource = 0;
      tv_title();
    } else if (tvGroup == TV_ACTIONS) {
      tv_page(tvResult >= 0 ? TV_RESULTS : tvCategory);
      S.pick = tvResult >= 0 ? tvResult : tvPos + tv_first();
    } else if (tvGroup != TV_GROUP_MENU)
      tv_page(TV_GROUP_MENU);
    else
      close_pick();
  } else if (k == K_OK && S.pick >= 0 && S.pick < tvPicker.nopts) {
    int j = S.pick;
    if (tvGroup == TV_GROUP_MENU)
      tv_menu(j);
    else if (tvGroup == TV_ACTIONS)
      tv_action(j);
    else if (tvGroup >= 0 && j == 1) {
      IptvChoice c;
      iptv_choice(tvList, -1, tvGroup, &c);
      c.hidden = !c.hidden;
      if (iptv_customize(tvList, -1, tvGroup, &c))
        tvGeneration = iptv_position_revision();
      else
        toast(T("Could not save the order"), 2000, NULL);
    } else if (!tvSource && j >= first) {
      if (tvGroup == TV_GROUP_ORDER) {
        tvSource = j;
        tv_title();
      } else {
        tvResult = tvGroup == TV_RESULTS ? j : -1;
        tvCategory = tvResult >= 0 ? tvMatches[j].group : tvGroup;
        tvPos = tvResult >= 0 ? tvMatches[j].pos : j - first;
        if (iptv_choice(tvList, tvCategory, tvPos, &tvChoice) && iptv_item(tvList, tvCategory, tvPos, &tvItem))
          tv_page(TV_ACTIONS);
      }
    } else {
      if (!iptv_order_move(tvList, tvGroup, tvSource ? tvSource - first : -1, j ? j - first : -1))
        toast(T("Could not save the order"), 2000, NULL);
      else {
        sound_play(SND_TOGGLE);
        tvGeneration = iptv_position_revision();
      }
      tvSource = 0;
      tv_title();
    }
  }
  return 1;
}

static const Setting *pick_setting(void) {
  if (*tvList)
    return &tvPicker;
  if (ordMode)
    return &orderPicker;
  if ((rows_ticks_row(cats[S.cat].row[S.idx].o) || is_own_ticks(cats[S.cat].row[S.idx].o)) && tickPicker.nopts)
    return &tickPicker;
  const Setting *o = cats[S.cat].row[S.idx].o;
  if (is_font_row(o) && fontPicker.nopts)
    return &fontPicker;
  return is_track_language(o) && languagePicker.nopts ? &languagePicker : o;
}
static void show_language_choices(int all, int first) {
  if (!prepare_language_picker(cats[S.cat].row[S.idx].o, all))
    return;
  S.pick = first < languagePicker.nopts ? first : 0;
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES;
#endif
  tween_set(&S.pickY, 0);
  memset(&S.hp, 0, sizeof S.hp);
  scroller_set(&phS[2], 0);
}
static int apply_language_query(const char *draft) {
  snprintf(languageQuery, sizeof languageQuery, "%s", draft);
  show_language_choices(1, 1);
  return 1;
}

static int apply_find(const char *draft) {
  snprintf(findQuery, sizeof findQuery, "%s", draft);
  size_t n = strlen(findQuery);
  if (draft[n]) { /* (cut: never inside a letter) */
    while (n && (draft[n] & 0xC0) == 0x80)
      n--;
    findQuery[n] = 0;
  }
  find_again();
  go_page(cat_of(PG_FIND), 1, nfind > 1, 1);
  scroller_set(&phS[1], 0);
  return 1;
}
static const TextField findField = { "Find a setting", "By its name or by what it does", "Search", KB_SEARCH, 1,
                                     apply_find };
static int find_edit(void) { /* Find a setting opened with nothing typed yet: the keyboard at once */
  if (cats[S.cat].id != PG_FIND || findQuery[0])
    return 0;
  editor_open(&findField, "");
  return 1;
}
static void find_go(int i) { /* to the i-th row found, where it is */
  if (i < 0 || i >= nfind - 1)
    return;
  int c = cat_of(findTo[i].page), j = 0;
  if (c < 0)
    return;
  while (j < cats[c].all && strcmp(cats[c].row[j].o->k, findTo[i].k))
    j++;
  if (j == cats[c].all) { /* (it went meanwhile) */
    find_again();
    return;
  }
  if (j >= cats[c].n) { /* under Advanced */
    advOpen[cats[c].id] = 1;
    pages_again();
  }
  findFrom = i + 1;
  go_page(c, 1, j, 1);
  phGo = j;
  phGoAt = app_now();
}
static int find_back(void) { /* Back on a row reached that way: to what was found again */
  int fc = cat_of(PG_FIND), i = findFrom;
  findFrom = 0;
  if (!i || fc < 0 || S.zone != 1 || cats[S.cat].id != findTo[i - 1].page)
    return 0;
  go_page(fc, 1, i < nfind ? i : nfind - 1, -1);
  scroller_set(&phS[1], 0);
  return 1;
}

static int apply_server(const char *draft) {
  char host[32] = "";
  if (*draft && !lan_endpoint(draft, host, sizeof host)) {
    toast(T("Enter a private IPv4 address and optional port"), 4000, NULL);
    return 0;
  }
  cJSON *value = cJSON_CreateString(host);
  if (!value || !store_set_node("lanStream", value)) {
    toast(T("Could not save the streaming server"), 4000, NULL);
    return 0;
  }
  relang();
  return 1;
}

static int apply_avoid(const char *draft) {
  if (strlen(draft) >= BEST_AVOID_MAX) {
    toast(T("That is too long"), 3000, NULL);
    return 0;
  }
  store_set("prefAvoid", draft);
  snprintf(prefBase[PB_WORDS].ds, sizeof prefBase[PB_WORDS].ds, "%s", avoid_said());
  relang();
  return 1;
}
/* the Usenet provider as one address, the form addons use: "nntps://user:password@host:563/8". Opened with the saved
   one less its password, which a Save keeps when the server and user stay the same; the password is never drawn */
static int apply_usenet(const char *draft) {
  if (!*draft) {
    store_remove(USENET_STORE_KEY);
    relang();
    return 1;
  }
  NntpServer sv, old;
  if (!nntp_server_parse(draft, &sv)) {
    toast(T("Enter it as nntps://user:password@server:563/8"), 4000, NULL);
    return 0;
  }
  if (!sv.pass[0] && nntp_server_parse(store_get(USENET_STORE_KEY, ""), &old) && !strcasecmp(old.host, sv.host) &&
      !strcmp(old.user, sv.user))
    snprintf(sv.pass, sizeof sv.pass, "%s", old.pass);
  char v[1024];
  nntp_server_format(&sv, v, sizeof v);
  memset(&sv, 0, sizeof sv);
  memset(&old, 0, sizeof old);
  cJSON *value = cJSON_CreateString(v);
  memset(v, 0, sizeof v);
  if (!value || !store_set_node(USENET_STORE_KEY, value)) {
    toast(T("Could not save the Usenet provider"), 4000, NULL);
    return 0;
  }
  relang();
  return 1;
}
static const TextField languageField = { searchLanguages, "Language name or code", "Search", KB_SEARCH, 1,
                                         apply_language_query };
static const TextField serverField = { "Server IP (clear for local)", "192.168.1.10:11470", "Save", KB_TEXT, 0,
                                       apply_server };
static const TextField avoidField = { "Words to avoid", "x265, HDTV, 10bit", "Save", KB_TEXT, 0, apply_avoid };
/* (the address's form as the hint, never a real one) */
static const TextField usenetField = {
  "Usenet provider", "nntps://user:password@news.example.com:563/8", "Save", KB_TEXT, 0, apply_usenet
};

static int apply_party(const char *draft) {
  partyapp_join(draft, partyapp_result, NULL);
  return 1;
}
static const TextField partyField = { "Join party", "Party code or invite link", "Join party", KB_TEXT, 1, apply_party };
/* Live TV playlists: a link in one step; an Xtream login in three (server, username, password), each opened by the
   one before */
static char xtServer[300], xtUser[130];
static void iptv_show_tab(void) { /* a playlist was added for Live TV: its tab is on, or nothing would show it */
  if (!strcmp(store_get("liveTab", "false"), "true"))
    return;
  store_set("liveTab", "true");
  tabs_changed("liveTab");
}
static void iptv_added(int r) {
  toast(r > 0     ? T("Playlist added: getting its channels")
        : r == -1 ? T("No room for another playlist: remove one first")
        : r == -2 ? T("Could not save the playlist")
                  : T("That is not a playlist link or a login the TV can use."),
        3500, NULL);
  if (r > 0) {
    iptv_show_tab();
    iptv_rows_again();
  }
}
static int apply_iptv_url(const char *draft) {
  int r = iptv_add_url("", draft);
  iptv_added(r);
  return r > 0 || r == -1 || r == -2; /* (an address that is no good stays to be mended) */
}
static const TextField iptvUrlField = {
  "Playlist link", "http://host/playlist.m3u", "Add", KB_TEXT, 0, apply_iptv_url
};
static int apply_xt_pass(const char *draft) {
  if (!*draft) {
    toast(T("Enter the password"), 3000, NULL);
    return 0;
  }
  int r = iptv_add_xtream("", xtServer, xtUser, draft);
  memset(xtUser, 0, sizeof xtUser);
  memset(xtServer, 0, sizeof xtServer);
  iptv_added(r);
  return 1;
}
static const TextField xtPassField = { "Password", "", "Add", KB_SECRET, 0, apply_xt_pass };
static int apply_xt_user(const char *draft) {
  if (!*draft) {
    toast(T("Enter the username"), 3000, NULL);
    return 0;
  }
  snprintf(xtUser, sizeof xtUser, "%s", draft);
  editorNext = &xtPassField;
  return 1;
}
static const TextField xtUserField = { "Username", "", "Next", KB_NAME, 0, apply_xt_user };
static int apply_xt_server(const char *draft) {
  char probe[IPTV_URL_MAX + 1];
  if (!iptv_xtream_url(draft, "u", "p", probe, sizeof probe)) {
    toast(T("Enter the server as host:port"), 3500, NULL);
    return 0;
  }
  snprintf(xtServer, sizeof xtServer, "%s", draft);
  editorNext = &xtUserField;
  return 1;
}
static const TextField xtServerField = { "Xtream server", "host.example:8080", "Next", KB_TEXT, 0, apply_xt_server };
static void iptv_remove_asked(int yes, void *ud) {
  if (!yes)
    return;
  iptv_remove((const char *)ud);
  iptv_rows_again();
  toast(T("Playlist removed"), 2000, NULL);
}
static char iptvRemoveId[IPTV_LIST_ID_LEN + 1]; /* (the playlist the open question is about) */
static void on_iptv_card(int added, void *ud) {
  (void)ud;
  if (added) {
    iptv_show_tab();
    iptv_rows_again();
  }
}

static void editor_text(const char *text) {
  if (!editor.field)
    return;
  size_t len = strlen(editor.draft);
  if (!strcmp(text, "\b")) {
    if (len) {
      do {
        len--;
      } while (len && ((unsigned char)editor.draft[len] & 0xc0) == 0x80);
      editor.draft[len] = 0;
    }
  } else if (strlen(text) < sizeof editor.draft - len)
    strcpy(editor.draft + len, text);
}

static void editor_open(const TextField *field, const char *value) {
  snprintf(editor.draft, sizeof editor.draft, "%s", value);
  editor.field = field;
  setScreen.text = editor_text;
  if (osk_system())
    osk_system_open(editor.draft, field->kind);
  else
    osk_open(&editor.keyboard);
}

static void editor_close(int apply) {
  editorNext = NULL;
  if (apply && !editor.field->apply(editor.draft)) {
    if (osk_system() && !SDL_IsTextInputActive())
      osk_system_open(editor.draft, editor.field->kind);
    return;
  }
  if (editor.field == &findField && !findQuery[0])
    S.zone = form_touch() ? 0 : 3; /* (nothing typed: the page has nothing to show) */
  if (editor.field->kind == KB_SECRET)
    memset(editor.draft, 0, sizeof editor.draft); /* (a password is not left in memory) */
  if (!apply) {
    memset(xtUser, 0, sizeof xtUser); /* (a login given up half way) */
    memset(xtServer, 0, sizeof xtServer);
  }
  if (editorNext != &tvConfirmField)
    memset(tvNewPin, 0, sizeof tvNewPin);
  editor.field = NULL;
  setScreen.text = NULL;
  if (osk_system())
    nkb_close();
  else
    osk_close(&editor.keyboard);
  if (editorNext) { /* an Xtream login goes on to its next field */
    const TextField *next = editorNext;
    editorNext = NULL;
    editor_open(next, "");
  }
}

static void usenet_open_editor(void) {
  NntpServer sv;
  char v[400] = "";
  if (nntp_server_parse(store_get(USENET_STORE_KEY, ""), &sv)) {
    sv.pass[0] = 0;
    nntp_server_format(&sv, v, sizeof v);
    memset(&sv, 0, sizeof sv);
  }
  editor_open(&usenetField, v);
}
/* the draft as drawn: a typed password shown as dots */
static const char *draft_shown(void) {
  static char o[sizeof editor.draft * 3];
  const char *d = editor.draft, *u = strstr(d, "://");
  u = u ? u + 3 : d;
  const char *at = NULL;
  for (const char *p = u; *p && *p != '/'; p++)
    if (*p == '@')
      at = p;
  const char *c = strchr(u, ':'), *e = at ? at : d + strlen(d);
  if (editor.field != &usenetField || !c || c > e)
    return d;
  if (!at && strspn(c + 1, "0123456789/") == strlen(c + 1))
    return d; /* (no '@' yet and digits after the colon: the port) */
  size_t k = (size_t)(c + 1 - d);
  memcpy(o, d, k);
  for (const char *p = c + 1; p < e && k + 4 < sizeof o; p++)
    if (((unsigned char)*p & 0xc0) != 0x80) {
      memcpy(o + k, "\xe2\x80\xa2", 3);
      k += 3;
    }
  snprintf(o + k, sizeof o - k, "%s", e);
  return o;
}
static void leave(void) {
  history_cancel();
  torbox_count_drop(); /* its question is not asked over another screen */
  ord_drop(); /* a lifted row is saved on every way out */
  ordMode = 0;
  if (editor.field)
    editor_close(0);
}
static void use_system_font(int i) { /* the i-th family of the device's list, if its file still maps */
  int n = 0;
  const SysFont *l = sysfont_list(&n);
  if (i < 0 || i >= n)
    return;
  if (!text_user_font(l[i].path, l[i].index)) {
    toast(T("This font could not be loaded"), 3000, NULL);
    return;
  }
  store_set("subsFontName", l[i].family);
  store_set("subsFontPath", l[i].path); /* (its face in a collection is found again from the two) */
  close_pick();
  set_val(cats[S.cat].row[S.idx].o, "system", 0);
}
static void open_pick(void) {
#if SB_PRECISE_POINTER_NAV
  pointerScroll &= ~SCROLL_CHOICES;
#endif
  const Setting *o = cats[S.cat].row[S.idx].o;
  if (o == &subsS[0])
    subs_provider_opts();
  *tvList = 0;
  if (!strncmp(o->k, "__tvSort", 8)) {
    snprintf(tvList, sizeof tvList, "%.8s", o->k + 8);
    if (!iptv_order_count(tvList, -1)) {
      *tvList = 0;
      toast(T("Getting its channels…"), 2000, NULL);
      return;
    }
    set_s(&tvPicker, "__tvPicker", "", "", NULL, 0, "");
    tv_page(TV_GROUP_MENU);
  }
  ordMode = ORD_NONE;
  RowsPage *rp = rows_order_row(o);
  if (rp) {
    ordPg = rp;
    ord_open(ORD_HOME);
  } else if (!strcmp(o->k, "autoBestOrder") || !strcmp(o->k, "autoAddonOrder"))
    ord_open(!strcmp(o->k, "autoAddonOrder") ? ORD_ADDONS : ORD_CRITERIA);
  if (rows_ticks_row(o))
    tick_fill(o);
  if (is_from_ticks(o))
    from_fill(o);
#if SB_WEBOS
  if (is_card_ticks(o))
    card_fill(o);
#endif
  if (is_svc_ticks(o))
    svc_fill(o);
  languagePicker.nopts = 0;
  languageAll = 0;
  languageQuery[0] = 0;
  fontPicker.nopts = 0;
  if (is_track_language(o))
    prepare_language_picker(o, 0);
  if (is_font_row(o))
    prepare_font_picker(o);
  o = pick_setting();
  const char *cur = cur_val(o);
  S.pick = 0;
  for (int j = 0; !*tvList && o != &tickPicker && j < o->nopts; j++)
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
  S.zone = S.quick ? 0 : 1;
  S.quick = 0;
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
int settings_typing(void) {
  return editor.field != NULL;
}
static int key(int k) {
  if (editor.field) {
    if (k == K_BACK) {
      editor_close(0);
    } else if (k == K_OK && editor.field->reopenOnEmpty && nkb_on() && !editor.draft[0] && !SDL_IsTextInputActive()) {
      /* the TV's keyboard went (Menu) with nothing typed: OK brings it back */
      osk_system_open(editor.draft, editor.field->kind);
    } else if ((osk_system() || (plat_text_input() && !app_ptr_pressing())) && k == K_OK) {
      editor_close(1);
    } else if (!osk_system() && osk_key(&editor.keyboard, k, editor.draft, sizeof editor.draft) == 2) {
      editor_close(1);
    }
    return 1;
  }
#if SB_PRECISE_POINTER_NAV
  if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT)
    pointerScroll = 0;
#endif
  if (S.zone == 2 && *tvList)
    return tv_key(k);
  if (form_touch() && k == K_BACK && !best_speed_busy()) { /* (a running speed test: Back stops it, below) */
    if (S.zone == 2) {
      back_from_pick();
      return 1;
    }
    if (S.zone == 1) {
      if (!find_back())
        form_touch() && cats[S.cat].id == PG_FIND ? (void)(S.zone = 0) : rows_back();
      return 1;
    }
    return 0;
  }
  if (k == K_OK)
    hl_press(S.zone == 0 ? &S.hc : S.zone == 2 ? &S.hp : &S.ho); /* (the sections: nothing to press in) */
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
        editor_open(&languageField, languageQuery);
        return 1;
      }
      if (is_lang_filter(o) && strcmp(v, "all") && strcmp(v, "mine")) {
        toggle_filter_language(o, v);
        return 1;
      }
      if (o == &fontPicker && S.pick >= 2) { /* a font the device has */
        use_system_font(S.pick - 2);
        return 1;
      }
      if (is_only_filter(o)) /* Off: the languages ticked are forgotten, so the next choice starts clean */
        store_set_node("streamOnlyLangs", cJSON_CreateArray());
      if (o == &tickPicker) { /* ticks: the page stays */
        if (is_from_ticks(cats[S.cat].row[S.idx].o))
          from_toggle(S.pick);
#if SB_WEBOS
        else if (is_card_ticks(cats[S.cat].row[S.idx].o))
          card_toggle(S.pick);
#endif
        else if (is_svc_ticks(cats[S.cat].row[S.idx].o))
          svc_toggle(S.pick);
        else
          tick_toggle(S.pick);
        return 1;
      }
      if (!strcmp(o->k, "prefQuality")) { /* ticks: the page stays; the last tick cannot be taken off */
        qual_toggle(S.pick);
        return 1;
      }
      if (!strcmp(o->k, "titleHide")) {
        page_toggle(S.pick);
        return 1;
      }
      close_pick();
      set_val(cats[S.cat].row[S.idx].o, v, 0);
      return 1;
    } else if (k == K_LEFT || k == K_BACK) {
      back_from_pick();
      return 1;
    }
    return 1;
  }
  if (S.zone == 3) { /* the sections: Left and Right show each, Down goes to its pages */
    int find = S.tab == SEC_FIND;
    if (k == K_UP)
      topnav_focus();
    else if (k == K_BACK)
      return 0;
    else if (k == K_LEFT || k == K_RIGHT) {
      int t = S.tab + (k == K_RIGHT ? 1 : -1);
      if (t < 0 || t > SEC_FIND)
        nudge_start(&S.nudge, k);
      else
        go_tab(t);
    } else if (find && k == K_DOWN && !findQuery[0])
      nudge_start(&S.nudge, k);
    else if (!find_edit()) {
      S.zone = find ? 1 : 0;
      S.idx = 0;
    }
    return 1;
  }
  if (S.zone == 0) {
    if (k == K_BACK)
      return 0;
    if (k == K_DOWN || k == K_UP) {
      int to = sec_step(S.sec, S.cat, k == K_DOWN ? 1 : -1);
      if (to >= 0)
        go_page(to, 0, 0, k == K_DOWN ? 1 : -1);
      else if (k == K_UP)
        S.zone = 3;
      else
        nudge_start(&S.nudge, k);
    } else if (k == K_LEFT)
      nudge_start(&S.nudge, k);
    else if (k == K_RIGHT || k == K_OK) {
      S.zone = 1;
      S.idx = 0;
    }
    return 1;
  }
  Cat *cat = &cats[S.cat];
  Setting *op = S.idx < cat->n ? cat->row[S.idx].o : NULL;
  if (best_speed_busy()) {
    if (k == K_BACK) {
      best_speed_cancel();
      toast(T("Speed test stopped"), 1800, NULL);
    } else
      nudge_start(&S.nudge, k);
    return 1;
  } /* the test: held on its row, in view, till it lands; Back stops it */
  if (wnBtn) {
    if (cat->id != PG_ABOUT)
      wnBtn = 0;
    else {
      if (k == K_OK)
        welcome_show_whatsnew();
      else if (k == K_DOWN)
        wnBtn = 0;
      else if (k == K_LEFT || k == K_BACK) {
        wnBtn = 0;
        rows_back();
      } else
        nudge_start(&S.nudge, k);
      return 1;
    }
  }
  if (k == K_UP && S.idx == 0 && cat->id == PG_ABOUT) {
    wnBtn = 1;
    return 1;
  } /* up from About's first row: What's new */
  if (op && op->off && (k == K_OK || k == K_RIGHT)) {
    nudge_start(&S.nudge, k);
    return 1;
  } /* a greyed row: read, not changed */
  if (op && op->off && k == K_LEFT) {
    rows_back();
    return 1;
  } /* (and Left goes back to the list: it has no values to flick through) */
  if (op && (k == K_OK || k == K_RIGHT) && row_opens(op))
    return 1;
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
    if (!find_back())
      rows_back();
    return 1;
  } else if ((k == K_LEFT || k == K_RIGHT) && op &&
             (!strcmp(op->k, "autoBestOrder") || !strcmp(op->k, "autoAddonOrder") || rows_order_row(op) ||
              is_ticks(op) || rows_ticks_row(op) || is_own_ticks(op))) {
    if (k == K_RIGHT)
      open_pick();
    else
      rows_back();
    return 1;
  } else if ((k == K_LEFT || k == K_RIGHT) && op && op->info) {
    if (k == K_LEFT)
      rows_back();
    else
      nudge_start(&S.nudge, k);
  } else if (k == K_RIGHT && op && !strncmp(op->k, "__go", 4))
    find_go(atoi(op->k + 4));
  else if (k == K_RIGHT && op && op->action)
    nudge_start(&S.nudge, k);
  else if (k == K_RIGHT && op && !op->action && op->nopts > 0) {
    /* Left and Right move, and never change a value: passing by, one press made the picture size Zoom */
    if (is_switch(op))
      nudge_start(&S.nudge, k);
    else
      open_pick();
  } else if (k == K_LEFT)
    rows_back();
  else if (k == K_OK && op) {
    if (op->info)
      return 1;
    if (op->action) {
      if (!strcmp(op->k, "__find")) {
        editor_open(&findField, findQuery);
        return 1;
      }
      if (!strncmp(op->k, "__go", 4)) {
        find_go(atoi(op->k + 4));
        return 1;
      }
      if (!strcmp(op->k, "__lanStream")) {
        editor_open(&serverField, store_get("lanStream", ""));
        return 1;
      }
      if (!strcmp(op->k, "__avoid")) {
        editor_open(&avoidField, store_get("prefAvoid", ""));
        return 1;
      }
      if (!strcmp(op->k, "__usenet")) {
        usenet_open_editor();
        return 1;
      }
      if (!strcmp(op->k, "__usenetOff")) {
        store_remove(USENET_STORE_KEY);
        relang();
        toast(T("The Usenet provider is gone"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__coll")) {
        coll_card();
        return 1;
      }
      if (!strncmp(op->k, "__tvUnlock", 10)) {
        tv_pin_open(op->k + 10, IPTV_PIN_UNLOCK);
        return 1;
      }
      if (!strncmp(op->k, "__tvSort", 8)) {
        open_pick();
        return 1;
      }
      if (!strcmp(op->k, "__iptvAdd")) {
        editor_open(&iptvUrlField, "");
        return 1;
      }
      if (!strcmp(op->k, "__iptvPhone")) {
        qrcard_show_iptv(on_iptv_card, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__iptvXt")) {
        editor_open(&xtServerField, "");
        return 1;
      }
      if (!strcmp(op->k, "__iptvNow")) {
        iptv_refresh_now();
        toast(T("Getting the playlists again"), 2000, NULL);
        return 1;
      }
      if (!strncmp(op->k, "__iptvdel", 9)) {
        snprintf(iptvRemoveId, sizeof iptvRemoveId, "%s", op->k + 9);
        confirm_show(T1("Remove {s}?", "s", op->lb),
                     T("The playlist and its saved copy are deleted from this device. Channels in My List stay there, "
                       "but stop playing."),
                     T("Remove"), T("Cancel"), iptv_remove_asked, iptvRemoveId);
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
      if (!strcmp(op->k, "__historyOff")) {
        history_disconnect();
        prof_refresh();
        return 1;
      }
      if (!strcmp(op->k, "__historyTrakt") || !strcmp(op->k, "__historySimkl")) {
        history_connect(!strcmp(op->k, "__historyTrakt") ? HISTORY_TRAKT : HISTORY_SIMKL, prof_refresh);
        return 1;
      }
      if (!strcmp(op->k, "__trakt")) {
        qrcard_show_trakt(on_trakt_card, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__wetrakr")) {
        wetrakr_connect();
        return 1;
      }
      if (!strcmp(op->k, "__torbox")) {
        torbox_connect();
        return 1;
      }
      if (!strcmp(op->k, "__torboxAll")) {
        torbox_count(); /* (the question comes with the answer: torbox_all_ask) */
        return 1;
      }
      if (!strcmp(op->k, "__torboxOff")) {
        torbox_disconnect();
        relang();
        return 1;
      }
      if (!strcmp(op->k, "__wetrakrOff")) {
        wetrakr_disconnect();
        relang();
        return 1;
      }
      if (!strcmp(op->k, "__wetrakrSync")) {
        wetrakr_sync_request();
        toast(T("Syncing…"), 2000, NULL);
        return 1;
      }
      if (!strcmp(op->k, "__wetrakrImport")) {
        wetrakr_import_ask();
        return 1;
      }
      if (!strcmp(op->k, "__wetrakrUnimport")) {
        char body[600];
        snprintf(body, sizeof body, "%s%s%s",
                 T("They leave My List, here and in your account. What you watched and your place in it stay."),
                 !strcmp(store_get("wetrakrAutoImport", "false"), "true") ? " " : "",
                 !strcmp(store_get("wetrakrAutoImport", "false"), "true") ? T("Automatic import is turned off.") : "");
        confirm_show(T("Remove imported titles?"), body, T("Remove"), T("Cancel"), wetrakr_import_undo, NULL);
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
      if (!strcmp(op->k, "__party")) {
        if (partyapp_active()) {
          partyapp_leave();
          prof_refresh();
        } else {
          editor_open(&partyField, "");
        }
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
      else if (!strcmp(op->k, "__stagain"))
        app_go(SCR_LOGIN, "again", 1);
      else if (!strcmp(op->k, "__sync"))
        sync_now();
      else if (!strcmp(op->k, "__profiles"))
        profiles_open(PF_SWITCH);
      else if (!strcmp(op->k, "__kids"))
        kids_ask();
      else if (!strcmp(op->k, "__kidsAdd"))
        profiles_open_add();
      else if (!strcmp(op->k, "__kidsSwitch"))
        profiles_open(PF_SWITCH);
      else if (!strcmp(op->k, "__kidsPin"))
        profiles_open_set_pin();
      else if (!strcmp(op->k, "__profadd"))
        profiles_open_add();
      else if (!strcmp(op->k, "__profrename"))
        profiles_open_rename();
      else if (!strcmp(op->k, "__profpin"))
        profiles_open_set_pin();
      else if (!strcmp(op->k, "__profpinoff")) {
        prof_pin_set(prof_current(), "");
        prof_refresh();
      } else if (!strncmp(op->k, "__profrm", 8)) {
        int id = atoi(op->k + 8);
        NvProfile p;
        for (int i = 0; i < prof_count(); i++)
          if (prof_get(i, &p) && p.index == id) { /* a locked profile's PIN first, then the confirmation */
            if (p.pin)
              profiles_ask_pin(i, prof_remove_confirm);
            else
              prof_remove_confirm(id);
          }
      } else if (!strcmp(op->k, "__setSave") || !strcmp(op->k, "__setLoad")) {
        if (!(op->k[5] == 'S' ? setbackup_save() : setbackup_load()))
          toast(T("A writable USB drive is required"), 2500, NULL);
      } else if (!strcmp(op->k, "__logs"))
        logcard_show();
      else if (!strcmp(op->k, "__guide"))
        welcome_show_guide();
      else if (!strcmp(op->k, "__support")) {
#if SB_PRECISE_POINTER_NAV
        pointerScroll &= ~SCROLL_OPTIONS; /* clicked half in view: its code comes into view */
#endif
        if (form_touch())
          app_open_external(welcome_support_url(), NULL); /* a phone cannot scan its own screen */
        else if (welcome_github_url()[0]) {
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
  osk_tick(&editor.keyboard, dt);
  static int hadParty;
  if (hadParty != partyapp_active()) {
    hadParty = partyapp_active();
    prof_refresh();
  }
  {
    static int profOpen;
    int o = profiles_is_open();
    if (profOpen && !o)
      prof_refresh(); /* (a profile was added, or a PIN chosen, from the Account page) */
    profOpen = o;
  }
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
              : c == TK_SAVE ? T("Could not save the TMDB key")
              : c == TK_BAD ? T("TMDB did not accept that key")
                            : T("TMDB did not answer: try again in a moment"),
              2500, NULL);
      recs_rows_again();
      relang();
    }
  } /* (Settings > Keys says where the key comes from) */
  {
    static unsigned iptvSig;
    unsigned sig = iptv_generation();
    IptvInfo in;
    for (int i = 0; iptv_info(i, &in); i++)
      sig = sig * 31 + (unsigned)in.channels * 7 + (unsigned)in.state * 3 + (unsigned)in.refreshing;
    if (sig != iptvSig) { /* a playlist was fetched, or could not be: its row says so */
      iptvSig = sig;
      relang();
      tabs_refresh();
    }
  }
  setbackup_tick();
#if SB_WEBOS
  if (plat_ext4_serial() != ext4Seen) {
    ext4_row();
    play_layout();
    S.dirty = 1;
  }
#endif
  if (usb_serial() != usbSeen) {
    aboutSeen = update_serial() - 1; /* (the settings kept on a drive: their rows, below) */
    usb_row();
    play_layout();
    S.dirty = 1;
  } /* a drive came or went, or its switch moved */
  int inTorbox;
  if (!app_overlay && torbox_counted(&inTorbox))
    torbox_all_ask(inTorbox);
  if (torbox_connected() != torboxOn || wetrakr_connected() != wetrakrOn || wetrakr_import_rows() != wetrakrImport)
    relang(); /* its card signed in, or its sign-in ended: the rows for it come and go */
  if (update_serial() != aboutSeen) {
    nabout = about_opts();
    pages_again();
  } /* the update moved on: its rows follow */
  if (S.dirty)
    layout();
  nudge_tick(&S.nudge, dt);
  tween_tick(&S.catsY, dt);
  tween_tick(&S.optsY, dt);
  tween_tick(&S.pickY, dt);
  tween_tick(&S.pkA, dt);
  if (*tvList && S.zone != 2 && S.pkA.v < 0.001f)
    *tvList = 0;
  if (*tvList && S.zone == 2 && tvGeneration != iptv_position_revision())
    tv_page(TV_GROUP_MENU);
  if (svcsGen != services_gen()) { /* the region's streaming services came in */
    svcsGen = services_gen();
    if (cJSON_GetArraySize(store_node(SERVICES_KEY)))
      ROWS_PAGES(p) rows_changed(p);
    if (S.zone == 2 && !strcmp(pick_setting()->k, "__svcTicks")) {
      svc_fill(cats[S.cat].row[S.idx].o);
      S.pick = S.pick < nsvcs ? S.pick : nsvcs ? nsvcs - 1 : 0;
    }
  }
  RowsPage *rp = S.cat < ncat ? rows_page(cats[S.cat].id) : NULL;
  if (rp) { /* the addons changed under Home rows or Catalogue rows (a sync, another device) */
    unsigned g = rp->gen;
    rows_read(rp);
    if (g != rp->gen) {
      rows_refresh();
      S.dirty = 1;
      if (S.zone == 2 && !ordMode) /* (an open choice may be of a row that moved or went; an order closes below) */
        close_pick();
    }
  }
#if SB_WEBOS
  static unsigned cardSeen;
  if (S.cat < ncat && cats[S.cat].id == PG_CARDS && cardSeen != store_serial()) { /* (the same for its Home rows) */
    cardSeen = store_serial();
    static HomeRow now[HOME_ORD_MAX];
    int n = watchnext_catalogues(now, HOME_ORD_MAX);
    if (n != ncardRows || memcmp(now, cardRows, (size_t)n * sizeof *now)) {
      card_opts();
      S.dirty = 1;
    }
  }
#endif
  if (ordMode && (ord_stale() || S.idx >= cats[S.cat].n || strcmp(cats[S.cat].row[S.idx].o->k, ord_key_of(ordMode)))) {
    ord_drop(); /* its row went (the ranking is no longer Custom) or its addons changed: save a lifted row, close */
    ordMode = 0;
    if (S.zone == 2)
      close_pick();
  } else if (ordMode && S.zone != 2 && S.pkA.v < 0.001f) {
    ord_drop();
    ordMode = 0; /* the page has faded out */
  }
  tween_tick(&S.pkX, dt);
  tween_tick(&S.tabX, dt);
  tween_tick(&S.tabW, dt);
  hl_tick(&S.hc, dt);
  hl_tick(&S.ho, dt);
  hl_tick(&S.hp, dt);
  for (int i = 0; i < S.optN; i++) {
    tween_tick(&S.ra[i].swK, dt);
    tween_tick(&S.ra[i].swC, dt);
    tween_tick(&S.ra[i].dy, dt);
  }
  {
    int kz = S.zone + (best_speed_busy() ? 10 : 0), kh = S.zone == 1 ? row_hint() : S.keysHint;
    if (kz != S.keysZone || kh != S.keysHint) {
      S.keysHint = kh;
      S.keysZone = kz;
      S.keysAt = app_now();
    }
  } /* each new set of key hints fades in */
  /* the categories scroll only as far as the focus needs; the panel keeps the focused row clear of its bottom edge */
  int lc = S.cat < ncat && S.tab < SEC_N ? cat_listed(S.cat) : -1; /* (Find a setting is no page of the list) */
  float cb = lc < 0 ? 0 : S.catY[lc] + 64, cy = cb > COLH - 60 ? cb - COLH + 60 : 0;
#if SB_PRECISE_POINTER_NAV
  if (!(pointerScroll & SCROLL_CATEGORIES))
#endif
    tween_to(&S.catsY, -cy, 0.22f, EASE_CSS_EASE);
  hl_to(&S.hc, lc < 0 ? 0 : S.catY[lc], 64, lc >= 0, S.zone == 0 ? SET_FOCUS : WHITE_A(46));
  if (S.tabW.v < 1) {
    tween_set(&S.tabX, S.tx[S.tab]);
    tween_set(&S.tabW, S.tw[S.tab]);
  }
  tween_to(&S.tabX, S.tx[S.tab], 0.24f, EASE_SNAP);
  tween_to(&S.tabW, S.tw[S.tab], 0.24f, EASE_SNAP);
  int oz = (S.zone == 1 || S.zone == 2) && S.cat == S.shown && S.idx < S.optN;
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
  if (S.zone == 0 || S.zone == 3)
    findFrom = 0;
  hlIn = oz && S.idx < cats[S.cat].n && cats[S.cat].row[S.idx].o->sub ? SUBIN : 0;
  hl_to(&S.ho, oz ? S.optY[S.idx] : 0, oz ? S.optH[S.idx] : 68, oz && !wnBtn,
        oz && S.idx < cats[S.cat].n && cats[S.cat].row[S.idx].o->off ? WHITE_A(46) : SET_FOCUS);
  if (S.zone == 2) {
    const Setting *o = pick_setting();
    float height = PKH - pick_top(o);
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
/* a choice in focus is shown before it is taken: the subtitles' looks are read through here */
static const Setting *tryO;
static const char *tryV;
static const char *sub_get(const char *k, const char *def) {
  return tryO && !strcmp(tryO->k, k) ? tryV : store_get(k, def);
}
static unsigned subSig;
static double subAt;
static GfxLayer subLayer;
static void preview_subs(float x, float y, float w, float h) {
  prev_frame(x, y, w, h, 0.25f);
  int px = (int)(34 * SUBSIZE_PCT[subsize_id(sub_get("subtitleSize", "2"))] / 100.0f + 0.5f);
  uint32_t col = hexcol(sub_get("subsColor", "#ffffff")), ol = hexcol(sub_get("subsOutlineColor", "#000000"));
  float bo = subbg_alpha(subbg_id(sub_get("subsBgStyle", "0")));
  int edge = subedge_flags(sub_get("subsEdge", "outline"));
  int weight = subfont_weight();
  int opc = atoi(sub_get("subsOpacity", "100"));
  float op = opc >= 50 && opc < 100 ? opc / 100.0f : 1;
  int pos = SUBPOS_PCT[subpos_id(sub_get("subsPos", "0"))];
  unsigned sig = (unsigned)px * 2654435761u ^ col ^ (ol << 1) ^ (unsigned)(bo * 1000) ^ (unsigned)opc << 20 ^
                 (unsigned)(pos + 8) << 26 ^ (unsigned)edge * 40503u ^ (unsigned)weight * 7919u;
  if (sig != subSig) {
    if (subSig)
      subAt = app_now();
    subSig = sig;
  }
  gfx_rrect_v(x, y, w, h, 18, BLACK_A(0), BLACK_A(170)); /* the player's shade at the foot */
  const char *line = T("I came back to tell you something.");
  float maxW = w - 80, lh = text_line_height(px) * 1.1f;
  static int cPx, cWeight, cN;
  static float cW, cMax;
  static unsigned cLg; /* measured once per size and language */
  if (cPx != px || cWeight != weight || cLg != i18n_gen() || cMax != maxW) {
    cPx = px;
    cWeight = weight;
    cLg = i18n_gen();
    cMax = maxW;
    cN = text_wrap_count(line, maxW, 2, px, weight, 0);
    cW = text_width(line, px, weight, 0);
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
    if (edge & SUBEDGE_SHADOW) {
      float so[3][2], sa[3];
      subedge_shadow(px, so, sa);
      for (int d = 2; d >= 0; d--)
        text_draw_wrapped(line, x + dx + w / 2 + so[d][0], ty + dy + so[d][1], maxW, 2, px, weight, col_alpha(ol, sa[d]),
                          0, ALIGN_CENTER, lh);
    }
    for (int d = 0; d < 8 && (edge & SUBEDGE_OUTLINE); d++) {
      float an = d * 0.785f, ox = cosf(an) * 2.2f, oy = sinf(an) * 2.2f;
      text_draw_wrapped(line, x + dx + w / 2 + ox, ty + dy + oy, maxW, 2, px, weight, col_alpha(ol, 0.9f), 0, ALIGN_CENTER,
                        lh);
    }
    text_draw_wrapped(line, x + dx + w / 2, ty + dy, maxW, 2, px, weight, col, 0, ALIGN_CENTER, lh);
  }
  if (lr == -1)
    gfx_opacity_pop();
  if (lr >= 0)
    gfx_layer_end(&subLayer, op, x, ty - 8);
  gfx_offset_pop();
  gfx_opacity_pop();
  gfx_clip_pop();
  gfx_ring(x, y, w, h, 18, 1.5f, WHITE_A(40));
}
static void line(const char *s, float x, float y, float L, int px, int wt, uint32_t c, float tr, float maxW, int al);
/* WeTrakr's page: how the sync stands, and the accounts it keeps in step */
static void preview_sync(float x, float y, float w) {
  static WetrakrStatus st;
  static Uint32 at;
  Uint32 tk = SDL_GetTicks();
  if (!at || tk - at > 1000) {
    at = tk;
    wetrakr_status(&st);
  }
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, ar = rtl ? ALIGN_LEFT : ALIGN_RIGHT;
  char when[96] = "", wait[96];
  long ago = st.last ? (long)(time(NULL) - st.last) : 0;
  if (st.last)
    snprintf(when, sizeof when, "%s",
             ago < 60      ? T("Just now")
             : ago < 3600  ? Tn("{n} min ago", ago / 60)
             : ago < 86400 ? Tn("{n} h ago", ago / 3600)
                           : Tn("{n} days ago", ago / 86400));
  if (st.waiting)
    snprintf(wait, sizeof wait, "%s", Tn("Waiting to be sent: {n}", st.waiting));
  else
    snprintf(wait, sizeof wait, "%s", T("Nothing waiting"));
  const char *head = st.syncing  ? T("Syncing…")
                     : st.failed ? T("The last sync did not finish. It is tried again")
                     : !st.last  ? T("Waiting for the first sync")
                                 : T("Everything is in step");
  gfx_rrect(x, y, w, SYNC_H, 18, RGB(0x1c, 0x1a, 0x24));
  float ww = when[0] ? text_width(when, 24, 500, 0) + 24 : 0;
  line(head, rtl ? x + w - 30 : x + 30, y + 24, 40, 30, 600, WHITE_A(250), -0.2f, w - 60 - ww, al);
  if (when[0])
    line(when, rtl ? x + 30 : x + w - 30, y + 24, 40, 24, 500, WHITE_A(160), 0, 0, ar);
  int nuvio = acct_is_nuvio(), other = acct_other_kept();
  const char *rest = other ? T("When you switch to it") : T("Not signed in");
  const char *nm[3] = { "Stremio", "WeTrakr", "Nuvio" };
  const char *ds[3] = { nuvio ? rest : T("In use now"), wait, nuvio ? T("In use now") : rest };
  float bw = (w - 60 - 32) / 3;
  for (int i = 0; i < 3; i++) {
    float bx = x + 30 + (rtl ? 2 - i : i) * (bw + 16), by = y + 82, tx = rtl ? bx + bw - 22 : bx + 22;
    int here = i == 1 || (i == 2) == nuvio || other;
    gfx_rrect(bx, by, bw, SYNC_H - 82 - 26, 14, WHITE_A(here ? 20 : 10));
    line(nm[i], tx, by + 16, 34, 26, 600, WHITE_A(here ? 245 : 150), 0, bw - 44, al);
    text_draw_wrapped(ds[i], tx, by + 54, bw - 44, 2, 22, 400, WHITE_A(here ? 175 : 125), 0, al, 28);
  }
}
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
static const char *about_state(void) {
  const char *av = update_avail();
  int st = update_state();
  return av                   ? T1("Version {v} is available", "v", av)
         : st == UPD_CHECKING ? T("Checking for updates…")
         : st == UPD_ERROR    ? T("Could not check for updates")
                              : T("Up to date");
}
static float about_state_w(void) {
  return 40 + text_width(about_state(), 26, 700, 0);
}
static float about_new_w(void) { /* the What's new button */
  return 40 + 26 + 10 + text_width(T("What\xe2\x80\x99s new"), 26, 700, 0);
}
static int about_two_rows(void) { /* the button goes under the state where the two are too long for one line */
  return about_state_w() + 14 + about_new_w() > CLW - 30 - AB_ICO - 30 - 30;
}
static float about_bh(void) { /* the words beside the icon */
  float sh = 16 + text_line_height(26);
  return text_line_height(46) + 4 + text_line_height(28) + 14 + sh + (about_two_rows() ? 12 + sh : 0);
}
static float about_hd(void) {
  float b = about_bh();
  return b > AB_ICO ? b : AB_ICO;
} /* the head: icon and words, centred */
static float about_h(void) {
  static float h;
  static unsigned ser = ~0u, lg;
  if (ser == update_serial() && lg == i18n_gen())
    return h; /* measured once per change (the notes, the language, the Text size), not per frame */
  ser = update_serial();
  lg = i18n_gen();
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
  gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
  static char icon[1100];
  if (!icon[0])
    snprintf(icon, sizeof icon, "file://%s/icon.png", plat_asset_dir());
  float ix = rtl ? x + w - 30 - AB_ICO : x + 30, asp;
  GLuint t = img_get(icon, 256, 256, &asp);
  if (t)
    gfx_image(t, ix, y + 28 + (about_hd() - AB_ICO) / 2, AB_ICO, AB_ICO, 0, WHITE_A(255), 0, 0, 1, 1);
  const char *stt = about_state();
  float sh = 16 + text_line_height(26), ty = y + 28 + about_hd() / 2 - about_bh() / 2,
        tx = rtl ? ix - 30 : ix + AB_ICO + 30;
  text_draw("Origin", tx, ty, 46, 800, WHITE_A(255), -0.8f, 0, al);
  ty += text_line_height(46) + 4;
  text_draw(T1("Version {v}", "v", update_current()[0] ? update_current() : "…"), tx, ty, 28, 500, WHITE_A(200), 0, 0,
            al);
  ty += text_line_height(28) + 14;
  float sw = about_state_w(), sx = rtl ? tx - sw : tx;
  gfx_rrect(sx, ty, sw, sh, sh / 2, av ? ACC : WHITE_A(24));
  text_draw(stt, sx + 20, ty + sh / 2 - text_line_height(26) / 2.0f, 26, 700, av ? ACC_FG : WHITE_A(230), 0, 0,
            ALIGN_LEFT);
  {
    const char *wl = T("What\xe2\x80\x99s new");
    float ww = about_new_w(), wx = rtl ? sx - 14 - ww : sx + sw + 14;
    if (about_two_rows()) {
      wx = rtl ? tx - ww : tx;
      ty += sh + 12;
    }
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
/* a USB notice: Debrid and buffering, on the USB drive's row (there it is switched on) */
static void open_page(int id, const char *pat) { /* on the first row, or on one by its key */
  int i = cat_of(id), j = 0;
  if (i < 0)
    return;
  while (pat && j < cats[i].n && !setmap_match(pat, cats[i].row[j].o->k))
    j++;
  go_page(i, 1, j < cats[i].n ? j : 0, i >= S.cat ? 1 : -1);
}
void settings_open_usb(void) {
  open_page(PG_DEBRID, "usbCache_*|__usbNone");
}
void settings_open_keys(void) {
  open_page(PG_KEYS, NULL);
}
void settings_open_about(void) {
  open_page(PG_ABOUT, NULL);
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
    go_page(i, 0, 0, i > S.cat ? 1 : -1);
    w = 1;
  }
  if (w || S.zone != 0)
    S.zone = 0;
}
static void tab_focus(int t, int b) {
  (void)b;
#if !SB_PRECISE_POINTER_NAV
  if (app_scroll_hold()) {
    topnav_leave();
    return;
  }
#endif
  topnav_leave();
  if (S.tab != t)
    go_tab(t);
  S.zone = 3;
}
static void tab_act(int t, int b) {
  tab_focus(t, b);
  key(K_OK);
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
  } else if (ord_tap(i))
    return;
  else
    pick_focus(i, 0);
  key(K_OK);
}

static float categories_height(void) {
  return S.catsH + 60;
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
    float preview = pick_top(o);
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
   there (OK turns it over) */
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
  int nl = text_wrap_count(T(o->ds), tw, 3, DS_PX, 500, 0);
  float hd = text_line_height(30) + 10 + nl * DS_LH + (gh[0] ? 16 + 40 : 0), ty = y + h / 2 - hd / 2;
  icon_draw("g_heart", rtl ? L - 30 : L, ty + 2, 30, f ? ACC_FG : ACC2);
  text_draw(T(o->lb), rtl ? L - 42 : L + 42, ty, 30, 800, f ? ACC_FG : WHITE_A(255), -0.4f, tw - 42, al);
  text_draw_wrapped(T(o->ds), L, ty + text_line_height(30) + 10, tw, 3, DS_PX, 500,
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
  float rw = rc->rw, tw = CLW - 48 - rw;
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
  line(o_lb(o), L, y + 16, 34, o->sub ? 26 : 30, o->sub ? 500 : 500, lc, -0.2f, tw, al);
  if (o->ds[0] && keep_ds(o)) {
    text_draw_wrapped(o_ds(o), L, y + 16 + 34 + 4 + (DS_LH - text_line_height(DS_PX)) / 2, tw, DS_MAX, DS_PX, 400, dc,
                      0, al, DS_LH);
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
    gfx_circle(sx + 18 + 28 * (rtl ? 1 - kk : kk), sy + 18, 14, knob); /* (on: at the end of the line of reading) */
  } else if ((!o->action && !o->info) || tail(o)) { /* the value, and the arrow to its choices */
    const char *vt = rc->vt;
    float vy = y + h / 2 - 17, ve = since(r->vAt);
    float aw = rc->aw;
    uint32_t vc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_VALUE, cc = light ? col_alpha(SET_FOCUS_TEXT, 0.7f) : SET_VALUE;
    if (!o->off)
      line(rtl ? "\xe2\x80\xb9 " : " \xe2\x80\xba", R, vy, 34, 26, 600, cc, 0, 0, ar);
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
  go_page(i, 1, 0, 1);
  scroller_set(&phS[1], 0);
  phGo = -1;
  find_edit();
}
/* Language, first on the root: its choices open at once (Home, gear, Language, pick) */
static void ph_lang(int a, int b) {
  (void)a;
  (void)b;
  open_page(PG_LOOK, "uiLang");
  key(K_OK);
  if (S.zone == 2) {
    S.quick = 1;
    scroller_set(&phS[2], 0);
  }
}
static void ph_row(int j, int b) {
  (void)b;
  Cat *c = &cats[S.cat];
  if (j < 0 || j >= c->n)
    return;
  Setting *o = c->row[j].o;
  if (o->off || o->info)
    return;
  S.zone = 1;
  S.idx = j;
  if (row_opens(o))
    return;
  key(K_OK);
  if (S.zone == 2)
    scroller_set(&phS[2], 0);
}
/* a phone's list of an order follows the row its arrows move (52 a row, under the hint) */
static void ord_follow(void) {
  if (!form_touch())
    return;
  Scroller *sc = &phS[2];
  float view = phone_bottom() - phone_content_top() - PH_TOPBAR, y = 60 + S.pick * 52.0f;
  if (y < sc->off || y + 104 > sc->off + view)
    scroller_to(sc, fmaxf(0, y < sc->off ? y - 52 : y + 104 - view));
}
static void ph_pick(int j, int b) {
  (void)b;
  if (S.zone != 2 || ord_tap(j))
    return;
  S.pick = j;
  key(K_OK);
}
/* "OK" as a word in the first l bytes of s, not letters of a longer one (a server's name) */
static int names_ok(const char *s, size_t l) {
#define LETTER(c) (((c) >= 'A' && (c) <= 'Z') || ((c) >= 'a' && (c) <= 'z') || ((c) >= '0' && (c) <= '9'))
  for (size_t i = 0; i + 2 <= l; i++)
    if (s[i] == 'O' && s[i + 1] == 'K' && (!i || !LETTER(s[i - 1])) && (i + 2 >= l || !LETTER(s[i + 2])))
      return 1;
#undef LETTER
  return 0;
}
/* what a row does, without the sentence that names the remote's OK: a row is tapped here */
static const char *ph_says(const char *ds) {
  static char o[640];
  size_t n = 0;
  if (!strstr(ds, "OK") || strlen(ds) >= sizeof o)
    return ds;
  for (const char *p = ds; *p;) {
    const char *e = strstr(p, ". ");
    size_t l = e ? (size_t)(e - p) + 2 : strlen(p);
    if (!names_ok(p, l)) {
      memcpy(o + n, p, l);
      n += l;
    }
    p += l;
  }
  while (n && (o[n - 1] == ' ' || o[n - 1] == '.'))
    n--;
  o[n] = 0;
  return o;
}
static void ph_back(int a, int b) {
  (void)a;
  (void)b;
  app_back();
}
/* a name on a phone's page takes up to `max` lines before it is cut; drawn in the middle of h (0: from y down) */
#define PH_LB_LINE 19.0f
static int ph_name_lines(const char *t, float w, int max, int px, int weight) {
  int n = text_width(t, px, weight, 0) <= w ? 1 : text_wrap_count(t, w, max, px, weight, 0);
  return n > 1 ? n : 1;
}
static void ph_name(const char *t, float x, float y, float w, float h, int max, int px, int weight, uint32_t col) {
  int n = ph_name_lines(t, w, max, px, weight);
  if (h > 0)
    y += (h - (n - 1) * PH_LB_LINE - text_line_height(px)) / 2;
  if (n == 1)
    text_draw(t, x, y, px, weight, col, 0, w, ALIGN_LEFT);
  else
    text_draw_wrapped(t, x, y, w, max, px, weight, col, 0, ALIGN_LEFT, PH_LB_LINE);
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
    ph_icon_dir("ph_back", PH_M + 6, top + PH_TOPBAR / 2 - 12, 24, PH_TXT);
    hit_act(0, top, 64, PH_TOPBAR, ph_back, 0, 0);
    x = 60;
  }
  if (back && text_width(t, 19, 800, -0.3f) > SB_W - x - PH_M) { /* a row's whole name: smaller, on two lines */
    ph_name(t, x, top, SB_W - x - PH_M, PH_TOPBAR, 2, 16, 800, PH_TXT);
    return;
  }
  text_draw(t, x, top + PH_TOPBAR / 2 - text_line_height(back ? 19 : 22) / 2.0f, back ? 19 : 22, 800, PH_TXT, -0.3f,
            SB_W - x - PH_M, ALIGN_LEFT);
}
static void ph_chevron(float x, float y) { /* the Back arrow turned: pointing on */
  icon_draw_rot("ph_back", x, y, 18, WHITE_A(70), gfx_mirrored() ? 0 : 180);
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
  /* one column: a phone's width, at most the title page's 680 on a tablet (a label and its value stay together) */
  float top = phone_content_top() + PH_TOPBAR, bottom = phone_bottom(), W = (SB_W < 680 ? SB_W : 680) - 2 * PH_M,
        X0 = (SB_W - W) / 2;
  Scroller *sc = &phS[lv];
  touch_region(0, top, SB_W, bottom - top, NULL, sc);
  gfx_clip_push(0, top, SB_W, bottom - top);
  float y = top + 8 - sc->off;
  if (lv == 0) {
    if (S.acct[0]) {
      text_draw(S.acct, X0, y + 4, PH_TX_SMALL + 1, 600, PH_TXT2, 0, W, ALIGN_LEFT);
      y += 32;
    }
    { /* the language of the app: one tap from the root, its value read at a glance */
      char vb[160];
      const char *v = val_text(&langS[0], vb, sizeof vb);
      float vw = text_width(v, PH_TX_BODY + 1, 600, 0);
      /* (no room for both on one line: large text, a narrow phone. The value goes under the name) */
      int under = text_width(T("Language"), PH_TX_BODY + 2, 600, 0) + 12 + vw > W - 66;
      float h = under ? 64 : 56;
      int pr = touch_pressed(NULL, ph_lang, 0, 0);
      if (pr)
        gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A(18));
      icon_draw("set_lang", X0, y + h / 2 - 12, 24, PH_TXT2);
      text_draw(T("Language"), X0 + 40, y + (under ? 11 : h / 2 - text_line_height(PH_TX_BODY + 2) / 2.0f),
                PH_TX_BODY + 2, 600, PH_TXT, 0, W - 60, ALIGN_LEFT);
      if (under)
        text_draw(v, X0 + 40, y + 34, PH_TX_SMALL + 1, 600, SET_VALUE, 0, W - 60, ALIGN_LEFT);
      else
        text_draw(v, X0 + W - 26, y + h / 2 - text_line_height(PH_TX_BODY + 1) / 2.0f, PH_TX_BODY + 1, 600, SET_VALUE,
                  0, vw + 2, ALIGN_RIGHT);
      ph_chevron(X0 + W - 14, y + h / 2 - 9);
      hit_act(X0 - 8, y, W + 16, h, ph_lang, 0, 0);
      y += h;
      gfx_rect(X0, y, W, 1, WHITE_A(14));
      y += 9;
    }
    /* Find a setting, then each section's pages under its name */
    for (int k = 0, g = -1, nc = cat_of(PG_FIND); k < ncat; k++) {
      int i = !k ? nc : k <= nc ? k - 1 : k;
      const Cat *c = &cats[i];
      if (c->up >= 0)
        continue;
      if (c->sec < SEC_N && c->sec != g) {
        g = c->sec;
        y += 16;
        text_draw(T(SETMAP_SEC[g]), X0, y, PH_TX_SMALL + 1, 600, PH_TXT2, 0, W, ALIGN_LEFT);
        y += 24;
      }
      float tx = X0 + 40, tw = W - 60 - (c->id == PG_ABOUT && update_avail() ? 20 : 0);
      int dl = c->ds && *c->ds ? ph_name_lines(T(c->ds), tw, 3, PH_TX_SMALL, 500) : 0;
      float h = dl ? 48 + 16 * dl : 52;
      int pr = touch_pressed(NULL, ph_cat, i, 0);
      if (pr)
        gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A(18));
      if (c->ic)
        icon_draw(c->ic, X0, y + h / 2 - 12, 24, PH_TXT2);
      text_draw(T(c->lb), tx, y + (h > 52 ? 11 : h / 2 - text_line_height(PH_TX_BODY + 2) / 2.0f), PH_TX_BODY + 2, 600,
                PH_TXT, 0, tw, ALIGN_LEFT);
      if (h > 52)
        text_draw_wrapped(T(c->ds), tx, y + 35, tw, 3, PH_TX_SMALL, 500, PH_TXT2, 0, ALIGN_LEFT, 16);
      ph_chevron(X0 + W - 14, y + h / 2 - 9);
      if (c->id == PG_ABOUT)
        phone_update_dot(X0 + W - 30, y + h / 2); /* an update is waiting: in About */
      hit_act(X0 - 8, y, W + 16, h, ph_cat, i, 0);
      y += h;
    }
  } else if (lv == 1) {
    Cat *c = &cats[S.cat];
    for (int j = 0; j < c->n; j++) {
      Setting *o = c->row[j].o;
      const char *lb = o_lb(o), *ds = o->ds[0] ? (o->raw ? o->ds : ph_says(T(o->ds))) : NULL;
      if (c->row[j].h) {
        y += j ? 18 : 4;
        if (c->row[j].h[0]) {
          text_draw(T(c->row[j].h), X0, y, PH_TX_SMALL + 1, 600, PH_TXT2, 0, W, ALIGN_LEFT);
          y += 22;
        }
      }
      int sw = is_switch(o);
      char vb[160];
      const char *v = !sw && !o->action && (o->nopts || o->info) ? val_text(o, vb, sizeof vb) : tail(o);
      /* a value that leaves too little for the name, or has too little itself, goes under both */
      const char *under = NULL;
      float vw = v ? text_width(v, PH_TX_SMALL + 1, 600, 0) : 0;
      if (vw > W * 0.4f || (v && text_width(lb, PH_TX_BODY + 1, 600, 0) + 20 + vw > W)) {
        under = v;
        v = NULL;
      }
      float rw = sw  ? 60
                 : v ? (text_width(v, PH_TX_SMALL + 1, 600, 0) > W * 0.4f ? W * 0.4f
                                                                          : text_width(v, PH_TX_SMALL + 1, 600, 0)) +
                           12
                     : 0;
      int dl = ds ? text_wrap_count(ds, W - rw - 8, DS_MAX, PH_TX_SMALL, 400, 0) : 0;
      float nameY = (ph_name_lines(lb, W - rw - 8, 3, PH_TX_BODY + 1, 600) - 1) * PH_LB_LINE;
      float h = 22 + 20 + nameY + (dl ? 4 + dl * 17 : 0);
      h += under ? 22 : 0;
      if (h < 56)
        h = 56;
      if (j == phGo) { /* come from Find a setting: into view, a little below the top */
        scroller_set(sc, fmaxf(0, y + sc->off - top - 90));
        phGo = -1;
        phGoRow = j;
      }
      if (y + h > top && y < bottom) {
        int pr = touch_pressed(NULL, ph_row, j, 0);
        float lit = findFrom && j == phGoRow ? 1.6f - since(phGoAt) : 0;
        if (lit > 0 && !pr)
          gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A((int)(26 * fminf(1, lit / 0.6f))));
        if (pr)
          gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A(18));
        if (o->off)
          gfx_opacity_push(0.4f);
        ph_name(lb, X0, y + 11, W - rw - 8, 0, 3, PH_TX_BODY + 1, 600, PH_TXT);
        if (dl)
          text_draw_wrapped(ds, X0, y + 34 + nameY, W - rw - 8, DS_MAX, PH_TX_SMALL, 400, PH_TXT2, 0, ALIGN_LEFT, 17);
        if (sw)
          ph_switch(X0 + W - 48, y + h / 2, !strcmp(cur_val(o), "true"));
        else if (under)
          text_draw(under, X0, y + h - 31, PH_TX_SMALL + 1, 600, SET_VALUE, 0, W, ALIGN_LEFT);
        else if (v)
          text_draw(v, X0 + W, y + h / 2 - text_line_height(PH_TX_SMALL + 1) / 2.0f, PH_TX_SMALL + 1, 600, SET_VALUE, 0,
                    W * 0.4f, ALIGN_RIGHT);
        if (o->off)
          gfx_opacity_pop();
        gfx_rect(X0, y + h - 1, W, 1, WHITE_A(10));
        hit_act(X0 - 8, y, W + 16, h, ph_row, j, 0);
      }
      y += h;
    }
  } else {
    const Setting *o = pick_setting();
    const char *cur = cur_val(o);
    if (ordMode) {
      int hl = text_wrap_count(ord_hint(), W, 3, PH_TX_SMALL, 400, 0);
      text_draw_wrapped(ord_hint(), X0, y + 6, W, 3, PH_TX_SMALL, 400, PH_TXT2, 0, ALIGN_LEFT, 17);
      y += 12 + hl * 17 + 8;
    }
    for (int j = 0; j < o->nopts; j++) {
      float h = 52;
      if (y + h < top || y > bottom) {
        y += h;
        continue;
      }
      int on = *tvList ? tvSource && tvSource == j : choice_selected(o, j, cur);
      int pr = touch_pressed(NULL, ph_pick, j, 0);
      if (pr)
        gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A(18));
      char ob[160];
      const char *lb = *tvList ? tv_label(j, ob, sizeof ob) : ordMode ? ord_label(j, ob, sizeof ob)
                       : !strcmp(o->k, "uiLang")
                           ? (!strcmp(o->opts[j].v, "auto")
                                  ? T1("Auto ({lang})", "lang", i18n_lang_name(i18n_tv_lang()))
                                  : i18n_lang_name(o->opts[j].v))
                           : T(o->opts[j].lb);
      ph_name(lb, X0, y, W - (ordMode && on ? 100 : 40), h, 2, PH_TX_BODY + 1, on ? 700 : 500, on ? PH_TXT : PH_TXT2);
      hit_act(X0 - 8, y, W + 16, h, ph_pick, j, 0);
      if (ordMode && on) { /* lifted: the arrows move it */
        gfx_rrect(X0 - 8, y, W + 16, h, 10, WHITE_A(30));
        icon_draw("k_up", X0 + W - 80, y + h / 2 - 12, 24, j > 0 ? SET_CURRENT : WHITE_A(70));
        icon_draw("k_down", X0 + W - 36, y + h / 2 - 12, 24, j < ordN - 1 ? SET_CURRENT : WHITE_A(70));
        hit_act(X0 + W - 92, y, 48, h, ord_arrow, -1, 0);
        hit_act(X0 + W - 48, y, 56, h, ord_arrow, 1, 0);
      } else if (on)
        icon_draw("check", X0 + W - 22, y + h / 2 - 11, 22, SET_CURRENT);
      y += h;
    }
  }
  gfx_clip_pop();
  scroller_limits(sc, 0, y + sc->off - top + 24 - (bottom - top));
  ph_head(lv == 0   ? T("Settings")
          : lv == 1 ? T(cats[S.cat].lb)
          : *tvList ? (tvPicker.raw ? tvPicker.lb : T(tvPicker.lb))
                    : o_lb(cats[S.cat].row[S.idx].o),
          lv > 0 || SCR == SCR_SET);
}
static void tick_phone(float dt) {
  for (int i = 0; i < 3; i++)
    scroller_tick(&phS[i], dt);
}
static void editor_button(int apply, int unused) {
  (void)unused;
  editor_close(apply);
}
static void editor_field(int a, int b) { /* the keyboard back, when the system put it away */
  (void)a;
  (void)b;
  osk_system_open(editor.draft, editor.field->kind);
}
static void draw_text_editor(void) {
  int phone = form_touch(), rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float width = phone ? SB_W - 32 : 880;
  float x = (SB_W - width) / 2;
  float y = phone ? phone_content_top() + 16 : (SB_H - osk_height() - 180) / 2;
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  line(T(editor.field->title), rtl ? x + width : x, y, 56, phone ? 22 : 38, 700, SET_CURRENT, 0, width, al);
  gfx_rrect(x, y + 62, width, 56, 12, WHITE_A(26));
  char dots[160];
  const char *shown = draft_shown();
  if (editor.field->kind == KB_SECRET && editor.draft[0]) { /* a password: a dot for each letter */
    size_t d = 0;
    for (const char *c = editor.draft; *c && d + 4 < sizeof dots; c++)
      if (((unsigned char)*c & 0xc0) != 0x80) {
        memcpy(dots + d, "\xe2\x80\xa2", 3);
        d += 3;
      }
    dots[d] = 0;
    shown = dots;
  }
  if (phone && shown[0]) { /* what is being typed stays in view: a long link shows its end */
    float tw = text_width(shown, 17, 500, 0), room = width - 34, off = tw > room ? tw - room : 0;
    gfx_clip_push(x + 14, y + 62, width - 28, 56);
    line(shown, x + 16 - off, y + 62, 56, 17, 500, SET_CURRENT, 0, 0, ALIGN_LEFT);
    if (SDL_IsTextInputActive() && fmod(app_now(), 1.0) < 0.6)
      gfx_rect(x + 16 - off + tw + 1, y + 62 + 16, 2, 24, ACC | 0xff000000u);
    gfx_clip_pop();
  } else
    line(shown[0] ? shown : T(editor.field->placeholder), rtl ? x + width - 16 : x + 16, y + 62, 56, phone ? 17 : 26,
         500, shown[0] ? SET_CURRENT : SET_VALUE, 0, width - 32, al);
  if (phone) {
    hit_act(x, y + 62, width, 56, editor_field, 0, 0);
    line(T("Cancel"), x, y + 130, 48, 17, 600, SET_CURRENT, 0, width / 2, ALIGN_LEFT);
    hit_act(x, y + 130, width / 2, 48, editor_button, 0, 0);
    line(T(editor.field->accept), x + width, y + 130, 48, 17, 600, SET_CURRENT, 0, width / 2, ALIGN_RIGHT);
    hit_act(x + width / 2, y + 130, width / 2, 48, editor_button, 1, 0);
  } else
    osk_draw(&editor.keyboard, (SB_W - 832) / 2, y + 142, 832);
}
static void draw(void) {
  if (form_touch()) {
    int m = ph_mirror_begin(); /* (Arabic: as the phone's other pages) */
    if (editor.field)
      draw_text_editor();
    else
      draw_phone();
    ph_mirror_end(m);
    return;
  }
  if (editor.field) {
    draw_text_editor();
    return;
  }
  /* the screen reader: the focused category, setting (with its value and what it does) or choice. Not while the top
     bar has the focus: it names its own, and two names in one frame would keep restarting the wait */
  if (!topNav.active && a11y_on()) {
    char a[600], vb[200];
    a[0] = 0;
    if (S.zone == 0 || S.zone == 3)
      snprintf(a, sizeof a, "%s", T(S.zone == 3 && S.tab < SEC_N ? SETMAP_SEC[S.tab] : cats[S.cat].lb));
    else if (S.zone == 1 && S.idx >= 0 && S.idx < cats[S.cat].n) {
      const Setting *o = cats[S.cat].row[S.idx].o;
      int val = !o->action && !o->info;
      const char *ds = o_ds(o);
      snprintf(a, sizeof a, "%s%s%s%s%s", o_lb(o), val ? ", " : "", val ? val_text(o, vb, sizeof vb) : "",
               *ds ? ". " : "", ds);
    } else if (S.zone == 2 && !ordMode) {
      const Setting *o = pick_setting();
      if (o && S.pick >= 0 && S.pick < o->nopts)
        snprintf(a, sizeof a, "%s", T(o->opts[S.pick].lb));
    }
    a11y_focus(a);
  }
#if SB_SCREEN_FIT
  if ((S.zone == 1 || S.zone == 2) && S.cat < ncat && S.idx < cats[S.cat].n &&
      !strcmp(cats[S.cat].row[S.idx].o->k, "screenFit")) {
    uint32_t c = WHITE_A(230);
    gfx_rect(0, 0, SB_W, 6, c);
    gfx_rect(0, SB_H - 6, SB_W, 6, c);
    gfx_rect(0, 6, 6, SB_H - 12, c);
    gfx_rect(SB_W - 6, 6, 6, SB_H - 12, c);
  } /* on Screen fit: the edges of the drawing, so each side shows whether the TV keeps it */
#endif
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  double now = app_now();
  /* the entrance: the pieces rise in once the screen is up (the panel itself stays) */
  float et = (float)(now - S.enterAt), fa = et < 0.42f ? ease_apply(EASE_CSS_EASE, et / 0.42f) : 1, fy = 22 * (1 - fa);
  /* ---- the sections ---- */
  gfx_opacity_push(fa);
  gfx_offset_push(0, fy);
  for (int t = 0; t <= SEC_N; t++) {
    float tw = S.tw[t], x = MX(WX + S.tx[t], tw), nx = S.zone == 3 && t == S.tab ? nudge_x(&S.nudge) : 0;
    int cur = t == S.tab, f = cur && S.zone == 3;
    if (cur) /* the pill glides from one to the next */
      gfx_rrect(MX(WX + S.tabX.v, S.tabW.v) + nx, TABY, S.tabW.v, TABH, TABH / 2, f ? SET_FOCUS : WHITE_A(46));
    uint32_t c = f ? SET_FOCUS_TEXT : cur ? SET_CURRENT : SET_CATEGORY;
    if (t == SEC_FIND)
      icon_draw("ph_search", (rtl ? x + tw - 28 - 28 : x + 28) + nx, TABY + TABH / 2 - 14, 28, c);
    line(T(t < SEC_N ? SETMAP_SEC[t] : "Find a setting"), (rtl ? x + 28 : x + tw - 28) + nx, TABY, TABH, 28, 600, c, 0,
         0, rtl ? ALIGN_LEFT : ALIGN_RIGHT);
    if (t == SEC_ACCOUNT && update_avail())
      gfx_circle((rtl ? x + 14 : x + tw - 14) + nx, TABY + 18, 5, f ? SET_FOCUS_TEXT : SET_CURRENT);
    if (S.zone != 2)
#if SB_PRECISE_POINTER_NAV
      hit_act(x, TABY, tw, TABH, tab_act, t, 0);
#else
      hit_add(x, TABY, tw, TABH, tab_focus, tab_act, t, 0);
#endif
  }
  gfx_offset_pop();
  gfx_opacity_pop();
  /* ---- the categories ---- */
  float cx = MX(WX, CATW);
  gfx_offset_push(0, fy);
  gfx_clip_push(cx, WY, CATW, COLH);
  gfx_opacity_push(fa);
  gfx_offset_push(0, WY + S.catsY.v);
  hl_draw(&S.hc, cx, CATW, 0);
  for (int i = 0, k = 2, lit = S.cat < ncat && S.tab < SEC_N ? cat_listed(S.cat) : -1; i < ncat; i++) {
    const Cat *c = &cats[i];
    if (S.tab == SEC_FIND || S.catY[i] < 0) /* (what is found may be on any page: no list beside it) */
      continue;
    float d = et - stag(k++), e = d < 0.3f ? ease_apply(EASE_SNAP, d / 0.3f) : 1;
    if (e <= 0.001f)
      continue;
    int f = S.zone == 0 && i == lit, cur = i == lit && !f;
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
    uint32_t tc = f ? SET_FOCUS_TEXT : cur ? SET_CURRENT : SET_CATEGORY;
    uint32_t ic = f ? SET_FOCUS_TEXT : cur ? SET_CURRENT : SET_ICON;
    gfx_opacity_push(e);
    icon_draw(c->ic, (rtl ? cx + CATW - 20 - 30 : cx + 20) + nx, y + 17 + ny, 30, ic);
    line(T(c->lb), (rtl ? cx + CATW - 70 : cx + 70) + nx, y + ny, 64, 30, 500, tc, -0.2f,
         CATW - 90 - (c->id == PG_ABOUT && update_avail() ? 30 : 0), al);
    if (c->id == PG_ABOUT && update_avail())
      gfx_circle((rtl ? cx + 22 + 5 : cx + CATW - 22 - 5) + nx, y + 32 + ny, 5,
                 f ? SET_FOCUS_TEXT : SET_CURRENT); /* an update is waiting */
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
  float oa = fa * (1 - S.pkA.v), ox = -56 * S.pkX.v * (rtl ? -1 : 1);
  if (oa > 0.001f) {
    const Cat *c = &cats[S.shown];
    int inZ = (S.zone == 1 || S.zone == 2) && S.cat == S.shown;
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
      else if (!strcmp(c->prev, "subs")) {
        text_zoom_hold(1); /* (as the player draws them) */
        preview_subs(clx, y, CLW, SUBS_H);
        text_zoom_hold(0);
      } else if (!strcmp(c->prev, "look"))
        preview_look(clx, y, CLW, cur_val(&lookS[0]));
      else
        preview_sync(clx, y, CLW);
    }
    float vis0 = -S.optsY.v - 120, vis1 = -S.optsY.v + CLH + 20;
    for (int i = 0; i < S.optN && i < c->n; i++) { /* (drawn for a card's glass before the new category is laid out) */
      if (S.optY[i] + S.optH[i] < vis0 || S.optY[i] > vis1)
        continue; /* only what can be seen */
      float ry = S.optY[i] + S.ra[i].dy.v;
      if (S.grpY[i] >= 0 && c->row[i].h && c->row[i].h[0])
        line(T(c->row[i].h), rtl ? clx + CLW - 24 : clx + 24, S.grpY[i] + S.ra[i].dy.v, 28, 22, 600, SET_GROUP, 0,
             CLW - 48, al);
      int f = inZ && i == S.idx && !wnBtn;
      if (S.zone != 2 && S.cat == S.shown)
#if SB_PRECISE_POINTER_NAV
        hit_act(clx, ry, CLW, S.optH[i], settings_click, i, SCROLL_OPTIONS);
#else
        hit_add(clx, ry, CLW, S.optH[i], opt_focus, NULL, i, 0);
#endif
      float nx = f && S.zone == 1 ? nudge_x(&S.nudge) : 0, ny = f && S.zone == 1 ? nudge_y(&S.nudge) : 0;
      draw_row(c->row[i].o, i, clx, ry, S.optH[i], f, nx, ny);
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
    float previewH = pick_top(o), listY = PKY + previewH, listH = PKH - previewH;
    float a = S.pkA.v, dx = 56 * (1 - S.pkX.v) * (rtl ? -1 : 1);
    if (S.zone == 2) {
      hit_act(0, 0, SB_W, SB_H, pick_outside, 0, 0);
      hit_shield(px, WY, PNW, COLH);
    }
    gfx_opacity_push(a * fa);
    gfx_offset_push(dx, 0);
    line(o_lb(o), rtl ? clx + CLW - 24 : clx + 24, CLY, HEADH, 40, 700, SET_CURRENT, -0.5f, CLW - 48, al);
    const char *cur = cur_val(o);
    if (o == &lookS[0])
      preview_look(clx, PKY, CLW, S.pick >= 0 ? o->opts[S.pick].v : cur);
    else if (is_sub_look(o)) {
      tryO = S.pick >= 0 && S.pick < o->nopts ? o : NULL;
      tryV = tryO ? o->opts[S.pick].v : NULL;
      text_zoom_hold(1);
      preview_subs(clx, PKY, CLW, SUBS_H);
      text_zoom_hold(0);
      tryO = NULL;
    } else if (ordMode)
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
      int f = j == S.pick, on = *tvList ? tvSource && tvSource == j : choice_selected(o, j, cur);
      float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0, ex = 18 * (1 - e) * (rtl ? -1 : 1);
      if (S.zone == 2)
#if SB_PRECISE_POINTER_NAV
        hit_act(clx, y, CLW, 68, settings_click, j, SCROLL_CHOICES);
#else
        hit_add(clx, y, CLW, 68, pick_focus, NULL, j, 0);
#endif
      gfx_opacity_push(e);
      char ob[160];
      const char *lb = *tvList ? tv_label(j, ob, sizeof ob)
                       : ordMode ? ord_label(j, ob, sizeof ob)
                       : !strcmp(o->k, "uiLang") ? o->opts[j].lb : T(o->opts[j].lb);
      line(lb, (rtl ? clx + CLW - 24 : clx + 24) + nx + ex, y + ny, 68, 30, on ? 600 : 500,
           f    ? col_alpha(SET_FOCUS_TEXT, 0.7f)
           : on ? SET_CURRENT
                : SET_VALUE,
           0, CLW - 48 - (ordMode && on ? 120 : 40), al);
      if (ordMode && on) { /* lifted: the arrows (a pointer taps them) show where it can go */
        uint32_t ac = f ? SET_FOCUS_TEXT : SET_CURRENT;
        float ax = rtl ? clx + 24 : clx + CLW - 24 - 84;
        icon_draw("k_up", ax + nx, y + 20 + ny, 28, j > 0 ? ac : col_alpha(ac, 0.3f));
        icon_draw("k_down", ax + 44 + nx, y + 20 + ny, 28, j < ordN - 1 ? ac : col_alpha(ac, 0.3f));
        hit_act(ax - 8, y, 52, 68, ord_arrow, -1, 0);
        hit_act(ax + 36, y, 52, 68, ord_arrow, 1, 0);
      } else if (on)
        icon_draw("check", (rtl ? clx + 24 + 2 : clx + CLW - 24 - 2 - 28) + nx + ex, y + 20 + ny, 28,
                  f ? SET_FOCUS_TEXT : SET_CURRENT);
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
  float x = MX(WX, width), y = TABY + 3;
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
    if (S.zone == 0 || S.zone == 3) {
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
      int h = S.keysHint;
      if (h != HINT_NONE) {
        ks[n].k = K_OK;
        ks[n].k2 = 0;
        ks[n++].l = T(h == HINT_DO ? "Select" : h == HINT_OPEN ? "Open" : h == HINT_SWITCH ? "Change" : "All choices");
      }
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T(cats[S.cat].up >= 0 || cats[S.cat].id == PG_FIND ? "Back" : "Go to the categories");
    } else if (ordMode) {
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = ordLift >= 0 ? T("Drop here") : T("Pick up");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = ordLift >= 0 ? T("Drop here") : T("Back");
    } else if (pick_setting() == &tickPicker || is_ticks(pick_setting()) || is_lang_filter(pick_setting())) {
      ks[n].k = K_OK;
      ks[n].k2 = 0;
      ks[n++].l = T("Change");
      ks[n].k = K_BACK;
      ks[n].k2 = 0;
      ks[n++].l = T("Back");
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
      if (ks[i].k2 &&
          rtl) { /* (a hint's key is left of its words there too: the pair together, not one on each side) */
        x -= key_hint(x, cy, ks[i].k2, ks[i].l, WHITE_A(220), 1) + 8;
        x -= key_hint(x, cy, ks[i].k, NULL, WHITE_A(220), 1) + 40;
        continue;
      }
      if (ks[i].k2)
        x += key_hint(x, cy, ks[i].k, NULL, WHITE_A(220), 0) + 8;
      x += (rtl ? -1 : 1) * (key_hint(x, cy, ks[i].k2 ? ks[i].k2 : ks[i].k, ks[i].l, WHITE_A(220), rtl) + 40);
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
#endif
}
Screen setScreen = { enter, leave, key, tick, draw, NULL, NULL, NULL };
