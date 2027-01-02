/* The Nuvio account (see nuvio.h). Nuvio's server is Supabase: every call is a POST with the app key and a bearer
   token, the data calls are RPCs under /rest/v1/rpc. The address and key come from the private keys file
   (tools/build.sh), never from the repo.

   Sync rule: a sync always pulls a profile's whole lists first and merges what changed on this TV into what came down.
   The Library sends only its changes back (new titles, new details, removals by name); progress and watched titles go
   through their own merge calls. What came down last time is kept (<profile>.keys.json) so a removal on either side can
   be told from something the other side has not seen yet. */
#include "core/nuvio.h"
#include "core/debuglog.h"
#include "core/stprof.h"
#include "core/kidslock.h"
#include "core/app.h"
#include "core/sync.h"
#include <limits.h>
#include <strings.h>
#include "core/stremio.h"
#include "core/iptv.h"
#include "core/nuvio_merge.h"
#include "core/nuvio_home.h"
#include "core/recs.h"
#include "core/tmdb.h"
#include "core/i18n.h"
#include "screens/player.h"
#include "platform/plat.h"
#include "core/net.h"
#include "core/store.h"
#include "core/json.h"
#include "sbkeys.h"
#include "cJSON.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/stat.h>

/* ---- server settings ------------------------------------------------------------------------- */
static char nvUrl[200], nvFallback[200], nvKey[600], nvLinkBase[220];
static int nvInit;
static int nvDevice; /* the sign-in code: 1 Nuvio's device login ("/link"), 0 the TV login ("/tv-login") */
static void unscr(const unsigned char *s, const unsigned char *pad, int n, char *out, size_t cap) {
  int i;
  for (i = 0; i < n && i + 1 < (int)cap; i++)
    out[i] = (char)(s[i] ^ pad[i % 32]);
  out[i] = 0;
  size_t l = strlen(out);
  while (l && out[l - 1] == '/')
    out[--l] = 0;
}
/* Built-in URLs must point to a real endpoint. Development overrides can use a local server. */
static int usable_url(const char *url) {
  const char *host = !strncmp(url, "https://", 8) ? url + 8 : !strncmp(url, "http://", 7) ? url + 7 : "";
  size_t n = strcspn(host, "/:?#");
  return n && !(n >= 8 && !strncasecmp(host + n - 8, ".invalid", 8));
}
static int ends_with(const char *s, const char *end) {
  size_t n = strlen(s), e = strlen(end);
  return n >= e && !strcmp(s + n - e, end);
}
/* Nuvio's own service, not a server of someone's own */
static int nuvio_cloud(const char *url) {
  const char *host = strstr(url, "://");
  host = host ? host + 3 : url;
  size_t n = strcspn(host, "/:?#");
  return (n == 8 && !strncasecmp(host, "nuvio.tv", 8)) || (n > 9 && !strncasecmp(host + n - 9, ".nuvio.tv", 9));
}
/* which of Nuvio's two sign-ins with a code: the page that approves it says so (docs/nuvio-tv-login.md). Without one:
   the device login on Nuvio's own service; the TV login at the server's own address on any other, whose website has no
   "/link" page though the server itself answers for it */
static void pick_login(void) {
  if (!nvLinkBase[0])
    snprintf(nvLinkBase, sizeof nvLinkBase, "%s", nuvio_cloud(nvUrl) ? "https://nuvio.tv/link" : nvUrl);
  nvDevice = ends_with(nvLinkBase, "/link");
  size_t n = strlen(nvLinkBase);
  if (!nvDevice && !ends_with(nvLinkBase, "/tv-login"))
    snprintf(nvLinkBase + n, sizeof nvLinkBase - n, "/tv-login");
}
static void init(void) {
  if (nvInit)
    return;
  nvInit = 1;
  unscr(SBK_NUVIO_SUPABASE_URL, SBK_NUVIO_SUPABASE_URL_PAD, SBK_NUVIO_SUPABASE_URL_LEN, nvUrl, sizeof nvUrl);
  unscr(SBK_NUVIO_SUPABASE_FALLBACK_URL, SBK_NUVIO_SUPABASE_FALLBACK_URL_PAD, SBK_NUVIO_SUPABASE_FALLBACK_URL_LEN,
        nvFallback, sizeof nvFallback);
  unscr(SBK_NUVIO_SUPABASE_ANON_KEY, SBK_NUVIO_SUPABASE_ANON_KEY_PAD, SBK_NUVIO_SUPABASE_ANON_KEY_LEN, nvKey,
        sizeof nvKey);
  unscr(SBK_DEVICE_LOGIN_WEB_BASE_URL, SBK_DEVICE_LOGIN_WEB_BASE_URL_PAD, SBK_DEVICE_LOGIN_WEB_BASE_URL_LEN, nvLinkBase,
        sizeof nvLinkBase);
  if (!usable_url(nvFallback))
    nvFallback[0] = 0;
  if (!usable_url(nvUrl)) {
    snprintf(nvUrl, sizeof nvUrl, "%s", nvFallback);
    nvFallback[0] = 0;
  }
  if (getenv("SB_NV_URL")) {
    snprintf(nvUrl, sizeof nvUrl, "%s", getenv("SB_NV_URL"));
    snprintf(nvKey, sizeof nvKey, "%s", getenv("SB_NV_KEY") ? getenv("SB_NV_KEY") : "k");
    snprintf(nvFallback, sizeof nvFallback, "%s", getenv("SB_NV_URL2") ? getenv("SB_NV_URL2") : "");
    snprintf(nvLinkBase, sizeof nvLinkBase, "%s", getenv("SB_NV_PAGE") ? getenv("SB_NV_PAGE") : "");
  } /* development: tests/nuvio's server */
  pick_login();
}
int nv_configured(void) {
  init();
  return nvUrl[0] && nvKey[0];
}
/* the keys of a local build are placeholders (tools/sbkeys.py without the maintainers' keys file): the server's name
   ends in
   ".invalid" (RFC 2606: it never resolves) or the anon key is under 20 bytes (a real one is a 40+ character token).
   Nothing real is stored or compared here */
int nv_no_keys(void) {
  init();
  return !nvUrl[0] || (!getenv("SB_NV_URL") && strlen(nvKey) < 20); /* a test server's key is its own */
}
void nv_log_keys(void) {
  if (nv_no_keys())
    fprintf(stderr, "[nuvio] this build has no Nuvio keys\n");
  else
    fprintf(stderr, "[nuvio] sign-in code: the %s login\n", nvDevice ? "device" : "TV");
}

/* ---- time ------------------------------------------------------------------------------------ */
static double now_ms(void) {
  return (double)time(NULL) * 1000.0;
}

/* ---- requests -------------------------------------------------------------------------------- */
/* no answer at all (HTTP 0): the network, not the account. A wrong password is HTTP 400 and says so */
#define NV_NO_KEYS \
  "This build has no Nuvio keys, so it cannot sign in to Nuvio. Use the official release or add your keys (docs/building.md)"
#define NV_NO_ROUTE \
  "Can\xe2\x80\x99t reach Nuvio from this network. Check the connection or try another network, then try again"
/* (this TV's session only: without a scope the server ends every one the account has, the phone's too) */
#define NV_LOGOUT "/auth/v1/logout?scope=local"
enum { BEAR_KEY, BEAR_USER, BEAR_QR };
typedef void (*RawCb)(int st, const cJSON *j, void *ud);
typedef void (*BodyCb)(int st, const unsigned char *b, size_t n,
                       void *ud); /* the big answers: copied and parsed on a thread */
typedef struct NvReq {
  char path[400];
  char *body;
  int bear, retried, fb, get;
  int sess; /* sessGen when it was asked */
  char *tok; /* the logout: its session's own token, not the one in use by the time it goes out again */
  RawCb cb;
  BodyCb bcb;
  void *ud;
} NvReq;
static char qrBearer[2048];
static int lost;
static int sessGen = 1; /* moves with every sign-in and sign-out: which session a request, or a renewal, belongs to */
static void send_req(NvReq *r);
static void refresh_then(NvReq *r);
static void creds_forget(void);
/* a change to the account's data, or a try at a PIN, whose answer was lost may have been made: it is not sent again to
   the second address. (Reading, and signing in, may be) */
static int once_only(const char *path) {
  static const char *const fn[] = { "sync_push_", "sync_delete_", "register_current_device", "verify_profile_pin" };
  const char *f = strstr(path, "/rpc/");
  for (unsigned i = 0; f && i < sizeof fn / sizeof *fn; i++)
    if (!strncmp(f + 5, fn[i], strlen(fn[i])))
      return 1;
  return 0;
}
static void finish(NvReq *r, int st, const cJSON *j) {
  if (r->bcb)
    r->bcb(st, NULL, 0, r->ud);
  else if (r->cb)
    r->cb(st, j, r->ud);
  free(r->body);
  free(r->tok);
  free(r);
}
static void on_resp(int st, const unsigned char *b, size_t n, void *ud) {
  NvReq *r = ud;
  if (r->bear == BEAR_USER && r->sess != sessGen && !r->tok) {
    finish(r, 401, NULL); /* (that account has been signed out: what was asked for it is for nobody, and is not asked
                             again with the next account's token) */
    return;
  }
  if ((st == 0 || st == 408 || st >= 500) && !r->fb && nvFallback[0] && !once_only(r->path)) {
    r->fb = 1;
    send_req(r);
    return;
  } /* the second address on a network failure or a server error */
  if (st == 401 && r->bear == BEAR_USER && !r->retried && !r->tok) {
    r->retried = 1;
    refresh_then(r);
    return;
  }
  if (st < 200 || st >= 300)
    fprintf(stderr, "[nuvio] %s: HTTP %d\n", r->path, st);
  if (r->bcb) {
    r->bcb(st, b, n, r->ud);
    free(r->body);
    free(r->tok);
    free(r);
    return;
  }
  cJSON *j = b && n ? cJSON_ParseWithLength((const char *)b, n) : NULL;
  finish(r, st, j);
  cJSON_Delete(j);
}
static void send_req(NvReq *r) {
  char url[700], hdr[3000];
  if (!r->tok && !strcmp(r->path, NV_LOGOUT))
    r->tok = strdup(store_get("nvAccess", ""));
  snprintf(url, sizeof url, "%s%s", r->fb ? nvFallback : nvUrl, r->path);
  const char *bearer = r->tok                 ? r->tok
                       : r->bear == BEAR_USER ? store_get("nvAccess", nvKey)
                       : r->bear == BEAR_QR   ? qrBearer
                                              : nvKey;
  snprintf(hdr, sizeof hdr, "apikey: %s\nAuthorization: Bearer %s\nAccept: application/json", nvKey, bearer);
  if (r->get)
    net_send("GET", url, hdr, "", 0, 25000, on_resp, r);
  else
    net_post_hdr_t(url, r->body, "application/json", hdr, 25000, on_resp, r);
}
static void post_str(const char *path, char *bodyOwned, int bear, RawCb cb, BodyCb bcb, void *ud) {
  init();
  NvReq *r = calloc(1, sizeof *r);
  snprintf(r->path, sizeof r->path, "%s", path);
  r->body = bodyOwned;
  r->bear = bear;
  r->sess = sessGen;
  r->cb = cb;
  r->bcb = bcb;
  r->ud = ud;
  if (!nv_configured() || nv_no_keys()) { /* no keys: no request at all (it could only fail with HTTP 0) */
    finish(r, 0, NULL);
    return;
  }
  if (bear == BEAR_USER && (!store_get("nvRefresh", NULL) || lost)) {
    finish(r, 401, NULL);
    return;
  }
  if (bear == BEAR_USER && atof(store_get("nvExp", "0")) < (double)time(NULL) + 60) {
    refresh_then(r);
    return;
  } /* about to run out: renewed first */
  send_req(r);
}
static void post(const char *path, cJSON *body, int bear, RawCb cb, void *ud) { /* takes body */
  char *t = body ? cJSON_PrintUnformatted(body) : strdup("{}");
  cJSON_Delete(body);
  post_str(path, t, bear, cb, NULL, ud);
}
static void table_get(const char *table, const char *query, RawCb cb,
                      void *ud) { /* a table read: GET /rest/v1/<table>?<query> */
  init();
  NvReq *r = calloc(1, sizeof *r);
  snprintf(r->path, sizeof r->path, "/rest/v1/%s?%s", table, query);
  r->body = strdup("");
  r->get = 1;
  r->bear = BEAR_USER;
  r->sess = sessGen;
  r->cb = cb;
  r->ud = ud;
  if (!nv_configured() || nv_no_keys() || !store_get("nvRefresh", NULL) || lost) {
    finish(r, 401, NULL);
    return;
  }
  if (atof(store_get("nvExp", "0")) < (double)time(NULL) + 60) {
    refresh_then(r);
    return;
  }
  send_req(r);
}
static void rpc(const char *fn, cJSON *params, RawCb cb, void *ud) {
  char p[128];
  snprintf(p, sizeof p, "/rest/v1/rpc/%s", fn);
  post(p, params ? params : cJSON_CreateObject(), BEAR_USER, cb, ud);
}
static void rpc_body(const char *fn, char *body, BodyCb cb, void *ud) {
  char p[128];
  snprintf(p, sizeof p, "/rest/v1/rpc/%s", fn);
  post_str(p, body, BEAR_USER, NULL, cb, ud);
}

static void to_hex(const unsigned char *b, size_t n, char *out) { /* out: 2n + 1 */
  for (size_t i = 0; i < n; i++)
    snprintf(out + i * 2, 3, "%02x", b[i]);
}
/* this installation, to Nuvio: 32 hex digits, the same for every account and profile here and after signing out */
static const char *client_id(void) {
  const char *c = store_get("nvClient", "");
  if (strlen(c) == 32 && strspn(c, "0123456789abcdef") == 32)
    return c;
  unsigned char b[16];
  char id[33];
  if (!plat_random(b, sizeof b)) { /* (a name, not a secret: the clock will do) */
    unsigned s = (unsigned)time(NULL) ^ SDL_GetTicks() * 2246822519u;
    for (size_t i = 0; i < sizeof b; i++) {
      s = s * 1103515245u + 12345u;
      b[i] = (unsigned char)(s >> 16);
    }
  }
  to_hex(b, sizeof b, id);
  store_set("nvClient", id);
  store_flush(); /* (the next start must be the same installation) */
  return store_get("nvClient", "");
}

/* ---- this TV in the account's list of devices ----------------------------------------------------
   Told once a session is there, again after 15 minutes of use and when the app comes back to the front, also while the
   Stremio account is the one in use. Nothing waits for it, and nothing but the log says that it failed */
#define DEV_EVERY 900.0
#define DEV_RETRY 60.0
#ifndef SB_APP_VERSION
#define SB_APP_VERSION "unknown"
#endif
static double devAt; /* the next time, 0 at once */
static int devOut, devSess, devAway;
static void on_device(int st, const cJSON *j, void *ud) {
  (void)j;
  devOut = 0;
  if ((int)(intptr_t)ud != sessGen)
    return; /* (another session since: that one is told by itself) */
  int ok = st >= 200 && st < 300;
  if (!ok)
    fprintf(stderr, "[nuvio] this device was not registered (HTTP %d)\n", st);
  devAt = SDL_GetTicks() / 1000.0 + (ok ? DEV_EVERY : DEV_RETRY);
}
void nv_device_tick(void) {
  int away = app_away(), back = devAway && !away;
  devAway = away;
  if (devSess != sessGen) {
    devSess = sessGen;
    devAt = 0;
  }
  if (away || devOut || !nv_signed_in() || nv_no_keys() || (!back && SDL_GetTicks() / 1000.0 < devAt))
    return;
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "p_installation_id", client_id());
  cJSON_AddStringToObject(p, "p_client_name", "Nuvio TV"); /* (one of the names Nuvio's server takes) */
  cJSON_AddStringToObject(p, "p_client_version", SB_APP_VERSION);
#if SB_WEBOS
  cJSON_AddStringToObject(p, "p_platform", "LG webOS");
#else
  cJSON_AddStringToObject(p, "p_platform", "Origin");
#endif
  cJSON_AddStringToObject(p, "p_device_name", plat_device_name());
  devOut = 1;
  rpc("register_current_device", p, on_device, (void *)(intptr_t)sessGen);
}

/* the session: kept fresh with the refresh token; requests that arrive meanwhile wait for it */
static NvReq *waiting[64];
static int nWaiting, refreshing;
static void keep_tokens(const cJSON *j) {
  const cJSON *s = js_obj(j, "session");
  const cJSON *src = js_str(j, "access_token", NULL) ? j : s;
  const char *at = js_str(src, "access_token", NULL), *rt = js_str(src, "refresh_token", NULL);
  if (!at)
    return;
  store_set("nvAccess", at);
  if (rt && *rt)
    store_set("nvRefresh", rt);
  double exp = js_num(src, "expires_at", 0);
  if (!exp)
    exp = (double)time(NULL) + js_num(src, "expires_in", 3600);
  char e[32];
  snprintf(e, sizeof e, "%.0f", exp);
  store_set("nvExp", e);
  const cJSON *u = js_obj(src, "user");
  if (u) {
    cJSON *keep = cJSON_CreateObject();
    cJSON_AddStringToObject(keep, "id", js_str(u, "id", ""));
    cJSON_AddStringToObject(keep, "email", js_str(u, "email", ""));
    store_set_node("nvUser", keep);
  }
  store_soon(); /* (also in the middle of a film; the refresh token before this one may be good no more) */
}
/* The server itself said that the session is over: its answer names the error. The page of a filter, of a hotspot or of
   the server's own front (HTTP 403 and HTML, mostly) is no answer to that question: asked again later. */
static int is_refusal(int st, const cJSON *j) {
  return (st == 400 || st == 401 || st == 403) &&
         (js_str(j, "error_code", NULL) || js_str(j, "error", NULL) || js_str(j, "msg", NULL));
}
static void on_refresh(int st, const cJSON *j, void *ud) {
  refreshing = 0;
  int ok = st == 200 && js_str(j, "access_token", NULL), refused = is_refusal(st, j);
  if ((int)(intptr_t)ud != sessGen) { /* signed out (or in as somebody else) since: that session is not kept again, and
                                         only its logout still goes out */
    int n = nWaiting;
    NvReq *w[64];
    memcpy(w, waiting, sizeof(NvReq *) * n);
    nWaiting = 0;
    for (int i = 0; i < n; i++) {
      if (w[i]->sess == sessGen)
        refresh_then(w[i]); /* the new session's own */
      else if (ok && w[i]->sess == (int)(intptr_t)ud && !strcmp(w[i]->path, NV_LOGOUT) &&
               (w[i]->tok = strdup(js_str(j, "access_token", ""))))
        send_req(w[i]);
      else
        finish(w[i], ok || refused ? 401 : 0, NULL);
    }
    return;
  }
  if (ok)
    keep_tokens(j);
  else if (refused) {
    lost = 1;
    fprintf(stderr, "[nuvio] the session was refused (HTTP %d): signed out\n", st);
  }
  int n = nWaiting;
  NvReq *w[64];
  memcpy(w, waiting, sizeof(NvReq *) * n);
  nWaiting = 0;
  for (int i = 0; i < n; i++) {
    if (ok) {
      w[i]->retried = 1;
      send_req(w[i]);
    } else
      finish(w[i], refused ? 401 : 0, NULL); /* (a server that is down is not a session that ended) */
  }
}
static void refresh_then(NvReq *r) {
  if (nWaiting < 64)
    waiting[nWaiting++] = r;
  else {
    finish(r, 0, NULL);
    return;
  }
  if (refreshing)
    return;
  refreshing = 1;
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "refresh_token", store_get("nvRefresh", ""));
  NvReq *q = calloc(1, sizeof *q);
  snprintf(q->path, sizeof q->path, "/auth/v1/token?grant_type=refresh_token");
  q->body = cJSON_PrintUnformatted(b);
  cJSON_Delete(b);
  q->bear = BEAR_KEY;
  q->cb = on_refresh;
  q->ud = (void *)(intptr_t)sessGen;
  send_req(q);
}

/* ---- Watch Together: what the party's module asks of the account ---------------------------------- */
void nv_rpc_raw(const char *fn, const char *json, NvRpcCb cb, void *ud) {
  char *body = strdup(json && *json ? json : "{}");
  if (!body || nv_no_keys() || !nv_signed_in()) {
    free(body);
    cb(0, NULL, 0, ud);
    return;
  }
  rpc_body(fn, body, cb, ud);
}
int nv_access_token(char *out, size_t cap) {
  init();
  const char *t = store_get("nvAccess", NULL);
  if (!t || !*t || lost || nv_no_keys() || strlen(t) >= cap)
    return 0;
  snprintf(out, cap, "%s", t);
  return 1;
}
int nv_realtime_url(char *out, size_t cap) {
  init();
  if (!nv_configured() || nv_no_keys())
    return 0;
  const char *rest = !strncmp(nvUrl, "https://", 8) ? nvUrl + 8 : !strncmp(nvUrl, "http://", 7) ? nvUrl + 7 : NULL;
  if (!rest)
    return 0;
  size_t n = (size_t)snprintf(out, cap, "%s://%s/realtime/v1/websocket?nuvio_realtime=1&apikey=",
                              nvUrl[4] == 's' ? "wss" : "ws", rest);
  for (const char *k = nvKey; *k; k++) {
    unsigned char c = (unsigned char)*k;
    int safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
               c == '.' || c == '~';
    if (n + 4 >= cap)
      return 0;
    n += (size_t)(safe ? snprintf(out + n, cap - n, "%c", c) : snprintf(out + n, cap - n, "%%%02X", c));
  }
  if (n + 12 >= cap)
    return 0;
  snprintf(out + n, cap - n, "&vsn=1.0.0");
  return 1;
}

/* ---- account --------------------------------------------------------------------------------- */
int nv_signed_in(void) {
  return store_get("nvRefresh", NULL) != NULL && !lost;
}
int nv_session_lost(void) {
  return lost;
}
const char *nv_email(void) {
  return js_str(store_node("nvUser"), "email", "");
}
static int syncGen = 1; /* moves with the profile: anything still out for the old one is dropped */
static const char *const SCOPED[] = {
  "addons",    "lib",        "streams",   "recsDismissed",     "recsDismissedTT", "cwDismissed",   "nvLastSync",
  "recsLang1", "recsLang2",  "recsLang3", "recsLang4",         "recsLang5",       "recsLang6",     "recsLang7",
  "recsLang8", "nvHomeCats", "trackMem",  "watchHistoryGrant", "homeRows",        "recentSearches",
  "catalogueRows"
};
/* (The audio and subtitles remembered for a series are each profile's own too: two viewers of one show on one device
   keep their own choices) */
/* (For You's languages are each profile's own: one watches Hindi and Malayalam, another Tamil. The ones chosen before
   this stay with the profile that was in use; the others start on Automatic. The region stays the TV's) */
#define NSCOPED ((int)(sizeof SCOPED / sizeof *SCOPED))
void nv_scope(int index, char *out, size_t cap) { /* the file names of a profile's own data */
  char o[96];
  size_t k = 0;
  for (const char *p = store_get("nvOwner", ""); *p && k + 1 < sizeof o; p++)
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')
      o[k++] = *p;
  o[k] = 0;
  snprintf(out, cap, "nv-%s-p%d", o, index);
}
int nv_logout(void) {
  if (device_kids_active())
    return 0;
  int aside = !acct_is_nuvio() && sb_auth_key(); /* the Stremio account is the one in use: what is in use is its own */
  if (store_get("nvAccess", NULL) && !lost)
    post(NV_LOGOUT, NULL, BEAR_USER, NULL, NULL); /* (sent with the token as it is now, or after its renewal) */
  sessGen++;
  creds_forget();
  tmdb_key_clear_nuvio(); /* (the account's own key goes with it) */
  static const char *const k[] = { "nvAccess", "nvRefresh", "nvExp",   "nvUser", "nvProfiles", "nvProfile",
                                   "nvOwner",  "acctKind",  "nvAvCat", "nvAvAt", "nvHasTmdb",  "nvTaken" };
  for (unsigned i = 0; i < sizeof k / sizeof *k; i++)
    store_remove(k[i]);
  for (int i = 0; i < NSCOPED && !aside; i++)
    if (strncmp(SCOPED[i], "recsLang", 8))
      store_remove(SCOPED[i]); /* (the languages in use stay: a preference of the TV's too, not the account's data) */
  lib_forget_kept();
  syncGen++;
  store_scope_forget("nv-");
  int saved = store_sign_out();
  lost = 0;
  if (!aside) {
    lib_invalidate();
    recs_account_changed();
  }
  acct_log("signed out of Nuvio");
  return saved;
}

/* ---- two services on one device ---------------------------------------------------------------- */
/* one is in use (acctKind); the other's own data waits in a file: Stremio's in acct/stremio.json, a Nuvio profile's in
   its usual one. Nuvio's session keys have names of their own and simply stay. A Stremio user who never adds Nuvio
   never comes here */
static const char *const ACCT_KEYS[] = {
  "authKey",           "user",        "addons",     "lib",        "streams",   "recsDismissed",
  "recsDismissedTT",   "cwDismissed", "nvLastSync", "spProfiles", "spProfile", "trackMem",
  "watchHistoryGrant", "homeRows",    "nvHomeCats", "recsLang1",  "recsLang2", "recsLang3",
  "recsLang4",         "recsLang5",   "recsLang6",  "recsLang7",  "recsLang8", "recentSearches",
  "catalogueRows"
}; /* (a Stremio account's profiles go with it. What a Nuvio profile keeps for itself, SCOPED, is all here too) */
#define NACCT ((int)(sizeof ACCT_KEYS / sizeof *ACCT_KEYS))
static int stremio_file(void) {
  char p[1400];
  struct stat st;
  snprintf(p, sizeof p, "%s/acct/stremio.json", store_data_dir());
  return stat(p, &st) == 0;
}
static int nuvio_kept(void) {
  return nv_signed_in() && nv_profile_current() > 0;
}
int acct_other_kept(void) {
  return acct_is_nuvio() ? stremio_file() : nuvio_kept();
}
static void push_forget(void);
void acct_log(const char *what) { /* (never the address, a name or a key: logs are shared) */
  if (!debug_logs_on())
    return;
  int nv = acct_is_nuvio();
  fprintf(stderr, "[account] %s: %s in use, %s, profile %d, library %d title(s); the other account: %s\n", what,
          nv ? "Nuvio" : "Stremio", sb_signed_in() ? "signed in" : "not signed in",
          nv ? nv_profile_current() : sp_current(), cJSON_GetArraySize(store_node("lib")),
          acct_other_kept() ? "kept" : "none");
}
static void acct_moved(const char *what) {
  syncGen++;
  push_forget();
  sb_account_moved();
  store_flush();
  lib_invalidate();
  recs_account_changed();
  acct_log(what);
}
void acct_switch(void) {
  if (device_kids_active())
    return;
  if (!acct_other_kept())
    return;
  char s[160];
  nv_scope(nv_profile_current(), s, sizeof s);
  if (acct_is_nuvio()) {
    store_scope_swap(s, "stremio", ACCT_KEYS, NACCT);
    store_remove("acctKind");
  } else {
    store_scope_swap("stremio", s, ACCT_KEYS, NACCT);
    store_set("acctKind", "nuvio");
  }
  acct_moved("switched");
}
void acct_begin_add(void) {
  if (device_kids_active())
    return;
  char s[160];
  nv_scope(nv_profile_current(), s, sizeof s); /* (to a name no file has: nothing comes back) */
  if (acct_is_nuvio()) {
    store_scope_swap(s, "none", ACCT_KEYS, NACCT);
    store_remove("acctKind");
  } else
    store_scope_swap("stremio", "none", ACCT_KEYS, NACCT);
  acct_moved("set aside, to sign in to the other service");
}
int acct_restore_kept(void) {
  if (device_kids_active())
    return 0;
  if (acct_is_nuvio() || sb_auth_key())
    return 0;
  if (stremio_file())
    store_scope_swap(NULL, "stremio", ACCT_KEYS, NACCT);
  else if (nuvio_kept()) {
    char s[160];
    nv_scope(nv_profile_current(), s, sizeof s);
    store_scope_swap(NULL, s, ACCT_KEYS, NACCT);
    store_set("acctKind", "nuvio");
  } else
    return 0;
  acct_moved("the kept account is back");
  return 1;
}

/* sign-in with the code: an anonymous session first (the code is asked for under it), then Nuvio's own */
typedef struct {
  NvDoneCb cb;
  void *ud;
  char email[128];
  int gen; /* a sign-in: syncGen when it was asked */
} Box;
/* the viewer went back to the other account (Add account, then Back) before the sign-in was answered: its answer must
   not turn the account in use into a half of each */
static int sign_in_left(Box *x) {
  if (x->gen == syncGen)
    return 0;
  x->cb(0, "Sign-in failed", x->ud);
  free(x);
  return 1;
}
static char qrNonce[49], qrDevice[160], qrUser[32], qrLink[400];
static double qrPoll = 3;
const char *nv_qr_code(void) {
  return qrUser;
}
int nv_qr_typed(void) {
  init();
  return nvDevice;
}
const char *nv_qr_link(void) {
  return qrLink;
}
double nv_qr_poll_s(void) {
  return qrPoll;
}
/* binds the approval to this TV: 24 bytes of the platform's secure random source. 0: there is none */
static int make_nonce(void) {
  unsigned char b[(sizeof qrNonce - 1) / 2];
  if (!plat_random(b, sizeof b))
    return 0;
  to_hex(b, sizeof b, qrNonce);
  return 1;
}
static void on_qr_session(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  const cJSON *row = cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j;
  const char *code = js_str(row, nvDevice ? "device_code" : "code", ""),
             *user = nvDevice ? js_str(row, "user_code", "") : code,
             *link = js_str(row, nvDevice ? "verification_uri_complete" : "web_url", "");
  if (st != 200 || !*code || !*user || !*link) {
    x->cb(0, "Couldn\xe2\x80\x99t get a sign-in code", x->ud);
    free(x);
    return;
  }
  snprintf(qrDevice, sizeof qrDevice, "%s", code);
  snprintf(qrUser, sizeof qrUser, "%s", user);
  snprintf(qrLink, sizeof qrLink, "%s", link);
  qrPoll = js_num(row, "poll_interval_seconds", 3);
  if (qrPoll < 2)
    qrPoll = 2;
  x->cb(1, NULL, x->ud);
  free(x);
}
/* the TV login or the device login (pick_login): only the start is not the same. The code and the nonce are then polled
   and exchanged for the session with the same two calls */
static void start_session(Box *x) {
  if (!make_nonce()) {
    x->cb(0, "Couldn\xe2\x80\x99t get a sign-in code", x->ud);
    free(x);
    return;
  }
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "p_device_nonce", qrNonce);
  cJSON_AddStringToObject(p, "p_redirect_base_url", nvLinkBase);
  cJSON_AddStringToObject(p, "p_device_name", plat_device_name());
  if (nvDevice) /* (the TV login's call does not take it) */
    cJSON_AddStringToObject(p, "p_device_type", "tv");
  post(nvDevice ? "/rest/v1/rpc/start_device_login_session" : "/rest/v1/rpc/start_tv_login_session", p, BEAR_QR,
       on_qr_session, x);
}
static void on_anon(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  const char *at = js_str(j, "access_token", NULL);
  if (st == 200 && at) {
    snprintf(qrBearer, sizeof qrBearer, "%s", at);
    start_session(x);
    return;
  }
  if (!x->email[0]) {
    x->email[0] = 1;
    post("/auth/v1/token?grant_type=anonymous", NULL, BEAR_KEY, on_anon, x);
    return;
  } /* (the second way in, once) */
  x->cb(0, st ? "Couldn\xe2\x80\x99t reach Nuvio" : NV_NO_ROUTE, x->ud);
  free(x);
}
void nv_qr_start(NvDoneCb cb, void *ud) {
  Box *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  qrNonce[0] = qrDevice[0] = qrUser[0] = qrLink[0] = 0;
  if (!nv_configured() || nv_no_keys()) {
    cb(0, NV_NO_KEYS, ud);
    free(x);
    return;
  }
  cJSON *b = cJSON_CreateObject();
  cJSON *d = cJSON_AddObjectToObject(b, "data");
  cJSON_AddStringToObject(d, "tv_client", "webos");
  post("/auth/v1/signup", b, BEAR_KEY, on_anon, x);
}
static void on_exchange(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  if (sign_in_left(x))
    return;
  const cJSON *s = js_obj(j, "session");
  const cJSON *src = js_str(j, "access_token", NULL) ? j : s;
  if (st == 200 && js_str(src, "access_token", NULL) && js_str(src, "refresh_token", NULL)) {
    lost = 0;
    sessGen++;
    keep_tokens(j);
    store_set("acctKind", "nuvio");
    store_flush();
    SB_DEBUG_LOG("[account] signed in to Nuvio\n");
    x->cb(1, NULL, x->ud);
  } else
    x->cb(0, "Sign-in failed", x->ud);
  free(x);
}
static void on_poll(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  if (sign_in_left(x))
    return;
  const cJSON *row = cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j;
  const char *status = js_str(row, "status", "");
  if (st == 200 && !strcmp(status, "approved")) {
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "code", qrDevice);
    cJSON_AddStringToObject(b, "device_nonce", qrNonce);
    post("/functions/v1/tv-logins-exchange", b, BEAR_QR, on_exchange, x);
    return;
  }
  double pi = js_num(row, "poll_interval_seconds", 0);
  if (pi >= 2)
    qrPoll = pi;
  /* the page's own session ends too (an hour, and a device that slept with the page open is past it): its code can no
     longer be asked about, and the page gets another. A new session refused before it was ever answered gets no third
     one at once, but in a minute: it may be this device again, asleep before the first answer. (403 as the page of a
     filter or of the server's front is no word about the session) */
  static time_t refusedAt;
  time_t t = time(NULL);
  int no = st == 401 || (st == 403 && cJSON_IsObject(j));
  int spent = no && (!refusedAt || t < refusedAt || t - refusedAt >= 60);
  refusedAt = st == 200 ? 0 : spent ? t : refusedAt;
  if (spent || (st == 200 && (!strcmp(status, "expired") || !strcmp(status, "used") || !strcmp(status, "cancelled"))))
    x->cb(0, "expired", x->ud);
  else
    x->cb(0, st == 200 ? "pending" : "network", x->ud);
  free(x);
}
void nv_qr_poll(NvDoneCb cb, void *ud) {
  Box *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  x->gen = syncGen;
  if (!qrDevice[0]) {
    cb(0, "expired", ud);
    free(x);
    return;
  }
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "p_code", qrDevice);
  cJSON_AddStringToObject(p, "p_device_nonce", qrNonce);
  post("/rest/v1/rpc/poll_tv_login_session", p, BEAR_QR, on_poll, x);
}
static void on_password(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  if (sign_in_left(x))
    return;
  if (st == 200 && js_str(j, "access_token", NULL) && js_str(j, "refresh_token", NULL)) {
    lost = 0;
    sessGen++;
    keep_tokens(j);
    store_set("acctKind", "nuvio");
    store_flush();
    SB_DEBUG_LOG("[account] signed in to Nuvio\n");
    x->cb(1, NULL, x->ud);
  } else {
    const char *m = js_str(j, "error_description", js_str(j, "msg", NULL));
    x->cb(0, st == 400 ? "Wrong email or password" : m ? m : st ? "Sign-in failed" : NV_NO_ROUTE, x->ud);
  }
  free(x);
}
void nv_login_email(const char *email, const char *password, NvDoneCb cb, void *ud) {
  Box *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  x->gen = syncGen;
  if (nv_no_keys()) {
    cb(0, NV_NO_KEYS, ud);
    free(x);
    return;
  }
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "email", email);
  cJSON_AddStringToObject(b, "password", password);
  post("/auth/v1/token?grant_type=password", b, BEAR_KEY, on_password, x);
}

/* ---- profiles -------------------------------------------------------------------------------- */
static unsigned hex_color(const char *h) {
  if (!h)
    return 0x1E88E5;
  if (*h == '#')
    h++;
  return (unsigned)strtoul(h, NULL, 16) & 0xffffff;
}
static void on_locks(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  cJSON *ps = store_node("nvProfiles");
  if (st == 200 && cJSON_IsArray(j) && cJSON_IsArray(ps)) {
    const cJSON *row;
    cJSON_ArrayForEach(row, j) {
      int idx = (int)js_num(row, "profile_index", 0);
      int on = js_bool(row, "pin_enabled", 0);
      cJSON *p;
      cJSON_ArrayForEach(p, ps)
        if ((int)js_num(p, "i", 0) == idx) {
          cJSON_DeleteItemFromObjectCaseSensitive(p, "pin");
          cJSON_AddBoolToObject(p, "pin", on);
        }
    }
    store_set_node("nvProfiles", ps); /* (the writer thread saves it: read again at the next start) */
  }
  if (x->cb)
    x->cb(1, NULL, x->ud);
  free(x);
}
/* Nuvio's avatar catalogue (get_avatar_catalog, public): a profile keeps only the picture's id, the catalogue gives its
   file in the "avatars" bucket. Kept as {id: path}; asked again when a profile's id is missing from it, at most every
   15 min (Nuvio's own refresh), else once a day. Supporters' pictures (a private bucket) are not shown: colour and
   initial then */
#define AVATAR_URL_PATH "/storage/v1/object/public/avatars/"
static double avAskedAt;
static void on_avatars(int st, const cJSON *j, void *ud) {
  (void)ud;
  if (st != 200 || !cJSON_IsArray(j))
    return;
  cJSON *m = cJSON_CreateObject();
  const cJSON *r;
  cJSON_ArrayForEach(r, j) {
    const char *id = js_str(r, "id", ""), *sp = js_str(r, "storage_path", "");
    if (*id && *sp && !cJSON_GetObjectItemCaseSensitive(m, id))
      cJSON_AddStringToObject(m, id, sp);
  }
  store_set_node("nvAvCat", m);
  char t[24];
  snprintf(t, sizeof t, "%.0f", (double)time(NULL));
  store_set("nvAvAt", t);
}
static int addon_profile(void);
static void avatars_pull(void) {
  const cJSON *cat = store_node("nvAvCat"), *p;
  int missing = 0;
  double now = (double)time(NULL), mono = SDL_GetTicks() / 1000.0;
  cJSON_ArrayForEach(p, store_node("nvProfiles")) {
    const char *aid = js_str(p, "aid", "");
    if (*aid && !js_str(p, "au", NULL) && !js_str(cat, aid, NULL))
      missing = 1;
  }
  if (!missing && cat && now - atof(store_get("nvAvAt", "0")) < 86400)
    return;
  if (avAskedAt && mono - avAskedAt < 900)
    return;
  avAskedAt = mono;
  rpc("get_avatar_catalog", NULL, on_avatars, NULL);
}
static int listed(const cJSON *ps, int index) {
  const cJSON *p;
  cJSON_ArrayForEach(p, ps)
    if ((int)js_num(p, "i", 0) == index)
      return 1;
  return 0;
}
int nv_profile_gone(void) {
  const cJSON *ps = store_node("nvProfiles");
  int cur = nv_profile_current();
  return cur > 0 && acct_is_nuvio() && nv_signed_in() && cJSON_GetArraySize(ps) > 0 &&
         (!listed(ps, cur) || atoi(store_get("nvTaken", "0")) == cur);
}
/* what this device kept for a profile: gone with it, or the next one made in its place would find it */
static void forget_kept(int index) {
  char s[160], f[170];
  nv_scope(index, s, sizeof s);
  snprintf(f, sizeof f, "%s.", s); /* (p1. is not p10.) */
  store_scope_forget(f);
}
static void on_profiles(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  if (st != 200 || !cJSON_IsArray(j)) {
    if (x->cb)
      x->cb(store_node("nvProfiles") != NULL, st == 401 ? "signed out" : "Couldn\xe2\x80\x99t load your profiles",
            x->ud);
    free(x);
    return;
  }
  cJSON *out = cJSON_CreateArray();
  const cJSON *row;
  cJSON_ArrayForEach(row, j) {
    int idx = (int)js_num(row, "profile_index", 0);
    if (idx < 1)
      continue;
    cJSON *p = cJSON_CreateObject();
    char nm[64];
    snprintf(nm, sizeof nm, "%s", js_str(row, "name", ""));
    if (!nm[0])
      snprintf(nm, sizeof nm, "Profile %d", idx);
    cJSON_AddNumberToObject(p, "i", idx);
    cJSON_AddStringToObject(p, "name", nm);
    cJSON_AddNumberToObject(p, "color", hex_color(js_str(row, "avatar_color_hex", NULL)));
    cJSON_AddBoolToObject(p, "pin", js_bool(row, "pin_enabled", 0));
    cJSON_AddBoolToObject(p, "pa", idx != 1 && js_bool(row, "uses_primary_addons", 0));
    const char *aid = js_str(row, "avatar_id", ""), *au = js_str(row, "avatar_url", "");
    if (*aid)
      cJSON_AddStringToObject(p, "aid", aid);
    if (*au)
      cJSON_AddStringToObject(p, "au", au);
    cJSON_AddItemToArray(out, p);
  }
  const cJSON *was = store_node("nvProfiles");
  if (!cJSON_GetArraySize(out) && cJSON_GetArraySize(was) > 1) {
    cJSON_Delete(out); /* (an account that has profiles always has its first one: an empty list says nothing) */
    out = cJSON_Duplicate(was, 1);
  } else if (!cJSON_GetArraySize(out)) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddNumberToObject(p, "i", 1);
    cJSON_AddStringToObject(p, "name", "Profile 1");
    cJSON_AddNumberToObject(p, "color", 0x1E88E5);
    cJSON_AddBoolToObject(p, "pin", 0);
    cJSON_AddBoolToObject(p, "pa", 0);
    cJSON_AddItemToArray(out, p);
  }
  int whose = addon_profile(), cur = nv_profile_current();
  const cJSON *p;
  cJSON_ArrayForEach(p, was) { /* deleted in Nuvio's app (the one in use: when another is chosen) */
    int idx = (int)js_num(p, "i", 0);
    if (idx > 0 && idx != cur && !listed(out, idx))
      forget_kept(idx);
  }
  int gone = nv_profile_gone();
  store_set_node("nvProfiles", out);
  if (gone && listed(out, cur)) { /* a new one in the deleted one's place: what is in use here is not its own */
    char v[16];
    snprintf(v, sizeof v, "%d", cur);
    store_set("nvTaken", v);
  }
  if (nv_profile_gone()) {
    fprintf(stderr, "[nuvio] the profile in use is not in the account any more\n");
    syncGen++; /* (nothing more is sent for it) */
  }
  if (cur && !nv_profile_gone() && addon_profile() != whose)
    sync_addons_again(); /* "uses the main profile's addons" was changed in Nuvio's app: this profile's list is another
                          */
  avatars_pull();
  rpc("sync_pull_profile_locks", NULL, on_locks, x);
}
static void on_owner(int st, const cJSON *j,
                     void *ud) { /* whose rows these are: the account the profile data belongs to */
  Box *x = ud;
  const cJSON *row = cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j;
  const char *id = cJSON_IsString(row) ? row->valuestring : js_str(row, "get_sync_owner", NULL);
  if (st == 200 && id && *id) {
    store_set("nvOwner", id);
    rpc("sync_pull_profiles", NULL, on_profiles, x);
    return;
  }
  if (x->cb)
    x->cb(0, st == 401 ? "signed out" : "Couldn\xe2\x80\x99t load your profiles", x->ud);
  free(x);
}
void nv_pull_profiles(NvDoneCb cb, void *ud) {
  Box *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  if (store_get("nvOwner", NULL))
    rpc("sync_pull_profiles", NULL, on_profiles, x);
  else
    rpc("get_sync_owner", NULL, on_owner, x);
}
int nv_profile_count(void) {
  const cJSON *a = store_node("nvProfiles");
  return cJSON_IsArray(a) ? cJSON_GetArraySize(a) : 0;
}
int nv_profile_get(int i, NvProfile *o) {
  const cJSON *p = cJSON_GetArrayItem(store_node("nvProfiles"), i);
  if (!p)
    return 0;
  memset(o, 0, sizeof *o);
  o->index = (int)js_num(p, "i", 1);
  snprintf(o->name, sizeof o->name, "%s", js_str(p, "name", ""));
  o->color = (unsigned)js_num(p, "color", 0x1E88E5);
  o->pin = js_bool(p, "pin", 0);
  o->primaryAddons = js_bool(p, "pa", 0);
  const char *au = js_str(p, "au", ""), *sp = js_str(store_node("nvAvCat"), js_str(p, "aid", ""), NULL);
  if (!strncmp(au, "http", 4))
    snprintf(o->avatar, sizeof o->avatar, "%s", au);
  else if (sp && !strncmp(sp, "http", 4))
    snprintf(o->avatar, sizeof o->avatar, "%s", sp);
  else if (sp && *sp) {
    init();
    snprintf(o->avatar, sizeof o->avatar, "%s" AVATAR_URL_PATH "%s", nvUrl, sp + (*sp == '/'));
  }
  return 1;
}
int nv_profile_current(void) {
  return atoi(store_get("nvProfile", "0"));
}
const char *nv_profile_name(void) {
  static char nm[64];
  NvProfile p;
  int cur = nv_profile_current();
  nm[0] = 0;
  for (int i = 0; i < nv_profile_count(); i++)
    if (nv_profile_get(i, &p) && p.index == cur)
      snprintf(nm, sizeof nm, "%s", p.name);
  return nm;
}
static void on_pin(int st, const cJSON *j, void *ud) {
  Box *x = ud;
  int ok = st == 200 && (cJSON_IsTrue(j) || (cJSON_IsArray(j) && cJSON_IsTrue(cJSON_GetArrayItem(j, 0))) ||
                         js_bool(cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j, "unlocked", 0) ||
                         js_bool(cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j, "valid", 0) ||
                         js_bool(cJSON_IsArray(j) ? cJSON_GetArrayItem(j, 0) : j, "verify_profile_pin", 0));
  x->cb(ok, ok ? NULL : st == 200 ? "Wrong PIN" : "Couldn\xe2\x80\x99t check the PIN", x->ud);
  free(x);
}
void nv_profile_verify_pin(int index, const char *pin, NvDoneCb cb, void *ud) {
  Box *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  cJSON *p = cJSON_CreateObject();
  cJSON_AddNumberToObject(p, "p_profile_id", index);
  cJSON_AddStringToObject(p, "p_pin", pin);
  rpc("verify_profile_pin", p, on_pin, x);
}
int nv_profile_kept(int index) { /* this device already holds that profile's addons and library */
  if (index == nv_profile_current())
    return sb_addons_account() != NULL && !nv_profile_gone();
  char s[160], p[1400];
  struct stat st;
  nv_scope(index, s, sizeof s);
  snprintf(p, sizeof p, "%s/acct/%s.json", store_data_dir(), s);
  return stat(p, &st) == 0;
}
/* one more profile, with the primary's addons. Nuvio's push takes the account's whole list and this device keeps only
   part of each row, so it always starts from a fresh pull and sends every row back with all it came with. A list that
   looks wrong: nothing sent */
#define NV_MAX_PROFILES 6
typedef struct {
  NvDoneCb cb;
  void *ud;
  char name[64];
  int index;
} AddBox;
static void add_fail(AddBox *x) {
  x->cb(0, "Couldn\xe2\x80\x99t add the profile", x->ud);
  free(x);
}
static void row_copy(cJSON *to, const cJSON *row, const char *k) {
  const cJSON *v = row ? cJSON_GetObjectItemCaseSensitive(row, k) : NULL;
  cJSON_AddItemToObject(to, k, v ? cJSON_Duplicate(v, 1) : cJSON_CreateNull());
}
static cJSON *row_full(int index, const char *name, const char *color, const cJSON *row, int primaryAddons,
                       int primaryPlugins) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "profile_index", index);
  cJSON_AddStringToObject(o, "name", name);
  cJSON_AddStringToObject(o, "avatar_color_hex", color);
  row_copy(o, row, "avatar_id");
  row_copy(o, row, "avatar_url");
  row_copy(o, row, "profile_background_id");
  row_copy(o, row, "profile_background_url");
  cJSON_AddBoolToObject(o, "uses_primary_addons", primaryAddons);
  cJSON_AddBoolToObject(o, "uses_primary_plugins", primaryPlugins);
  return o;
}
static void on_add_pushed(int st, const cJSON *j, void *ud) {
  (void)j;
  AddBox *x = ud;
  if (st < 200 || st >= 300) {
    add_fail(x);
    return;
  }
  forget_kept(x->index); /* (a slot freed on the phone: never the old profile's copy) */
  nv_pull_profiles(x->cb, x->ud);
  free(x);
}
static void on_add_pulled(int st, const cJSON *j, void *ud) {
  static const char *const COLORS[NV_MAX_PROFILES + 1] = { "#1E88E5", "#1E88E5", "#E53935", "#43A047",
                                                           "#FB8C00", "#8E24AA", "#00ACC1" };
  AddBox *x = ud;
  if (st != 200 || !cJSON_IsArray(j)) {
    add_fail(x);
    return;
  }
  int used[NV_MAX_PROFILES + 1] = { 0 }, n = 0;
  const cJSON *row;
  cJSON_ArrayForEach(row, j) {
    int idx = (int)js_num(row, "profile_index", 0);
    if (idx < 1 || idx > NV_MAX_PROFILES || used[idx]) {
      add_fail(x);
      return;
    }
    used[idx] = 1;
    n++;
    if (!strcasecmp(js_str(row, "name", ""), x->name)) {
      nv_pull_profiles(x->cb, x->ud);
      free(x);
      return;
    }
  } /* already there (a retry): nothing to send */
  if (n && !used[1]) {
    add_fail(x);
    return;
  }
  for (int i = 2; i <= NV_MAX_PROFILES && !x->index; i++)
    if (!used[i])
      x->index = i;
  if (!x->index) {
    add_fail(x);
    return;
  }
  cJSON *list = cJSON_CreateArray();
  if (!n)
    cJSON_AddItemToArray(
        list, row_full(1, "Profile 1", COLORS[1], NULL, 0, 0)); /* an account that never saved its first profile */
  cJSON_ArrayForEach(row, j) {
    int idx = (int)js_num(row, "profile_index", 0);
    char nm[64];
    snprintf(nm, sizeof nm, "Profile %d", idx);
    const char *name = js_str(row, "name", ""), *color = js_str(row, "avatar_color_hex", COLORS[1]);
    cJSON_AddItemToArray(list, row_full(idx, *name ? name : nm, color, row, js_bool(row, "uses_primary_addons", 0),
                                        js_bool(row, "uses_primary_plugins", 0)));
  }
  cJSON_AddItemToArray(list, row_full(x->index, x->name, COLORS[x->index], NULL, 1, 0));
  cJSON *body = cJSON_CreateObject();
  cJSON_AddNumberToObject(body, "p_client_max_profiles", NV_MAX_PROFILES);
  cJSON_AddItemToObject(body, "p_profiles", list);
  cJSON_AddStringToObject(body, "p_origin_client_id", client_id());
  rpc("sync_push_profiles", body, on_add_pushed, x);
}
void nv_profile_add(const char *name, NvDoneCb cb, void *ud) {
  if (device_kids_active()) {
    if (cb)
      cb(0, "Kids mode", ud);
    return;
  }
  AddBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  snprintf(x->name, sizeof x->name, "%s", name);
  rpc("sync_pull_profiles", NULL, on_add_pulled, x);
}
void nv_profile_select(int index) {
  if (device_kids_active())
    return;
  int cur = nv_profile_current(), left = nv_profile_gone();
  if (cur == index && !left)
    return;
  char from[160], to[160];
  if (cur)
    nv_scope(cur, from, sizeof from);
  nv_scope(index, to, sizeof to);
  syncGen++;
  if (left && cur == index)
    forget_kept(cur); /* (its place is taken: the new one starts with nothing) */
  store_scope_swap(cur && cur != index ? from : NULL, to, SCOPED,
                   NSCOPED); /* the old profile's data set aside, this one's back: instant, nothing downloaded */
  if (left && cur != index)
    forget_kept(cur);
  store_remove("nvTaken");
  char v[16];
  snprintf(v, sizeof v, "%d", index);
  store_set("nvProfile", v);
  creds_forget();
  push_forget();
  lib_invalidate();
  recs_account_changed();
  if (acct_is_nuvio())
    sb_account_moved(); /* (anything still out for the old profile is dropped) */
}
const char *nv_user_key(void) {
  static char b[128];
  snprintf(b, sizeof b, "%s#%d", store_get("nvOwner", ""), nv_profile_current());
  return b;
} /* whose a remembered stream is */
static int addon_profile(void) {
  NvProfile p;
  int cur = nv_profile_current();
  for (int i = 0; i < nv_profile_count(); i++)
    if (nv_profile_get(i, &p) && p.index == cur)
      return p.primaryAddons ? 1 : cur;
  return cur ? cur : 1;
}

/* ---- addons: each manifest kept with the list; a dead or slow one never takes its addon away ------ */
#define MANIFEST_MAX_AGE (24 * 3600)
typedef struct {
  void (*cb)(int, void *);
  void *ud;
  int n, left, gen, whose, fetched[ADDONS_MAX];
  char *urls[ADDONS_MAX], names[ADDONS_MAX][96];
  cJSON *man[ADDONS_MAX];
} AddReq;
static int addonsForce, addonsRetries, addonsOut;
static double addonsRetryAt;
int nv_addons_pending(void) {
  return addonsOut;
}
void nv_addons_force_next(void) {
  addonsForce = 1;
}
static void add_end(AddReq *r, int changed) {
  addonsOut--;
  if (r->cb)
    r->cb(changed, r->ud);
  for (int i = 0; i < r->n; i++) {
    cJSON_Delete(r->man[i]);
    free(r->urls[i]);
  }
  free(r);
}
static cJSON *old_entry(const char *url) {
  cJSON *a, *old = sb_addons_account();
  if (old)
    cJSON_ArrayForEach(a, old)
      if (!strcmp(js_str(a, "transportUrl", ""), url))
        return a;
  return NULL;
}
static void add_done(AddReq *r) {
  if (r->gen != syncGen || r->whose != addon_profile()) {
    add_end(r, 0);
    return;
  } /* another profile since it was asked, or this one's addons are now its own, or the main profile's */
  cJSON *old = sb_addons_account();
  cJSON *o[ADDONS_MAX];
  int have[ADDONS_MAX], kept = 0, missing = 0, changed = 0, nOld = old ? cJSON_GetArraySize(old) : 0;
  double now = (double)time(NULL);
  for (int i = 0; i < r->n; i++) {
    o[i] = old_entry(r->urls[i]);
    have[i] = r->man[i] || o[i];
    kept += have[i];
    if (!have[i]) {
      missing++;
      const char *h = strstr(r->urls[i], "://");
      fprintf(stderr, "[nuvio] addon waiting for its manifest: %.40s\n", h ? h + 3 : r->urls[i]);
    }
  }
  if (!kept) {
    fprintf(stderr, "[nuvio] addons: none answered, list kept (%d)\n", nOld);
    if (missing && addonsRetries < 3) {
      addonsRetries++;
      addonsRetryAt = now + 60;
    }
    add_end(r, 0);
    return;
  }
  for (int i = 0; i < r->n; i++)
    if (r->man[i] && r->names[i][0]) {
      cJSON_DeleteItemFromObjectCaseSensitive(r->man[i], "name");
      cJSON_AddStringToObject(r->man[i], "name", r->names[i]);
    } /* the name you gave it in Nuvio */
  changed = !old || nOld != kept;
  if (!changed) {
    cJSON *a = old->child;
    for (int i = 0; i < r->n; i++) {
      if (!have[i])
        continue;
      if (a != o[i])
        changed = 1;
      else if (r->man[i] && !cJSON_Compare(js_obj(a, "manifest"), r->man[i], 1))
        changed = 1;
      if (a)
        a = a->next;
    }
  }
  if (!changed) {
    for (int i = 0; i < r->n; i++)
      if (r->fetched[i] && r->man[i] && o[i]) {
        cJSON_DeleteItemFromObjectCaseSensitive(o[i], "nvAt");
        cJSON_AddNumberToObject(o[i], "nvAt", now);
      }
    if (old)
      store_set_node("addons", old);
  } else {
    cJSON *out = cJSON_CreateArray(); /* the kept ones moved across, not copied */
    for (int i = 0; i < r->n; i++) {
      if (!have[i])
        continue;
      cJSON *e;
      if (r->man[i]) {
        e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "transportUrl", r->urls[i]);
        cJSON_AddItemToObject(e, "manifest", r->man[i]);
        r->man[i] = NULL;
        cJSON_AddObjectToObject(e, "flags");
        cJSON_AddNumberToObject(e, "nvAt", now);
      } else
        e = cJSON_DetachItemViaPointer(old, o[i]);
      cJSON_AddItemToArray(out, e);
    }
    store_set_node("addons", out);
  }
  fprintf(stderr, "[nuvio] addons: %d -> %d%s%s\n", nOld, kept, changed ? " (changed)" : "",
          missing ? " (some still to come)" : "");
  if (missing && addonsRetries < 3) {
    addonsRetries++;
    addonsRetryAt = now + 60;
  } else if (!missing)
    addonsRetries = 0;
  add_end(r, changed);
}
typedef struct {
  AddReq *r;
  int i;
} AddOne;
static void on_manifest(int st, const unsigned char *b, size_t n, void *ud) {
  AddOne *o = ud;
  AddReq *r = o->r;
  cJSON *m = st == 200 && b && n ? cJSON_ParseWithLength((const char *)b, n) : NULL;
  if (m && !js_str(m, "id", NULL)) {
    cJSON_Delete(m);
    m = NULL;
  }
  if (!m) {
    const char *h = strstr(r->urls[o->i], "://");
    fprintf(stderr, "[nuvio] manifest failed (HTTP %d), its copy stays: %.40s\n", st, h ? h + 3 : r->urls[o->i]);
  }
  r->man[o->i] = m;
  free(o);
  if (--r->left == 0)
    add_done(r);
}
static void addons_from_rows(AddReq *r, const cJSON *j) {
  /* in Nuvio's order (sort_order / position), each address as a manifest's; switched off in Nuvio: left out */
  const cJSON *rows[ADDONS_MAX];
  int k = 0, whole = 1;
  const cJSON *row;
  int force = addonsForce;
  addonsForce = 0;
  double now = (double)time(NULL);
  cJSON_ArrayForEach(row, j) {
    const char *u = js_str(row, "url", js_str(row, "base_url", NULL));
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(row, "enabled");
    if (!u || !*u)
      whole = 0;
    else if (k < ADDONS_MAX && !cJSON_IsFalse(en))
      rows[k++] = row;
  }
  for (int a = 1; a < k; a++) {
    const cJSON *t = rows[a];
    int b = a - 1;
    double tv = js_num(t, "sort_order", js_num(t, "position", a));
    while (b >= 0 && js_num(rows[b], "sort_order", js_num(rows[b], "position", b)) > tv) {
      rows[b + 1] = rows[b];
      b--;
    }
    rows[b + 1] = t;
  }
  r->n = 0;
  for (int i = 0; i < k; i++) {
    const char *u = js_str(rows[i], "url", js_str(rows[i], "base_url", ""));
    const char *q = strchr(u, '?');
    size_t base = q ? (size_t)(q - u) : strlen(u);
    while (base && u[base - 1] == '/')
      base--;
    int hasMan = base >= 14 && !strncmp(u + base - 14, "/manifest.json", 14);
    int dup = 0;
    size_t cap = strlen(u) + sizeof "/manifest.json"; /* (as long as it comes: an addon's sign-in can take 10 KB) */
    char *url = malloc(cap);
    if (!url)
      break;
    if (hasMan)
      snprintf(url, cap, "%s", u);
    else
      snprintf(url, cap, "%.*s/manifest.json%s", (int)base, u, q ? q : "");
    for (int d = 0; d < r->n; d++)
      if (!strcmp(r->urls[d], url))
        dup = 1;
    if (dup)
      free(url);
    else {
      static const char *const nk[4] = { "display_name", "custom_name", "alias", "name" };
      const char *dn = "";
      for (int c = 0; c < 4 && !*dn; c++)
        dn = js_str(rows[i], nk[c], "");
      snprintf(r->names[r->n], 96, "%s", dn);
      r->urls[r->n++] = url;
    }
  }
  if (!r->n) { /* every addon removed, or switched off, in Nuvio: none here either. (Rows without an address: a fault) */
    int had = cJSON_GetArraySize(sb_addons_account()), ch = 0;
    addonsRetries = 0;
    addonsRetryAt = 0;
    if (whole && had && r->gen == syncGen && r->whose == addon_profile()) {
      ch = store_set_node("addons", cJSON_CreateArray());
      fprintf(stderr, "[nuvio] addons: %d -> 0 (none in the account)\n", had);
    }
    add_end(r, ch);
    return;
  }
  /* a manifest younger than a day is not asked for again: a start costs one small query, not one per addon */
  for (int i = 0; i < r->n; i++) {
    cJSON *e = old_entry(r->urls[i]);
    r->fetched[i] = force || !e || now - js_num(e, "nvAt", 0) > MANIFEST_MAX_AGE;
    if (r->fetched[i])
      r->left++;
  }
  if (!r->left) {
    add_done(r);
    return;
  }
  for (int i = 0; i < r->n; i++)
    if (r->fetched[i]) {
      AddOne *o = malloc(sizeof *o);
      o->r = r;
      o->i = i;
      net_get_bg(r->urls[i], 15000, on_manifest, o);
    }
}
static void on_addons(int st, const cJSON *j, void *ud) {
  AddReq *r = ud;
  if (st == 200 && cJSON_IsArray(j))
    addons_from_rows(r, j);
  else {
    if (r->gen == syncGen && !cJSON_GetArraySize(sb_addons_account()))
      addonsRetryAt = (double)time(NULL) + 15; /* (a profile's first time here: without them nothing plays) */
    add_end(r, -1);
  }
}
/* the profile's saved keys (Nuvio's own apps keep them per profile): its TMDB key turns on the recommendations without
   anyone typing one. Only a few names come back: the rows hold other services' keys too, which are left alone */
static int credsAsked; /* Settings > Keys asked for the account's key: say when none comes */
static double credsAt;
static void creds_forget(void) { /* another profile, or none: its keys are asked for at the next sync, not in 10 minutes */
  credsAt = 0;
  credsAsked = 0;
}
static void on_creds(int st, const cJSON *j, void *ud) {
  if ((int)(intptr_t)ud != syncGen)
    return; /* (the keys of the profile that was in use) */
  int asked = credsAsked;
  credsAsked = 0;
  if (st != 200 || !cJSON_IsArray(j)) {
    fprintf(stderr, "[nuvio] saved keys: http %d\n", st);
    if (asked)
      toast(T("Couldn\xe2\x80\x99t reach Nuvio"), 3000, NULL);
    return;
  }
  int has = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, j) {
    const char *pv = js_str(r, "provider", "");
    if (!strcmp(pv, "tmdb") && js_str(js_obj(r, "credential_json"), "api_key", "")[0])
      has = 1;
  }
  if (strcmp(store_get("nvHasTmdb", ""), has ? "1" : "0"))
    store_set("nvHasTmdb", has ? "1" : "0"); /* (Settings > Keys offers it when another key is in use, or none) */
  if (!has)
    tmdb_key_clear_nuvio(); /* (the one in use was another profile's, or was removed in Nuvio's app) */
  if (asked && !has)
    toast(T("Your Nuvio account has no TMDB key"), 3000, NULL);
  cJSON_ArrayForEach(r, j) {
    const char *pv = js_str(r, "provider", "");
    if (strcmp(pv, "tmdb"))
      continue;
    const char *k = js_str(js_obj(r, "credential_json"), "api_key", "");
    fprintf(stderr, "[nuvio] the account has %s TMDB key\n", k[0] ? "a" : "no");
    int o = k[0] ? tmdb_key_offer(k, 1) : TKO_SAME;
    if (o == TKO_CHECKING)
      fprintf(stderr, "[nuvio] its TMDB key is being checked\n");
    else if (asked && o == TKO_NOT_A_KEY)
      toast(T("TMDB didn\xe2\x80\x99t accept this key."), 3000, NULL);
  }
}
static void pull_creds(void) {
  double now = SDL_GetTicks() / 1000.0;
  if (credsAt && now - credsAt < 600)
    return;
  credsAt = now; /* (at most every 10 minutes) */
  cJSON *p = cJSON_CreateObject();
  cJSON_AddNumberToObject(p, "p_profile_id", nv_profile_current());
  rpc("sync_pull_provider_credentials", p, on_creds, (void *)(intptr_t)syncGen);
}
int nv_has_tmdb_key(void) {
  return nv_signed_in() && !strcmp(store_get("nvHasTmdb", ""), "1");
}
void nv_use_tmdb_key(
    void) { /* "Use the key from your Nuvio account": the user's own key goes, the account's is asked for at once */
  if (!nv_signed_in() || !nv_profile_current())
    return;
  if (tmdb_has_key() && !tmdb_key_from_nuvio())
    tmdb_key_clear();
  store_remove("tmdbNoNuvio");
  credsAt = 0;
  credsAsked = 1;
  pull_creds();
}
/* what Nuvio shows on Home: which of the addons' catalogues, in what order, under what titles (its "Catalog order"
   screen). Kept as the list of items ("nvHomeCats": addon_id, type, catalog_id, enabled, order, custom_title,
   is_collection); core/stremio.c applies it to Home. A profile that never set it has no row: Home as before */
static int homePullGen; /* the profile generation a Home pull is out for: one at a time, so a slower reply never lands
                           after a newer one */
static void on_home_cats(int st, const cJSON *j, void *ud) {
  int gen = (int)(intptr_t)ud;
  if (homePullGen == gen)
    homePullGen = 0;
  if (gen != syncGen || st != 200 || !cJSON_IsArray(j))
    return; /* (another profile since it was asked, or no answer: what is kept stays) */
  const cJSON *row = cJSON_GetArrayItem(j, 0), *items = js_arr(js_obj(row, "settings_json"), "items");
  if (!row || !nv_home_items_ok(items))
    return; /* (no row, or one this build cannot read: what is kept stays) */
  cJSON *cur = store_node("nvHomeCats");
  int n = cJSON_GetArraySize(items);
  if (n ? cur && cJSON_Compare(items, cur, 1) : !cur)
    return;
  if (n) {
    cJSON *copy = cJSON_Duplicate(items, 1);
    if (!copy || !store_set_node("nvHomeCats", copy))
      return;
  } else
    store_remove("nvHomeCats");
  fprintf(stderr, "[nuvio] Home's catalogue settings: %d entries\n", n);
  sync_home_changed(); /* Home is asked again with the new order, in a pause of the remote */
}
void nv_sync_addons(void (*cb)(int, void *), void *ud) {
  if (!nv_signed_in() || !nv_profile_current() || nv_profile_gone() || !store_get("nvOwner", NULL)) {
    if (cb)
      cb(-1, ud);
    return;
  }
  if (!tmdb_builtin())
    pull_creds();
  if (homePullGen != syncGen) {
    cJSON *hp = cJSON_CreateObject();
    cJSON_AddNumberToObject(hp, "p_profile_id", nv_profile_current());
    cJSON_AddStringToObject(hp, "p_platform", "home_catalog_shared");
    homePullGen = syncGen;
    rpc("sync_pull_home_catalog_settings", hp, on_home_cats, (void *)(intptr_t)syncGen);
  }
  AddReq *r = calloc(1, sizeof *r);
  r->cb = cb;
  r->ud = ud;
  r->gen = syncGen;
  r->whose = addon_profile();
  addonsOut++;
  char q[300];
  snprintf(q, sizeof q, "user_id=eq.%s&profile_id=eq.%d&select=*&order=sort_order.asc", store_get("nvOwner", ""),
           addon_profile());
  table_get("addons", q, on_addons, r);
}

/* ---- library, progress, watched ----------------------------------------------------------------
   Pulled here (bodies copied, not parsed), the device library copied a few titles a frame, the rest on a thread:
   parsing, merging and building what goes back. The results come back a few titles a frame. No frame pays for it. */
enum { J_PULL, J_SNAP, J_MERGE, J_APPLY };
enum { LIB_PAGES = 12, WAT_PAGES = 12, PULLS_MAX = LIB_PAGES + 1 + WAT_PAGES }; /* 500 titles and 900 rows a page */
typedef struct Job {
  void (*cb)(int, void *);
  void *ud;
  int phase, stage, off, page, gen, profile, libCapped, watCapped, changed, restarts, at, orphan, tell;
  int unread; /* a pulled page could not be parsed: nothing merged, nothing pushed */
  char *bodies[PULLS_MAX];
  int kind[PULLS_MAX], nb;
  cJSON *snap, *walk;
  unsigned libV;
  double startMs, last;
  double mark; /* the snapshot, as lib_change_ms counts: what it holds was changed before, what comes after it, later */
  char scope[160], client[48];
  int done;
  cJSON *rows[3], *prevIds, *prevLocalIds, *prevW, *prevSent;
  NmIn in;
  NmOut out;
} Job;
static Job *J;
static int pendSync;
static void (*pendCb)(int, void *);
static void *pendUd;
static Uint32 syncT;
static double pushAt, lastSyncDone;
static int pushOut, pushGen; /* the pushes still out, and whose (syncGen) */
static int syncFails;
static void push_forget(void) { /* what was to be sent belongs to the account, or the profile, that is left */
  pushAt = 0;
  syncFails = 0;
}
/* the next sync waits for the last one's pushes, or it would read what they are changing */
static int pushes_out(void) {
  return pushOut > 0 && pushGen == syncGen;
}
/* a sync or a push that failed: again in a minute, then in 2, 4, 8 and every 15 */
static void sync_retry(void) {
  double wait = syncFails < 4 ? 60.0 * (1 << syncFails) : 900.0;
  syncFails++;
  if (nv_signed_in())
    pushAt = SDL_GetTicks() / 1000.0 + wait;
}
static int fillDirty;
static double fillAt;
unsigned nv_lib_sync_age(void) {
  return syncT ? SDL_GetTicks() - syncT : 0xffffffffu;
}
void nv_push_soon(void) {
  double at = SDL_GetTicks() / 1000.0 + 5;
  if (acct_is_nuvio() && nv_signed_in() && (!pushAt || pushAt > at))
    pushAt = at;
}
static void job_free(Job *j) {
  for (int i = 0; i < j->nb; i++)
    free(j->bodies[i]);
  cJSON_Delete(j->snap);
  for (int i = 0; i < 3; i++)
    cJSON_Delete(j->rows[i]);
  cJSON_Delete(j->prevIds);
  cJSON_Delete(j->prevLocalIds);
  cJSON_Delete(j->prevW);
  cJSON_Delete(j->prevSent);
  nm_out_free(&j->out);
  free(j);
}
static void job_end(Job *j, int ok) {
  void (*cb)(int, void *) = j->cb;
  void *ud = j->ud;
  int ch = ok && j->changed;
  if (!ok && j->gen == syncGen)
    sync_retry();
  J = NULL;
  job_free(j);
  lastSyncDone = SDL_GetTicks() / 1000.0;
  if (ok)
    lib_cw_settle();
  if (cb)
    cb(ch, ud);
  if (pendSync) {
    pendSync = 0;
    nv_sync_library(pendCb, pendUd);
  }
}
static void job_step(Job *j);
static int count_rows(const char *b) {
  int n = 0;
  for (const char *p = b; (p = strstr(p, "\"content_id\"")); p += 12)
    n++;
  return n;
} /* (the page's length, no parse here) */
static void on_pull(int st, const unsigned char *b, size_t n, void *ud) {
  Job *j = ud;
  if (j->orphan) {
    job_free(j);
    return;
  }
  if (j->gen != syncGen) {
    job_end(j, 0);
    return;
  }
  if (st != 200 || !b || !n || *b != '[' || j->nb == PULLS_MAX) {
    fprintf(stderr, "[nuvio] sync stopped at stage %d (HTTP %d)\n", j->stage, st);
    job_end(j, 0);
    return;
  }
  char *c = malloc(n + 1);
  if (!c) {
    job_end(j, 0);
    return;
  }
  memcpy(c, b, n);
  c[n] = 0;
  j->bodies[j->nb] = c;
  j->kind[j->nb++] = j->stage;
  int rows = count_rows(c);
  if (j->stage == 0) {
    if (rows >= 500) {
      if (j->off < (LIB_PAGES - 1) * 500) {
        j->off += 500;
        job_step(j);
        return;
      }
      j->libCapped = 1;
    }
    j->stage = 1;
  } else if (j->stage == 1) {
    j->stage = 2;
    j->page = 1;
  } else {
    if (rows >= 900) {
      if (j->page < WAT_PAGES) {
        j->page++;
        job_step(j);
        return;
      }
      j->watCapped = 1;
    }
    j->last = atof(store_get("nvLastSync", "0"));
    j->snap = cJSON_CreateObject();
    j->tell = libHooks && libHooks->arriving();
    j->walk = lib_all()->child;
    j->libV = lib_version();
    j->mark = lib_change_ms();
    j->phase = J_SNAP;
    return;
  }
  job_step(j);
}
static void job_step(Job *j) {
  char body[160];
  const char *fn;
  if (j->stage == 0) {
    fn = "sync_pull_library";
    snprintf(body, sizeof body, "{\"p_profile_id\":%d,\"p_limit\":500,\"p_offset\":%d}", j->profile, j->off);
  } else if (j->stage == 1) {
    fn = "sync_pull_watch_progress";
    snprintf(body, sizeof body, "{\"p_profile_id\":%d}", j->profile);
  } else {
    fn = "sync_pull_watched_items";
    snprintf(body, sizeof body, "{\"p_profile_id\":%d,\"p_page\":%d,\"p_page_size\":900}", j->profile, j->page);
  }
  rpc_body(fn, strdup(body), on_pull, j);
}
static cJSON *read_json(const char *p) {
  FILE *f = fopen(p, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = n > 0 ? malloc((size_t)n + 1) : NULL;
  cJSON *j = NULL;
  if (b && fread(b, 1, (size_t)n, f) == (size_t)n) {
    b[n] = 0;
    j = cJSON_Parse(b);
  }
  free(b);
  fclose(f);
  return j;
}
static void *merge_thread(void *a) {
  plat_thread_background(15);
  Job *j = a;
  int again[3];
  if (!nm_rows_from_pages(j->bodies, j->kind, j->nb, j->rows, again)) {
    fprintf(stderr, "[nuvio] sync: a page that came down could not be read; nothing merged\n");
    j->unread = 1;
    __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
    return NULL;
  }
  char p[1400];
  snprintf(p, sizeof p, "%s/acct/%s.keys.json", store_data_dir(), j->scope);
  cJSON *kept = read_json(p);
  j->prevIds = kept ? cJSON_DetachItemFromObjectCaseSensitive(kept, "ids") : NULL;
  j->prevLocalIds = kept ? cJSON_DetachItemFromObjectCaseSensitive(kept, "localIds") : NULL;
  j->prevW = kept ? cJSON_DetachItemFromObjectCaseSensitive(kept, "w") : NULL;
  NmIn *in = &j->in;
  memset(in, 0, sizeof *in);
  /* "at" is the sync these lists come from. Unless that is the last one the account took whole, what it sent may not be
     there: marks added go up again, marks taken off are still to be taken off */
  const cJSON *at = cJSON_GetObjectItemCaseSensitive(kept, "at");
  in->oldKeys = !cJSON_IsNumber(at);
  if (!in->oldKeys && at->valuedouble != j->last) {
    j->prevSent = cJSON_DetachItemFromObjectCaseSensitive(kept, "wOn");
    cJSON *off = cJSON_GetObjectItemCaseSensitive(kept, "wOff"), *e;
    while (cJSON_IsArray(j->prevW) && off && (e = off->child))
      cJSON_AddItemToArray(j->prevW, cJSON_DetachItemViaPointer(off, e));
  }
  cJSON_Delete(kept);
  in->lib = j->snap;
  in->rLib = j->rows[0];
  in->rProg = j->rows[1];
  in->rWat = j->rows[2];
  in->prevIds = j->prevIds;
  in->prevLocalIds = j->prevLocalIds;
  in->prevW = j->prevW;
  in->prevSent = j->prevSent;
  in->last = j->last;
  in->now = j->startMs;
  in->profile = j->profile;
  in->client = j->client;
  in->tell = j->tell;
  in->libCapped = j->libCapped;
  in->watCapped = j->watCapped;
  in->libShort = again[0] > 0;
  in->watShort = again[2] > 0;
  if (in->libShort || in->watShort)
    fprintf(stderr,
            "[nuvio] sync: rows that came down twice, so others are missing: library %d, watched %d; nothing is taken "
            "as removed there, and it is read again\n",
            again[0], again[2]);
  nm_merge(in, &j->out);
  {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddItemReferenceToObject(o, "ids", j->out.libIds);
    cJSON_AddItemReferenceToObject(o, "localIds", j->out.libLocalIds);
    cJSON_AddItemReferenceToObject(o, "w", j->out.wKeys);
    cJSON_AddItemReferenceToObject(o, "wOn", j->out.wOn);
    cJSON_AddItemReferenceToObject(o, "wOff", j->out.wOff);
    cJSON_AddNumberToObject(o, "at", j->mark);
    char *t = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (t) {
      /* (checked to the last byte: a file cut short would lose all three lists) */
      if (!store_write_atomic(p, t, strlen(t)))
        fprintf(stderr, "[nuvio] could not write %s\n", p);
      free(t);
    }
  }
  __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
  return NULL;
}
void nv_sync_library(void (*cb)(int, void *), void *ud) {
  if (!acct_is_nuvio() || !nv_signed_in() || !nv_profile_current() || nv_profile_gone()) {
    if (cb)
      cb(0, ud);
    return;
  }
  if (pushes_out() && !J) {
    if (!pushAt)
      pushAt = SDL_GetTicks() / 1000.0 + 5;
    if (cb)
      cb(0, ud);
    return;
  } /* the last one's pushes are still out */
  if (J && J->gen == syncGen) {
    if (cb)
      cb(0, ud);
    return;
  } /* one at a time */
  if (J && J->phase == J_MERGE) {
    pendSync = 1;
    pendCb = cb;
    pendUd = ud;
    return;
  } /* the old profile's thread finishes first */
  if (J) {
    Job *o = J;
    J = NULL;
    if (o->cb)
      o->cb(0, o->ud);
    o->cb = NULL;
    if (o->phase == J_PULL)
      o->orphan = 1;
    else
      job_free(o);
  }

  syncT = SDL_GetTicks();
  pushAt = 0;
  Job *j = calloc(1, sizeof *j);
  j->cb = cb;
  j->ud = ud;
  j->gen = syncGen;
  j->profile = nv_profile_current();
  j->startMs = now_ms();
  nv_scope(j->profile, j->scope, sizeof j->scope);
  snprintf(j->client, sizeof j->client, "%s", client_id());
  J = j;
  job_step(j);
}
/* names and pictures for titles that came down without them (progress rows carry none): one change for all of them */
static void on_meta_fill(cJSON *m, void *ud) {
  char *id = ud;
  cJSON *l = lib_get(id);
  free(id);
  if (!l || !m)
    return;
  static const char *const k[4] = { "name", "poster", "background", "logo" };
  for (int i = 0; i < 4; i++) {
    const char *v = js_str(m, k[i], "");
    if (*v && !js_str(l, k[i], "")[0]) {
      cJSON_DeleteItemFromObjectCaseSensitive(l, k[i]);
      cJSON_AddStringToObject(l, k[i], v);
      fillDirty = 1;
      fillAt = SDL_GetTicks() / 1000.0 + 1;
    }
  }
}
/* When a title without a name may be asked about again: one that no addon knows would be asked of each of them at every
   sync. Half an hour later, then after twice as long each time, up to a day; at once with other addons or in another
   profile */
#define NAMELESS 512
#define NAME_AGAIN_S 1800
#define NAME_AGAIN_MAX_S 86400
static struct {
  unsigned long long id; /* (the FNV-1a of the id, which an addon may make as long as it likes) */
  double due, wait;
} nameless[NAMELESS];
static int nNameless, nextNameless, namesGen;
void nv_names_again(void) {
  nNameless = nextNameless = 0;
}
static int name_due(const char *id, double now) {
  int i = 0;
  unsigned long long h = 14695981039346656037ULL;
  for (const char *p = id; *p; p++)
    h = (h ^ (unsigned char)*p) * 1099511628211ULL;
  while (i < nNameless && nameless[i].id != h)
    i++;
  if (i < nNameless && now < nameless[i].due)
    return 0;
  if (i == nNameless) {
    if (nNameless < NAMELESS)
      nNameless++;
    else { /* (full: the place of the one met longest ago) */
      i = nextNameless;
      nextNameless = (nextNameless + 1) % NAMELESS;
    }
    nameless[i].id = h;
    nameless[i].wait = NAME_AGAIN_S / 2.0;
  }
  nameless[i].wait = fmin(nameless[i].wait * 2, NAME_AGAIN_MAX_S);
  nameless[i].due = now + nameless[i].wait;
  return 1;
}
static void fill_names(void) {
  int n = 0;
  double now = SDL_GetTicks() / 1000.0;
  if (player_open())
    return; /* (the sync after the film asks) */
  if (namesGen != syncGen) {
    namesGen = syncGen;
    nv_names_again();
  }
  cJSON *it;
  cJSON_ArrayForEach(it, lib_all()) {
    if (n >= 40)
      break;
    if (js_str(it, "name", "")[0] || !name_due(js_str(it, "_id", ""), now))
      continue;
    sb_meta(js_str(it, "type", "movie"), js_str(it, "_id", ""), on_meta_fill, strdup(js_str(it, "_id", "")));
    n++;
  }
}
#define SNAP_SLICE 40
#define APPLY_SLICE 40
/* The pushes of one sync. nvLastSync moves to the sync's snapshot once all of them were taken, not before: the watched
   keys kept for the next merge already list what was pushed, so after a push that failed the next sync found titles
   watched here in the keys, missing from the answer and not changed since nvLastSync, read them as unwatched on the
   phone and unwatched them here. With nvLastSync left where it was, they count as changed here since the last sync,
   and go up again. */
typedef struct {
  int left, failed, gen;
  double start;
} Pushes;
static void pushes_settle(Pushes *p) {
  if (--p->left > 0)
    return;
  if (p->failed) {
    fprintf(stderr, "[nuvio] a sync that is not whole: the next one starts from the previous one\n");
    if (p->gen == syncGen)
      sync_retry();
  } else if (p->gen == syncGen && atof(store_get("nvLastSync", "0")) < p->start) { /* (a later sync may have ended) */
    char t[32];
    snprintf(t, sizeof t, "%.0f", p->start);
    store_set("nvLastSync", t);
    syncFails = 0;
  }
  free(p);
}
static void on_pushed(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b;
  (void)n;
  Pushes *p = ud;
  if (p->gen == pushGen)
    pushOut--;
  if (st < 200 || st >= 300) {
    fprintf(stderr, "[nuvio] a push answered HTTP %d\n", st);
    p->failed = 1;
  }
  pushes_settle(p);
}
static void send_body(const char *fn, char **body, int n, const char *what, Pushes *p) {
  if (!*body)
    return;
  if (p) {
    p->left++;
    if (pushGen != p->gen)
      pushOut = 0;
    pushGen = p->gen;
    pushOut++;
  }
  rpc_body(fn, *body, p ? on_pushed : NULL, p);
  *body = NULL;
  if (n)
    fprintf(stderr, "[nuvio] %s pushed: %d\n", what, n);
}
static void job_tick(Job *j) {
  if (j->phase == J_PULL)
    return;
  if (j->phase == J_MERGE) {
    if (!__atomic_load_n(&j->done, __ATOMIC_ACQUIRE))
      return;
    j->phase = J_APPLY;
    j->at = 0;
    if (j->unread) {
      job_end(j, 0);
      return;
    }
  }
  if (j->gen != syncGen) {
    job_end(j, 0);
    return;
  }
  if (j->phase == J_SNAP) {
    if (lib_version() != j->libV) {
      if (++j->restarts > 3) {
        job_end(j, 0);
        return;
      }
      cJSON_Delete(j->snap);
      j->snap = cJSON_CreateObject();
      j->walk = lib_all()->child;
      j->libV = lib_version();
      j->mark = lib_change_ms();
      return;
    } /* changed under the walk (it holds a pointer in) */
    for (int k = 0; k < SNAP_SLICE && j->walk; k++, j->walk = j->walk->next) {
      cJSON *d =
          iptv_is_id(j->walk->string) ? NULL : cJSON_Duplicate(j->walk, 1); /* (a playlist's channel stays here) */
      if (d && d->string)
        cJSON_AddItemToObject(j->snap, j->walk->string, d);
      else
        cJSON_Delete(d);
    }
    if (j->walk)
      return;
    j->phase = J_MERGE;
    pthread_t t;
    if (pthread_create(&t, NULL, merge_thread, j)) {
      j->phase = J_APPLY;
      job_end(j, 0);
    } else
      pthread_detach(t);
    return;
  }
  /* J_APPLY: into the live library; a title changed here since the walk began keeps its place for the next sync */
  cJSON *lib = lib_all();
  NmOut *o = &j->out;
  for (int k = 0; k < APPLY_SLICE && j->at < o->nChanged; k++, j->at++) {
    cJSON *it = o->changed[j->at];
    const char *id = js_str(it, "_id", "");
    cJSON *live = cJSON_GetObjectItemCaseSensitive(lib, id); /* (not lib_get: this loop swaps titles, and lib_get's
                                                                  index is only built again after store_set_node) */
    if (live && js_num(live, "nvAt", 0) != js_num(it, "nvAt", 0)) {
      nm_into_live(live, it, j->mark);
      nm_tell_into_live(live, it, j->mark, j->startMs);
      j->changed = 1;
      continue;
    }
    cJSON_DetachItemViaPointer(j->snap, it);
    if (live)
      cJSON_ReplaceItemViaPointer(lib, live, it);
    else
      cJSON_AddItemToObject(lib, js_str(it, "_id", ""), it);
    j->changed = 1;
  }
  if (j->changed)
    store_set_node("lib", lib); /* (the store's serial moves: whoever walks the library starts its walk again) */
  if (j->at < o->nChanged)
    return;
  if (o->refusedShrink)
    fprintf(stderr, "[nuvio] library changes held back: they would have emptied most of the list\n");
  Pushes *ps = calloc(1, sizeof *ps);
  if (ps) {
    ps->left = 1; /* (held until every push is sent: one answered at once does not settle them) */
    ps->gen = j->gen;
    ps->start = j->mark;
    ps->failed = j->in.libShort || j->in.watShort; /* (the next one starts from the previous one too) */
  }
  for (int i = 0; i < o->nPushLib; i++)
    send_body("sync_push_library_items", &o->pushLib[i], i ? 0 : o->nLib, "library", ps);
  for (int i = 0; i < o->nDelLib; i++)
    send_body("sync_delete_library_items", &o->delLib[i], i ? 0 : o->nLibDel, "library removals", ps);
  send_body("sync_delete_watch_progress", &o->delProg, 0, "", ps);
  send_body("sync_push_watch_progress", &o->pushProg, o->nProg, "progress", ps);
  send_body("sync_delete_watched_items", &o->delW, 0, "", ps);
  send_body("sync_push_watched_items", &o->pushW, o->nW, "watched", ps);
  if (o->nDated)
    fprintf(stderr, "[nuvio] of these, given a date of their own: %d\n", o->nDated);
  if (ps)
    pushes_settle(ps);
  else { /* (no memory to follow them: as before, the sync counts as done) */
    char t[32];
    snprintf(t, sizeof t, "%.0f", j->mark);
    store_set("nvLastSync", t);
  }
  if (j->changed)
    lib_commit();
  if (o->nTold && libHooks)
    libHooks->arrived();
  fill_names();
  job_end(j, 1);
}
void nv_tick(void) {
  double now = SDL_GetTicks() / 1000.0;
  if (J)
    job_tick(J);
  if (pushAt > 0 && now >= pushAt && !J && !pushes_out() && (!player_open() || now - lastSyncDone >= 180)) {
    pushAt = 0;
    nv_sync_library(NULL, NULL);
  } /* (during a film at most every 3 minutes; stopping sends it at once) */
  if (fillDirty && now >= fillAt) {
    fillDirty = 0;
    lib_commit();
  }
  if (addonsRetryAt > 0 && (double)time(NULL) >= addonsRetryAt) {
    addonsRetryAt = 0;
    sync_addons_again();
  }
  {
    static int asked;
    if (!asked && now > 4 && nv_signed_in()) {
      asked = 1;
      nv_pull_profiles(NULL, NULL);
    }
  } /* the names and PIN locks as they are now; nothing waits for it */
}
