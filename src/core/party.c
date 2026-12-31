/* Nuvio's Watch Together (party.h). */
#include "core/utf8fit.h"
#include "core/party.h"
#include "core/realtime.h"
#include "cJSON.h"
#include "core/json.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEARTBEAT_MS (2 * 60 * 1000)
#define PERSIST_MS 1500
#define PRESENCE_MS 250
#define LOCAL_TICK_MS 250
#define COORD_TICK_MS 500
#define RESUME_GRACE_MS 3000
#define WAIT_LIMIT_MS 15000
#define CLOCK_GAP_MS 400
#define CLOCK_SAMPLES 4
#define CLOCK_SLIP_MS 1000 /* the server's time and the one kept here differ by more: the clock here stood still */
#define BUFFERING_REPORT_MS 1000
#define OUTSIDE_TOGGLE_MS 1200
#define SEEK_SETTLE_MS 2500
#define CORRECTION_MS 500
#define MAX_SEEK_LEAD_MS 3000
#define BEHIND_STEP_MS 1000
#define ENABLED_TTL_MS (10 * 60 * 1000)
#define HINT_RETRY_MS 5000
#define USER_SEEK_MS 300
#define STALLED_MS 3000
#define HOST_AWAY_MS 5000
#define MAX_IGNORED 8
#define MAX_ANNOUNCE 4

enum {
  K_ENABLED = 1,
  K_JOIN,
  K_CREATE,
  K_HEARTBEAT,
  K_UPDATE,
  K_LEAVE,
  K_END,
  K_HOSTONLY,
  K_REMOVE,
  K_CLOCK,
  K_PREVIEW,
  K_REJOIN
};

struct Party {
  PartyEnv env;
  Realtime *rt;
  int dead; /* party_free was called: freed when the last call answers */
  int pending; /* RPCs in flight */
  unsigned sess; /* moves with every session: an answer for an older one is dropped */
  int busy;

  /* the server's own say on whether the feature is on */
  int enabled; /* -1 unknown, 0 off, 1 on */
  long long enabledAt;

  /* the party */
  int active;
  char id[PARTY_ID], code[16], self[PARTY_ID], host[PARTY_ID];
  int hostOnly, maxMembers, connected;
  PartyMember members[PARTY_MAX_MEMBERS];
  int nMembers;
  PartyPresence presence[PARTY_MAX_MEMBERS];
  int nPresence;
  PartyMedia media;
  char mediaKey[PARTY_KEY];
  int hasPb;
  PartyPlayback pb;
  PartyPresence local; /* what this device last said about itself */
  int hasLocal;
  char ignored[MAX_IGNORED][PARTY_ID];
  int nIgnored;

  /* the clock: the server's time as (anchorServer at anchorMono) */
  int synced;
  long long anchorServer, anchorMono, bestRtt;
  int clockLeft;

  /* timers (mono ms; 0: not set) */
  long long nextHeartbeat, persistAt, presenceAt, nextClock, nextLocalTick, nextCoordTick, resumedAt, waitStartedAt;
  int refreshing, refreshAgain, nAnnounce;
  int hint, endHint; /* there is something to ask the server about soon; endHint: whether the party is over */
  int tries; /* how often it could not be asked */
  long long connectedAt;
  long long snapSentAt, mediaAt; /* when the last snapshot taken was asked for; when this host last changed the film */
  char announce[MAX_ANNOUNCE][PARTY_ID];
  int rejoining;

  /* the player loop */
  char prevKey[PARTY_KEY];
  int behind;
  long long behindShown;
  int wasBehind, wasRendered, publishedInitial, measureSeekLead, nudging;
  float nudgeRate;
  int haveSeq;
  long long lastSeq;
  char lastSeqMember[PARTY_ID];
  long long lastSeek, lastCorrection, bufferingSince, mismatchSince, seekLead;
  long long hostGoneAt; /* since when the host of a host-only room is not on the channel (0: it is) */
  int alone, awayTold; /* this device goes on by itself while the host is away; the viewer was told it can */
  long long userSeekAt, userSeek; /* a seek made by hand here, told to the others at userSeekAt (0: none) */
  long long reportedBehind;
  int reportedStatus;
  char reportedKey[PARTY_KEY];
  int haveReported;
};

typedef struct {
  Party *p;
  unsigned sess;
  int kind, triedNoProfile;
  long long sentAt;
  char *json, *jsonNoProfile; /* NoProfile: the same without p_profile_index (a server that has none of it) */
  char fn[48];
  PartyDoneCb done;
  PartyPreviewCb prev;
  void *ud;
} Call;

static long long mono(const Party *p) {
  return p->env.mono_ms(p->env.ud);
}
long long party_now_ms(const Party *p) {
  if (p->synced)
    return p->anchorServer + (mono(p) - p->anchorMono);
  return p->env.wall_ms(p->env.ud);
}
static void clock_reset(Party *p) {
  p->synced = 0;
  p->bestRtt = (long long)1 << 60;
}
static void clock_sample(Party *p, long long serverMs, long long sentAt) {
  long long now = mono(p), rtt = now - sentAt;
  if (rtt < 0)
    rtt = 0;
  if (rtt > p->bestRtt)
    return;
  p->bestRtt = rtt;
  p->anchorServer = serverMs + rtt / 2;
  p->anchorMono = now;
  p->synced = 1;
}

/* asks the server for its time again (the first answer replaces what is kept) */
static void clock_ask(Party *p) {
  p->bestRtt = (long long)1 << 60;
  p->clockLeft = CLOCK_SAMPLES;
  p->nextClock = mono(p);
}
/* An answer that says the server's time: a phone, a computer or a TV that slept has a monotonic clock that did not
   count it, and would place the film that much too early for as long as the party lasts */
static void clock_check(Party *p, long long serverMs, long long sentAt) {
  long long half = (mono(p) - sentAt) / 2, off = serverMs + half - party_now_ms(p);
  if (!p->synced || (off < 0 ? -off : off) <= half + CLOCK_SLIP_MS)
    return;
  p->bestRtt = (long long)1 << 60;
  clock_sample(p, serverMs, sentAt);
  clock_ask(p);
}

static void emit(Party *p, const PartyEvent *e) {
  if (p->env.event)
    p->env.event(p->env.ud, e);
}
static void emit_simple(Party *p, int ev, const char *name) {
  PartyEvent e;
  memset(&e, 0, sizeof e);
  e.ev = ev;
  if (name)
    utf8_fit(e.name, sizeof e.name, name);
  emit(p, &e);
}
static const PartyMember *member_of(const Party *p, const char *id) {
  for (int i = 0; i < p->nMembers; i++)
    if (!strcmp(p->members[i].id, id))
      return &p->members[i];
  return NULL;
}
static PartyPresence *presence_of(Party *p, const char *id) {
  for (int i = 0; i < p->nPresence; i++)
    if (!strcmp(p->presence[i].memberId, id))
      return &p->presence[i];
  return NULL;
}
static void presence_set(Party *p, const PartyPresence *pr) {
  PartyPresence *e = presence_of(p, pr->memberId);
  if (e) {
    *e = *pr;
    return;
  }
  if (p->nPresence < PARTY_MAX_MEMBERS)
    p->presence[p->nPresence++] = *pr;
}
static void presence_drop(Party *p, const char *id) {
  for (int i = 0; i < p->nPresence; i++)
    if (!strcmp(p->presence[i].memberId, id)) {
      p->presence[i] = p->presence[--p->nPresence];
      return;
    }
}
static int is_host(const Party *p) {
  return p->host[0] && !strcmp(p->host, p->self);
}
static int can_control(const Party *p) {
  return !p->hostOnly || is_host(p);
}
static void view_of(const Party *p, PartyView *v) {
  memset(v, 0, sizeof *v);
  snprintf(v->self, sizeof v->self, "%s", p->self);
  snprintf(v->host, sizeof v->host, "%s", p->host);
  v->hostOnly = p->hostOnly;
  memcpy(v->members, p->members, sizeof(PartyMember) * (size_t)p->nMembers);
  v->nMembers = p->nMembers;
  memcpy(v->presence, p->presence, sizeof(PartyPresence) * (size_t)p->nPresence);
  v->nPresence = p->nPresence;
  snprintf(v->mediaKey, sizeof v->mediaKey, "%s", p->mediaKey);
}
/* nobody else has the party's film open: there is no one to keep in step with, so the party follows this device */
static int watching_alone(const Party *p) {
  if (p->nMembers > 1 && (!p->connected || mono(p) - p->connectedAt < STALLED_MS))
    return 0; /* (the others can't be seen now, or have not said yet what they do) */
  for (int i = 0; i < p->nPresence; i++) {
    const PartyPresence *pr = &p->presence[i];
    if (strcmp(pr->memberId, p->self) && pr->status != PM_BROWSING && pr->hasMediaKey &&
        !strcmp(pr->mediaKey, p->mediaKey))
      return 0;
  }
  return 1;
}
static void ignore_add(Party *p, const char *id) {
  for (int i = 0; i < p->nIgnored; i++)
    if (!strcmp(p->ignored[i], id))
      return;
  if (p->nIgnored < MAX_IGNORED)
    snprintf(p->ignored[p->nIgnored++], PARTY_ID, "%s", id);
}
static void ignore_remove(Party *p, const char *id) {
  for (int i = 0; i < p->nIgnored; i++)
    if (!strcmp(p->ignored[i], id)) {
      memcpy(p->ignored[i], p->ignored[--p->nIgnored], PARTY_ID);
      return;
    }
}
/* everyone loading or buffering now (none ignored) goes on the ignored list: they no longer hold the party back */
static void ignore_all_waiting(Party *p, int noneIgnored) {
  PartyView v;
  view_of(p, &v);
  const char *ids[PARTY_MAX_MEMBERS], *ign[MAX_IGNORED];
  int ni = 0;
  if (!noneIgnored)
    for (int i = 0; i < p->nIgnored; i++)
      ign[ni++] = p->ignored[i];
  int n = party_waiting_ids(&v, ign, ni, ids, PARTY_MAX_MEMBERS);
  for (int i = 0; i < n; i++)
    ignore_add(p, ids[i]);
}

/* ---- RPC ---- */
static void call_free(Call *c) {
  free(c->json);
  free(c->jsonNoProfile);
  free(c);
}
static void maybe_free(Party *p) {
  if (p->dead && p->pending == 0) {
    rt_free(p->rt);
    free(p);
  }
}
static void on_reply(int status, const char *body, size_t n, void *ud);
static void send_call(Call *c) {
  Party *p = c->p;
  c->sentAt = mono(p);
  p->pending++;
  p->env.rpc(p->env.ud, c->fn, c->json, on_reply, c);
}
/* params: the arguments (taken); withProfile: the same plus Nuvio's profile, tried first, the plain ones when the
   server does not know it (PostgREST's PGRST202) */
static Call *make_call(Party *p, int kind, const char *fn, cJSON *params, int profile) {
  Call *c = calloc(1, sizeof *c);
  if (!c) {
    cJSON_Delete(params);
    return NULL;
  }
  c->p = p;
  c->sess = p->sess;
  c->kind = kind;
  snprintf(c->fn, sizeof c->fn, "%s", fn);
  if (profile > 0) {
    c->jsonNoProfile = cJSON_PrintUnformatted(params);
    cJSON_AddNumberToObject(params, "p_profile_index", profile);
  }
  c->json = cJSON_PrintUnformatted(params);
  cJSON_Delete(params);
  if (!c->json) {
    call_free(c);
    return NULL;
  }
  return c;
}
static cJSON *device_params(const Party *p) {
  PartyIdentity id;
  memset(&id, 0, sizeof id);
  p->env.identity(p->env.ud, &id);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "p_device_id", id.deviceId);
  return o;
}
static cJSON *party_params(const Party *p) {
  cJSON *o = device_params(p);
  cJSON_AddStringToObject(o, "p_party_id", p->id);
  return o;
}
static void rpc_simple(Party *p, int kind, const char *fn, cJSON *params) {
  Call *c = make_call(p, kind, fn, params, 0);
  if (c)
    send_call(c);
}

static void start_session(Party *p, const PartySnapshot *s, long long sentAt);
static void apply_snapshot(Party *p, const PartySnapshot *s, const Call *c);
static void refresh_members(Party *p, const char *announceId);
static void stop_session(Party *p);
static void finish(Party *p, int ev);
static void rejoin_or_finish(Party *p);
static int err_of(const char *code) {
  if (!code || !*code)
    return PERR_NONE;
  if (!strcmp(code, "party_not_found"))
    return PERR_NOT_FOUND;
  if (!strcmp(code, "party_full"))
    return PERR_FULL;
  if (!strcmp(code, "removed") || !strcmp(code, "not_member"))
    return PERR_REMOVED;
  if (!strcmp(code, "party_ended"))
    return PERR_ENDED;
  if (!strcmp(code, "rate_limited"))
    return PERR_RATE_LIMITED;
  if (!strcmp(code, "unavailable"))
    return PERR_UNAVAILABLE;
  return PERR_NETWORK;
}
static void finish_start(Party *p, Call *c, int err) {
  p->busy = 0;
  if (c->done)
    c->done(err, c->ud);
}

static void on_reply(int status, const char *body, size_t n, void *ud) {
  Call *c = ud;
  Party *p = c->p;
  p->pending--;
  if (p->dead) {
    if (c->kind == K_ENABLED && c->ud)
      call_free(c->ud);
    call_free(c);
    maybe_free(p);
    return;
  }
  int same = c->sess == p->sess;
  /* an older server does not know p_profile_index: the same call without it */
  if (c->jsonNoProfile && !c->triedNoProfile && status >= 400 && body && strstr(body, "PGRST202")) {
    c->triedNoProfile = 1;
    free(c->json);
    c->json = c->jsonNoProfile;
    c->jsonNoProfile = NULL;
    send_call(c);
    return;
  }
  PartySnapshot s;
  switch (c->kind) {
  case K_ENABLED: {
    Call *next = c->ud; /* the join or create that asked */
    if (status == 200 && body && !strncmp(body, "true", 4))
      p->enabled = 1;
    else if (status == 200 && body && !strncmp(body, "false", 5))
      p->enabled = 0;
    p->enabledAt = mono(p);
    if (p->enabled == 1) {
      send_call(next);
      break;
    }
    finish_start(p, next, status == 200 ? PERR_UNAVAILABLE : PERR_NETWORK);
    call_free(next);
    break;
  }
  case K_JOIN:
  case K_CREATE:
    if (!party_snapshot_parse(body, n, &s) || status >= 500 || status == 0) {
      finish_start(p, c, PERR_NETWORK);
      break;
    }
    if (s.error[0]) {
      int e = err_of(s.error);
      if (e == PERR_UNAVAILABLE)
        p->enabled = 0;
      finish_start(p, c, e);
      break;
    }
    if (!s.hasParty || !s.memberId[0]) {
      finish_start(p, c, PERR_NETWORK);
      break;
    }
    stop_session(p);
    clock_reset(p);
    start_session(p, &s, c->sentAt);
    finish_start(p, c, PERR_NONE);
    if (c->kind == K_JOIN && p->active) { /* the film the party plays: the app opens it */
      PartyEvent e;
      memset(&e, 0, sizeof e);
      e.ev = PE_MEDIA;
      e.media = &p->media;
      emit(p, &e);
    }
    break;
  case K_REJOIN:
    p->rejoining = 0;
    if (!same)
      break;
    if (party_snapshot_parse(body, n, &s) && !s.error[0] && s.hasParty && s.memberId[0]) {
      if (!strcmp(s.memberId, p->self)) {
        p->nMembers = s.nMembers;
        memcpy(p->members, s.members, sizeof(PartyMember) * (size_t)s.nMembers);
        snprintf(p->host, sizeof p->host, "%s", s.hostMemberId);
      } else {
        PartyPlayback keep = p->pb;
        int hadPb = p->hasPb;
        stop_session(p);
        start_session(p, &s, c->sentAt);
        if (hadPb && !p->hasPb) {
          p->pb = keep;
          p->hasPb = 1;
        }
      }
    } else if (status > 0 && status < 500 && strcmp(s.error, "rate_limited")) { /* answered, and not with a party */
      finish(p, !strcmp(s.error, "removed") ? PE_REMOVED : PE_ENDED);
    } /* (no answer, a server error or too many tries: the party goes on, and the next heartbeat asks again) */
    break;
  case K_HEARTBEAT:
  case K_UPDATE:
  case K_HOSTONLY:
  case K_REMOVE: {
    int answered = status > 0 && status < 500 && party_snapshot_parse(body, n, &s) && strcmp(s.error, "rate_limited");
    if (same && answered)
      apply_snapshot(p, &s, c);
    if (c->kind == K_HEARTBEAT && same && p->active) { /* who joined, now that the list knows them */
      for (int i = 0; i < p->nAnnounce;) {
        const PartyMember *m = member_of(p, p->announce[i]);
        if (!m) {
          i++;
          continue;
        }
        if (strcmp(p->announce[i], p->self))
          emit_simple(p, PE_MEMBER_JOINED, m->name);
        memcpy(p->announce[i], p->announce[--p->nAnnounce], PARTY_ID);
      }
      if (!p->refreshAgain)
        p->nAnnounce = 0; /* (anyone the list still does not have has left again) */
    }
    if (c->kind == K_HEARTBEAT && same) {
      p->refreshing = 0;
      if (p->refreshAgain) {
        p->refreshAgain = 0;
        p->nextHeartbeat = mono(p); /* (the tick sends it) */
      }
      if (answered)
        p->tries = 0;
      if (answered && p->nextHeartbeat > mono(p))
        p->hint = p->endHint = 0;
    }
    if (same && !answered && (p->hint || c->kind == K_UPDATE)) { /* (a change of film must not wait two minutes) */
      p->hint = 1;
      p->nextHeartbeat = mono(p) + ((long long)HINT_RETRY_MS << p->tries);
      p->tries += p->tries < 4;
    }
    break;
  }
  case K_CLOCK:
    if (same && status == 200 && body) {
      double v = strtod(body, NULL);
      if (v > 0 && v < 9007199254740992.0) /* (NaN and infinity fail both) */
        clock_sample(p, (long long)v, c->sentAt);
    }
    break;
  case K_PREVIEW: {
    PartyPreview pv;
    if (status == 0 || status >= 500 || !party_preview_parse(body, n, &pv)) {
      if (c->prev)
        c->prev(PERR_NETWORK, NULL, c->ud);
    } else if (c->prev)
      c->prev(err_of(pv.error), &pv, c->ud);
    break;
  }
  default:
    break; /* leave, end: nothing to read */
  }
  call_free(c);
  maybe_free(p);
}

/* ---- the channel ---- */
static void rt_connect(void *ud) {
  Party *p = ud;
  if (p->env.sock_connect)
    p->env.sock_connect(p->env.ud);
}
static int rt_send(void *ud, const char *t) {
  Party *p = ud;
  return p->env.sock_send ? p->env.sock_send(p->env.ud, t) : 0;
}
static void rt_close_sock(void *ud) {
  Party *p = ud;
  if (p->env.sock_close)
    p->env.sock_close(p->env.ud);
}
static int rt_token(void *ud, char *out, size_t cap) {
  Party *p = ud;
  return p->env.token ? p->env.token(p->env.ud, out, cap) : 0;
}
static void on_connection(Party *p, int connected);
static void on_message(Party *p, const char *event, const cJSON *payload);
static void on_presence(Party *p, const cJSON *joins, const cJSON *leaves);
static void rt_status(void *ud, int subscribed) {
  on_connection(ud, subscribed);
}
static void rt_broadcast_cb(void *ud, const char *ev, const cJSON *pl) {
  on_message(ud, ev, pl);
}
static void rt_presence_cb(void *ud, const cJSON *j, const cJSON *l) {
  on_presence(ud, j, l);
}

Party *party_new(const PartyEnv *env) {
  Party *p = calloc(1, sizeof *p);
  if (!p)
    return NULL;
  p->env = *env;
  RtHooks h = { rt_connect, rt_send, rt_close_sock, rt_token, rt_status, rt_broadcast_cb, rt_presence_cb, p };
  p->rt = rt_new(&h);
  if (!p->rt) {
    free(p);
    return NULL;
  }
  p->enabled = -1;
  clock_reset(p);
  return p;
}
void party_free(Party *p) {
  if (!p)
    return;
  if (p->active)
    party_leave(p);
  rt_stop(p->rt);
  p->dead = 1;
  maybe_free(p);
}

static void send_broadcast(Party *p, const char *event, cJSON *payload) {
  if (payload) {
    rt_broadcast(p->rt, event, payload);
    cJSON_Delete(payload);
  }
}
static void send_state(Party *p) {
  if (p->hasPb)
    send_broadcast(p, "state", party_playback_json(&p->pb));
}
static void send_status(Party *p) {
  if (!p->hasLocal)
    return;
  send_broadcast(p, "status", party_presence_json(&p->local));
}
static void request_state(Party *p) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "member_id", p->self);
  send_broadcast(p, "state_request", o);
}
static PartyPresence own_presence(const Party *p) {
  if (p->hasLocal)
    return p->local;
  PartyPresence r;
  memset(&r, 0, sizeof r);
  r.behindMs = -1;
  snprintf(r.memberId, sizeof r.memberId, "%s", p->self);
  return r;
}

static void on_connection(Party *p, int connected) {
  if (!p->active)
    return;
  if (!connected) {
    p->connected = 0;
    PartyPresence mine;
    int has = presence_of(p, p->self) != NULL;
    if (has)
      mine = *presence_of(p, p->self);
    p->nPresence = 0;
    if (has)
      presence_set(p, &mine);
    return;
  }
  p->connected = 1;
  p->connectedAt = mono(p);
  refresh_members(p, NULL); /* (what the channel said while this device was not on it) */
  PartyPresence mine = own_presence(p);
  cJSON *j = party_presence_json(&mine);
  if (j) {
    rt_track(p->rt, j);
    rt_broadcast(p->rt, "status", j);
    cJSON_Delete(j);
  }
  send_state(p);
  request_state(p);
}

/* ---- the party's state ---- */
static void notice(Party *p, const PartyPlayback *prev, const PartyPlayback *next) {
  int action = party_action_of(prev, next);
  if (!action || !next->memberId[0])
    return;
  const PartyMember *m = member_of(p, next->memberId);
  if (!m)
    return;
  PartyEvent e;
  memset(&e, 0, sizeof e);
  e.ev = PE_NOTICE;
  utf8_fit(e.name, sizeof e.name, m->name);
  e.action = action;
  e.positionMs = next->positionMs;
  e.rate = next->rate;
  emit(p, &e);
}
static void accept(Party *p, const PartyPlayback *c) {
  if (!p->active)
    return;
  if (c->hasMediaKey && strcmp(c->mediaKey, p->mediaKey))
    return;
  if (p->hostOnly && strcmp(c->memberId, p->host))
    return;
  const PartyPlayback *cur = p->hasPb ? &p->pb : NULL;
  if (!party_is_newer(c, cur))
    return;
  PartyPlayback prev = p->pb;
  int hadPrev = p->hasPb;
  if (cur && cur->paused && !c->paused) {
    p->resumedAt = mono(p);
    if (cur->waiting)
      ignore_all_waiting(p, 1);
  }
  p->pb = *c;
  p->hasPb = 1;
  if (!strcmp(c->memberId, p->self))
    return;
  if (p->hostOnly) { /* (it is the host's: there after all) */
    p->hostGoneAt = 0;
    if (p->alone)
      p->alone = p->haveSeq = 0;
  }
  if (hadPrev)
    notice(p, &prev, c);
}
static void apply_media(Party *p, const PartyMedia *m, const PartyPlayback *pb) {
  char key[PARTY_KEY];
  party_media_key(m, key);
  int changed = strcmp(key, p->mediaKey) != 0;
  p->media = *m;
  snprintf(p->mediaKey, sizeof p->mediaKey, "%s", key);
  if (changed) {
    p->hasPb = 0;
    if (pb && (!pb->hasMediaKey || !strcmp(pb->mediaKey, key))) {
      p->pb = *pb;
      p->hasPb = 1;
    }
    p->nIgnored = 0;
    p->waitStartedAt = p->userSeekAt = 0;
    request_state(p); /* (a state sent for this film before it was known here was dropped) */
    PartyEvent e;
    memset(&e, 0, sizeof e);
    e.ev = PE_MEDIA;
    e.media = &p->media;
    emit(p, &e);
  } else if (pb)
    accept(p, pb);
}
static void send_media(Party *p, int withPlayback) {
  cJSON *o = party_params(p);
  cJSON_AddItemToObject(o, "p_media", party_media_json(&p->media));
  if (withPlayback && p->hasPb)
    cJSON_AddItemToObject(o, "p_playback", party_playback_json(&p->pb));
  rpc_simple(p, K_UPDATE, "watch_party_update", o);
}
static void apply_snapshot(Party *p, const PartySnapshot *s, const Call *c) {
  if (!p->active)
    return;
  if (s->serverTimeMs >= 0)
    clock_check(p, s->serverTimeMs, c->sentAt);
  if (s->error[0]) {
    if (!strcmp(s->error, "not_member"))
      rejoin_or_finish(p);
    else if (!strcmp(s->error, "removed"))
      finish(p, PE_REMOVED);
    else if (!strcmp(s->error, "party_ended") || !strcmp(s->error, "party_not_found") ||
             (p->endHint && c->kind == K_HEARTBEAT))
      finish(p, PE_ENDED);
    return;
  }
  if (!s->hasParty) {
    if (p->endHint && c->kind == K_HEARTBEAT)
      finish(p, PE_ENDED);
    return;
  }
  if (c->sentAt < p->snapSentAt)
    return; /* (an older question's answer, overtaken: it would undo the newer one) */
  p->snapSentAt = c->sentAt;
  PartyMember old[PARTY_MAX_MEMBERS];
  int nOld = p->nMembers, wasHost = is_host(p), wasHostOnly = p->hostOnly;
  memcpy(old, p->members, sizeof(PartyMember) * (size_t)nOld);
  p->nMembers = s->nMembers;
  memcpy(p->members, s->members, sizeof(PartyMember) * (size_t)s->nMembers);
  snprintf(p->host, sizeof p->host, "%s", s->hostMemberId);
  p->maxMembers = s->maxMembers;
  p->hostOnly = s->hostOnly;
  for (int i = 0; i < p->nPresence;) { /* (presence of someone no longer a member goes) */
    if (!member_of(p, p->presence[i].memberId) && strcmp(p->presence[i].memberId, p->self))
      p->presence[i] = p->presence[--p->nPresence];
    else
      i++;
  }
  for (int i = 0; i < nOld; i++)
    if (!member_of(p, old[i].id) && strcmp(old[i].id, p->self)) {
      ignore_remove(p, old[i].id);
      emit_simple(p, PE_MEMBER_LEFT, old[i].name);
    }
  if (p->hostOnly != wasHostOnly && !is_host(p)) {
    /* While the rule changed, a state may have been refused by some and kept by others (this device's own last one
       too): the live one is asked for, and in a host-only room any other than the host's gives way to it. */
    if (p->hostOnly && p->hasPb && strcmp(p->pb.memberId, p->host))
      p->pb.seq = 0;
    request_state(p);
    PartyEvent e;
    memset(&e, 0, sizeof e);
    e.ev = PE_CONTROL;
    e.flag = p->hostOnly;
    emit(p, &e);
  }
  char key[PARTY_KEY];
  party_media_key(&s->media, key);
  if (strcmp(key, p->mediaKey)) {
    if (!wasHost || !is_host(p))
      apply_media(p, &s->media, s->hasPlayback ? &s->playback : NULL);
    else if (c->kind == K_HEARTBEAT && c->sentAt > p->mediaAt)
      send_media(p, 1); /* the host's own film is the party's: the server never got the change, so it is told again */
  }
  if (s->hasPlayback)
    accept(p, &s->playback);
}

static void start_session(Party *p, const PartySnapshot *s, long long sentAt) {
  p->sess++;
  p->active = 1;
  p->connected = 0;
  snprintf(p->id, sizeof p->id, "%s", s->id);
  snprintf(p->code, sizeof p->code, "%s", s->code);
  snprintf(p->self, sizeof p->self, "%s", s->memberId);
  snprintf(p->host, sizeof p->host, "%s", s->hostMemberId);
  p->hostOnly = s->hostOnly;
  p->maxMembers = s->maxMembers;
  p->nMembers = s->nMembers;
  memcpy(p->members, s->members, sizeof(PartyMember) * (size_t)s->nMembers);
  p->nPresence = 0;
  p->media = s->media;
  party_media_key(&s->media, p->mediaKey);
  p->hasPb = 0;
  if (s->hasPlayback && (!s->playback.hasMediaKey || !strcmp(s->playback.mediaKey, p->mediaKey))) {
    p->pb = s->playback;
    p->hasPb = 1;
  }
  p->hasLocal = 0;
  p->nIgnored = 0;
  p->waitStartedAt = p->resumedAt = 0;
  p->behind = p->wasBehind = p->wasRendered = p->publishedInitial = p->measureSeekLead = p->nudging = 0;
  p->haveSeq = 0;
  p->hostGoneAt = p->alone = p->awayTold = 0;
  p->lastSeek = p->lastCorrection = p->bufferingSince = p->mismatchSince = p->seekLead = p->userSeekAt = 0;
  p->haveReported = 0;
  p->prevKey[0] = 0;
  p->refreshing = p->refreshAgain = p->nAnnounce = p->rejoining = p->hint = p->endHint = p->tries = 0;
  p->snapSentAt = p->mediaAt = 0;
  long long now = mono(p);
  if (s->serverTimeMs >= 0)
    clock_sample(p, s->serverTimeMs, sentAt);
  p->clockLeft = CLOCK_SAMPLES;
  p->nextClock = now + CLOCK_GAP_MS;
  p->nextHeartbeat = now + HEARTBEAT_MS;
  p->persistAt = p->presenceAt = 0;
  p->nextLocalTick = now;
  p->nextCoordTick = now + COORD_TICK_MS;
  char topic[PARTY_ID + 16];
  snprintf(topic, sizeof topic, "watch-party:%s", p->id);
  rt_open(p->rt, topic, p->self, now);
}
static void stop_session(Party *p) {
  if (!p->active)
    return;
  rt_stop(p->rt);
  p->sess++;
  p->active = 0;
  p->connected = 0;
  p->hasPb = 0;
  p->hasLocal = 0;
  p->nPresence = p->nMembers = 0;
  p->behind = 0;
  p->nudging = 0;
}
static void finish(Party *p, int ev) {
  if (!p->active)
    return;
  /* a speed nudge in force is taken off first */
  if (p->nudging && p->env.set_rate) {
    p->env.set_rate(p->env.ud, p->hasPb ? p->pb.rate : 1.0f);
    p->nudging = 0;
  }
  stop_session(p);
  emit_simple(p, ev, NULL);
}
static void rejoin_or_finish(Party *p) {
  if (!p->active || p->rejoining)
    return;
  p->rejoining = 1;
  PartyIdentity id;
  memset(&id, 0, sizeof id);
  p->env.identity(p->env.ud, &id);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "p_code", p->code);
  cJSON_AddStringToObject(o, "p_device_id", id.deviceId);
  cJSON_AddStringToObject(o, "p_display_name", id.name);
  cJSON_AddNullToObject(o, "p_avatar_url");
  if (id.color[0])
    cJSON_AddStringToObject(o, "p_avatar_color", id.color);
  else
    cJSON_AddNullToObject(o, "p_avatar_color");
  Call *c = make_call(p, K_REJOIN, "watch_party_join", o, id.profileIndex);
  if (c)
    send_call(c);
  else
    p->rejoining = 0;
}

static void on_presence(Party *p, const cJSON *joins, const cJSON *leaves) {
  if (!p->active)
    return;
  int left = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, leaves) {
    if (!e->string || !strcmp(e->string, p->self) || cJSON_GetObjectItemCaseSensitive(joins, e->string))
      continue;
    presence_drop(p, e->string);
    left++;
  }
  cJSON_ArrayForEach(e, joins) {
    if (!e->string || !strcmp(e->string, p->self) || presence_of(p, e->string))
      continue;
    PartyPresence pr;
    if (!party_presence_parse(e, &pr)) {
      memset(&pr, 0, sizeof pr);
      pr.behindMs = -1;
    }
    snprintf(pr.memberId, sizeof pr.memberId, "%s", e->string);
    presence_set(p, &pr);
    if (pr.status == PM_READY)
      ignore_remove(p, pr.memberId);
  }
  if (left)
    request_state(p);
}
static void refresh_members(Party *p, const char *announceId) {
  p->hint = 1;
  if (announceId && announceId[0] && p->nAnnounce < MAX_ANNOUNCE)
    snprintf(p->announce[p->nAnnounce++], PARTY_ID, "%s", announceId);
  if (p->refreshing)
    p->refreshAgain = 1;
  else
    p->nextHeartbeat = mono(p); /* the tick sends it: bursts of joins are one call */
}
static void on_message(Party *p, const char *event, const cJSON *payload) {
  if (!p->active)
    return;
  const char *from = js_str(payload, "member_id", NULL);
  if (!strcmp(event, "state")) {
    PartyPlayback pb;
    if (party_playback_parse(payload, &pb))
      accept(p, &pb);
  } else if (!strcmp(event, "state_request")) {
    if (from && !strcmp(from, p->self))
      return;
    send_status(p);
    send_state(p);
  } else if (!strcmp(event, "status")) {
    PartyPresence pr;
    if (party_presence_parse(payload, &pr) && strcmp(pr.memberId, p->self)) {
      if (pr.status == PM_READY)
        ignore_remove(p, pr.memberId);
      presence_set(p, &pr);
    }
  } else if (!strcmp(event, "member_joined")) {
    refresh_members(p, from);
  } else if (!strcmp(event, "member_left") || !strcmp(event, "control") || !strcmp(event, "media") ||
             !strcmp(event, "ended")) {
    /* any member can send these on the channel, so they are only a reason to ask the server, whose answer says who is
       the host, who may control, what plays and whether the party goes on (apply_snapshot) */
    if (!strcmp(event, "ended")) {
      p->endHint = 1;
      if (!strcmp(js_str(payload, "reason", ""), "disabled"))
        p->enabled = -1; /* (asked again before the next join) */
    }
    refresh_members(p, NULL);
  }
  /* "stream" (a URL the host shares): not used by this client */
}

/* ---- publishing ---- */
static void schedule_persist(Party *p) {
  p->persistAt = mono(p) + PERSIST_MS;
}
static void publish(Party *p, int paused, long long positionMs, float rate, int waiting) {
  if (!p->active || !can_control(p))
    return;
  long long at = party_now_ms(p);
  if (p->hasPb && p->pb.paused && !paused) {
    p->resumedAt = mono(p);
    if (p->pb.waiting && !waiting)
      ignore_all_waiting(p, 1);
  }
  if (!waiting)
    p->waitStartedAt = 0;
  PartyPlayback next;
  memset(&next, 0, sizeof next);
  next.seq = (p->hasPb ? p->pb.seq : 0) + 1;
  snprintf(next.memberId, sizeof next.memberId, "%s", p->self);
  next.paused = paused;
  next.positionMs = positionMs < 0 ? 0 : positionMs;
  next.rate = rate < 0.25f ? 0.25f : rate > 4.0f ? 4.0f : rate;
  next.at = at;
  next.hasMediaKey = 1;
  snprintf(next.mediaKey, sizeof next.mediaKey, "%s", p->mediaKey);
  next.waiting = waiting;
  p->pb = next;
  p->hasPb = 1;
  send_state(p);
  schedule_persist(p);
}
void party_media_changed(Party *p) {
  if (!p->active || !is_host(p) || !p->env.describe)
    return;
  PartyMedia m;
  if (!p->env.describe(p->env.ud, &m))
    return;
  char key[PARTY_KEY];
  party_media_key(&m, key);
  int same = !strcmp(key, p->mediaKey);
  p->media = m;
  p->mediaAt = mono(p);
  snprintf(p->mediaKey, sizeof p->mediaKey, "%s", key);
  if (!same) {
    PartyPlayback next;
    memset(&next, 0, sizeof next);
    next.seq = (p->hasPb ? p->pb.seq : 0) + 1;
    snprintf(next.memberId, sizeof next.memberId, "%s", p->self);
    next.positionMs = 0;
    next.rate = 1.0f;
    next.at = party_now_ms(p);
    next.hasMediaKey = 1;
    snprintf(next.mediaKey, sizeof next.mediaKey, "%s", key);
    p->pb = next;
    p->hasPb = 1;
    p->nIgnored = 0;
    p->persistAt = p->userSeekAt = 0;
  }
  send_media(p, !same);
}

/* ---- the player, every 250 ms ---- */
static void set_status(Party *p, int status, const char *key, long long behindMs) {
  PartyPresence next;
  memset(&next, 0, sizeof next);
  next.status = status;
  next.behindMs = behindMs;
  snprintf(next.memberId, sizeof next.memberId, "%s", p->self);
  if (key) {
    next.hasMediaKey = 1;
    snprintf(next.mediaKey, sizeof next.mediaKey, "%s", key);
  }
  if (p->hasLocal && !memcmp(&p->local, &next, sizeof next))
    return;
  p->local = next;
  p->hasLocal = 1;
  if (status == PM_READY)
    ignore_remove(p, p->self);
  presence_set(p, &next);
  p->presenceAt = mono(p) + PRESENCE_MS;
}
static void set_behind(Party *p, int behind) {
  if (p->behind != behind) {
    p->behind = behind;
    p->behindShown = -1;
  }
}
static void clear_nudge(Party *p) {
  if (!p->nudging)
    return;
  p->nudging = 0;
  p->env.set_rate(p->env.ud, p->hasPb ? p->pb.rate : 1.0f);
}
void party_catch_up(Party *p) {
  if (p->active && p->behind) {
    set_behind(p, 0);
    p->haveSeq = 0;
  }
}
int party_user_seek(Party *p, double targetMs) {
  PartyLocal L;
  memset(&L, 0, sizeof L);
  if (!p->active || !p->hasPb || !p->env.local)
    return PS_GO;
  p->env.local(p->env.ud, &L);
  if (!L.open || strcmp(L.key, p->mediaKey))
    return PS_GO; /* (not the party's film) */
  if (p->alone)
    return PS_GO;
  long long target = (long long)targetMs, now = mono(p);
  if (can_control(p)) {
    p->userSeek = target;
    p->userSeekAt = now + USER_SEEK_MS; /* (a held key is many seeks: the others get the last one) */
  } else {
    int own = party_own_seek(target, party_expected_ms(&p->pb, party_now_ms(p), (long long)L.durMs), p->behind);
    if (own != OS_BEHIND) {
      party_catch_up(p);
      return own == OS_CATCH_UP ? PS_CAUGHT_UP : PS_BLOCKED;
    }
    set_behind(p, 1);
  }
  p->lastSeek = now;
  return PS_GO;
}
/* In a host-only room only the host can resume the film, so when its device is lost while the film is paused, or waits,
   the others would sit before it for as long as the party lasts. Then Play goes on here alone: the party's state stays
   the host's, nobody else is moved, and it counts again as soon as the host is back. Nothing a guest does or sends
   makes this true: the channel itself says who is on it, and with this device off the channel it says nothing */
static int host_here(Party *p) {
  return can_control(p) || (p->connected && presence_of(p, p->host));
}
static int host_away(Party *p, long long now) {
  if (!p->connected || host_here(p) || p->nPresence == PARTY_MAX_MEMBERS /* (it may not have fitted in) */) {
    p->hostGoneAt = 0;
    return 0;
  }
  if (!p->hostGoneAt)
    p->hostGoneAt = now;
  return now - p->hostGoneAt >= HOST_AWAY_MS;
}
static void sync_tick(Party *p, long long now) {
  PartyLocal L;
  memset(&L, 0, sizeof L);
  L.speed = 1.0f;
  if (p->env.local)
    p->env.local(p->env.ud, &L);
  const char *key = L.open ? L.key : "";
  int host = is_host(p), control = can_control(p), away = host_away(p, now);

  if (strcmp(key, p->prevKey)) {
    char prev[PARTY_KEY];
    snprintf(prev, sizeof prev, "%s", p->prevKey);
    snprintf(p->prevKey, sizeof p->prevKey, "%s", key);
    set_behind(p, 0);
    p->alone = 0;
    if (prev[0] && key[0] && !strcmp(p->mediaKey, prev))
      party_media_changed(p); /* the host moved on (the next episode, another source): the others follow */
  }
  if (L.rendered && !p->wasRendered)
    p->haveSeq = 0;
  p->wasRendered = L.rendered;

  long long durMs = (long long)L.durMs, posMs = (long long)L.posMs;
  int sameMedia = L.open && !strcmp(key, p->mediaKey);
  long long behindGap = 0;
  int haveGap = p->behind && sameMedia && p->hasPb && L.hasPos;
  if (haveGap) {
    behindGap = party_expected_ms(&p->pb, party_now_ms(p), durMs) - posMs;
    long long shown = behindGap < 0 ? 0 : behindGap, d = shown - p->behindShown;
    if (p->behindShown < 0 || d >= BEHIND_STEP_MS || -d >= BEHIND_STEP_MS)
      p->behindShown = shown;
  }
  int status;
  if (!L.open || L.error || L.background)
    status = PM_BROWSING;
  else if (haveGap)
    status = PM_BEHIND;
  else if (!L.rendered)
    status = PM_LOADING;
  else if (L.loading && !L.ended) {
    if (!p->bufferingSince)
      p->bufferingSince = now;
    status = now - p->bufferingSince > BUFFERING_REPORT_MS ? PM_BUFFERING : PM_READY;
  } else {
    p->bufferingSince = 0;
    status = PM_READY;
  }
  if (!L.loading)
    p->bufferingSince = 0;
  long long reported = status == PM_BEHIND ? party_reported_gap_ms(behindGap) : -1;
  set_status(p, status, L.open ? key : NULL, reported);

  if (!L.open || !sameMedia || !L.hasPos || L.error || L.background) {
    clear_nudge(p);
    p->haveSeq = 0; /* (back from there, the party's state is taken up anew: the system's pause is not the viewer's) */
    return;
  }
  if (!p->hasPb) {
    if (L.rendered && !p->publishedInitial && host) {
      p->publishedInitial = 1;
      publish(p, !L.playing, posMs, L.speed, 0);
    }
    return;
  }
  p->publishedInitial = 1;
  if (!L.rendered)
    return;
  if (p->alone) {
    if (!host_here(p)) { /* (also with no network here: it plays on) */
      clear_nudge(p);
      return;
    }
    p->alone = 0;
    if (host) /* the server made this device the host meanwhile: the party goes on from here */
      publish(p, !L.playing, posMs, L.speed, 0);
    else {
      p->haveSeq = 0;
      emit_simple(p, PE_CAUGHT_UP, NULL);
    }
  }
  if (!away)
    p->awayTold = 0;
  else if (p->hasPb && p->pb.paused && !L.playing && !p->behind && !p->awayTold) {
    p->awayTold = 1;
    emit_simple(p, PE_HOST_AWAY, NULL);
  }
  if (p->behind && control)
    set_behind(p, 0);
  if (p->behind) {
    clear_nudge(p);
    p->mismatchSince = 0;
    long long gap = party_expected_ms(&p->pb, party_now_ms(p), durMs) - posMs;
    if (party_should_rejoin(gap, L.playing && !L.loading && !L.seeking))
      set_behind(p, 0);
    else {
      p->wasBehind = 1;
      return;
    }
  }
  if (p->wasBehind) {
    p->wasBehind = 0;
    p->haveSeq = 0;
    if (!control)
      emit_simple(p, PE_CAUGHT_UP, NULL);
  }

  const PartyPlayback *pb = &p->pb;
  long long expected = party_expected_ms(pb, party_now_ms(p), durMs);
  int lead = control && watching_alone(p);
  if (!p->haveSeq && lead) { /* the film just opened, or the app is back, and no one else watches: from where it is */
    publish(p, !L.playing, posMs, pb->rate, 0);
    expected = posMs;
  }
  if (!p->haveSeq || p->lastSeq != pb->seq || strcmp(p->lastSeqMember, pb->memberId)) {
    int forced = !p->haveSeq;
    p->haveSeq = 1;
    p->lastSeq = pb->seq;
    snprintf(p->lastSeqMember, sizeof p->lastSeqMember, "%s", pb->memberId);
    if (forced || (L.playing == pb->paused))
      p->env.set_paused(p->env.ud, pb->paused);
    int own = !strcmp(pb->memberId, p->self) && !forced;
    long long off = posMs - expected;
    if ((!own || pb->paused) && (off < 0 ? -off : off) > PARTY_PAUSED_TOLERANCE_MS) {
      p->env.seek(p->env.ud, (double)(pb->paused ? expected : expected + p->seekLead));
      p->measureSeekLead = !pb->paused;
    }
    p->lastSeek = now;
    if (!p->nudging && fabsf(L.speed - pb->rate) > 0.01f)
      p->env.set_rate(p->env.ud, pb->rate);
    p->mismatchSince = 0;
    return;
  }
  if (L.loading || L.seeking || L.ended) {
    p->mismatchSince = 0;
    return;
  }
  if (L.playing == pb->paused) { /* the player and the party disagree: someone paused or resumed here by hand */
    if (!p->mismatchSince)
      p->mismatchSince = now;
    if (now - p->mismatchSince > OUTSIDE_TOGGLE_MS) {
      p->mismatchSince = 0;
      if (control)
        publish(p, !L.playing, posMs, pb->rate, 0);
      else if (L.playing && away)
        p->alone = 1;
      else if (L.playing)
        p->env.set_paused(p->env.ud, pb->paused);
      else
        set_behind(p, 1);
    }
    return;
  }
  p->mismatchSince = 0;
  int settled = !p->lastSeek || now - p->lastSeek > SEEK_SETTLE_MS;
  int due = !p->lastCorrection || now - p->lastCorrection >= CORRECTION_MS;
  if (!settled || !due)
    return;
  p->lastCorrection = now;
  long long drift = posMs - expected, dist = drift < 0 ? -drift : drift;
  if (!p->nudging && fabsf(L.speed - pb->rate) > 0.01f) {
    if (control) { /* the speed changed by hand is the party's new one */
      publish(p, !L.playing, posMs, L.speed, 0);
      return;
    }
    p->env.set_rate(p->env.ud, pb->rate);
  }
  if (p->measureSeekLead && !pb->paused) {
    p->measureSeekLead = 0;
    if (dist < MAX_SEEK_LEAD_MS) {
      long long lead = p->seekLead - drift;
      p->seekLead = lead < 0 ? 0 : lead > MAX_SEEK_LEAD_MS ? MAX_SEEK_LEAD_MS : lead;
    }
  }
  /* A device that is off catches up with the party, also one that may control it: only a seek made by hand
     (party_user_seek) moves the others. With no one else watching there is no one to catch up with. */
  double value = 0;
  int fix = party_correction(posMs, expected, pb, p->nudging, &value);
  if (fix != PC_INSYNC && lead) {
    clear_nudge(p);
    publish(p, pb->paused, posMs, pb->rate, 0);
    return;
  }
  switch (fix) {
  case PC_SEEK: {
    clear_nudge(p);
    double target = pb->paused ? value : value + (double)p->seekLead;
    if (durMs > 0 && target > (double)durMs)
      target = (double)durMs;
    p->env.seek(p->env.ud, target);
    p->lastSeek = now;
    p->measureSeekLead = !pb->paused;
    break;
  }
  case PC_NUDGE:
    if (!p->nudging || fabsf(p->nudgeRate - (float)value) > 0.0001f) {
      p->nudging = 1;
      p->nudgeRate = (float)value;
      p->env.set_rate(p->env.ud, (float)value);
    }
    break;
  default:
    clear_nudge(p);
  }
}

/* someone who has the party's film ready: worth playing on for */
static int anyone_ready(const PartyView *v) {
  for (int i = 0; i < v->nPresence; i++)
    if (v->presence[i].status == PM_READY && v->presence[i].hasMediaKey &&
        !strcmp(v->presence[i].mediaKey, v->mediaKey))
      return 1;
  return 0;
}
/* the one who coordinates pauses the party for a member who is loading or buffering (itself included), and resumes it
   when they are ready */
static void coord_tick(Party *p, long long now) {
  if (!p->connected)
    return;
  PartyView v;
  view_of(p, &v);
  if (strcmp(party_coordinator(&v), p->self)) {
    p->waitStartedAt = 0;
    return;
  }
  if (!p->hasPb || (p->pb.hasMediaKey && strcmp(p->pb.mediaKey, p->mediaKey)))
    return;
  const char *ids[PARTY_MAX_MEMBERS], *ign[MAX_IGNORED];
  for (int i = 0; i < p->nIgnored; i++)
    ign[i] = p->ignored[i];
  int waiting = party_waiting_ids(&v, ign, p->nIgnored, ids, PARTY_MAX_MEMBERS);
  PartyPlayback pb = p->pb;
  if (!pb.paused) {
    int graceOver = !p->resumedAt || now - p->resumedAt > RESUME_GRACE_MS;
    if (waiting && graceOver && !watching_alone(p)) {
      long long at = party_expected_ms(&pb, party_now_ms(p), 0);
      PartyLocal L;
      memset(&L, 0, sizeof L);
      if (p->env.local && p->hasLocal && p->local.status == PM_BUFFERING)
        p->env.local(p->env.ud, &L);
      if (L.hasPos && (long long)L.posMs < at)
        at = (long long)L.posMs; /* held up here: from this device's own picture, or it would skip what it missed */
      publish(p, 1, at, pb.rate, 1);
      p->waitStartedAt = now;
    }
  } else if (pb.waiting) {
    if (!p->waitStartedAt)
      p->waitStartedAt = now;
    if (!waiting || (now - p->waitStartedAt > WAIT_LIMIT_MS && anyone_ready(&v))) {
      for (int i = 0; i < waiting; i++)
        ignore_add(p, ids[i]);
      publish(p, 0, pb.positionMs, pb.rate, 0);
    }
  }
}

void party_tick(Party *p) {
  if (!p->active)
    return;
  long long now = mono(p);
  rt_tick(p->rt, now);
  if (p->clockLeft > 0 && now >= p->nextClock) {
    p->clockLeft--;
    p->nextClock = now + CLOCK_GAP_MS;
    Call *c = make_call(p, K_CLOCK, "watch_party_clock", cJSON_CreateObject(), 0);
    if (c)
      send_call(c);
  }
  if (now >= p->nextHeartbeat && !p->refreshing) {
    p->refreshing = 1;
    p->nextHeartbeat = now + HEARTBEAT_MS;
    Call *c = make_call(p, K_HEARTBEAT, "watch_party_heartbeat", party_params(p), 0);
    if (c)
      send_call(c);
    else
      p->refreshing = 0;
  }
  if (p->persistAt && now >= p->persistAt) {
    p->persistAt = 0;
    if (p->hasPb) {
      cJSON *o = party_params(p);
      cJSON_AddItemToObject(o, "p_playback", party_playback_json(&p->pb));
      rpc_simple(p, K_UPDATE, "watch_party_update", o);
    }
  }
  if (p->presenceAt && now >= p->presenceAt) {
    p->presenceAt = 0;
    send_status(p);
  }
  if (now >= p->nextCoordTick) {
    p->nextCoordTick = now + COORD_TICK_MS;
    coord_tick(p, now);
  }
  if (p->userSeekAt && now >= p->userSeekAt) {
    p->userSeekAt = 0;
    if (p->hasPb && can_control(p)) {
      publish(p, p->pb.paused, p->userSeek, p->pb.rate, p->pb.waiting);
      p->haveSeq = 1; /* (the player is on its way there: nothing to take up) */
      p->lastSeq = p->pb.seq;
      snprintf(p->lastSeqMember, sizeof p->lastSeqMember, "%s", p->self);
      p->lastSeek = now;
    }
  }
  if (now >= p->nextLocalTick) {
    if (now - p->nextLocalTick > STALLED_MS)
      p->haveSeq = 0; /* (the app was suspended: as back from the background) */
    p->nextLocalTick = now + LOCAL_TICK_MS;
    sync_tick(p, now);
  }
}

void party_socket_open(Party *p) {
  rt_opened(p->rt, mono(p));
}
void party_socket_closed(Party *p) {
  rt_closed(p->rt, mono(p));
}
void party_socket_text(Party *p, const char *text, size_t n) {
  rt_text(p->rt, text, n, mono(p));
}

void party_clock_moved(Party *p) {
  if (!p->active)
    return;
  p->synced = 0; /* (the device's own clock until the server has answered) */
  clock_ask(p);
  refresh_members(p, NULL);
}

/* ---- starting and ending ---- */
static cJSON *identity_params(const PartyIdentity *id) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "p_device_id", id->deviceId);
  cJSON_AddStringToObject(o, "p_display_name", id->name);
  cJSON_AddNullToObject(o, "p_avatar_url"); /* (no picture is shared from here: only Nuvio's own storage is trusted) */
  if (id->color[0])
    cJSON_AddStringToObject(o, "p_avatar_color", id->color);
  else
    cJSON_AddNullToObject(o, "p_avatar_color");
  return o;
}
/* asks whether the feature is on (when that is not known or is old), then sends `then` (a call for the join or create)
 */
static void begin(Party *p, Call *then, PartyDoneCb done, void *ud) {
  then->done = done;
  then->ud = ud;
  long long now = mono(p);
  if (p->enabled == 1 && now - p->enabledAt < ENABLED_TTL_MS) {
    send_call(then);
    return;
  }
  Call *c = make_call(p, K_ENABLED, "watch_party_enabled", cJSON_CreateObject(), 0);
  if (!c) {
    call_free(then);
    p->busy = 0;
    done(PERR_NETWORK, ud);
    return;
  }
  c->ud = then; /* (the join to send once it is on) */
  send_call(c);
}
void party_join(Party *p, const char *code, PartyDoneCb done, void *ud) {
  char norm[PARTY_CODE_LENGTH + 1];
  if (!party_code_from_invite(code, norm)) {
    done(PERR_NOT_FOUND, ud);
    return;
  }
  if (p->busy) {
    done(PERR_NETWORK, ud);
    return;
  }
  p->busy = 1;
  PartyIdentity id;
  memset(&id, 0, sizeof id);
  p->env.identity(p->env.ud, &id);
  cJSON *o = identity_params(&id);
  cJSON_AddStringToObject(o, "p_code", norm);
  Call *c = make_call(p, K_JOIN, "watch_party_join", o, id.profileIndex);
  if (!c) {
    p->busy = 0;
    done(PERR_NETWORK, ud);
    return;
  }
  begin(p, c, done, ud);
}
void party_create(Party *p, PartyDoneCb done, void *ud) {
  PartyMedia m;
  if (!p->env.describe || !p->env.describe(p->env.ud, &m)) {
    done(PERR_NOT_FOUND, ud);
    return;
  }
  if (p->busy) {
    done(PERR_NETWORK, ud);
    return;
  }
  p->busy = 1;
  PartyIdentity id;
  memset(&id, 0, sizeof id);
  p->env.identity(p->env.ud, &id);
  cJSON *o = identity_params(&id);
  cJSON_AddItemToObject(o, "p_media", party_media_json(&m));
  cJSON_AddNullToObject(o, "p_playback");
  Call *c = make_call(p, K_CREATE, "watch_party_create", o, id.profileIndex);
  if (!c) {
    p->busy = 0;
    done(PERR_NETWORK, ud);
    return;
  }
  begin(p, c, done, ud);
}
void party_preview(Party *p, const char *code, PartyPreviewCb cb, void *ud) {
  char norm[PARTY_CODE_LENGTH + 1];
  if (!party_code_from_invite(code, norm)) {
    cb(PERR_NOT_FOUND, NULL, ud);
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "p_code", norm);
  Call *c = make_call(p, K_PREVIEW, "watch_party_preview", o, 0);
  if (!c) {
    cb(PERR_NETWORK, NULL, ud);
    return;
  }
  c->prev = cb;
  c->ud = ud;
  send_call(c);
}
void party_leave(Party *p) {
  if (!p->active)
    return;
  Call *c = make_call(p, K_LEAVE, "watch_party_leave", party_params(p), 0);
  clear_nudge(p);
  stop_session(p);
  if (c)
    send_call(c); /* (after the session is over: its answer is not looked at) */
}
void party_end(Party *p) {
  if (!p->active || !is_host(p))
    return;
  Call *c = make_call(p, K_END, "watch_party_end", party_params(p), 0);
  clear_nudge(p);
  stop_session(p);
  if (c)
    send_call(c);
}
void party_set_host_only(Party *p, int on) {
  if (!p->active || !is_host(p) || p->hostOnly == on)
    return;
  p->hostOnly = on;
  if (on && p->hasPb && strcmp(p->pb.memberId, p->self)) /* (only the host's own state counts from here on) */
    publish(p, p->pb.paused, party_expected_ms(&p->pb, party_now_ms(p), 0), p->pb.rate, p->pb.waiting);
  cJSON *o = party_params(p);
  cJSON_AddBoolToObject(o, "p_host_only", on);
  rpc_simple(p, K_HOSTONLY, "watch_party_set_host_only", o);
}
void party_remove_member(Party *p, const char *memberId) {
  if (!p->active || !is_host(p) || !memberId)
    return;
  cJSON *o = party_params(p);
  cJSON_AddStringToObject(o, "p_member_id", memberId);
  rpc_simple(p, K_REMOVE, "watch_party_remove_member", o);
}

/* ---- for the screens ---- */
int party_active(const Party *p) {
  return p->active;
}
int party_is_media(const Party *p, const char *key) {
  return p->active && !strcmp(p->mediaKey, key);
}
const PartyMedia *party_media(const Party *p) {
  return p->active ? &p->media : NULL;
}
long long party_resume_ms(const Party *p) {
  if (!p->active || !p->hasPb)
    return -1;
  return party_expected_ms(&p->pb, party_now_ms(p), 0);
}
int party_enabled_known(const Party *p) {
  return p->enabled;
}
void party_info(const Party *p, PartyInfo *o) {
  memset(o, 0, sizeof *o);
  o->busy = p->busy;
  o->active = p->active;
  if (!p->active)
    return;
  o->connected = p->connected;
  o->isHost = is_host(p);
  o->canControl = can_control(p);
  o->hostOnly = p->hostOnly;
  o->behind = p->behind;
  o->behindMs = p->behind && p->behindShown > 0 ? p->behindShown : 0;
  snprintf(o->code, sizeof o->code, "%s", p->code);
  snprintf(o->inviteLink, sizeof o->inviteLink, "https://nuvio.tv/party/%s", p->code);
  snprintf(o->title, sizeof o->title, "%s", p->media.title);
  snprintf(o->episode, sizeof o->episode, "%s", p->media.episodeTitle);
  snprintf(o->mediaKey, sizeof o->mediaKey, "%s", p->mediaKey);
  o->maxMembers = p->maxMembers;
  o->nMembers = p->nMembers;
  for (int i = 0; i < p->nMembers; i++) {
    PartyMemberView *v = &o->members[i];
    snprintf(v->name, sizeof v->name, "%s", p->members[i].name);
    snprintf(v->color, sizeof v->color, "%s", p->members[i].color);
    v->isHost = !strcmp(p->members[i].id, p->host);
    v->isSelf = !strcmp(p->members[i].id, p->self);
    v->behindMs = -1;
    const PartyPresence *pr = NULL;
    for (int k = 0; k < p->nPresence; k++)
      if (!strcmp(p->presence[k].memberId, p->members[i].id))
        pr = &p->presence[k];
    v->here = v->isSelf ? p->connected : pr != NULL;
    v->status = pr ? pr->status : PM_BROWSING;
    if (pr)
      v->behindMs = pr->behindMs;
  }
}
