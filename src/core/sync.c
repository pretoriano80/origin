#include "core/sync.h"
#include "core/stprof.h"
#include "core/kidslock.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/update.h"
#include "core/nuvio.h"
#include "screens/board.h"
#include "screens/player.h"
#include "platform/plat.h"
#include "ui/img.h"
#include <SDL2/SDL.h>

static double bootAt, idleAt;
static int idleLong; /* (sync_idle_due) */
static int libBoot, addonBoot;
static volatile int resumed; /* set from SDL's event watch, read once a frame */
static volatile int purgeWanted; /* sent away on another thread: webOS lets pictures go after the grace period */
static double awayAt; /* when it left (main-thread time) */
#define PURGE_AFTER_S 10.0
static int rebuildWanted, homeSettingsWanted;
static double rebuildSince;

/* events are watched here, not taken: the frame loop still sees all of them */
static int SDLCALL on_event(void *ud, SDL_Event *e) {
  (void)ud;
  int l = plat_lifecycle(e);
  if (l > 0) {
    app_away_set(0);
    resumed = 1;
  } else if (l < 0) {
    if (!app_away()) { /* the app thread releases GL and media resources; event watches may run elsewhere */
      purgeWanted = 1;
      awayAt = app_now();
    }
    app_away_set(1);
  }
  return 0;
}
/* a pull that changed the library: applied in a pause of the remote (a rebuild in the middle of a move is a
   hitch), at most 5 s later */
static void rebuild_soon(void) {
  board_invalidate();
  if (!rebuildWanted) {
    rebuildWanted = 1;
    rebuildSince = app_now();
  }
}
void sync_home_changed(void) {
  homeSettingsWanted = 1; /* (held while an addon sync is out: its rebuild covers this one) */
}
static void on_lib(int changed, void *ud) {
  (void)ud;
  if (changed)
    rebuild_soon();
}
static void on_addons(int changed, void *ud) {
  (void)ud;
  if (changed <= 0)
    return;
  sync_addons_came();
}
void sync_addons_came(void) {
  toast(T("Addons updated"), 2600, NULL);
  board_addons_changed();
  homeSettingsWanted = 0;
  if (SCR == SCR_HOME && !player_open()) {
    rebuildWanted = 0; /* (this rebuild covers one that was waiting) */
    board_rebuild();
  }
}
void sync_addons_again(void) {
  sb_sync_addons(on_addons, NULL);
}
void sb_sync_soon(int force) {
  if (!libBoot)
    return; /* the pull a moment after start covers it */
  if (!force && sb_lib_sync_age() < 60000)
    return;
  sb_pull_library(on_lib, NULL);
}
void sync_after_switch(void) {
  libBoot = addonBoot = 1;
  sb_sync_addons(on_addons, NULL);
  sb_pull_library(on_lib, NULL);
}
void sync_init(void) {
  bootAt = idleAt = app_now();
  if (!sb_signed_in())
    libBoot = addonBoot = 1; /* signing in fetches both itself */
  SDL_AddEventWatch(on_event, NULL);
}
/* The Stremio session ended: said once, with the way to sign in again. The app goes on as it is, and nothing is lost */
static void open_sign_in(void) {
  if (app_overlay) {
    app_overlay->key(K_BACK);
    app_overlay = NULL;
  }
  app_go(SCR_LOGIN, "again", 1);
}
static void stremio_session_tick(void) {
  static int said;
  if (!sb_session_lost()) {
    if (said)
      update_notice_cancel(open_sign_in);
    said = 0;
  } else if (!said && app_splash_done && SCR != SCR_LOGIN && !app_overlay && !player_open() && !device_kids_active()) {
    said = 1;
    update_notice(T("Your Stremio session ended. Sign in again"), T("Sign in"), open_sign_in);
  }
}
void sync_tick(void) {
  double now = app_now();
  nv_device_tick(); /* (a Nuvio account set aside is still signed in here) */
  if (!acct_is_nuvio() && nv_session_lost() && !player_open())
    nv_logout(); /* the server ended the session of the account set aside: it goes, the Stremio account carries on */
  if (acct_is_nuvio()) {
    nv_tick(); /* (a Stremio account never comes here) */
    static int gone;
    if (nv_session_lost() && !gone && SCR != SCR_LOGIN && !player_open() && !device_kids_active()) {
      gone = 1; /* the server ended the session: sign in again, said, not a silent empty app */
      nv_logout();
      board_invalidate_all();
      toast(T("Your Nuvio session ended. Sign in again"), 4000, NULL);
      if (acct_restore_kept()) {
        board_invalidate_all(); /* (the kept account's own tabs and rows) */
        app_go(SCR_HOME, NULL, 1);
        sync_after_switch();
      } else
        app_go(SCR_LOGIN, NULL, 1);
    }
    if (!nv_session_lost())
      gone = 0;
  }
  stremio_session_tick();
  if (!libBoot && now - bootAt >= 0.7) {
    libBoot = 1;
    sb_pull_library(on_lib, NULL);
  }
  if (!addonBoot && now - bootAt >= 0.9) {
    addonBoot = 1;
    sb_sync_addons(on_addons, NULL);
  }
  if (purgeWanted && (!app_away() || app_now() - awayAt >= PURGE_AFTER_S)) {
    purgeWanted = 0;
    if (app_away()) /* (not when it is back already: that would empty the screen it just came back to) */
      img_background();
  }
  if (resumed) {
    resumed = 0;
    if (sb_signed_in())
      sb_sync_soon(1);
  } /* back from another app, or relaunched */
  if (sync_idle_due(&idleLong, now - idleAt, app_idle(), player_open() || app_away())) {
    idleAt = now;
    if (sb_signed_in())
      sb_sync_soon(0);
  }
  if (homeSettingsWanted && !nv_addons_pending()) {
    homeSettingsWanted = 0;
    board_kinds_stale(); /* (the Shows and Movies rows leave out Home's: they follow it) */
    rebuild_soon();
  }
  if (rebuildWanted && (app_idle() >= 0.7 || now - rebuildSince >= 5)) {
    rebuildWanted = 0;
    if ((SCR == SCR_HOME || SCR == SCR_LIB) && !player_open())
      board_rebuild(); /* elsewhere: rebuilt when shown */
  }
}
void sync_away_tick(void) {
#if SB_WEBOS
  if (purgeWanted && app_away() && app_now() - awayAt >= PURGE_AFTER_S) {
    purgeWanted = 0;
    img_background();
  }
#endif
}
