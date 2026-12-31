/* Run from a fresh temporary working directory. No real account or HTTP requests. */
#include "core/history.h"
#include "core/store.h"
#include "core/net.h"
#include "ui/qrcard.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *grant, *inactive;
static int disconnected;
static StoreScopeDone writeDone;
static void *writeUd;
static cJSON *writeFresh;
static int writeDelay, writes;
static StoreScopeObserver observe;
void store_scope_observe(StoreScopeObserver fn) { observe = fn; }
int store_flush(void) { return 1; }
int store_sign_out(void) {
  return 1;
}
int store_disconnect_scoped_key(const char *k) {
  disconnected++;
  cJSON_Delete(grant);
  grant = NULL;
  return 1;
}
/* The writer thread of the store, answered by hand: the next write fails while failWrites is above 0. */
int store_scope_replace_later(const char *scope, const char *k, const cJSON *old, const cJSON *fresh, int delay,
                              StoreScopeDone done, void *ud) {
  /* (the store answers a file that already holds the new grant as saved) */
  assert(!strcmp(scope, "A") && (cJSON_Compare(old, inactive, 1) || cJSON_Compare(fresh, inactive, 1)) && !writeDone);
  writeDone = done;
  writeUd = ud;
  writeDelay = delay;
  writeFresh = cJSON_Duplicate(fresh, 1);
  writes++;
  return 1;
}
static int failWrites;
static void finish_write(void) {
  StoreScopeDone done = writeDone;
  writeDone = NULL;
  int result = STORE_SCOPE_RETRY;
  if (failWrites)
    failWrites--;
  else {
    cJSON_Delete(inactive);
    inactive = writeFresh;
    writeFresh = NULL;
    result = STORE_SCOPE_SAVED;
  }
  cJSON_Delete(writeFresh);
  writeFresh = NULL;
  done(result, writeUd);
}
static void land_write(void) { /* the writer thread wrote the file; its answer is not delivered yet */
  cJSON_Delete(inactive);
  inactive = writeFresh;
  writeFresh = NULL;
}
static void answer_write(int result) {
  StoreScopeDone done = writeDone;
  writeDone = NULL;
  done(result, writeUd);
}
static NetCb reply;
static void *context;
static QrCardOpts card;
static double now;
static int sent;
static char url[512], data[1024], hdr[800];
static int kids;
int device_kids_active(void) { return kids; }
double app_now(void) { return now; }
const char *update_current(void) { return "1.2.3"; }
const char *T(const char *s) { return s; }
static char toasted[128];
void toast(const char *s, int ms, const char *k) {
  snprintf(toasted, sizeof toasted, "%s", s);
}
void qrcard_show(const QrCardOpts *o) { card = *o; }
void qrcard_close(void) {}
const char *store_data_dir(void) { return "."; }
cJSON *store_node(const char *k) { return grant; }
void store_remove(const char *k) { cJSON_Delete(grant); grant = NULL; }
int store_set_node(const char *k, cJSON *j) { store_remove(k); grant = j; return 1; }
cJSON *net_json(const unsigned char *s) { return cJSON_Parse((const char *)s); }
void net_json_free(cJSON *j) { cJSON_Delete(j); }
unsigned net_post_hdr_t(const char *u, const char *b, const char *type, const char *h, int t, NetCb cb, void *ud) {
  snprintf(url, sizeof url, "%s", u);
  snprintf(data, sizeof data, "%s", b);
  snprintf(hdr, sizeof hdr, "%s", h);
  reply = cb;
  context = ud;
  return ++sent;
}
unsigned net_get_timeout(const char *u, int t, NetCb cb, void *ud) {
  return net_post_hdr_t(u, "", "", "", t, cb, ud);
}
unsigned net_post_json(const char *u, const char *b, NetCb cb, void *ud) {
  return net_post_hdr_t(u, b, "", "", 0, cb, ud);
}
static void answer(const char *json) { reply(200, (const unsigned char *)json, strlen(json), context); }

int main(void) {
  /* no registration on the device: Simkl through the build's own app, Trakt not at all */
  assert(history_registered(HISTORY_SIMKL) && !history_registered(HISTORY_TRAKT));
  history_connect(HISTORY_SIMKL, NULL);
  assert(sent == 1 && strstr(url, "/oauth2/device?client_id=builtin&"));
  answer("{}");
  history_cancel();
  sent = 0;
  FILE *f = fopen("history-apps.json", "wx");
  assert(f);
  fputs("{\"trakt_client_id\":\"test\",\"trakt_client_secret\":\"fake\",\"simkl_client_id\":\"sim\"}", f);
  fclose(f);
  assert(history_registered(HISTORY_TRAKT));
  history_completed("tt123", 0, 0, 0);
  assert(!sent);
  for (int service = HISTORY_TRAKT; service <= HISTORY_SIMKL; service++) {
    history_connect(service, NULL);
    assert(strstr(url, service == HISTORY_TRAKT ? "https://auth.trakt.tv/oauth/device/code" :
                  "/oauth2/device?client_id=sim&app-name=stremio-origin&app-version=1.2.3"));
    answer("{\"user_code\":\"ABC\",\"device_code\":\"xyz\"}");
    now += 6;
    assert(!card.check(card.ud));
    assert(strstr(url, service == HISTORY_TRAKT ? "https://auth.trakt.tv/oauth/device/token" :
                  "/oauth2/token?client_id=sim&app-name=stremio-origin&app-version=1.2.3"));
    answer("{\"access_token\":\"mock\",\"scope\":\"media:write\"}");
    assert(card.check(card.ud));
    card.onClose(card.ud);
    assert(history_service() == service);
    int before = sent;
    kids = 1; /* Kids mode: nothing a child watches is sent */
    history_completed("tt123", 0, 0, 0);
    history_connect(service, NULL);
    kids = 0;
    history_completed("unmapped", 0, 0, 0);
    history_completed("tt123", 1, 1, 0);
    assert(sent == before);
    history_completed("tt123", 0, 0, 0);
    assert(strstr(hdr, "Bearer mock"));
    if (service == HISTORY_TRAKT)
      assert(strstr(hdr, "trakt-api-key: test"));
    else
      assert(strstr(url, "/sync/history?client_id=sim&app-name=stremio-origin&app-version=1.2.3"));
    assert(strstr(url, "/sync/history") && strstr(data, "movies") && strstr(data, "tt123"));
    history_completed("tt456", 1, 2, 3);
    cJSON *payload = cJSON_Parse(data);
    assert(payload && strstr(data, "\"number\":2") && strstr(data, "\"number\":3"));
    cJSON_Delete(payload);
    history_disconnect();
    assert(!history_service());
  }
  history_connect(HISTORY_SIMKL, NULL);
  answer("{\"user_code\":\"ABC\",\"device_code\":\"xyz\"}");
  now += 6;
  assert(!card.check(card.ud));
  card.onClosing(card.ud);
  answer("{\"access_token\":\"late\",\"scope\":\"media:write\"}");
  assert(!history_service());
  assert(disconnected == 2);
  history_connect(HISTORY_SIMKL, NULL);
  answer("{\"user_code\":\"ABC\",\"device_code\":\"xyz\"}");
  now += 6;
  assert(!card.check(card.ud));
  reply(400, (const unsigned char *)"{\"error\":\"expired_token\"}", 27, context);
  assert(!strcmp(toasted, "Code expired. Try again"));
  history_connect(HISTORY_SIMKL, NULL);
  answer("{\"user_code\":\"ABC\",\"device_code\":\"xyz\"}");
  now += 6;
  assert(!card.check(card.ud));
  reply(401, (const unsigned char *)"{\"error\":\"invalid_client\"}", 28, context);
  assert(strstr(toasted, "app registration"));
  int terminal[] = {404, 409, 410, 418};
  for (int i = 0; i < 4; i++) {
    history_connect(HISTORY_TRAKT, NULL);
    answer("{\"user_code\":\"ABC\",\"device_code\":\"xyz\"}");
    now += 6;
    assert(!card.check(card.ud));
    reply(terminal[i], NULL, 0, context);
    int before = sent;
    now += 6;
    assert(!card.check(card.ud) && sent == before);
  }
  grant = cJSON_Parse("{\"service\":\"trakt\",\"client\":\"test\",\"token\":\"old\",\"refresh\":\"rotate\",\"expires\":1}");
  int before = sent;
  history_completed("tt001", 0, 0, 0);
  history_completed("tt002", 0, 0, 0);
  assert(sent == before + 1 && !strcmp(url, "https://auth.trakt.tv/oauth/token"));
  observe("A", "B");
  inactive = grant;
  grant = NULL;
  answer("{\"access_token\":\"new\",\"refresh_token\":\"rotated\"}");
  assert(!grant && writeDone && writes == 1 && sent == before + 1);
  failWrites = 1; /* the first write of the rotated token fails */
  finish_write();
  assert(writeDone && writes == 2 && writeDelay > 0 && sent == before + 1);
  assert(
      !strcmp(cJSON_GetObjectItem(inactive, "refresh")->valuestring, "rotate")); /* (still the spent one in the file) */
  finish_write(); /* the same token, written again: no second exchange, the queued completions go out */
  assert(!writeDone && !grant && sent == before + 3 && strstr(hdr, "Bearer new"));
  assert(!strcmp(cJSON_GetObjectItem(inactive, "refresh")->valuestring, "rotated"));
  cJSON_Delete(inactive);
  inactive = NULL;
  /* A back and away again while the retried write is out: setting A aside writes its file again with the spent grant
     after the new one landed, so the answer no longer tells what the file holds and the write is asked again. */
  grant = cJSON_Parse("{\"service\":\"trakt\",\"client\":\"test\",\"token\":\"old\",\"refresh\":\"rotate\",\"expires\":1}");
  before = sent;
  history_completed("tt004", 0, 0, 0);
  observe("A", "B");
  inactive = grant;
  grant = NULL;
  answer("{\"access_token\":\"new\",\"refresh_token\":\"rotated\"}");
  failWrites = 1;
  finish_write();
  assert(writeDone && writes == 4 && writeDelay > 0);
  observe("B", "A");
  grant = cJSON_Duplicate(inactive, 1); /* A's file is read back: still the spent grant */
  land_write(); /* the delayed write runs while A is in use */
  observe("A", "B");
  cJSON_Delete(inactive);
  inactive = grant; /* A set aside again: its file is written from the state */
  grant = NULL;
  answer_write(STORE_SCOPE_SAVED);
  assert(writeDone && writes == 5 && writeDelay == 0 && sent == before + 1);
  finish_write();
  assert(!writeDone && sent == before + 2 && strstr(hdr, "Bearer new") && strstr(data, "tt004"));
  assert(!strcmp(cJSON_GetObjectItem(inactive, "refresh")->valuestring, "rotated"));
  /* A back and away again after the new grant was read back with it: it goes on with A, and the completion is sent */
  cJSON_Delete(inactive);
  grant = cJSON_Parse("{\"service\":\"trakt\",\"client\":\"test\",\"token\":\"old\",\"refresh\":\"rotate\",\"expires\":1}");
  before = sent;
  history_completed("tt005", 0, 0, 0);
  observe("A", "B");
  inactive = grant;
  grant = NULL;
  answer("{\"access_token\":\"new\",\"refresh_token\":\"rotated\"}");
  land_write();
  observe("B", "A");
  grant = cJSON_Duplicate(inactive, 1);
  observe("A", "B");
  cJSON_Delete(grant);
  grant = NULL;
  answer_write(STORE_SCOPE_SAVED);
  assert(writeDone && writes == 7);
  finish_write();
  assert(!writeDone && sent == before + 2 && strstr(data, "tt005"));
  cJSON_Delete(inactive);
  inactive = NULL;
  grant = cJSON_Parse("{\"service\":\"simkl\",\"client\":\"sim\",\"token\":\"old\",\"refresh\":\"first\",\"expires\":1}");
  history_completed("tt002", 0, 0, 0);
  assert(strstr(url, "/oauth2/token?client_id=sim"));
  before = sent;
  kids = 1; /* (turned on while the new token was on its way: the title that waited is not sent) */
  answer("{\"access_token\":\"old\",\"refresh_token\":\"first\",\"expires_in\":-600}");
  kids = 0;
  assert(sent == before);
  cJSON_Delete(grant);
  grant = cJSON_Parse("{\"service\":\"simkl\",\"client\":\"sim\",\"token\":\"old\",\"refresh\":\"first\",\"expires\":1}");
  history_completed("tt003", 0, 0, 0);
  assert(strstr(url, "/oauth2/token?client_id=sim") && strstr(data, "grant_type=refresh_token"));
  answer("{\"access_token\":\"updated\",\"refresh_token\":\"second\",\"expires_in\":600}");
  assert(strstr(hdr, "Bearer updated") && strstr(data, "tt003"));
  history_disconnect();
  /* the token is due and the service cannot be reached, or is busy: nothing is said, and what waits goes out with the
     first answer, once */
  const char *due =
      "{\"service\":\"trakt\",\"client\":\"test\",\"token\":\"old\",\"refresh\":\"rotate\",\"expires\":1}";
  int passing[] = { 0, 429, 502, 503, 200 /* (a hotspot's own page) */ };
  for (int i = 0; i < 5; i++) {
    grant = cJSON_Parse(due);
    toasted[0] = 0;
    before = sent;
    history_completed("tt010", 0, 0, 0);
    reply(passing[i], (const unsigned char *)"<html>", 6, context);
    history_tick();
    assert(!toasted[0] && grant && sent == before + 1);
    history_completed("tt011", 0, 0, 0); /* (waits with the first one) */
    assert(sent == before + 1);
    now += 31;
    history_tick();
    history_tick();
    assert(sent == before + 2 && !strcmp(url, "https://auth.trakt.tv/oauth/token"));
    reply(503, NULL, 0, context);
    now += 31; /* (the second wait is longer) */
    history_tick();
    assert(sent == before + 2);
    now += 31;
    kids = 1;
    history_tick();
    assert(sent == before + 2);
    kids = 0;
    history_tick();
    assert(sent == before + 3);
    answer("{\"access_token\":\"new\",\"refresh_token\":\"rotated\",\"expires_in\":9999}");
    assert(sent == before + 5 && strstr(data, "tt011") && strstr(hdr, "Bearer new") && !toasted[0]);
    now += 100000;
    history_tick();
    assert(sent == before + 5);
    history_disconnect();
  }
  /* a grant that is refused, at once or after a fault */
  int refused[] = { 400, 401 };
  for (int i = 0; i < 2; i++) {
    grant = cJSON_Parse(due);
    before = sent;
    history_completed("tt012", 0, 0, 0);
    if (i) {
      reply(0, NULL, 0, context);
      now += 31;
      history_tick();
    }
    toasted[0] = 0;
    reply(refused[i], (const unsigned char *)"{}", 2, context);
    assert(!strcmp(toasted, "Reconnect watch history in Settings"));
    now += 100000;
    history_tick();
    assert(sent == before + 1 + i);
    history_disconnect();
  }
  /* a service that stays down is not asked for ever */
  grant = cJSON_Parse(due);
  before = sent;
  toasted[0] = 0;
  history_completed("tt013", 0, 0, 0);
  double began = now;
  for (int seen = before; now < began + 86400; now += 10) {
    if (sent != seen) {
      seen = sent;
      assert(!toasted[0]);
      reply(503, NULL, 0, context);
    }
    history_tick();
  }
  assert(sent == before + 8 && !strcmp(toasted, "Could not sync watch history") && grant);
  /* disconnected while it waits: over */
  history_completed("tt014", 0, 0, 0);
  reply(0, NULL, 0, context);
  before = sent;
  history_disconnect();
  now += 31;
  history_tick();
  assert(sent == before);
  /* another profile comes into use while it waits: the token is renewed for the one that is away */
  grant = cJSON_Parse(due);
  history_completed("tt015", 0, 0, 0);
  reply(0, NULL, 0, context);
  observe("A", "B");
  inactive = grant;
  grant = NULL;
  before = sent;
  now += 31;
  history_tick();
  assert(sent == before + 1);
  answer("{\"access_token\":\"new\",\"refresh_token\":\"rotated\"}");
  finish_write();
  assert(sent == before + 2 && strstr(data, "tt015"));
  assert(!strcmp(cJSON_GetObjectItem(inactive, "refresh")->valuestring, "rotated"));
  cJSON_Delete(inactive);
  inactive = NULL;
  remove("history-apps.json");
  puts("history tests passed");
}
