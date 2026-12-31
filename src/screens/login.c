/* Sign in: a code to scan with the phone on the left, email and password on the right. */
#include "screens/login.h"
#include "screens/splash.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/store.h"
#include "core/json.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/qr.h"
#include "ui/img.h"
#include "ui/glass.h"
#include "ui/widgets.h"
#include "ui/osk.h"
#include "ui/tedit.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include "core/hit.h"
#include "core/nuvio.h"
#include "core/prof.h"
#include "screens/profiles.h"
#include "core/sync.h"
#include "screens/board.h"
#include <stdlib.h>
#include <math.h>
#include "core/form.h"
#include "core/touch.h"
#include "screens/phone.h"

static struct {
  int zone; /* 0 email, 1 password, 2 button, 3 the service (Stremio | Nuvio) */
  int svc, polling, loadingProfiles, adding,
      again; /* svc: 0 Stremio, 1 Nuvio; adding: the other account waits, Back returns to it; again: a new
                session for the Stremio account in use, whose old one ended (Back: as it was) */
  int editing; /* OK on a field: typing goes in */
  int asking; /* the password is being typed in the system's own secure dialog (plat_secret_ask) */
  char email[128], pass[128], err[256];
  char code[32], link[400], stat[256]; /* (a reason in the language: Russian's no-keys one is 222 bytes) */
  int qrOk, started;
  double pollAt;
  double codeTill; /* Stremio's code is dead after this */
  double qrAgain; /* no code came: when it is asked for again (0: not) */
  int qrFails;
  unsigned pollReq;
  char qrKey[256]; /* the session the code brought */
  int revealed;
  double revealAt;
  Timer1 in;
  int sending; /* the email and password are out: the button says so, and OK does not send them again */
  int done;
  Timer1 doneT;
  int left;
  double doneAt;
  int restarting;
  Timer1 restart;
  Nudge nudge;
  double t0;
  Osk osk;
  TEdit te; /* the caret and selection in the field being edited (email or password) */
  int teZone; /* the field te belongs to */
} L;
static int visit; /* counts the times an account came down on this page (outlives L): whose a late answer is */

static void reveal(void) {
  if (L.revealed)
    return;
  L.revealed = 1;
  timer_start(&L.in, 0.79f);
}
/* a code of link.stremio.com lives 5 minutes (measured). Its answers do not say so: a code nobody has used yet and one
   that is gone are both "Invalid or expired token" */
#define CODE_LIFE_S 300
void login_finish(const char *ak);
static void start_qr(void);
static void on_again(int ok, const char *err, void *ud) {
  (void)ud;
  if (SCR != SCR_LOGIN) { /* (Back was pressed before the answer) */
    if (ok)
      sync_after_switch();
    return;
  }
  if (ok) {
    login_finish(sb_auth_key());
    return;
  }
  snprintf(L.err, sizeof L.err, "%s", err && *err ? err : T("Sign-in failed"));
  L.started = 0;
  start_qr(); /* (that code is used up) */
}
static void qr_signed_in(const char *key) {
  if (L.again) {
    L.qrOk = 0;
    sb_sign_in_again(key, on_again, NULL);
  } else
    login_finish(key);
}
/* The code's page hands over the session of the browser it was opened in: a log out there would end it here too. So
   Stremio is asked for one of this device's own; without one, the browser's is used */
static void on_own_session(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  L.pollReq = 0;
  if (L.done || L.svc)
    return;
  cJSON *j = status == 200 ? net_json(body) : NULL;
  const cJSON *r = js_obj(j, "result");
  const char *ak = js_str(r, "authKey", "");
  int own = *ak && *js_str(js_obj(r, "user"), "_id", "") && strlen(ak) < sizeof L.qrKey && strcmp(ak, L.qrKey);
  if (own)
    snprintf(L.qrKey, sizeof L.qrKey, "%s", ak);
  fprintf(stderr, "[account] signed in to Stremio with the code: %s\n",
          own   ? "this device has a session of its own"
          : *ak ? "the same session as the browser's, Stremio gave no other"
                : "the same session as the browser's, Stremio refused another");
  if (!own && !*ak)
    fprintf(stderr, "[account] its answer: HTTP %d, %.120s\n", status,
            js_str(js_obj(j, "error"), "message", "no reason"));
  net_json_free(j);
  qr_signed_in(L.qrKey);
}
static void on_read(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  L.pollReq = 0;
  if (status != 200 || L.done || L.svc)
    return;
  cJSON *j = net_json(body);
  if (!j)
    return;
  const cJSON *r = js_obj(j, "result");
  const char *ak = js_str(r, "authKey", NULL);
  if (!ak)
    ak = js_str(r, "auth_key", NULL);
  if (ak && *ak) {
    snprintf(L.qrKey, sizeof L.qrKey, "%s", ak);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "LoginWithToken");
    cJSON_AddStringToObject(o, "token", ak);
    char *ask = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    L.pollReq = ask ? net_post_json(STREMIO_API "/api/loginWithToken", ask, on_own_session, NULL) : 0;
    free(ask);
    if (!L.pollReq)
      qr_signed_in(L.qrKey);
  }
  cJSON_Delete(j);
  if (!(ak && *ak) && L.qrOk &&
      app_now() >= L.codeTill) { /* asked one last time (it may have been used while the app was away) */
    L.started = 0;
    L.code[0] = L.link[0] = 0; /* (a new one may not come: the dead one is not left on the screen) */
    start_qr();
  }
}
/* no code: said in its place, and asked for again on its own (5, 10, 20, then every 40 s): a TV is often at this page
   before its network is up */
static void qr_failed(const char *why) {
  snprintf(L.stat, sizeof L.stat, "%s", why);
  L.qrAgain = app_now() + 5 * (1 << (L.qrFails < 3 ? L.qrFails : 3));
  L.qrFails++;
  reveal();
}
/* no code came: a TV has its fields; a phone shows no code, and "Sign in with your browser" is what is missing there */
static const char *no_code(void) {
  return form_touch() ? L.svc ? T("Couldn’t reach Nuvio") : T("Couldn’t reach Stremio")
                      : T("QR unavailable — use email");
}
static void on_create(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  if (L.svc)
    return;
  cJSON *j = status == 200 ? net_json(body) : NULL;
  const char *code = js_str(j, "code", NULL), *link = js_str(j, "link", NULL);
  if (!code || !*code) {
    qr_failed(no_code());
    cJSON_Delete(j);
    return;
  }
  snprintf(L.code, sizeof L.code, "%s", code);
  snprintf(L.link, sizeof L.link, "%s", link ? link : "");
  if (!L.link[0])
    snprintf(L.link, sizeof L.link, "https://link.stremio.com/%s", code);
  L.stat[0] = 0;
  L.qrFails = 0;
  L.qrOk = 1; /* (no status under the code: it simply works) */
  L.pollAt = app_now() + 2.5;
  L.codeTill = app_now() + CODE_LIFE_S;
  reveal(); /* everything comes in once the code is drawn */
  cJSON_Delete(j);
}
/* in at Nuvio, its profiles still to come: on this page that is the only way the account in use can be a Nuvio one */
static int nv_waits(void) {
  return acct_is_nuvio() && nv_signed_in();
}
static void on_nv_qr(int ok, const char *err, void *ud) {
  (void)ud;
  if (!L.svc || nv_waits())
    return;
  if (!ok) {
    qr_failed(err && *err ? T(err) : no_code());
    return;
  }
  snprintf(L.code, sizeof L.code, "%s", nv_qr_code());
  snprintf(L.link, sizeof L.link, "%s", nv_qr_link());
  L.stat[0] = 0;
  L.qrFails = 0;
  L.qrOk = 1;
  L.pollAt = app_now() + nv_qr_poll_s();
  reveal();
}
static void ask_profiles(void);
static void start_qr(void) {
  if (L.started)
    return;
  L.started = 1;
  L.qrAgain = 0;
  L.qrOk = 0;
  if (nv_waits())
    ask_profiles(); /* (they did not come: asked for again, no new code) */
  else if (L.svc)
    nv_qr_start(on_nv_qr, NULL);
  else
    net_get("https://link.stremio.com/api/create", on_create, NULL);
}
/* the profiles are being asked for, and the page shows nothing else (asked for again after a failure, it stays) */
static int loading_page(void) {
  return L.loadingProfiles && !L.qrFails;
}
static void nv_leave(void) { /* another way in was chosen while Nuvio's profiles would not come: that session goes */
  if (!nv_waits())
    return;
  nv_logout();
  L.loadingProfiles = L.qrFails = 0;
  L.stat[0] = 0;
  L.qrAgain = app_now(); /* (a code again, unless the other way in works at once) */
}
static void set_service(int v) { /* only the chosen service is asked: a Stremio user never reaches Nuvio's server */
  if (v == L.svc || (v && !nv_configured()) || L.done || L.sending || loading_page() || L.adding)
    return;
  nv_leave();
  L.svc = v;
  if (L.pollReq)
    net_cancel(L.pollReq);
  L.pollReq = 0;
  L.polling = 0;
  L.qrOk = 0;
  L.code[0] = L.link[0] = L.stat[0] = L.err[0] = 0;
  L.started = L.qrFails = 0;
  start_qr();
}
/* one of the answers the page waits for. One that comes after the page has left, or the last account's, does not
   count */
static void step(void *ud) {
  if (L.done && (int)(intptr_t)ud == visit && --L.left <= 0 && !L.restarting) {
    L.restarting = 1;
    timer_start(&L.restart, 0.5f);
  }
}
static void on_user(int ok, const char *err, void *ud) {
  (void)ok;
  (void)err;
  step(ud);
}
static void on_addons(int changed, void *ud) {
  if (changed > 0 && L.done)
    sb_meta_addons_changed(); /* (a profile's first time here: its addons come in after Home was dropped) */
  else if (changed > 0)
    sync_addons_came(); /* (the page did not wait this long: Home is up, made without them) */
  step(ud);
}
static void on_lib(int changed, void *ud) {
  (void)changed;
  step(ud);
}
/* signed in: the two halves step back, a slim line runs while the account comes down (library, addons), then
   the start screen fades in over it and Home is revealed from there like at any start: complete, never in pieces */
void login_finish(const char *ak) {
  if (L.done)
    return;
  L.done = 1;
  L.editing = 0;
  SDL_StopTextInput();
  timer_start(&L.doneT, 0.6f);
  L.doneAt = app_now();
  L.left = 3;
  void *me = (void *)(intptr_t)++visit;
  sb_finish_login(ak, on_user, me);
  sb_sync_addons(on_addons, me);
  sb_pull_library(on_lib, me);
}
void login_profile_go(int index) {
  if (L.done)
    return;
  prof_select(index);
  L.done = 1;
  L.editing = 0;
  SDL_StopTextInput();
  osk_close(&L.osk);
  timer_start(&L.doneT, 0.6f);
  L.doneAt = app_now();
  L.left = 2;
  void *me = (void *)(intptr_t)++visit;
  sb_sync_addons(on_addons, me);
  sb_pull_library(on_lib, me);
}
static void stop_typing(void) {
  L.editing = 0;
  SDL_StopTextInput();
  osk_close(&L.osk);
}
static void on_profiles(int ok, const char *err, void *ud) {
  (void)ud;
  if (!L.loadingProfiles)
    return; /* (not waited for any more) */
  L.loadingProfiles = 0;
  if (!ok && nv_signed_in()) { /* the session is good: said in the code's place, and asked for again by itself */
    qr_failed(T(err && *err ? err : "Sign-in failed"));
    return;
  }
  if (!ok) {
    login_back_to_form();
    snprintf(L.err, sizeof L.err, "%s", T(err && *err ? err : "Sign-in failed"));
    return;
  }
  L.qrFails = L.sending = 0;
  L.stat[0] = L.err[0] = 0;
  stop_typing();
  if (getenv("SB_NV_PROFILE")) {
    login_profile_go(atoi(getenv("SB_NV_PROFILE")));
    return;
  } /* development: chosen without the remote */
  profiles_open(PF_SIGNIN);
}
static void ask_profiles(void) {
  L.loadingProfiles = 1;
  nv_pull_profiles(on_profiles, NULL);
}
static void nv_signed(void) {
  L.qrOk = L.qrFails = 0;
  L.qrAgain = 0;
  L.code[0] = L.link[0] = L.stat[0] = 0; /* (the code is used up) */
  stop_typing();
  ask_profiles();
}
void login_back_to_form(void) {
  nv_logout();
  L.loadingProfiles = 0;
  L.svc = 1;
  L.started = 0;
  L.err[0] = 0;
  start_qr();
}
static void on_nv_poll(int ok, const char *err, void *ud) {
  (void)ud;
  L.polling = 0;
  if (L.done)
    return;
  if (ok) {
    L.svc = 1;
    nv_signed();
    return;
  }
  if (!L.svc)
    return;
  if (err && !strcmp(err, "expired")) {
    L.started = 0;
    start_qr();
    return;
  } /* a fresh code */
  L.pollAt = app_now() + nv_qr_poll_s();
}
static void on_nv_login(int ok, const char *err, void *ud) {
  (void)ud;
  if (!L.sending)
    return; /* (the page was left) */
  L.sending = 0;
  if (!ok) {
    snprintf(L.err, sizeof L.err, "%s", T(err && *err ? err : "Sign-in failed"));
    return;
  }
  L.err[0] = 0;
  nv_signed();
}
static void on_login(int ok, const char *err, void *ud) {
  (void)ud;
  if (!L.sending)
    return;
  L.sending = 0;
  if (!ok) {
    snprintf(L.err, sizeof L.err, "%s", T(err && *err ? err : "Sign-in failed"));
    return;
  }
  L.err[0] = 0; /* sb_login stored the key and the user */
  login_finish(sb_auth_key());
}
static void do_email(void) {
  if (L.sending || loading_page())
    return;
  if (!L.email[0] || !L.pass[0]) {
    snprintf(L.err, sizeof L.err, "%s", T("Enter email and password"));
    return;
  }
  L.err[0] = 0;
  nv_leave();
  L.sending = 1;
  if (L.svc)
    nv_login_email(L.email, L.pass, on_nv_login, NULL);
  else
    sb_login(L.email, L.pass, on_login, NULL);
}
static void enter(const void *p) {
  if (p && !strncmp((const char *)p, "load:", 5)) {
    memset(&L.nudge, 0, sizeof L.nudge);
    L.done = 0;
    L.restarting = 0;
    login_profile_go(atoi((const char *)p + 5));
    return;
  } /* a profile new on this device */
  int again = p && !strcmp((const char *)p, "again");
  if (again || (p && !strncmp((const char *)p, "add:", 4))) {
    L.adding = 1;
    L.again = again;
    L.svc = again ? 0 : atoi((const char *)p + 4);
    L.done = 0;
    L.restarting = 0;
    L.started = 0;
    L.qrOk = 0;
    L.code[0] = L.link[0] = L.stat[0] = L.err[0] = L.email[0] = L.pass[0] = 0;
  }
  if (acct_is_nuvio() && nv_signed_in()) {
    L.svc = 1;
    reveal();
    nv_signed();
    return;
  } /* signed in, no profile chosen yet */
  L.zone = 0;
  L.editing = 0;
  L.qrFails = 0; /* (a new visit: neither the longer waits nor the reason of the last one) */
  L.stat[0] = 0;
  L.t0 = app_now();
  if (!L.revealed)
    L.revealAt = app_now() + 1.6; /* the halves wait for the QR code (1.6 s at most), then rise in together */
  start_qr();
}
static void leave(void) {
  if (L.pollReq)
    net_cancel(L.pollReq);
  L.pollReq = 0;
  SDL_StopTextInput();
  L.editing = 0;
}
static void login_browser(int a, int b);

#if SB_PRECISE_POINTER_NAV
void login_tab(int reverse) {
  if (L.done || loading_page())
    return;
  int order[] = { 3, 4, 0, 1, 2 };
  int i = 0;
  while (i < 4 && order[i] != L.zone)
    i++;
  do {
    i = (i + (reverse ? 4 : 1)) % 5;
  } while ((order[i] == 3 && !nv_configured()) || (order[i] == 4 && !L.qrOk));
  L.zone = order[i];
  L.editing = L.zone < 2;
  if (L.editing)
    SDL_StartTextInput();
  else
    SDL_StopTextInput();
}
#endif

/* the line being edited and its caret: the caret goes to the end when another field starts (or the text was changed
   under it, as the TV's keyboard does) */
static char *edit_line(void) {
  char *f = L.zone ? L.pass : L.email;
  if (!L.editing)
    L.teZone = -1;
  else if (L.teZone != L.zone) {
    L.teZone = L.zone;
    L.te.len = -1;
  }
  tedit_sync(&L.te, f);
  return f;
}
#if SB_TEXT_EDIT
/* a keyboard types into the field the focus is on: no OK needed first (Command or Control+V and a password manager's
   typing need none either) */
static int field_start(void) {
  if (L.done || loading_page() || L.zone > 1 || L.osk.open)
    return 0;
  if (!L.editing) {
    L.editing = 1;
    SDL_StartTextInput();
  }
  return 1;
}
#endif
static int ask_password(void);
static int edit(int cmd) {
#if SB_TEXT_EDIT
  if (!field_start())
    return 0;
  char *f = edit_line();
  return tedit_cmd(&L.te, f, 126, cmd, L.zone == 1);
#else
  (void)cmd;
  return 0;
#endif
}
int login_back_leaves(void) {
  return !L.done && !L.editing && !L.osk.open && !(L.adding && !loading_page());
}
static void ph_field(int z, int b);
static void ph_signin(int a, int b);
static int key(int k) {
  if (L.done || L.asking)
    return 1;
  if (form_touch() && L.editing && k == K_BACK) {
    L.editing = 0;
    SDL_StopTextInput();
    return 1;
  } /* a phone: Back puts the keyboard away */
  if (form_touch() && L.editing && k == K_OK) { /* its Next opens the password, its Done signs in */
    if (L.zone == 0)
      ph_field(1, 0);
    else if (L.email[0] && L.pass[0])
      ph_signin(0, 0);
    else {
      L.editing = 0;
      SDL_StopTextInput();
    }
    return 1;
  }
  if (L.editing && nkb_on() && !L.osk.open) { /* the TV's system keyboard types; a key that gets here is Done, or the
                                                 keyboard is gone and this key is the app's again */
    nkb_close();
    L.editing = 0;
    if (k == K_OK || k == K_DOWN) {
      L.zone = L.zone == 0 ? 1 : 2;
      return 1;
    }
    if (k == K_BACK || k == K_UP)
      return 1;
  }
  if (L.editing && L.osk.open) {
    char *f = L.zone ? L.pass : L.email;
    int r = osk_key(&L.osk, k, f, 128);
    if (r == 2) {
      osk_close(&L.osk);
      L.editing = 0;
      L.zone = L.zone == 0 ? 1 : 2;
    } else if (!r && (k == K_UP)) {
      osk_close(&L.osk);
      L.editing = 0;
    }
    return 1;
  }
  if (L.editing) {
#if SB_TEXT_EDIT
    if (k == K_BACK) { /* Escape: out of the field (the characters stay) */
      L.editing = 0;
      SDL_StopTextInput();
      return 1;
    }
#endif
    if (k == K_BACK) {
      char *f = L.zone ? L.pass : L.email;
      size_t n = strlen(f);
      if (n) {
        n--;
        while (n && (f[n] & 0xc0) == 0x80)
          n--;
        f[n] = 0;
      } else {
        L.editing = 0;
        SDL_StopTextInput();
      }
      return 1;
    }
    if (k == K_OK || k == K_DOWN) {
      L.editing = 0;
      SDL_StopTextInput();
      L.zone = L.zone == 0 ? 1 : 2;
      return 1;
    }
    if (k == K_UP) {
      L.editing = 0;
      SDL_StopTextInput();
      return 1;
    }
    return 1;
  }
  if (k == K_BACK && L.adding && !loading_page()) {
    nv_leave();
    L.qrAgain = 0;
    L.adding = L.sending = 0;
    L.qrOk = 0;
    if (L.again) {
      L.again = 0;
      topNav.idx = NAV_HOME;
      app_go(SCR_HOME, NULL, 1);
      return 1;
    }
    if (acct_restore_kept()) {
      board_invalidate_all();
      topNav.idx = NAV_HOME;
      app_go(SCR_HOME, NULL, 1);
      sync_after_switch();
      profiles_at_start();
    }
    return 1;
  }
#if !SB_MAC_UI && !SB_WINDOWED
  if (k == K_BACK) {
#if !SB_NO_SELF_QUIT
    app_quit();
#endif
    return 1;
  } /* nowhere to go back to: Back closes the app (on a Mac or a PC only Command+Q, Alt+F4 or the window's close button
       do; iOS and tvOS: nothing, the remote's Menu goes to the system first, remote_tvos.m) */
#endif
#if SB_PRECISE_POINTER_NAV
  if (L.zone == 4) {
    if (k == K_OK && L.qrOk)
      login_browser(0, 0);
    else if (k == K_RIGHT || k == K_DOWN)
      L.zone = 0;
    else if (k == K_UP && nv_configured())
      L.zone = 3;
    return 1;
  }
  if (k == K_LEFT && L.zone < 3 && L.qrOk) {
    L.zone = 4;
    return 1;
  }
#endif
  if (L.zone == 3) {
    if (k == K_LEFT)
      set_service(0);
    else if (k == K_RIGHT)
      set_service(1);
    else if (k == K_OK)
      set_service(!L.svc);
    else if (k == K_DOWN)
      L.zone = 0;
    else
      nudge_start(&L.nudge, k);
    return 1;
  }
  if (k == K_UP && L.zone == 0 && nv_configured()) {
    L.zone = 3;
    return 1;
  }
  if ((k == K_DOWN && L.zone == 2) || (k == K_UP && L.zone == 0) || k == K_LEFT || k == K_RIGHT) {
    nudge_start(&L.nudge, k);
    return 1;
  }
  if (k == K_DOWN)
    L.zone = L.zone < 2 ? L.zone + 1 : 2;
  else if (k == K_UP)
    L.zone = L.zone > 0 ? L.zone - 1 : 0;
  else if (k == K_OK) {
    if (L.zone == 1 && ask_password())
      return 1; /* (iOS, tvOS: the system's secure field; elsewhere the drawn, masked keyboard or a computer's own) */
    if (L.zone < 2) {
      L.editing = 1;
      if (nkb_on() && L.zone == 0) /* the system's keyboard for the email (an iPhone can type on it) */
        nkb_open(L.email, KB_EMAIL);
      else if (plat_text_input())
        SDL_StartTextInput();
      else
        osk_open(&L.osk);
    } else
      do_email();
  }
  return 1;
}
static void text(const char *s) {
#if SB_TEXT_EDIT
  if (s[0] != '\b' && (unsigned char)s[0] >= ' ')
    field_start(); /* typing on a field starts it */
#endif
  if (!L.editing || L.done)
    return;
  char *f = edit_line();
  if (s[0] == '\b') {
    tedit_cmd(&L.te, f, 126, TE_BACKSPACE, 0);
    return;
  } /* a keyboard's Backspace (or the selection) */
  tedit_insert(&L.te, f, 126, s);
}
/* the password in the system's secure dialog (iOS, tvOS: its dots, its AutoFill, an iPhone typing for an Apple TV) */
static int ask_password(void) {
  if (!plat_secret_ask(T("Password"), L.pass, T("Done"), T("Cancel")))
    return 0;
  L.zone = 1;
  L.editing = 0;
  L.asking = 1;
  return 1;
}
static Scroller phPage; /* a low window (a phone on its side, half a screen): the page is taller than it, and scrolls */
static void tick(float dt) {
  if (L.asking) {
    char b[sizeof L.pass];
    int r = plat_secret_poll(b, sizeof b);
    if (r != 2) {
      L.asking = 0;
      if (r == 1) {
        snprintf(L.pass, sizeof L.pass, "%s", b);
        if (!form_touch())
          L.zone = 2; /* Done: on to Sign in, as the drawn keyboard's Done goes */
        else if (L.email[0] && L.pass[0])
          ph_signin(0, 0); /* (a phone: it signs in, as the keyboard's Done does where the page has its own field) */
      }
      memset(b, 0, sizeof b);
    }
  }
  if (L.editing && !L.osk.open && osk_system() && !SDL_IsTextInputActive())
    L.editing = 0; /* the system's keyboard went: a TV's field is for OK again, a phone's page comes down */
  if (form_touch())
    scroller_tick(&phPage, dt);
  timer_tick(&L.in, dt);
  nudge_tick(&L.nudge, dt);
  osk_tick(&L.osk, dt);
  if (!L.revealed && app_now() >= L.revealAt)
    reveal();
  if (L.qrAgain && app_now() >= L.qrAgain && !L.done && !L.loadingProfiles && !L.sending) {
    L.started = 0;
    start_qr();
  }
  if (L.svc) {
    if (L.qrOk && !L.done && !L.polling && app_now() >= L.pollAt) {
      L.polling = 1;
      nv_qr_poll(on_nv_poll, NULL);
    }
  } else if (L.qrOk && !L.done && !L.pollReq && app_now() >= L.pollAt) {
    char u[320];
    snprintf(u, sizeof u, "https://link.stremio.com/api/read?code=%s", L.code);
    L.pollReq = net_get(u, on_read, NULL);
    L.pollAt = app_now() + (app_idle() < 600 ? 2.5 : 10); /* (a TV left at this page asks for as long as it is on) */
  }
  if (L.done) {
    timer_tick(&L.doneT, dt);
    if (!L.restarting && app_now() - L.doneAt > 9) {
      L.restarting = 1;
      timer_start(&L.restart, 0.5f);
    } /* a slow network never keeps it here */
    if (L.restarting && timer_tick(&L.restart, dt) >= 1 &&
        !L.restart.on) { /* the app restarts behind the start screen */
      L.restart.on = 0;
      L.restarting = 2;
#if !SB_PRECISE_POINTER_NAV
      app_splash_done = 0;
      splash_start(1, L.doneAt);
#endif
      topNav.idx = NAV_HOME;
      app_go(SCR_HOME, NULL, 1);
      memset(&L, 0, sizeof L);
    }
  }
}
/* the glow: two big soft discs wandering slowly (as rings of falling alpha: no radial shader needed) */
static void blob(float cx, float cy, uint32_t c, float peak) {
  float R = 550;
  gfx_alpha_tex(gfx_radial_tex(), cx - R, cy - R, 2 * R, 2 * R,
                col_alpha(c, peak * 0.55f)); /* a soft disc from a small texture: one cheap quad */
}
static void sw_act(int v, int b) {
  (void)b;
  set_service(v);
}
static void zone_focus(int z, int b) {
  (void)b;
  if (L.zone != z) {
    if (L.editing && app_scroll_hold())
      return; /* a desktop: the pointer passing over the other field leaves the typing alone (a click moves it) */
    if (L.editing) {
      L.editing = 0;
      SDL_StopTextInput();
      osk_close(&L.osk);
    }
    L.zone = z;
  }
}
static double glowT0 = -1; /* the glows' own clock: kept past signing in, the start screen carries them on */
void login_glows_draw(void) {
} /* 3.0.0: the first screens sit on Home's flat page colour, no glows (kept: the guide calls it) */
/* the glows, small, for the glass over them (made in the tick each frame: they move; never while drawing, no target is
 * nested) */
static GfxTarget glowT;
static int glowOk = -1, glowFresh;
void login_glow_bake(void) {
  if (glowOk < 1)
    return; /* nothing under the controls to bend any more: no target, no bake (one GPU target switch less) */
  int w, h;
  gfx_screen_target_size(384, 216, &w, &h);
  if (glowT.fbo && (glowT.w != w || glowT.h != h)) {
    gfx_target_free(&glowT);
    glowOk = -1;
    glowFresh = 0;
  }
  if (glowOk < 0)
    glowOk = gfx_target_create(&glowT, w, h);
  if (!glowOk)
    return;
  {
    extern unsigned app_frame(void);
    if (glowFresh && app_frame() % 4)
      return;
  } /* (every fourth frame: they drift slowly) */
  gfx_target_begin(&glowT, PAGE | 0xff000000u);
  login_backdrop_draw();
  gfx_target_end();
  glowFresh = 1;
}
GLuint login_glow_tex(void) {
  return glowOk > 0 && glowFresh ? glowT.tex : 0;
}
/* the liquid glass over the glows (the bar's), and the accent's glass lit over it when focused */
static void lpill(float x, float y, float w, float h, float r, int foc, int seed) {
  (void)seed;
  gfx_rrect(x, y, w, h, r, foc ? WHITE_A(255) : WHITE_A(22));
} /* a field, a button or the switch's track: a flat light-grey shape at rest, white with dark words when focused (the
     top bar's focus) */
#define INK (PAGE | 0xff000000u) /* the words on a focused, white control */
void login_backdrop_draw(void) {
  gfx_rect(0, 0, SB_W, SB_H, PAGE | 0xff000000u);
} /* Home's own page colour, flat: the sign-in, Who's watching, the guide and the loading after signing in */

/* ---- a phone (core/form.h): one column, typed on the system's keyboard. "Sign in with your browser" opens the
   service's own page for the code on this phone; once it is approved there the app goes on by itself (the same
   polling as the TV's code). Or the email and password, as on the TV ---- */
static float phFieldX, phFieldY[2], phFieldW, phLift; /* (the fields where last drawn; how much typing lifts them) */
static float phTop; /* (the first place under the status bar, where a field typed in goes in a low window) */
#define PH_LOW 600
static void ph_field(int z, int b) {
  (void)b;
  if (L.done || loading_page())
    return;
  if (z == 1 && ask_password())
    return;
  float fy = phFieldY[z] - (L.editing ? 0 : phLift); /* (where it is once typing) */
  if (SB_H < PH_LOW) { /* the keyboard takes the lower half: the field goes to the top */
    float to = fmaxf(0, fy + phPage.off - phTop);
    fy += phPage.off - to;
    scroller_to(&phPage, to);
  }
  nkb_field_rect(phFieldX, fy, phFieldW, 50);
  L.zone = z;
  L.editing = 1;
  plat_keyboard_field(z ? NULL : L.email, z ? KB_SECRET : KB_EMAIL); /* (a tap on the other field moves the keyboard) */
  SDL_StartTextInput();
}
static void ph_signin(int a, int b) {
  (void)a;
  (void)b;
  L.editing = 0;
  SDL_StopTextInput();
  do_email();
}
static void login_browser(int a, int b) {
  (void)a;
  (void)b;
  if (L.link[0] && !plat_open_url(L.link))
    toast(T("Could not open the link"), 2000, NULL);
}
static void ph_svc(int v, int b) {
  (void)b;
  set_service(v);
}
static void ph_qr_retry(int a, int b) {
  (void)a;
  (void)b;
  L.started = 0;
  if (!nv_waits()) /* (only the profiles are asked for again: no code is on its way) */
    L.stat[0] = 0;
  start_qr();
}
static void ph_svc_track(float frac) {
  set_service(frac >= 0.5f);
}
static void ph_input(float x, float y, float w, int z, const char *ph, const char *val, int secret) {
  int on = L.editing && L.zone == z;
  phFieldX = x;
  phFieldY[z] = y;
  phFieldW = w;
  gfx_rrect(x, y, w, 50, 12, on ? WHITE_A(36) : WHITE_A(20));
  if (on)
    gfx_ring(x, y, w, 50, 12, 1.5f, col_alpha(ACC | 0xff000000u, 0.9f));
  char shown[300];
  if (secret) {
    size_t n = 0, k = 0;
    for (const char *c = val; *c && k + 4 < sizeof shown; c++)
      if (((unsigned char)*c & 0xc0) != 0x80) {
        memcpy(shown + k, "\xe2\x80\xa2", 3);
        k += 3;
        n++;
      }
    shown[k] = 0;
    (void)n;
  } else
    snprintf(shown, sizeof shown, "%s", val);
  float ty = y + 25 - text_line_height(PH_TX_BODY + 2) / 2.0f, tw = 0;
  int rtl = app_rtl(); /* (from the right, as the TV's two fields) */
  float tx = rtl ? x + w - 14 : x + 14;
  if (*shown)
    tw = text_draw(shown, tx, ty, PH_TX_BODY + 2, 500, PH_TXT, 0, w - 28, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  else
    text_draw(ph, tx, ty, PH_TX_BODY + 2, 500, PH_TXT2, 0, w - 28, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  if (on && fmod(app_now(), 1.0) < 0.6)
    gfx_rect(rtl ? tx + 1 : tx + tw + 1, y + 13, 2, 24, ACC | 0xff000000u);
  hit_act(x, y, w, 50, ph_field, z, 0);
}
static void ph_give_up(int a, int b) { /* no account added after all: the one in use goes on */
  (void)a;
  (void)b;
  if (L.editing) {
    L.editing = 0;
    SDL_StopTextInput();
  }
  key(K_BACK);
}
/* the code of Nuvio's TV login is long and has no page to be typed in: the link carries it */
static int code_shown(void) {
  return !L.svc || nv_qr_typed();
}
static void draw_phone(void) {
  login_backdrop_draw();
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A(90));
  float W = SB_W - 2 * PH_M;
  if (W > 440)
    W = 440;
  /* the title: lifted for the keyboard while typing, never under the status bar, the notch or the Dynamic Island */
  float x = (SB_W - W) / 2, top = phone_top_inset() + 12, y = fmaxf(SB_H * 0.08f, top);
  int low = SB_H < PH_LOW;
  phTop = top;
  phLift = low ? 0 : y - fmaxf(SB_H * 0.08f - 40, top); /* (a low window scrolls to the field instead) */
  if (L.editing)
    y -= phLift;
  if (L.done || loading_page())
    scroller_set(&phPage, 0);
  else
    touch_region(0, 0, SB_W, SB_H, NULL, &phPage); /* (a page that fits has nowhere to go) */
  float off = phPage.off;
  if (L.adding && !L.done && !loading_page()) {
    gfx_offset_push(0, -off);
    phone_back_arrow(ph_give_up); /* (an iPhone has no Back key, and the page takes no swipe) */
    gfx_offset_pop();
  }
  y -= off;
  text_draw("Origin", SB_W / 2, y, 34, 800, PH_TXT, -0.8f, 0, ALIGN_CENTER);
  y += 56;
  if (L.done || loading_page()) {
    text_draw(T(L.done ? "Signing in…" : "Loading profiles…"), SB_W / 2, y + 40, PH_TX_ROW, 600, PH_TXT2, 0, W,
              ALIGN_CENTER);
    return;
  }
  if (nv_configured() && !L.adding) { /* which account: Stremio | Nuvio */
    float sw = W, hw = sw / 2;
    gfx_rrect(x, y, sw, 48, 24, WHITE_A(20));
    gfx_rrect(x + 3 + L.svc * hw, y + 3, hw - 6, 42, 21, WHITE_A(255));
    for (int i = 0; i < 2; i++) {
      text_draw(i ? "Nuvio" : "Stremio", x + hw * i + hw / 2, y + 24 - text_line_height(PH_TX_BODY) / 2.0f, PH_TX_BODY,
                700, L.svc == i ? RGB(18, 18, 20) : PH_TXT, 0, 0, ALIGN_CENTER);
      hit_act(x + hw * i, y, hw, 48, ph_svc, i, 0);
    }
    touch_track(x, y - 4, sw, 56, ph_svc_track); /* a tap on either half, or a finger sliding across: 48 dp and more */
    y += 62;
  }
  /* the browser: as high with its button as while the code is asked for or when none came, so that the fields do not
     move under a finger on its way to them */
  const float brH = 88;
  if (L.qrOk) {
    int pr = touch_pressed(NULL, login_browser, 0, 0);
    gfx_rrect(x, y, W, 50, 12, pr ? WHITE_A(200) : WHITE_A(255));
    const char *bl = T("Sign in with your browser");
    text_draw(bl, SB_W / 2, y + 25 - text_line_height(PH_TX_BODY + 1) / 2.0f, PH_TX_BODY + 1, 700, RGB(18, 18, 20), 0,
              W - 20, ALIGN_CENTER);
    hit_act(x, y, W, 50, login_browser, 0, 0);
    if (code_shown()) {
      char c[96];
      snprintf(c, sizeof c, "%s %s", T("Code"), L.code);
      text_draw(c, SB_W / 2, y + 58, PH_TX_SMALL + 1, 600, PH_TXT2, 0.5f, W, ALIGN_CENTER);
    }
    y += brH;
  } else {
    float ty = y + 24;
    if (L.stat[0]) { /* (a reason can be long: the network's, in the language) */
      int ln = text_draw_wrapped(L.stat, SB_W / 2, ty, W, 4, PH_TX_SMALL + 1, 600, PH_TXT2, 0, ALIGN_CENTER, 18);
      ty += ln * 18;
      if (L.svc) { /* Nuvio's code did not come: a tap on the reason asks again */
        text_draw(T("Tap to try again"), SB_W / 2, ty + 2, PH_TX_SMALL, 600, PH_TXT2, 0, W, ALIGN_CENTER);
        ty += 22;
        hit_act(x, y, W, fmaxf(brH, ty + 12 - y), ph_qr_retry, 0, 0);
      }
    } else
      text_draw(T("Getting a sign-in code…"), SB_W / 2, ty, PH_TX_SMALL + 1, 600, PH_TXT2, 0, W, ALIGN_CENTER);
    y = fmaxf(y + brH, ty + 12);
  }
  gfx_rect(x, y + 10, W / 2 - 24, 1, WHITE_A(40));
  gfx_rect(x + W / 2 + 24, y + 10, W / 2 - 24, 1, WHITE_A(40));
  text_draw(T("or"), SB_W / 2, y + 10 - text_line_height(PH_TX_SMALL) / 2.0f, PH_TX_SMALL, 600, PH_TXT2, 0, 0,
            ALIGN_CENTER);
  y += 34;
  ph_input(x, y, W, 0, T("Email"), L.email, 0);
  y += 60;
  ph_input(x, y, W, 1, T("Password"), L.pass, 1);
  y += 64;
  {
    int pr = touch_pressed(NULL, ph_signin, 0, 0);
    gfx_rrect(x, y, W, 50, 12, pr ? col_alpha(ACC | 0xff000000u, 0.7f) : ACC | 0xff000000u);
    text_draw(T(L.sending ? "Signing in…" : "Sign in"), SB_W / 2, y + 25 - text_line_height(PH_TX_BODY + 1) / 2.0f,
              PH_TX_BODY + 1, 700, col_alpha(ACC_FG | 0xff000000u, L.sending ? 0.6f : 1), 0, W, ALIGN_CENTER);
    hit_act(x, y, W, 50, ph_signin, 0, 0);
    y += 62;
  }
  if (L.err[0])
    y += 18 *
         text_draw_wrapped(L.err, SB_W / 2, y, W, 3, PH_TX_SMALL + 1, 600, RGB(0xff, 0x8a, 0x8a), 0, ALIGN_CENTER, 18);
  float st, sb, sl, sr;
  form_safe(&st, &sb, &sl, &sr);
  float end = y + off + sb + 12 - SB_H;
  if (low && L.editing) /* (room for the field typed in to go up, over the keyboard) */
    end = fmaxf(end, phFieldY[1] + off - top);
  scroller_limits(&phPage, 0, end);
}
/* the width of what is shown (the words, or one bullet for each character of a password) before byte `at` of the
   field's text */
#define PW_BULLETS 120 /* a password shows at most this many dots (3 bytes each) */
static float shown_width(const char *shown, const char *line, int at, int secret) {
  char t[3 * PW_BULLETS + 1];
  int n = at;
  if (secret) {
    n = 0;
    for (int i = 0; i < at; i++)
      n += (line[i] & 0xc0) != 0x80;
    n *= 3;
  }
  snprintf(t, sizeof t, "%.*s", n, shown);
  return text_width(t, 28, 500, 0);
}
static void draw(void) {
  if (form_touch()) {
    draw_phone();
    return;
  }
  int rtl = app_rtl();
  /* the box: QR half | divider | form half, centred */
  float h2 = text_line_height(40),
        qrH = h2 + 10 + text_line_height(24) + 26 + 300 + 20 + (code_shown() ? text_line_height(46) : 0);
#if SB_PRECISE_POINTER_NAV
  qrH += 76;
#endif
  float lin = 18 * 2 + text_line_height(28),
        fH = h2 + 22 + lin + 16 + lin + 16 + 10 + (16 * 2 + text_line_height(29)) + 16 + 28;
  float qrW = 300,
        fW = 520; /* the code's half is as wide as its widest line (the web's flex box), then the box is centred */
  {
    const char *ls[3] = { T("Sign in with your phone"), T("Scan the code with your camera"), L.stat };
    const int px[3] = { 40, 24, 24 }, wt[3] = { 700, 400, 400 };
    for (int i = 0; i < 3; i++) {
      float w = text_width(ls[i], px[i], wt[i], 0);
      if (i == 2)
        w = fminf(w, fW); /* (a reason is a sentence or two: it wraps, or its start would be off the screen) */
      if (w > qrW)
        qrW = w;
    }
    float cw = code_shown() ? text_width(L.code, 46, 800, 9) + 9 : 0;
    if (cw > qrW)
      qrW = cw;
  }
#if SB_PRECISE_POINTER_NAV
  const char *browser = T("Sign in with your browser");
  qrW = fmaxf(qrW, text_width(browser, 26, 600, 0) + 48);
#endif
  /* the address the code stands for, for a camera that does not read it: short ones only */
  const char *at = strstr(L.link, "://");
  char openAt[160] = "";
  if (L.qrOk && at)
    snprintf(openAt, sizeof openAt, "%s", T1("Or open {s}", "s", at + 3));
  if (openAt[0] && text_width(openAt, 24, 400, 0) > fmaxf(qrW, 460))
    openAt[0] = 0;
  if (openAt[0]) {
    qrW = fmaxf(qrW, text_width(openAt, 24, 400, 0));
    qrH += 14 + text_line_height(24);
  }
  if (L.stat[0])
    qrH += 14 + text_line_height(24) + 30 * (text_wrap_count(L.stat, qrW, 6, 24, 400, 0) - 1);
  float boxW = qrW + 90 + 1 + 90 + fW, boxH = qrH > fH ? qrH : fH, bx = rtl ? SB_W / 2 - fW - 90 : SB_W / 2 - qrW - 90, by = SB_H / 2 - boxH / 2;
  by -= L.osk.a.v * (osk_height() + 30) / 2; /* the keyboard below: the box moves up to share the screen */
  float doneK =
      L.done ? ease_apply(EASE_OUT, timer_x(&L.doneT) * 0.6f / 0.45f > 1 ? 1 : timer_x(&L.doneT) * 0.6f / 0.45f) : 0;
  float boxA = L.done ? 1 - (timer_x(&L.doneT) * 0.6f / 0.35f > 1 ? 1 : timer_x(&L.doneT) * 0.6f / 0.35f) : 1;
  if (profiles_is_open() || loading_page())
    boxA = 0; /* the profiles have the screen */
  if (boxA > 0.001f) {
    gfx_opacity_push(boxA);
    gfx_scale_push(1 - 0.04f * doneK, 1 - 0.04f * doneK, SB_W / 2, SB_H / 2);
    float inX = L.in.on ? timer_x(&L.in) : (L.revealed ? 1 : 0);
    float k1 = L.revealed ? ease_apply(EASE_OUT, inX * 0.79f / 0.7f > 1 ? 1 : inX * 0.79f / 0.7f) : 0,
          k2 = L.revealed ? ease_apply(EASE_OUT, (inX * 0.79f - 0.09f) / 0.7f < 0 ? 0 : (inX * 0.79f - 0.09f) / 0.7f)
                          : 0;
    if (nv_configured() && L.osk.a.v < 0.01f) { /* which account: Stremio | Nuvio */
      static const char *const N[2] = { "Stremio", "Nuvio" };
      float sw = 220, sh = 72, sx = SB_W / 2 - sw, sy = by - 112;
      int foc = L.zone == 3;
      gfx_opacity_push(k1 < 0.004f ? 0.004f : k1);
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      lpill(sx + nx, sy + ny, 2 * sw, sh, sh / 2, 0, 7);
      for (int i = 0; i < 2; i++) {
        float x = sx + i * sw;
        int sel = L.svc == i;
        if (sel)
          gfx_rrect(x + 6 + nx, sy + 6 + ny, sw - 12, sh - 12, (sh - 12) / 2, foc ? WHITE_A(255) : WHITE_A(40));
        text_draw(N[i], x + sw / 2 + nx, sy + sh / 2 - text_line_height(30) / 2 + ny, 30, 700,
                  sel && foc ? INK : sel ? WHITE_A(255) : WHITE_A(150), 0, 0, ALIGN_CENTER);
        hit_add(x, sy, sw, sh, NULL, sw_act, i, 0);
      }
      gfx_opacity_pop();
    }
    { /* the name, at the top start corner (as Home's bar has its picture there), coming in with the form */
      float ww = splash_wordmark_width(48);
      gfx_opacity_push(k1);
      splash_wordmark_draw(rtl ? SB_W - 96 - ww : 96, 72, 48, WHITE_A(255));
      gfx_opacity_pop();
    }
    /* QR half */
    float qx = rtl ? bx + boxW - qrW : bx, qcx = qx + qrW / 2, y = by + (boxH - qrH) / 2;
    gfx_opacity_push(k1 < 0.004f ? 0.004f : k1);
    gfx_offset_push(0, 18 * (1 - k1));
#if SB_PRECISE_POINTER_NAV
    text_draw(T("Sign in"), qcx, y, 40, 700, WHITE_A(255), 0, qrW, ALIGN_CENTER);
    y += h2 + 10;
    int hover = app_ptr_over(qx, y, qrW, 54);
    gfx_rrect(qx, y, qrW, 54, 12, WHITE_A(L.qrOk ? (hover ? 235 : 210) : 32));
    text_draw(browser, qcx, y + (54 - text_line_height(26)) / 2, 26, 600,
              L.qrOk ? INK : WHITE_A(160), 0, qrW - 20, ALIGN_CENTER);
    if (L.qrOk) {
      if (L.zone == 4)
        gfx_ring(qx - 4, y - 4, qrW + 8, 62, 16, 2, WHITE_A(245));
      hit_act(qx, y, qrW, 54, login_browser, 0, 0);
    }
    y += 76;
#else
    text_draw(T("Sign in with your phone"), qcx, y, 40, 700, WHITE_A(255), 0, qrW, ALIGN_CENTER);
    y += h2 + 10;
#endif
    text_draw(T("Scan the code with your camera"), qcx, y, 24, 400, WHITE_A(191), 0, qrW, ALIGN_CENTER);
    y += text_line_height(24) + 26;
    if (L.qrOk)
      qr_draw(L.link, qcx - 150, y, 300, 18, 12);
    else
      gfx_rrect(qcx - 150, y, 300, 300, 18, WHITE_A(255));
    y += 300 + 20;
    if (code_shown()) {
      text_draw(L.code, qcx + 4.5f, y, 46, 800, WHITE_A(255), 9, 0, ALIGN_CENTER);
      y += text_line_height(46) + 14;
    }
    if (openAt[0]) {
      text_draw(openAt, qcx, y, 24, 400, WHITE_A(191), 0, qrW, ALIGN_CENTER);
      y += text_line_height(24) + 14;
    }
    text_draw_wrapped(L.stat, qcx, y, qrW, 6, 24, 400, WHITE_A(191), 0, ALIGN_CENTER, 30);
    gfx_offset_pop();
    gfx_opacity_pop();
    /* the divider */
    gfx_rect(rtl ? bx + fW + 90 : bx + qrW + 90, by, 1, boxH, WHITE_A((int)(36 * k1)));
    /* the form */
    float fx = rtl ? bx : bx + qrW + 90 + 1 + 90;
    y = by + (boxH - fH) / 2;
    gfx_opacity_push(k2 < 0.004f ? 0.004f : k2);
    gfx_offset_push(0, 18 * (1 - k2));
    text_draw(T("Or use email"), rtl ? fx + fW : fx, y, 40, 700, WHITE_A(255), 0, fW, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    y += h2 + 22;
    for (int f = 0; f < 2; f++) {
      int foc = L.zone == f;
      const char *v = f ? L.pass : L.email;
      char shown[3 * PW_BULLETS + 1]; /* (was 256: a password of 86 characters or more wrote past it) */
      if (f) {
        size_t n = 0;
        for (const char *p = v; *p; p++)
          if ((*p & 0xc0) != 0x80)
            n++;
        for (size_t i = 0; i < n && i < PW_BULLETS; i++) {
          shown[i * 3] = (char)0xe2;
          shown[i * 3 + 1] = (char)0x80;
          shown[i * 3 + 2] = (char)0xa2;
        }
        shown[(n < PW_BULLETS ? n : PW_BULLETS) * 3] = 0;
      } else
        snprintf(shown, sizeof shown, "%s", v);
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      hit_add(fx, y, fW, lin, zone_focus, NULL, f, 0);
      hit_text_last();
      lpill(fx + nx, y + ny, fW, lin, 14, foc, 4 + f);
      if (foc && L.editing && !rtl) { /* what is selected, under the words */
        const char *line = edit_line();
        int a, b;
        tedit_span(&L.te, &a, &b);
        if (a != b) {
          float x0 = shown_width(shown, line, a, f), x1 = shown_width(shown, line, b, f);
          gfx_rect(fx + 26 + nx + x0, y + 18 + ny, x1 - x0, text_line_height(28), col_alpha(ACC | 0xff000000u, 0.35f));
        }
      }
      if (shown[0])
        text_draw(shown, rtl ? fx + fW - 26 + nx : fx + 26 + nx, y + 18 + ny, 28, foc ? 500 : 400,
                  foc ? INK : WHITE_A(255), 0, fW - 52, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      else
        text_draw(T(f ? "Password" : "Email"), rtl ? fx + fW - 26 + nx : fx + 26 + nx, y + 18 + ny, 28, 400,
                  foc ? col_alpha(INK, 0.6f) : WHITE_A(150), 0, fW - 52, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      if (foc && L.editing && ((int)(app_now() * 2) & 1)) {
        float cw = rtl ? text_width(shown, 28, 500, 0) : shown_width(shown, edit_line(), L.te.caret, f);
        gfx_rect((rtl ? fx + fW - 26 - cw - 3 : fx + 26 + cw + 2) + nx, y + 18 + 2 + ny, 3, text_line_height(28) - 4,
                 INK);
      }
      y += lin + 16;
    }
    y += 10;
    {
      int foc = L.zone == 2;
      const char *lbl = T(L.sending ? "Signing in…" : "Sign in");
      float bw = text_width(lbl, 29, 700, 0.2f) + 92, bh = 16 * 2 + text_line_height(29), bxx = fx + fW / 2 - bw / 2;
      float nx = foc ? nudge_x(&L.nudge) : 0, ny = foc ? nudge_y(&L.nudge) : 0;
      hit_add(bxx, y, bw, bh, zone_focus, NULL, 2, 0);
      lpill(bxx + nx, y + ny, bw, bh, bh / 2, foc, 6);
      text_draw(lbl, bxx + bw / 2 + nx, y + 16 + ny, 29, 700,
                foc ? col_alpha(INK, L.sending ? 0.6f : 1) : WHITE_A(L.sending ? 150 : 255), 0.2f, 0, ALIGN_CENTER);
      y += bh + 16;
    }
    if (L.err[0])
      text_draw_wrapped(L.err, rtl ? fx + fW : fx, y, fW, 6, 24, 400, RGB(0xff, 0x9a, 0x9a), 0,
                        rtl ? ALIGN_RIGHT : ALIGN_LEFT, 30);
    if (L.osk.a.v > 0.001f) {
      float kw = 10 * 76 + 9 * 8;
      osk_draw(&L.osk, fx + fW / 2 - kw / 2 + (L.osk.a.v < 1 ? 0 : 0), by + boxH + 30, kw);
    } /* the TV's keyboard under the fields */
    gfx_offset_pop();
    gfx_opacity_pop();
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  if (L.done) { /* "Signed in! Loading…" with the running line */
    float x = timer_x(&L.doneT) * 0.6f;
    float da = x < 0.2f ? 0 : (x - 0.2f) / 0.4f > 1 ? 1 : (x - 0.2f) / 0.4f;
    login_loading_draw(L.doneAt, da);
  }
}
void login_loading_draw(double since, float a) {
  if (a <= 0.004f)
    return;
  gfx_opacity_push(a);
  text_draw(T("Signed in! Loading…"), SB_W / 2, SB_H / 2 - 44, 32, 700, WHITE_A(255), 0, 0, ALIGN_CENTER);
  float ly = SB_H / 2 - 44 + text_line_height(32) + 28, lx = SB_W / 2 - 190;
  gfx_rrect(lx, ly, 380, 4, 2, WHITE_A(31));
  gfx_clip_push(lx, ly, 380, 4);
  float ph = fmodf((float)(app_now() - since) / 1.25f, 1), p = ease_apply(EASE_IN_OUT, ph),
        sx = lx + 380 * 0.42f * (-1 + 3.4f * p);
  gfx_rrect_h(sx, ly, 380 * 0.21f, 4, 2, WHITE_A(0), WHITE_A(255));
  gfx_rrect_h(sx + 380 * 0.21f, ly, 380 * 0.21f, 4, 2, WHITE_A(255), WHITE_A(0));
  gfx_clip_pop();
  gfx_opacity_pop();
}
Screen loginScreen = { enter, leave, key, tick, draw, NULL, NULL, text, NULL, NULL, NULL, edit };
