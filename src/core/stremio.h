/* Everything that talks to Stremio and the addons: the account (sign-in, user, addon list,
   library sync), catalogs and metadata (with disk caches), streams from the addons, subtitles.
   Results come back on the main thread through callbacks. */
#ifndef SB_STREMIO_H
#define SB_STREMIO_H
#include "cJSON.h"
#include "core/addons.h"
#include "core/hproxy.h"

#define CINEMETA "https://v3-cinemeta.strem.io"
#define STREMIO_API "https://api.strem.io"

/* a catalog entry / library card */
typedef struct {
  char id[64], type[16], name[256], poster[512], background[512], logo[512], description[1024], metaLine[96];
  char addonBaseUrl[512]; /* the addon whose catalogue it came from, without credentials; "" unknown */
  char videoId[80];
  float progress, left;
  int cw;
  int up, upSe, upEp; /* Continue Watching's "Up next": videoId is the episode after the finished one, numbered so */
  int airs, airsN; /* that episode is not out yet: when it airs (AIRS_* of core/upnext.h and its hours or days). It
                      cannot be played: videoId stays the finished episode's */
  int ep, anime;
  int video; /* a video site's (core/videos.h): VID_VIDEO or VID_CHANNEL; 0 anything else */
  int crop; /* its poster is a wide or a square picture: cut to an upright card, never squeezed into it */
  char epName[256]; /* an episode card on a title page: its menu offers the streams */
} Item;
typedef struct {
  Item *items;
  int n;
  int total; /* total: the metas in the answer (it may hold more than kept: total > n, also from the copy on disk); -1:
                the source did not answer */
} ItemList;

/* url: the first page as asked (also the cache's name); path: the address before the extra part, extra: what the
   first page is asked with (a required property's first option, or none), skip: the catalog takes "skip" (pages) */
typedef struct CatalogDef {
  char title[96], type[16], url[ADDON_URL_MAX + 256], key[48], path[ADDON_URL_MAX], extra[200];
  int skip, noAnime;
  int video; /* a catalogue of videos or their channels (core/videos.h) */
} CatalogDef;

int sb_init(void);
/* ---- account ---- */
int sb_session_lost(void); /* Stremio ended the session of the account in use: nothing syncs until sb_sign_in_again */
int acct_other_kept(void); /* the other service is signed in on this device too */
void acct_switch(void); /* over to the other service: the data swapped on this device, nothing downloaded first */
void acct_log(const char *what); /* the debug log: what happened, then which account and profile are in use */
void acct_begin_add(void); /* the account in use set aside, to sign in to the other service */
int acct_restore_kept(
    void); /* no account in use and one kept: back to it (1). Also at start: an add that was left half way */
void sb_account_moved(void); /* another account is in use: anything still out for the old one is dropped */
int acct_is_nuvio(void); /* the account in use is a Nuvio one (core/nuvio.c); otherwise everything below is Stremio's */
int sb_signed_in(void);
const char *sb_auth_key(void);
const char *sb_user_email(void);
const char *sb_user_id(void);
typedef void (*SbCb)(int ok, const char *err, void *ud);
void sb_login(const char *email, const char *password, SbCb cb, void *ud);
void sb_finish_login(const char *authKey, SbCb cb, void *ud); /* QR sign-in: fetches the user */
void sb_sign_in_again(const char *authKey, SbCb cb, void *ud); /* a new session for the same account, all of its data
                                                                  here kept; another account's is refused */
int sb_logout(void);
int sb_forget_local(void); /* this TV signs out (its kept account, addons, library), the session itself left alone */
/* changed: 1 the list is another one now, 0 it is as it was, -1 the account could not be asked */
void sb_sync_addons(void (*cb)(int changed, void *ud), void *ud);
void sb_pull_library(void (*cb)(int changed, void *ud), void *ud);
int sb_library_known(void); /* the account's own list was read here lately: a title missing from the library is missing
                               from the account too (always so where the account's copy is not written over) */
void sb_sync_soon(int force); /* pull if the last one was a while ago (core/sync.c: boards rebuild when it changed) */
unsigned sb_lib_sync_age(void); /* ms since the last library pull began (huge when none yet) */
cJSON *sb_addons(void); /* the installed addon list (array), including those off on this TV, and this device's own
                           (the Anime Kitsu addon while the Anime tab is on: core/anime_addon.c) */
cJSON *sb_addons_account(void); /* only the account's addons (what Settings lists and a sync compares) */
int sb_addon_on(const cJSON *addon); /* not switched off on this TV ("adOn_<key>") */
void sb_addon_key(const cJSON *addon, char *out, size_t cap); /* its manifest id, or its URL */
/* The same addon installed twice (one for films and one for anime, two debrid accounts) has one key, and two choices
   are needed. sb_addon_own_key: the key a choice for this installation is stored under, "<key>#<hash of its address>"
   when the account has the addon more than once, else the key. sb_addon_is: a stored key means this one; the plain key,
   from before there were two or from a version that knew no other, means every one of them. sb_addon_label: its name,
   "Name (2)" for the second of the same name */
void sb_addon_own_key(const cJSON *addon, char *out, size_t cap);
int sb_addon_is(const cJSON *addon, const char *key);
void sb_addon_label(const cJSON *addon, char *out, size_t cap);
void sb_addon_switch(const cJSON *addon, char *key, size_t cap); /* the setting that switches it: "adOn_..." */
unsigned long long sb_addon_instance_key(const cJSON *addon); /* this installation's (a hash of its URL); 0 when none */

/* ---- catalogs ---- */
/* a catalog callback may get list NULL: there was no memory to make the answer. The request is over all the same, so a
   caller counts it as an empty, failed answer (list->total -1) and stops waiting */
#define LIVE_ID_MAX 60 /* what an addon's key may be to stand as a setting's value (a longer one is hashed) */
/* Settings > Home rows: a catalogue Home can show. id: see core/homerows.h; addonId: sb_live_addon_id */
typedef struct {
  char title[96], addon[96], addonId[LIVE_ID_MAX], id[12];
  int hidden;
} HomeRow;
/* where Home's list comes from: a Nuvio account's Home settings, this profile's choices in place of them, or the
   choices because the account has no such settings */
enum { HOME_FROM_ACCOUNT, HOME_FROM_HERE, HOME_FROM_ONLY_HERE };
int sb_home_from(void);
void sb_home_from_set(int from); /* the first time, the choices start as what the account showed */
/* at: whose rows. The Catalogue tab is chosen in the same way as Home (Settings > Catalogue rows), apart from it */
enum { ROWS_HOME, ROWS_CATALOGUE };
int sb_home_rows(int at, HomeRow *out,
                 int max); /* every catalogue, hidden ones too, in addon order; 0 while the account rules */
void sb_home_hide(int at, const HomeRow *l, int n, int hide);
int sb_home_order(int at, HomeRow *out,
                  int max); /* the ones it shows, in its order (never What to watch next's: they head Home) */
void sb_home_order_set(int at, const HomeRow *l,
                       int n); /* n 0: the addons' order again. One it does not name goes last */
const char *sb_home_addon(int at); /* the one addon it takes its catalogues from, or "" for all */
int sb_home_addon_is(int at, const char *addonId); /* that one addon is addonId's, or one of its installations */
void sb_home_addon_set(int at, const char *addonId);
#define HOME_NO_ADDON "none" /* sb_home_addon: no catalogue at all, only the collections */
/* what the viewer chose for any row of that page by its id, a collection's (core/colrows.h) too: hidden, and its place
   in their order (-1: none). Nothing while the account rules */
int sb_home_row_hidden(int at, const char *id);
int sb_home_row_place(int at, const char *id);
int sb_pinned_defs(CatalogDef *out, int max); /* the catalogs that always head Home, when their addon is installed */
int sb_home_defs(CatalogDef *out, int max); /* the first 8: every row is asked at once */
int sb_home_defs_all(CatalogDef *out, int max); /* all of them, up to max: the rows are asked as the focus nears */
int sb_disc_defs(CatalogDef *out, int max, const char *type,
                 int own); /* type NULL, "series" or "movie"; own: Cinemeta's rows only (no installed addon's) */
int sb_live_defs(CatalogDef *out, int max);
#define LIVE_GENRES 60 /* the categories of one Live TV catalogue the tab shows */
/* the addons that are on and offer channels, in addon order (out may be NULL): how many, up to max kept. Settings'
   choice of the addon the Live TV tab shows ("liveAddon": sb_live_addon_id, or empty for every one) */
int sb_live_addons(const cJSON **out, int max);
void sb_live_addon_id(const cJSON *ad, char *out, size_t cap);
int sb_live_addon_is(const cJSON *ad, const char *id); /* as sb_addon_is, for such an id */
/* 0: the addons that are on have other things only (sports, channels), so there are no tabs of films and series.
   1 with no addons at all */
int sb_films_wanted(void);
int sb_live_available(void);
/* Videos: the catalogues of YouTube's channels and videos (vid_catalogue). While their tab is on (Settings > Tabs) Live
   TV leaves them out; switched off, those of the "channel" type are Live TV's again. src: the catalogue in its addon's
   manifest, for its options */
typedef struct {
  CatalogDef def;
  char name[96], addon[96];
  const cJSON *cat;
} VideoCat;
int sb_videos_tab(void); /* the switch ("videosTab", on unless switched off) */
int sb_videos_available(void); /* an addon offers one, be it only a search */
int sb_video_cats(VideoCat *out, int max); /* those that can be asked with nothing chosen, in addon order */
/* one of them with a category chosen (its "genre" option) in place of the first one; 0 when it cannot be asked so */
int sb_video_cat_with(const VideoCat *c, const char *genre, CatalogDef *out);
int sb_video_addons(void); /* how many addons offer one */
/* the browse filters: the catalogues of films and series (type NULL: both) the Catalogue tab shows, in its order; made
   with a genre by sb_video_cat_with */
int sb_browse_cats(VideoCat *out, int max, const char *type);
int sb_all_defs(CatalogDef *out,
                int max); /* the Catalogue tab: every installed catalogue it was not told to leave out */
/* a catalogue Settings offers as the source of Home's hero: its id (see sb_catalog_id), its name and its addon's */
typedef struct {
  char title[96], addon[96], id[16];
} CatPick;
#define SB_PICK_MAX 64
void sb_catalog_id(const CatalogDef *def, char *out, size_t cap); /* "c1a2b3c4d": a hash of where it is asked */
int sb_catalog_picks(CatPick *out, int max); /* every installed catalogue a board can ask, in addon order */
int sb_catalog_pick_def(const char *id, CatalogDef *def); /* 1 when that catalogue is still installed and on */
int sb_kind_defs(CatalogDef *out, int max, const char *type,
                 int lowMem); /* "series" or "movie": Cinemeta by genre, 36 rows (20 lowMem) */
/* cached copy first (cb with cached=1), then the fresh one if it differs; the list is malloc'd for the callback owner
 */
void sb_catalog(const CatalogDef *def, void (*cb)(ItemList *list, int cached, void *ud), void *ud);
void sb_catalog_url(const char *url, const char *type, int n, void (*cb)(ItemList *list, int cached, void *ud),
                    void *ud);
void sb_catalog_url_no_anime(const char *url, const char *type, int n, void (*cb)(ItemList *, int, void *), void *ud);
/* a card an addon sends in place of its titles (its source failing, a missing key). Its id says so, or, on an id that
   is no title's, its name, when it is all the addon answered (alone) */
int sb_item_notice(const Item *it, int alone);
/* a search's catalog: never cached on disk; bg: on the previews' lane; returns the request's id */
unsigned sb_search_catalog(const char *url, const char *type, int n, int bg,
                           void (*cb)(ItemList *list, int cached, void *ud), void *ud);
struct ColSource; /* core/collections.h (not included: its Collection is a name of the Mac's own headers too) */
/* a stremio:///discover link's catalogue, when it is one of an installed addon's: 1 with its first page's request, and
   as a source of a phone's list page (NULL: not wanted) */
int sb_link_catalogue(const char *url, CatalogDef *out, struct ColSource *src);
/* the next page of a catalog that pages: everything from item `skip` on (never cached). list NULL: the request failed
   (it can be asked again); list->n 0: the end. more: the answer's hasMore (1 / 0), -1 when it did not say */
void sb_catalog_page(const CatalogDef *def, int skip, void (*cb)(ItemList *list, int more, void *ud), void *ud);
/* a page an addon sends in one piece can hold thousands (a provider's live channels): SB_PAGE_ITEMS of it from its
   from-th on; list->total is how many the page has. A catalogue without "skip" is that one page (skip 0) */
#define SB_PAGE_ITEMS 1000
void sb_catalog_part(const CatalogDef *def, int skip, int from, void (*cb)(ItemList *list, int more, void *ud),
                     void *ud);
/* every installed catalog that searches (its other properties optional), asked for q; 0 when none (Cinemeta's then) */
int sb_source_def(const char *addonId, const char *base, const char *type, const char *catalog, const char *genre,
                  const char *title, CatalogDef *d);
int sb_name_defs(const char *title, CatalogDef *out, int max);
/* where a search looks: every catalogue, only Live TV's, only those of videos */
enum { SEARCH_ALL, SEARCH_LIVE, SEARCH_VIDEOS };
int sb_search_defs_type(const char *q, CatalogDef *out, int max, int live); /* live: one of these */
/* the same for the Search tab: only the addons ticked in Settings > Search */
int sb_search_defs_chosen(const char *q, CatalogDef *out, int max, int live);
typedef struct {
  char key[300], name[96];
  int on;
} SearchFrom;
int sb_search_from(SearchFrom *out, int max); /* IMDb, then every addon with a catalogue that takes a search */
/* row i of that list on or off; 0: it was the last one on, and stays */
int sb_search_from_set(const SearchFrom *list, int n, int i, int on);
int sb_search_imdb(void); /* IMDb's titles are among the results */
int sb_video_search_available(void); /* an installed video catalogue that takes a search */
int sb_live_search_available(void); /* an installed Live TV catalogue that takes a search */
void itemlist_free(ItemList *l); /* a malloc'd list (catalog answers) */
void itemlist_clear(ItemList *l); /* the items of a list kept elsewhere */

/* ---- metadata ---- */
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *meta, void *ud),
             void *ud); /* meta belongs to the cache (do not free) */
/* The tree belongs to the cache and is valid only until the next answer for a title is stored (the next net_pump):
   use it at once, on the main thread, or cJSON_Duplicate it. A kept pointer may only be compared (as detail.c's D.src
   is), never read. */
cJSON *sb_meta_cached(const char *type, const char *id);
/* the addons that give details, their order or "addonMeta" changed: what the old ones gave is dropped and asked again
 */
void sb_meta_addons_changed(void);
int sb_meta_choice(void); /* Cinemeta is among them and so is another: which goes first is worth asking */
int sb_video_special(const cJSON *video); /* an explicit season 0 (a missing season is NOT a special) */
int sb_video_unreleased(const cJSON *video); /* not aired yet by the title page's rules (a future date, or TBA) */
void sb_fill_item(Item *it, const cJSON *m, const char *type);
void sb_item_id(Item *it, const char *type,
                const char *id); /* its id alone (a channel's may be a stand-in: addons.h) */
int sb_img_hiq(void); /* the big picture sizes are asked for (a desktop, or a webOS TV with the memory for them) */
const char *sb_poster_of(const Item *it, char *buf, size_t cap);
/* Channels come in two types: Live TV's "tv", and Stremio's "channel", which is a live one too when its details list no
   videos (its own id is its stream, #486) but a YouTube-like channel when they do (each video plays and keeps its place
   as an episode does). A catalogue of either type is one of Live TV's and its cards are channels' tiles; what plays
   live (no progress kept, Channel + and -, sources to choose from) is a "tv" one, or a "channel" played as itself */
int sb_type_channel(const char *type);
int sb_live_play(const char *type, const char *id, const char *vid); /* vid: the video playing (empty: id itself) */
int sb_shape_crop(const Item *it, const char *shape); /* (Item.crop, from a posterShape) */
int sb_is_channel(const Item *it); /* a channel's card: sb_type_channel, or a video site's channel */
const char *sb_bg_small(const Item *it, char *buf, size_t cap);
const char *sb_bg_mid(const Item *it, char *buf, size_t cap);
const char *sb_bg_card(const Item *it, char *buf, size_t cap);
const char *sb_bg_large(const Item *it, char *buf,
                        size_t cap); /* the largest there is: for a picture drawn nearly full screen */
const char *sb_logo_of(const Item *it, char *buf, size_t cap);
int sb_is_imdb(const char *id);
void sb_meta_line(const cJSON *m, char *out, size_t cap);
int sb_runtime_min(const char *s);
void sb_fmt_runtime(int mn, char *out, size_t cap);
/* "2020-01-04..." as the viewer writes a date: "Jan 4, 2020", "4 ene 2020". "" when it is none */
void sb_fmt_date(const char *r, char *out, size_t cap);

/* ---- library / Continue Watching / watched ---- */
cJSON *lib_all(void); /* the whole library (an object keyed by id; belongs to the store) */
cJSON *lib_get(const char *id); /* the account's item or NULL (belongs to the store) */
int lib_has(const char *id); /* in the Library (not removed) */
/* Nuvio: when a change was made here, ms: always later than the last one and than nvLastSync */
double lib_change_ms(void);
/* and its notes on a title (nothing for a Stremio account), for a change not made by the functions below: its marks
   (key "S:E" or "film"), saved in or taken out of My List, anything at all */
void lib_note_mark(cJSON *state, const char *key, int on);
void lib_note_saved(cJSON *l, int saved);
void lib_note_change(cJSON *l);
int lib_toggle(const Item *it); /* 0: left as it was (the card of a channel whose id is no longer known: addons.h) */
int lib_add(const Item *it); /* saved, as lib_toggle does; 0 when it already is. Not told to LibHooks */
/* What another watched-history service wants to know of (core/wetrakr_lib.c; NULL without one). Each change is told
   before the item is saved, so the service can keep a note on it */
typedef struct {
  void (*added)(const Item *it, cJSON *l); /* the viewer saved it, or took it out of the library */
  void (*removed)(const Item *it, cJSON *l);
  void (*movie)(cJSON *l, int on, int plays, int flagged); /* marked watched / not; what it had before */
  void (*episodes)(cJSON *l, const cJSON *videos, const int *before, const int *after, int on);
  void (*progress)(void); /* the place in a title was saved for good (a pause, the close, the end) */
  void (*sending)(cJSON *copy); /* the copy that goes to the account */
  void (*pulled)(const cJSON *was, cJSON *now); /* the account's newer copy takes the place of this one; was NULL: it
                                                   was not here */
  void (*moved)(void); /* another account or profile is in use */
  /* watched marks that come from a Nuvio account are to be noted on their titles (core/nuvio_merge.c), and: some were
   */
  int (*arriving)(void);
  void (*arrived)(void);
} LibHooks;
extern const LibHooks *libHooks;
/* a film (videos NULL) or these episodes were marked watched here, or not: never told by a sync. flags: each video's
   mark now (core/torbox.c; NULL without it) */
extern void (*lib_marked)(const cJSON *lit, const cJSON *videos, const int *flags, const char *const *ids, int n,
                          int on);
void lib_push(const cJSON *items); /* changed items (an array) to the account */
void lib_state_changed(void); /* marks or places changed in place: the lists are made again; no title came or went */
unsigned lib_identity_version(void); /* moves when a title comes, goes, or is found to be another's twin */
unsigned sb_account_generation(void); /* moves when another account or profile is in use */
/* Continue Watching kinds; LIB_CW_NO_ANIME (or-ed with SERIES, MOVIES or ALL) leaves anime out. LIB_CW_UPCOMING adds,
   after everything that can be played, the series whose next episode airs within two weeks (Settings > Appearance >
   Upcoming episodes): for a list drawn with card_ep_tag only */
enum {
  LIB_CW_ALL = 0,
  LIB_CW_SERIES = 1,
  LIB_CW_MOVIES = 2,
  LIB_CW_ANIME = 3,
  LIB_CW_NO_ANIME = 8,
  LIB_CW_UPCOMING = 16,
  /* Home's Next episodes row (Settings > Appearance): only the next episodes that are out, and all but those */
  LIB_CW_NEXT_ONLY = 32,
  LIB_CW_NO_NEXT = 64
};
int lib_id_is_anime(const char *type,
                    const char *id); /* type "anime", or an anime id (kitsu:, anilist:, mal:, anidb:) */
int lib_cw_items_k(ItemList *out, int kind); /* Continue Watching of one kind, newest first: every one there is */
int lib_watch_again_items(ItemList *out, int noAnime, int max);
int lib_cw_items(ItemList *out); /* Continue Watching, newest first (all kinds): what can be played now */
void lib_cw_tick(void); /* a countdown changed, or its episode aired: the rows are built again */
int lib_cw_remove(const char *id); /* off the row, here and in the account: its place there goes */
void lib_cw_settle(void); /* after a sync: places the account still has of titles that are off the row */
int lib_cw_dismissed(const cJSON *lit); /* dismissed from Continue Watching, and nothing of it played since */
double lib_cw_dismissed_at(const cJSON *lit); /* when it was (ms); 0: it is not */
int lib_cw_put_back(const char *id,
                    int only_ask); /* takes that back; 0: it was not dismissed (or is again to be seen) */
typedef struct {
  char vid[80];
  float pct, leftMin;
} CwInfo;
int lib_cw_info(const Item *it, CwInfo *out);
int lib_item_watched(const Item *it); /* the badge: a film seen, a series seen to the end of one that has ended */
int lib_item_caught_up(const Item *it); /* a series still going (or not known to have ended), every aired episode seen */
/* the same for a title whose library entry is at hand (l: lib_get(it->id)), not looked up again */
int lib_cw_info_node(const cJSON *l, const Item *it, CwInfo *out);
/* seen: a film watched (lib_movie_watched, as its badge), a series begun (an episode watched or part of one played).
   Saved to My List alone is not seen. For You and Similar leave these titles out */
int lib_seen(const cJSON *lit);
void sb_meta_renew(const char *type, const char *id); /* the same from its addon, whatever is in memory */
/* a series' own answer: 2 sure, 1 the one from before its marks changed, 0 none yet (its episode list has to be read:
   lib_answers_tick does, and lib_answer_coming says whether that can be waited for). begun: an episode of it is watched
   or part played */
int lib_series_answer(const cJSON *l, int *on, int *caught, int *begun);
int lib_answer_coming(const char *id);
int lib_answers_busy(void); /* it still has titles to ask about */
unsigned lib_answers_version(void); /* moves when an answer, or which titles are one, changed */
void lib_answers_tick(float idle, int playing); /* each frame; idle: seconds since the last key */
void lib_answers_save(void); /* the app is closing */
const char *lib_id_alias(const char *type, const char *id); /* the tt id a title of another catalogue is, or NULL */
int lib_series_fresh(const char *id); /* its watched answer is kept and recent: its episode list need not be read */
void lib_forget_kept(void); /* signing out: those answers and the ids known to be one title */
/* one title saved from two catalogues (tmdb:123 and the tt id it stands for): a number for each different title, the
   same one for both; -1 when it can't be said (no memory), which stands for a title of its own */
typedef struct LibGroups LibGroups;
LibGroups *lib_groups_new(int titles); /* NULL: no memory (lib_group then says -1) */
int lib_group(LibGroups *g, const char *type, const char *id);
void lib_groups_free(LibGroups *g);
void sb_meta_warm(const char *type, const char *id); /* the title's metadata into memory, nothing called back */
unsigned sb_meta_version(void); /* bumps when a title's metadata comes into (or leaves) memory */
int sb_series_ended(const cJSON *meta); /* 1 ended, 0 still going, -1 can't tell */
void lib_set_series_aired(cJSON *lit, const cJSON *videos, int on); /* every aired episode watched / not */
int lib_is_marked_watched(const Item *it);
void lib_toggle_watched(const Item *it, const cJSON *videos);
int lib_movie_watched(const cJSON *lit);
int lib_item_is_anime(const cJSON *lit);
void lib_anime_tick(void); /* classify older IMDb Continue Watching entries when the Anime tab is enabled */
unsigned lib_anime_version(void);
void lib_anime_changed(void); /* library titles may have changed kind (the anime map came in) */
int lib_series_watched(const cJSON *lit, const cJSON *videos); /* every aired episode, the specials aside */
void lib_set_eps_watched(cJSON *lit, const cJSON *videos, const char **epIds, int n, int on);
/* one episode watched, when the show's list of episodes is not in hand (a download played without a network) */
void lib_set_ep_watched(cJSON *lit, const char *vid, int season, int episode);
double lib_watched_at(const cJSON *lit); /* when something of it was last watched: ms since 1970, 0 never */
void lib_set_movie_watched(cJSON *lit, int on);
void lib_ep_watched_map(const cJSON *lit, const cJSON *videos, int *outFlags); /* flags[i] per videos[i] */
cJSON *lib_new_item(const Item *it); /* kept for its history, not in My List (removed + temp). NULL: a channel whose id
                                        is no longer known (addons.h) */
const char *lib_vid(const cJSON *l); /* the video last played of a library entry; "": none, or a channel itself */
void lib_save(cJSON *lit); /* mtime, store, push */
/* force = push to the account now (pause, close, end); otherwise at most once a minute */
void lib_set_progress(const char *id, const Item *it, const char *vid, double timeOffsetMs, double durationMs,
                      int force);
void lib_invalidate(void);
void lib_commit(void); /* many items changed in place: one version bump, one save */
void lib_commit_lazy(void); /* the same, on the disk within a minute: for many changes in a row */
unsigned lib_version(void); /* bumps on every change: boards rebuild when it moves */

/* ---- streams ---- */
#define STREAMS_MAX_KEPT 960 /* total stream copies kept by a title's streams sheet */
/* url: what plays ("p2p://<infoHash>/<fileIdx>?tr=..." for P2P streams, "ytid:<id>" for YouTube, "nzb:<address>" for
   Usenet); ext: an externalUrl (opened on another device, never played); hdrs / rhdrs: proxyHeaders' request and
   response headers ("Name: value" lines) sent with every request for it; binge: behaviorHints.bingeGroup; size / hash:
   videoSize / videoHash */
#define SB_URL_MAX 4096 /* some addons' debrid links run past 2 KB (their whole setup sealed in the address) */
typedef enum { STREAM_CACHE_UNKNOWN, STREAM_CACHE_READY, STREAM_CACHE_PENDING } StreamCache;
typedef struct {
  char addon[96], name[256], title[512], url[SB_URL_MAX], filename[256];
  int p2p;
  char ext[512], hdrs[SB_HDRS_MAX], rhdrs[256], binge[96], hash[24];
  double size;
  int notWeb, nsubs;
  unsigned long long addonKey;
  StreamCache cache;
  int debridVerified; /* the addon said so itself (behaviorHints.cached), not a label's guess */
  double savedAt; /* a remembered stream: when its link came from the addon, in ms (1: not known); else 0 */
  int picked; /* the viewer chose it from a list of sources; an app's own choice never sets it */
  char usenet[512]; /* an NZB source ("nzb:<address>"): the addon's servers and file rule (core/usenet.h) */
} Stream;
typedef struct {
  char name[96];
  unsigned long long key;
} StreamAddon;
typedef struct {
  char name[96];
  Stream *items;
  int n;
} StreamGroup;
typedef void (*StreamPartCb)(StreamGroup *g, int groupIdx, void *ud);
typedef void (*StreamDoneCb)(int total, void *ud);
unsigned sb_streams(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud);
/* a preview's lookup: on the previews' own network lane, 5 s per addon, addons that keep failing left out for a while,
   and cancellable (the card left: what is still out stops) */
int sb_stream_is_limit(const Stream *s); /* the entry is an addon saying its rate limit is reached */
unsigned sb_streams_bg(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud);
void sb_streams_cancel(unsigned tok);
/* the same, also told after each answer how many addons are still out of how many (the "waiting for N addons" line)
   and which one answered: idx, its place among the addons serving the video (the groupIdx of its part, which only
   comes when it had streams) */
typedef void (*StreamAnsCb)(int pending, int count, int idx, void *ud);
unsigned sb_streams_ex(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, StreamAnsCb ans,
                       void *ud);
/* the addons that serve streams for this video, in the user's order; then one of them alone, by that
 * place */
int sb_stream_addons(const char *type, const char *vid, StreamAddon *out, int max); /* out NULL: count only */
/* Settings > Autoplay > Addon priority: the viewer's order of the stream addons that are on here, first to last. An
   addon the order does not name follows in the account's order; two installations of one addon are two entries,
   together until the viewer moves one */
int sb_addon_prio(StreamAddon *out, int max); /* the entries (key: a hash of sb_addon_own_key): their count */
void sb_addon_prio_set(const StreamAddon *l, int n); /* n 0: the account's order again */
int sb_addon_prio_keys(unsigned long long *keys, int max); /* every installation's sb_addon_instance_key, in that order */
unsigned sb_streams_one(const char *type, const char *vid, int which, StreamPartCb part, StreamDoneCb done, void *ud);
void sb_stream_info(const Stream *s, char *out, size_t cap);
/* the last played stream of a title/episode */
unsigned sb_resume_version(void); /* bumps when a fresh addon answer updated a remembered stream */
int sb_resume_stream(const char *id, const char *vid, Stream *out);
void sb_remember_stream(const char *id, const char *vid, const Stream *s);
void sb_forget_stream(const char *id, const char *vid); /* (the stream remembered for it is not offered again) */

/* ---- subtitles ---- */
/* from: where it came from (the stream itself, a subtitles addon, the OpenSubtitles fallback); addon: that source's
   name; label: the addon's own label for it ("" when none); order: the addon's place in the list;
   preferred: the track's rank in the preferred provider's language results (0 when absent) */
enum { SUB_STREAM = 0, SUB_ADDON = 1, SUB_FALLBACK = 2 };
typedef struct {
  char lang[24], name[64], url[SB_URL_MAX];
  int n;
  char addon[64], label[96];
  int from, order, preferred;
  char rel[96];
  int hm;
  double fps;
} SubEntry; /* rel: the file's own name when told; hm: found by the video's hash; fps: the frame rate it was timed for
               (0 unknown) */
/* the subtitles a stream object carried (stream.subtitles), kept from its addon's answer; *out malloc'd (NULL when
 * none) */
int sb_stream_subs(const Stream *s, SubEntry **out);

/* ---- search ---- */
const char *sb_suggest_headers(char *buf, size_t cap); /* the request headers that ask for the language chosen */
unsigned sb_suggest(const char *q, void (*cb)(ItemList *list, char names[6][128], int nnames, void *ud), void *ud);
#endif
