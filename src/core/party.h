/* Nuvio's Watch Together: one party at a time, joined by its code or started from the film that plays, kept in step
   with the others through Nuvio's Supabase: the party's data through RPCs (watch_party_create / _join / _heartbeat /
   _update / _leave / _end / _set_host_only / _remove_member / _clock / _enabled) and the live state through a Realtime
   channel "watch-party:<id>" (core/realtime.h). The rules (core/partysync.h) follow Nuvio's own apps, so a room works
   with any mix of them and this one.

   The module knows neither the network nor the player: both are handed in (PartyEnv), so tests/party runs two or three
   parties against a fake server and a fake clock. Everything is called from the main thread, and the callbacks come
   back on it. */
#ifndef SB_PARTY_H
#define SB_PARTY_H
#include "core/partysync.h"
#include <stddef.h>

typedef struct Party Party;

/* what the player is doing now, as the party asks it every 250 ms */
typedef struct {
  int open; /* a film is up (loading or playing) */
  char key[PARTY_KEY]; /* the media key of what it plays */
  int hasPos;
  double posMs, durMs; /* durMs 0: not known */
  int playing; /* it is set to play (not paused) */
  int loading; /* it waits for data: buffering, or the loading screen */
  int rendered; /* the first picture was drawn */
  int ended, error, background; /* it finished; it failed; the app is away */
  int seeking; /* a seek of its own is still under way */
  float speed; /* the speed it runs at now (a nudge included) */
} PartyLocal;

typedef struct {
  char deviceId[PARTY_ID];
  char name[64];
  char color[12]; /* "#RRGGBB" or "" */
  int profileIndex; /* Nuvio's profile (1 = the primary), 0: none */
} PartyIdentity;

enum {
  PE_MEMBER_JOINED = 1,
  PE_MEMBER_LEFT,
  PE_REMOVED,
  PE_ENDED,
  PE_MEDIA,
  PE_CONTROL,
  PE_NOTICE,
  PE_CAUGHT_UP,
  PE_HOST_AWAY
};
/* name: the member's; PE_MEDIA: media is the new one; PE_CONTROL: flag is the new host-only; PE_NOTICE: action is PN_*;
   PE_HOST_AWAY: the host has the controls, left the film paused and is off the channel: Play goes on here alone */
typedef struct {
  int ev;
  char name[64];
  const PartyMedia *media;
  int flag, action;
  long long positionMs;
  float rate;
} PartyEvent;

typedef void (*PartyRpcCb)(int status, const char *body, size_t n, void *ud);

typedef struct {
  void *ud;
  long long (*mono_ms)(void *ud);
  long long (*wall_ms)(void *ud); /* the device's clock, until the server's is known */
  /* Nuvio's RPC: fn with a JSON object of arguments; cb(status, body) later, on the main thread. status 0: no answer */
  void (*rpc)(void *ud, const char *fn, const char *json, PartyRpcCb cb, void *cbud);
  /* the Realtime socket: connect starts one (the module is then told with party_socket_*); the rest as core/realtime.h
   */
  void (*sock_connect)(void *ud);
  int (*sock_send)(void *ud, const char *text);
  void (*sock_close)(void *ud);
  int (*token)(void *ud, char *out, size_t cap);
  /* this device and the player */
  void (*identity)(void *ud, PartyIdentity *out);
  int (*local)(void *ud, PartyLocal *out);
  void (*set_paused)(void *ud, int paused);
  void (*seek)(void *ud, double posMs);
  void (*set_rate)(void *ud, float rate);
  int (*describe)(void *ud, PartyMedia *out); /* the film that plays, as the party names it (1 when one does) */
  void (*event)(void *ud, const PartyEvent *e);
} PartyEnv;

enum {
  PERR_NONE,
  PERR_NOT_FOUND,
  PERR_FULL,
  PERR_REMOVED,
  PERR_ENDED,
  PERR_RATE_LIMITED,
  PERR_SIGN_IN,
  PERR_UNAVAILABLE,
  PERR_NETWORK
};
typedef void (*PartyDoneCb)(int err, void *ud); /* PERR_*, once, on the main thread (also after party_free's wait) */

Party *party_new(const PartyEnv *env);
void party_free(Party *p); /* leaves the party first; the memory goes when the last RPC in flight has answered */

/* Join by code (any form: see party_code_from_invite). Asks whether the feature is on first, once in a while. */
void party_join(Party *p, const char *code, PartyDoneCb done, void *ud);
/* Start a party for the film that plays (env->describe) */
void party_create(Party *p, PartyDoneCb done, void *ud);
/* What a code would join: media and host, without joining (watch_party_preview) */
typedef void (*PartyPreviewCb)(int err, const PartyPreview *pv, void *ud);
void party_preview(Party *p, const char *code, PartyPreviewCb cb, void *ud);
void party_leave(Party *p);
void party_end(Party *p); /* the host ends it for everyone */
void party_set_host_only(Party *p, int on); /* the host only */
void party_remove_member(Party *p, const char *memberId); /* the host only */
void party_catch_up(Party *p); /* a guest who fell behind by hand rejoins the party's moment */
/* The viewer seeks by hand: asked before the player does it. With the controls everyone follows; without them a seek
   back leaves this device on its own timeline ("behind"), and any other is not done: one that lands near the party
   ends being behind, the rest stay where the party is. */
enum { PS_BLOCKED, PS_CAUGHT_UP, PS_GO };
int party_user_seek(Party *p, double targetMs); /* PS_GO: do it */

/* The player calls this when a film opens or its source changes under a running party: the host tells everyone the
   new media (env->describe) at position 0 */
void party_media_changed(Party *p);

/* every frame (it paces itself: the player is looked at every 250 ms, the coordinator every 500 ms) */
void party_tick(Party *p);
/* what the socket did, from wsconn_poll */
void party_socket_open(Party *p);
void party_socket_closed(Party *p);
void party_socket_text(Party *p, const char *text, size_t n);
/* the device slept (mono_ms stood still while wall_ms went on): the time is asked again, and what happened meanwhile */
void party_clock_moved(Party *p);

/* ---- what the screens show ---- */
typedef struct {
  char name[64];
  char color[12];
  int status; /* PM_*; PM_BROWSING for one not in the channel */
  int isHost, isSelf, here; /* here: in the channel now */
  long long behindMs;
} PartyMemberView;
typedef struct {
  int active, busy;
  int connected; /* the channel is joined */
  int isHost, canControl, hostOnly, behind;
  long long behindMs; /* how far, when behind */
  char code[16], inviteLink[64], title[160], episode[160], mediaKey[PARTY_KEY];
  int nMembers, maxMembers;
  PartyMemberView members[PARTY_MAX_MEMBERS];
  int sameMedia; /* what the player has is the party's film */
} PartyInfo;
void party_info(const Party *p, PartyInfo *out);
int party_active(const Party *p);
int party_is_media(const Party *p, const char *key); /* the party plays this media key */
/* the party's current media (for a guest to open): NULL when none */
const PartyMedia *party_media(const Party *p);
/* the moment the party is at, for a player that starts late: the expected position in ms, -1 when none */
long long party_resume_ms(const Party *p);
long long party_now_ms(const Party *p); /* the server's clock as far as it is known */
int party_enabled_known(const Party *p);
#endif
