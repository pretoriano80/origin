/* Outbound completions only. The profile owns the grant, the device owns the app registration. */
#include "core/history.h"
#include "core/app.h"
#include "core/store.h"
#include "core/json.h"
#include "core/net.h"
#include "core/update.h"
#include "core/i18n.h"
#include "core/kidslock.h"
#include "ui/qrcard.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TRAKT "https://api.trakt.tv"
#define TRAKT_AUTH "https://auth.trakt.tv"
#define SIMKL "https://api.simkl.com"
#define GRANT "watchHistoryGrant"
/* Origin's own Simkl application (AUTH V2, sign-in by a code: the id is public and there is no secret). "": none, and
   Connect Simkl then needs the device's own history-apps.json, as Trakt always does (its sign-in takes a secret) */
#ifndef SIMKL_CLIENT_ID
#define SIMKL_CLIENT_ID "0ff1dd67fb2263c25e380255adab956e79ac8d4f56ea9e43675cb351e08329de"
#endif

static struct {
  int service, busy, done;
  char client[128], secret[128], code[256];
  double until, next, interval;
  void (*changed)(void);
} pair;
static uintptr_t generation;

static void simkl_url(char *out, size_t cap, const char *path, const char *client) {
  snprintf(out, cap, SIMKL "%s?client_id=%s&app-name=stremio-origin&app-version=%s",
           path, client, update_current());
}

static unsigned simkl_post(const char *client, const char *path, const char *form, NetCb cb, void *ud) {
  char url[640], agent[128];
  simkl_url(url, sizeof url, path, client);
  snprintf(agent, sizeof agent, "User-Agent: stremio-origin/%s", update_current());
  return net_post_hdr_t(url, form, "application/x-www-form-urlencoded", agent, 12000, cb, ud);
}

static int valid(const char *s, size_t cap) {
  return s && *s && strlen(s) < cap &&
         strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~") == strlen(s);
}

/* Never ship a shared client secret. The device owner's private registration, read from its file. */
static int registration_file(int service, char *client, char *secret) {
  char path[1440], buf[2048];
  snprintf(path, sizeof path, "%s/history-apps.json", store_data_dir());
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  buf[n] = 0;
  cJSON *j = cJSON_Parse(buf);
  const char *id = js_str(j, service == HISTORY_TRAKT ? "trakt_client_id" : "simkl_client_id", "");
  const char *key = js_str(j, "trakt_client_secret", "");
  int ok = valid(id, 128) && (service == HISTORY_SIMKL || valid(key, 128));
  if (ok) {
    strcpy(client, id);
    if (service == HISTORY_TRAKT)
      strcpy(secret, key);
  }
  cJSON_Delete(j);
  return ok;
}

static int registration(int service, char *client, char *secret) {
  if (registration_file(service, client, secret))
    return 1;
  if (service != HISTORY_SIMKL || !valid(SIMKL_CLIENT_ID, 128))
    return 0;
  strcpy(client, SIMKL_CLIENT_ID);
  return 1;
}
int history_registered(int service) {
  char client[128], secret[128];
  return registration(service, client, secret);
}

int history_service(void) {
  const cJSON *g = store_node(GRANT);
  if (!valid(js_str(g, "token", ""), 512) || !valid(js_str(g, "client", ""), 128))
    return HISTORY_OFF;
  const char *service = js_str(g, "service", "");
  return !strcmp(service, "trakt") ? HISTORY_TRAKT : !strcmp(service, "simkl") ? HISTORY_SIMKL : HISTORY_OFF;
}

void history_cancel(void) {
  generation++;
  memset(&pair, 0, sizeof pair);
}

void history_disconnect(void) {
  history_cancel();
  if (!store_disconnect_scoped_key(GRANT))
    toast(T("Could not save disconnect. Retrying…"), 4000, NULL);
}

static cJSON *make_grant(int service, const char *client, const cJSON *reply) {
  const char *token = js_str(reply, "access_token", "");
  if (!valid(token, 512))
    return 0;
  cJSON *g = cJSON_CreateObject();
  if (!g || !cJSON_AddStringToObject(g, "client", client) ||
      !cJSON_AddStringToObject(g, "service", service == HISTORY_TRAKT ? "trakt" : "simkl") ||
      !cJSON_AddStringToObject(g, "token", token)) {
    cJSON_Delete(g);
    return 0;
  }
  const char *refresh = js_str(reply, "refresh_token", "");
  if (valid(refresh, 512)) {
    cJSON_AddStringToObject(g, "refresh", refresh);
    cJSON_AddNumberToObject(g, "expires", time(NULL) + js_num(reply, "expires_in", 86400));
  }
  return g;
}

static int has_write_scope(const char *scopes) {
  while (*scopes) {
    size_t n = strcspn(scopes, " ");
    if (n == strlen("media:write") && !memcmp(scopes, "media:write", n))
      return 1;
    scopes += n;
    scopes += strspn(scopes, " ");
  }
  return 0;
}

static void paired(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((uintptr_t)ud != generation)
    return;
  pair.busy = 0;
  if (pair.service == HISTORY_TRAKT && (status == 404 || status == 409 || status == 410 || status == 418)) {
    history_cancel();
    qrcard_close();
    toast(status == 418 ? T("Sign-in declined") : T("Code no longer valid. Try again"), 3500, NULL);
    return;
  }
  if (pair.service == HISTORY_SIMKL && (status == 400 || status == 401)) {
    cJSON *j = body ? net_json(body) : NULL;
    const char *err = js_str(j, "error", "");
    int slow = !strcmp(err, "slow_down");
    int expired = !strcmp(err, "expired_token");
    int stop = status == 401 || (!slow && strcmp(err, "authorization_pending"));
    net_json_free(j);
    if (stop) {
      history_cancel();
      qrcard_close();
      toast(expired ? T("Code expired. Try again") : T("Check the Simkl app registration and request a new code"), 3500,
            NULL);
      return;
    }
    if (slow)
      pair.interval += 5;
  }
  if (status == 429)
    pair.interval += 5;
  if (status == 200 && body) {
    cJSON *j = net_json(body);
    if (pair.service == HISTORY_SIMKL && !has_write_scope(js_str(j, "scope", ""))) {
      net_json_free(j);
      history_cancel();
      qrcard_close();
      toast(T("Simkl did not grant permission to update history"), 3500, NULL);
      return;
    }
    cJSON *g = make_grant(pair.service, pair.client, j);
    pair.done = g && store_set_node(GRANT, g);
    net_json_free(j);
    if (pair.done && pair.changed)
      pair.changed();
  }
  pair.next = app_now() + pair.interval;
}

static int poll_code(void *ud) {
  if ((uintptr_t)ud != generation)
    return 0;
  if (pair.done)
    return 1;
  if (app_now() >= pair.until) {
    history_cancel();
    qrcard_close();
    toast(T("Code expired. Try again"), 3000, NULL);
    return 0;
  }
  if (pair.busy || app_now() < pair.next)
    return 0;
  char buf[640];
  pair.next = app_now() + pair.interval;
  if (pair.service == HISTORY_SIMKL) {
    snprintf(buf, sizeof buf, "grant_type=urn%%3Aietf%%3Aparams%%3Aoauth%%3Agrant-type%%3Adevice_code"
             "&client_id=%s&device_code=%s", pair.client, pair.code);
    pair.busy = !!simkl_post(pair.client, "/oauth2/token", buf, paired, ud);
  } else {
    snprintf(buf, sizeof buf, "{\"code\":\"%s\",\"client_id\":\"%s\",\"client_secret\":\"%s\"}",
             pair.code, pair.client, pair.secret);
    pair.busy = !!net_post_json(TRAKT_AUTH "/oauth/device/token", buf, paired, ud);
  }
  return 0;
}

static void dismissed(void *ud) {
  if ((uintptr_t)ud == generation)
    history_cancel();
}

static void got_code(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((uintptr_t)ud != generation)
    return;
  int trakt = pair.service == HISTORY_TRAKT;
  cJSON *j = status == 200 && body ? net_json(body) : NULL;
  const char *code = js_str(j, "user_code", "");
  const char *device = js_str(j, "device_code", "");
  if (!valid(code, 32) || !valid(device, sizeof pair.code)) {
    history_cancel();
    toast(T("Could not get a sign-in code"), 3500, NULL);
  } else {
    strcpy(pair.code, device);
    pair.interval = js_num(j, "interval", 5);
    if (pair.interval < 5)
      pair.interval = 5;
    pair.next = app_now() + pair.interval;
    pair.until = app_now() + js_num(j, "expires_in", 600);
    char title[80];
    snprintf(title, sizeof title, "%s — %s", trakt ? "Trakt" : "Simkl", code);
    QrCardOpts card = {0};
    card.title = title;
    card.sub = T("Enter this code to share completed movies and episodes from this profile");
    const char *verify = js_str(j, "verification_url", "");
    const char *auth_base = TRAKT_AUTH "/";
    if (strncmp(verify, auth_base, strlen(auth_base)))
      verify = TRAKT_AUTH "/activate";
    card.url = trakt ? verify : "https://simkl.com/pin/";
    card.check = poll_code;
    card.doneTitle = T("Watch history connected");
    card.doneHold = 1.5f;
    card.onClosing = dismissed;
    card.onClose = dismissed;
    card.ud = ud;
    qrcard_show(&card);
  }
  if (j)
    net_json_free(j);
}

static void switched(const char *from, const char *to);
void history_connect(int service, void (*changed)(void)) {
  store_scope_observe(switched);
  history_cancel();
  if (device_kids_active())
    return;
  if (!registration(service, pair.client, pair.secret)) {
    toast(T("Set up this service in history-apps.json first"), 4000, NULL);
    return;
  }
  pair.service = service;
  pair.changed = changed;
  char buf[640];
  if (service == HISTORY_SIMKL) {
    snprintf(buf, sizeof buf, "client_id=%s&scope=media%%3Awrite", pair.client);
    pair.busy = !!simkl_post(pair.client, "/oauth2/device", buf, got_code, (void *)generation);
  } else {
    snprintf(buf, sizeof buf, "{\"client_id\":\"%s\"}", pair.client);
    pair.busy = !!net_post_json(TRAKT_AUTH "/oauth/device/code", buf, got_code, (void *)generation);
  }
  toast(pair.busy ? T("Requesting sign-in code…") : T("Could not get a sign-in code"), 2500, NULL);
  pair.busy = 0;
}

static void reported(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  cJSON *j = body && status >= 200 && status < 300 ? net_json(body) : NULL;
  const cJSON *added = js_obj(j, "added");
  if (!j || (added && !js_num(added, "movies", 0) && !js_num(added, "episodes", 0)))
    toast(status == 401 ? T("Reconnect watch history in Settings") : T("Could not sync watch history"), 3500, NULL);
  if (j)
    net_json_free(j);
}

static void submit(int service, const cJSON *g, const char *payload) {
  if (device_kids_active())
    return; /* (nor one that waited for a new token while Kids mode was turned on) */
  const char *client = js_str(g, "client", ""), *token = js_str(g, "token", "");
  const char *url = TRAKT "/sync/history";
  char headers[800], simkl[640];
  if (service == HISTORY_TRAKT) {
    snprintf(headers, sizeof headers, "Authorization: Bearer %s\ntrakt-api-version: 2\ntrakt-api-key: %s",
             token, client);
  } else {
    simkl_url(simkl, sizeof simkl, "/sync/history", client);
    url = simkl;
    snprintf(headers, sizeof headers, "Authorization: Bearer %s", token);
  }
  if (!net_post_hdr_t(url, payload, "application/json", headers, 15000, reported, NULL))
    toast(T("Could not sync watch history"), 3500, NULL);
}

typedef struct Pending {
  struct Pending *next;
  cJSON *owner;
  char scope[192]; /* empty while the original profile is active */
  cJSON *fresh; /* the rotated grant, kept until it is saved: the old token is already spent */
  int tries;
  unsigned back, asked; /* times the profile came back; that count when the last write was asked */
  int renewals; /* times the token could not be renewed for a passing reason */
  double again; /* when it is asked for once more; 0: a request is out, or its answer is being saved */
  char payload[8][320];
  int count, service;
} Pending;
static Pending *refreshes;

/* The store knows whether a profile was put aside under its own name or as an entire account. */
static void switched(const char *from, const char *to) {
  history_cancel();
  for (Pending *p = refreshes; p; p = p->next) {
    const cJSON *now = store_node(GRANT);
    if (*p->scope) {
      if (!strcmp(p->scope, to)) {
        p->scope[0] = 0;
        p->back++;
      }
    } else if (from && now && (cJSON_Compare(p->owner, now, 1) || (p->fresh && cJSON_Compare(p->fresh, now, 1))))
      snprintf(p->scope, sizeof p->scope, "%s", from); /* (the new grant, if its file was written before it was read) */
  }
}

static void forget_refresh(Pending *p) {
  for (Pending **link = &refreshes; *link; link = &(*link)->next)
    if (*link == p) {
      *link = p->next;
      break;
    }
  cJSON_Delete(p->fresh);
  cJSON_Delete(p->owner);
  free(p);
}

static void send_queued(Pending *p) {
  for (int i = 0; i < p->count; i++)
    submit(p->service, p->fresh, p->payload[i]);
}

/* The profile came back while its file was being written: the answer is applied to the state in use. */
static void save_active(Pending *p) {
  const cJSON *now = store_node(GRANT);
  if (now && cJSON_Compare(now, p->fresh, 1)) { /* (the file was complete before it was read) */
    send_queued(p);
    return;
  }
  if (!now || !cJSON_Compare(now, p->owner, 1))
    return;
  cJSON *copy = cJSON_Duplicate(p->fresh, 1);
  if (!copy || !store_set_node(GRANT, copy)) {
    cJSON_Delete(copy);
    toast(T("Reconnect watch history in Settings"), 3500, NULL);
    return;
  }
  if (!store_flush())
    toast(T("Could not save watch history credentials"), 3500, NULL);
  send_queued(p);
}

static void refresh_saved(int result, void *ud);
static int ask_write(Pending *p, int delayMs) {
  p->asked = p->back;
  return store_scope_replace_later(p->scope, GRANT, p->owner, p->fresh, delayMs, refresh_saved, p);
}

static void refresh_saved(int result, void *ud) {
  Pending *p = ud;
  if (!*p->scope) /* (the profile became the active one while the answer was out) */
    save_active(p);
  else if (p->asked != p->back) {
    /* The profile came back and was set aside again meanwhile: setting it aside wrote its file again, after or before
       this write. Ask again; a file that already holds the new grant is answered as saved. */
    if (ask_write(p, 0))
      return;
    toast(T("Reconnect watch history in Settings"), 3500, NULL);
  } else if (result == STORE_SCOPE_RETRY) {
    /* The token Trakt sent is the only one now: keep it, with what waits for it, and write again. */
    unsigned wait = 2000u << (p->tries < 5 ? p->tries : 5);
    p->tries++;
    if (ask_write(p, (int)wait))
      return;
    toast(T("Reconnect watch history in Settings"), 3500, NULL);
  } else if (result == STORE_SCOPE_SAVED)
    send_queued(p);
  forget_refresh(p);
}

static void renewed(int status, const unsigned char *body, size_t len, void *ud);
/* 1: asked; 0: the request could not be made; -1: this device no longer has the app the grant belongs to */
static int ask_renewal(Pending *p) {
  char client[128], secret[128], buf[1024];
  const char *refresh = js_str(p->owner, "refresh", "");
  if (!registration(p->service, client, secret) || strcmp(js_str(p->owner, "client", ""), client))
    return -1;
  p->again = 0;
  if (p->service == HISTORY_SIMKL) {
    snprintf(buf, sizeof buf, "grant_type=refresh_token&client_id=%s&refresh_token=%s", client, refresh);
    return !!simkl_post(client, "/oauth2/token", buf, renewed, p);
  }
  snprintf(buf, sizeof buf,
           "{\"refresh_token\":\"%s\",\"client_id\":\"%s\",\"client_secret\":\"%s\","
           "\"grant_type\":\"refresh_token\",\"redirect_uri\":\"urn:ietf:wg:oauth:2.0:oob\"}",
           refresh, client, secret);
  return !!net_post_json(TRAKT_AUTH "/oauth/token", buf, renewed, p);
}
static int owner_active(const Pending *p) {
  return !*p->scope && cJSON_Compare(store_node(GRANT), p->owner, 1);
}
/* No network, or a service that is busy or down: the connection is as good as before, so nothing is said and the titles
   wait. Half a minute, then twice as long each time: 7 more tries in about an hour. 0: that was the last one */
#define RENEW_WAIT_S 30
#define RENEW_TRIES 7
static int renew_later(Pending *p) {
  if (p->renewals >= RENEW_TRIES)
    return 0;
  p->again = app_now() + (RENEW_WAIT_S << p->renewals++);
  return 1;
}
static void renew_failed(Pending *p, const char *why) {
  if (owner_active(p))
    toast(why, 3500, NULL);
  forget_refresh(p);
}
void history_tick(void) {
  if (!refreshes || device_kids_active())
    return; /* (what waits stays: nothing goes out in Kids mode) */
  for (Pending *p = refreshes, *next; p; p = next) {
    next = p->next;
    if (!p->again || app_now() < p->again)
      continue;
    if (!*p->scope && !owner_active(p)) { /* disconnected, or connected again, meanwhile */
      forget_refresh(p);
      continue;
    }
    int asked = ask_renewal(p);
    if (asked < 0)
      renew_failed(p, T("Reconnect watch history in Settings"));
    else if (!asked && !renew_later(p))
      renew_failed(p, T("Could not sync watch history"));
  }
}

static void renewed(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  Pending *p = ud, *known = refreshes;
  while (known && known != p)
    known = known->next;
  if (!known)
    return;
  cJSON *j = status == 200 && body ? net_json(body) : NULL;
  p->fresh = make_grant(p->service, js_str(p->owner, "client", ""), j);
  net_json_free(j);
  if (p->fresh && *p->scope) {
    /* Another profile is in use: the writer thread owns the update and the answer comes back to refresh_saved(). */
    if (ask_write(p, 0))
      return;
    toast(T("Reconnect watch history in Settings"), 3500, NULL);
  } else if (p->fresh)
    save_active(p);
  else if (status == 400 || status == 401) { /* the grant was refused: only a new sign-in helps */
    renew_failed(p, T("Reconnect watch history in Settings"));
    return;
  } else if (renew_later(p))
    return;
  else {
    renew_failed(p, T("Could not sync watch history"));
    return;
  }
  forget_refresh(p);
}

void history_completed(const char *imdb, int series, int season, int episode) {
  int service = device_kids_active() ? HISTORY_OFF : history_service(); /* (never what a child watches) */
  if (!service || !imdb || strncmp(imdb, "tt", 2) || !imdb[2] || strlen(imdb) > 20 ||
      strspn(imdb + 2, "0123456789") != strlen(imdb + 2) || (series && (season < 0 || episode < 1)))
    return;
  char payload[320];
  if (series)
    snprintf(payload, sizeof payload, "{\"shows\":[{\"ids\":{\"imdb\":\"%s\"},"
             "\"seasons\":[{\"number\":%d,\"episodes\":[{\"number\":%d}]}]}]}", imdb, season, episode);
  else
    snprintf(payload, sizeof payload, "{\"movies\":[{\"ids\":{\"imdb\":\"%s\"}}]}", imdb);
  const cJSON *g = store_node(GRANT);
  const char *refresh = js_str(g, "refresh", "");
  if (!valid(refresh, 512) || js_num(g, "expires", 0) > time(NULL) + 60) {
    submit(service, g, payload);
    return;
  }
  for (Pending *p = refreshes; p; p = p->next)
    if (!*p->scope && cJSON_Compare(p->owner, g, 1)) {
      if (p->count < 8)
        strcpy(p->payload[p->count++], payload);
      else
        toast(T("Could not sync watch history"), 3500, NULL);
      return;
    }
  Pending *p = calloc(1, sizeof *p);
  if (!p || !(p->owner = cJSON_Duplicate(g, 1))) {
    free(p);
    toast(T("Could not sync watch history"), 3500, NULL);
    return;
  }
  strcpy(p->payload[p->count++], payload);
  p->service = service;
  store_scope_observe(switched);
  p->next = refreshes;
  refreshes = p;
  int asked = ask_renewal(p);
  if (asked < 0)
    renew_failed(p, T("Reconnect watch history in Settings"));
  else if (!asked)
    renew_later(p);
}
