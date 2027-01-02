#include <ctype.h>
#include <limits.h>
#include "core/anime_map.h"
#include "core/stremio.h"
#include "core/collections.h"
#include "core/debuglog.h"
#include "core/streamid.h"
#include "core/utf8fit.h"
#include "core/bgtrailer.h"
#include "core/audiolang.h"
#include "core/app.h"
#include "core/cwother.h"
#include "platform/plat.h"
#include <strings.h>
#include "core/net.h"
#include "core/store.h"
#include "core/isodate.h"
#include "core/json.h"
#include "core/i18n.h"
#include "core/addons.h"
#include "core/anime_addon.h"
#include "core/nuvio.h"
#include "core/stprof.h"
#include "core/kidslock.h"
#include "core/services.h"
#include "core/nuvio_home.h"
#include "core/homerows.h"
#include "core/best.h"
#include "core/reltime.h"
#include "core/videos.h"
#include "core/applink.h"
#include "core/upnext.h"
#include "core/usenet.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "screens/player.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <SDL2/SDL.h>

static unsigned libVer = 1;
static unsigned libWho; /* with libIxGen: which titles the library has, and which are one another's twins */
static Uint32 libSyncT;
static Uint32 libPulledT; /* when the account's whole list was last read, for the account of libPulledGen */
static int libPulledGen = -1;
static int libSyncing;

/* ---- small helpers ------------------------------------------------------------------------ */
static int urlenc(const char *s, char *out, size_t cap) { /* 1: all of s fitted; 0: cut short */
  size_t o = 0;
  static const char *hex = "0123456789ABCDEF";
  for (; *s && o + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '~')
      out[o++] = (char)c;
    else {
      out[o++] = '%';
      out[o++] = hex[c >> 4];
      out[o++] = hex[c & 15];
    }
  }
  out[o] = 0;
  return !*s;
}
static void iso_at(char *out, size_t cap, time_t t) {
  struct tm tm;
  out[0] = 0;
  if (gmtime_r(&t, &tm))
    strftime(out, cap, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
}
static void now_iso(char *out, size_t cap) {
  iso_at(out, cap, time(NULL));
}
static double tms(const cJSON *v) { /* _mtime as epoch ms or ISO text */
  return sb_iso_ms(v);
}
int sb_is_imdb(const char *id) {
  return id && id[0] == 't' && id[1] == 't';
}
/* a file size an addon (or a kept pick) names: none for what no file has (negative, NaN, infinite, 100 TB and up) */
static double sane_size(double d) {
  return d > 0 && d < 1e14 ? d : 0;
}
static void copy_str(char *dst, size_t cap, const char *s) {
  utf8_fit(dst, cap, s);
}
/* picture addresses are rewritten for every card in every frame: a plain search (the library's strstr prepares each
   needle first, and printf copies), both measured on the TV's drawing thread */
static char *find_in(const char *h, const char *n) {
  size_t k = strlen(n);
  for (const char *p = strchr(h, n[0]); p; p = strchr(p + 1, n[0]))
    if (!strncmp(p, n, k))
      return (char *)p;
  return NULL;
}
static void replace_in(char *s, size_t cap, const char *from, const char *to) {
  char *p = find_in(s, from);
  if (!p)
    return;
  size_t fl = strlen(from), tl = strlen(to), rest = strlen(p + fl);
  if ((size_t)(p - s) + tl + rest + 1 > cap)
    return;
  memmove(p + tl, p + fl, rest + 1);
  memcpy(p, to, tl);
}

/* ---- account ------------------------------------------------------------------------------ */
int sb_init(void) {
  return 1;
}
const char *sb_auth_key(void) {
  return store_get("authKey", NULL);
}
static int acctGen;
int acct_is_nuvio(void) {
  return !strcmp(store_get("acctKind", ""), "nuvio");
}
int sb_signed_in(void) {
  if (acct_is_nuvio())
    return nv_signed_in() && nv_profile_current() > 0;
  return sb_auth_key() != NULL;
}
const char *sb_user_email(void) {
  if (acct_is_nuvio())
    return nv_email();
  return js_str(store_node("user"), "email", "");
}
const char *sb_user_id(void) {
  if (acct_is_nuvio())
    return nv_user_key();
  return js_str(store_node("user"), "_id", "");
}
typedef struct {
  SbCb cb;
  void *ud;
  int gen;
} CbBox;
/* Stremio answers HTTP 200 for what it refuses, with the reason in the body: said in the log. 1: it was refused */
static int api_refused(const char *what, int st, const cJSON *j) {
  const cJSON *e = js_obj(j, "error");
  if (st == 200 && !e)
    return 0;
  if (e)
    fprintf(stderr, "[stremio] %s refused: %.120s (code %d)\n", what, js_str(e, "message", "no reason"),
            (int)js_num(e, "code", 0));
  else
    fprintf(stderr, "[stremio] %s: HTTP %d\n", what, st);
  return 1;
}
/* The account's session ended at Stremio (a password change, a sign-out of every device): the key it was for. What is
   here stays, and the changes made meanwhile are newer than the account's: they go up once it is signed in again */
static char lostKey[256];
int sb_session_lost(void) {
  const char *ak = sb_auth_key();
  return lostKey[0] && !acct_is_nuvio() && ak && !strcmp(ak, lostKey);
}
static void session_check(const cJSON *j) { /* (for an answer of the account in use) */
  const cJSON *e = js_obj(j, "error");
  if (!e || (int)js_num(e, "code", 0) != 1 || sb_session_lost() || !sb_auth_key())
    return;
  snprintf(lostKey, sizeof lostKey, "%s", sb_auth_key());
  fprintf(stderr, "[account] Stremio ended this session: nothing syncs with it until it is signed in again\n");
}
static const char *const OTHER_ACCOUNT = "This is another Stremio account. Log out first to use it";
/* a new session is for the account whose data is here: another's would mix the two libraries */
static int other_account(const cJSON *user) {
  const char *was = js_str(store_node("user"), "_id", ""), *now = js_str(user, "_id", "");
  return sb_auth_key() && *was && strcmp(was, now);
}
static void session_new(const char *ak, const cJSON *user) {
  if (sb_auth_key()) {
    fprintf(stderr, "[account] signed in to Stremio again: its library here is kept\n");
    sb_account_moved(); /* (answers to the old session still on their way are dropped) */
  }
  store_set("authKey", ak);
  if (user)
    store_set_node("user", cJSON_Duplicate(user, 1));
  store_flush();
}
static cJSON *lotSent; /* {id: _mtime} of the lots this session sent: what still counts as newer is not sent again */
static int sendMore; /* the last lot was taken, and there is another */
static int sendLeft; /* titles newer here that wait for the next lot (on_pull_meta) */
/* library changes sent to the account: nothing waits for the answer, but a refusal must not go unseen */
static void on_lib_sent(int st, const unsigned char *b, size_t n, void *ud) {
  cJSON *j = st == 200 ? net_json(b) : NULL;
  if (!api_refused("library changes", st, j))
    SB_DEBUG_LOG("[stremio] library changes taken: %d title(s)\n", (int)(intptr_t)ud);
  net_json_free(j);
}
static void send_more(void) { /* (the sync that sent the last lot may still be reading) */
  if (!sendMore || libSyncing)
    return;
  sendMore = 0;
  sb_pull_library(NULL, NULL);
}
/* the same for a sync's own lot of 100: the next one follows, as long as they get fewer */
static void on_lot_sent(int st, const unsigned char *b, size_t n, void *ud) {
  cJSON *j = st == 200 ? net_json(b) : NULL;
  int taken = js_obj(j, "result") || (j && !js_obj(j, "error"));
  net_json_free(j);
  on_lib_sent(st, b, n, ud);
  if (!taken) {
    cJSON_Delete(lotSent);
    lotSent = NULL;
  }
  sendMore = taken && sendLeft > 0;
  send_more();
}
static void on_login(int st, const unsigned char *b, size_t n, void *ud) {
  CbBox *x = ud;
  if (x->gen != acctGen) { /* (the viewer went back to the other account before this answer) */
    x->cb(0, "Sign-in failed", x->ud);
    free(x);
    return;
  }
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *r = js_obj(j, "result");
  const char *ak = js_str(r, "authKey", NULL);
  if (ak && other_account(js_obj(r, "user")))
    x->cb(0, T(OTHER_ACCOUNT), x->ud);
  else if (ak) {
    session_new(ak, js_obj(r, "user"));
    SB_DEBUG_LOG("[account] signed in to Stremio with the address\n");
    x->cb(1, NULL, x->ud);
  } else {
    const cJSON *e = js_obj(j, "error");
    /* 2: no such user, 3: another password (the server's own words are always English) */
    int code = (int)js_num(e, "code", 0);
    const char *why = js_str(e, "message", st ? "Sign-in failed" : "No connection");
    x->cb(0, code == 2 || code == 3 ? "Wrong email or password" : why, x->ud);
  }
  net_json_free(j);
  free(x);
}
void sb_login(const char *email, const char *password, SbCb cb, void *ud) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "email", email);
  cJSON_AddStringToObject(o, "password", password);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  CbBox *x = malloc(sizeof *x);
  if (x) {
    x->cb = cb;
    x->ud = ud;
    x->gen = acctGen;
  }
  /* no request could be made, not even from the reserve (0): the caller is told here, on its own (the UI's) thread */
  if (!x || !body || !net_post_json(STREMIO_API "/api/login", body, on_login, x)) {
    free(x);
    cb(0, "No connection", ud);
  }
  free(body);
}
static int userOut = -1; /* the account's details are being asked for (the acctGen it was asked in) */
static void on_user(int st, const unsigned char *b, size_t n, void *ud) {
  CbBox *x = ud;
  cJSON *j = st == 200 && x->gen == acctGen ? net_json(b) : NULL; /* (not once another account is in) */
  const cJSON *r = js_obj(j, "result");
  cJSON *u = r ? cJSON_Duplicate(r, 1) : NULL;
  if (u) {
    sp_keep_scope(u);
    store_set_node("user", u);
  } else if (!r && x->gen == acctGen)
    api_refused("the account's details", st, j);
  store_flush();
  net_json_free(j);
  if (x->gen == userOut)
    userOut = -1;
  if (x->cb)
    x->cb(1, NULL, x->ud);
  free(x);
}
/* whose account it is: the name, the address and the id its data is kept under */
static void ask_user(const char *ak, SbCb cb, void *ud) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", ak);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  CbBox *x = malloc(sizeof *x);
  if (x) {
    x->cb = cb;
    x->ud = ud;
    x->gen = acctGen;
  }
  userOut = acctGen;
  if (!x || !body || !net_post_json(STREMIO_API "/api/getUser", body, on_user, x)) { /* (as in sb_login) */
    userOut = -1;
    free(x);
    if (cb)
      cb(1, NULL, ud); /* (the key is stored; the user's details are asked for again: user_again) */
  }
  free(body);
}
static void on_again(int st, const unsigned char *b, size_t n, void *ud) {
  void **box = ud; /* the callback's CbBox, then the new key */
  CbBox *x = box[0];
  char *ak = box[1];
  cJSON *j = st == 200 && x->gen == acctGen ? net_json(b) : NULL;
  const cJSON *user = js_obj(j, "result");
  if (!user) {
    if (x->gen == acctGen)
      api_refused("signing in again", st, j);
    x->cb(0, T(st ? "Sign-in failed" : "No connection"), x->ud);
  } else if (other_account(user))
    x->cb(0, T(OTHER_ACCOUNT), x->ud);
  else {
    session_new(ak, user);
    x->cb(1, NULL, x->ud);
  }
  net_json_free(j);
  free(ak);
  free(x);
  free(box);
}
void sb_sign_in_again(const char *ak, SbCb cb, void *ud) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", ak);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  CbBox *x = malloc(sizeof *x);
  void **box = malloc(2 * sizeof *box);
  char *key = strdup(ak);
  if (x)
    *x = (CbBox){ cb, ud, acctGen };
  if (box) {
    box[0] = x;
    box[1] = key;
  }
  if (!x || !box || !key || !body || !net_post_json(STREMIO_API "/api/getUser", body, on_again, box)) {
    free(x);
    free(box);
    free(key);
    cb(0, T("No connection"), ud);
  }
  free(body);
}
void sb_finish_login(const char *ak, SbCb cb, void *ud) {
  store_set("authKey", ak);
  ask_user(ak, cb, ud);
}
/* whose account this is never came (the app was closed during the sign-in, or that one request failed): no name, and
   no downloads, which are kept by it. Asked for again; no answer, or a refusal, changes nothing */
static void user_again(void) {
  const char *ak = sb_auth_key();
  if (ak && !acct_is_nuvio() && !*sb_user_id() && userOut != acctGen)
    ask_user(ak, NULL, NULL);
}
int sb_logout(void) {
  if (device_kids_active())
    return 0;
  if (acct_is_nuvio()) {
    return nv_logout();
  }
  const char *ak = sb_auth_key();
  if (ak) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "authKey", ak);
    char *body = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    net_post_json(STREMIO_API "/api/logout", body, NULL, NULL);
    free(body);
  }
  return sb_forget_local();
}
int sb_forget_local(void) {
  if (device_kids_active())
    return 0;
  sb_account_moved(); /* (a library or addon list still on its way must not land in the next account) */
  store_scope_forget("stremio.");
  store_remove("watchHistoryGrant");
  store_remove(HOMEROWS_KEY);
  store_remove(CATROWS_KEY);
  store_remove("authKey");
  store_remove("user");
  store_remove("addons");
  store_remove("lib");
  store_remove("cwDismissed");
  lib_forget_kept();
  store_remove("recsDismissed"); /* (the account's "Not interested", as the Nuvio sign-out and the swap treat it) */
  store_remove("recsDismissedTT");
  store_remove("streams");
  store_remove("recentSearches");
  store_remove("trackMem"); /* (the audio and subtitles it remembered per series) */
  sp_forget(); /* (the profiles made here, and what each of them kept) */
  int saved = store_sign_out();
  lib_invalidate();
  SB_DEBUG_LOG("[account] signed out of Stremio: its data here is gone%s\n", saved ? "" : " (not saved yet)");
  return saved;
}
/* addons */
cJSON *sb_addons_account(void) {
  cJSON *a = store_node("addons");
  return cJSON_IsArray(a) ? a : NULL;
}
/* the account's addons, then the streaming services ticked in Settings and (Anime tab on) the Anime Kitsu addon: those
   two are kept on this device only */
cJSON *sb_addons(void) {
  return anime_addons_merge(services_merge(sb_addons_account()));
}
/* an addon can be switched off on this TV only (Settings > Addons): a local choice, never synced back to the
   account. Off, it gives no rows, metadata or streams here */
void sb_addon_key(const cJSON *a, char *out, size_t cap) {
  const char *id = js_str(js_obj(a, "manifest"), "id", NULL);
  copy_str(out, cap, id && *id ? id : js_str(a, "transportUrl", ""));
}
#define OWN_KEY_MAX 320
static unsigned long long str_hash(const char *s);
static void addon_hash_key(const cJSON *a, char *out, size_t cap) { /* (never the address itself: it can hold a key) */
  char k[300];
  unsigned long long h = str_hash(js_str(a, "transportUrl", ""));
  sb_addon_key(a, k, sizeof k);
  snprintf(out, cap, "%s#%08x", k, (unsigned)(h ^ h >> 32));
}
/* how many installations of the addon the account has; *nth: this one's place among those of the same name */
static int addon_copies(const cJSON *a, int *nth) {
  const char *id = js_str(js_obj(a, "manifest"), "id", ""), *url = js_str(a, "transportUrl", "");
  const cJSON *x;
  int n = 0, same = 0;
  if (nth)
    *nth = 1;
  cJSON_ArrayForEach(x, (*id ? sb_addons_account() : NULL)) {
    if (strcmp(js_str(js_obj(x, "manifest"), "id", ""), id))
      continue;
    n++;
    same += !strcmp(addon_name(x), addon_name(a));
    if (nth && !strcmp(js_str(x, "transportUrl", ""), url))
      *nth = same;
  }
  return n;
}
void sb_addon_own_key(const cJSON *a, char *out, size_t cap) {
  if (addon_copies(a, NULL) > 1)
    addon_hash_key(a, out, cap);
  else
    sb_addon_key(a, out, cap);
}
int sb_addon_is(const cJSON *a, const char *key) {
  char k[OWN_KEY_MAX];
  sb_addon_key(a, k, sizeof k);
  if (!strcmp(k, key))
    return 1;
  addon_hash_key(a, k, sizeof k);
  return !strcmp(k, key);
}
void sb_addon_label(const cJSON *a, char *out, size_t cap) {
  int nth;
  addon_copies(a, &nth);
  if (nth > 1)
    snprintf(out, cap, "%s (%d)", addon_name(a), nth);
  else
    copy_str(out, cap, addon_name(a));
}
/* a switch per addon: the one of this installation when there is one, else the one kept under the addon's plain key */
static int addon_switched_on(const char *prefix, const char *key) {
  char k[OWN_KEY_MAX + 8];
  snprintf(k, sizeof k, "%s%s", prefix, key);
  const char *v = store_get(k, NULL);
  size_t n = strlen(k);
  if (!v && n > strlen(prefix) + 9 && k[n - 9] == '#') {
    k[n - 9] = 0;
    v = store_get(k, NULL);
  }
  return !v || strcmp(v, "false");
}
/* the key such a switch is kept under: an installation that has one of its own goes on using it when the others go */
static void addon_switch_key(const cJSON *a, const char *prefix, char *out, size_t cap) {
  char k[OWN_KEY_MAX + 8];
  addon_hash_key(a, out, cap);
  snprintf(k, sizeof k, "%s%s", prefix, out);
  if (!store_get(k, NULL))
    sb_addon_own_key(a, out, cap);
}
void sb_addon_switch(const cJSON *a, char *key, size_t cap) {
  char k[OWN_KEY_MAX];
  addon_switch_key(a, "adOn_", k, sizeof k);
  snprintf(key, cap, "adOn_%s", k);
}
int sb_addon_on(const cJSON *a) {
  if (anime_addon_is_local(a))
    return 1;
  char k[OWN_KEY_MAX];
  addon_hash_key(a, k, sizeof k);
  return addon_switched_on("adOn_", k);
}
typedef struct {
  void (*cb)(int, void *);
  void *ud;
  int gen;
} ChBox;
static void on_addons(int st, const unsigned char *b, size_t n, void *ud) {
  ChBox *x = ud;
  if (x->gen != acctGen) {
    if (x->cb)
      x->cb(0, x->ud);
    free(x);
    return;
  }
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *got = js_arr(js_obj(j, "result"), "addons");
  int changed = got ? 0 : -1;
  session_check(j);
  if (!api_refused("the account's addons", st, j))
    SB_DEBUG_LOG("[stremio] the account's addons: %d\n", cJSON_GetArraySize(got));
  if (got && cJSON_GetArraySize(got)) {
    char *next = cJSON_PrintUnformatted(got);
    cJSON *cur = sb_addons_account();
    char *curs = cur ? cJSON_PrintUnformatted(cur) : NULL;
    if (!curs || strcmp(curs, next)) {
      store_set_node("addons", cJSON_Duplicate(got, 1));
      changed = 1;
    }
    free(next);
    free(curs);
  }
  net_json_free(j);
  if (x->cb)
    x->cb(changed, x->ud);
  free(x);
}
void sb_sync_addons(void (*cb)(int, void *), void *ud) {
  if (acct_is_nuvio()) {
    nv_sync_addons(cb, ud);
    return;
  }
  user_again();
  const char *ak = sb_auth_key();
  if (!ak) {
    if (cb)
      cb(0, ud);
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", ak);
  cJSON_AddBoolToObject(o, "update", 1);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  ChBox *x = malloc(sizeof *x);
  if (!x || !body) {
    free(x);
    free(body);
    if (cb)
      cb(0, ud);
    return;
  }
  x->cb = cb;
  x->ud = ud;
  x->gen = acctGen;
  net_post_json(STREMIO_API "/api/addonCollectionGet", body, on_addons, x);
  free(body);
}
/* ---- catalogs ------------------------------------------------------------------------------ */
static const char *type_label(const char *t) {
  return !strcmp(t, "movie")     ? T("Movies")
         : !strcmp(t, "series")  ? T("Series")
         : !strcmp(t, "anime")   ? T("Anime")
         : !strcmp(t, "tv")      ? T("TV Channels")
         : !strcmp(t, "channel") ? T("Channels")
                                 : t;
}
/* a catalogue's row title, "Popular · Movies", in the viewer's language: the whole of it where the dictionary has that,
   else its name where that is a word it knows ("Popular"; an addon's own name stays) and its type */
static void cat_title(const char *nm, const char *type, char *out, size_t cap) {
  if (!strcmp(type, "movie") || !strcmp(type, "series")) {
    char en[128];
    snprintf(en, sizeof en, "%s · %s", nm, *type == 'm' ? "Movies" : "Series");
    const char *t = T(en);
    if (strcmp(t, en)) {
      copy_str(out, cap, t);
      return;
    }
  }
  snprintf(out, cap, "%s%s%s", *nm ? T(nm) : "", *nm ? " · " : "", type_label(type));
}
static void def_url(CatalogDef *d) {
  char t[220];
  snprintf(t, sizeof t, "%s%s.json", d->extra[0] ? "/" : "", d->extra);
  addon_join(d->url, sizeof d->url, d->path, t);
}
static void def_set(CatalogDef *d, const char *title, const char *type, const char *path, const char *extra, int skip,
                    const char *key) {
  memset(d, 0, sizeof *d);
  copy_str(d->title, sizeof d->title, title);
  copy_str(d->type, sizeof d->type, type);
  copy_str(d->path, sizeof d->path, path);
  copy_str(d->extra, sizeof d->extra, extra ? extra : "");
  d->skip = skip;
  copy_str(d->key, sizeof d->key, key);
  def_url(d);
}
/* What to watch next: its rows head Home wherever the addon sits in the account (Home has room for only the first few)
 */
#define PINNED_ADDON "io.github.better-stremio.whattowatchnext"
static int addon_pinned(const cJSON *ad) {
  char k[300];
  sb_addon_key(ad, k, sizeof k);
  return !strcmp(k, PINNED_ADDON);
}
/* every installed catalog a board can show, in addon order (as the official board): one asked with nothing chosen,
   or with the first option of each required property (Cinemeta's "year" with this year); never one that needs a
   search or a list of ids */
/* the Nuvio account's Home settings, or NULL (another account, or none set: Home as before) */
static const cJSON *nv_home_items(void) {
  const cJSON *items = acct_is_nuvio() ? store_node("nvHomeCats") : NULL;
  return cJSON_IsArray(items) && cJSON_GetArraySize(items) ? items : NULL;
}
static void ref_key(const CatRef *r, char *out, size_t cap) {
  snprintf(out, cap, "a%d_%d", r->ai, r->ci);
}
static void ref_path(const CatRef *r, char *path,
                     size_t cap) { /* where its first page is asked, before the extra part */
  char base[ADDON_URL_MAX], te[96], ie[300], t[420];
  addon_base(r->ad, base, sizeof base);
  addon_urlenc(js_str(r->cat, "type", ""), te, sizeof te);
  addon_urlenc(js_str(r->cat, "id", ""), ie, sizeof ie);
  snprintf(t, sizeof t, "/catalog/%s/%s", te, ie);
  addon_join(path, cap, base, t);
}
static void ref_def(const CatRef *r, CatalogDef *d) {
  const char *ctype = js_str(r->cat, "type", ""), *nm = js_str(r->cat, "name", "");
  char ex[200], title[96], key[48], path[ADDON_URL_MAX];
  addon_cat_default_extra(r->cat, ex, sizeof ex);
  if (r->title)
    copy_str(title, sizeof title, r->title);
  else
    cat_title(nm, ctype, title, sizeof title);
  ref_key(r, key, sizeof key);
  ref_path(r, path, sizeof path);
  def_set(d, title, ctype, path, ex, addon_cat_extra(r->cat, "skip", NULL, NULL, NULL), key);
  d->video = vid_catalogue(js_obj(r->ad, "manifest"), r->cat);
}
int sb_link_catalogue(const char *url, CatalogDef *out, ColSource *src) {
  CatLink l;
  if (!applink_catalogue(url, &l))
    return 0;
  const cJSON *ad, *cat;
  cJSON_ArrayForEach(ad, sb_addons()) {
    if (!sb_addon_on(ad) || strcmp(js_str(ad, "transportUrl", ""), l.addon))
      continue;
    cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs")) {
      if (strcmp(js_str(cat, "type", ""), l.type) || strcmp(js_str(cat, "id", ""), l.id))
        continue;
      CatRef r = { .ad = ad, .cat = cat };
      ref_def(&r, out);
      if (l.extra[0]) {
        copy_str(out->extra, sizeof out->extra, l.extra);
        def_url(out);
      }
      if (l.genre[0])
        snprintf(out->title, sizeof out->title, "%s · %s", js_str(cat, "name", ""), l.genre);
      if (src) {
        memset(src, 0, sizeof *src);
        sb_addon_key(ad, src->addonId, sizeof src->addonId);
        copy_str(src->type, sizeof src->type, l.type);
        copy_str(src->catalog, sizeof src->catalog, l.id);
        copy_str(src->genre, sizeof src->genre, l.genre);
      }
      return 1;
    }
  }
  return 0;
}
/* ---- what Home shows (Settings > Home rows) -----------------------------------------------------
   A Nuvio account's Home settings rule until the viewer picks "This device"; then, as on every other account, this
   profile's own choices do (core/homerows.h), or the older per-catalogue ones ("hrow_<id>": "hide", "top") while the
   profile has none */
typedef struct {
  const cJSON *rules, *names, *own; /* the account's settings while they rule; its titles; this profile's choices */
  char only[LIVE_ID_MAX]; /* the one addon Home takes catalogues from, or "" */
  int at; /* ROWS_HOME, or ROWS_CATALOGUE: the Catalogue tab has only this profile's choices */
} HomeSay;
static const char *rows_key(int at) {
  return at == ROWS_CATALOGUE ? CATROWS_KEY : HOMEROWS_KEY;
}
static const cJSON *home_own(int at) {
  const cJSON *n = store_node(rows_key(at));
  return cJSON_IsObject(n) ? n : NULL;
}
static void home_say(HomeSay *h, int at) {
  const cJSON *ad;
  h->at = at;
  h->own = home_own(at);
  h->names = at == ROWS_HOME ? nv_home_items() : NULL;
  h->rules = js_bool(h->own, "own", 0) ? NULL : h->names;
  h->only[0] = 0;
  const char *want = homerows_addon(h->own);
  if (!h->rules && !strcmp(want, HOME_NO_ADDON))
    copy_str(h->only, sizeof h->only, want);
  else if (!h->rules && *want)
    cJSON_ArrayForEach(ad, sb_addons())
      if (sb_addon_on(ad) && sb_live_addon_is(ad, want))
        copy_str(h->only, sizeof h->only, want); /* (gone or off: every addon again, never an empty Home) */
}
static void ref_row_id(const CatRef *r, char *id) {
  char path[ADDON_URL_MAX];
  ref_path(r, path, sizeof path);
  homerow_id(path, id);
}
static int home_hides(const HomeSay *h, const char *id) {
  char key[24];
  if (h->own)
    return homerows_has(h->own, "hide", id) >= 0;
  if (h->at != ROWS_HOME)
    return 0;
  snprintf(key, sizeof key, "hrow_%s", id);
  return !strcmp(store_get(key, ""), "hide");
}
/* the catalogue's place on Home into r (its title too); 0 when Home leaves it out */
static int home_takes(const HomeSay *h, CatRef *r) {
  if (h->rules)
    return nv_home_ref(h->rules, r);
  char id[HOMEROW_ID], key[24];
  const cJSON *it =
      h->names ? nv_home_item(h->names, r->ad, js_str(r->cat, "type", ""), js_str(r->cat, "id", "")) : NULL;
  const char *ct = js_str(it, "custom_title", "");
  r->title = *ct ? ct : NULL;
  r->listed = 0;
  r->ord = INT_MAX;
  if (h->at != ROWS_HOME && !h->own)
    return 1;
  if (h->only[0] && !sb_live_addon_is(r->ad, h->only))
    return 0;
  ref_row_id(r, id);
  if (home_hides(h, id))
    return 0;
  if (h->own) {
    int at = homerows_has(h->own, "order", id);
    if (at >= 0) {
      r->listed = 1;
      r->ord = at;
    }
    return 1;
  }
  snprintf(key, sizeof key, "hrow_%s", id);
  return nv_home_local(store_get(key, ""), r);
}
#define HOME_ROWS 8
#define HOME_MAX 64
/* every installed catalogue a board can show, in addon order, to fn with its place (idx: its rank among them). The
   pinned addon's are left out unless asked for (they head Home by themselves), and so is a debrid service's own file
   list (a "library", AIOStreams' "TorBox": no artwork, no row). Home, the Catalogue and Settings > Home rows all walk
   them here */
static void cat_walk(void (*fn)(CatRef *ref, void *ud), void *ud, int pinned) {
  int ai = 0, seen = 0;
  const cJSON *ad;
  cJSON_ArrayForEach(ad, sb_addons()) {
    const cJSON *cat;
    int ci = 0;
    if (sb_addon_on(ad) && (pinned || !addon_pinned(ad)))
      cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs")) {
        const char *ctype = js_str(cat, "type", NULL), *cid = js_str(cat, "id", NULL);
        char ex[200];
        if (ctype && cid && *ctype && *cid && strcmp(ctype, "library") &&
            addon_cat_default_extra(cat, ex, sizeof ex) == 0) {
          CatRef ref = { ad, cat, ai, ci, seen++, 0, 0, NULL };
          fn(&ref, ud);
        }
        ci++;
      }
    ai++;
  }
}
typedef struct {
  CatalogDef *out, onHome[HOME_ROWS];
  CatRef best[HOME_MAX];
  HomeSay say;
  int max, chosen, nHome, nb, n, seen; /* chosen: the rows say picks, in its order */
} DefsWalk;
static void defs_one(CatRef *ref, void *ud) {
  DefsWalk *w = ud;
  if (!services_is(js_str(ref->ad, "transportUrl", ""))) /* (their rows come on top of the account's own) */
    w->seen++;
  if (w->chosen) {
    if (home_takes(&w->say, ref) && w->max > 0) {
      int pos = w->nb;
      while (pos > 0 && nv_home_cmp(ref, &w->best[pos - 1]) < 0)
        --pos;
      if (pos < w->max) {
        if (w->nb < w->max)
          ++w->nb;
        memmove(w->best + pos + 1, w->best + pos, (size_t)(w->nb - pos - 1) * sizeof *w->best);
        w->best[pos] = *ref;
      }
    }
  } else if (w->n < w->max) {
    char key[48];
    int shown = 0;
    ref_key(ref, key, sizeof key);
    for (int i = 0; i < w->nHome && !shown; i++)
      shown = !strcmp(w->onHome[i].key, key);
    if (!shown)
      ref_def(ref, &w->out[w->n++]);
  }
}
/* at: ROWS_HOME or ROWS_CATALOGUE, that page's list (what Settings > Home rows or Catalogue rows, or the Nuvio account,
   says applied: only the best max, at most HOME_MAX, are kept while the catalogues are walked, however many there are);
   ROWS_ALL: every catalogue, in addon order. eligible: how many catalogues there were before the settings left some
   out. skipHome: leave out the ones Home shows */
enum { ROWS_ALL = -1 };
static int board_defs(CatalogDef *out, int max, int skipHome, int at, int *eligible) {
  int chosen = at != ROWS_ALL;
  DefsWalk w = { .out = out, .max = chosen && max > HOME_MAX ? HOME_MAX : max, .chosen = chosen };
  w.nHome = skipHome && !chosen ? board_defs(w.onHome, HOME_ROWS, 0, ROWS_HOME, NULL) : 0;
  if (chosen)
    home_say(&w.say, at);
  cat_walk(defs_one, &w, 0);
  if (eligible)
    *eligible = w.seen;
  for (int i = 0; i < w.nb; i++)
    ref_def(&w.best[i], &out[w.n++]);
  return w.n;
}
typedef struct {
  HomeRow *out;
  int max, n;
  HomeSay say;
} RowsWalk;
static void row_of(CatRef *ref, HomeRow *o) {
  CatalogDef d;
  ref_def(ref, &d);
  memset(o, 0, sizeof *o); /* (Settings compares whole lists) */
  copy_str(o->title, sizeof o->title, d.title);
  sb_addon_label(ref->ad, o->addon, sizeof o->addon);
  sb_live_addon_id(ref->ad, o->addonId, sizeof o->addonId);
  homerow_id(d.path, o->id);
}
static void rows_one(CatRef *ref, void *ud) {
  RowsWalk *w = ud;
  if (w->n >= w->max)
    return;
  HomeRow *o = &w->out[w->n++];
  home_takes(&w->say, ref); /* (for its title) */
  row_of(ref, o);
  o->hidden = home_hides(&w->say, o->id);
}
int sb_home_row_hidden(int at, const char *id) {
  HomeSay h;
  home_say(&h, at);
  return !h.rules && homerows_has(h.own, "hide", id) >= 0;
}
int sb_home_row_place(int at, const char *id) {
  HomeSay h;
  home_say(&h, at);
  return h.rules ? -1 : homerows_has(h.own, "order", id);
}
int sb_home_from(void) {
  HomeSay h;
  home_say(&h, ROWS_HOME);
  return !h.names ? HOME_FROM_ONLY_HERE : h.rules ? HOME_FROM_ACCOUNT : HOME_FROM_HERE;
}
int sb_home_rows(int at, HomeRow *out, int max) {
  RowsWalk w = { .out = out, .max = max };
  home_say(&w.say, at);
  if (w.say.rules)
    return 0;
  cat_walk(rows_one, &w, at == ROWS_HOME);
  return w.n;
}
int sb_home_order(int at, HomeRow *out, int max) {
  DefsWalk w = { .max = max > HOME_MAX ? HOME_MAX : max, .chosen = 1 };
  home_say(&w.say, at);
  cat_walk(defs_one, &w, 0);
  for (int i = 0; i < w.nb; i++)
    row_of(&w.best[i], &out[i]);
  return w.nb;
}
/* this profile's choices, ready to be changed: the ones kept, or, the first time, what Home shows now (the account's
   settings or the older choices) written down, so the first change is the only one the viewer sees. NULL when there are
   some already */
typedef struct {
  cJSON *node;
  const HomeSay *say;
  int ok, listed; /* listed: what shows now has an order of its own, not just the addons' */
} SeedWalk;
static void seed_take(SeedWalk *w, cJSON *next) {
  if (!next) {
    w->ok = 0;
    return;
  }
  cJSON_Delete(w->node);
  w->node = next;
}
static void seed_one(CatRef *ref, void *ud) {
  SeedWalk *w = ud;
  char id[HOMEROW_ID];
  if (home_takes(w->say, ref)) {
    w->listed |= ref->listed;
    return;
  }
  if (!w->ok)
    return;
  ref_row_id(ref, id);
  seed_take(w, homerows_with_hidden(w->node, id, 1));
}
static cJSON *home_seed(int at) {
  static HomeRow l[HOME_MAX]; /* (the main thread only) */
  HomeSay h;
  home_say(&h, at);
  if (h.own)
    return NULL;
  SeedWalk w = { .node = homerows_with_own(NULL, 1), .say = &h, .ok = 1 };
  cat_walk(seed_one, &w, at == ROWS_HOME);
  int n = w.listed ? sb_home_order(at, l, HOME_MAX) : 0; /* (else new addons keep coming in at their place) */
  const char *ids[HOME_MAX];
  for (int i = 0; i < n; i++)
    ids[i] = l[i].id;
  if (w.ok)
    seed_take(&w, homerows_with_order(w.node, ids, n));
  if (!w.ok) {
    cJSON_Delete(w.node);
    return NULL;
  }
  return w.node;
}
static int home_put(int at, cJSON *next) {
  return next && store_set_node(rows_key(at), next);
}
void sb_home_from_set(int from) {
  cJSON *seed = home_seed(ROWS_HOME);
  home_put(ROWS_HOME, homerows_with_own(seed ? seed : home_own(ROWS_HOME), from != HOME_FROM_ACCOUNT));
  cJSON_Delete(seed);
}
const char *sb_home_addon(int at) {
  static HomeSay h; /* (the main thread only) */
  home_say(&h, at);
  return h.only;
}
int sb_home_addon_is(int at, const char *addonId) {
  const char *only = sb_home_addon(at);
  const cJSON *ad;
  cJSON_ArrayForEach(ad, (*only ? sb_addons() : NULL)) {
    char id[LIVE_ID_MAX];
    sb_live_addon_id(ad, id, sizeof id);
    if (!strcmp(id, addonId) && sb_live_addon_is(ad, only))
      return 1;
  }
  return 0;
}
void sb_home_addon_set(int at, const char *addonId) {
  cJSON *seed = home_seed(at);
  home_put(at, homerows_with_addon(seed ? seed : home_own(at), addonId));
  cJSON_Delete(seed);
}
void sb_home_hide(int at, const HomeRow *l, int n, int hide) {
  cJSON *seed = home_seed(at), *cur = NULL;
  for (int i = 0; i < n; i++) {
    cJSON *next = homerows_with_hidden(cur ? cur : seed ? seed : home_own(at), l[i].id, hide);
    cJSON_Delete(cur);
    cur = next;
    if (!cur)
      break;
  }
  home_put(at, cur);
  cJSON_Delete(seed);
}
void sb_home_order_set(int at, const HomeRow *l, int n) {
  const char *ids[HOME_MAX];
  cJSON *seed = home_seed(at);
  if (n > HOME_MAX)
    n = HOME_MAX;
  for (int i = 0; i < n; i++)
    ids[i] = l[i].id;
  home_put(at, homerows_with_order(seed ? seed : home_own(at), ids, n));
  cJSON_Delete(seed);
}
int sb_pinned_defs(CatalogDef *out, int max) {
  int n = 0;
  cJSON *a = sb_addons();
  const cJSON *ad;
  HomeSay say;
  if (!a)
    return 0;
  home_say(&say, ROWS_HOME);
  cJSON_ArrayForEach(ad, a) {
    if (!sb_addon_on(ad) || !addon_pinned(ad))
      continue;
    const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *cat;
    if (!cats)
      continue;
    char base[ADDON_URL_MAX], rid[HOMEROW_ID];
    addon_base(ad, base, sizeof base);
    if (say.only[0] && !sb_live_addon_is(ad, say.only))
      continue;
    cJSON_ArrayForEach(cat, cats) {
      const char *ct = js_str(cat, "type", NULL), *ci = js_str(cat, "id", NULL), *nm = js_str(cat, "name", "");
      char ex[200];
      if (!ct || !ci || n >= max || addon_cat_default_extra(cat, ex, sizeof ex))
        continue;
      char title[96], key[48], path[ADDON_URL_MAX], te[96], ie[300], t[420];
      const cJSON *it = say.names ? nv_home_item(say.names, ad, ct, ci) : NULL;
      const char *custom = it ? js_str(it, "custom_title", "") : "";
      if (say.rules && nv_home_hidden(it))
        continue;
      if (*custom)
        copy_str(title, sizeof title, custom);
      else
        snprintf(title, sizeof title, "%s: %s", nm, type_label(ct));
      snprintf(key, sizeof key, "pin_%d", n);
      addon_urlenc(ct, te, sizeof te);
      addon_urlenc(ci, ie, sizeof ie);
      snprintf(t, sizeof t, "/catalog/%s/%s", te, ie);
      addon_join(path, sizeof path, base, t);
      homerow_id(path, rid);
      if (!say.rules && home_hides(&say, rid))
        continue;
      def_set(&out[n++], title, ct, path, ex, addon_cat_extra(cat, "skip", NULL, NULL, NULL), key);
    }
  }
  return n;
}
/* whether something names films or series */
static int has_film_type(const cJSON *types) {
  const cJSON *t;
  cJSON_ArrayForEach(t, types)
    if (cJSON_IsString(t) && (!strcmp(t->valuestring, "movie") || !strcmp(t->valuestring, "series")))
      return 1;
  return 0;
}
/* what an addon has to show or to play: 1 films or series, -1 other things only, 0 nothing (subtitles only) */
static int addon_films(const cJSON *ad) {
  const cJSON *mf = js_obj(ad, "manifest"), *all = js_arr(mf, "types"), *x;
  int other = 0;
  cJSON_ArrayForEach(x, js_arr(mf, "catalogs")) {
    const char *t = js_str(x, "type", "");
    if (!strcmp(t, "movie") || !strcmp(t, "series"))
      return 1;
    other = 1;
  }
  cJSON_ArrayForEach(x, js_arr(mf, "resources")) {
    const char *r = cJSON_IsString(x) ? x->valuestring : js_str(x, "name", "");
    if (strcmp(r, "meta") && strcmp(r, "stream"))
      continue;
    const cJSON *own = cJSON_IsObject(x) ? js_arr(x, "types") : NULL;
    if (has_film_type(own ? own : all))
      return 1;
    other = 1;
  }
  return other ? -1 : 0;
}
static int store_changed(unsigned *seen);
int sb_films_wanted(void) {
  static unsigned seen;
  static int wanted = 1;
  if (store_changed(&seen)) {
    int films = 0, other = 0;
    const cJSON *ad;
    cJSON_ArrayForEach(ad, sb_addons()) {
      int k = sb_addon_on(ad) ? addon_films(ad) : 0;
      films |= k > 0;
      other |= k < 0;
    }
    wanted = films || !other;
  }
  return wanted;
}
static int home_defs(CatalogDef *out, int max, int limit) {
  int eligible, n = board_defs(out, max < limit ? max : limit, 0, ROWS_HOME, &eligible);
  if (!eligible && (!n || !*sb_home_addon(ROWS_HOME))) { /* (n: the streaming services' rows, on top of these) */
    const char *defs[4][4] = { { "Popular · Movies", "movie", CINEMETA "/catalog/movie/top", "cin_m_top" },
                               { "Popular · Series", "series", CINEMETA "/catalog/series/top", "cin_s_top" },
                               { "Top Rated · Movies", "movie", CINEMETA "/catalog/movie/imdbRating", "cin_m_ir" },
                               { "Top Rated · Series", "series", CINEMETA "/catalog/series/imdbRating", "cin_s_ir" } };
    for (int i = 0; i < 4 && n < max; i++)
      def_set(&out[n++], defs[i][0], defs[i][1], defs[i][2], NULL, 1, defs[i][3]);
  }
  return n;
}
int sb_home_defs(CatalogDef *out, int max) {
  return home_defs(out, max, HOME_ROWS);
}
/* every catalogue Home can show, for a screen that asks its rows only as the focus nears them */
int sb_home_defs_all(CatalogDef *out, int max) {
  return home_defs(out, max, max);
}
/* Discover: Cinemeta's trending and top rated, its genres (the ones its manifest offers), then the installed catalogs
   Home has no room for */
int sb_disc_defs(CatalogDef *out, int max, const char *type, int own) {
  /* type NULL: Discover as it was (phones); "series" / "movie": the Shows or Movies tab, only catalogs of that type */
  const char *defs[4][4] = { { "Trending · Movies", "movie", CINEMETA "/catalog/movie/top", "d_m_top" },
                             { "Trending · Series", "series", CINEMETA "/catalog/series/top", "d_s_top" },
                             { "Top Rated · Movies", "movie", CINEMETA "/catalog/movie/imdbRating", "d_m_ir" },
                             { "Top Rated · Series", "series", CINEMETA "/catalog/series/imdbRating", "d_s_ir" } };
  const char *genres[5] = { "Action", "Comedy", "Sci-Fi", "Drama", "Horror" };
  const char *sgenres[5] = { "Drama", "Comedy", "Crime", "Sci-Fi", "Animation" };
  int n = 0, ser = type && !strcmp(type, "series");
  for (int i = 0; i < 4 && n < max; i++)
    if (type ? !strcmp(type, defs[i][1]) : i < 3)
      def_set(&out[n++], defs[i][0], defs[i][1], defs[i][2], NULL, 1, defs[i][3]);
  for (int i = 0; i < 5 && n < max; i++) {
    char ex[64] = "", key[16];
    addon_extra_add(ex, sizeof ex, "genre", ser ? sgenres[i] : genres[i]);
    snprintf(key, sizeof key, ser ? "d_sg_%d" : "d_g_%d", i);
    def_set(&out[n++], ser ? sgenres[i] : genres[i], ser ? "series" : "movie",
            ser ? CINEMETA "/catalog/series/top" : CINEMETA "/catalog/movie/top", ex, 1, key);
  }
  if (n < max &&
      !own) { /* own: the Shows / Movies tabs keep to their own rows; the addons' catalogues are on the Catalogue */
    int m = board_defs(out + n, max - n, 1, ROWS_ALL, NULL), w = n;
    for (int i = 0; i < m; i++)
      if (!type || !strcmp(out[n + i].type, type)) {
        if (w != n + i)
          out[w] = out[n + i];
        w++;
      }
    n = w;
  }
  return n;
}
/* Shows / Movies without For You: Cinemeta's own catalogues by genre. Each genre has its row names (films, series) and
   a "Top rated" one; they are literal so the string tables can find them */
typedef struct {
  const char *g, *f, *s, *tf, *ts;
} KGenre;
static const KGenre KG[] = {
  { "Action", "Action films", "Action series", "Top rated action films", "Top rated action series" },
  { "Adventure", "Adventure films", "Adventure series", "Top rated adventure films", "Top rated adventure series" },
  { "Animation", "Animated films", "Animated series", "Top rated animated films", "Top rated animated series" },
  { "Biography", "Biographical films", "Biographical series", "Top rated biographical films",
    "Top rated biographical series" },
  { "Comedy", "Comedy films", "Comedy series", "Top rated comedy films", "Top rated comedy series" },
  { "Crime", "Crime films", "Crime series", "Top rated crime films", "Top rated crime series" },
  { "Documentary", "Documentaries", "Docuseries", "Top rated documentaries", "Top rated docuseries" },
  { "Drama", "Drama films", "Drama series", "Top rated drama films", "Top rated drama series" },
  { "Family", "Family films", "Family series", "Top rated family films", "Top rated family series" },
  { "Fantasy", "Fantasy films", "Fantasy series", "Top rated fantasy films", "Top rated fantasy series" },
  { "History", "Historical films", "Historical series", "Top rated historical films", "Top rated historical series" },
  { "Horror", "Horror films", "Horror series", "Top rated horror films", "Top rated horror series" },
  { "Mystery", "Mystery films", "Mystery series", "Top rated mystery films", "Top rated mystery series" },
  { "Romance", "Romance films", "Romance series", "Top rated romance films", "Top rated romance series" },
  { "Sci-Fi", "Sci-fi films", "Sci-fi series", "Top rated sci-fi films", "Top rated sci-fi series" },
  { "Sport", "Sports films", "Sports series", "Top rated sports films", "Top rated sports series" },
  { "Thriller", "Thrillers", "Thriller series", "Top rated thrillers", "Top rated thriller series" },
  { "War", "War films", "War series", "Top rated war films", "Top rated war series" },
  { "Western", "Westerns", "Western series", "Top rated westerns", "Top rated western series" },
  { "Reality-TV", "Reality TV", "Reality TV", "Top rated reality TV", "Top rated reality TV" },
  { "Talk-Show", "Talk shows", "Talk shows", "Top rated talk shows", "Top rated talk shows" },
  { "Game-Show", "Game shows", "Game shows", "Top rated game shows", "Top rated game shows" },
};
#define NKG ((int)(sizeof KG / sizeof KG[0]))
#define KMAXG 40
/* the genres Cinemeta's manifest offers for its "top" catalogue of a type (as the addon spells them) */
static int kind_genres(const char *type, char g[][32]) {
  int n = 0;
  cJSON *a = sb_addons();
  const cJSON *ad, *cat, *ex, *o;
  if (a)
    cJSON_ArrayForEach(ad, a) {
      const cJSON *m = js_obj(ad, "manifest");
      if (!sb_addon_on(ad) || strcmp(js_str(m, "id", ""), "com.linvo.cinemeta"))
        continue;
      cJSON_ArrayForEach(cat, js_arr(m, "catalogs")) {
        if (strcmp(js_str(cat, "type", ""), type) || strcmp(js_str(cat, "id", ""), "top"))
          continue;
        const cJSON *opts = js_arr(cat, "genres");
        cJSON_ArrayForEach(ex, js_arr(cat, "extra"))
          if (!strcmp(js_str(ex, "name", ""), "genre") && js_arr(ex, "options"))
            opts = js_arr(ex, "options");
        cJSON_ArrayForEach(o, opts)
          if (cJSON_IsString(o) && n < KMAXG)
            copy_str(g[n++], 32, o->valuestring);
        if (n)
          return n;
      }
    }
  for (int i = 0; i < NKG && n < KMAXG; i++) /* no manifest in the account: what Cinemeta has offered */
    if (i < NKG - 3 || !strcmp(type, "series"))
      copy_str(g[n++], 32, KG[i].g);
  return n;
}
static int kind_push(CatalogDef *out, int *n, int cap, const CatalogDef *home, int nh, const char *title,
                     const char *type, const char *what, const char *genre, const char *key) {
  char ex[64] = "", path[ADDON_URL_MAX];
  CatalogDef d;
  if (*n >= cap)
    return 0;
  if (genre)
    addon_extra_add(ex, sizeof ex, "genre", genre);
  snprintf(path, sizeof path, CINEMETA "/catalog/%s/%s", type, what);
  def_set(&d, title, type, path, ex, 1, key);
  for (int h = 0; h < nh; h++)
    if (!strcmp(home[h].url, d.url))
      return 0; /* Home has this row: not twice */
  out[(*n)++] = d;
  return 1;
}
static void kind_genre_row(CatalogDef *out, int *n, int cap, const CatalogDef *home, int nh, const char *type,
                           const char *g, int gi, int top) {
  const KGenre *kg = NULL;
  char title[96], key[48];
  int ser = !strcmp(type, "series");
  for (int i = 0; i < NKG && !kg; i++)
    if (!strcmp(KG[i].g, g))
      kg = &KG[i];
  if (kg)
    copy_str(title, sizeof title, T(top ? (ser ? kg->ts : kg->tf) : (ser ? kg->s : kg->f)));
  else
    snprintf(title, sizeof title, top ? "Top rated %s" : "%s", g);
  snprintf(key, sizeof key, "k_%c_%c%d", type[0], top ? 'r' : 'g', gi);
  kind_push(out, n, cap, home, nh, title, type, top ? "imdbRating" : "top", g, key);
}
/* Shows ("series") or Movies ("movie") of Cinemeta: Trending, New in {year}, Top rated, then a row per genre (Drama,
   Comedy, Action, Crime, Sci-Fi first) with its "Top rated" row four places later. 36 rows, 20 when lowMem. A row whose
   address Home already has is left out */
int sb_kind_defs(CatalogDef *out, int max, const char *type, int lowMem) {
  int ser = !strcmp(type, "series"), cap = lowMem ? 20 : 36, n = 0, nh;
  static CatalogDef home[12]; /* (the main thread only) */
  char title[96], key[48], gl[KMAXG][32], gx[16];
  static const char *const first[5] = { "Drama", "Comedy", "Action", "Crime", "Sci-Fi" };
  time_t t = time(NULL);
  struct tm tm;
  if (max < cap)
    cap = max;
  nh = sb_home_defs(home, 12);
  localtime_r(&t, &tm);
  snprintf(key, sizeof key, "k_%c_top", type[0]);
  kind_push(out, &n, cap, home, nh, ser ? T("Trending series") : T("Trending films"), type, "top", NULL, key);
  snprintf(title, sizeof title, "%s %d", T("New in"), tm.tm_year + 1900);
  snprintf(gx, sizeof gx, "%d", tm.tm_year + 1900);
  snprintf(key, sizeof key, "k_%c_year", type[0]);
  kind_push(out, &n, cap, home, nh, title, type, "year", gx, key);
  snprintf(key, sizeof key, "k_%c_ir", type[0]);
  kind_push(out, &n, cap, home, nh, ser ? T("Top rated series") : T("Top rated films"), type, "imdbRating", NULL, key);
  int ng = kind_genres(type, gl), order[KMAXG], no = 0;
  for (int f = 0; f < 5; f++)
    for (int i = 0; i < ng; i++)
      if (!strcmp(gl[i], first[f]))
        order[no++] = i;
  for (int i = 0; i < ng; i++) {
    int in = 0;
    for (int j = 0; j < no && !in; j++)
      in = order[j] == i;
    if (!in)
      order[no++] = i;
  }
  /* G1 G2 G3, then each further genre followed by the Top rated row of the one three before it; the rest at the end */
  for (int i = 0; i < no && n < cap; i++) {
    kind_genre_row(out, &n, cap, home, nh, type, gl[order[i]], order[i], 0);
    if (i >= 3)
      kind_genre_row(out, &n, cap, home, nh, type, gl[order[i - 3]], order[i - 3], 1);
  }
  for (int i = no > 3 ? no - 3 : 0; i < no && n < cap; i++)
    kind_genre_row(out, &n, cap, home, nh, type, gl[order[i]], order[i], 1);
  return n;
}
/* the Catalogue tab: every installed catalogue of every addon, in addon order (Home's first rows too) */
int sb_all_defs(CatalogDef *out, int max) {
  return board_defs(out, max, 0, ROWS_CATALOGUE, NULL);
}
/* Settings > Hero source: the installed catalogues one can pick, each with an id that holds when the addons are listed
   in another order (a hash of where it is asked). With want, the walk stops at that id and fills def with it */
static int pick_walk(CatPick *out, int max, const char *want, CatalogDef *def) {
  int n = 0, ai = 0, seen = 0;
  const cJSON *ad;
  cJSON_ArrayForEach(ad, sb_addons()) {
    if (!sb_addon_on(ad) || addon_pinned(ad)) { /* (the same catalogues as board_defs lists) */
      ai++;
      continue;
    }
    const cJSON *cat;
    int ci = 0;
    cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs")) {
      const char *ctype = js_str(cat, "type", NULL), *cid = js_str(cat, "id", NULL);
      char ex[200];
      if (ctype && cid && *ctype && *cid && strcmp(ctype, "library") &&
          addon_cat_default_extra(cat, ex, sizeof ex) == 0 && (want || n < max)) {
        CatRef ref = { ad, cat, ai, ci, seen++, 0, 0, NULL };
        CatalogDef d;
        char id[16];
        ref_def(&ref, &d);
        sb_catalog_id(&d, id, sizeof id);
        if (want && !strcmp(want, id)) {
          *def = d;
          return 1;
        }
        if (out) {
          copy_str(out[n].title, sizeof out[n].title, d.title);
          copy_str(out[n].addon, sizeof out[n].addon, addon_name(ad));
          copy_str(out[n].id, sizeof out[n].id, id);
        }
        n++;
      }
      ci++;
    }
    ai++;
  }
  return want ? 0 : n;
}
void sb_catalog_id(const CatalogDef *d, char *out, size_t cap) {
  unsigned h = 5381;
  for (const char *p = d->path; *p; p++)
    h = h * 33 + (unsigned char)*p;
  snprintf(out, cap, "c%08x", h);
}
int sb_catalog_picks(CatPick *out, int max) {
  return pick_walk(out, max, NULL, NULL);
}
int sb_catalog_pick_def(const char *id, CatalogDef *def) {
  return id && *id && pick_walk(NULL, 0, id, def);
}
/* Live TV: a catalogue of channels (sb_type_channel) that a board can ask with nothing chosen, or with the first option
   of each required property */
static int live_cat(const cJSON *ad, const cJSON *cat) {
  char ex[200];
  if (sb_videos_tab() && vid_catalogue(js_obj(ad, "manifest"), cat))
    return 0; /* (the Videos tab's) */
  return sb_type_channel(js_str(cat, "type", "")) && *js_str(cat, "id", "") &&
         addon_cat_default_extra(cat, ex, sizeof ex) >= 0;
}
static int live_addon(const cJSON *ad) {
  const cJSON *cat;
  if (!sb_addon_on(ad))
    return 0;
  cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs"))
    if (live_cat(ad, cat))
      return 1;
  return 0;
}
/* what Settings stores to name the addon whose channels the tab shows: its key, or a short hash of one that is too long
   to keep as a setting's value */
static void live_id(const char *k, char *out, size_t cap) {
  if (strlen(k) < LIVE_ID_MAX) {
    copy_str(out, cap, k);
    return;
  }
  unsigned h = 5381;
  for (const char *p = k; *p; p++)
    h = h * 33 + (unsigned char)*p;
  snprintf(out, cap, "#%08x", h);
}
void sb_live_addon_id(const cJSON *ad, char *out, size_t cap) {
  char k[OWN_KEY_MAX];
  sb_addon_own_key(ad, k, sizeof k);
  live_id(k, out, cap);
}
int sb_live_addon_is(const cJSON *ad, const char *id) {
  char k[OWN_KEY_MAX], own[LIVE_ID_MAX];
  sb_addon_key(ad, k, sizeof k);
  live_id(k, own, sizeof own);
  if (!strcmp(own, id))
    return 1;
  addon_hash_key(ad, k, sizeof k);
  live_id(k, own, sizeof own);
  return !strcmp(own, id);
}
int sb_live_addons(const cJSON **out, int max) {
  int n = 0;
  const cJSON *ad;
  cJSON_ArrayForEach(ad, sb_addons())
    if (live_addon(ad)) {
      if (out && n < max)
        out[n] = ad;
      n++;
    }
  return n;
}
/* the playlists the viewer added come after the addons' rows ("liveAddon" empty), or alone (it names one: "iptv:<id>")
 */
static int live_playlist_chosen(const char *want) {
  IptvInfo in;
  if (strncmp(want, "iptv:", 5))
    return 0;
  for (int i = 0; iptv_info(i, &in); i++)
    if (!strcmp(in.id, want + 5))
      return 1;
  return 0;
}
/* The tab's rows: a row per Live TV catalogue of every addon, in addon order. With one addon chosen in Settings (or one
   that is the only one), each of its catalogues shows a row per category it offers (its "genre" options: sports, news,
   films and series...), as many as fit; a catalogue with no categories is the one row it was */
int sb_live_defs(CatalogDef *out, int max) {
  if (out && max <= 0)
    return 0;
  const cJSON *ad, *only = NULL;
  const char *want = store_get("liveAddon", "");
  int plOnly = live_playlist_chosen(want);
  int plAll = !plOnly && (!*want || !strncmp(want, "iptv:", 5)); /* (a playlist that is gone: every source) */
  if (!out && (plOnly || plAll) && iptv_count())
    return 1;
  if (plOnly)
    return iptv_live_defs(out, max, want);
  int ai = 0, n = 0, nlive = 0;
  if (out) {
    cJSON_ArrayForEach(ad, sb_addons()) {
      if (!live_addon(ad))
        continue;
      if (*want && sb_live_addon_is(ad, want))
        only = ad;
      nlive++;
    }
    if (!only && nlive == 1 && !(plAll && iptv_count()))
      cJSON_ArrayForEach(ad, sb_addons()) {
        if (live_addon(ad))
          only = ad;
      }
  }
  cJSON_ArrayForEach(ad, sb_addons()) {
    ai++;
    if (!sb_addon_on(ad) || (only && ad != only))
      continue;
    const cJSON *cat;
    const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs");
    int ci = 0, fixed = 0, expandable = 0;
    if (only) {
      cJSON_ArrayForEach(cat, cats) {
        if (!live_cat(ad, cat))
          continue;
        const cJSON *opts;
        addon_cat_extra(cat, "genre", NULL, &opts, NULL);
        if (opts)
          expandable++;
        else
          fixed++;
      }
    }
    cJSON_ArrayForEach(cat, cats) {
      ci++;
      if (!live_cat(ad, cat))
        continue;
      if (!out)
        return 1;
      char title[96];
      snprintf(title, sizeof title, "%s · %s", js_str(cat, "name", T("Live TV")), addon_name(ad));
      const CatRef ref = { .ad = ad, .cat = cat, .title = title, .ai = ai, .ci = ci };
      const cJSON *opts = NULL;
      int req = 0;
      int share = 1;
      if (only) {
        addon_cat_extra(cat, "genre", &req, &opts, NULL);
        /* Reserve one row for each plain catalogue. Split the rest among
           those with categories, including their optional all-channels row. */
        if (opts) {
          share = (max - n - fixed) / expandable;
          expandable--;
          if (share < 1)
            share = 1;
        } else
          fixed--;
      }
      if (!opts || !req) { /* (a catalogue that does not need a category is a row of all its channels too) */
        ref_def(&ref, &out[n++]);
        share--;
        if (n >= max)
          return n;
      }
      if (!opts || !share)
        continue;
      int gi = 0;
      const cJSON *g;
      cJSON_ArrayForEach(g, opts) {
        if (!cJSON_IsString(g) || !*g->valuestring)
          continue;
        if (++gi > share || gi > LIVE_GENRES)
          break;
        char ex[200];
        if (addon_cat_extra_with(cat, "genre", g->valuestring, ex, sizeof ex) < 0)
          break;
        snprintf(title, sizeof title, "%s · %s", g->valuestring, js_str(cat, "name", T("Live TV")));
        ref_def(&ref, &out[n]);
        copy_str(out[n].extra, sizeof out[n].extra, ex);
        snprintf(out[n].key, sizeof out[n].key, "a%d_%d_g%d", ai, ci, gi);
        def_url(&out[n]);
        if (++n >= max)
          return n;
      }
    }
  }
  if (plAll && n < max)
    n += iptv_live_defs(out + n, max - n, "");
  return n;
}
static int
store_changed(unsigned *seen) { /* 1 the first time and whenever the addons changed since: a cache is stale */
  unsigned serial = store_serial();
  if (*seen && *seen == serial)
    return 0;
  *seen = serial;
  return 1;
}
int sb_live_available(void) {
  static unsigned seen, seenPlaylists;
  static int available;
  int changed = store_changed(&seen);
  if (changed || seenPlaylists != iptv_generation()) { /* (a playlist added or removed is not a store change) */
    seenPlaylists = iptv_generation();
    available = sb_live_defs(NULL, 0);
  }
  return available;
}
/* ---- Videos ---- */
int sb_videos_tab(void) {
  return strcmp(store_get("videosTab", "true"), "false") != 0;
}
static int video_walk(VideoCat *out, int max, int *addons) { /* out NULL: any one, a search too */
  int n = 0, ai = 0;
  const cJSON *ad, *cat;
  cJSON_ArrayForEach(ad, sb_addons()) {
    int ci = 0, any = 0;
    ai++;
    if (!sb_addon_on(ad))
      continue;
    const cJSON *mf = js_obj(ad, "manifest");
    cJSON_ArrayForEach(cat, js_arr(mf, "catalogs")) {
      char ex[200];
      ci++;
      if (!*js_str(cat, "id", "") || !vid_catalogue(mf, cat))
        continue;
      any = 1;
      if (!out || n >= max || addon_cat_default_extra(cat, ex, sizeof ex) < 0)
        continue;
      const CatRef ref = { .ad = ad, .cat = cat, .title = js_str(cat, "name", ""), .ai = ai, .ci = ci };
      ref_def(&ref, &out[n].def);
      copy_str(out[n].name, sizeof out[n].name, js_str(cat, "name", ""));
      copy_str(out[n].addon, sizeof out[n].addon, addon_name(ad));
      out[n++].cat = cat;
    }
    *addons += any;
  }
  return n;
}
int sb_video_cats(VideoCat *out, int max) {
  int a = 0;
  return video_walk(out, max, &a);
}
int sb_browse_cats(VideoCat *out, int max, const char *type) {
  DefsWalk w = { .max = HOME_MAX, .chosen = 1 };
  int n = 0;
  home_say(&w.say, ROWS_CATALOGUE);
  cat_walk(defs_one, &w, 0);
  for (int i = 0; i < w.nb && n < max; i++) {
    const CatRef *r = &w.best[i];
    const char *ty = js_str(r->cat, "type", "");
    if (type ? strcmp(ty, type) : strcmp(ty, "movie") && strcmp(ty, "series"))
      continue;
    ref_def(r, &out[n].def);
    copy_str(out[n].name, sizeof out[n].name, js_str(r->cat, "name", js_str(r->cat, "id", "")));
    copy_str(out[n].addon, sizeof out[n].addon, addon_name(r->ad));
    out[n++].cat = r->cat;
  }
  return n;
}
int sb_video_addons(void) {
  static unsigned seen;
  static int n;
  if (store_changed(&seen)) {
    n = 0;
    video_walk(NULL, 0, &n);
  }
  return n;
}
int sb_videos_available(void) {
  return sb_video_addons() > 0;
}
int sb_video_cat_with(const VideoCat *c, const char *genre, CatalogDef *out) {
  char ex[200];
  if (addon_cat_extra_with(c->cat, "genre", genre, ex, sizeof ex) < 0)
    return 0;
  *out = c->def;
  copy_str(out->extra, sizeof out->extra, ex);
  def_url(out);
  return 1;
}
/* ---- a collection's sources (the order of Nuvio's fetchAddonSourceItems, GPL-3.0) ---- */
static const cJSON *cat_find(const cJSON *ad, const char *id, const char *type, int comma) {
  const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *c;
  size_t l = comma && strchr(id, ',') ? (size_t)(strchr(id, ',') - id) : strlen(id);
  if (!cats)
    return NULL;
  cJSON_ArrayForEach(c, cats) {
    const char *ci = js_str(c, "id", ""), *ct = js_str(c, "type", "");
    if (!strcmp(ct, type) && strlen(ci) == l && !strncmp(ci, id, l))
      return c;
  }
  return NULL;
}
static void cat_def(CatalogDef *d, const cJSON *ad, const char *type, const char *id, const char *extra, int skip,
                    const char *title) {
  char base[ADDON_URL_MAX], path[ADDON_URL_MAX], te[96], ie[300], t[420], key[48];
  unsigned h = 5381;
  for (const char *s = id; *s; s++)
    h = h * 33 + (unsigned char)*s;
  for (const char *s = type; *s; s++)
    h = h * 33 + (unsigned char)*s;
  addon_base(ad, base, sizeof base);
  addon_urlenc(type, te, sizeof te);
  addon_urlenc(id, ie, sizeof ie);
  snprintf(t, sizeof t, "/catalog/%s/%s", te, ie);
  addon_join(path, sizeof path, base, t);
  snprintf(key, sizeof key, "c%08x", h);
  def_set(d, title, type, path, extra, skip, key);
  const cJSON *cat = cat_find(ad, id, type, 0);
  d->video = cat && vid_catalogue(js_obj(ad, "manifest"), cat);
}
/* a source to a catalog: its addon by id, then address; the catalog by id and type, then the id before its comma; else
   any addon listing it. An addon that lists no such catalog is still asked (with the source's own type): AIOMetadata
   answers for catalogs left out of its manifest, and pages them, so those page too until a page brings nothing new */
int sb_source_def(const char *addonId, const char *baseUrl, const char *type, const char *catalog, const char *genre,
                  const char *title, CatalogDef *d) {
  cJSON *a = sb_addons();
  const cJSON *x, *ad = NULL, *cat = NULL;
  if (!a)
    return 0;
  cJSON_ArrayForEach(x, a) {
    if (!sb_addon_on(x))
      continue;
    char k[300];
    sb_addon_key(x, k, sizeof k);
    if (!strcmp(k, addonId)) {
      ad = x;
      break;
    }
  }
  if (!ad && *baseUrl)
    cJSON_ArrayForEach(x, a) {
      if (!sb_addon_on(x))
        continue;
      char b[ADDON_URL_MAX];
      addon_base(x, b, sizeof b);
      if (!strcmp(b, baseUrl)) {
        ad = x;
        break;
      }
    }
  if (ad) {
    cat = cat_find(ad, catalog, type, 0);
    if (!cat)
      cat = cat_find(ad, catalog, type, 1);
  }
  if (!cat)
    cJSON_ArrayForEach(x, a) {
      if (!sb_addon_on(x))
        continue;
      const cJSON *c = cat_find(x, catalog, type, 0);
      if (c) {
        ad = x;
        cat = c;
        break;
      }
    }
  if (!ad)
    return 0;
  char ex[200] = "", t2[96];
  if (*genre)
    addon_extra_add(ex, sizeof ex, "genre", genre);
  if (cat) {
    const char *nm = js_str(cat, "name", "");
    char t3[300];
    cat_title(*nm ? nm : title, js_str(cat, "type", type), t3, sizeof t3);
    size_t k = strlen(t3);
    if (*genre && k + 1 < sizeof t3) /* (a tile can have several genres of one catalogue) */
      snprintf(t3 + k, sizeof t3 - k, " · %s", genre);
    copy_str(t2, sizeof t2, t3);
    title = t2;
  }
  cat_def(d, ad, cat ? js_str(cat, "type", type) : type, cat ? js_str(cat, "id", catalog) : catalog, ex,
          cat ? addon_cat_extra(cat, "skip", NULL, NULL, NULL) : 1, title);
  return 1;
}
static void name_norm(const char *s, char *out, size_t cap) {
  size_t n = 0;
  for (; *s && n + 1 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if (c >= 'A' && c <= 'Z')
      c = (unsigned char)(c + 32);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
      out[n++] = (char)c;
  }
  out[n] = 0;
}
static int has_word(const char *s, const char *w) {
  size_t l = strlen(w);
  for (const char *p = s; *p;) {
    char t[64];
    size_t n = 0;
    while (*p && !isalnum((unsigned char)*p))
      p++;
    while (*p && isalnum((unsigned char)*p)) {
      if (n + 1 < sizeof t)
        t[n++] = (char)tolower((unsigned char)*p);
      p++;
    }
    t[n] = 0;
    if (n == l && !strcmp(t, w))
      return 1;
  }
  return 0;
}
/* the installed catalogs that carry a tile's name, from any addon: "HBO Max" finds HBO and HBO Latest. Whole words of
   the catalog's id or name, so War does not find Award; only catalogs a board can ask for with nothing chosen */
int sb_name_defs(const char *title, CatalogDef *out, int max) {
  static const char *const AL[][2] = { { "hbomax", "hbo" },         { "max", "hbo" },
                                       { "appletv", "apple" },      { "primevideo", "amazon" },
                                       { "amazonprime", "amazon" }, { "prime", "amazon" },
                                       { "disneyplus", "disney" },  { "paramountplus", "paramount" } };
  char t[96], t2[96] = "";
  name_norm(title, t, sizeof t);
  if (strlen(t) < 3)
    return 0;
  for (size_t i = 0; i < sizeof AL / sizeof *AL; i++)
    if (!strcmp(t, AL[i][0]))
      snprintf(t2, sizeof t2, "%s", AL[i][1]);
  int n = 0;
  cJSON *a = sb_addons();
  const cJSON *ad;
  if (!a)
    return 0;
  cJSON_ArrayForEach(ad, a) {
    if (!sb_addon_on(ad))
      continue;
    const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *cat;
    if (!cats)
      continue;
    cJSON_ArrayForEach(cat, cats) {
      if (n >= max)
        return n;
      const char *ct = js_str(cat, "type", ""), *ci = js_str(cat, "id", ""), *nm = js_str(cat, "name", "");
      char ex[200], nn[96];
      if (!*ct || !*ci || addon_cat_default_extra(cat, ex, sizeof ex))
        continue;
      name_norm(nm, nn, sizeof nn);
      if (!strcmp(nn, t) || has_word(ci, t) || has_word(nm, t) || (*t2 && (has_word(ci, t2) || has_word(nm, t2)))) {
        char ti[96];
        cat_title(nm, ct, ti, sizeof ti);
        cat_def(&out[n++], ad, ct, ci, ex, addon_cat_extra(cat, "skip", NULL, NULL, NULL), ti);
      }
    }
  }
  return n;
}
void sb_meta_line(const cJSON *m, char *out, size_t cap) {
  const char *rel = js_str(m, "releaseInfo", NULL);
  char yr[32] = "";
  if (rel)
    copy_str(yr, sizeof yr, rel);
  else {
    double y = js_num(m, "year", 0);
    if (y)
      snprintf(yr, sizeof yr, "%d", (int)y);
    else
      copy_str(yr, sizeof yr, js_str(m, "year", ""));
  }
  const char *rt = js_str(m, "runtime", "");
  const cJSON *ir = cJSON_GetObjectItemCaseSensitive(m, "imdbRating");
  char irs[16] = "";
  if (cJSON_IsNumber(ir))
    snprintf(irs, sizeof irs, "%.1f", ir->valuedouble);
  else if (cJSON_IsString(ir) && ir->valuestring[0])
    copy_str(irs, sizeof irs, ir->valuestring);
  snprintf(out, cap, "%s%s%s%s%s%s", yr, (*yr && (*rt || *irs)) ? "   " : "", rt, (*rt && *irs) ? "   " : "",
           *irs ? "IMDb " : "", irs);
}
static int meta_is_anime(const cJSON *m) {
  if (js_bool(m, "anime", 0))
    return 1;
  if (!strstr(js_str(m, "country", ""), "Japan"))
    return 0;
  const cJSON *g;
  cJSON_ArrayForEach(g, js_arr(m, "genres"))
    if (cJSON_IsString(g) && !strcmp(g->valuestring, "Animation"))
      return 1;
  return 0;
}
static const char *video_shape(int kind) {
  return kind == VID_VIDEO ? "landscape" : kind == VID_CHANNEL ? "square" : "poster";
}
/* a channel's id can be a whole address (the bridges to other apps' plugins): it gets a stand-in, as a "tv" item is
   asked for by its own id alone. Those of other types are cut as before: their episodes and their places in the library
   have ids too */
void sb_item_id(Item *it, const char *type, const char *id) {
  if (type && !strcmp(type, "tv"))
    addon_id_short(id, it->id, sizeof it->id);
  else
    copy_str(it->id, sizeof it->id, id);
}
/* a picture's address, or "" for what is none ("N/A", "null", "/poster.jpg"): the app's own choice then takes its place
 */
static const char *pic_addr(const cJSON *m, const char *key) {
  const char *u = js_str(m, key, "");
  const char *a = u + strspn(u, " \t\r\n"), *dot = strchr(a, '.'), *slash = strchr(a, '/');
  return strchr(a, ':') || !strncmp(a, "//", 2) || (dot && slash && a < dot && dot < slash) /* (a host, no "http://") */
             ? u
             : "";
}
/* a title whose picture its addon calls wide or square (posterShape) */
int sb_shape_crop(const Item *it, const char *shape) {
  return !it->video && !sb_is_channel(it) && shape && (!strcmp(shape, "landscape") || !strcmp(shape, "square"));
}
void sb_fill_item(Item *it, const cJSON *m, const char *type) {
  memset(it, 0, sizeof *it);
  copy_str(it->type, sizeof it->type, js_str(m, "type", type ? type : ""));
  sb_item_id(it, it->type, js_str(m, "id", js_str(m, "_id", "")));
  it->anime = lib_id_is_anime(it->type, it->id) || meta_is_anime(m);
  copy_str(it->name, sizeof it->name, js_str(m, "name", ""));
  copy_str(it->poster, sizeof it->poster, pic_addr(m, "poster"));
  copy_str(it->background, sizeof it->background, pic_addr(m, "background"));
  copy_str(it->logo, sizeof it->logo, pic_addr(m, "logo"));
  copy_str(it->description, sizeof it->description, js_str(m, "description", ""));
  const char *ml = js_str(m, "metaLine", NULL);
  it->video = vid_kind(it->type, it->id, js_str(m, "posterShape", NULL));
  it->crop = sb_shape_crop(it, js_str(m, "posterShape", NULL));
  if (it->video && !ml) {
    char pic[sizeof it->poster];
    vid_line(m, it->metaLine, sizeof it->metaLine);
    vid_picture(it->poster, pic, sizeof pic);
    copy_str(it->poster, sizeof it->poster, pic);
  } else if (ml)
    copy_str(it->metaLine, sizeof it->metaLine, ml);
  else
    sb_meta_line(m, it->metaLine, sizeof it->metaLine); /* the cached slim list keeps it ready-made */
}
void itemlist_free(ItemList *l) {
  if (l) {
    free(l->items);
    free(l);
  }
}
void itemlist_clear(ItemList *l) {
  if (l) {
    free(l->items);
    l->items = NULL;
    l->n = 0;
  }
} /* a list that lives in its owner */
/* the address before "/catalog/": what a Nuvio library row keeps as the title's addon. "" when it does not fit whole */
static void catalog_addon_base(const char *url, char *out, size_t cap) {
  const char *end = strstr(url, "/catalog/"), *q = strpbrk(url, "?#");
  out[0] = 0;
  if (!end || (q && q < end))
    return;
  const char *host = strstr(url, "://");
  if (!host || host > end)
    return;
  host += 3;
  const char *hostEnd = host + strcspn(host, "/"), *at = memchr(host, '@', (size_t)(hostEnd - host));
  const char *rest = at ? at + 1 : host; /* (a name and password in the address stay on this device) */
  int n = snprintf(out, cap, "%.*s%.*s", (int)(host - url), url, (int)(end - rest), rest);
  if (n < 0 || (size_t)n >= cap)
    out[0] = 0;
}
static ItemList *list_from_part(const cJSON *metas, const char *type, int from, int max, const char *addonBase) {
  ItemList *l = calloc(1, sizeof *l);
  if (!l)
    return NULL;
  int n = cJSON_GetArraySize(metas);
  l->total = n;
  n = n > from ? n - from : 0;
  if (n > max)
    n = max;
  l->items = calloc(n ? n : 1, sizeof(Item));
  if (!l->items)
    n = 0; /* no memory for the cards: an empty list, never a crash */
  const cJSON *m;
  cJSON_ArrayForEach(m, metas) {
    if (from > 0) {
      from--;
      continue;
    }
    if (l->n >= n)
      break;
    sb_fill_item(&l->items[l->n], m, type);
    copy_str(l->items[l->n].addonBaseUrl, sizeof l->items[l->n].addonBaseUrl, addonBase);
    if (l->items[l->n].id[0])
      l->n++;
  }
  return l;
}
static ItemList *list_from_metas(const cJSON *metas, const char *type, int max, const char *addonBase) {
  return list_from_part(metas, type, 0, max, addonBase);
}
typedef struct {
  char url[ADDON_URL_MAX + 256], type[16], key[ADDON_URL_MAX + 270], base[512];
  int n, nocache, noAnime, brief; /* brief: the kept copy holds far fewer than are wanted now */
  void (*cb)(ItemList *, int, void *);
  void *ud;
  char *cachedJson;
} CatReq;
/* A catalogue that had titles now answers with none. Many addons do so for a moment when their own source fails, so it
   is believed the second time, ten minutes later or more; until then the kept copy stays. n: the titles it has now */
static int cat_emptied(const char *url, int n) {
  char k[ADDON_URL_MAX + 270], cp[1200];
  size_t len;
  snprintf(k, sizeof k, "cae:%s", url);
  unsigned char *t = cache_read(k, 0, &len);
  int marked = t && *t == '1';
  free(t);
  if (n) {
    if (marked)
      cache_write(k, (const unsigned char *)"0", 1);
    return 0;
  }
  if (marked)
    return !cache_file(k, 600, cp, sizeof cp);
  cache_write(k, (const unsigned char *)"1", 1);
  return 0;
}
static void exclude_anime(ItemList *l) {
  int n = 0;
  for (int i = 0; i < l->n; i++)
    if (!l->items[i].anime)
      l->items[n++] = l->items[i];
  l->n = n;
}
static void cat_answer(const CatReq *r, ItemList *l, int cached) {
  if (!l) { /* no memory for the list: a fresh answer is reported as a failed one (list NULL), a kept copy is skipped */
    if (!cached)
      r->cb(NULL, 0, r->ud);
    return;
  }
  if (r->noAnime) {
    int n = l->n;
    exclude_anime(l);
    l->total -= n - l->n; /* (more than n: the answer had titles this list has no room for) */
  }
  r->cb(l, cached, r->ud);
}
static int says_one(const char *s, const char *const *w, int n) { /* w lower-case; whole words */
  for (int i = 0; i < n; i++) {
    size_t L = strlen(w[i]);
    for (const char *p = s; *p; p++)
      if (!strncasecmp(p, w[i], L) && !isalpha((unsigned char)p[L]) && (p == s || !isalpha((unsigned char)p[-1])))
        return 1;
  }
  return 0;
}
int sb_item_notice(const Item *it, int alone) {
  static const char *const ID[] = { "error", "unavailable", "notice", "placeholder", "failed" },
                           *NM[] = { "unavailable", "error", "failed", "api key", "not configured", "try again" };
  static const char *const TP[] = { "tt", "tmdb:", "tvdb:", "kitsu:", "mal:", "anilist:", "anidb:", "imdb" };
  if (it->video)
    return 0;
  if (says_one(it->id, ID, 5))
    return 1;
  for (int i = 0; i < 8; i++)
    if (!strncmp(it->id, TP[i], strlen(TP[i])) && (i || (it->id[2] >= '0' && it->id[2] <= '9')))
      return 0;
  return alone && says_one(it->name, NM, 6);
}
static int only_notices(const ItemList *l) {
  for (int i = 0; i < l->n; i++)
    if (!sb_item_notice(&l->items[i], l->n == 1))
      return 0;
  return l->n > 0;
}
/* A copy on disk is the answer while it is young enough: 12 h, or as long as the addon says it holds (a watchlist, what
   airs today), but never less than CAT_MIN, or Home would ask on every visit. No request until then */
#define CAT_HOLD 43200
#define CAT_MIN 900
static int cat_fresh(const char *key, const char *url) {
  char hk[ADDON_URL_MAX + 270], cp[1200];
  if (cache_file(key, CAT_MIN, cp, sizeof cp))
    return 1;
  snprintf(hk, sizeof hk, "cah:%s", url);
  size_t n;
  unsigned char *h = cache_read(hk, 0, &n);
  long age = h ? atol((const char *)h) : 0; /* (0: it did not say) */
  free(h);
  return cache_file(key, age <= 0 ? CAT_HOLD : age < CAT_MIN ? CAT_MIN : age, cp, sizeof cp);
}
static void on_catalog(int st, const unsigned char *b, size_t len, void *ud) {
  CatReq *r = ud;
  Uint32 tq0 = SDL_GetTicks();
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *metas = js_arr(j, "metas");
  if (metas && cJSON_GetArraySize(metas) && r->nocache) {
    ItemList *l = list_from_metas(metas, r->type, r->n, r->base); /* a search: no disk copy */
    r->cb(l, 0, r->ud); /* (NULL: no memory, the request still ends) */
  } else if (metas && cJSON_GetArraySize(metas)) {
    ItemList *l = list_from_metas(metas, r->type, r->n, r->base);
    if (!l) { /* no memory: the callback is told with a NULL list, so its row stops waiting */
      if (!r->cachedJson) /* (a kept copy that was delivered stays on screen) */
        r->cb(NULL, 0, r->ud);
      net_json_free(j);
      free(r->cachedJson);
      free(r);
      return;
    }
    if (only_notices(l)) { /* "Rate limit reached, try again": shown, never kept. The titles of a kept copy stay */
      fprintf(stderr, "[addon] a catalog of nothing but a notice, not kept: %s\n", l->items[0].name);
      if (r->cachedJson)
        itemlist_free(l);
      else
        cat_answer(r, l, 0);
      net_json_free(j);
      free(r->cachedJson);
      free(r);
      return;
    }
    Uint32 tq1 = SDL_GetTicks();
    /* the slim list is what is cached; a copy still fresh stays on screen (catalog_url asks for none then) */
    cJSON *slim = cJSON_CreateArray();
    int lost = 0; /* an id pushed out by the ones after it: the list is shown, not kept */
    for (int i = 0; i < l->n; i++) {
      Item *it = &l->items[i];
      cJSON *o = cJSON_CreateObject();
      lost |= addon_id_lost(it->id);
      char *longId = addon_id_full(it->id);
      cJSON_AddStringToObject(o, "id", longId ? longId : it->id);
      free(longId);
      cJSON_AddStringToObject(o, "type", it->type);
      cJSON_AddStringToObject(o, "name", it->name);
      cJSON_AddStringToObject(o, "poster", it->poster);
      cJSON_AddStringToObject(o, "background", it->background);
      cJSON_AddStringToObject(o, "logo", it->logo);
      cJSON_AddStringToObject(o, "description", it->description);
      cJSON_AddStringToObject(o, "metaLine", it->metaLine);
      if (!i && l->total > l->n) /* (how many there were) */
        cJSON_AddNumberToObject(o, "of", l->total);
      if (it->anime)
        cJSON_AddBoolToObject(o, "anime", 1);
      if (it->video || it->crop)
        cJSON_AddStringToObject(o, "posterShape", it->crop ? "landscape" : video_shape(it->video));
      cJSON_AddItemToArray(slim, o);
    }
    char *txt = cJSON_PrintUnformatted(slim);
    cJSON_Delete(slim);
    int same = r->cachedJson && !strcmp(r->cachedJson, txt);
    int fresh = r->cachedJson && !r->brief && cat_fresh(r->key, r->url);
    cat_emptied(r->url, l->n);
    if (!fresh && !lost)
      cache_write(r->key, (unsigned char *)txt, strlen(txt));
    {
      AddonCache h;
      addon_cache_hints(j, &h);
      if (h.maxAge < 0) { /* many addons say it in the header alone; that one may only shorten the 12 hours */
        h.maxAge = net_answer_age();
        if (h.maxAge > CAT_HOLD)
          h.maxAge = -1;
      }
      char hk[ADDON_URL_MAX + 270], v[24];
      snprintf(hk, sizeof hk, "cah:%s", r->url);
      int k = snprintf(v, sizeof v, "%ld", h.maxAge < 0 ? 0 : h.maxAge < CAT_MIN ? CAT_MIN : h.maxAge);
      cache_write(hk, (unsigned char *)v, (size_t)k);
    } /* how long the addon says it holds; 0: it does not say */
    Uint32 tq2 = SDL_GetTicks();
    if (!same && !fresh)
      cat_answer(r, l, 0);
    else
      itemlist_free(l);
    static int slowLog = -1;
    if (slowLog < 0)
      slowLog = getenv("SB_SLOWLOG") != NULL;
    if (slowLog)
      fprintf(stderr, "[cat] %d metas, %d kept: list %u ms, slim %u ms, page %u ms (%s)\n", cJSON_GetArraySize(metas),
              r->n, tq1 - tq0, tq2 - tq1, SDL_GetTicks() - tq2,
              same    ? "same"
              : fresh ? "fresh copy shown"
                      : "new");
    free(txt);
  } else if (!r->cachedJson || (metas && cat_emptied(r->url, 0))) {
    if (r->cachedJson)
      cache_write(r->key, (const unsigned char *)"[]", 2);
    ItemList *l = calloc(1, sizeof *l);
    if (l && !(l->items = calloc(1, sizeof(Item)))) {
      free(l);
      l = NULL;
    }
    if (l)
      l->total = metas ? 0 : -1;
    r->cb(l, 0, r->ud); /* (NULL: no memory) */
  } /* no answer at all: -1 */
  net_json_free(j);
  free(r->cachedJson);
  free(r);
}
/* a streaming service's row (core/services.c): its titles come from TMDB, not from an address */
typedef struct {
  char type[16];
  int noAnime, page;
  void (*cb)(ItemList *, int, void *);
  void *ud;
} ServiceReq;
static void on_service(const cJSON *metas, int counted, int more, void *ud) {
  ServiceReq *r = ud;
  if (r->page && !metas) { /* no answer: NULL, so that the row and the grid ask again, as for an addon */
    r->cb(NULL, -1, r->ud);
    free(r);
    return;
  }
  ItemList *l = list_from_metas(metas, r->type, SERVICES_PAGE, "");
  if (l) {
    l->total = metas ? counted : -1; /* (with those left out: the next page starts after them) */
    if (r->noAnime)
      exclude_anime(l);
  }
  r->cb(l, r->page ? more : 0, r->ud);
  free(r);
}
static void service_rows(const char *url, const char *type, int noAnime, int page, void (*cb)(ItemList *, int, void *),
                         void *ud) {
  ServiceReq *r = calloc(1, sizeof *r);
  if (!r) {
    cb(NULL, page ? -1 : 0, ud);
    return;
  }
  copy_str(r->type, sizeof r->type, type);
  r->noAnime = noAnime;
  r->page = page;
  r->cb = cb;
  r->ud = ud;
  services_catalog(url, on_service, r);
}
static void catalog_url(const char *url, const char *type, int n, int noAnime, void (*cb)(ItemList *, int, void *),
                        void *ud) {
  if (services_is(url)) {
    service_rows(url, type, noAnime, 0, cb, ud);
    return;
  }
  if (iptv_is_def(url)) { /* a Live TV row of a playlist the viewer added: its channels are here, not on a server */
    iptv_catalog(url, 0, n, 1, cb, ud);
    return;
  }
  CatReq *r = calloc(1, sizeof *r);
  if (!r) {
    cb(NULL, 0, ud); /* no memory: the callback is told with a NULL list */
    return;
  }
  copy_str(r->url, sizeof r->url, url);
  catalog_addon_base(url, r->base, sizeof r->base);
  copy_str(r->type, sizeof r->type, type);
  /* Older slim lists lack anime metadata. Keep Home's cache and build a separate typed copy as needed. */
  /* ("catv": channels, whose long ids older copies have cut) */
  snprintf(r->key, sizeof r->key, "%s:%s", noAnime ? "cat2" : !strcmp(r->type, "tv") ? "catv" : "cat", url);
  r->n = n;
  r->noAnime = noAnime;
  r->cb = cb;
  r->ud = ud;
  size_t cl;
  unsigned char *t = cache_read(r->key, 0, &cl);
  if (t) {
    cJSON *c = cJSON_Parse((const char *)t);
    if (cJSON_IsArray(c) && cJSON_GetArraySize(c)) {
      ItemList *kept = list_from_metas(c, type, n, r->base);
      if (kept && only_notices(kept)) { /* (kept by an older version) */
        itemlist_free(kept);
        free(t);
      } else if (kept) {
        int of = (int)js_num(cJSON_GetArrayItem(c, 0), "of", 0), has = cJSON_GetArraySize(c);
        if (of > kept->total)
          kept->total = of;
        r->brief = of > has && has * 2 < n;
        r->cachedJson = (char *)t;
        cat_answer(r, kept, 1);
      } else /* no memory for the kept copy: the request goes out as if there were none */
        free(t);
    } else
      free(t);
    cJSON_Delete(c);
  }
  /* a fresh copy is the answer: no request (on_catalog would neither show nor keep a newer one) */
  if (r->cachedJson && !r->brief && cat_fresh(r->key, url)) {
    free(r->cachedJson);
    free(r);
    return;
  }
  net_get(url, on_catalog, r);
}
void sb_catalog_url(const char *url, const char *type, int n, void (*cb)(ItemList *, int, void *), void *ud) {
  catalog_url(url, type, n, 0, cb, ud);
}
void sb_catalog_url_no_anime(const char *url, const char *type, int n, void (*cb)(ItemList *, int, void *), void *ud) {
  catalog_url(url, type, n, 1, cb, ud);
}
/* a search's catalog: no disk copy read or written (one-off queries; Search keeps its own in memory), asked on the
   quick lane or (bg) the previews' lane, which sits idle while Search is up; 10 s at most. The request's id, for
   net_cancel */
unsigned sb_search_catalog(const char *url, const char *type, int n, int bg, void (*cb)(ItemList *, int, void *),
                           void *ud) {
  if (services_is(url)) {
    service_rows(url, type, 0, 0, cb, ud);
    return 0;
  }
  CatReq *r = calloc(1, sizeof *r);
  if (!r) {
    cb(NULL, 0, ud); /* no memory: the callback is told with a NULL list */
    return 0;
  }
  copy_str(r->url, sizeof r->url, url);
  catalog_addon_base(url, r->base, sizeof r->base);
  copy_str(r->type, sizeof r->type, type);
  r->n = n;
  r->nocache = 1;
  r->cb = cb;
  r->ud = ud;
  /* a video addon looks each search up on the site: 3-15 s; a whole catalogue (See All) has the time its row has */
  int ms = vid_type(type) || n >= 1000 ? 25000 : 10000;
  return bg ? net_get_bg(url, ms, on_catalog, r) : net_get_timeout(url, ms, on_catalog, r);
}
void sb_catalog(const CatalogDef *d, void (*cb)(ItemList *, int, void *), void *ud) {
  catalog_url(d->url, d->type, 16, d->noAnime, cb, ud);
}
/* a further page: the extra the catalog is shown with, and skip */
typedef struct {
  char type[16], base[512];
  int noAnime, from;
  void (*cb)(ItemList *, int, void *);
  void *ud;
} PageReq;
static void on_page(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len;
  PageReq *r = ud;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *metas = js_arr(j, "metas");
  const cJSON *hm = cJSON_GetObjectItemCaseSensitive(j, "hasMore");
  int more = cJSON_IsBool(hm) ? cJSON_IsTrue(hm) : -1;
  if (st == 200 && !j)
    fprintf(stderr, "[addon] a catalog page that is not JSON\n");
  /* (a login page of the network, a page cut short: no answer, and asked again; never the end of the list) */
  ItemList *l = j || st == 404 ? list_from_part(metas, r->type, r->from, SB_PAGE_ITEMS, r->base) : NULL;
  if (l && r->noAnime)
    exclude_anime(l);
  r->cb(l, more, r->ud);
  net_json_free(j);
  free(r);
}
void sb_catalog_page(const CatalogDef *d, int skip, void (*cb)(ItemList *, int, void *), void *ud) {
  sb_catalog_part(d, skip, 0, cb, ud);
}
void sb_catalog_part(const CatalogDef *d, int skip, int from, void (*cb)(ItemList *, int, void *), void *ud) {
  if (iptv_is_def(d->path)) {
    iptv_catalog(d->path, skip, 100, 0, cb, ud);
    return;
  }
  char ex[260], sk[16], t[280], url[ADDON_URL_MAX + 300];
  copy_str(ex, sizeof ex, d->extra);
  snprintf(sk, sizeof sk, "%d", skip);
  addon_extra_add(ex, sizeof ex, "skip", sk);
  snprintf(t, sizeof t, "/%s.json", ex);
  if (skip || d->skip)
    addon_join(url, sizeof url, d->path, t);
  else
    copy_str(url, sizeof url, d->url);
  if (services_is(url)) {
    service_rows(url, d->type, d->noAnime, 1, cb, ud);
    return;
  }
  PageReq *r = calloc(1, sizeof *r);
  if (!r) {
    cb(NULL, -1, ud);
    return;
  }
  copy_str(r->type, sizeof r->type, d->type);
  catalog_addon_base(url, r->base, sizeof r->base);
  r->noAnime = d->noAnime;
  r->from = from;
  r->cb = cb;
  r->ud = ud;
  net_get(url, on_page, r);
}
/* the video catalogues that take a search, in addon order */
static int video_search_defs(const char *q, CatalogDef *out, int max) {
  static const char *const SN[1] = { "search" };
  const cJSON *ad, *cat;
  int n = 0;
  cJSON_ArrayForEach(ad, sb_addons()) {
    const cJSON *mf = js_obj(ad, "manifest");
    if (!sb_addon_on(ad))
      continue;
    cJSON_ArrayForEach(cat, js_arr(mf, "catalogs")) {
      char ex[300] = "";
      if (n >= max || !*js_str(cat, "id", "") || !vid_catalogue(mf, cat) || !addon_cat_accepts(cat, SN, 1))
        continue;
      addon_extra_add(ex, sizeof ex, "search", q);
      cat_def(&out[n++], ad, js_str(cat, "type", ""), js_str(cat, "id", ""), ex, 0, js_str(cat, "name", ""));
    }
  }
  return n;
}
static int cat_searches(const cJSON *cat, int live) { /* it takes a search and needs nothing else */
  static const char *const SN[1] = { "search" };
  const char *type = js_str(cat, "type", NULL);
  return type && js_str(cat, "id", NULL) && (!live || sb_type_channel(type)) && addon_cat_accepts(cat, SN, 1);
}
/* ---- where Search looks: IMDb and the addons whose catalogues take a search, each switched off by "seOn_<addon>" ----
 */
#define SEARCH_IMDB "#imdb"
static int search_ticked(const char *key) {
  return addon_switched_on("seOn_", key);
}
static int search_addon_ticked(const cJSON *ad) {
  char k[OWN_KEY_MAX];
  addon_hash_key(ad, k, sizeof k);
  return search_ticked(k);
}
static int addon_searches(const cJSON *ad, int live) {
  const cJSON *cat;
  if (sb_addon_on(ad))
    cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs"))
      if (cat_searches(cat, live))
        return 1;
  return 0;
}
/* none of those left is ticked (the one chosen was removed or switched off): all of them are asked, never none */
static int search_choice(int live) {
  const cJSON *ad;
  if (!live && search_ticked(SEARCH_IMDB))
    return 1;
  cJSON_ArrayForEach(ad, sb_addons())
    if (addon_searches(ad, live) && search_addon_ticked(ad))
      return 1;
  return 0;
}
int sb_search_imdb(void) {
  return search_ticked(SEARCH_IMDB) || !search_choice(0);
}
int sb_search_from(SearchFrom *out, int max) {
  const cJSON *ad;
  int n = 0, choice = search_choice(0);
  if (max < 1)
    return 0;
  copy_str(out[n].key, sizeof out[n].key, SEARCH_IMDB);
  copy_str(out[n].name, sizeof out[n].name, "IMDb");
  out[n++].on = sb_search_imdb();
  cJSON_ArrayForEach(ad, sb_addons()) {
    const char *nm = js_str(js_obj(ad, "manifest"), "name", "");
    if (n >= max || !*nm || !addon_searches(ad, 0))
      continue;
    char k[OWN_KEY_MAX];
    addon_switch_key(ad, "seOn_", k, sizeof k);
    int seen = 0;
    for (int i = 0; i < n && !seen; i++)
      seen = !strcmp(out[i].key, k);
    if (seen)
      continue;
    copy_str(out[n].key, sizeof out[n].key, k);
    sb_addon_label(ad, out[n].name, sizeof out[n].name);
    out[n++].on = !choice || search_ticked(k);
  }
  return n;
}
int sb_search_from_set(const SearchFrom *l, int n, int i, int on) {
  int left = 0;
  for (int j = 0; j < n; j++)
    left += j == i ? on : l[j].on;
  if (!left)
    return 0;
  for (int j = 0; j < n; j++) {
    char k[OWN_KEY_MAX + 8];
    snprintf(k, sizeof k, "seOn_%s", l[j].key);
    if (search_ticked(l[j].key) != (j == i ? on : l[j].on))
      store_set(k, (j == i ? on : l[j].on) ? "true" : "false");
  }
  return 1;
}
/* every catalog that takes a search, in addon order; live: only Live TV's (its channels); chosen: only those of the
   addons ticked for Search */
static int search_defs(const char *q, CatalogDef *out, int max, int live, int chosen) {
  int n = 0;
  cJSON *a = sb_addons();
  const cJSON *ad;
  if (live == SEARCH_VIDEOS)
    return video_search_defs(q, out, max);
  if (!a)
    return 0;
  chosen = chosen && search_choice(live);
  cJSON_ArrayForEach(ad, a) {
    if (!sb_addon_on(ad) || (chosen && !search_addon_ticked(ad)))
      continue;
    const cJSON *cats = js_arr(js_obj(ad, "manifest"), "catalogs"), *cat;
    char base[ADDON_URL_MAX];
    addon_base(ad, base, sizeof base);
    if (cats)
      cJSON_ArrayForEach(cat, cats) {
        const char *ctype = js_str(cat, "type", NULL), *cid = js_str(cat, "id", NULL);
        if (n >= max || !cat_searches(cat, live))
          continue;
        char path[ADDON_URL_MAX], te[96], ie[300], t[420], ex[300] = "";
        addon_urlenc(ctype, te, sizeof te);
        addon_urlenc(cid, ie, sizeof ie);
        snprintf(t, sizeof t, "/catalog/%s/%s", te, ie);
        addon_join(path, sizeof path, base, t);
        addon_extra_add(ex, sizeof ex, "search", q);
        def_set(&out[n++], js_str(cat, "name", ""), ctype, path, ex, 0, "");
        out[n - 1].video = vid_catalogue(js_obj(ad, "manifest"), cat);
        if (live && out[n - 1].video && sb_videos_tab())
          n--; /* (the Videos tab's) */
      }
  }
  return n;
}
int sb_search_defs_type(const char *q, CatalogDef *out, int max, int live) {
  return search_defs(q, out, max, live, 0);
}
int sb_search_defs_chosen(const char *q, CatalogDef *out, int max, int live) {
  return search_defs(q, out, max, live, 1);
}
/* some installed Live TV catalogue takes a search (kept until the addons change) */
int sb_live_search_available(void) {
  static unsigned seen;
  static int available;
  if (store_changed(&seen)) {
    CatalogDef d[1];
    available = sb_search_defs_type("a", d, 1, SEARCH_LIVE) > 0;
  }
  return available;
}
int sb_video_search_available(void) {
  static unsigned seen;
  static int available;
  if (store_changed(&seen)) {
    CatalogDef d[1];
    available = sb_videos_tab() && sb_search_defs_type("a", d, 1, SEARCH_VIDEOS) > 0;
  }
  return available;
}

/* ---- pictures ------------------------------------------------------------------------------ */
/* The picture sizes asked for: the big ones where the device can afford them. A desktop always (its screen is bigger
   and finer than a TV's share of it); a webOS TV with the memory the Home billboard asks for (board.c bill_hi: over 2.5
   GB). The pictures are decoded at the size they are drawn whatever the source's, so this costs the network, the disk
   cache and a little decoding time, not the picture memory. Any other TV keeps the small sizes. */
int sb_img_hiq(void) {
#if SB_IMG_HIQ
  return 1;
#elif SB_WEBOS
  static int v = -1;
  if (v < 0)
    v = plat_mem_total_mb() > 2560;
  return v;
#else
  return 0;
#endif
}
const char *sb_poster_of(const Item *it, char *buf, size_t cap) {
  if (it->poster[0]) {
    copy_str(buf, cap, it->poster);
    if (sb_img_hiq()) { /* the big size: 780 px of metahub's, TMDB's 500 */
      if (find_in(buf, "images.metahub.space/poster/")) {
        replace_in(buf, cap, "/poster/small/", "/poster/large/");
        replace_in(buf, cap, "/poster/medium/", "/poster/large/");
      } else if (find_in(buf, "image.tmdb.org/t/p/")) {
        const char *k[] = { "/t/p/w92/", "/t/p/w154/", "/t/p/w185/", "/t/p/w342/", "/t/p/w780/", "/t/p/original/" };
        for (int i = 0; i < 6; i++)
          replace_in(buf, cap, k[i], "/t/p/w500/");
      }
    } else if (find_in(buf, "images.metahub.space/poster/")) {
      replace_in(buf, cap, "/poster/small/", "/poster/medium/");
      replace_in(buf, cap, "/poster/large/", "/poster/medium/"); /* small is WebP; medium is JPEG */
    } else if (find_in(buf, "image.tmdb.org/t/p/")) {
      const char *k[] = { "/t/p/w500/", "/t/p/w780/", "/t/p/w1280/", "/t/p/original/" };
      for (int i = 0; i < 4; i++)
        replace_in(buf, cap, k[i], "/t/p/w342/");
    }
    return buf;
  }
  if (sb_is_imdb(it->id)) {
    snprintf(buf, cap, "https://images.metahub.space/poster/medium/%s/img", it->id);
    return buf;
  }
  if (sb_is_channel(it) && it->logo[0]) {
    copy_str(buf, cap, it->logo); /* a channel with no poster: its logo is the picture it has */
    return buf;
  }
  buf[0] = 0;
  return buf;
}
static const char *bg_of(const Item *it, char *buf, size_t cap) {
  if (it->background[0])
    copy_str(buf, cap, it->background);
  else if (sb_is_imdb(it->id))
    snprintf(buf, cap, "https://images.metahub.space/background/medium/%s/img", it->id);
  else
    copy_str(buf, cap, it->poster);
  return buf;
}
int sb_type_channel(const char *type) {
  return type && (!strcmp(type, "tv") || !strcmp(type, "channel"));
}
int sb_live_play(const char *type, const char *id, const char *vid) {
  if (vid_id(id) || vid_id(vid))
    return 0; /* a video of its own, whatever type its addon gives it */
  return type && (!strcmp(type, "tv") || !strcmp(type, "radio") ||
                  (!strcmp(type, "channel") && (!vid || !*vid || (id && !strcmp(vid, id)))));
}
int sb_is_channel(const Item *it) {
  return it && (it->video ? it->video == VID_CHANNEL : sb_type_channel(it->type));
}
const char *sb_bg_small(const Item *it, char *buf, size_t cap) {
  if (sb_is_channel(it)) { /* a channel has no wide picture: its card is the logo on a plate */
    buf[0] = 0;
    return buf;
  }
  bg_of(it, buf, cap);
  /* the big size: the cards (Continue Watching, rows of stills) are 350 px wide and more on a fine screen: the 1280 px
     picture of live.metahub (a tenth of a megabyte) and TMDB's 780 */
  if (sb_img_hiq()) {
    if (find_in(buf, "images.metahub.space/background/")) {
      const char *k[] = { "/background/small/", "/background/large/", "/background/medium/" };
      for (int i = 0; i < 3; i++)
        replace_in(buf, cap, k[i], "/background/medium/");
      replace_in(buf, cap, "//images.metahub.space/background/medium/", "//live.metahub.space/background/medium/");
    } else if (find_in(buf, "image.tmdb.org/t/p/")) {
      const char *k[] = { "/t/p/w300/", "/t/p/w500/", "/t/p/w1280/", "/t/p/original/" };
      for (int i = 0; i < 4; i++)
        replace_in(buf, cap, k[i], "/t/p/w780/");
    }
  } else if (find_in(buf, "images.metahub.space/background/")) {
    const char *k[] = { "/background/medium/", "/background/large/" };
    for (int i = 0; i < 2; i++)
      replace_in(buf, cap, k[i], "/background/small/");
  } else if (find_in(buf, "image.tmdb.org/t/p/")) {
    const char *k[] = { "/t/p/w500/", "/t/p/w780/", "/t/p/w1280/", "/t/p/original/" };
    for (int i = 0; i < 4; i++)
      replace_in(buf, cap, k[i], "/t/p/w300/");
  }
  return buf;
}
const char *sb_bg_mid(const Item *it, char *buf, size_t cap) {
  bg_of(it, buf, cap);
  if (find_in(buf, "images.metahub.space/background/")) {
    const char *k[] = { "/background/small/", "/background/large/" };
    for (int i = 0; i < 2; i++)
      replace_in(buf, cap, k[i], "/background/medium/");
    replace_in(buf, cap, "//images.metahub.space/background/medium/", "//live.metahub.space/background/medium/");
    /* (images.metahub's "medium" is 1920x1080 at about 1 MB; live.metahub's is 1280x720 at about 120 KB, the size of
       TMDB's w1280. Every card's sharp picture was a 1 MB download and a full-HD decode on the TV) */
  } else if (find_in(buf, "image.tmdb.org/t/p/"))
    replace_in(buf, cap, "/t/p/original/", "/t/p/w1280/");
  return buf;
}
/* a card open wide (800 px): TMDB's 780 px picture, a third of the pixels of 1280 to fetch and decode */
const char *sb_bg_card(const Item *it, char *buf, size_t cap) {
  if (sb_is_channel(it)) { /* a channel has no wide picture: its card is the logo on a plate */
    buf[0] = 0;
    return buf;
  }
  sb_bg_mid(it, buf, cap);
  if (find_in(buf, "image.tmdb.org/t/p/"))
    replace_in(buf, cap, "/t/p/w1280/", "/t/p/w780/");
  return buf;
}
const char *sb_bg_large(const Item *it, char *buf, size_t cap) {
  bg_of(it, buf, cap);
  if (find_in(buf, "images.metahub.space/background/")) {
    const char *k[] = { "/background/small/", "/background/medium/" };
    for (int i = 0; i < 2; i++)
      replace_in(buf, cap, k[i], "/background/large/");
  } else if (find_in(buf, "image.tmdb.org/t/p/")) {
    const char *k[] = { "/t/p/w300/", "/t/p/w500/", "/t/p/w780/", "/t/p/w1280/" };
    for (int i = 0; i < 4; i++)
      replace_in(buf, cap, k[i], "/t/p/original/");
  }
  return buf;
}
const char *sb_logo_of(const Item *it, char *buf, size_t cap) {
  if (it->logo[0]) {
    copy_str(buf, cap, it->logo);
    if (find_in(buf, "image.tmdb.org/t/p/"))
      replace_in(buf, cap, "/t/p/original/", "/t/p/w500/"); /* (an addon's TMDB logo at "original" can be a 4000 px
                                                                PNG of 8-12 MB; a logo is drawn at most 520 px wide) */
  } else if (sb_is_imdb(it->id))
    snprintf(buf, cap, "https://images.metahub.space/logo/medium/%s/img", it->id);
  else
    buf[0] = 0;
  return buf;
}
/* "2h 10min", "130 min", "1 h 5 m" (a year or a year span is not a count of minutes) */
static int unit_at(const char *q, char u, const char *longs[]) {
  if (*q != u)
    return 0;
  q++;
  for (int i = 0; longs[i]; i++) {
    size_t n = strlen(longs[i]);
    if (!strncmp(q, longs[i], n)) {
      q += n;
      break;
    }
  }
  return !(*q >= 'a' && *q <= 'z');
}
int sb_runtime_min(const char *s) {
  if (!s)
    return 0;
  char buf[128];
  copy_str(buf, sizeof buf, s);
  for (char *q = buf; *q; q++)
    if (*q >= 'A' && *q <= 'Z')
      *q += 32;
  /* blank out "2019 - 2021" / "2019-" */
  for (char *q = buf; *q; q++) {
    int i = 0;
    while (q[i] >= '0' && q[i] <= '9')
      i++;
    if (i == 4 && (q == buf || !(q[-1] >= '0' && q[-1] <= '9'))) {
      char *e = q + 4;
      while (*e == ' ')
        e++;
      if (*e == '-' || !strncmp(e, "\xe2\x80\x93", 3)) {
        e += *e == '-' ? 1 : 3;
        while (*e == ' ')
          e++;
        int j = 0;
        while (e[j] >= '0' && e[j] <= '9')
          j++;
        if (j == 4)
          e += 4;
        memset(q, ' ', e - q);
        q = e - 1;
      }
    }
  }
  static const char *HL[] = { "ours", "our", "rs", "r", NULL }, *ML[] = { "inutes", "inute", "ins", "in", NULL };
  int h = -1, m = -1;
  for (const char *q = buf; *q; q++) {
    if (!(*q >= '0' && *q <= '9') || (q > buf && q[-1] >= '0' && q[-1] <= '9'))
      continue;
    int v = 0;
    const char *e = q;
    for (; *e >= '0' && *e <= '9'; e++)
      if (v < 100000)
        v = v * 10 + (*e - '0'); /* (bounded: an addon's "40000000 h" must not overflow the minutes) */
    while (*e == ' ')
      e++;
    if (h < 0 && unit_at(e, 'h', HL))
      h = v;
    else if (m < 0 && unit_at(e, 'm', ML))
      m = v;
  }
  if (h < 0 && m < 0)
    return 0;
  return (h > 0 ? h * 60 : 0) + (m > 0 ? m : 0);
}
void sb_fmt_runtime(int mn, char *out, size_t cap) {
  if (mn <= 0) {
    out[0] = 0;
    return;
  }
  char h[8], m[8];
  snprintf(h, sizeof h, "%d", mn / 60);
  snprintf(m, sizeof m, "%d", mn % 60);
  if (mn / 60)
    copy_str(out, cap, mn % 60 ? T2("{h}h {m}min", "h", h, "m", m) : T1("{h}h", "h", h));
  else
    copy_str(out, cap, T1("{m}min", "m", m));
}

void sb_fmt_date(const char *r, char *out, size_t cap) {
  out[0] = 0;
  if (strlen(r) < 10 || !strncmp(r, "1970-01-01", 10)) /* (the zero date: an addon that does not know it) */
    return;
  int y, m, d;
  if (sscanf(r, "%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12)
    return;
  static const char *M[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
  char ds[8], ys[8];
  snprintf(ds, sizeof ds, "%d", d);
  snprintf(ys, sizeof ys, "%d", y);
  char mon[32];
  snprintf(mon, sizeof mon, "%s", T(M[m - 1]));
  const char *t = T2("{mon} {d}, {y}", "mon", mon, "d", ds);
  char tmp[64];
  snprintf(tmp, sizeof tmp, "%s", t);
  /* T2 fills two: the year by hand */
  char *yp = strstr(tmp, "{y}");
  if (yp) {
    *yp = 0;
    snprintf(out, cap, "%s%s%s", tmp, ys, yp + 3);
  } else
    snprintf(out, cap, "%s", tmp);
}

/* ---- metadata cache ------------------------------------------------------------------------ */
typedef struct {
  char key[96];
  cJSON *meta;
  unsigned use, rev;
  double at; /* app_now() when the list came, less its age on disk when it came from there */
} MetaEnt;
static MetaEnt metaMem[40];
static unsigned metaUse, metaVer = 1; /* metaVer: bumps whenever an entry comes or goes */
static int meta_slot(const char *type, const char *id) {
  char k[96];
  snprintf(k, sizeof k, "%s_%s", type, id);
  for (int i = 0; i < 40; i++)
    if (metaMem[i].meta && !strcmp(metaMem[i].key, k)) {
      metaMem[i].use = ++metaUse;
      return i;
    }
  return -1;
}
cJSON *sb_meta_cached(const char *type, const char *id) {
  if (iptv_is_id(id) && !iptv_allowed(id))
    return NULL;
  int i = meta_slot(type, id);
  if (i >= 0 && iptv_is_id(id) && (unsigned)js_num(metaMem[i].meta, "_iptvRev", 0) != iptv_meta_rev())
    return NULL;
  return i >= 0 ? metaMem[i].meta : NULL;
}
static unsigned meta_rev(const char *type, const char *id) {
  int i = meta_slot(type, id);
  return i >= 0 ? metaMem[i].rev : 0;
}
#define META_REFRESH_S (6 * 3600) /* a list in memory older than this is asked for again by Up next */
static double meta_age(const char *type, const char *id) {
  int i = meta_slot(type, id);
  return i >= 0 ? app_now() - metaMem[i].at : 0;
}
static void lib_meta_enrich(const char *type, const char *id, const cJSON *m);
/* ---- one title under two catalogues' ids ----
   A film saved from a TMDB catalogue (tmdb:123) and from an IMDb one (tt123) is one title to the viewer. Which IMDb title
   a saved title's own id stands for is kept ("idAliases") as its details arrive: used to list it once on this device,
   the library itself keeps every id as it is. Not for the anime catalogues' ids: they have one per season, and all the
   seasons name the same IMDb title. */
#define ID_ALIAS_MAX 4000
/* the same by a hash of type_id, so that a list of thousands never walks them: at[].imdb is a copy ("" the title's
   details name no IMDb title), nothing here points into the store. Read again when aliasGen moves (another account) */
static struct {
  struct {
    unsigned long long key; /* 0: free */
    char imdb[16];
  } *at;
  int n;
  unsigned gen;
} aliasIx;
#define ALIAS_CAP 16384u
static unsigned aliasGen = 1;
static int aliasNew, aliasTwin; /* learned since the lists were last told (lib_answers_tick), one of them a twin */
static Uint32 aliasNewT;
static unsigned long long alias_key(const char *type, const char *sep, const char *id) {
  unsigned long long h = 1469598103934665603ULL;
  const char *part[3] = { type, sep, id };
  for (int i = 0; i < 3; i++)
    for (const char *p = part[i]; *p; p++)
      h = (h ^ (unsigned char)*p) * 1099511628211ULL;
  return h ? h : 1;
}
static int alias_slot(unsigned long long key) { /* its place, or the free one for it */
  unsigned i = (unsigned)(key ^ key >> 32) & (ALIAS_CAP - 1);
  while (aliasIx.at[i].key && aliasIx.at[i].key != key)
    i = (i + 1) & (ALIAS_CAP - 1);
  return (int)i;
}
static void alias_put(unsigned long long key, const char *imdb) {
  int i = alias_slot(key);
  if (!aliasIx.at[i].key) {
    if (aliasIx.n >= (int)ALIAS_CAP / 2)
      return;
    aliasIx.n++;
  }
  aliasIx.at[i].key = key;
  copy_str(aliasIx.at[i].imdb, sizeof aliasIx.at[i].imdb, imdb);
}
static int alias_ready(void) {
  if (aliasIx.at && aliasIx.gen == aliasGen)
    return 1;
  if (!aliasIx.at && !(aliasIx.at = malloc(ALIAS_CAP * sizeof *aliasIx.at)))
    return 0;
  memset(aliasIx.at, 0, ALIAS_CAP * sizeof *aliasIx.at);
  aliasIx.n = 0;
  aliasIx.gen = aliasGen;
  const cJSON *e;
  cJSON_ArrayForEach(e, store_node("idAliases"))
    if (e->string && cJSON_IsString(e))
      alias_put(alias_key(e->string, "", ""), e->valuestring);
  return 1;
}
static const char *alias_of(const char *type, const char *id) { /* NULL: not known yet; "": it has none */
  if (!alias_ready())
    return NULL;
  int i = alias_slot(alias_key(type, "_", id));
  return aliasIx.at[i].key ? aliasIx.at[i].imdb : NULL;
}
const char *lib_id_alias(const char *type, const char *id) {
  const char *a = alias_of(type, id);
  return a && *a ? a : NULL;
}
static int imdb_id_ok(const char *id) {
  return !strncmp(id, "tt", 2) && id[2] && strspn(id + 2, "0123456789") == strlen(id + 2);
}
static const char *meta_imdb_id(const cJSON *meta) {
  const char *id = js_str(meta, "id", "");
  if (!imdb_id_ok(id))
    id = js_str(meta, "imdb_id", "");
  return imdb_id_ok(id) ? id : NULL;
}
static int id_per_season(const char *id) {
  return !strncmp(id, "kitsu:", 6) || !strncmp(id, "mal:", 4) || !strncmp(id, "anilist:", 8) ||
         !strncmp(id, "anidb:", 6);
}
static int id_wants_alias(const char *id) {
  return id[0] && !imdb_id_ok(id) && !id_per_season(id);
}
static void id_alias_record(const char *type, const char *id, const cJSON *meta) {
  if (!id_wants_alias(id) || !lib_get(id))
    return;
  const char *imdb = meta_imdb_id(meta), *was = alias_of(type, id);
  if (!imdb || strlen(imdb) >= sizeof aliasIx.at->imdb)
    imdb = ""; /* kept too: it is not asked for again */
  if (!aliasIx.at || (was && (!*imdb || !strcmp(was, imdb))))
    return;
  cJSON *aliases = store_branch("idAliases", 0);
  if (!aliases)
    return;
  char key[96];
  snprintf(key, sizeof key, "%s_%s", type, id);
  if (was)
    cJSON_DeleteItemFromObjectCaseSensitive(aliases, key);
  else if (aliasIx.n >= ID_ALIAS_MAX) { /* full: those of titles no longer in the library go; none: this one is left out */
    int gone = 0;
    for (cJSON *e = aliases->child, *next; e; e = next) {
      const char *own = e->string ? strchr(e->string, '_') : NULL;
      next = e->next;
      if (!own || !lib_get(own + 1)) {
        cJSON_Delete(cJSON_DetachItemViaPointer(aliases, e));
        gone++;
      }
    }
    aliasGen++;
    if (!gone || !alias_ready())
      return;
  }
  if (cJSON_AddStringToObject(aliases, key, imdb)) {
    alias_put(alias_key(type, "_", id), imdb);
    store_touch_lazy();
    if (*imdb) {
      if (!aliasNew)
        aliasNewT = SDL_GetTicks();
      aliasNew = 1; /* (the lists hear of them all together: one at a time, each made every list again) */
      aliasTwin |= lib_get(imdb) != NULL;
    }
  }
}
struct LibGroups {
  int cap, n;
  struct {
    char *key;
    int group;
  } at[];
};
LibGroups *lib_groups_new(int titles) {
  int cap = 16;
  while (cap < titles * 2)
    cap *= 2;
  LibGroups *g = calloc(1, sizeof *g + (size_t)cap * sizeof g->at[0]);
  if (g)
    g->cap = cap;
  return g;
}
int lib_group(LibGroups *g, const char *type, const char *id) {
  if (!g || !id[0] || g->n >= g->cap - 1)
    return -1;
  char key[96];
  const char *imdb = id_wants_alias(id) ? alias_of(type, id) : NULL;
  snprintf(key, sizeof key, "%s_%s", type, imdb && *imdb ? imdb : id);
  unsigned h = 2166136261u;
  for (const char *p = key; *p; p++)
    h = (h ^ (unsigned char)*p) * 16777619u;
  int i = (int)(h & (unsigned)(g->cap - 1));
  for (; g->at[i].key; i = (i + 1) & (g->cap - 1))
    if (!strcmp(g->at[i].key, key))
      return g->at[i].group;
  if (!(g->at[i].key = strdup(key)))
    return -1;
  return g->at[i].group = g->n++;
}
void lib_groups_free(LibGroups *g) {
  for (int i = 0; g && i < g->cap; i++)
    free(g->at[i].key);
  free(g);
}
static void series_answer_keep(const char *id, const cJSON *m, double age);
static void meta_put(const char *k, cJSON *m, double age) {
  vid_tidy(m);
  metaVer++;
  audiolang_alias(js_str(m, "id", ""), js_str(m, "imdb_id", "")); /* (Force original language for a Kitsu or MAL id) */
  int slot = 0, same = -1;
  unsigned old = 0xffffffffu;
  for (int i = 0; i < 40; i++) {
    if (metaMem[i].meta && !strcmp(metaMem[i].key, k)) {
      same = i;
      break;
    }
  }
  for (int i = 0; same < 0 && i < 40; i++) {
    if (!metaMem[i].meta) {
      slot = i;
      break;
    }
    if (metaMem[i].use < old) {
      old = metaMem[i].use;
      slot = i;
    }
  }
  if (same >= 0)
    slot = same;
  if (metaMem[slot].meta)
    cJSON_Delete(metaMem[slot].meta);
  copy_str(metaMem[slot].key, sizeof metaMem[slot].key, k);
  metaMem[slot].meta = m;
  metaMem[slot].use = ++metaUse;
  metaMem[slot].rev = metaVer;
  metaMem[slot].at = app_now() - age;
  if (!strncmp(k, "series_", 7)) {
    lib_meta_enrich("series", k + 7, m);
    id_alias_record("series", k + 7, m);
    series_answer_keep(k + 7, m, age);
  } else if (!strncmp(k, "movie_", 6)) {
    lib_meta_enrich("movie", k + 6, m);
    id_alias_record("movie", k + 6, m);
  }
}
/* ---- who gives a title's details ----
   The addons that describe it, in their order (as the official core picks them), and Cinemeta last for an IMDb id when
   it is not among them. With "Details from my addons first" ("addonMeta", Settings > Addons) Cinemeta, in English,
   comes after the others wherever it is installed. What was kept in memory or on disk came from the addons of its time:
   when they change, it is asked again */
static unsigned metaGen = 1; /* moves then: an answer still out for the old ones is not kept */
static int meta_own_first(void) {
  return !strcmp(store_get("addonMeta", "false"), "true");
}
static unsigned long long str_hash(const char *s);
static void meta_sig(char *out, size_t cap) { /* the addons' bases that give details, in order, as one number */
  unsigned long long h = meta_own_first() ? 7 : 0;
  const cJSON *ad;
  char b[ADDON_URL_MAX];
  cJSON_ArrayForEach(ad, sb_addons())
    if (addon_declares(ad, "meta")) {
      addon_base(ad, b, sizeof b);
      h = h * 1099511628211ULL + str_hash(b);
    }
  snprintf(out, cap, "%016llx", h);
}
int sb_meta_choice(void) {
  int cine = 0, others = 0;
  const cJSON *ad;
  char b[ADDON_URL_MAX];
  cJSON_ArrayForEach(ad, sb_addons())
    if (addon_serves(ad, "meta", "movie", "tt0111161") || addon_serves(ad, "meta", "series", "tt0903747")) {
      addon_base(ad, b, sizeof b);
      if (!strcmp(b, CINEMETA))
        cine = 1;
      else
        others = 1;
    }
  return cine && others;
}
void sb_meta_addons_changed(void) {
  char sig[24], at[24];
  meta_sig(sig, sizeof sig);
  if (!strcmp(sig, store_get("metaSig", "")))
    return;
  store_set("metaSig", sig);
  snprintf(at, sizeof at, "%lld", (long long)time(NULL));
  store_set("metaSince", at);
  metaGen++;
  metaVer++;
  for (int i = 0; i < 40; i++)
    if (metaMem[i].meta && !strstr(metaMem[i].key, "_iptv:")) { /* (a playlist's channels are made here) */
      cJSON_Delete(metaMem[i].meta);
      metaMem[i].meta = NULL;
    }
}
static long meta_disk_age(long maxAge) { /* the oldest a copy on disk may be; 0: none will do */
  char sig[24];
  if (!store_get("metaSig", "")[0]) { /* (the first time: what is kept is from these addons, as far as is known) */
    meta_sig(sig, sizeof sig);
    store_set("metaSig", sig);
  }
  long long since = atoll(store_get("metaSince", "0")), now = (long long)time(NULL);
  if (since <= 0 || since > now) /* (never, or the clock was set back) */
    return maxAge;
  return now - since < maxAge ? (long)(now - since) : maxAge;
}
#define META_BASES 8
#define META_PREFETCH_MAX (16u * 1024 * 1024 - 1)
typedef struct {
  char type[16], id[64], key[96];
  void (*cb)(cJSON *, void *);
  void *ud;
  int fresh, prefetch; /* prefetch: 0, 1, META_QUIET or META_RENEW */
  unsigned gen;
  char bases[META_BASES][ADDON_URL_MAX];
  int nb, bi;
  int answered; /* one of them did, with details or without */
} MetaReq;
static void meta_try(MetaReq *r);
/* a title's details, and not an addon's way of saying it has none: {"meta":{}} (an empty object, which the addon
   examples answer with) */
static int meta_real(const cJSON *m) {
  return cJSON_IsObject(m) && (js_str(m, "id", "")[0] || js_str(m, "name", "")[0]);
}
#define META_QUIET 2 /* prefetch: read, answered to cb and let go: not one of the 40 kept in memory */
#define META_RENEW 3 /* prefetch: also when the copy in memory is young */
static void meta_ask(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud, int prefetch);
static double quietAge; /* a quiet ask's answer: how old its list is, in seconds */
static int quietHeard; /* it gave nothing, but not for want of a network: a server said so, or no addon knows the id */
static int metaSilent; /* (while a callback runs) no addon answered at all: the network, not the title */
static void meta_done(MetaReq *r, cJSON *m) {
  quietHeard = r->fresh || !r->nb;
  metaSilent = !m && r->nb > 0 && !r->answered;
  if (r->prefetch || !r->fresh)
    r->cb(m, r->ud);
  free(r);
}
static int meta_moved(MetaReq *r) { /* the addons changed since it was asked: asked of the new ones (1: r is gone) */
  if (r->gen == metaGen)
    return 0;
  if (r->prefetch || !r->fresh)
    meta_ask(r->type, r->id, r->cb, r->ud, r->prefetch);
  free(r);
  return 1;
}
static void on_meta(int st, const unsigned char *b, size_t n, void *ud) {
  MetaReq *r = ud;
  if (meta_moved(r))
    return;
  if (r->prefetch == META_QUIET && st > 0)
    r->fresh = 1; /* (somebody answered) */
  r->answered |= st > 0 && st < 500 && st != 429;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  cJSON *m = j ? cJSON_DetachItemFromObjectCaseSensitive(j, "meta") : NULL;
  net_json_free(j);
  if (!meta_real(m)) {
    cJSON_Delete(m);
    meta_try(r);
    return;
  }
  char ck[128];
  snprintf(ck, sizeof ck, "meta:%s", r->key);
  cache_write(ck, b, n);
  if (r->prefetch == META_QUIET) {
    quietAge = 0;
    meta_done(r, m);
    net_json_free(m);
    return;
  } /* the answer as it came ({"meta":...}): printing a series' tree again took a frame */
  meta_put(r->key, m, 0);
  meta_done(r, m);
}
static void meta_try(MetaReq *r) {
  if (r->bi >= r->nb) {
    meta_done(r, r->prefetch && r->prefetch != META_QUIET ? sb_meta_cached(r->type, r->id) : NULL);
    return;
  }
  char url[ADDON_URL_MAX + 512];
  addon_url(url, sizeof url, r->bases[r->bi++], "meta", r->type, r->id, NULL);
  if (r->prefetch)
    net_get_bg_max(url, 10000, META_PREFETCH_MAX, on_meta, r);
  else
    net_get(url, on_meta, r);
}
static void meta_go(MetaReq *r) {
  if (!r->nb) {
    meta_done(r, r->prefetch && r->prefetch != META_QUIET ? sb_meta_cached(r->type, r->id) : NULL);
    return;
  }
  meta_try(r);
}
static void on_meta_disk(int st, const unsigned char *b, size_t n, void *ud) {
  MetaReq *r = ud;
  (void)n;
  if (meta_moved(r))
    return;
  cJSON *c = st == 200 ? net_json(b) : NULL;
  AddonCache h;
  addon_cache_hints(c, &h);
  if (cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(c, "meta"))) {
    cJSON *m = cJSON_DetachItemFromObjectCaseSensitive(c, "meta");
    cJSON_Delete(c);
    c = m;
  } /* written as the answer came */
  if (!meta_real(c)) { /* (an older build kept those too) */
    cJSON_Delete(c);
    c = NULL;
  }
  if (r->prefetch == META_QUIET) { /* a copy of the last days will do: no request */
    if (cJSON_IsObject(c)) {
      char ck[128];
      snprintf(ck, sizeof ck, "meta:%s", r->key);
      quietAge = cache_known(ck, 43200) ? 0 : cache_known(ck, 86400) ? 86400 : 2 * 86400;
      meta_done(r, c);
      net_json_free(c);
    } else
      meta_go(r);
    return;
  }
  if (h.maxAge > 0 && cJSON_IsObject(c)) {
    char ck[128], cp[1200];
    snprintf(ck, sizeof ck, "meta:%s", r->key);
    if (r->prefetch ? cache_known(ck, h.maxAge) : cache_file(ck, h.maxAge, cp, sizeof cp))
      r->nb = 0;
  } /* younger than the addon's cacheMaxAge: no request */
  cJSON *m = sb_meta_cached(r->type, r->id); /* asked again meanwhile and answered from the addons */
  if (m) {
    cJSON_Delete(c);
    r->fresh = 1;
    if (!r->prefetch)
      r->cb(m, r->ud);
  } else if (cJSON_IsObject(c)) {
    char ck[128];
    snprintf(ck, sizeof ck, "meta:%s", r->key);
    meta_put(r->key, c, cache_known(ck, META_REFRESH_S) ? 0 : META_REFRESH_S);
    r->fresh = 1;
    if (!r->prefetch)
      r->cb(c, r->ud);
  } else
    cJSON_Delete(c);
  meta_go(r);
}
/* a Live TV channel of a playlist: its details are made here from the playlist, never asked of an addon. They carry the
   channel's one stream, which is how its address reaches the player (video_streams) */
static void iptv_prime(const char *type, const char *id) {
  const cJSON *old = sb_meta_cached(type, id);
  if (old && (unsigned)js_num(old, "_iptvRev", 0) == iptv_meta_rev())
    return;
  cJSON *m = iptv_meta(id);
  if (!m)
    return;
  char k[96];
  snprintf(k, sizeof k, "%s_%s", type, id);
  meta_put(k, m, 0);
}
/* the addons that describe this id (above), each asked in turn until one answers */
static void meta_ask(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud, int prefetch) {
  if (iptv_is_id(id)) {
    iptv_prime(type, id);
    cb(sb_meta_cached(type, id), ud);
    return;
  }
  cJSON *m = sb_meta_cached(type, id);
  if (m && prefetch != META_RENEW && (prefetch != 1 || meta_age(type, id) < META_REFRESH_S)) {
    quietAge = meta_age(type, id);
    id_alias_record(type, id, m); /* (saved after its details had been read) */
    cb(m, ud);
    return;
  }
  MetaReq *r = calloc(1, sizeof *r);
  if (!r) {
    cb(NULL, ud);
    return;
  }
  copy_str(r->type, sizeof r->type, type);
  copy_str(r->id, sizeof r->id, id);
  snprintf(r->key, sizeof r->key, "%s_%s", type, id);
  r->cb = cb;
  r->ud = ud;
  r->prefetch = prefetch;
  r->gen = metaGen;
  cJSON *a = sb_addons();
  const cJSON *ad;
  int cine = 0, own = meta_own_first() && sb_is_imdb(id) && (!strcmp(type, "movie") || !strcmp(type, "series"));
  if (a)
    cJSON_ArrayForEach(ad, a) {
      if (r->nb >= META_BASES - own || !addon_serves(ad, "meta", type, id))
        continue;
      addon_base(ad, r->bases[r->nb], sizeof r->bases[r->nb]);
      if (!strcmp(r->bases[r->nb], CINEMETA)) {
        if (own)
          continue; /* (it comes last, below) */
        cine = 1;
      }
      r->nb++;
    }
  if (sb_is_imdb(id) && !cine && r->nb < META_BASES && (!strcmp(type, "movie") || !strcmp(type, "series")))
    copy_str(r->bases[r->nb++], sizeof r->bases[0], CINEMETA);
  /* a disk copy under 12 h old shows first (read and parsed on the file thread: a series' copy is a tree of hundreds of
     episodes), then the addons are asked anyway so the next visit is current */
  char ck[128], cp[1200];
  long age = meta_disk_age(prefetch == META_QUIET ? 3 * 86400 : 43200);
  snprintf(ck, sizeof ck, "meta:%s", r->key);
  if (!m && age > 0 && (!prefetch || cache_known(ck, age)) && cache_file(ck, age, cp, sizeof cp)) {
    if (!net_file(cp, on_meta_disk, r))
      on_meta_disk(0, NULL, 0, r);
    return;
  }
  meta_go(r);
}
void sb_meta(const char *type, const char *id, void (*cb)(cJSON *, void *), void *ud) {
  meta_ask(type, id, cb, ud, 0);
}
static void warm_done(cJSON *m, void *ud) {
  (void)m;
  (void)ud;
}
void sb_meta_renew(const char *type, const char *id) {
  meta_ask(type, id, warm_done, NULL, META_RENEW);
}
void sb_meta_warm(const char *type, const char *id) {
  meta_ask(type, id, warm_done, NULL, 1); /* (the disk copy when there is one, else the addons) */
}

/* ---- library ------------------------------------------------------------------------------- */
static cJSON *lib_arr(void) {
  return store_branch("lib", 0);
}
cJSON *lib_all(void) {
  return lib_arr();
}
/* lib_get by id from a hash index: it is asked for every card in every frame, and the library's own look-up walks
   every title. Built again at the first ask after the store moves (a whole new library, an item swapped by a sync:
   store_set_node), libVer moves, or a title is added or swapped here without either (libIxGen). Another module
   that adds or swaps a title must move one of those before the next ask, or, while it swaps several before telling
   the store (nuvio.c's apply slice), look them up in the library object itself. Main thread only, like the walk */
static struct {
  const cJSON **at;
  unsigned cap, n, ser, lv, gen;
  const cJSON *lib;
} LIx;
static unsigned libIxGen;
static unsigned lib_ix_hash(const char *s) {
  unsigned h = 2166136261u;
  for (; *s; s++)
    h = (h ^ (unsigned char)*s) * 16777619u;
  return h;
}
static int lib_ix_build(const cJSON *lib) {
  unsigned n = (unsigned)cJSON_GetArraySize(lib), cap = 64;
  while (cap < n * 2)
    cap <<= 1;
  if (cap != LIx.cap) {
    free(LIx.at);
    LIx.at = malloc(cap * sizeof *LIx.at);
    LIx.cap = LIx.at ? cap : 0;
  }
  if (!LIx.at)
    return 0; /* no memory: the library is walked, as before the index */
  memset(LIx.at, 0, cap * sizeof *LIx.at);
  const cJSON *it;
  cJSON_ArrayForEach(it, lib) {
    if (!it->string)
      continue;
    unsigned i = lib_ix_hash(it->string) & (cap - 1);
    while (LIx.at[i] && strcmp(LIx.at[i]->string, it->string))
      i = (i + 1) & (cap - 1);
    if (!LIx.at[i])
      LIx.at[i] = it; /* (a name twice: the first, as the walk finds it) */
  }
  LIx.n = n;
  LIx.ser = store_serial();
  LIx.lv = libVer;
  LIx.gen = libIxGen;
  LIx.lib = lib;
  return 1;
}
static int lib_ix_current(const cJSON *lib) {
  return LIx.at && LIx.lib == lib && LIx.ser == store_serial() && LIx.lv == libVer && LIx.gen == libIxGen;
}
/* a title added to the library: into the index at hand, or many added in a row would make it again for each */
static void lib_ix_added(const cJSON *it, int current) {
  libIxGen++;
  if (!current || !it->string || (LIx.n + 1) * 2 > LIx.cap)
    return;
  unsigned i = lib_ix_hash(it->string) & (LIx.cap - 1);
  while (LIx.at[i] && strcmp(LIx.at[i]->string, it->string))
    i = (i + 1) & (LIx.cap - 1);
  if (!LIx.at[i])
    LIx.at[i] = it;
  LIx.n++;
  LIx.gen = libIxGen;
}
static cJSON *lib_find(const char *id) {
  cJSON *lib = lib_arr();
  if (!lib || !id)
    return cJSON_GetObjectItemCaseSensitive(lib, id);
  if (!lib_ix_current(lib) && !lib_ix_build(lib))
    return cJSON_GetObjectItemCaseSensitive(lib, id);
  for (unsigned i = lib_ix_hash(id) & (LIx.cap - 1); LIx.at[i]; i = (i + 1) & (LIx.cap - 1))
    if (!strcmp(LIx.at[i]->string, id))
      return (cJSON *)LIx.at[i];
  return NULL;
}
cJSON *lib_get(const char *id) {
  char *longId = addon_id_full(id); /* (the library has a channel under its real id) */
  cJSON *l = lib_find(longId ? longId : id);
  free(longId);
  return l;
}
int lib_has(const char *id) {
  cJSON *it = lib_get(id);
  return it && !js_bool(it, "removed", 1);
}
void lib_invalidate(void) {
  libVer++;
  libWho++;
  aliasGen++; /* (perhaps another account's) */
}
void lib_state_changed(void) {
  libVer++;
}
void lib_commit(void) {
  libVer++;
  libWho++;
  store_set_node("lib", store_node("lib"));
}
void lib_commit_lazy(void) {
  libVer++;
  libWho++;
  store_touch_lazy();
}
unsigned lib_version(void) {
  return libVer;
}
unsigned lib_identity_version(void) {
  return libIxGen + libWho;
}
unsigned sb_meta_version(void) {
  return metaVer;
}
const LibHooks *libHooks;
void (*lib_marked)(const cJSON *, const cJSON *, const int *, const char *const *, int, int);
void lib_push(const cJSON *items) {
  if (acct_is_nuvio()) {
    nv_push_soon();
    return;
  } /* Nuvio takes whole lists: the next sync carries it */
  const char *ak = sb_auth_key();
  if (!ak || sp_local_only())
    return; /* (a profile that is not the account's own keeps its list on this device) */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", ak);
  cJSON_AddStringToObject(o, "collection", "libraryItem");
  cJSON *ch = cJSON_CreateArray();
  const cJSON *it;
  cJSON_ArrayForEach(it, items) {
    if (iptv_is_id(js_str(it, "_id", "")))
      continue; /* a channel of the viewer's own playlist: kept on this device, never sent to an account */
    cJSON *copy = cJSON_Duplicate(it, 1);
    if (copy && libHooks)
      libHooks->sending(copy);
    cJSON_AddItemToArray(ch, copy);
  }
  int sent = cJSON_GetArraySize(ch);
  if (!sent) {
    cJSON_Delete(ch);
    cJSON_Delete(o);
    return;
  }
  cJSON_AddItemToObject(o, "changes", ch);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  net_post_json(STREMIO_API "/api/datastorePut", body, on_lib_sent, (void *)(intptr_t)sent);
  free(body);
}
static void push_item(cJSON *it) {
  if (iptv_is_id(js_str(it, "_id", "")))
    return;
  cJSON *one = cJSON_CreateArray();
  cJSON_AddItemReferenceToArray(one, it);
  lib_push(one);
  cJSON_Delete(one);
}
/* the time of a change: now, but always after the item's last one. The newest change wins between devices, so with this
   device's clock behind the one that wrote last, what was watched here would be thrown away at the next sync. (Nuvio's
   sync goes by nvAt instead) */
static void next_mtime(const cJSON *it, char *out, size_t cap) {
  time_t now = time(NULL);
  double was = acct_is_nuvio() ? 0 : sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime")) / 1000;
  iso_at(out, cap, was >= (double)now && was < 32503680000.0 /* the year 3000 */ ? (time_t)was + 1 : now);
}
/* Nuvio's sync asks what changed here since the last one. The clock alone cannot say: it may have been ahead at that
   sync and put right since, and then nothing done here would count for as long as it was ahead */
double lib_change_ms(void) {
  static double top;
  double now = (double)time(NULL) * 1000, last = atof(store_get("nvLastSync", "0"));
  if (last > top)
    top = last;
  top = now > top ? now : top + 1;
  return top;
}
static void stamp_num(cJSON *o, const char *k, double v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddNumberToObject(o, k, v);
}
/* A mark set (or taken off) here by the viewer or the player: state.nvMine, "S:E" or "film" to when, below 0 when taken
   off. Only what is noted here is ever taken off the account: a mark that is merely missing here may be one that has
   not arrived yet */
static void mark_mine(cJSON *s, const char *key, int on) {
  if (!acct_is_nuvio())
    return;
  cJSON *m = cJSON_GetObjectItemCaseSensitive(s, "nvMine");
  if (!m)
    m = cJSON_AddObjectToObject(s, "nvMine");
  double at = lib_change_ms();
  stamp_num(m, key, on ? at : -at);
}
void lib_note_mark(cJSON *state, const char *key, int on) {
  mark_mine(state, key, on);
}
void lib_note_change(cJSON *l) {
  if (acct_is_nuvio())
    stamp_num(l, "nvAt", lib_change_ms());
}
void lib_note_saved(cJSON *l, int saved) {
  if (!acct_is_nuvio())
    return;
  double at = lib_change_ms();
  stamp_num(l, "nvSaved", saved ? at : -at);
  stamp_num(l, "nvAt", at);
}
/* The date of what is watched here. Between a Nuvio account's devices the later one wins, so with this device's clock
   behind the one that wrote last, it goes just after that one: 2 seconds, as rows less than one apart count as the
   same and this date holds whole seconds only */
static void set_watched_now(cJSON *s) {
  char iso[40];
  time_t now = time(NULL);
  if (acct_is_nuvio()) {
    double was = tms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched")) / 1000;
    if (was + 2 > (double)now && was < 32503680000.0 /* the year 3000 */)
      now = (time_t)was + 2;
    stamp_num(s, "nvPlayed", lib_change_ms());
  }
  iso_at(iso, sizeof iso, now);
  cJSON_DeleteItemFromObjectCaseSensitive(s, "lastWatched");
  cJSON_AddStringToObject(s, "lastWatched", iso);
}
static void lib_store(cJSON *it, int push, int lazy) {
  char iso[40];
  next_mtime(it, iso, sizeof iso);
  cJSON_DeleteItemFromObjectCaseSensitive(it, "_mtime");
  cJSON_AddStringToObject(it, "_mtime", iso);
  lib_note_change(it);
  libVer++;
  if (lazy)
    store_touch_lazy();
  else
    store_set_node("lib", store_node("lib"));
  if (push)
    push_item(it);
}
void lib_save(cJSON *it) {
  lib_store(it, 1, 0);
}
static void set_str(cJSON *o, const char *k, const char *v) {
  cJSON *s = cJSON_CreateString(v ? v : ""); /* (made first: v may be the very text that goes) */
  if (!s)
    return;
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddItemToObject(o, k, s);
}
static void set_bool(cJSON *o, const char *k, int v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddBoolToObject(o, k, v);
}
static int label_ok(const char *s) { /* a year or a date: text, not the control bytes some addons send */
  if (!s || !*s)
    return 0;
  for (; *s; s++)
    if ((unsigned char)*s < 0x20 || *s == 0x7f)
      return 0;
  return 1;
}
/* the year as the title's page shows it ("2019", "2019–2021"): releaseInfo, else year; "" without that metadata */
static void meta_year(const cJSON *m, char *out, size_t cap) {
  out[0] = 0;
  const char *rel = js_str(m, "releaseInfo", "");
  const cJSON *y = cJSON_GetObjectItemCaseSensitive(m, "year");
  if (label_ok(rel))
    copy_str(out, cap, rel);
  else if (cJSON_IsString(y) && label_ok(y->valuestring))
    copy_str(out, cap, y->valuestring);
  else if (cJSON_IsNumber(y) && y->valuedouble >= 1800 && y->valuedouble <= 3000)
    snprintf(out, cap, "%d", (int)y->valuedouble);
}
/* what Nuvio's library rows also hold of a title (Stremio's records have no such fields and stay as they were): its
   details, and the addon it was found in (it: may be NULL). Nothing empty replaces what is there. 1 when it changed */
static int lib_nuvio_details(cJSON *l, const Item *it, const cJSON *m) {
  if (!acct_is_nuvio())
    return 0;
  int changed = 0;
  const char *d = js_str(m, "description", "");
  if (!*d && it)
    d = it->description;
  if (*d && strcmp(js_str(l, "description", ""), d)) {
    set_str(l, "description", d);
    changed = 1;
  }
  if (it && it->addonBaseUrl[0] && strcmp(js_str(l, "addonBaseUrl", ""), it->addonBaseUrl)) {
    set_str(l, "addonBaseUrl", it->addonBaseUrl);
    changed = 1;
  }
  const cJSON *r = cJSON_GetObjectItemCaseSensitive(m, "imdbRating");
  char *end = NULL;
  double v = cJSON_IsNumber(r) ? r->valuedouble : cJSON_IsString(r) && r->valuestring ? strtod(r->valuestring, &end) : -1;
  if ((!end || (end != r->valuestring && !*end)) && v >= 0 && v <= 10 && js_num(l, "imdbRating", -1) != v) {
    cJSON_DeleteItemFromObjectCaseSensitive(l, "imdbRating");
    cJSON_AddNumberToObject(l, "imdbRating", v);
    changed = 1;
  }
  cJSON *g = cJSON_CreateArray();
  const cJSON *x;
  cJSON_ArrayForEach(x, js_arr(m, "genres"))
    if (cJSON_IsString(x) && x->valuestring && x->valuestring[0])
      cJSON_AddItemToArray(g, cJSON_CreateString(x->valuestring));
  if (cJSON_GetArraySize(g) && !cJSON_Compare(js_arr(l, "genres"), g, 1)) {
    cJSON_DeleteItemFromObjectCaseSensitive(l, "genres");
    cJSON_AddItemToObject(l, "genres", g);
    changed = 1;
  } else
    cJSON_Delete(g);
  return changed;
}
/* a saved title's metadata came in (its page was opened): a Nuvio library gains the details its row was without. The
   title was not changed by the viewer, so its time of change stays */
static void lib_meta_enrich(const char *type, const char *id, const cJSON *m) {
  if (!acct_is_nuvio())
    return;
  cJSON *l = lib_get(id);
  if (!l || strcmp(js_str(l, "type", ""), type) || js_bool(l, "temp", 0) || js_bool(l, "removed", 1))
    return;
  char yr[96];
  int changed = lib_nuvio_details(l, NULL, m);
  meta_year(m, yr, sizeof yr);
  if (yr[0] && strcmp(js_str(l, "year", ""), yr)) {
    set_str(l, "year", yr);
    changed = 1;
  }
  if (changed) {
    store_touch_lazy();
    nv_push_soon();
  }
}
/* a video's or a channel's own shape, kept so that the entry is known for what it is; the player's items name none */
static const char *lib_shape(const Item *it) {
  const char *said = js_str(sb_meta_cached(it->type, it->id), "posterShape", NULL);
  int kind = it->video;
  if (!kind)
    kind = vid_kind(it->type, it->id, said);
  return !kind && (it->crop || sb_shape_crop(it, said)) ? "landscape" : video_shape(kind);
}
cJSON *lib_new_item(const Item *it) {
  if (addon_id_lost(it->id))
    return NULL;
  char iso[40];
  now_iso(iso, sizeof iso);
  cJSON *o = cJSON_CreateObject();
  char *longId = addon_id_full(it->id);
  const char *id = longId ? longId : it->id;
  cJSON_AddStringToObject(o, "_id", id);
  cJSON_AddStringToObject(o, "name", it->name);
  cJSON_AddStringToObject(o, "type", it->type);
  cJSON_AddStringToObject(o, "poster", it->poster);
  cJSON_AddStringToObject(o, "posterShape", lib_shape(it));
  cJSON_AddStringToObject(o, "background", it->background);
  cJSON_AddStringToObject(o, "logo", it->logo);
  cJSON_AddStringToObject(o, "year", "");
  cJSON_AddBoolToObject(o, "removed", 1);
  cJSON_AddBoolToObject(o, "temp", 1);
  cJSON_AddStringToObject(o, "_ctime", iso);
  cJSON_AddStringToObject(o, "_mtime", iso);
  cJSON *s = cJSON_CreateObject();
  cJSON_AddStringToObject(s, "lastWatched", iso);
  cJSON_AddNumberToObject(s, "timeWatched", 0);
  cJSON_AddNumberToObject(s, "timeOffset", 0);
  cJSON_AddNumberToObject(s, "overallTimeWatched", 0);
  cJSON_AddNumberToObject(s, "timesWatched", 0);
  cJSON_AddNumberToObject(s, "flaggedWatched", 0);
  cJSON_AddNumberToObject(s, "duration", 0);
  cJSON_AddStringToObject(s, "video_id", "");
  cJSON_AddStringToObject(s, "watched", "");
  cJSON_AddBoolToObject(s, "noNotif", 0);
  cJSON_AddItemToObject(o, "state", s);
  cJSON *lib = lib_arr();
  int current = lib_ix_current(lib);
  if (cJSON_AddItemToObject(lib, id, o))
    lib_ix_added(o, current);
  free(longId);
  return o;
}
static int lib_add_as(const Item *it, int viewer) {
  if (addon_id_lost(it->id))
    return 0;
  cJSON *l = lib_get(it->id);
  if (l && cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(l, "removed")))
    return 0;
  if (!l && !(l = lib_new_item(it)))
    return 0;
  char added[40]; /* played before it was saved: added now, not when it was first played ("Recently added") */
  now_iso(added, sizeof added);
  set_str(l, "_ctime", added);
  set_bool(l, "removed", 0);
  set_bool(l, "temp", 0);
  lib_note_saved(l, 1);
  /* what the title page knows wins over what the item had */
  const cJSON *m = sb_meta_cached(it->type, it->id);
  char yr[96];
  meta_year(m, yr, sizeof yr);
  set_str(l, "name", it->name[0] ? it->name : js_str(l, "name", ""));
  set_str(l, "type", it->type[0] ? it->type : js_str(l, "type", ""));
  set_str(l, "poster", it->poster[0] ? it->poster : js_str(l, "poster", ""));
  set_str(l, "posterShape", lib_shape(it));
  set_str(l, "background", it->background[0] ? it->background : js_str(l, "background", ""));
  set_str(l, "logo", it->logo[0] ? it->logo : js_str(l, "logo", ""));
  set_str(l, "year", yr[0] ? yr : js_str(l, "year", ""));
  lib_nuvio_details(l, it, m);
  libWho++;
  if (viewer && libHooks)
    libHooks->added(it, l);
  lib_save(l);
  return 1;
}
int lib_add(const Item *it) {
  return it && it->id[0] && lib_add_as(it, 0);
}
int lib_toggle(const Item *it) {
  if (addon_id_lost(it->id))
    return 0;
  if (lib_add_as(it, 1))
    return 1;
  cJSON *l = lib_get(it->id);
  if (libHooks)
    libHooks->removed(it, l);
  set_bool(l, "removed", 1); /* removing leaves temp as it was */
  lib_note_saved(l, 0); /* (a note of its own: playing it before the next sync must not undo this) */
  libWho++;
  lib_save(l);
  return 1;
}
const char *lib_vid(const cJSON *l) {
  const char *vid = js_str(js_obj(l, "state"), "video_id", "");
  return !strcmp(js_str(l, "type", ""), "tv") && !strcmp(vid, js_str(l, "_id", "")) ? "" : vid;
}
static void item_from_lib(Item *out, const cJSON *l) {
  memset(out, 0, sizeof *out);
  const cJSON *s = js_obj(l, "state");
  copy_str(out->type, sizeof out->type, js_str(l, "type", "movie"));
  sb_item_id(out, out->type, js_str(l, "_id", ""));
  copy_str(out->name, sizeof out->name, js_str(l, "name", ""));
  copy_str(out->poster, sizeof out->poster, pic_addr(l, "poster"));
  copy_str(out->background, sizeof out->background, pic_addr(l, "background"));
  copy_str(out->logo, sizeof out->logo, pic_addr(l, "logo"));
  out->video = vid_kind(out->type, out->id, js_str(l, "posterShape", NULL));
  out->crop = sb_shape_crop(out, js_str(l, "posterShape", NULL));
  const char *vid = lib_vid(l);
  copy_str(out->videoId, sizeof out->videoId, *vid ? vid : out->id);
  double d = js_num(s, "duration", 0), t = js_num(s, "timeOffset", 0);
  out->progress = d > 0 ? (float)(t / d) : 0;
  out->left = d > 0 ? (float)((d - t) / 60000.0) : 0;
}
typedef struct {
  const cJSON *item;
  double watched;
  char next[80]; /* up next: the episode to open (the library item's episode is finished); empty: as it stands */
  int up, se, ep;
  time_t airs; /* that episode is not out before this (0: it is) */
} CwPick;
static int cmp_cw(const void *a, const void *b) {
  const CwPick *x = a, *y = b;
  if (x->watched < y->watched)
    return 1;
  if (x->watched > y->watched)
    return -1;
  return strcmp(js_str(x->item, "_id", ""), js_str(y->item, "_id", ""));
}
static int cmp_cw_airs(const void *a, const void *b) { /* what can play now as it was, then the soonest to air */
  const CwPick *x = a, *y = b;
  if (x->airs != y->airs)
    return !x->airs ? -1 : !y->airs ? 1 : x->airs < y->airs ? -1 : 1;
  return cmp_cw(a, b);
}
int lib_id_is_anime(const char *type, const char *id) {
  if (type && !strcmp(type, "anime"))
    return 1;
  if (!id)
    return 0;
  if (!strncmp(id, "kitsu:", 6) || !strncmp(id, "anilist:", 8) || !strncmp(id, "mal:", 4) || !strncmp(id, "anidb:", 6))
    return 1;
  return !strncmp(id, "tt", 2) && app_anime_on() && anime_map_alid(id) > 0;
}
#define ANIME_LIBRARY_KINDS "animeLibraryCinemeta"
int lib_item_is_anime(const cJSON *it) {
  const char *type = js_str(it, "type", ""), *id = js_str(it, "_id", "");
  return lib_id_is_anime(type, id) || lib_id_is_anime(NULL, js_str(js_obj(it, "state"), "video_id", "")) ||
         meta_is_anime(it) || js_bool(store_node(ANIME_LIBRARY_KINDS), id, 0) ||
         meta_is_anime(sb_meta_cached(type, id));
}
/* Old library records often contain just an IMDb ID and artwork. Resolve their in-progress titles in the
   background and remember the classification on this device. */
static unsigned animeLibraryVer, animeProbeLibVer;
static Uint32 animeProbeAt;
static int animeProbeOffset, animeProbePending;
void lib_anime_changed(void) {
  animeLibraryVer++;
}
unsigned lib_anime_version(void) {
  return animeLibraryVer;
}
static int anime_probe_save(const char *id, const cJSON *meta) {
  if (!js_str(meta, "country", "")[0] || !js_arr(meta, "genres"))
    return 0;
  int anime = meta_is_anime(meta);
  cJSON *known = store_node(ANIME_LIBRARY_KINDS);
  if (!cJSON_IsObject(known))
    known = cJSON_CreateObject();
  cJSON_DeleteItemFromObjectCaseSensitive(known, id);
  cJSON_AddBoolToObject(known, id, anime);
  store_set_node(ANIME_LIBRARY_KINDS, known);
  if (anime) {
    animeLibraryVer++;
    if (getenv("SB_ROWLOG"))
      fprintf(stderr, "[anime] classified library title %s\n", id);
  }
  return 1;
}
static void anime_probe_cinemeta(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  char *id = ud;
  cJSON *answer = status == 200 ? net_json(body) : NULL;
  anime_probe_save(id, js_obj(answer, "meta"));
  net_json_free(answer);
  animeProbePending = 0;
  free(id);
}
void lib_anime_tick(void) {
  if (animeProbePending)
    return;
  Uint32 now = SDL_GetTicks();
  if (animeProbeLibVer != libVer) {
    animeProbeLibVer = libVer;
    animeProbeOffset = 0;
    animeProbeAt = now + 250;
  }
  if ((Sint32)(now - animeProbeAt) < 0)
    return;
  const cJSON *known = store_node(ANIME_LIBRARY_KINDS), *it;
  int i = 0;
  cJSON_ArrayForEach(it, lib_arr()) {
    if (i++ < animeProbeOffset)
      continue;
    const char *type = js_str(it, "type", ""), *id = js_str(it, "_id", "");
    const cJSON *state = js_obj(it, "state");
    double progress = js_num(state, "timeOffset", 0), duration = js_num(state, "duration", 0);
    if ((!sb_is_imdb(id) || id[2] == 0 || id[strspn(id + 2, "0123456789") + 2]) ||
        (strcmp(type, "movie") && strcmp(type, "series")) || (js_bool(it, "removed", 0) && !js_bool(it, "temp", 0)) ||
        progress <= 0 || (duration > 0 && progress > duration * 0.96) ||
        cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(known, id)) ||
        lib_id_is_anime(NULL, js_str(state, "video_id", "")))
      continue;
    const cJSON *cached = sb_meta_cached(type, id);
    if (meta_is_anime(cached) && anime_probe_save(id, cached))
      continue;
    /* Account addons may list only one country for co-productions. Use Cinemeta to classify IMDb titles. */
    char *probe = strdup(id), url[160];
    if (!probe)
      break;
    snprintf(url, sizeof url, CINEMETA "/meta/%s/%s.json", type, id);
    animeProbePending = 1;
    animeProbeOffset = i;
    animeProbeAt = now + 250;
    net_get_timeout(url, 6000, anime_probe_cinemeta, probe);
    return;
  }
  animeProbeOffset = 0;
  animeProbeAt = now + 60000;
}
int sb_video_special(const cJSON *v) {
  const cJSON *se = v ? cJSON_GetObjectItemCaseSensitive(v, "season") : NULL;
  return cJSON_IsNumber(se) && se->valuedouble == 0;
}
int sb_video_unreleased(const cJSON *v) {
  time_t at;
  return sb_video_is_tba(v) || (sb_video_release_at(v, &at) && at > time(NULL));
}
/* Up next: the episode after the one just finished, from the episode list already in memory for the title (never a
   disk read or a parse here: this runs on the draw thread each time the row is built). A title whose list is not in
   memory is asked for off this thread (meta_ask with prefetch: the disk copy is read on the file thread, and only when
   the cache index already knows it; else the addons), two at a time and two per build, newest first. When the asks
   have all finished (answered or not) and some title was left waiting, the boards are told so Continue Watching is
   built again. A title shows "Up next" once its list has been loaded in this session (by this, or by opening it); one
   never resolved simply does not. The first episode after it that is not watched, has a valid release time that has
   passed and is not TBA; none when the list is not there (yet), the episode is not finished, or no such episode
   exists. When none is out, the first not watched is given with the time it airs, if it has a name and a date to come.
   The answer is kept per title and episode until the title's own marks, its list or the addons change: ten minutes
   while the list is in memory; once it has left, for as long as it takes to have the list again (asked for after six
   hours). Another title's change does not touch it: only 40 lists are in memory, and the titles whose list was gone
   left the row. "List not there yet" is not kept, so its arrival is not ignored.
   Reading lists (the watched mapping and the search for the episode, see upnext.h) is done in steps of counted work
   against UP_WORK per build, whatever the number of titles; a title the budget runs out on keeps its cursors (up to
   eight titles, dropped when the library or that title's list changes) and carries on in the next build, asked for by
   the same notice. The titles a build could not ask for wait in line (upWait): each answer is read as it comes and the
   next one in the line is asked for, without a build of the row (a walk of the whole library) in between. What came
   shows every UP_SHOW_MS meanwhile, and at once when the line is empty. A list older than six hours is asked for again
   (and read as it is meanwhile), once per half hour per title at most. */
#define UP_WORK 200000
#define UP_ASKED 256
#define UP_ASK_GAP 600
#define UP_REFRESH_GAP 1800
#define UP_SHOW_MS 300
#define UP_SILENT_GAP 30 /* no addon answered (no network yet): then 60, 120 ... UP_ASK_GAP */
static struct {
  char id[64], cur[80], next[80];
  unsigned stamp, mrev; /* stamp: next_stamp */
  time_t at, airs; /* airs: next is not out before it (0: it is) */
  int se, ep;
} nextMemo[256];
static struct {
  char id[64];
  time_t at;
  unsigned gen;
  int got; /* it came: it may be asked for at once when it is wanted again and has left memory */
  int silent; /* asks in a row that nobody answered */
} upAsked[UP_ASKED]; /* the titles asked for lately: one ask per UP_ASK_GAP each without a list (UP_REFRESH_GAP when
                       only refreshing an old list, so a failing refresh is not retried on every build) */
static unsigned upPending; /* asks in flight */
static long upWork; /* list reading left for this build, in the units of sb_next_scan_step */
static int upBudget; /* asks left for this build */
static int upGot, upMore; /* a list came in; a title was left waiting */
static int upSync; /* the ask being made answered on the spot */
static char upWait[UP_ASKED][64]; /* the titles the last build left waiting for their list, newest first */
static int upWaitN, upWaitAt;
static Uint32 upShownAt;
static int next_episode(const cJSON *l, CwPick *pick);
static void up_settle(void) {
  if (upPending ? !upGot || SDL_GetTicks() - upShownAt < UP_SHOW_MS : !(upGot || upMore))
    return;
  upGot = upMore = 0;
  upShownAt = SDL_GetTicks();
  app_cw_stale();
}
static time_t cwDue; /* when the rows built last are to be built again: a countdown of theirs changes, its episode
                        airs, or a list that did not come may be asked for again; 0: never */
static void cw_due(time_t at) {
  if (at && (!cwDue || at < cwDue))
    cwDue = at;
}
static void up_read(const char *id) { /* the title's next episode is found (and kept), or its list asked for */
  const cJSON *l = lib_get(id);
  CwPick pick;
  upBudget = 1;
  upWork = UP_WORK;
  if (l)
    next_episode(l, &pick);
}
static void on_up_meta(cJSON *m, void *ud) {
  int at = (int)(intptr_t)ud;
  if (upPending)
    upPending--;
  if (m)
    upAsked[at].silent = 0;
  else if (metaSilent && !upSync) {
    int wait = upAsked[at].silent < 5 ? UP_SILENT_GAP << upAsked[at].silent++ : UP_ASK_GAP;
    upAsked[at].at = time(NULL) - UP_ASK_GAP + wait; /* (the rows are built again then, which asks) */
  }
  int got = m && js_arr(m, "videos");
  if (got) {
    upGot = 1;
    upAsked[at].got = 1;
  } else
    cw_due(upAsked[at].at + UP_ASK_GAP);
  if (upSync) {
    upBudget++;
    return;
  }
  if (got)
    up_read(upAsked[at].id);
  while (upPending < 2 && upWaitAt < upWaitN)
    up_read(upWait[upWaitAt++]);
  up_settle();
}
static void up_ask(const char *id, time_t gap) {
  if (!id[0])
    return;
  time_t now = time(NULL);
  int at = 0;
  for (int i = 0; i < UP_ASKED; i++) {
    if (upAsked[i].id[0] && !strcmp(upAsked[i].id, id)) {
      at = i;
      if (upAsked[i].gen == metaGen && now - upAsked[i].at < gap && !(upAsked[i].got && gap == UP_ASK_GAP)) {
        if (gap == UP_ASK_GAP)
          cw_due(upAsked[i].at + gap);
        return;
      }
      break;
    }
    if (upAsked[i].at < upAsked[at].at)
      at = i;
  }
  if (upBudget <= 0 || upPending >= 2) {
    upMore = 1;
    if (upWaitN < UP_ASKED)
      copy_str(upWait[upWaitN++], sizeof upWait[0], id);
    return;
  }
  if (strcmp(upAsked[at].id, id))
    upAsked[at].silent = 0;
  copy_str(upAsked[at].id, sizeof upAsked[at].id, id);
  upAsked[at].at = now;
  upAsked[at].gen = metaGen;
  upAsked[at].got = 0;
  upBudget--;
  upPending++;
  upSync = 1;
  meta_ask("series", id, on_up_meta, (void *)(intptr_t)at, 1);
  upSync = 0;
}
static unsigned stamp_str(unsigned h, const char *p);
static unsigned lib_stamp(const cJSON *l);
static unsigned next_stamp(const cJSON *l) { /* what an answer was made from, but for the list: marks, whose, addons */
  return (lib_stamp(l) * 31 + (unsigned)acctGen) * 31 + metaGen;
}
static int next_episode(const cJSON *l, CwPick *pick) {
  const cJSON *s = js_obj(l, "state");
  const char *id = js_str(l, "_id", ""), *cur = js_str(s, "video_id", "");
  pick->next[0] = 0;
  pick->se = pick->ep = 0;
  pick->airs = 0;
  const cJSON *meta = sb_meta_cached("series", id);
  unsigned mrev = meta ? meta_rev("series", id) : 0, stamp = next_stamp(l);
  if (meta && meta_age("series", id) >= META_REFRESH_S)
    up_ask(id, UP_REFRESH_GAP);
  time_t now = time(NULL);
  int slot = 0;
  for (int i = 0; i < 256; i++) {
    if (nextMemo[i].at && (!meta || now - nextMemo[i].at < 600) && nextMemo[i].stamp == stamp &&
        (!meta || nextMemo[i].mrev == mrev) && !strcmp(nextMemo[i].id, id) && !strcmp(nextMemo[i].cur, cur)) {
      if (!meta && now - nextMemo[i].at >= META_REFRESH_S)
        up_ask(id, UP_REFRESH_GAP);
      copy_str(pick->next, sizeof pick->next, nextMemo[i].next);
      pick->se = nextMemo[i].se;
      pick->ep = nextMemo[i].ep;
      pick->airs = nextMemo[i].airs > now ? nextMemo[i].airs : 0; /* (aired since: it is the next one now) */
      return pick->next[0] != 0;
    }
    if (nextMemo[i].at < nextMemo[slot].at)
      slot = i;
  }
  if (!meta) {
    sb_next_scan_forget(id);
    up_ask(id, UP_ASK_GAP);
    return 0;
  }
  UpNextPick found;
  int done = sb_next_scan_step(l, js_arr(meta, "videos"), libVer, mrev, &upWork, now, &found);
  if (done <= 0) {
    if (done == 0)
      upMore = 1;
    return 0;
  }
  int out = found.next[0] != 0;
  copy_str(pick->next, sizeof pick->next, out ? found.next : found.soon);
  pick->se = out ? found.se : found.soonSe;
  pick->ep = out ? found.ep : found.soonEp;
  pick->airs = found.airs;
  nextMemo[slot].stamp = stamp;
  nextMemo[slot].mrev = mrev;
  nextMemo[slot].at = now;
  nextMemo[slot].airs = pick->airs;
  nextMemo[slot].se = pick->se;
  nextMemo[slot].ep = pick->ep;
  copy_str(nextMemo[slot].id, sizeof nextMemo[slot].id, id);
  copy_str(nextMemo[slot].cur, sizeof nextMemo[slot].cur, cur);
  copy_str(nextMemo[slot].next, sizeof nextMemo[slot].next, pick->next);
  return pick->next[0] != 0;
}
void lib_cw_tick(void) {
  if (!cwDue || time(NULL) < cwDue)
    return;
  cwDue = 0; /* (the row built again says the next one) */
  app_cw_stale();
}
/* taken off Continue Watching, and nothing of it played since */
static double cw_off_ms(const cJSON *it, const cJSON *dismissed) { /* when; 0: it is not */
  const cJSON *mark = cJSON_GetObjectItemCaseSensitive(dismissed, js_str(it, "_id", "")), *s = js_obj(it, "state");
  double last = sb_iso_ms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched")), off = js_num(s, "cwOff", 0);
  if (off > 0 && last <= off) /* (the title brings it from another device of the account) */
    return off;
  /* (a series only marked has no place that could tell: the date alone does) */
  int place = js_str(s, "video_id", "")[0] || strcmp(js_str(it, "type", ""), "series");
  return mark && (last <= js_num(mark, "at", 0) || (place && js_num(s, "timeOffset", 0) == js_num(mark, "offset", 0) &&
                                                    !strcmp(js_str(s, "video_id", ""), js_str(mark, "vid", ""))))
             ? js_num(mark, "at", 0)
             : 0;
}
static int cw_dismissed(const cJSON *it, const cJSON *dismissed) {
  return cw_off_ms(it, dismissed) > 0;
}
int lib_cw_dismissed(const cJSON *lit) {
  return cw_dismissed(lit, store_node("cwDismissed"));
}
double lib_cw_dismissed_at(const cJSON *lit) {
  return cw_off_ms(lit, store_node("cwDismissed"));
}
/* the finished episodes looked at for their next one, the most recent first: more than this and the answers kept
   (nextMemo) would push each other out and be worked out again on every build */
#define UP_MAX 200
/* the debug log: the Next episodes row, whenever it is another one, and the series without a next episode in it */
static void next_log(const ItemList *row, const char *without, int nw, int older) {
  static unsigned told;
  char t[1500] = "";
  size_t k = 0;
  for (int i = 0; i < row->n && k < sizeof t - 120; i++)
    k += (size_t)snprintf(t + k, sizeof t - k, "%s%.60s S%dE%d", i ? ", " : "", row->items[i].name, row->items[i].upSe,
                          row->items[i].upEp);
  unsigned h = (stamp_str(stamp_str(2166136261u, t), without) ^ (unsigned)nw ^ (unsigned)older << 12) | 1;
  if (h == told)
    return;
  told = h;
  fprintf(stderr, "[next] %d in the row: %s; %d watched longer ago by WeTrakr's dates; %d without: %s\n", row->n, t,
          older, nw, without);
}
int lib_cw_items_k(ItemList *out, int kind) {
  const cJSON *lib = lib_arr(), *dismissed = store_node("cwDismissed");
  int base = kind & 7, noAnime = kind & LIB_CW_NO_ANIME, soon = 0;
  int upcoming = (kind & LIB_CW_UPCOMING) && strcmp(store_get("cwUpcoming", "true"), "false");
  /* how long a finished episode's next one stays, in days ("cwNext": 0 is off, 36500 always) */
  int nextOnly = kind & LIB_CW_NEXT_ONLY, noNext = kind & LIB_CW_NO_NEXT;
  double upDays = atof(store_get("cwNext", "365"));
  if ((nextOnly || noNext) && !(upDays > 0))
    upDays = 365; /* (off for Continue Watching: their own row has them all the same) */
  double upFrom = ((double)time(NULL) - upDays * 86400) * 1000;
  CwPick *picks = NULL;
  int n = 0, cap = 0, older = 0;
  const cJSON *it;
  cJSON_ArrayForEach(it, lib) {
    const cJSON *s = js_obj(it, "state");
    const char *ty = js_str(it, "type", "");
    if (!strcmp(ty, "other") || (js_bool(it, "removed", 0) && !js_bool(it, "temp", 0)))
      continue;
    double to = js_num(s, "timeOffset", 0), d = js_num(s, "duration", 0);
    int up = to <= 0 || (d > 0 && to > d * 0.96); /* finished: a series may still have its next episode to show */
    if (up && strcmp(ty, "series"))
      continue;
    if (nextOnly && !up)
      continue;
    if (!js_str(it, "name", "")[0])
      continue;
    double watched = sb_iso_ms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched"));
    /* WeTrakr's dates of its episodes come first, so that both accounts have the same row: Stremio keeps one date for a
       series, and marking an old episode makes it today. Where WeTrakr does not have every episode the later date
       counts, and an episode played in the last day WeTrakr may not have yet */
    if (up && !(d > 0 && watched > ((double)time(NULL) - 86400) * 1000)) {
      int all;
      double there = sb_wt_watched_ms(s, &all);
      if (there > 0 && (all || there > watched)) {
        older += watched > upFrom && there <= upFrom;
        watched = there;
      }
    }
    if (up && !(watched > 0 && watched > upFrom))
      continue;
    /* Marked watched and never played here, as Nuvio's own app and WeTrakr's history leave it: one that is saved goes
       on from its last mark */
    if (up && !js_str(s, "video_id", "")[0] && (js_bool(it, "removed", 0) || !lib_seen(it)))
      continue;
    if (cw_dismissed(it, dismissed))
      continue;
    int anime = (noAnime || base == LIB_CW_ANIME) && lib_item_is_anime(it);
    int want;
    if (base == LIB_CW_SERIES)
      want = !strcmp(ty, "series") && !(noAnime && anime);
    else if (base == LIB_CW_MOVIES)
      want = !strcmp(ty, "movie") && !(noAnime && anime);
    else if (base == LIB_CW_ANIME)
      want = anime;
    else
      want = !(noAnime && anime);
    if (!want)
      continue;
    if (n == cap) {
      int ncap = cap ? cap * 2 : 32;
      CwPick *grow = realloc(picks, sizeof *picks * (size_t)ncap);
      if (!grow)
        break; /* out of memory: the ones found so far */
      picks = grow;
      cap = ncap;
    }
    double recency = watched > 0 ? watched : sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime"));
    picks[n++] = (CwPick){ .item = it, .watched = recency, .up = up };
  }
  if (n)
    qsort(picks, n, sizeof *picks, cmp_cw);
  /* the finished episodes' next ones, newest first (two asked for and UP_WORK of list reading per build, the rest on
     the next one); those without one are left out */
  int kept = 0, ups = 0;
  upBudget = 2;
  upWork = UP_WORK;
  upWaitN = upWaitAt = 0;
  time_t now = time(NULL);
  char without[1200] = "";
  size_t wl = 0;
  int nw = 0, say = nextOnly && debug_logs_on();
  for (int i = 0; i < n; i++) {
    int none = picks[i].up && (++ups > UP_MAX || !next_episode(picks[i].item, &picks[i]));
    if (say && (none || picks[i].airs)) {
      nw++;
      if (wl < sizeof without - 100)
        wl += (size_t)snprintf(
            without + wl, sizeof without - wl, "%s%.60s (%s)", wl ? ", " : "", js_str(picks[i].item, "name", ""),
            !none                                                        ? "not out yet"
            : sb_meta_cached("series", js_str(picks[i].item, "_id", "")) ? "none left"
                                                                         : "none known, no list in memory");
    }
    if (none)
      continue;
    if (picks[i].airs && !js_str(js_obj(picks[i].item, "state"), "video_id", "")[0])
      continue; /* (no episode played to open while it waits) */
    if (picks[i].airs) { /* its next episode is not out yet */
      int days;
      time_t change = sb_airs_change(now, picks[i].airs);
      if (upcoming)
        cw_due(change);
      if (!upcoming || !sb_airs_in(now, picks[i].airs, &days))
        continue;
      soon++;
    } else if (picks[i].up && noNext)
      continue;
    picks[kept++] = picks[i];
  }
  n = kept;
  if (soon)
    qsort(picks, (size_t)n, sizeof *picks, cmp_cw_airs);
  up_settle();
  out->items = calloc(n ? n : 1, sizeof(Item));
  if (!out->items)
    n = 0;
  out->n = n;
  out->total = n;
  for (int i = 0; i < n; i++) {
    item_from_lib(&out->items[i], picks[i].item);
    out->items[i].cw = 1;
    out->items[i].anime = base == LIB_CW_ANIME;
    if (picks[i].up) { /* the next episode, from the start: no progress */
      if (picks[i].airs) /* (nothing to play yet: videoId stays the finished episode's) */
        out->items[i].airs = sb_airs_in(now, picks[i].airs, &out->items[i].airsN);
      else
        copy_str(out->items[i].videoId, sizeof out->items[i].videoId, picks[i].next);
      out->items[i].progress = out->items[i].left = 0;
      out->items[i].up = 1;
      out->items[i].upSe = picks[i].se;
      out->items[i].upEp = picks[i].ep;
    }
  }
  if (say)
    next_log(out, without, nw, older);
  free(picks);
  return n;
}
int lib_cw_items(ItemList *out) {
  return lib_cw_items_k(out, LIB_CW_ALL);
}
/* The place goes from the account, or its other devices and the service's own app would still show the title: Stremio's
   does for as long as there is one. state.cwOff says since when, for a series: without a place it would show its next
   episode there */
static void cw_clear(cJSON *s, double at) {
  cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
  cJSON_AddNumberToObject(s, "timeOffset", 0);
  if (at > 0)
    stamp_num(s, "cwOff", at);
}
int lib_cw_remove(const char *id) {
  cJSON *l = lib_get(id), *state = cJSON_GetObjectItemCaseSensitive(l, "state");
  if (!state)
    return 0;
  id = js_str(l, "_id", id); /* (the row looks it up under the real one) */
  cJSON *dismissed = store_branch("cwDismissed", 0);
  if (!dismissed)
    return 0;
  double now = (double)time(NULL) * 1000;
  double watched = sb_iso_ms(cJSON_GetObjectItemCaseSensitive(state, "lastWatched"));
  cJSON *mark = cJSON_CreateObject();
  if (!mark)
    return 0;
  int saved =
      cJSON_AddNumberToObject(mark, "at", watched > now ? watched : now) &&
      cJSON_AddNumberToObject(mark, "offset", js_num(state, "timeOffset", 0)) &&
      cJSON_AddStringToObject(mark, "vid", js_str(state, "video_id", "")) &&
      (cJSON_GetObjectItemCaseSensitive(dismissed, id) ? cJSON_ReplaceItemInObjectCaseSensitive(dismissed, id, mark)
                                                       : cJSON_AddItemToObject(dismissed, id, mark));
  if (!saved) {
    cJSON_Delete(mark);
    return 0;
  }
  store_set_node("cwDismissed", dismissed);
  cw_clear(state, js_num(mark, "at", now));
  lib_save(l);
  lib_invalidate();
  return 1;
}
void lib_cw_settle(void) {
  cwother_settle();
  const cJSON *dismissed = store_node("cwDismissed");
  cJSON *it, *sent = cJSON_CreateArray();
  int n = 0, off = 0, done = 0, playing = player_open();
  cJSON_ArrayForEach(it, lib_arr()) {
    cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
    double to = js_num(s, "timeOffset", 0), d = js_num(s, "duration", 0), at;
    if (to <= 0 || playing || iptv_is_id(js_str(it, "_id", "")))
      continue;
    if ((at = cw_off_ms(it, dismissed)) > 0)
      off++;
    /* in its last minutes: finished for this row, and for Nuvio's app, but not for Stremio's */
    else if (!acct_is_nuvio() && d > 0 && to > d * 0.96 &&
             (!strcmp(js_str(it, "type", ""), "series") || lib_movie_watched(it)))
      done++;
    else
      continue;
    cw_clear(s, at);
    char iso[40];
    next_mtime(it, iso, sizeof iso);
    set_str(it, "_mtime", iso);
    lib_note_change(it);
    cJSON_AddItemReferenceToArray(sent, it);
    SB_DEBUG_LOG("[lib] its place goes from the account (%s): %s\n",
                 at > 0 ? "removed from Continue Watching" : "finished", js_str(it, "name", js_str(it, "_id", "")));
    if (++n == 100)
      break; /* (the rest after the next sync) */
  }
  if (n) {
    fprintf(stderr, "[lib] places taken out of the account: %d removed from Continue Watching, %d finished\n", off,
            done);
    libVer++;
    store_set_node("lib", store_node("lib"));
    lib_push(sent);
    lib_invalidate();
  }
  cJSON_Delete(sent);
}
int lib_cw_put_back(const char *id, int only_ask) {
  cJSON *l = lib_get(id), *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  cJSON *dismissed = l ? store_node("cwDismissed") : NULL;
  id = js_str(l, "_id", id);
  if (!dismissed || !cJSON_GetObjectItemCaseSensitive(dismissed, id))
    return 0;
  if (!only_ask) {
    const cJSON *mark = cJSON_GetObjectItemCaseSensitive(dismissed, id);
    double to = js_num(mark, "offset", 0);
    int off = cJSON_HasObjectItem(s, "cwOff");
    cJSON_DeleteItemFromObjectCaseSensitive(s, "cwOff");
    if (to > 0 && js_num(s, "timeOffset", 0) <= 0 && !strcmp(js_str(s, "video_id", ""), js_str(mark, "vid", ""))) {
      cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
      cJSON_AddNumberToObject(s, "timeOffset", to);
      set_watched_now(s); /* (later than the removal, which other devices may have by now) */
      off = 1;
    }
    if (off)
      lib_save(l);
    cJSON_DeleteItemFromObjectCaseSensitive(dismissed, id);
    store_set_node("cwDismissed", dismissed);
    lib_invalidate();
  }
  return 1;
}
int lib_watch_again_items(ItemList *out, int noAnime, int max) {
  *out = (ItemList){ 0 };
  const cJSON *lib = lib_arr(), *it;
  int count = cJSON_GetArraySize(lib);
  if (count <= 0 || max <= 0)
    return 0;
  struct WatchPick {
    const cJSON *item;
    double watched;
  } *picks = calloc((size_t)max, sizeof *picks);
  if (!picks)
    return 0;
  int n = 0;
  double cutoff = ((double)time(NULL) - 60.0 * 24 * 60 * 60) * 1000;
  cJSON_ArrayForEach(it, lib) {
    const char *type = js_str(it, "type", "");
    const char *id = js_str(it, "_id", "");
    if (strcmp(type, "movie") || !id[0] || !js_str(it, "name", "")[0] || (noAnime && lib_item_is_anime(it)) ||
        !lib_movie_watched(it))
      continue;
    const cJSON *s = js_obj(it, "state");
    double watched = sb_iso_ms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched"));
    if (watched <= 0 || watched >= cutoff || (n == max && watched <= picks[n - 1].watched))
      continue;
    int at = n < max ? n++ : n - 1;
    while (at > 0 && watched > picks[at - 1].watched) {
      picks[at] = picks[at - 1];
      at--;
    }
    picks[at] = (struct WatchPick){ it, watched };
  }
  if (n > 0 && (out->items = calloc((size_t)n, sizeof *out->items))) {
    out->n = out->total = n;
    for (int i = 0; i < n; i++) {
      Item *item = &out->items[i];
      item_from_lib(item, picks[i].item);
      copy_str(item->videoId, sizeof item->videoId, item->id);
      item->progress = item->left = 0;
    }
  }
  free(picks);
  return out->n;
}
int lib_cw_info(const Item *it, CwInfo *out) {
  return lib_cw_info_node(lib_get(it->id), it, out);
}
int lib_cw_info_node(const cJSON *l, const Item *it, CwInfo *out) {
  const cJSON *s = js_obj(l, "state");
  if (!s)
    return 0;
  double to = js_num(s, "timeOffset", 0), d = js_num(s, "duration", 0);
  if (!(to > 0) || !(d > 0) || to > d * 0.96)
    return 0;
  const char *vid = js_str(s, "video_id", "");
  if (!strcmp(it->type, "series") && !*vid)
    return 0;
  vid = lib_vid(l);
  copy_str(out->vid, sizeof out->vid, *vid ? vid : it->id);
  out->pct = (float)(to / d);
  out->leftMin = (float)((d - to) / 60000.0);
  return 1;
}
/* the item's times are whole milliseconds: Stremio's own apps cannot read a fraction and leave the whole title out */
static double whole_ms(double ms) {
  return ms > 0 && ms < 1e15 ? floor(ms + 0.5) : 0;
}
static char progId[64];
static Uint32 progPushT;
void lib_set_progress(const char *id, const Item *it, const char *vid, double to, double dur, int force) {
  if (addon_id_lost(id) || (vid && addon_id_lost(vid)))
    return;
  cJSON *l = lib_get(id);
  if (!l && !(l = lib_new_item(it)))
    return;
  if (to > 0 && js_bool(l, "removed", 0) && !js_bool(l, "temp", 0)) {
    cJSON_DeleteItemFromObjectCaseSensitive(l, "temp");
    cJSON_AddBoolToObject(l, "temp", 1);
  }
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  if (!s) {
    s = cJSON_CreateObject();
    cJSON_AddItemToObject(l, "state", s);
  }
  if (it && !strcmp(it->id, id)) { /* its pictures and name from the title playing now: art kept wrong once (a title
                                      cast over another) is put right */
    const char *k[4] = { "name", "poster", "background", "logo" },
               *v[4] = { it->name, it->poster, it->background, it->logo };
    for (int i = 0; i < 4; i++)
      if (v[i][0] && strcmp(js_str(l, k[i], ""), v[i])) {
        cJSON_DeleteItemFromObjectCaseSensitive(l, k[i]);
        cJSON_AddStringToObject(l, k[i], v[i]);
      }
  }
  cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
  cJSON_AddNumberToObject(s, "timeOffset", whole_ms(to));
  cJSON_DeleteItemFromObjectCaseSensitive(s, "duration");
  cJSON_AddNumberToObject(s, "duration", whole_ms(dur));
  cJSON_DeleteItemFromObjectCaseSensitive(s, "video_id");
  char *longVid = vid ? addon_id_full(vid) : NULL;
  cJSON_AddStringToObject(s, "video_id", longVid ? longVid : vid ? vid : "");
  free(longVid);
  set_watched_now(s);
  cJSON_DeleteItemFromObjectCaseSensitive(s, "cwOff");
  cJSON *dismissed = store_node("cwDismissed");
  const char *key = js_str(l, "_id", id);
  if (to > 0 && cJSON_GetObjectItemCaseSensitive(dismissed, key)) {
    cJSON_DeleteItemFromObjectCaseSensitive(dismissed, key);
    store_set_node("cwDismissed", dismissed);
  }
  /* kept here every time; sent to the account at most once a minute, and at a pause, the close and the end
     (the sync picks up anything that did not go) */
  int push = force || strcmp(progId, id) || SDL_GetTicks() - progPushT >= 60000;
  if (push) {
    copy_str(progId, sizeof progId, id);
    progPushT = SDL_GetTicks();
  }
  /* (the place while playing reaches the disk within a minute; at a pause, the close or the end at once) */
  lib_store(l, push, !force);
  if (force && libHooks)
    libHooks->progress();
}

void lib_ep_watched_map(const cJSON *lit, const cJSON *videos, int *flags) {
  sb_watched_map(lit, videos, flags);
}
/* the marks into the item's shared bitfield (core/upnext.c); 0: no memory, nothing changed */
static int ep_encode(cJSON *s, const cJSON *videos, const int *flags) {
  char *bits = sb_watched_bits(videos, flags);
  if (!bits)
    return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(s, "watched");
  cJSON_AddStringToObject(s, "watched", bits);
  cJSON_DeleteItemFromObjectCaseSensitive(s, "watchedEpisodes");
  free(bits);
  return 1;
}
static int cmp_idp(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}
void lib_set_eps_watched(cJSON *lit, const cJSON *videos, const char **epIds, int n, int on) {
  int nv = cJSON_GetArraySize(videos);
  int *flags = calloc(nv ? nv : 1, sizeof *flags), *before = calloc(nv ? nv : 1, sizeof *before);
  const char **ids = malloc(sizeof *ids * (size_t)(n > 0 ? n : 1)); /* sorted: a whole series can be a few thousand */
  if (!flags || !before || !ids) {
    free(flags);
    free(before);
    free(ids);
    return;
  }
  lib_ep_watched_map(lit, videos, flags);
  memcpy(before, flags, (size_t)nv * sizeof *flags);
  for (int i = 0; i < n; i++)
    ids[i] = epIds[i];
  qsort(ids, (size_t)n, sizeof *ids, cmp_idp);
  int k = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    const char *id = js_str(v, "id", "");
    if (bsearch(&id, ids, (size_t)n, sizeof *ids, cmp_idp))
      flags[k] = on;
    k++;
  }
  cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  if (!ep_encode(s, videos, flags)) {
    free(ids);
    free(flags);
    free(before);
    return;
  }
  if (acct_is_nuvio()) {
    cJSON *ne = cJSON_GetObjectItemCaseSensitive(s, "nvEps");
    if (!cJSON_IsArray(ne)) {
      cJSON_DeleteItemFromObjectCaseSensitive(s, "nvEps");
      ne = cJSON_AddArrayToObject(s, "nvEps");
    }
    /* Nuvio's watched rows come from this list: each episode of the list in hand set to its flag, and the marks of
       episodes this list does not have (an addon's shorter list, a season it leaves out) kept as they were */
    int k2 = 0;
    const cJSON *v2;
    cJSON_ArrayForEach(v2, videos) {
      const cJSON *se = cJSON_GetObjectItemCaseSensitive(v2, "season"),
                  *ep = cJSON_GetObjectItemCaseSensitive(v2, "episode");
      if (cJSON_IsNumber(se) && cJSON_IsNumber(ep) && se->valuedouble >= 0) {
        char key[24];
        snprintf(key, sizeof key, "%d:%d", (int)se->valuedouble, (int)ep->valuedouble);
        int at = -1, i = 0;
        const cJSON *e;
        cJSON_ArrayForEach(e, ne) {
          if (at < 0 && cJSON_IsString(e) && !strcmp(e->valuestring, key))
            at = i;
          i++;
        }
        const char *vid = js_str(v2, "id", "");
        int named = bsearch(&vid, ids, (size_t)n, sizeof *ids, cmp_idp) != NULL;
        if (flags[k2] && at < 0 && se->valuedouble > 0) /* (a special is never added, as before; one synced in can go) */
          cJSON_AddItemToArray(ne, cJSON_CreateString(key));
        else if (!flags[k2] && at >= 0) {
          cJSON_DeleteItemFromArray(ne, at);
          if (named)
            mark_mine(s, key, 0);
        }
        if (on && named && (at >= 0 || se->valuedouble > 0))
          mark_mine(s, key, 1);
      }
      k2++;
    }
  }
  free(ids);
  if (on) {
    set_watched_now(s);
    const char *cur = js_str(s, "video_id", "");
    for (int i = 0; i < n; i++)
      if (!strcmp(epIds[i], cur)) {
        cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
        cJSON_AddNumberToObject(s, "timeOffset", 0);
      }
  }
  if (libHooks)
    libHooks->episodes(lit, videos, before, flags, on != 0);
  if (lib_marked)
    lib_marked(lit, videos, flags, epIds, n, on != 0);
  free(flags);
  free(before);
  lib_save(lit);
}
void lib_set_movie_watched(cJSON *lit, int on) {
  cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  if (!s)
    return;
  int plays = (int)js_num(s, "timesWatched", 0), flagged = (int)js_num(s, "flaggedWatched", 0);
  if (on) {
    double tw = js_num(s, "timesWatched", 0) + 1;
    cJSON_DeleteItemFromObjectCaseSensitive(s, "timesWatched");
    cJSON_AddNumberToObject(s, "timesWatched", tw);
    mark_mine(s, "film", 1);
    set_watched_now(s);
    cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
    cJSON_AddNumberToObject(s, "timeOffset", 0);
  } else {
    if (js_num(s, "timesWatched", 0) > 0)
      mark_mine(s, "film", 0);
    cJSON_DeleteItemFromObjectCaseSensitive(s, "timesWatched");
    cJSON_AddNumberToObject(s, "timesWatched", 0);
    cJSON_DeleteItemFromObjectCaseSensitive(s, "flaggedWatched");
    cJSON_AddNumberToObject(s, "flaggedWatched", 0);
  }
  cJSON_DeleteItemFromObjectCaseSensitive(s, "watchedEpisodes");
  if (libHooks)
    libHooks->movie(lit, on != 0, plays, flagged);
  if (lib_marked)
    lib_marked(lit, NULL, NULL, NULL, 0, on != 0);
  lib_save(lit);
}
int lib_movie_watched(const cJSON *l) {
  const cJSON *s = js_obj(l, "state");
  if (!s)
    return 0;
  if (js_num(s, "timesWatched", 0) > 0)
    return 1;
  const cJSON *we = js_arr(s, "watchedEpisodes"), *e;
  const char *id = js_str(l, "_id", "");
  if (we)
    cJSON_ArrayForEach(e, we)
      if (cJSON_IsString(e) && !strcmp(e->valuestring, id))
        return 1;
  return 0;
}
int lib_seen(const cJSON *l) {
  const cJSON *s = js_obj(l, "state");
  if (!s)
    return 0;
  if (!strcmp(js_str(l, "type", ""), "movie"))
    return lib_movie_watched(l); /* (as the badge: flaggedWatched alone stays set after Stremio's "unwatched") */
  /* the cheap marks first: the bitfield is a base64 + zlib decode */
  return js_num(s, "timesWatched", 0) > 0 || js_num(s, "flaggedWatched", 0) > 0 || js_num(s, "timeOffset", 0) > 0 ||
         js_num(s, "overallTimeWatched", 0) > 0 || cJSON_GetArraySize(js_arr(s, "watchedEpisodes")) > 0 ||
         cJSON_GetArraySize(js_arr(s, "nvEps")) > 0 || sb_watched_bits_any(js_str(s, "watched", ""));
}
/* an episode that counts for "seen them all": a real season's, not out later (a future date or TBA; one with no date
   counts, as the title page shows it playable). The same rule for the check and for marking a series watched, so the
   two always agree */
static int ep_aired(const cJSON *v) {
  /* a missing season is left out here too (not only season 0): it is not a special, but it does not count for "seen
     them all" either, and that is kept as it was */
  return cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(v, "season")) && !sb_video_special(v) &&
         !sb_video_unreleased(v);
}
int lib_series_watched(const cJSON *l, const cJSON *videos) {
  const cJSON *s = js_obj(l, "state");
  if (!s || (!js_str(s, "watched", "")[0] && !js_arr(s, "watchedEpisodes") && !cJSON_GetArraySize(js_arr(s, "nvEps"))))
    return 0;
  if (!videos || !cJSON_GetArraySize(videos))
    return 0;
  int nv = cJSON_GetArraySize(videos);
  int *flags = calloc(nv ? nv : 1, sizeof *flags);
  if (!flags)
    return 0;
  lib_ep_watched_map(l, videos, flags);
  /* every aired episode watched */
  int k = 0, n = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    if (ep_aired(v)) {
      n++;
      if (!flags[k]) {
        n = 0;
        break;
      }
    }
    k++;
  }
  free(flags);
  return n > 0;
}
/* the badge is asked for every card in every frame and a series' answer decodes its bitfield against every episode:
   it is kept per title until the library or the metadata cache moves (a series: also each minute, it counts only
   the episodes aired by now). A hit touches the metadata as the lookup did, so the titles on screen stay cached. */
typedef struct {
  char id[64];
  unsigned char series, on, caught;
  unsigned lv, mv, av;
  long mn;
  int slot;
  unsigned ss; /* a kept answer (mn -1): the store's serial it was read at */
  long long till; /* a kept answer: its next episode's release (0: none known) */
} WMemo;
static WMemo wMemo[256];
/* has the series ended? 1 yes, 0 still going, -1 can't tell. An announced episode (a future date or TBA) means it
   goes on; else the addon's "status" (Cinemeta: Continuing / Ended; Kitsu: current / finished); else releaseInfo's
   range ("2022-" still going, "2008-2013" over). A bare year says nothing. */
static int series_ended(const cJSON *meta, int *sure) { /* sure: its addon says so, or an episode has a date to come */
  *sure = 0;
  if (!meta)
    return -1;
  const cJSON *v;
  int tba = 0;
  cJSON_ArrayForEach(v, js_arr(meta, "videos")) {
    /* a missing season is skipped as well as season 0 (kept as it was; see ep_aired) */
    if (!cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(v, "season")) || sb_video_special(v) ||
        !sb_video_unreleased(v))
      continue;
    time_t at;
    if (!sb_video_is_tba(v) || (sb_video_release_at(v, &at) && at > time(NULL)))
      return *sure = 1, 0; /* an episode with a date still to come (also one still named TBA) */
    tba = 1; /* a TBA placeholder: weaker than the addon's own "Ended" (they linger), stronger than a year range */
  }
  static const char *END[] = { "ended", "canceled", "cancelled", "finished", "concluded", "completed" },
                    *ON[] = { "continuing", "returning series", "returning", "in production", "planned", "pilot",
                              "upcoming",   "current",          "airing",    "ongoing",       "releasing" };
  const char *st = js_str(meta, "status", "");
  for (size_t i = 0; i < sizeof END / sizeof *END; i++)
    if (!strcasecmp(st, END[i]))
      return *sure = 1;
  for (size_t i = 0; i < sizeof ON / sizeof *ON; i++)
    if (!strcasecmp(st, ON[i]))
      return *sure = 1, 0;
  if (tba)
    return 0;
  const char *r = js_str(meta, "releaseInfo", "");
  while (*r == ' ')
    r++;
  for (int i = 0; i < 4; i++)
    if (r[i] < '0' || r[i] > '9')
      return -1;
  r += 4;
  while (*r == ' ')
    r++;
  if (*r == '-')
    r++;
  else if (!strncmp(r, "\xe2\x80\x93", 3) || !strncmp(r, "\xe2\x80\x94", 3))
    r += 3; /* an en or em dash */
  else
    return -1;
  while (*r == ' ')
    r++;
  if (!*r)
    return 0;
  return r[0] >= '0' && r[0] <= '9' && r[1] >= '0' && r[1] <= '9' && r[2] >= '0' && r[2] <= '9' && r[3] >= '0' &&
                 r[3] <= '9'
             ? 1
             : -1;
}
int sb_series_ended(const cJSON *meta) {
  int sure;
  return series_ended(meta, &sure);
}
/* a series' last answer given from its episode list, by title: its own table (the memo's slots are shared by every
   card), 16 places looked at per title; when all are taken the oldest-hashed one is reused */
typedef struct {
  char id[64];
  unsigned stamp; /* the library item's _mtime, hashed: a change to that title (or another profile's copy) ends it */
  unsigned char on, caught;
  long long nextAir; /* the next episode's release (0: none known): past it, the kept answer no longer holds */
  long long at; /* when its episode list was last read */
  unsigned char begun; /* 0: its marks name no episode (not kept on disk) */
  int who; /* the account it was for: another's is good only for the very same marks */
  /* its addon does not say whether the series is over: Cinemeta is asked for that alone (over_tick) */
  unsigned char unsure, over; /* over: 0 not known, 1 it is, 2 it goes on */
  long long overAt; /* when it was asked */
} SKeep;
#define SKEEP_N 4096
static SKeep sKeep[SKEEP_N];
static unsigned ansVer = 1; /* moves when an answer, or what is one title, changed */
/* The answers outlive a restart ("seriesKept"), so the badges and My List's filters are right at once and a series'
   list is only asked for again after SKEEP_DAYS (a new season may have been announced). An answer not renewed for
   SKEEP_DROP_DAYS is let go. */
#define SKEEP_DAYS 3
#define SKEEP_DROP_DAYS 90
static int skLoaded, skDirty;
static Uint32 skAt; /* when skDirty was set, or the last write */
/* what the watched answer rests on, hashed: the item's _mtime and its watched marks (a Nuvio sync changes "nvEps"
   without the _mtime) */
static unsigned stamp_str(unsigned h, const char *p) {
  for (; p && *p; p++)
    h = (h ^ (unsigned char)*p) * 16777619u;
  return (h ^ 0xff) * 16777619u;
}
static unsigned lib_stamp(const cJSON *l) {
  const cJSON *m = cJSON_GetObjectItemCaseSensitive(l, "_mtime"), *s = js_obj(l, "state"), *e;
  char b[64];
  if (cJSON_IsNumber(m))
    snprintf(b, sizeof b, "%.0f", m->valuedouble);
  else
    snprintf(b, sizeof b, "%s", cJSON_IsString(m) && m->valuestring ? m->valuestring : "");
  unsigned h = stamp_str(2166136261u, b);
  h = stamp_str(h, js_str(s, "watched", ""));
  cJSON_ArrayForEach(e, js_arr(s, "nvEps"))
    h = stamp_str(h, cJSON_IsString(e) ? e->valuestring : "");
  cJSON_ArrayForEach(e, js_arr(s, "watchedEpisodes"))
    h = stamp_str(h, cJSON_IsString(e) ? e->valuestring : "");
  snprintf(b, sizeof b, "%.0f|%.0f", js_num(s, "timesWatched", 0), js_num(s, "flaggedWatched", 0));
  h = stamp_str(h, b);
  return h ? h : 1;
}
static SKeep *skeep_slot(const char *id) {
  unsigned h = 2166136261u;
  for (const char *p = id; *p; p++)
    h = (h ^ (unsigned char)*p) * 16777619u;
  for (int k = 0; k < 32; k++) {
    SKeep *e = &sKeep[(h + k) & (SKEEP_N - 1)];
    if (!e->id[0] || !strcmp(e->id, id))
      return e;
  }
  return &sKeep[h & (SKEEP_N - 1)];
}
static SKeep *skeep_at(const char *id) {
  if (!skLoaded) {
    skLoaded = 1;
    const cJSON *e;
    cJSON_ArrayForEach(e, store_node("seriesKept")) {
      unsigned stamp;
      int on, caught;
      long long air, at;
      int unsure = 0, over = 0, n;
      long long overAt = 0;
      if (!e->string || !e->string[0] || !cJSON_IsString(e) ||
          (n = sscanf(e->valuestring, "%u %d %d %lld %lld %d %d %lld", &stamp, &on, &caught, &air, &at, &unsure, &over,
                      &overAt)) < 5)
        continue;
      if (n < 8 && caught == 1) /* kept before it was told whether its addon knew: its list is read again */
        at = SDL_min(at, (long long)time(NULL) - SKEEP_DAYS * 86400LL);
      SKeep *k = skeep_slot(e->string);
      copy_str(k->id, sizeof k->id, e->string);
      k->stamp = stamp;
      k->on = on == 1;
      k->caught = caught == 1;
      k->nextAir = air;
      k->at = at;
      k->begun = 1;
      k->who = acctGen;
      k->unsure = unsure == 1;
      k->over = (unsigned char)(over == 1 || over == 2 ? over : 0);
      k->overAt = overAt;
    }
  }
  return skeep_slot(id);
}
static void skeep_changed(void) {
  if (!skDirty)
    skAt = SDL_GetTicks();
  skDirty = 1;
}
void lib_answers_save(void) {
  if (!skDirty)
    return;
  skDirty = 0;
  cJSON *o = cJSON_CreateObject();
  if (!o)
    return;
  long long old = (long long)time(NULL) - SKEEP_DROP_DAYS * 86400LL;
  for (int i = 0; i < SKEEP_N; i++) {
    const SKeep *k = &sKeep[i];
    char v[160];
    if (!k->id[0] || !k->begun || k->at < old)
      continue;
    snprintf(v, sizeof v, "%u %d %d %lld %lld %d %d %lld", k->stamp, k->on, k->caught, k->nextAir, k->at, k->unsure,
             k->over, k->overAt);
    cJSON_AddStringToObject(o, k->id, v);
  }
  store_set_node("seriesKept", o);
}
void lib_forget_kept(void) {
  store_remove("idAliases");
  aliasGen++;
  ansVer++;
  memset(sKeep, 0, sizeof sKeep);
  skDirty = 0;
  skLoaded = 1;
  store_remove("seriesKept");
}
int lib_series_fresh(const char *id) {
  const cJSON *l = lib_get(id);
  const SKeep *k = skeep_at(id);
  long long now = (long long)time(NULL);
  return l && !strcmp(k->id, id) && k->at <= now && now - k->at < SKEEP_DAYS * 86400LL &&
         (!k->nextAir || now < k->nextAir) && k->stamp == lib_stamp(l);
}
/* the answer from its episode list m, kept until its marks change or its next episode airs */
static SKeep *series_answer_make(const cJSON *l, const char *id, const cJSON *m, double age) {
  /* the next episode to air, read BEFORE the check with one clock: one airing in between counts in both (then the
     kept answer is looked at again at once). Specials count for nothing; a TBA with a date counts, as in the ended
     check */
  long long nextAir = 0, now = (long long)time(NULL);
  const cJSON *v;
  cJSON_ArrayForEach(v, js_arr(m, "videos")) {
    time_t at;
    /* js_num with 0: a missing season is skipped here as well as season 0 (not sb_video_special on purpose) */
    if (js_num(v, "season", 0) && sb_video_release_at(v, &at) && at > now && (!nextAir || (long long)at < nextAir))
      nextAir = (long long)at;
  }
  int all = lib_series_watched(l, js_arr(m, "videos"));
  SKeep *k = skeep_at(id);
  if (strcmp(k->id, id)) { /* (another title's place) */
    k->over = 0;
    k->overAt = 0;
  }
  int sure, ended = series_ended(m, &sure) == 1;
  if (!ended && !sure && k->over == 1)
    ended = 1;
  int on = all && ended, caught = all && !on; /* a show still going (or one we can't tell) is never "watched" */
  unsigned stamp = lib_stamp(l);
  long long at = now - (long long)age;
  int same = !strcmp(k->id, id) && k->begun;
  /* the other account's answer for other marks was none here (lib_series_answer): one like it is news all the same, or
     My List waits for it for good */
  if (!same || (k->who != acctGen && k->stamp != stamp) || k->on != on || k->caught != caught)
    ansVer++;
  if (!same || k->stamp != stamp || k->on != on || k->caught != caught || k->nextAir != nextAir || k->unsure != !sure ||
      at - k->at > 86400)
    skeep_changed(); /* (the time alone is worth a write once a day) */
  copy_str(k->id, sizeof k->id, id);
  k->stamp = stamp;
  k->on = (unsigned char)on;
  k->caught = (unsigned char)caught;
  k->nextAir = nextAir;
  k->at = at;
  k->begun = 1;
  k->who = acctGen;
  k->unsure = (unsigned char)!sure;
  if (caught)
    SB_DEBUG_LOG(
        "[lib] %s: watched as far as it is out, its addon does not call it over: status \"%s\", years \"%s\"%s\n", id,
        js_str(m, "status", ""), js_str(m, "releaseInfo", ""), nextAir ? ", an episode to come" : "");
  return k;
}
static int series_marks(const cJSON *l) {
  const cJSON *s = js_obj(l, "state");
  return s && (js_str(s, "watched", "")[0] || cJSON_GetArraySize(js_arr(s, "watchedEpisodes")) ||
               cJSON_GetArraySize(js_arr(s, "nvEps")));
}
static void series_answer_keep(const char *id, const cJSON *m, double age) {
  const cJSON *l = lib_get(id);
  if (l && series_marks(l))
    series_answer_make(l, id, m, age);
}
int lib_series_answer(const cJSON *l, int *on, int *caught, int *begun) {
  *on = *caught = 0;
  if (!series_marks(l)) {
    *begun = lib_seen(l);
    return 2; /* no episode marked: no list is needed to say so */
  }
  const char *id = js_str(l, "_id", "");
  SKeep *k = skeep_at(id);
  int same = !strcmp(k->id, id), exact = same && k->stamp == lib_stamp(l),
      aired = exact && k->nextAir && (long long)time(NULL) >= k->nextAir;
  *begun = 1;
  if (!exact || aired) {
    int slot = meta_slot("series", id);
    if (slot >= 0) {
      k = series_answer_make(l, id, metaMem[slot].meta, meta_age("series", id));
      exact = 1;
      aired = 0;
    } else if (!exact && !lib_seen(l)) { /* (marks that name no episode; looked at once, they are packed) */
      copy_str(k->id, sizeof k->id, id);
      k->stamp = lib_stamp(l);
      k->on = k->caught = k->begun = k->unsure = k->over = 0;
      k->overAt = 0;
      k->nextAir = 0;
      k->at = (long long)time(NULL);
      exact = 1;
    }
  }
  if (aired)
    return 2; /* an episode came out since: neither, whatever its list says */
  if (!exact && !(same && k->begun && k->who == acctGen))
    return 0;
  *on = k->on;
  *caught = k->caught;
  *begun = k->begun || !exact;
  return exact ? 2 : 1; /* (1: what it was before its marks changed, until its list is read) */
}
static WMemo *lib_item_memo_at(const Item *it, const cJSON *node, int known) {
  int series = !strcmp(it->type, "series");
  time_t now = time(NULL);
  long mn = series ? (long)(now / 60) : 0;
  unsigned h = 2166136261u;
  for (const char *p = it->id; *p; p++)
    h = (h ^ (unsigned char)*p) * 16777619u;
  WMemo *w = NULL;
  for (int k = 0; k < 8; k++) {
    WMemo *e = &wMemo[(h + k) & 255];
    if (!e->id[0] || (!strcmp(e->id, it->id) && e->series == series)) {
      w = e;
      break;
    }
  }
  if (!w)
    w = &wMemo[h & 255];
  /* a kept answer holds while nothing in the store moved and its next episode has not aired */
  int kept = w->mn == -1 && w->ss == store_serial() && (!w->till || (long long)now < w->till);
  if (w->id[0] && w->lv == libVer && w->mv == metaVer && w->av == ansVer && (w->mn == mn || kept) &&
      !strcmp(w->id, it->id) && w->series == series) {
    if (w->slot >= 0)
      metaMem[w->slot].use = ++metaUse;
    return w;
  }
  const cJSON *l = known ? node : lib_get(it->id);
  int on = 0, caught = 0, begun, slot = -1;
  long long till = 0;
  if (l && series) {
    int sure = lib_series_answer(l, &on, &caught, &begun);
    slot = meta_slot("series", it->id);
    if (slot < 0 && sure == 2 && series_marks(l)) {
      const SKeep *k = skeep_at(it->id);
      till = k->nextAir > now ? k->nextAir : 0;
      mn = -1;
    }
  } else if (l)
    on = lib_movie_watched(l);
  copy_str(w->id, sizeof w->id, it->id);
  w->series = (unsigned char)series;
  w->on = (unsigned char)on;
  w->caught = (unsigned char)caught;
  w->lv = libVer;
  w->mv = metaVer;
  w->av = ansVer;
  w->mn = mn;
  w->slot = slot;
  w->ss = store_serial();
  w->till = till;
  return w;
}
/* ---- the answers looked for in the background ----
   What My List and the badges need and only a title's details say: whether a series' episodes are all watched, and
   which IMDb title a film or series of another catalogue is. The library is gone through a few titles a frame, and
   those without an answer are asked for ASK_MAX at a time, their details read and let go (the 40 kept in memory are
   the screens'). Nothing is asked while something plays, and one at a time while the remote is in use. */
#define ASK_MAX 5
#define ASK_AGAIN_S 600 /* one that gave nothing: not before this */
#define ASK_DOWN 8 /* this many in a row gave nothing: no network, most likely; one at a time is tried each minute */
typedef struct {
  char type[8], id[64];
  int unknown;
} Ask;
static struct {
  Ask *q;
  int n, cap, head;
  int on, at; /* the walk: going, the title it is at */
  unsigned lv, gen;
  Uint32 walked; /* when it last ended */
  struct {
    Ask a;
    int busy;
  } out[ASK_MAX];
  int nout, bad, down;
  Uint32 downT;
  long minute;
  struct {
    unsigned long long key;
    Uint32 t;
  } tried[1024]; /* those that gave nothing */
} asks;
static int ask_failed(const char *type, const char *id) {
  unsigned long long key = alias_key(type, "_", id);
  unsigned i = (unsigned)(key ^ key >> 32) & 1023;
  return asks.tried[i].key == key && SDL_GetTicks() - asks.tried[i].t < ASK_AGAIN_S * 1000u;
}
int lib_answer_coming(const char *id) {
  return !asks.down && !ask_failed("series", id);
}
int lib_answers_busy(void) {
  return !asks.down && (asks.on || asks.nout || asks.head < asks.n || aliasNew);
}
unsigned lib_answers_version(void) {
  return ansVer;
}
static void ask_add(const char *type, const char *id, int unknown) {
  if (strlen(id) >= sizeof asks.q->id || ask_failed(type, id))
    return;
  if (asks.n == asks.cap) {
    int cap = asks.cap ? asks.cap * 2 : 64;
    Ask *q = realloc(asks.q, (size_t)cap * sizeof *q);
    if (!q)
      return;
    asks.q = q;
    asks.cap = cap;
  }
  Ask *a = &asks.q[asks.n++];
  copy_str(a->type, sizeof a->type, type);
  copy_str(a->id, sizeof a->id, id);
  a->unknown = unknown;
}
static void ask_done(cJSON *m, void *ud) {
  int i = (int)(size_t)ud;
  Ask a = asks.out[i].a;
  asks.out[i].busy = 0;
  asks.nout--;
  if (cJSON_IsObject(m)) {
    asks.bad = 0;
    if (asks.down) {
      asks.down = 0;
      ansVer++;
    }
    id_alias_record(a.type, a.id, m);
    if (!strcmp(a.type, "series")) {
      lib_meta_enrich(a.type, a.id, m);
      series_answer_keep(a.id, m, quietAge);
    }
    return;
  }
  unsigned long long key = alias_key(a.type, "_", a.id);
  unsigned k = (unsigned)(key ^ key >> 32) & 1023;
  asks.tried[k].key = key;
  asks.tried[k].t = SDL_GetTicks();
  if (a.unknown)
    ansVer++;
  if (quietHeard)
    asks.bad = 0;
  else if (++asks.bad >= ASK_DOWN) {
    if (!asks.down)
      ansVer++;
    asks.down = 1;
    asks.downT = SDL_GetTicks();
  }
}
static void ask_walk(void) { /* a few titles a frame, by their number: the library may change between two */
  const cJSON *lib = lib_arr(), *x = lib ? lib->child : NULL;
  int i = 0, left = 64;
  for (; x && i < asks.at; x = x->next)
    i++;
  for (; x && left; x = x->next, left--) {
    const char *type = js_str(x, "type", ""), *id = js_str(x, "_id", "");
    int series = !strcmp(type, "series");
    asks.at++;
    if ((!series && strcmp(type, "movie")) || (js_bool(x, "removed", 0) && !js_bool(x, "temp", 0)) || iptv_is_id(id))
      continue;
    int on, caught, begun, sure = series ? lib_series_answer(x, &on, &caught, &begun) : 2;
    if (series && series_marks(x) && begun && !lib_series_fresh(id))
      ask_add(type, id, sure < 2);
    else if (id_wants_alias(id) && aliasIx.n < ID_ALIAS_MAX && alias_ready() && !alias_of(type, id))
      ask_add(type, id, 0);
  }
  if (!x) {
    asks.on = 0;
    asks.walked = SDL_GetTicks();
  }
}
static int ask_next(Ask *a) { /* the unknown ones first */
  int at = -1;
  for (int i = asks.head; i < asks.n && at < 0; i++)
    if (asks.q[i].unknown)
      at = i;
  if (at < 0 && asks.head < asks.n)
    at = asks.head;
  if (at < 0)
    return 0;
  *a = asks.q[at];
  asks.q[at] = asks.q[asks.head++];
  return 1;
}
/* a series watched to its last episode counts as watched once it is over. An addon that does not say whether it is
   ("status", or both years) left every such series In progress: Cinemeta is asked, a few at a time, again after
   OVER_GOES_DAYS when it goes on and OVER_DAYS when it is over (it may have been taken up again) */
#define OVER_GOES_DAYS 3
#define OVER_DAYS 30
static struct {
  int at, n;
  Uint32 rest; /* until then, not asked (no answer came) */
  int resting;
} over;
static void on_over(int st, const unsigned char *b, size_t n, void *ud) {
  char *id = ud;
  (void)n;
  over.n--;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *m = cJSON_GetObjectItemCaseSensitive(j, "meta");
  SKeep *k = skeep_at(id);
  if (st <= 0 || st == 429 || st >= 500) {
    over.resting = 1;
    over.rest = SDL_GetTicks() + ASK_AGAIN_S * 1000u;
    if (!strcmp(k->id, id))
      k->overAt = 0;
  } else if (!strcmp(k->id, id)) {
    int is = series_ended(m, &(int){ 0 }) == 1;
    k->over = is ? 1 : 2;
    k->overAt = (long long)time(NULL);
    if (k->unsure && (is ? k->caught : k->on)) {
      k->on = (unsigned char)is;
      k->caught = (unsigned char)!is;
      ansVer++;
    }
    skeep_changed();
    SB_DEBUG_LOG("[lib] %s: its addon does not say whether the series is over; Cinemeta: %s\n", id,
                 is ? "over" : js_str(m, "status", "not known"));
  }
  net_json_free(j);
  free(id);
}
static void over_tick(void) {
  if (over.resting && (Sint32)(SDL_GetTicks() - over.rest) < 0)
    return;
  over.resting = 0;
  long long now = (long long)time(NULL);
  for (int left = 64; left && over.n < 3; left--, over.at = (over.at + 1) & (SKEEP_N - 1)) {
    SKeep *k = &sKeep[over.at];
    if (!k->id[0] || !k->begun || !k->unsure || !(k->caught || k->on) || !imdb_id_ok(k->id) ||
        (k->overAt <= now && now - k->overAt < (k->over == 1 ? OVER_DAYS : OVER_GOES_DAYS) * 86400LL))
      continue;
    char url[256], *id = strdup(k->id);
    if (!id)
      return;
    k->overAt = now; /* (not twice at once; not kept on the disk until it is answered) */
    snprintf(url, sizeof url, "%s/meta/series/%s.json", CINEMETA, id);
    over.n++;
    net_get_bg_max(url, 10000, META_PREFETCH_MAX, on_over, id);
  }
}
void lib_answers_tick(float idle, int playing) {
  Uint32 now = SDL_GetTicks();
  long minute = (long)(time(NULL) / 60);
  if (minute != asks.minute) { /* an episode came out: its series' answer is another one */
    long long from = asks.minute * 60LL, to = minute * 60LL;
    for (int i = 0; asks.minute && i < SKEEP_N; i++)
      if (sKeep[i].nextAir > from && sKeep[i].nextAir <= to) {
        ansVer++;
        asks.lv = libVer - 1;
        break;
      }
    asks.minute = minute;
  }
  int idleQ = asks.head >= asks.n && !asks.nout && !asks.on;
  if (skDirty && (now - skAt >= 30000 || (idleQ && now - skAt >= 3000)))
    lib_answers_save();
  if (aliasNew && (idleQ || now - aliasNewT >= 60000)) {
    ansVer++;
    libWho++;
    if (aliasTwin)
      libVer++; /* the lists are made again, with the title once */
    aliasNew = aliasTwin = 0;
  }
  if (playing)
    return;
  over_tick();
  if (asks.gen != metaGen) { /* other addons may answer */
    asks.gen = metaGen;
    memset(asks.tried, 0, sizeof asks.tried);
    asks.lv = libVer - 1;
  }
  if (!asks.on && (asks.lv != libVer ? now - asks.walked >= 2000 || !asks.walked : now - asks.walked >= ASK_AGAIN_S * 1000u)) {
    asks.on = 1;
    asks.at = asks.n = asks.head = 0;
    asks.lv = libVer;
  }
  if (asks.on) {
    ask_walk();
    return;
  }
  if (asks.down && now - asks.downT < 60000)
    return;
  Ask a;
  if (asks.nout >= (asks.down || idle < 0.5f ? 1 : idle < 3 ? 3 : ASK_MAX) || !ask_next(&a))
    return;
  if (asks.down)
    asks.downT = now;
  const cJSON *l = lib_get(a.id);
  if (!l || (!strcmp(a.type, "series") && lib_series_fresh(a.id) && !(id_wants_alias(a.id) && !alias_of(a.type, a.id))))
    return; /* answered meanwhile */
  for (int i = 0; i < ASK_MAX; i++)
    if (!asks.out[i].busy) {
      asks.out[i].a = a;
      asks.out[i].busy = 1;
      asks.nout++;
      meta_ask(a.type, a.id, ask_done, (void *)(size_t)i, META_QUIET);
      return;
    }
}
static WMemo *lib_item_memo(const Item *it) {
  return lib_item_memo_at(it, NULL, 0);
}
int lib_item_watched(const Item *it) {
  return lib_item_memo(it)->on;
}
int lib_item_caught_up(const Item *it) {
  return lib_item_memo(it)->caught;
}
/* a series' "Mark as watched" / "unwatched": every episode that has aired (not the specials) */
void lib_set_series_aired(cJSON *lit, const cJSON *videos, int on) {
  int nv = cJSON_GetArraySize(videos), n = 0;
  const char **ids = nv ? malloc(sizeof *ids * (size_t)nv) : NULL;
  if (!ids)
    return;
  if (!on) { /* unwatched: an older whole-title mark (a phone's Watched once set it as for a film) goes too */
    cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
    if (s) {
      if (js_num(s, "timesWatched", 0) > 0)
        mark_mine(s, "film", 0);
      cJSON_DeleteItemFromObjectCaseSensitive(s, "timesWatched");
      cJSON_AddNumberToObject(s, "timesWatched", 0);
      cJSON_DeleteItemFromObjectCaseSensitive(s, "flaggedWatched");
      cJSON_AddNumberToObject(s, "flaggedWatched", 0);
    }
  }
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    /* a missing season is skipped as well as season 0 (not sb_video_special on purpose) */
    if (!js_num(v, "season", 0))
      continue;
    if (on && !ep_aired(v))
      continue;
    ids[n++] = js_str(v, "id", "");
  }
  if (n)
    lib_set_eps_watched(lit, videos, ids, n, on);
  free(ids);
}
int lib_is_marked_watched(const Item *it) {
  cJSON *l = lib_get(it->id);
  if (!l)
    return 0;
  if (!strcmp(it->type, "series") && strchr(it->videoId, ':')) {
    cJSON *m = sb_meta_cached("series", it->id);
    const cJSON *videos = js_arr(m, "videos");
    if (!videos)
      return 0;
    int nv = cJSON_GetArraySize(videos);
    int *flags = calloc(nv ? nv : 1, sizeof *flags);
    if (!flags)
      return 0;
    lib_ep_watched_map(l, videos, flags);
    int k = 0;
    const cJSON *v;
    cJSON_ArrayForEach(v, videos) {
      if (!strcmp(js_str(v, "id", ""), it->videoId)) {
        int on = flags[k];
        free(flags);
        return on;
      }
      k++;
    }
    free(flags);
    return 0;
  }
  return lib_movie_watched(l);
}
void lib_toggle_watched(const Item *it, const cJSON *videos) {
  if (addon_id_lost(it->id))
    return;
  cJSON *l = lib_get(it->id);
  if (!l && !(l = lib_new_item(it)))
    return;
  int on = !lib_is_marked_watched(it);
  if (!strcmp(it->type, "series") && strchr(it->videoId, ':')) {
    const char *ids[1] = { it->videoId };
    if (videos)
      lib_set_eps_watched(l, videos, ids, 1, on);
  } else
    lib_set_movie_watched(l, on);
}

/* the series' episode list from the memory or the disk copy of its metadata (any age); *own = what to free */
static const cJSON *videos_cached(const char *id, cJSON **own) {
  *own = NULL;
  cJSON *m = sb_meta_cached("series", id);
  if (m)
    return js_arr(m, "videos");
  char ck[128];
  snprintf(ck, sizeof ck, "meta:series_%s", id);
  size_t cl;
  unsigned char *t = cache_read(ck, 0, &cl);
  if (!t)
    return NULL;
  *own = cJSON_Parse((const char *)t);
  free(t);
  const cJSON *mo = js_obj(*own, "meta");
  return js_arr(mo ? mo : *own, "videos");
}
double lib_watched_at(const cJSON *lit) {
  return tms(cJSON_GetObjectItemCaseSensitive(js_obj(lit, "state"), "lastWatched"));
}
static void list_add(cJSON *s, const char *k, const char *what) { /* once */
  cJSON *l = cJSON_GetObjectItemCaseSensitive(s, k), *e;
  if (!cJSON_IsArray(l)) {
    cJSON_DeleteItemFromObjectCaseSensitive(s, k);
    l = cJSON_AddArrayToObject(s, k);
  }
  cJSON_ArrayForEach(e, l)
    if (cJSON_IsString(e) && !strcmp(e->valuestring, what))
      return;
  cJSON_AddItemToArray(l, cJSON_CreateString(what));
}
/* The account's marks are bits in the order of the show's list of episodes: the copy on disk will do, however old.
   Without one the episode is noted by its id, as older builds did: it shows as watched here, and the first sync that
   finds the list puts it among the bits (lib_migrate_legacy). Nuvio's rows have the numbers. */
void lib_set_ep_watched(cJSON *lit, const char *vid, int season, int episode) {
  cJSON *own, *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  const cJSON *videos = videos_cached(js_str(lit, "_id", ""), &own), *v;
  cJSON_ArrayForEach(v, videos)
    if (!strcmp(js_str(v, "id", ""), vid)) {
      lib_set_eps_watched(lit, videos, &vid, 1, 1);
      cJSON_Delete(own);
      return;
    }
  cJSON_Delete(own);
  if (!s)
    return;
  if (acct_is_nuvio() && season > 0 && episode > 0) {
    char key[24];
    snprintf(key, sizeof key, "%d:%d", season, episode);
    list_add(s, "nvEps", key);
  } else
    list_add(s, "watchedEpisodes", vid);
  char iso[40];
  now_iso(iso, sizeof iso);
  set_str(s, "lastWatched", iso);
  if (!strcmp(js_str(s, "video_id", ""), vid)) {
    cJSON_DeleteItemFromObjectCaseSensitive(s, "timeOffset");
    cJSON_AddNumberToObject(s, "timeOffset", 0);
  }
  lib_save(lit);
}
/* times with a fraction (every title played with an older build): made whole, and dated just after the title's last
   change, so the next sync sends it and a newer one from another device still wins */
static int lib_whole_times(cJSON *it, cJSON *s) {
  static const char *K[] = { "timeOffset", "duration" };
  int ch = 0;
  for (int i = 0; i < 2; i++) {
    cJSON *n = cJSON_GetObjectItemCaseSensitive(s, K[i]);
    if (cJSON_IsNumber(n) && n->valuedouble != whole_ms(n->valuedouble)) {
      cJSON_SetNumberValue(n, whole_ms(n->valuedouble));
      ch = 1;
    }
  }
  if (ch) {
    char iso[40];
    iso_at(iso, sizeof iso, (time_t)(sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime")) / 1000) + 1);
    set_str(it, "_mtime", iso);
  }
  return ch;
}
/* one-time fixes for items older builds wrote: the private watched list goes into the shared bitfield, and
   removed:false + temp:true (which every app shows in the Library) becomes the official removed:true + temp:true */
static int lib_migrate_legacy(void) {
  cJSON *lib = lib_arr(), *it;
  int ch = 0;
  cJSON_ArrayForEach(it, lib) {
    cJSON *s = cJSON_GetObjectItemCaseSensitive(it, "state");
    if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(it, "removed")) &&
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "temp"))) {
      set_bool(it, "removed", 1);
      lib_save(it);
      ch = 1;
    }
    if (!acct_is_nuvio() && lib_whole_times(it, s))
      ch = 1;
    const cJSON *we = js_arr(s, "watchedEpisodes");
    if (!we || !cJSON_GetArraySize(we))
      continue;
    const char *id = js_str(it, "_id", "");
    if (!strcmp(js_str(it, "type", ""), "series")) {
      cJSON *own;
      const cJSON *vids = videos_cached(id, &own);
      int n = cJSON_GetArraySize(vids);
      if (!vids || !n) {
        cJSON_Delete(own);
        continue;
      }
      int *flags = calloc(n ? n : 1, sizeof *flags);
      if (!flags) {
        cJSON_Delete(own);
        continue;
      }
      lib_ep_watched_map(it, vids, flags);
      int ok = ep_encode(s, vids, flags);
      free(flags);
      cJSON_Delete(own);
      if (!ok)
        continue;
    } else {
      int mine = 0;
      const cJSON *e;
      cJSON_ArrayForEach(e, we)
        if (cJSON_IsString(e) && !strcmp(e->valuestring, id))
          mine = 1;
      if (mine && !(js_num(s, "timesWatched", 0) > 0)) {
        cJSON_DeleteItemFromObjectCaseSensitive(s, "timesWatched");
        cJSON_AddNumberToObject(s, "timesWatched", 1);
        mark_mine(s, "film", 1);
      }
    }
    cJSON_DeleteItemFromObjectCaseSensitive(s, "watchedEpisodes");
    lib_save(it);
    ch = 1;
  }
  return ch;
}
#define LIB_KNOWN_MS 600000u
int sb_library_known(void) { /* (Nuvio takes what was watched apart from the list: nothing of the list can be lost) */
  return acct_is_nuvio() || sp_local_only() ||
         (libPulledGen == acctGen && !libSyncing && SDL_GetTicks() - libPulledT < LIB_KNOWN_MS);
}
unsigned sb_lib_sync_age(void) {
  if (acct_is_nuvio())
    return nv_lib_sync_age();
  return libSyncT ? SDL_GetTicks() - libSyncT : 0xffffffffu;
}

/* two-way sync with the account, newest _mtime wins */
#define PULL_PAGE 100 /* titles asked for at once */
#define PULL_SHOW 500 /* the newest ones, after which the caller goes on; an older library follows behind */
typedef struct {
  const char *id; /* (in the answer; a title to ask for: its own copy) */
  double mt;
} PullRow;
typedef struct {
  void (*cb)(int, void *);
  void *ud;
  int changed, gen, failed, missed; /* missed: a page did not come, now or before */
  PullRow *want; /* what the account has newer than us, newest first */
  int nwant, at;
} PullReq;
static int cmp_row_id(const void *a, const void *b) {
  return strcmp(((const PullRow *)a)->id, ((const PullRow *)b)->id);
}
static int cmp_row_new(const void *a, const void *b) {
  const PullRow *x = a, *y = b;
  return x->mt != y->mt ? (x->mt > y->mt ? -1 : 1) : strcmp(x->id, y->id);
}
static void pull_free(PullReq *r) {
  for (int i = 0; i < r->nwant; i++)
    free((char *)r->want[i].id);
  free(r->want);
  free(r);
}
/* the account changed under it: the answer is not this account's */
static int pull_stale(PullReq *r) {
  if (r->gen == acctGen)
    return 0;
  if (r->cb)
    r->cb(0, r->ud);
  pull_free(r);
  return 1;
}
/* What came is the account's and asked for again when it is lost, so it is not written here: the whole state is printed
   and synced to the disk by a write, too long for the drawing thread. The end of a sync is saved a moment later as any
   change is (off this thread, store_pump); the parts before it wait for that one */
static void pull_commit(PullReq *r, int end) {
  if (!r->changed)
    return;
  libVer++;
  if (end)
    store_set_node("lib", store_node("lib"));
  else
    store_touch_lazy();
}
/* tells the caller, once; whether this sync is still the one to go on with */
static int pull_tell(PullReq *r) {
  void (*cb)(int, void *) = r->cb;
  r->cb = NULL;
  if (cb)
    cb(r->changed, r->ud);
  return r->gen == acctGen;
}
static void pull_next(PullReq *r);
static void on_pull_get(int st, const unsigned char *b, size_t n, void *ud) {
  PullReq *r = ud;
  if (pull_stale(r))
    return;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *items = js_arr(j, "result"), *it;
  r->failed = items ? 0 : r->failed + 1;
  r->missed |= !items;
  cJSON *lib = lib_arr();
  if (items && lib)
    cJSON_ArrayForEach(it, items) {
      const char *id = js_str(it, "_id", NULL);
      cJSON *live = id ? cJSON_GetObjectItemCaseSensitive(lib, id) : NULL, *in;
      /* (not lib_get: this loop swaps titles. One changed here since it was asked for stays: it is newer) */
      if (!id ||
          (live && sb_iso_ms(cJSON_GetObjectItemCaseSensitive(live, "_mtime")) >
                       sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime"))) ||
          !(in = cJSON_Duplicate(it, 1)))
        continue;
      if (libHooks)
        libHooks->pulled(live, in);
      if (live) {
        in->string = strdup(live->string);
        cJSON_ReplaceItemViaPointer(lib, live, in);
      } else {
        cJSON_AddItemToObject(lib, id, in);
        SB_DEBUG_LOG("[lib] from the account, not here before: %.60s (%s), %s\n", js_str(it, "name", "-"), id,
                     !js_bool(it, "removed", 0) ? "in My List"
                     : js_bool(it, "temp", 0)   ? "played, never saved"
                                                : "taken out");
      }
      libIxGen++;
      r->changed = 1;
    }
  net_json_free(j);
  pull_next(r);
}
static void pull_next(PullReq *r) {
  if (r->at >= r->nwant || r->failed > 1) { /* (two answers missing in a row: the next sync asks for the rest) */
    if (lib_migrate_legacy())
      r->changed = 1;
    pull_commit(r, 1);
    libSyncing = 0;
    if (!r->missed) {
      libPulledGen = r->gen;
      libPulledT = SDL_GetTicks();
      lib_cw_settle();
    } else
      fprintf(stderr, "[lib] the account's list was not read whole: %d titles were asked for\n", r->nwant);
    pull_tell(r);
    pull_free(r);
    send_more();
    return;
  }
  if (r->at && r->at % PULL_SHOW == 0) {
    pull_commit(r, 0);
    if (!pull_tell(r)) {
      pull_free(r);
      return;
    }
    r->changed = 0;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", sb_auth_key());
  cJSON_AddStringToObject(o, "collection", "libraryItem");
  cJSON *ids = cJSON_CreateArray();
  for (int k = 0; k < PULL_PAGE && r->at < r->nwant; k++, r->at++)
    cJSON_AddItemToArray(ids, cJSON_CreateString(r->want[r->at].id));
  cJSON_AddItemToObject(o, "ids", ids);
  cJSON_AddBoolToObject(o, "all", 0);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  int sent = net_post_json(STREMIO_API "/api/datastoreGet", body, on_pull_get, r) != 0;
  free(body);
  if (!sent) { /* (no request could be made: no answer comes) */
    r->failed = 2;
    r->missed = 1;
    pull_next(r);
  }
}
static void on_pull_meta(int st, const unsigned char *b, size_t n, void *ud) {
  PullReq *r = ud;
  if (pull_stale(r))
    return;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *rows = js_arr(j, "result"), *row;
  int nr = 0, cap = cJSON_GetArraySize(rows);
  PullRow *have = rows ? malloc(sizeof *have * (size_t)(cap + 1)) : NULL;
  r->want = have ? malloc(sizeof *r->want * (size_t)(cap + 1)) : NULL;
  if (!r->want) {
    fprintf(stderr, "[lib] the account's list was not read: HTTP %d, %u bytes\n", st, (unsigned)n);
    free(have);
    api_refused("the library list", st, j);
    session_check(j);
    net_json_free(j);
    libSyncing = 0;
    r->changed = lib_migrate_legacy();
    pull_tell(r);
    pull_free(r);
    return;
  }
  cJSON_ArrayForEach(row, rows) {
    const cJSON *id = cJSON_GetArrayItem(row, 0), *mt = cJSON_GetArrayItem(row, 1);
    if (!cJSON_IsArray(row) || !cJSON_IsString(id) || !mt)
      continue;
    have[nr++] = (PullRow){ id->valuestring, sb_iso_ms(mt) };
    const cJSON *loc = lib_get(id->valuestring);
    if (loc && sb_iso_ms(cJSON_GetObjectItemCaseSensitive(loc, "_mtime")) >= sb_iso_ms(mt))
      continue;
    char *own = strdup(id->valuestring);
    if (own)
      r->want[r->nwant++] = (PullRow){ own, sb_iso_ms(mt) };
  }
  qsort(have, (size_t)nr, sizeof *have, cmp_row_id);
  qsort(r->want, (size_t)r->nwant, sizeof *r->want, cmp_row_new);
  /* what we have newer than the account (or it never saw) */
  cJSON *push = cJSON_CreateArray();
  int np = 0, newer = 0, kept = 0;
  const cJSON *it;
  cJSON_ArrayForEach(it, lib_arr()) {
    PullRow key = { js_str(it, "_id", NULL), 0 };
    if (!key.id || !strcmp(js_str(it, "type", ""), "other") || iptv_is_id(key.id))
      continue;
    const PullRow *rm = bsearch(&key, have, (size_t)nr, sizeof *have, cmp_row_id);
    if (rm ? sb_iso_ms(cJSON_GetObjectItemCaseSensitive(it, "_mtime")) > rm->mt
           : (!js_bool(it, "removed", 0) || js_bool(it, "temp", 0))) {
      const char *mt = js_str(it, "_mtime", "");
      if (*mt && !strcmp(js_str(lotSent, key.id, ""), mt)) {
        if (kept++ < 20)
          SB_DEBUG_LOG("[lib] sent already, and the account does not show it: %s (%s), %s here, %.0f there\n", key.id,
                       js_str(it, "name", ""), mt, rm ? rm->mt : 0);
        continue;
      }
      newer++;
      if (np >= 100)
        continue; /* (the rest once these are taken) */
      if (!lotSent)
        lotSent = cJSON_CreateObject();
      cJSON_DeleteItemFromObjectCaseSensitive(lotSent, key.id);
      cJSON_AddStringToObject(lotSent, key.id, mt);
      cJSON_AddItemToArray(push, cJSON_Duplicate(it, 1));
      np++;
    }
  }
  int left = newer - np;
  sendLeft = sendLeft && left >= sendLeft ? 0 : left; /* (no fewer than last time: they wait for a later sync) */
  SB_DEBUG_LOG("[lib] the account's list: %d title(s) there, %d here; %d newer there, %d newer here\n", nr,
               cJSON_GetArraySize(lib_arr()), r->nwant, newer);
  free(have);
  net_json_free(j);
  if (np) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "authKey", sb_auth_key());
    cJSON_AddStringToObject(o, "collection", "libraryItem");
    cJSON_AddItemToObject(o, "changes", push);
    char *body = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    net_post_json(STREMIO_API "/api/datastorePut", body, on_lot_sent, (void *)(intptr_t)np);
    free(body);
  } else
    cJSON_Delete(push);
  pull_next(r);
}
void sb_pull_library(void (*cb)(int, void *), void *ud) {
  if (acct_is_nuvio()) {
    nv_sync_library(cb, ud);
    return;
  }
  const char *ak = sb_auth_key();
  if (!ak || libSyncing || sp_local_only()) { /* (a local profile has nothing to pull and nothing to give) */
    if (cb)
      cb(0, ud);
    return;
  }
  libSyncing = 1;
  libSyncT = SDL_GetTicks();
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "authKey", ak);
  cJSON_AddStringToObject(o, "collection", "libraryItem");
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  PullReq *r = calloc(1, sizeof *r);
  r->cb = cb;
  r->ud = ud;
  r->gen = acctGen;
  int sent = net_post_json(STREMIO_API "/api/datastoreMeta", body, on_pull_meta, r) != 0;
  free(body);
  if (!sent) {
    libSyncing = 0;
    pull_tell(r);
    pull_free(r);
  }
}
void sb_account_moved(void) {
  acctGen++;
  sendMore = sendLeft = 0;
  cJSON_Delete(lotSent);
  lotSent = NULL;
  libWho++;
  libSyncing = 0;
  if (libHooks)
    libHooks->moved();
}
unsigned sb_account_generation(void) {
  return (unsigned)acctGen;
}

/* ---- streams ------------------------------------------------------------------------------- */
/* the subtitles stream objects carried (stream.subtitles), by the stream's address: the player asks for them */
typedef struct {
  unsigned long long h;
  SubEntry *subs;
  int n;
} StreamSubs;
static StreamSubs ssubs[128];
static int ssubsAt;
static unsigned long long str_hash(const char *s) {
  unsigned long long h = 1469598103934665603ULL;
  for (; s && *s; s++)
    h = (h ^ (unsigned char)*s) * 1099511628211ULL;
  return h;
}
static void stream_subs_keep(const char *key, const cJSON *arr, const char *addon) {
  int n = cJSON_GetArraySize(arr);
  if (!key[0] || n <= 0)
    return;
  if (n > 40)
    n = 40;
  unsigned long long h = str_hash(key);
  StreamSubs *e = NULL;
  for (int i = 0; i < 128; i++)
    if (ssubs[i].h == h)
      e = &ssubs[i];
  if (!e) {
    e = &ssubs[ssubsAt];
    ssubsAt = (ssubsAt + 1) % 128;
  }
  free(e->subs);
  e->h = h;
  e->subs = calloc(n, sizeof *e->subs);
  e->n = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, arr) {
    if (e->n >= n)
      break;
    const char *u = js_str(x, "url", NULL);
    if (!u || !*u)
      continue;
    SubEntry *o = &e->subs[e->n++];
    copy_str(o->url, sizeof o->url, u);
    copy_str(o->lang, sizeof o->lang, js_str(x, "lang", "und"));
    copy_str(o->label, sizeof o->label, js_str(x, "label", ""));
    copy_str(o->addon, sizeof o->addon, addon);
    o->from = SUB_STREAM;
    o->n = e->n;
  }
}
int sb_stream_subs(const Stream *s, SubEntry **out) {
  *out = NULL;
  unsigned long long h = str_hash(s->url[0] ? s->url : s->ext);
  for (int i = 0; i < 128; i++)
    if (ssubs[i].h == h && ssubs[i].n) {
      *out = malloc(ssubs[i].n * sizeof **out);
      memcpy(*out, ssubs[i].subs, ssubs[i].n * sizeof **out);
      return ssubs[i].n;
    }
  return 0;
}
/* {"User-Agent": "x"} -> "User-Agent: x\n". One that does not fit is left out, and said: the stream will likely be
   refused, and nothing else would tell why */
static void hdr_lines(const cJSON *o, char *out, size_t cap, const char *addon) {
  out[0] = 0;
  size_t l = 0;
  const cJSON *h;
  if (cJSON_IsObject(o))
    cJSON_ArrayForEach(h, o) {
      if (!cJSON_IsString(h) || !h->string || strpbrk(h->string, "\r\n:") || strpbrk(h->valuestring, "\r\n"))
        continue; /* no header smuggling */
      int k = snprintf(out + l, cap - l, "%s: %s\n", h->string, h->valuestring);
      if (k < 0 || (size_t)k >= cap - l) {
        static time_t said; /* (an answer may hold hundreds of such streams) */
        out[l] = 0;
        if (time(NULL) - said >= 5)
          fprintf(stderr, "[streams] %s: the header \"%.40s\" (%d bytes) does not fit in the %d kept, left out\n",
                  addon, h->string, k, (int)cap);
        said = time(NULL);
        continue;
      }
      l += (size_t)k;
    }
}
/* a magnet link as the engine's address: its hash and trackers */
static int magnet_url(const char *m, char *out, size_t cap) {
  const char *x = strstr(m, "xt=urn:btih:");
  if (!x)
    return 0;
  x += 12;
  char ih[41];
  if (!sb_magnet_hash(x, ih))
    return 0;
  int o = snprintf(out, cap, "p2p://%s/?", ih), nt = 0;
  for (const char *t = strstr(m, "tr="); t && nt < 12; t = strstr(t + 3, "tr=")) {
    if (t[-1] != '&' && t[-1] != '?')
      continue;
    size_t l = strcspn(t + 3, "&");
    if (o + l + 5 < cap) {
      o += snprintf(out + o, cap - o, "%str=%.*s", nt ? "&" : "", (int)l, t + 3);
      nt++;
    }
  }
  return 1;
}
/* "stremio:///discover/<addon>/<type>/<id>", a video addon's link to a channel: as the link to that channel's page here
   (all the app needs of it, and the addon's own address can be longer than what is kept). 0: another link */
static int channel_link(const char *u, char *out, size_t cap) {
  const char *ty = strstr(u, ":///discover/"), *id;
  char t[24], v[64];
  size_t n = 0;
  if (!ty || !(ty = strchr(ty + 13, '/')) || !(id = strchr(++ty, '/')) || id - ty >= (int)sizeof t)
    return 0;
  snprintf(t, sizeof t, "%.*s", (int)(id++ - ty), ty);
  for (; *id && *id != '?' && *id != '/' && n + 1 < sizeof v; id++) {
    unsigned c = (unsigned char)*id;
    if (c == '%' && isxdigit((unsigned char)id[1]) && isxdigit((unsigned char)id[2])) {
      char h[3] = { id[1], id[2], 0 };
      c = (unsigned)strtoul(h, NULL, 16);
      id += 2;
    }
    v[n++] = (char)c;
  }
  v[n] = 0;
  if ((*id && *id != '?') || !vid_kind(t, v, NULL) || strchr(v, '/'))
    return 0;
  snprintf(out, cap, "stremio:///detail/%s/%s", t, v);
  return 1;
}
/* a stream's address with its blanks as %20 ("http://nas/My film (2020).mkv"). The players write it so themselves;
   libcurl, which reads the file's subtitles, its preview pictures and a download, takes no address with a blank. Those
   before and after it are not part of it */
static void stream_url(char *o, size_t cap, const char *u) {
  u += strspn(u, " \t\r\n");
  size_t n = 0, len = strlen(u);
  while (len && strchr(" \t\r\n", u[len - 1]))
    len--;
  for (const char *p = u; p < u + len; p++) {
    int blank = *p == ' ';
    if (n + (blank ? 3 : 1) >= cap) {
      copy_str(o, cap, u); /* (no room: as it came) */
      return;
    }
    if (blank) {
      memcpy(o + n, "%20", 3);
      n += 3;
    } else
      o[n++] = *p;
  }
  o[n] = 0;
}
/* one stream object as the app keeps it; 0 when it has nothing to play or open */
static int stream_parse(Stream *o, const cJSON *s, const char *addon) {
  memset(o, 0, sizeof *o);
  if (!cJSON_IsObject(s))
    return 0;
  const char *url = js_str(s, "url", NULL), *yt = js_str(s, "ytId", NULL), *ih = js_str(s, "infoHash", NULL),
             *ext = js_str(s, "externalUrl", NULL);
  if (url && !strncmp(url, "magnet:", 7)) {
    if (!magnet_url(url, o->url, sizeof o->url))
      return 0;
    o->p2p = 1;
  } else if (url && *url) {
    if (strlen(url) >= sizeof o->url) {
      fprintf(stderr, "[streams] %s: a %u-byte address is too long to keep, left out\n", addon, (unsigned)strlen(url));
      return 0;
    }
    stream_url(o->url, sizeof o->url, url);
  } /* cut short it would only ever 404 */
  else if (yt && *yt)
    snprintf(o->url, sizeof o->url, "ytid:%s", yt); /* played through the trailers' YouTube path */
  else if (ih && *ih) {
    for (int k = 0; k < 40; k++)
      if (!isxdigit((unsigned char)ih[k]))
        return 0; /* a v1 info-hash is 40 hex digits; the engine takes those 40 and nothing else (p2p.c) */
    const cJSON *fi = cJSON_GetObjectItemCaseSensitive(s, "fileIdx");
    double fv = cJSON_IsNumber(fi) ? fi->valuedouble : 0;
    int idx = fv > INT_MIN && fv < INT_MAX ? (int)fv : fv > 0 ? INT_MAX : -1; /* (as before for every number an int holds) */
    size_t o2 = (size_t)(cJSON_IsNumber(fi) ? snprintf(o->url, sizeof o->url, "p2p://%.40s/%d?", ih, idx)
                                            : snprintf(o->url, sizeof o->url, "p2p://%.40s/?", ih));
    const cJSON *src = js_arr(s, "sources"), *t;
    int nt = 0;
    if (src)
      cJSON_ArrayForEach(t, src) {
        if (nt >= 12 || !cJSON_IsString(t))
          continue;
        if (!strncmp(t->valuestring, "tracker:", 8)) {
          char e[512];
          if (!urlenc(t->valuestring + 8, e, sizeof e))
            continue; /* cut short it would name another address */
          size_t el = strlen(e);
          if (o2 + el + 5 >= sizeof o->url)
            continue; /* ("&tr=", the address and the end): a shorter one further on may still fit */
          o2 += (size_t)snprintf(o->url + o2, sizeof o->url - o2, "%str=%s", nt ? "&" : "", e);
          nt++;
        }
      }
    o->p2p = 1;
  } else if (usenet_from_stream(s, o->url, sizeof o->url, o->usenet, sizeof o->usenet)) {
    /* an NZB: played through a Usenet server (core/usenet.c) */
  } else if (ext && *ext) {
    if (!channel_link(ext, o->ext, sizeof o->ext))
      copy_str(o->ext, sizeof o->ext, ext); /* a web page (or a stremio:// link): another device opens it */
  } else
    return 0;
  copy_str(o->addon, sizeof o->addon, addon);
  copy_str(o->name, sizeof o->name, js_str(s, "name", ""));
  copy_str(o->title, sizeof o->title, js_str(s, "description", js_str(s, "title", "")));
  const cJSON *bh = js_obj(s, "behaviorHints");
  const cJSON *cached = cJSON_GetObjectItemCaseSensitive(bh, "cached");
  if (sb_stream_is_debrid_link(o)) {
    if (cJSON_IsBool(cached)) {
      o->cache = cJSON_IsTrue(cached) ? STREAM_CACHE_READY : STREAM_CACHE_PENDING;
      o->debridVerified = 1;
    } else
      o->cache = best_stream_cache_label(o->name, o->title);
  }
  copy_str(o->filename, sizeof o->filename, js_str(bh, "filename", ""));
  copy_str(o->binge, sizeof o->binge, js_str(bh, "bingeGroup", ""));
  o->notWeb = js_bool(bh, "notWebReady", 0);
  o->size = sane_size(js_numstr(bh, "videoSize", 0));
  copy_str(o->hash, sizeof o->hash, js_str(bh, "videoHash", ""));
  const cJSON *ph = js_obj(bh, "proxyHeaders");
  if (sb_stream_is_debrid_link(o)) {
    hdr_lines(js_obj(ph, "request"), o->hdrs, sizeof o->hdrs, addon);
    hdr_lines(js_obj(ph, "response"), o->rhdrs, sizeof o->rhdrs, addon);
  }
  const cJSON *subs = js_arr(s, "subtitles");
  o->nsubs = subs ? cJSON_GetArraySize(subs) : 0;
  if (o->nsubs)
    stream_subs_keep(o->url[0] ? o->url : o->ext, subs, addon);
  return 1;
}
/* an addon saying its rate limit is reached, as a stream entry (ElfHosted's "public rate-limit exceeded") */
static int ci_has(const char *s, const char *w) {
  size_t n = strlen(w);
  for (; *s; s++)
    if (!strncasecmp(s, w, n))
      return 1;
  return 0;
}
int sb_stream_is_limit(const Stream *s) {
  const char *f[] = { s->name, s->title, s->filename };
  for (int i = 0; i < 3; i++)
    if (ci_has(f[i], "rate-limit") || ci_has(f[i], "rate limit") || ci_has(f[i], "too many requests"))
      return 1;
  return 0;
}
typedef struct {
  unsigned tok;
  int pending, total, cancelled, count;
  StreamPartCb part;
  StreamDoneCb done;
  StreamAnsCb ans;
  void *ud;
  cJSON *own;
  int bg, nids;
  char vid[80];
  unsigned ids[ADDONS_MAX];
} StreamReq;
/* previews: the requests still out (to cancel), and the addons that gave no answer twice running (left out 10 min) */
static StreamReq *bgLive[8];
static int bgReq;
static struct {
  char name[96];
  int fails;
  time_t until;
} deadAd[16];
static int addon_dead(const char *nm) {
  for (int i = 0; i < 16; i++)
    if (!strcmp(deadAd[i].name, nm))
      return deadAd[i].until > time(NULL);
  return 0;
}
static void addon_outcome(const char *nm, int ok) {
  int k = -1;
  for (int i = 0; i < 16 && k < 0; i++)
    if (!strcmp(deadAd[i].name, nm))
      k = i;
  if (k < 0) {
    if (ok)
      return;
    for (int i = 0; i < 16 && k < 0; i++)
      if (!deadAd[i].name[0] || deadAd[i].until < time(NULL) - 3600)
        k = i;
    if (k < 0)
      return;
    memset(&deadAd[k], 0, sizeof deadAd[k]);
    copy_str(deadAd[k].name, sizeof deadAd[k].name, nm);
  }
  if (ok) {
    deadAd[k].fails = 0;
    return;
  }
  if (++deadAd[k].fails >= 2) {
    deadAd[k].fails = 0;
    deadAd[k].until = time(NULL) + 600;
    fprintf(stderr, "[addon] %s left out of previews for 10 min (no answer twice)\n", nm);
  }
}
typedef struct {
  StreamReq *req;
  int idx;
  char name[96];
  unsigned long long addonKey;
} StreamPart;
unsigned long long sb_addon_instance_key(const cJSON *addon) {
  const char *url = js_str(addon, "transportUrl", "");
  return url[0] ? str_hash(url) : 0;
}
static unsigned streamTok;
/* the saved record of a remembered stream: one reader and one writer, used by resume, remember and the refresh */
static void stream_from_saved(Stream *out, const cJSON *s) {
  memset(out, 0, sizeof *out);
  copy_str(out->url, sizeof out->url, js_str(s, "url", ""));
  copy_str(out->name, sizeof out->name, js_str(s, "name", ""));
  copy_str(out->addon, sizeof out->addon, js_str(s, "addon", ""));
  copy_str(out->title, sizeof out->title, js_str(s, "title", ""));
  out->p2p = !strncmp(out->url, "p2p://", 6);
  out->addonKey = strtoull(js_str(s, "addonKey", ""), NULL, 16);
  out->debridVerified = js_bool(s, "debrid", 0);
  int cache = (int)js_num(s, "cache", STREAM_CACHE_UNKNOWN);
  if (cache == STREAM_CACHE_READY || cache == STREAM_CACHE_PENDING)
    out->cache = cache;
  else if (sb_stream_is_debrid_link(out))
    out->cache = best_stream_cache_label(out->name, out->title);
  copy_str(out->hdrs, sizeof out->hdrs, js_str(s, "hdrs", ""));
  copy_str(out->rhdrs, sizeof out->rhdrs, js_str(s, "rhdrs", ""));
  copy_str(out->binge, sizeof out->binge, js_str(s, "binge", ""));
  copy_str(out->filename, sizeof out->filename, js_str(s, "filename", ""));
  copy_str(out->hash, sizeof out->hash, js_str(s, "hash", ""));
  out->size = sane_size(js_num(s, "size", 0));
  copy_str(out->usenet, sizeof out->usenet, js_str(s, "usenet", ""));
  out->savedAt = js_num(s, "at", 0) > 1 ? js_num(s, "at", 0) : 1;
  out->picked = js_bool(s, "picked", 0);
}
static void stream_to_saved(const Stream *s, cJSON *o) {
  cJSON_AddStringToObject(o, "url", s->url);
  cJSON_AddStringToObject(o, "name", s->name);
  cJSON_AddStringToObject(o, "addon", s->addon);
  cJSON_AddStringToObject(o, "title", s->title);
  if (s->addonKey) {
    char key[17];
    snprintf(key, sizeof key, "%llx", s->addonKey);
    cJSON_AddStringToObject(o, "addonKey", key);
  }
  if (s->cache != STREAM_CACHE_UNKNOWN)
    cJSON_AddNumberToObject(o, "cache", s->cache);
  if (s->debridVerified)
    cJSON_AddBoolToObject(o, "debrid", 1);
  /* what the stream needs again to play the same way: its headers, its group for the next episode, its file's facts */
  if (s->hdrs[0])
    cJSON_AddStringToObject(o, "hdrs", s->hdrs);
  if (s->rhdrs[0])
    cJSON_AddStringToObject(o, "rhdrs", s->rhdrs);
  if (s->binge[0])
    cJSON_AddStringToObject(o, "binge", s->binge);
  if (s->filename[0])
    cJSON_AddStringToObject(o, "filename", s->filename);
  if (s->hash[0])
    cJSON_AddStringToObject(o, "hash", s->hash);
  if (s->size > 0)
    cJSON_AddNumberToObject(o, "size", s->size);
  if (s->usenet[0])
    cJSON_AddStringToObject(o, "usenet", s->usenet);
  if (s->savedAt > 1)
    cJSON_AddNumberToObject(o, "at", s->savedAt);
  if (s->picked)
    cJSON_AddBoolToObject(o, "picked", 1);
}
static unsigned resumeVer;
unsigned sb_resume_version(void) {
  return resumeVer;
}
/* The remembered stream of this video (Resume last stream, Continue Watching) keeps what its addon said when it was
   chosen: "[AD download]" for a file AllDebrid still had to fetch. When that same file comes back in a fresh answer, the
   saved copy takes the fresh cached state and words, or it would show (and be judged) as not ready forever. */
static void resume_refresh(const char *vid, const StreamGroup *g) {
  cJSON *all = vid[0] ? store_branch("streams", 0) : NULL;
  if (!all)
    return;
  size_t vl = strlen(vid);
  int changed = 0;
  for (cJSON *o = all->child; o; o = o->next) {
    size_t kl = o->string ? strlen(o->string) : 0;
    if (kl <= vl || o->string[kl - vl - 1] != '_' || strcmp(o->string + kl - vl, vid))
      continue;
    Stream old;
    stream_from_saved(&old, o);
    if (!sb_stream_refresh_first(&old, g->items, g->n))
      continue; /* the first listing of this stream decides; nothing to store when it did not change */
    fprintf(stderr, "[resume] %s: the addon now says %s: remembered copy updated\n", o->string,
            old.cache == STREAM_CACHE_READY ? "ready" : old.cache == STREAM_CACHE_PENDING ? "still downloading" : "no flag");
    cJSON *n = cJSON_CreateObject();
    stream_to_saved(&old, n);
    cJSON_AddStringToObject(n, "acct", js_str(o, "acct", ""));
    char key[200];
    snprintf(key, sizeof key, "%s", o->string);
    cJSON_ReplaceItemInObjectCaseSensitive(all, key, n); /* same place in the object; o is freed */
    o = n;
    changed = 1;
  }
  if (changed) {
    resumeVer++;
    store_set_node("streams", all);
  }
}
static void streams_answer(StreamPart *p, const cJSON *arr) {
  StreamReq *r = p->req;
  const cJSON *s;
  StreamGroup g;
  copy_str(g.name, sizeof g.name, p->name);
  int na = arr ? cJSON_GetArraySize(arr) : 0;
  if (!r->ans && na > 40)
    na = 40; /* the best-stream pick reads all of them, as the web does: a 4K-first addon lists its 1080p files late */
  g.items = calloc(na ? na : 1, sizeof(Stream));
  if (!g.items)
    return;
  g.n = 0;
  if (arr)
    cJSON_ArrayForEach(s, arr) {
      if (g.n >= na)
        break;
      if (stream_parse(&g.items[g.n], s, p->name)) {
        g.items[g.n].addonKey = p->addonKey;
        g.n++;
      }
    }
  for (int i = 0; i < g.n; i++)
    if (sb_stream_is_limit(&g.items[i])) {
      bgt_addons_limited(p->name, "said so in its list");
      break;
    }
  r->total += g.n;
  /* a title's own streams (meta.videos[].streams) carry no addon identity to match; previews and the background pick
     are not looking at the Resume row, so they do not write the store */
  if (g.n && !r->own && !r->bg)
    resume_refresh(r->vid, &g);
  if (g.n)
    r->part(&g, p->idx, r->ud);
  else
    free(g.items);
}
static void stream_part_done(StreamPart *p) {
  StreamReq *r = p->req;
  --r->pending;
  if (!r->cancelled && r->ans)
    r->ans(r->pending, r->count, p->idx, r->ud);
  if (r->pending <= 0) {
    if (!r->cancelled)
      r->done(r->total, r->ud);
    for (int i = 0; i < 8; i++)
      if (bgLive[i] == r)
        bgLive[i] = NULL;
    cJSON_Delete(r->own);
    free(r);
  }
  free(p);
}
static void on_streams(int st, const unsigned char *b, size_t n, void *ud) {
  StreamPart *p = ud;
  StreamReq *r = p->req;
  if (st == 429)
    bgt_addons_limited(p->name, "HTTP 429");
  if (r->bg && st != -1)
    addon_outcome(p->name, st == 200);
  if (!r->cancelled) {
    cJSON *j = st == 200 ? net_json(b) : NULL;
    if (st != 200 || !j)
      fprintf(stderr, "[addon] streams from %s: %s%s\n", p->name,
              st == 200 ? "not JSON"
              : st > 0  ? "HTTP error"
                        : "no answer",
              r->bg ? " (preview)" : "");
    streams_answer(p, js_arr(j, "streams"));
    net_json_free(j);
  }
  stream_part_done(p);
}
/* a title's own video streams (meta.videos[].streams): they replace the addons' for that video, as the official apps do
 */
static const cJSON *video_streams(const char *type, const char *vid) {
  if (iptv_is_id(vid)) {
    if (!iptv_allowed(vid))
      return NULL;
    iptv_prime(type, vid);
    if (!sb_meta_cached(type, vid))
      return NULL;
  }
  for (int i = 0; i < 40; i++) {
    const cJSON *m = metaMem[i].meta;
    if (!m || strncmp(metaMem[i].key, type, strlen(type)) || metaMem[i].key[strlen(type)] != '_')
      continue;
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos"))
      if (!strcmp(js_str(v, "id", ""), vid)) {
        const cJSON *ss = js_arr(v, "streams");
        if (ss && cJSON_GetArraySize(ss))
          return ss;
      }
  }
  return NULL;
}
static void on_own_streams(int st, const unsigned char *b, size_t n, void *ud) {
  (void)st;
  (void)b;
  (void)n;
  StreamPart *p = ud;
  if (!p->req->cancelled)
    streams_answer(p, p->req->own);
  stream_part_done(p);
}
unsigned sb_streams(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud) {
  return sb_streams_ex(type, vid, part, done, NULL, ud);
}
static unsigned streams_req(const char *type, const char *vid, int only, StreamPartCb part, StreamDoneCb done,
                            StreamAnsCb ans, void *ud);
unsigned sb_streams_bg(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud) {
  bgReq = 1;
  return streams_req(type, vid, -1, part, done, NULL, ud);
}
void sb_streams_cancel(unsigned tok) {
  for (int i = 0; i < 8; i++) {
    StreamReq *r = bgLive[i];
    if (!r || r->tok != tok || r->cancelled)
      continue;
    r->cancelled = 1;
    for (int k = 0; k < r->nids; k++)
      net_cancel(r->ids[k]);
  }
}
static unsigned streams_req(const char *type, const char *vid, int only, StreamPartCb part, StreamDoneCb done,
                            StreamAnsCb ans, void *ud);
unsigned sb_streams_ex(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, StreamAnsCb ans,
                       void *ud) {
  return streams_req(type, vid, -1, part, done, ans, ud);
}
unsigned sb_streams_one(const char *type, const char *vid, int which, StreamPartCb part, StreamDoneCb done, void *ud) {
  return streams_req(type, vid, which, part, done, NULL, ud);
}
int sb_stream_addons(const char *type, const char *vid, StreamAddon *out, int max) {
  if (iptv_is_id(vid) && !iptv_allowed(vid))
    return 0;
  if (video_streams(type, vid)) {
    if (out && max > 0) {
      copy_str(out[0].name, sizeof out[0].name, T("This title"));
      out[0].key = 0;
    }
    return max > 0;
  }
  cJSON *a = sb_addons();
  const cJSON *ad;
  int n = 0;
  if (a)
    cJSON_ArrayForEach(ad, a) {
      if (n >= max)
        break;
      if (!addon_serves(ad, "stream", type, vid))
        continue;
      if (out) {
        copy_str(out[n].name, sizeof out[n].name, addon_name(ad));
        out[n].key = sb_addon_instance_key(ad);
      }
      n++;
    }
  return n;
}
/* the viewer's order of the addons ("autoAddonOrder"): the addons' keys hashed, as hex, a comma between (an addon
   without an id goes by its address, which can hold a debrid key: never written out; a string is what tvOS keeps a copy
   of) */
static unsigned long long prio_id(const cJSON *ad, int own) {
  char k[OWN_KEY_MAX];
  const char *id = js_str(js_obj(ad, "manifest"), "id", "");
  if (!own)
    return str_hash(*id ? id : js_str(ad, "transportUrl", ""));
  addon_hash_key(ad, k, sizeof k);
  return str_hash(k);
}
static int prio_sorted(const cJSON **out, unsigned long long *id) { /* (each ADDONS_MAX long) */
  unsigned long long want[ADDONS_MAX];
  int rank[ADDONS_MAX], nw = 0, n = 0;
  const cJSON *ad;
  char *e;
  for (const char *p = store_get("autoAddonOrder", ""); *p && nw < ADDONS_MAX; p = *e ? e + 1 : e) {
    want[nw] = strtoull(p, &e, 16);
    if (e == p)
      break;
    nw++;
  }
  cJSON_ArrayForEach(ad, sb_addons()) {
    if (n >= ADDONS_MAX)
      break;
    if (!addon_declares(ad, "stream"))
      continue;
    unsigned long long h = prio_id(ad, 1), plain = prio_id(ad, 0);
    int r = 0, j = n++;
    while (r < nw && want[r] != h)
      r++;
    if (r == nw) /* no place of its own: the addon's, from an order made before it was installed twice */
      for (r = 0; r < nw && want[r] != plain;)
        r++;
    if (addon_copies(ad, NULL) < 2)
      h = plain;
    for (; j > 0 && rank[j - 1] > r; j--) {
      rank[j] = rank[j - 1];
      out[j] = out[j - 1];
      id[j] = id[j - 1];
    }
    rank[j] = r;
    out[j] = ad;
    id[j] = h;
  }
  return n;
}
int sb_addon_prio(StreamAddon *out, int max) {
  const cJSON *ad[ADDONS_MAX];
  unsigned long long id[ADDONS_MAX];
  int all = prio_sorted(ad, id), n = 0;
  for (int i = 0; i < all && n < max; i++) {
    int k = 0;
    while (k < n && out[k].key != id[i])
      k++;
    if (k < n)
      continue;
    sb_addon_label(ad[i], out[n].name, sizeof out[n].name);
    out[n++].key = id[i];
  }
  return n;
}
void sb_addon_prio_set(const StreamAddon *l, int n) {
  char b[ADDONS_MAX * 17 + 1];
  size_t k = 0;
  for (int i = 0; i < n && i < ADDONS_MAX; i++)
    k += (size_t)snprintf(b + k, sizeof b - k, "%s%llx", i ? "," : "", l[i].key);
  if (k)
    store_set("autoAddonOrder", b);
  else
    store_remove("autoAddonOrder");
}
int sb_addon_prio_keys(unsigned long long *keys, int max) {
  const cJSON *ad[ADDONS_MAX];
  unsigned long long id[ADDONS_MAX];
  int n = prio_sorted(ad, id);
  if (n > max)
    n = max;
  for (int i = 0; i < n; i++)
    keys[i] = sb_addon_instance_key(ad[i]);
  return n;
}
/* only >= 0: that one of the addons serving the video (in the user's order), alone */
static unsigned streams_req(const char *type, const char *vid, int only, StreamPartCb part, StreamDoneCb done,
                            StreamAnsCb ans, void *ud) {
  cJSON *a = sb_addons();
  StreamReq *r = calloc(1, sizeof *r);
  r->tok = ++streamTok;
  r->part = part;
  r->done = done;
  r->ans = ans;
  r->ud = ud;
  copy_str(r->vid, sizeof r->vid, vid);
  r->bg = bgReq;
  bgReq = 0;
  const cJSON *own = video_streams(type, vid);
  if (!own && iptv_is_id(vid))
    a = NULL;
  if (own && only > 0)
    own = NULL, a = NULL; /* (its own list is the one group) */
  if (own) {
    r->own = cJSON_Duplicate(own, 1);
    StreamPart *p = calloc(1, sizeof *p);
    p->req = r;
    copy_str(p->name, sizeof p->name, T("This title"));
    r->pending = r->count = 1;
    if (!net_file("", on_own_streams, p)) { /* no record for the read: the group ends empty, here */
      free(p);
      done(0, ud);
      cJSON_Delete(r->own);
      free(r);
      return 0;
    }
    return r->tok;
  } /* (a file that is not there: answered on the next frame, never inside this call) */
  int idx = 0;
  const cJSON *ad;
  if (a)
    cJSON_ArrayForEach(ad, a) {
      if (idx >= ADDONS_MAX)
        break;
      if (!addon_serves(ad, "stream", type, vid))
        continue;
      if (only >= 0 && idx != only) {
        idx++;
        continue;
      }
      if (r->bg && addon_dead(addon_name(ad))) {
        idx++;
        continue;
      } /* (a preview: an addon that keeps failing is not waited for) */
      StreamPart *p = calloc(1, sizeof *p);
      p->req = r;
      p->idx = idx++;
      copy_str(p->name, sizeof p->name, addon_name(ad));
      p->addonKey = sb_addon_instance_key(ad);
      char base[ADDON_URL_MAX], url[ADDON_URL_MAX + 512];
      addon_base(ad, base, sizeof base);
      addon_url(url, sizeof url, base, "stream", type, vid, NULL);
      r->pending++;
      unsigned id = r->bg ? net_get_bg(url, 5000, on_streams, p)
                          : net_get_timeout(url, 45000, on_streams,
                                            p); /* slow debrid addons can take 20-30 s: the phone and PC apps wait as
                                                   long (a preview: 5 s, it would be too late anyway) */
      if (!id) { /* not even the reserve had a record: this addon is not asked, and not waited for */
        r->pending--;
        free(p);
        continue;
      }
      r->ids[r->nids++] = id;
    }
  r->count = r->pending;
  if (!r->pending) {
    done(0, ud);
    free(r);
    return 0;
  }
  if (r->bg) {
    int k = 0;
    while (k < 8 && bgLive[k])
      k++;
    if (k < 8)
      bgLive[k] = r;
  }
  return r->tok;
}
void sb_stream_info(const Stream *s, char *out, size_t cap) {
  snprintf(out, cap, "%s %s %s", s->name[0] ? s->name : s->addon, s->title, s->filename);
  for (char *p = out; *p; p++)
    if (*p == '\n' || *p == '\r' || *p == '\t')
      *p = ' ';
}
/* a remembered stream is only offered again to the account that played it, and only while the addon it came from is
   still installed and on (another account's, an older one's or a removed addon's streams never come back) */
static int resume_valid(const cJSON *s) {
  const char *acct = js_str(s, "acct", NULL);
  if (!acct || strcmp(acct, sb_user_id()))
    return 0;
  const char *an = js_str(s, "addon", "");
  cJSON *a = sb_addons();
  const cJSON *ad;
  if (!a || !an[0])
    return 0;
  cJSON_ArrayForEach(ad, a)
    if (sb_addon_on(ad) && !strcmp(addon_name(ad), an))
      return 1;
  return 0;
}
int sb_resume_stream(const char *id, const char *vid, Stream *out) {
  char k[200];
  snprintf(k, sizeof k, "%s_%s", id, vid);
  const cJSON *all = store_node("streams"), *s = all ? cJSON_GetObjectItemCaseSensitive(all, k) : NULL;
  if (!s)
    return 0;
  if (!resume_valid(s)) {
    fprintf(stderr, "[resume] %s: the remembered stream (%s) is not this account's or its addon is gone: not used\n", k,
            js_str(s, "addon", "?"));
    return 0;
  }
  stream_from_saved(out, s);
  /* a stream this device can't play (a 4K or AV1 file remembered from a choice made by hand, a device that changed) is
     not resumed: the best stream for this device is chosen instead */
  {
    const TvCaps *c = best_caps();
    if (out->url[0] && c && !best_rate(out, c, -1, 100, NULL)) {
      fprintf(stderr, "[resume] %s: the remembered stream does not suit this device (%dp max): choosing again\n", k,
              c->maxRes);
      return 0;
    }
  }
  if (out->url[0] && best_stream_hidden(out)) { /* the audio language is not one of "Sources in these languages only" */
    fprintf(stderr, "[resume] %s: the remembered stream is in a language the sources are limited away from: choosing again\n", k);
    return 0;
  }
  return out->url[0] != 0;
}
void sb_remember_stream(const char *id, const char *vid, const Stream *s) {
  if (!s->url[0] || iptv_is_id(id))
    return; /* (a playlist channel's address may hold its login: it stays in the playlists' own file, not state.json) */
  cJSON *all = store_branch("streams", 0);
  if (!all)
    return;
  char k[200];
  snprintf(k, sizeof k, "%s_%s", id, vid);
  cJSON_DeleteItemFromObjectCaseSensitive(all, k);
  cJSON *o = cJSON_CreateObject();
  Stream kept = *s;
  if (kept.savedAt <= 0)
    kept.savedAt = (double)time(NULL) * 1000; /* (one played again keeps the age of its link) */
  stream_to_saved(&kept, o);
  cJSON_AddStringToObject(o, "acct", sb_user_id()); /* whose it is */
  cJSON_AddItemToObject(all, k, o);
  if (cJSON_GetArraySize(all) > 60)
    cJSON_DeleteItemFromArray(all, 0);
  store_set_node("streams", all);
}

void sb_forget_stream(const char *id, const char *vid) {
  cJSON *all = store_node("streams");
  char k[200];
  snprintf(k, sizeof k, "%s_%s", id, vid);
  if (!cJSON_IsObject(all) || !cJSON_GetObjectItemCaseSensitive(all, k))
    return;
  cJSON_DeleteItemFromObjectCaseSensitive(all, k);
  store_set_node("streams", all);
}

/* ---- search suggestions (IMDb's autocomplete) ----------------------------------------------- */
typedef struct {
  void (*cb)(ItemList *, char[6][128], int, void *);
  void *ud;
} SugReq;
static void on_sug(int st, const unsigned char *b, size_t n, void *ud) {
  SugReq *r = ud;
  cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *d = js_arr(j, "d"), *x;
  ItemList *l = calloc(1, sizeof *l);
  l->items = calloc(16, sizeof(Item));
  char names[6][128];
  int nn = 0;
  if (d)
    cJSON_ArrayForEach(x, d) {
      if (l->n >= 12)
        break;
      const char *id = js_str(x, "id", ""), *qid = js_str(x, "qid", "");
      if (strncmp(id, "tt", 2))
        continue;
      const char *type = (!strcmp(qid, "tvSeries") || !strcmp(qid, "tvMiniSeries")) ? "series"
                         : (!strcmp(qid, "movie") || !strcmp(qid, "tvMovie") || !strcmp(qid, "tvSpecial") ||
                            !strcmp(qid, "short") || !strcmp(qid, "video"))
                             ? "movie"
                             : NULL;
      if (!type)
        continue;
      Item *it = &l->items[l->n++];
      memset(it, 0, sizeof *it);
      copy_str(it->id, sizeof it->id, id);
      copy_str(it->type, sizeof it->type, type);
      copy_str(it->name, sizeof it->name, js_str(x, "l", ""));
      const char *img = js_str(js_obj(x, "i"), "imageUrl", NULL);
      if (img) {
        copy_str(it->poster, sizeof it->poster, img);
        char *v = strstr(it->poster, "._V1_.");
        if (v) {
          char ext[8];
          copy_str(ext, sizeof ext, v + 5);
          snprintf(v, sizeof it->poster - (v - it->poster), "._V1_QL75_UX300_%s", ext);
        }
      } else
        snprintf(it->poster, sizeof it->poster, "https://images.metahub.space/poster/medium/%s/img", id);
      double y = js_num(x, "y", 0);
      if (y)
        snprintf(it->metaLine, sizeof it->metaLine, "%d", (int)y);
      if (nn < 6) {
        int dup = 0;
        for (int i = 0; i < nn; i++)
          if (!strcasecmp(names[i], it->name))
            dup = 1;
        if (!dup)
          copy_str(names[nn++], 128, it->name);
      }
    }
  if (!d)
    l->total = -1; /* no answer */
  net_json_free(j);
  r->cb(l, names, nn, r->ud);
  free(r);
}
/* the words and the titles are in the language of Settings > Search, else the app's: IMDb goes by two headers of its
   own (Accept-Language does nothing), and the country is what decides. NULL: English, as it answers without them */
const char *sb_suggest_headers(char *buf, size_t cap) {
  static const char *const LC[][2] = { { "pt-BR", "BR" }, { "pt", "PT" }, { "es", "ES" }, { "fr", "FR" },
                                       { "de", "DE" },    { "it", "IT" }, { "nl", "NL" }, { "pl", "PL" },
                                       { "ru", "RU" },    { "tr", "TR" }, { "ar", "SA" } };
  const char *l = store_get("sugLang", "auto");
  if (!strcmp(l, "auto"))
    l = i18n_lang();
  for (size_t i = 0; i < sizeof LC / sizeof *LC; i++)
    if (!strcmp(l, LC[i][0])) {
      snprintf(buf, cap, "x-imdb-user-country: %s\nx-imdb-user-language: %.2s-%s", LC[i][1], l, LC[i][1]);
      return buf;
    }
  return NULL;
}
unsigned sb_suggest(const char *q, void (*cb)(ItemList *, char[6][128], int, void *), void *ud) {
  char s[128];
  copy_str(s, sizeof s, q);
  for (char *p = s; *p; p++)
    if (*p >= 'A' && *p <= 'Z')
      *p += 32;
  char first = (s[0] >= 'a' && s[0] <= 'z') || (s[0] >= '0' && s[0] <= '9') ? s[0] : 'x';
  char enc[400];
  urlenc(s, enc, sizeof enc);
  char url[600];
  snprintf(url, sizeof url, "https://v3.sg.media-imdb.com/suggestion/%c/%s.json", first, enc);
  SugReq *r = malloc(sizeof *r);
  r->cb = cb;
  r->ud = ud;
  char hdr[96];
  return net_send("GET", url, sb_suggest_headers(hdr, sizeof hdr), NULL, 0, 8000, on_sug, r);
}
