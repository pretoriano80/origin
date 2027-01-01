#include "screens/setmap.h"
#include <stddef.h>
#include <string.h>

const char *const SETMAP_SEC[SEC_N] = { "Watching", "Screens", "Sync", "Account and system" };

#define H(t) \
  { NULL, t, 0, 0 }
#define ADVANCED \
  { NULL, NULL, 0, 0 }
#define APOS "\xe2\x80\x99"

static const MapRow PLAY[] = {
  H("Player"),
  { "externalPlayer", NULL, 1, 0 },
  { "aspectMode", NULL, 1, 0 },
  { "seekStep", NULL, 1, 0 },
  { "instantSeek", NULL, 1, 0 },
  { "seekPreview", NULL, 1, 0 },
  { "holdToBoost", NULL, 1, 0 },
  { "sleepTimer", NULL, 1, 0 },
  { "matchFrameRate", NULL, 1, 0 },
  { "bgAudio", NULL, 1, 0 },
  { "pictureInPicture", NULL, 1, 0 },
  { "pipAuto", NULL, 1, 0 },
  { "bufferAhead", NULL, 1, 0 },
  { "discordStatus", NULL, 1, 0 },
  H("Episodes"),
  { "bingeWatch", NULL, 1, 0 },
  { "stillWatching", NULL, 1, 0 },
  { "autoSkipIntro", NULL, 1, 0 },
  ADVANCED,
  { "ownConnectionFirst", NULL, 1, 0 },
};
static const MapRow SOURCE[] = {
  H("Autoplay"),
  { "autoBest", NULL, 1, 0 },
  { "autoBestMode", NULL, 1, 0 },
  { "autoBestWait", NULL, 1, 0 },
  { "autoBestNoLang", NULL, 0, 0 },
  H("Quality"),
  { "prefRes", NULL, 1, 0 },
  { "prefQuality", NULL, 1, 0 },
  { "prefMaxGB", NULL, 1, 0 },
  { "__avoid", NULL, 1, 0 },
  { "prefStreamType", NULL, 1, 0 },
  { "streamOnly", NULL, 1, 0 },
  H("Addons"),
  { "autoAddonOrder", NULL, 1, -1 },
  { "preserveAddonOrder", NULL, 1, 0 },
  ADVANCED,
  { "autoBestOrder", NULL, 1, -1 },
};
static const MapRow AUDIO[] = {
  H("Language"),
  { "enableDefaultAudioTrack", "Pick the track by itself", 1, 0 },
  { "defaultAudioTrack", "Preferred language", 0, 0 },
  { "defaultAudioTrack2", "Second language", 1, 0 },
  { "__bestLang", NULL, 1, 0 },
  { "forceOrigAudio", "Original language first", 1, 0 },
  H("Sound formats"),
  { "dtsMode", NULL, 1, 0 },
  { "truehdMode", NULL, 1, 0 },
  { "audioStereo", NULL, 1, 0 },
  { "audioVoices", NULL, 1, 0 },
};
static const MapRow SUBS[] = {
  H("Language"),
  { "subsLang", "Preferred language", 1, 0 },
  { "subsLang2", "Second language", 0, 0 },
  { "subsNeeded", "Only if needed", 1, 0 },
  { "subsForced", NULL, 1, 0 },
  H("Where they come from"),
  { "subsFileFirst", NULL, 1, 0 },
  { "subsProvider", "Preferred addon", 1, 0 },
  { "subsOpenSubtitles", NULL, 1, 0 },
  { "subsShown", "Languages shown in the list", 1, 0 },
  H("Style"),
  { "subtitleSize", NULL, 0, 0 },
  { "subsFont", "Font", 0, 0 },
  { "subsColor", NULL, 0, 0 },
  { "subsEdge", NULL, 0, 0 },
  { "subsOutlineColor", NULL, 0, 0 },
  { "subsBgStyle", NULL, 0, 0 },
  { "subsPos", NULL, 0, 0 },
  { "subsOpacity", NULL, 0, 0 },
  { "subsHdrOpacity", "Opacity in HDR", 0, 0 },
  ADVANCED,
  { "subsAssStyle", NULL, 1, 0 },
  { "subsAutoSync", NULL, 1, 0 },
};
static const MapRow PICTURE[] = {
  H("Picture"),
  { "dvPrefer", NULL, 1, 0 },
  { "dv7Convert", NULL, 1, 1 },
  { "dv5Convert", NULL, 1, 1 },
  H("Trailers"),
  { "bgTrailer", NULL, 1, 0 },
  { "bgTrailerVol", NULL, 0, 0 },
  { "cardDelay", "Wait before it plays", 0, 1 },
  { "bgPreview", NULL, 1, 0 },
  { "trailerLang", NULL, 1, 0 },
  { "trailerQuality", NULL, 1, 0 },
};
static const MapRow DEBRID[] = {
  H("TorBox"),
  { "__torbox", "TorBox account", 1, 0 },
  { "torboxDelete", "Delete after watching", 1, 1 },
  { "__torboxAll", NULL, 0, 0 },
  { "__torboxOff", NULL, 0, 0 },
  H("Loading ahead"),
  { "debridAhead", NULL, 1, 0 },
  { "startBuffer", NULL, 1, 0 },
  H("Cache on the USB drive"),
  { "debridCache_*|__debridCacheNone", "Keep films on the drive", 1, 0 },
  { "debridCacheMax_*|__debridMaxNone", "Space for it", 0, 1 },
  { "debridCacheExpiry_*|__debridExpiryNone", "Delete after", 0, 1 },
  { "__debridClear_*|__debridClearNone", "Clear it now", 0, 1 },
  { "usbCache_*|__usbNone", NULL, 1, 0 },
  ADVANCED,
  { "ext4Drive", NULL, 1, 0 },
};
static const MapRow HOME[] = {
  H("Layout"),
  { "homeLayout", NULL, 1, 0 },
  { "heroSource", "Big picture at the top", 1, 0 },
  { "__pageHome", "Rows and their order", 1, 0 },
  { "homeMyList", NULL, 0, 0 },
  H("Continue Watching"),
  { "cwCards", "Cards", 0, 0 },
  { "cwNext", "Next episodes stay for", 1, 0 },
  { "homeNext", "Next episodes in a row of their own", 0, 0 },
  { "cwUpcoming", NULL, 1, 0 },
  { "iconTitle", NULL, 1, 0 },
  H("For You"),
  { "recsOn", NULL, 1, 0 },
  { "__tmdbKey", NULL, 1, 0 },
  { "recsRegion", NULL, 1, 0 },
  { "recsLang*", NULL, 0, 0 },
  { "svcTicks", NULL, 1, 0 },
  { "recsHideCinema", NULL, 0, 0 },
  { "recsPaused", NULL, 1, 0 },
  { "__recsNow", NULL, 0, 0 },
};
static const MapRow CARDS[] = {
  { "watchNextRow", NULL, 1, 0 },  { "watchNextOpen", NULL, 1, 1 }, H("What the cards show"),
  { "watchNextCw", NULL, 1, 0 },   { "watchNextEp", NULL, 1, 0 },   { "watchNextRecs", NULL, 1, 0 },
  { "watchNextList", NULL, 1, 0 }, { "watchNextCats", NULL, 1, 0 },
};
static const MapRow TABS[] = {
  H("Tabs"),
  { "showsTab", NULL, 0, 0 },
  { "moviesTab", NULL, 0, 0 },
  { "animeTab", NULL, 0, 0 },
  { "catalogueTab", NULL, 0, 0 },
  { "videosTab", NULL, 0, 0 },
  { "filesTab", NULL, 1, 0 },
  { "liveTab", NULL, 0, 0 },
  { "liveOpen", NULL, 1, 1 },
  { "liveAddon", NULL, 1, 1 },
  H("Browsing"),
  { "__pageCatalogue", "Catalogue rows", 1, 0 },
  { "browseFilters", NULL, 1, 0 },
  { "browseLayout", NULL, 1, 0 },
  { "libPick", NULL, 1, 0 },
  H("Search"),
  { "searchFrom", NULL, 1, 0 },
  { "sugLang", NULL, 1, 0 },
};
static const MapRow LOOK[] = {
  { "accent", NULL, 1, 0 },      { "uiScale", NULL, 0, 0 },
  { "posterCards", NULL, 0, 0 }, { "titleHide", NULL, 1, 0 },
  { "uiLang", NULL, 1, 0 },      { "__keys", NULL, 1, 0 },
  H("Movement and sound"),       { "cardGrow", NULL, 0, 0 },
  { "posterShine", NULL, 0, 0 }, { "reduceMotion", NULL, 1, 0 },
  { "uiSound", NULL, 0, 0 },     { "uiSoundVol", NULL, 0, 1 },
  { "ssDelay", NULL, 0, 0 },     ADVANCED,
  { "screenFit", NULL, 1, 0 },
};
static const MapRow WETRAKR[] = {
  { "__wetrakr", NULL, 1, 0 },
  { "__wetrakrSync", "Sync now", 1, 0 },
  H("My List"),
  { "wetrakrAutoImport", NULL, 1, 0 },
  { "__wetrakrImport", "Import now", 1, 0 },
  { "__wetrakrUnimport", NULL, 1, 0 },
  H("Account"),
  { "__wetrakrOff", NULL, 1, 0 },
};
static const MapRow HISTORY[] = { { "__historyTrakt|__historySimkl|__historyOff", NULL, 1, 0 } };
static const MapRow PROFILE[] = {
  { "__stagain", NULL, 1, 0 },
  H("Profiles"),
  { "__profiles", NULL, 1, 0 },
  { "askProfile", NULL, 1, 0 },
  { "__profrename", NULL, 0, 0 },
  { "__profcolor", NULL, 0, 0 },
  { "__profpin|__profpinoff", NULL, 1, 0 },
  { "__profadd", NULL, 1, 0 },
  { "__profrm*", NULL, 0, 0 },
  H("Kids mode"),
  { "__kids*", NULL, 1, 0 },
  { "kidsAgeSetup", NULL, 0, 0 },
  { "kidsLiveSetup", NULL, 0, 0 },
  H("Watch Together"),
  { "partyOn", NULL, 1, 0 },
  { "__party", NULL, 0, 0 },
  H("Account"),
  { "__acctinfo", NULL, 1, 0 },
  { "__acctswitch|__acctadd", NULL, 1, 0 },
  { "__logout", NULL, 0, 0 },
};
static const MapRow ADDONS[] = {
  { "__sync", NULL, 1, 0 },
  { "addonMeta", NULL, 1, 0 },
  H("Your addons"),
  { "adOn_*", NULL, 0, 0 },
};
static const MapRow KEYS[] = {
  H("Titles and ratings"),
  { "__tmdb|__tmdbOff|__tmdbNuvio", NULL, 1, 0 },
  { "__trakt|__traktOff", NULL, 1, 0 },
  H("Live TV and lists"),
  { "__iptvdel*|__tvUnlock*|__tvSort*", NULL, 1, 0 },
  { "__iptvAdd|__iptvPhone|__iptvXt|__iptvNow", NULL, 0, 0 },
  { "__coll", NULL, 1, 0 },
  H("Other sources"),
  { "__lanStream", NULL, 1, 0 },
  { "__usenet|__usenetOff", NULL, 1, 0 },
};
static const MapRow ABOUT[] = {
  { "__upd|__check|updAuto", NULL, 1, 0 },
  H("Storage"),
  { "persistentCache", NULL, 1, 0 },
  { "persistentCachePct", NULL, 1, 0 },
  H("Settings on a USB drive"),
  { "__setSave|__setLoad", NULL, 1, 0 },
  H("Help"),
  { "__logs", NULL, 1, 0 },
  { "debugLogs", NULL, 1, 0 },
  { "netLogs", NULL, 1, 0 },
  { "__guide", NULL, 1, 0 },
  { "__support", NULL, 1, 0 },
  ADVANCED,
  { "imgMemory", NULL, 1, 0 },
  { "imgDecode", NULL, 1, 0 },
  { "nerdStats", NULL, 1, 0 },
};
static const MapRow HOMEROWS[] = { { "homeFrom|homeCollections|homeAddon|homeOrder|homeOf_*", NULL, 1, 0 } };
static const MapRow CATROWS[] = { { "catalogueAddon|catalogueOrder|catalogueOf_*", NULL, 1, 0 } };
static const MapRow FIND[] = { { "__find|__go*", NULL, 1, 0 } };

#define ROWS(a) a, (int)(sizeof a / sizeof *a)
static const MapPage PAGES[PG_N] = {
  [PG_PLAY] = { SEC_WATCH, -1, "Playback", "set_play", "Seek step, next episode, picture size", NULL, ROWS(PLAY) },
  [PG_SOURCE] = { SEC_WATCH, -1, "Choosing a source", "g_bolt", "Autoplay, quality and the order of your addons", NULL,
                  ROWS(SOURCE) },
  [PG_AUDIO] = { SEC_WATCH, -1, "Audio", "set_aud", "Languages and sound formats", NULL, ROWS(AUDIO) },
  [PG_SUBS] = { SEC_WATCH, -1, "Subtitles", "set_subs", "Languages, where they come from, style", "subs", ROWS(SUBS) },
  [PG_PICTURE] = { SEC_WATCH, -1, "Picture and trailers", "p_asp", "Dolby Vision and background trailers", NULL,
                   ROWS(PICTURE) },
  [PG_DEBRID] = { SEC_WATCH, -1, "Debrid and buffering", "g_usb", "TorBox, loading ahead, the USB drive", NULL,
                  ROWS(DEBRID) },
  [PG_HOME] = { SEC_SCREENS, -1, "Home", "ph_home", "Layout, Continue Watching, For You", NULL, ROWS(HOME) },
  [PG_CARDS] = { SEC_SCREENS, -1, "TV's home screen", "ph_live", "Titles as cards on LG's Home or in a launcher", NULL,
                 ROWS(CARDS) },
  [PG_TABS] = { SEC_SCREENS, -1, "Tabs and search", "set_tabs", "The tabs shown, filters and search", NULL,
                ROWS(TABS) },
  [PG_LOOK] = { SEC_SCREENS, -1, "Appearance", "set_look", "Language, colours, movement and sound", "look",
                ROWS(LOOK) },
  [PG_WETRAKR] = { SEC_SYNC, -1, "WeTrakr", "g_sync", "Keeps your accounts in step", "sync", ROWS(WETRAKR) },
  [PG_HISTORY] = { SEC_SYNC, -1, "Trakt and Simkl", "similar", "Share what you finish there", NULL, ROWS(HISTORY) },
  [PG_PROFILE] = { SEC_ACCOUNT, -1, "Profile and account", "set_acct", "Stremio or Nuvio, and your profiles", NULL,
                   ROWS(PROFILE) },
  [PG_ADDONS] = { SEC_ACCOUNT, -1, "Addons", "set_addon", "", NULL, ROWS(ADDONS) },
  [PG_KEYS] = { SEC_ACCOUNT, -1, "Keys and services", "set_keys", "TMDB, ratings, playlists and other sources", NULL,
                ROWS(KEYS) },
  [PG_ABOUT] = { SEC_ACCOUNT, -1, "Storage and about", "info", "Version, updates, logs and support", "about",
                 ROWS(ABOUT) },
  [PG_HOMEROWS] = { SEC_SCREENS, PG_HOME, "Home rows", "ph_home", "", NULL, ROWS(HOMEROWS) },
  [PG_CATROWS] = { SEC_SCREENS, PG_TABS, "Catalogue rows", "g_stack", "", NULL, ROWS(CATROWS) },
  [PG_FIND] = { SEC_FIND, -1, "Find a setting", "ph_search", "By its name or by what it does", NULL, ROWS(FIND) },
};
const MapPage *setmap_page(int id) {
  return id >= 0 && id < PG_N ? &PAGES[id] : NULL;
}
int setmap_match(const char *pat, const char *key) {
  while (pat) {
    const char *end = strchr(pat, '|');
    size_t n = end ? (size_t)(end - pat) : strlen(pat);
    if (n && pat[n - 1] == '*' ? !strncmp(pat, key, n - 1) : n == strlen(key) && !strncmp(pat, key, n))
      return 1;
    pat = end ? end + 1 : NULL;
  }
  return 0;
}
