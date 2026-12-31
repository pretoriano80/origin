/* the Nuvio session when an account is signed out while a request is on its way, and what goes with an account when the
   device changes to another one: src/core/nuvio.c over the real store, with a made-up network */
#include "core/net.h"
#include "core/nuvio.h"
#include "core/store.h"
#include "core/stremio.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails;
#define CHECK(c)                                          \
  do {                                                    \
    if (!(c)) {                                           \
      fails++;                                            \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    }                                                     \
  } while (0)

/* ---- the network: each request waits for the test's answer --------------------------------------------------- */
static struct {
  char url[256], bearer[64], body[512];
  NetCb cb;
  void *ud;
} q[16];
static int nq;
unsigned net_post_hdr_t(const char *url, const char *body, const char *type, const char *headers, int timeoutMs,
                        NetCb cb, void *ud) {
  (void)type;
  (void)timeoutMs;
  const char *b = strstr(headers, "Bearer ");
  snprintf(q[nq].url, sizeof q[nq].url, "%s", url);
  snprintf(q[nq].bearer, sizeof q[nq].bearer, "%.*s", b ? (int)strcspn(b + 7, "\n") : 0, b ? b + 7 : "");
  snprintf(q[nq].body, sizeof q[nq].body, "%s", body ? body : "");
  q[nq].cb = cb;
  q[nq].ud = ud;
  return (unsigned)++nq;
}
unsigned net_send(const char *method, const char *url, const char *headers, const void *body, size_t len, int timeoutMs,
                  NetCb cb, void *ud) {
  (void)method;
  (void)len;
  return net_post_hdr_t(url, body, "", headers, timeoutMs, cb, ud);
}
static int asked(const char *part) { /* the place of a waiting request, -1: none */
  for (int i = 0; i < nq; i++)
    if (strstr(q[i].url, part))
      return i;
  return -1;
}
static void answer(const char *part, int st, const char *json) {
  int i = asked(part);
  CHECK(i >= 0);
  if (i < 0)
    return;
  NetCb cb = q[i].cb;
  void *ud = q[i].ud;
  memmove(q + i, q + i + 1, sizeof q[0] * (size_t)(--nq - i));
  cb(st, (const unsigned char *)json, strlen(json), ud);
}
/* ---- the rest of the app --------------------------------------------------------------------------------------- */
void plat_thread_background(void) {}
int plat_random(void *buf, int n) {
  memset(buf, 0xab, (size_t)n);
  return 1;
}
const char *plat_device_name(void) {
  return "TV";
}
int acct_is_nuvio(void) {
  return !strcmp(store_get("acctKind", ""), "nuvio");
}
int device_kids_active(void) {
  return 0;
}
void lib_invalidate(void) {}
int sb_signed_in(void) {
  return 1;
}
int sp_current(void) {
  return 0;
}
void recs_account_changed(void) {}
void sb_account_moved(void) {}
void tmdb_key_clear_nuvio(void) {}
void lib_forget_kept(void) {}
const char *sb_auth_key(void) {
  return store_get("authKey", NULL);
}

static int ok, answered;
static void done(int o, const char *err, void *ud) {
  (void)err;
  (void)ud;
  ok = o;
  answered++;
}
static void sign_in(const char *who, int expiresIn) {
  char j[400];
  nv_login_email(who, "x", done, NULL);
  snprintf(j, sizeof j,
           "{\"access_token\":\"at-%s\",\"refresh_token\":\"rt-%s\",\"expires_in\":%d,\"user\":{\"id\":\"%s\"}}", who,
           who, expiresIn, who);
  answer("grant_type=password", 200, j);
  CHECK(ok && nv_signed_in());
}
static const char *AGAIN = "{\"access_token\":\"at-new\",\"refresh_token\":\"rt-new\",\"expires_in\":3600}";
static int st;
static void on_rpc(int s, const unsigned char *b, size_t n, void *ud) {
  (void)b;
  (void)n;
  (void)ud;
  st = s;
}

/* signed out with a token that has to be renewed first: the renewal's answer comes after the sign-out */
static void signed_out(void) {
  sign_in("ann", 10);
  nv_logout();
  CHECK(!nv_signed_in());
  answer("grant_type=refresh_token", 200, AGAIN);
  CHECK(!nv_signed_in() && !store_get("nvAccess", NULL) && !store_get("nvRefresh", NULL));
  int i = asked("/logout"); /* that session is still ended on the server */
  CHECK(strstr(q[i].url, "/auth/v1/logout?scope=local")); /* that one alone: the phone stays signed in */
  CHECK(i >= 0 && !strcmp(q[i].bearer, "at-new"));
  answer("/logout", 204, "");
}
/* the same, and somebody else is in before it comes */
static void someone_else(void) {
  sign_in("ann", 10);
  nv_logout();
  sign_in("bob", 3600);
  answer("grant_type=refresh_token", 200, AGAIN);
  CHECK(!strcmp(store_get("nvAccess", ""), "at-bob") && !strcmp(store_get("nvRefresh", ""), "rt-bob"));
  answer("/logout", 204, "");
  nv_logout();
  CHECK(!strcmp(q[asked("/logout")].bearer, "at-bob"));
  answer("/logout", 204, "");
  /* the other one is out as well before it comes: the renewed token ends its own session, not theirs */
  sign_in("ann", 10);
  nv_logout();
  sign_in("bob", 10);
  nv_logout();
  answer("grant_type=refresh_token", 200, AGAIN);
  int outs = 0;
  for (int i = 0; i < nq; i++)
    outs += strstr(q[i].url, "/logout") && !strcmp(q[i].bearer, "at-new");
  CHECK(outs == 1);
  answer("/logout", 204, "");
  /* refused, not renewed: it is not the new session that ended */
  sign_in("ann", 10);
  nv_logout();
  sign_in("bob", 3600);
  answer("grant_type=refresh_token", 400, "{\"error\":\"invalid_grant\"}");
  CHECK(nv_signed_in() && !nv_session_lost());
  /* an answer for the first account does not reach the second */
  st = -1;
  nv_rpc_raw("anything", "{}", on_rpc, NULL);
  nv_logout();
  answer("/logout", 204, "");
  sign_in("ann", 3600);
  answer("rpc/anything", 200, "[]");
  CHECK(st == 401 && nv_signed_in());
  /* the server is down when the token has to be renewed: that is no answer, not "signed out" */
  store_set("nvExp", "1");
  nv_rpc_raw("anything", "{}", on_rpc, NULL);
  answer("grant_type=refresh_token", 503, "");
  CHECK(st == 0 && nv_signed_in());
  /* nor is the page of something in between: a filter, a hotspot's login, the server's own front */
  static const int codes[] = { 400, 401, 403 };
  static const char *const pages[] = { "<html><title>Blocked</title></html>", "", "{}", "[\"error\"]" };
  for (int i = 0; i < 12; i++) {
    store_set("nvExp", "1");
    st = -1;
    nv_rpc_raw("anything", "{}", on_rpc, NULL);
    answer("grant_type=refresh_token", codes[i % 3], pages[i / 3]);
    CHECK(st == 0 && nv_signed_in() && !nv_session_lost());
  }
  store_set("nvExp", "1");
  nv_rpc_raw("anything", "{}", on_rpc, NULL);
  answer("grant_type=refresh_token", 200, AGAIN);
  answer("rpc/anything", 200, "[]");
  CHECK(st == 200 && !strcmp(store_get("nvAccess", ""), "at-new"));
  /* the server's own no does end it, in each of the forms it has */
  static const char *const noes[] = {
    "{\"code\":400,\"error_code\":\"refresh_token_not_found\",\"msg\":\"Invalid Refresh Token\"}",
    "{\"error\":\"invalid_grant\",\"error_description\":\"Invalid Refresh Token\"}",
    "{\"code\":401,\"msg\":\"Invalid token\"}",
  };
  nv_logout();
  answer("/logout", 204, "");
  for (int i = 0; i < 3; i++) {
    sign_in("ann", 10);
    nv_rpc_raw("anything", "{}", on_rpc, NULL);
    answer("grant_type=refresh_token", 400, noes[i]);
    CHECK(st == 401 && nv_session_lost());
    nv_logout(); /* (nothing to tell the server) */
  }
}
/* two accounts on the device: For You's languages and Nuvio's Home settings go with their own */
static void two_accounts(void) {
  store_set("authKey", "stremio");
  store_set("recsLang1", "es");
  acct_begin_add();
  CHECK(!store_get("recsLang1", NULL));
  sign_in("ann", 3600);
  store_set("nvOwner", "ann");
  store_set("nvProfile", "1");
  store_set("recsLang1", "hi");
  store_set("recsLang2", "ml");
  store_set_node("nvHomeCats", cJSON_Parse("[{\"catalog_id\":\"top\"}]"));
  acct_switch();
  CHECK(!strcmp(store_get("authKey", ""), "stremio") && !strcmp(store_get("recsLang1", ""), "es"));
  CHECK(!store_get("recsLang2", NULL) && !store_node("nvHomeCats"));
  acct_switch();
  CHECK(!store_get("authKey", NULL) && !strcmp(store_get("recsLang1", ""), "hi"));
  CHECK(!strcmp(store_get("recsLang2", ""), "ml") && cJSON_GetArraySize(store_node("nvHomeCats")) == 1);
}

/* the sign-in code: which of Nuvio's two logins, and the page it is approved on. In a process of its own, as the
   server's settings are read once */
static void login_case(const char *server, const char *page, int device, const char *want) {
  fflush(stdout);
  pid_t pid = fork();
  if (!pid) {
    char w[300];
    fails = 0;
    setenv("SB_NV_URL", server, 1);
    page ? setenv("SB_NV_PAGE", page, 1) : unsetenv("SB_NV_PAGE");
    nv_qr_start(done, NULL);
    answer("/auth/v1/signup", 200, "{\"access_token\":\"anon\"}");
    const char *call = device ? "/rpc/start_device_login_session" : "/rpc/start_tv_login_session";
    int i = asked(call);
    CHECK(i >= 0 && nq == 1);
    if (i < 0)
      _exit(1);
    snprintf(w, sizeof w, "\"p_redirect_base_url\":\"%s\"", want);
    CHECK(strstr(q[i].body, w) && !strcmp(q[i].bearer, "anon"));
    CHECK(!!strstr(q[i].body, "\"p_device_type\":\"tv\"") == device);
    ok = 0;
    answer(
        call, 200,
        device
            ? "[{\"device_code\":\"long-code\",\"user_code\":\"ABC123\",\"verification_uri_complete\":\"https://x/l\"}]"
            : "[{\"code\":\"long-code\",\"web_url\":\"https://x/l\"}]");
    CHECK(ok && nv_qr_typed() == device && !strcmp(nv_qr_link(), "https://x/l"));
    CHECK(!device || !strcmp(nv_qr_code(), "ABC123"));
    nv_qr_poll(done, NULL); /* the long code, not the one that is shown */
    i = asked("/rpc/poll_tv_login_session");
    CHECK(i >= 0 && strstr(q[i].body, "\"p_code\":\"long-code\""));
    answer("/rpc/poll_tv_login_session", 200, "[{\"status\":\"approved\"}]");
    i = asked("/functions/v1/tv-logins-exchange");
    CHECK(i >= 0 && strstr(q[i].body, "\"code\":\"long-code\""));
    _exit(fails != 0);
  }
  int rc = 1;
  waitpid(pid, &rc, 0);
  if (rc) {
    fails++;
    printf("FAIL login: %s, page %s\n", server, page ? page : "(none)");
  }
}
static void logins(void) {
  login_case("https://own.test", "https://own.test/tv-login", 0, "https://own.test/tv-login");
  login_case("https://own.test", "https://web.test/link", 1, "https://web.test/link");
  login_case("https://own.test", "https://web.test", 0, "https://web.test/tv-login");
  login_case("https://own.test:8443", NULL, 0, "https://own.test:8443/tv-login");
  login_case("https://api.nuvio.tv", NULL, 1, "https://nuvio.tv/link");
  login_case("https://api.nuvio.tv", "https://nuvio.tv/tv-login", 0, "https://nuvio.tv/tv-login");
  /* not Nuvio's, though its name is in them */
  login_case("https://nuvio.tv.own.test", NULL, 0, "https://nuvio.tv.own.test/tv-login");
  login_case("https://mynuvio.tv", NULL, 0, "https://mynuvio.tv/tv-login");
}

int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  setenv("SB_NV_URL", "http://nuvio.test", 1);
  store_init(argv[1]);
  logins(); /* (before anything reads the settings) */
  signed_out();
  someone_else();
  two_accounts();
  CHECK(nq == 0);
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
