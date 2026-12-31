#include "core/utf8fit.h"
#include "core/partyapp.h"
#include "core/kidslock.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/nuvio.h"
#include "core/store.h"
#include "core/stremio.h"
#include "core/wsconn.h"
#include "screens/player.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static Party *party;
static char owner[128];
static int same_account(void) {
  return acct_is_nuvio() && nv_signed_in() && !strcmp(owner, nv_user_key());
}
static int closedPending; /* the socket could not even start: said to the party on the next frame */

/* ---- what the module asks of the app ---- */
static long long env_mono(void *ud) {
  (void)ud;
  return (long long)(app_now() * 1000.0);
}
static long long wallAnchor;
static long long wall_offset(void) {
  return (long long)time(NULL) * 1000LL - env_mono(NULL);
}
static long long env_wall(void *ud) { /* the clock's own seconds, then the monotonic clock's milliseconds from them */
  if (!wallAnchor)
    wallAnchor = wall_offset();
  return wallAnchor + env_mono(ud);
}
/* the device slept (the monotonic clock does not count that on most systems), or its clock was set */
static int clock_moved(void) {
  long long now = wall_offset(), was = wallAnchor;
  if (was && llabs(now - was) < 3000)
    return 0;
  wallAnchor = now;
  return was != 0;
}
typedef struct {
  PartyRpcCb cb;
  void *ud;
} RpcCtx;
static void rpc_done(int st, const unsigned char *b, size_t n, void *ud) {
  RpcCtx c = *(RpcCtx *)ud;
  free(ud);
  if (same_account())
    c.cb(st, (const char *)b, n, c.ud);
  else
    c.cb(0, NULL, 0, c.ud);
}
static void env_rpc(void *ud, const char *fn, const char *json, PartyRpcCb cb, void *cbud) {
  (void)ud;
  if (!same_account()) {
    cb(0, NULL, 0, cbud);
    return;
  }
  RpcCtx *c = malloc(sizeof *c);
  if (!c) {
    cb(0, NULL, 0, cbud);
    return;
  }
  c->cb = cb;
  c->ud = cbud;
  nv_rpc_raw(fn, json, rpc_done, c);
}
static void env_connect(void *ud) {
  (void)ud;
  char url[1024];
  if (!same_account() || !nv_realtime_url(url, sizeof url) || !wsconn_connect(url))
    closedPending = 1;
  memset(url, 0, sizeof url); /* (it holds the server's public key: nothing keeps it, nothing logs it) */
}
static int env_send(void *ud, const char *text) {
  (void)ud;
  return wsconn_send(text);
}
static void env_close(void *ud) {
  (void)ud;
  wsconn_close();
}
static int env_token(void *ud, char *out, size_t cap) {
  (void)ud;
  return same_account() && nv_access_token(out, cap);
}
/* this device's id for the party: made once, kept (Nuvio takes 16 to 96 letters, digits, - and _) */
static void device_id(char *out, size_t cap) {
  const char *have = store_get("nvPartyDev", "");
  if (strlen(have) >= 16 && strlen(have) < cap) {
    snprintf(out, cap, "%s", have);
    return;
  }
  static const char AL[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  unsigned char r[32];
  if (!plat_random(r, sizeof r))
    for (size_t i = 0; i < sizeof r; i++)
      r[i] = (unsigned char)rand();
  char id[48] = "origin-";
  size_t n = strlen(id);
  for (size_t i = 0; i < sizeof r; i++)
    id[n++] = AL[r[i] % (sizeof AL - 1)];
  id[n] = 0;
  store_set("nvPartyDev", id);
  store_flush();
  snprintf(out, cap, "%s", id);
}
static void env_identity(void *ud, PartyIdentity *id) {
  (void)ud;
  memset(id, 0, sizeof *id);
  device_id(id->deviceId, sizeof id->deviceId);
  const char *nm = nv_profile_name();
  utf8_fit(id->name, sizeof id->name, nm && *nm ? nm : "Origin");
  id->profileIndex = nv_profile_current();
  NvProfile p;
  for (int i = 0; i < nv_profile_count(); i++)
    if (nv_profile_get(i, &p) && p.index == id->profileIndex && p.color)
      snprintf(id->color, sizeof id->color, "#%06X", p.color & 0xFFFFFFu);
}
static int env_local(void *ud, PartyLocal *l) {
  (void)ud;
  player_party_local(l);
  l->background = app_away() && !app_away_ticks();
  return 1;
}
static void env_set_paused(void *ud, int paused) {
  (void)ud;
  player_cast(paused ? 1 : 2, 0);
}
static void env_seek(void *ud, double ms) {
  (void)ud;
  player_party_seek(ms / 1000.0);
}
static void env_set_rate(void *ud, float rate) {
  (void)ud;
  player_party_set_rate(rate);
}
static int env_describe(void *ud, PartyMedia *m) {
  (void)ud;
  return player_party_describe(m);
}

static void say_time(char *out, size_t cap, long long ms) {
  long long s = ms / 1000;
  if (s < 0)
    s = 0;
  if (s >= 3600)
    snprintf(out, cap, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
  else
    snprintf(out, cap, "%lld:%02lld", s / 60, s % 60);
}
static void env_event(void *ud, const PartyEvent *e) {
  (void)ud;
  char t[24];
  switch (e->ev) {
  case PE_MEMBER_JOINED:
    toast(T1("{name} joined the party", "name", e->name), 3000, NULL);
    break;
  case PE_MEMBER_LEFT:
    toast(T1("{name} left the party", "name", e->name), 3000, NULL);
    break;
  case PE_REMOVED:
    toast(T("You were removed from the party"), 4000, NULL);
    break;
  case PE_ENDED:
    toast(T("The party ended"), 4000, NULL);
    break;
  case PE_MEDIA:
    if (same_account() && e->media && !player_party_open(e->media))
      toast(T("Unsupported party video"), 4000, NULL);
    break;
  case PE_CONTROL:
    toast(e->flag ? T("Only the host controls playback") : T("Everyone can control playback"), 3000, NULL);
    break;
  case PE_CAUGHT_UP:
    toast(T("Back with the party"), 2500, NULL);
    break;
  case PE_HOST_AWAY:
    toast(T("The host is away. Press Play to go on without them"), 6000, NULL);
    break;
  case PE_NOTICE:
    if (e->action == PN_PAUSED)
      toast(T1("{name} paused", "name", e->name), 2200, NULL);
    else if (e->action == PN_RESUMED)
      toast(T1("{name} resumed", "name", e->name), 2200, NULL);
    else if (e->action == PN_SEEKED) {
      say_time(t, sizeof t, e->positionMs);
      toast(T2("{name} jumped to {time}", "name", e->name, "time", t), 2500, NULL);
    } else if (e->action == PN_SPEED) {
      snprintf(t, sizeof t, "%.2gx", (double)e->rate);
      toast(T2("{name} changed the speed to {speed}", "name", e->name, "speed", t), 2500, NULL);
    }
    break;
  }
}

/* ---- the party ---- */
int partyapp_enabled(void) {
  /* (not in Kids mode: a party plays what its host picks, which the Kids lock has not rated; the tick leaves it) */
  return !strcmp(store_get("partyOn", "false"), "true") && acct_is_nuvio() && nv_signed_in() && !nv_no_keys() &&
         !device_kids_active();
}
const char *partyapp_unavailable(void) {
  if (!nv_configured())
    return T("Watch Together needs a Nuvio account");
  if (nv_no_keys())
    return T("This build has no Nuvio keys, so it cannot sign in to Nuvio. Use the official release or add your keys "
             "(docs/building.md)");
  if (!acct_is_nuvio() || !nv_signed_in())
    return T("Watch Together needs a Nuvio account. Sign in with Nuvio in Settings > Account");
  return "";
}
static Party *ensure(void) {
  if (party)
    return party;
  PartyEnv e;
  memset(&e, 0, sizeof e);
  e.mono_ms = env_mono;
  e.wall_ms = env_wall;
  e.rpc = env_rpc;
  e.sock_connect = env_connect;
  e.sock_send = env_send;
  e.sock_close = env_close;
  e.token = env_token;
  e.identity = env_identity;
  e.local = env_local;
  e.set_paused = env_set_paused;
  e.seek = env_seek;
  e.set_rate = env_set_rate;
  e.describe = env_describe;
  e.event = env_event;
  snprintf(owner, sizeof owner, "%s", nv_user_key());
  party = party_new(&e);
  return party;
}
static int usable(PartyAppCb cb, void *ud) {
  if (party && !same_account())
    partyapp_stop();
  if (partyapp_enabled() && wsconn_supported() && ensure())
    return 1;
  int err = nv_no_keys() ? PARTYAPP_NO_KEYS : !nv_signed_in() || !acct_is_nuvio() ? PERR_SIGN_IN : PERR_UNAVAILABLE;
  if (cb)
    cb(err, ud);
  return 0;
}
double partyapp_start(const char *key) {
  if (!party || !party_is_media(party, key))
    return 0;
  long long ms = party_resume_ms(party);
  return ms > 0 ? ms / 1000.0 : -1;
}
void partyapp_result(int err, void *ud) {
  (void)ud;
  PartyInfo info;
  if (err)
    toast(partyapp_error_text(err), 4000, NULL);
  else if (partyapp_info(&info))
    toast(T1("Party code {code}", "code", info.code), 7000, NULL);
}
void partyapp_join(const char *text, PartyAppCb cb, void *ud) {
  if (!usable(cb, ud))
    return;
  party_join(party, text, cb, ud);
}
void partyapp_create(PartyAppCb cb, void *ud) {
  if (!usable(cb, ud))
    return;
  party_create(party, cb, ud);
}
void partyapp_leave(void) {
  if (party)
    party_leave(party);
}
void partyapp_end(void) {
  if (party)
    party_end(party);
}
void partyapp_set_host_only(int on) {
  if (party)
    party_set_host_only(party, on);
}
void partyapp_catch_up(void) {
  if (party)
    party_catch_up(party);
}
int partyapp_user_seek(double sec) {
  int r = party ? party_user_seek(party, sec * 1000.0) : PS_GO;
  if (r == PS_BLOCKED)
    toast(T("Only the host controls playback"), 3000, NULL);
  return r == PS_GO;
}
void partyapp_remove(const char *memberId) {
  if (party)
    party_remove_member(party, memberId);
}
const char *partyapp_error_text(int err) {
  switch (err) {
  case PERR_NOT_FOUND:
    return T("That code does not match a party");
  case PERR_FULL:
    return T("That party is full");
  case PERR_REMOVED:
    return T("You were removed from that party");
  case PERR_ENDED:
    return T("That party has ended");
  case PERR_RATE_LIMITED:
    return T("Too many tries. Wait a minute and try again");
  case PERR_SIGN_IN:
    return T("Watch Together needs a Nuvio account. Sign in with Nuvio in Settings > Account");
  case PERR_UNAVAILABLE:
    return T("Watch Together is not available on Nuvio right now");
  case PARTYAPP_NO_KEYS:
    return T("This build has no Nuvio keys, so it cannot sign in to Nuvio. Use the official release or add your keys "
             "(docs/building.md)");
  default:
    return T(
        "Can\xe2\x80\x99t reach Nuvio from this network. Check the connection or try another network, then try again");
  }
}
int partyapp_active(void) {
  return party && party_active(party);
}
int partyapp_info(PartyInfo *out) {
  memset(out, 0, sizeof *out);
  if (!party)
    return 0;
  party_info(party, out);
  return out->active;
}
unsigned partyapp_serial(void) {
  PartyInfo in;
  if (!partyapp_info(&in))
    return 0;
  unsigned h = 2166136261u;
#define MIX(v) h = (h ^ (unsigned)(v)) * 16777619u
  MIX(in.nMembers);
  MIX(in.isHost);
  MIX(in.hostOnly);
  MIX(in.connected);
  MIX(in.behind);
  for (const char *c = in.code; *c; c++)
    MIX(*c);
  for (int i = 0; i < in.nMembers; i++) {
    MIX(in.members[i].status);
    MIX(in.members[i].isHost);
    for (const char *c = in.members[i].name; *c; c++)
      MIX(*c);
  }
#undef MIX
  return h | 1u;
}
static void ws_cb(int ev, const char *text, size_t n, void *ud) {
  (void)ud;
  if (!party)
    return;
  if (ev == WSC_OPEN)
    party_socket_open(party);
  else if (ev == WSC_TEXT)
    party_socket_text(party, text, n);
  else if (ev == WSC_CLOSED)
    party_socket_closed(party);
}
void partyapp_stop(void) {
  if (!party)
    return;
  party_free(party);
  player_party_reset_rate();
  party = NULL;
  wsconn_close();
  closedPending = 0;
}
void partyapp_tick(void) {
  if (!party)
    return;
  if (!partyapp_enabled() || !same_account()) { /* switched off, signed out or another account: out of the party now */
    partyapp_stop();
    return;
  }
  if (closedPending) {
    closedPending = 0;
    party_socket_closed(party);
  }
  if (clock_moved())
    party_clock_moved(party);
  wsconn_poll(ws_cb, NULL);
  if (!party)
    return; /* (what came in ended it: the player closed meanwhile) */
  party_tick(party);
  if (party && !party_active(party))
    player_party_reset_rate();
}
