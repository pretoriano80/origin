#include "core/wetrakr.h"
#include "core/net.h"
#include "core/store.h"
#include "core/debuglog.h"
#include "core/json.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/update.h"
#include "core/stremio.h"
#include "core/nuvio.h"
#include "core/stall.h"
#include "core/wetrakr_history_worker.h"
#include "core/wetrakr_history_transfer.h"
#include "core/wetrakr_history_manifest.h"
#include "core/wetrakr_history_resolver.h"
#include "core/wetrakr_outbox.h"
#include "core/wetrakr_outbox_store.h"
#include "core/wetrakr_request_id.h"
#include "core/wetrakr_progress.h"
#include "core/wetrakr_places.h"
#include "core/wetrakr_sync_state.h"
/* SHA256 (from third_party/crypto/sha256.h): declared here instead of including
 * the header so that tests which #include wetrakr.c directly don't need the
 * crypto include path. */
typedef struct { unsigned char data[64]; unsigned int datalen; unsigned long long bitlen; unsigned int state[8]; } SHA256_CTX;
#define SHA256_BLOCK_SIZE 32
void sha256_init(SHA256_CTX *ctx);
void sha256_update(SHA256_CTX *ctx, const unsigned char data[], size_t len);
void sha256_final(SHA256_CTX *ctx, unsigned char hash[]);
#include "screens/player.h"
#include "ui/qrcard.h"
#include "sbkeys.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

#define WETRAKR_API "https://api.wetrakr.com"

static unsigned long long wetrakr_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (unsigned long long)ts.tv_sec * 1000ULL +
         (unsigned long long)ts.tv_nsec / 1000000ULL;
}

static unsigned long long wetrakr_tick_deadline(void) {
  return wetrakr_now_ms() + WETRAKR_TICK_BUDGET_MS;
}

static int wetrakr_tick_expired(unsigned long long deadline) {
  return wetrakr_now_ms() >= deadline;
}
#define WETRAKR_VERIFY "https://wetrakr.com/activate"
#define WETRAKR_TOKEN_MAX 2048

static char clientId[160], authPath[1200];
static char accessToken[WETRAKR_TOKEN_MAX], refreshToken[WETRAKR_TOKEN_MAX];
static time_t expiresAt;
static char deviceCode[512], userCode[64];
static time_t deviceExpires, nextPoll;
static int pollInterval = 5, deviceRequest, pollRequest, authDone, authFailed, initialized;
static unsigned authGeneration, tokenGeneration;
static int refreshRequest, persistPending;
static time_t refreshRetryAt, persistRetryAt;

#define WETRAKR_SCROBBLE_DELAY 60
#define WETRAKR_SCROBBLE_LATE_START 80.0
#define WETRAKR_SCROBBLE_COMPLETE 90.0
static struct {
  int pending, live, pausedBeforeStart;
  time_t due;
  char key[1024];
  WetrakrMedia media;
  char imdb[32], title[512];
  double progress, duration;
  uint64_t playbackId;
} scrobble;
static uint64_t lastCompletedPlaybackId;
static char lastCompletedKey[1024];
static char lateStartKey[1024];
static double lateStartProgress;

/* Planning sync is staged: both remote lists are fetched completely before any local
 * library changes are made. A failed/truncated page therefore cannot produce a partial import. */
#define WETRAKR_SYNC_MAX_PAGES 500
#define WETRAKR_SYNC_PAGE_SIZE 100
#define WETRAKR_SYNC_MAX_ITEMS 50000
typedef struct {
  int active, target, page, pageCount;
  int progressOnly;
  unsigned generation, accountGeneration;
  cJSON *movies, *shows, *playingMovies, *playingEpisodes;
  cJSON *droppedMovies, *droppedShows;
  size_t movieCount, showCount, playingMovieCount, playingEpisodeCount;
  size_t droppedMovieCount, droppedShowCount;
  int importing, importWaiting, importTarget, importIndex;
  unsigned importRequestToken;
  size_t imported, alreadyPresent, unresolved;
  size_t exportCandidates, exportQueued, exportSkipped, exportRejected;
  size_t exportSkippedOriginProgress, exportSkippedPlanning, exportSkippedNowPlaying;
  cJSON *exportEntries, *exportQueuedEntries, *exportMovies, *exportShows;
  int exportResolving, exportWaiting, exporting, exportIndex;
  unsigned exportRequestToken;
  int progressImporting, progressWaiting, progressTarget, progressIndex;
  unsigned progressRequestToken;
  const cJSON *progressPendingRow, *progressMeta;
  char progressPendingOriginId[128];
  int progressMetaReady, progressMetaFailed;
  cJSON *progressBatch, *progressUpload;
  cJSON *progressUploadMovies, *progressUploadShows, *progressExportWalk;
  char progressExportNext[256]; /* the title progressExportWalk is at: a sync may put another copy in its place */
  int progressExportScanning, progressUploadWaiting, progressUploadDeferred;
  size_t progressUploadCount, progressUploadSent, progressImported, progressSkipped, progressUploadRejected;
  int progressMetaWarmCount;
  /* Playing items found remotely but missing from the local library. Queued here
   * during progress import so they can be added to the library before their
   * resume position is applied (fresh Origin accounts). */
  cJSON *progressMissingItems;
  int progressMissingActive, progressMissingWaiting, progressMissingIndex;
  unsigned progressMissingRequestToken;
  int progressMissingDone;
  time_t progressUnknownSince;
  cJSON *progressCut; /* the request for what left Continue Watching here (wetrakr_places.h) */
  int progressCuts;
} WetrakrPlanningSync;
static WetrakrPlanningSync planningSync;
static cJSON *trackingStatusCache;
static char trackingStatusScope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
static unsigned trackingStatusAccountGeneration, trackingStatusTokenGeneration;
static unsigned planningSyncGeneration, planningImportToken;
static int history_origin_identity(char *out, size_t cap);
static time_t planningSyncNextAt;
static time_t planningSyncRequestedAt; /* debounced local library/account/progress change */
static time_t planningSyncProgressRetryAt;
static int planningSyncFullRequested, planningSyncProgressOnlyRequested;
static time_t historySyncNextAt;
static time_t historySyncRequestedAt;
static int historyWorkerRunning;
static unsigned historyApplyMetaToken;
static void history_apply_tick(time_t now);
static cJSON *progress_meta_ids(const cJSON *meta);
static int progress_local_episode(const cJSON *meta, const char *origin_id, const char *video_id, int *season,
                                  int *episode);
static void cw_places_read(void);
static void planning_progress_tick(void);
static void planning_progress_import_missing_tick(void);
static void planning_progress_export_tick(void);
static int outboxRequest;
static time_t outboxRetryAt;
static unsigned outboxRetryDelay = 5;
static char outboxInFlightKey[WETRAKR_OUTBOX_KEY_CAP];
static char outboxInFlightOrigin[256];
static WetrakrOutbox *outboxState;
static char outboxPath[1200];
static char *outboxSavingSnapshot, *outboxQueuedSnapshot, *outboxDurableSnapshot;
static int outboxStoreRunning, outboxDurable, outboxLoadFailed, outboxScopeReady;
static char activeOutboxScope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
static char activeOutboxOrigin[256];
static time_t outboxStoreRetryAt;
static unsigned outboxInFlightTokenGeneration, outboxInFlightAccountGeneration;
static void wetrakr_outbox_tick(time_t now);
static WetrakrOutbox *outbox_load(void);
static int outbox_ensure_path(const char *origin);
static int outbox_save_async(void);

static struct {
  int active, exportWaiting, ackWaiting, metaWaiting, metaFailed;
  int noMeta; /* shows whose episode list no addon gave */
  time_t unknownSince; /* waiting for the account's own list before a title is added */
  unsigned accountGeneration, tokenGeneration, metaToken;
  time_t metaRequestedAt;
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
  WetrakrHistoryManifestCursor cursor, nextCursor;
  cJSON *batch, *metaVideos;
  Item metaItem; /* the title metaVideos is of */
  int pageDone;
  int full; /* every title is gone through, not only what the Journal brought */
  int waitLibrary; /* titles left for later: the account's list could not be read, or the library not matched */
  int pagesDone; /* all applied: the library is on its way to the disk, then the queue is acknowledged */
  unsigned long long save;
  unsigned pages, titles;
  unsigned long long startedMs, nextMs;
  size_t queueCount;
  char seriesOriginId[128];
  time_t retryAt;
} historyApply;
/* Every title is gone through again once a week (another copy of the library may have replaced this one), a day later
 * when shows were without an episode list; in between, only what changed at WeTrakr. */
#define WETRAKR_FULL_S (7 * 86400)
#define WETRAKR_FULL_SOON_S 86400
#define WETRAKR_FULL_KEY "wetrakrHistoryFull6" /* (6: once more, for places left in what was finished elsewhere) */
/* Between two pages while the remote is in use: a page is a show's whole episode list. */
#define WETRAKR_PAGE_GAP_MS 120
#define WETRAKR_LIBRARY_WAIT_S 90

/* A title is only added once the account's list was read: one saved on another device would be written over. 1: go on;
 * 0: asked for, look again later; -1: no answer in a good while, this pass goes on without the missing titles. */
static int library_known(time_t now, time_t *since) {
  if (sb_library_known()) { *since = 0; return 1; }
  if (!*since) *since = now;
  sb_sync_soon(0);
  return now >= *since && now - *since < WETRAKR_LIBRARY_WAIT_S ? 0 : -1;
}

static int planning_sync_current(void) {
  return planningSync.active && planningSync.accountGeneration == sb_account_generation();
}

static void planning_log_origin_identity(const char *event) {
  const char *origin = acct_is_nuvio() ? "nuvio" : "stremio";
  const char *identity = sb_user_id();
  SB_DEBUG_LOG("[wetrakr-sync] %s origin=%s identity=%s\n", event ? event : "Origin identity",
               origin, identity && *identity ? identity : "(unavailable)");
}

static void headers(char *out, size_t cap, const char *bearer) {
  snprintf(out, cap,
           "Accept: application/json\nContent-Type: application/json\nwetrakr-api-key: %s\nwetrakr-api-version: 1%s%s",
           clientId, bearer && *bearer ? "\nAuthorization: Bearer " : "", bearer && *bearer ? bearer : "");
}
static int safe_token(const char *s) {
  if (!s || !*s || strlen(s) >= WETRAKR_TOKEN_MAX) return 0;
  for (; *s; s++) if ((unsigned char)*s < 0x21 || (unsigned char)*s > 0x7e) return 0;
  return 1;
}
static int safe_user_code(const char *s) {
  if (!s || !*s || strlen(s) >= sizeof userCode) return 0;
  for (; *s; s++)
    if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-')) return 0;
  return 1;
}
static int save_auth(void) {
  cJSON *j = cJSON_CreateObject();
  if (!j) return 0;
  cJSON_AddStringToObject(j, "access_token", accessToken);
  cJSON_AddStringToObject(j, "refresh_token", refreshToken);
  cJSON_AddNumberToObject(j, "expires_at", (double)expiresAt);
  char *raw = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (!raw) return 0;
  char tmp[1300];
  snprintf(tmp, sizeof tmp, "%s.tmp", authPath);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  int ok = 0;
  if (fd >= 0) {
    fchmod(fd, 0600);
    size_t n = strlen(raw), at = 0;
    while (at < n) {
      ssize_t w = write(fd, raw + at, n - at);
      if (w <= 0) break;
      at += (size_t)w;
    }
    if (at == n && fsync(fd) == 0) ok = 1;
    close(fd);
    if (ok && rename(tmp, authPath) != 0) ok = 0;
    if (ok) chmod(authPath, 0600);
  }
  if (!ok) unlink(tmp);
  memset(raw, 0, strlen(raw));
  free(raw);
  return ok;
}
static void load_auth(void) {
  FILE *f = fopen(authPath, "rb");
  if (!f) return;
  char raw[WETRAKR_TOKEN_MAX * 2 + 512];
  size_t n = fread(raw, 1, sizeof raw - 1, f);
  fclose(f);
  raw[n] = 0;
  cJSON *j = cJSON_Parse(raw);
  if (j) {
    const char *a = js_str(j, "access_token", ""), *r = js_str(j, "refresh_token", "");
    if (safe_token(a) && safe_token(r)) {
      snprintf(accessToken, sizeof accessToken, "%s", a);
      snprintf(refreshToken, sizeof refreshToken, "%s", r);
      expiresAt = (time_t)js_num(j, "expires_at", 0);
    }
    cJSON_Delete(j);
  }
  memset(raw, 0, sizeof raw);
}
static void clear_auth(void) {
  tokenGeneration++;
  cJSON_Delete(trackingStatusCache);
  trackingStatusCache = NULL;
  trackingStatusScope[0] = 0;
  outboxScopeReady = 0;
  activeOutboxScope[0] = activeOutboxOrigin[0] = 0;
  if (outboxState) { wetrakr_outbox_free(outboxState); outboxState = NULL; }
  outboxLoadFailed = 0;
  free(outboxSavingSnapshot); outboxSavingSnapshot = NULL;
  free(outboxQueuedSnapshot); outboxQueuedSnapshot = NULL;
  free(outboxDurableSnapshot); outboxDurableSnapshot = NULL;
  outboxDurable = 0; outboxStoreRunning = 0;
  outboxPath[0] = 0;
  planningSyncGeneration++;
  cJSON_Delete(planningSync.movies);
  cJSON_Delete(planningSync.shows);
  cJSON_Delete(planningSync.playingMovies);
  cJSON_Delete(planningSync.playingEpisodes);
  cJSON_Delete(planningSync.droppedMovies);
  cJSON_Delete(planningSync.droppedShows);
  cJSON_Delete(planningSync.exportEntries);
  cJSON_Delete(planningSync.exportQueuedEntries);
  cJSON_Delete(planningSync.exportMovies);
  cJSON_Delete(planningSync.exportShows);
  cJSON_Delete(planningSync.progressBatch);
  cJSON_Delete(planningSync.progressUpload);
  cJSON_Delete(planningSync.progressUploadMovies);
  cJSON_Delete(planningSync.progressUploadShows);
  cJSON_Delete(planningSync.progressMissingItems);
  cJSON_Delete(planningSync.progressCut);
  store_remove("wetrakrPlaces");
  store_remove("cwOther");
  memset(&planningSync, 0, sizeof planningSync);
  planningSyncNextAt = 0;
  planningSyncRequestedAt = 0;
  planningSyncProgressRetryAt = 0;
  planningSyncFullRequested = planningSyncProgressOnlyRequested = 0;
  historySyncNextAt = 0;
  historySyncRequestedAt = 0;
  refreshRequest = 0;
  persistPending = 0;
  persistRetryAt = 0;
  refreshRetryAt = 0;
  memset(accessToken, 0, sizeof accessToken);
  memset(refreshToken, 0, sizeof refreshToken);
  expiresAt = 0;
  unlink(authPath);
  char tmp[1300];
  snprintf(tmp, sizeof tmp, "%s.tmp", authPath);
  unlink(tmp);
}
int wetrakr_configured(void) { return clientId[0] != 0; }
int wetrakr_connected(void) { return accessToken[0] && refreshToken[0]; }

static void auth_card_closed(void *ud) {
  (void)ud;
  authGeneration++;
  deviceCode[0] = userCode[0] = 0;
  deviceExpires = nextPoll = 0;
  pollRequest = 0;
  authDone = authFailed = 0;
}
static int auth_card_check(void *ud);
static void poll_answer(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != authGeneration || !deviceCode[0]) return;
  pollRequest = 0;
  if (status >= 200 && status < 300) {
    cJSON *j = net_json(body);
    const char *a = js_str(j, "access_token", "");
    const char *r = js_str(j, "new_refresh_token", "");
    if (!r[0]) r = js_str(j, "refresh_token", "");
    double seconds = js_num(j, "expires_in", 7 * 24 * 60 * 60);
    int valid = safe_token(a) && safe_token(r) && seconds > 0 && seconds <= 365.0 * 24 * 60 * 60;
    if (valid) {
      snprintf(accessToken, sizeof accessToken, "%s", a);
      snprintf(refreshToken, sizeof refreshToken, "%s", r);
      expiresAt = time(NULL) + (time_t)seconds;
      tokenGeneration++;
      outboxScopeReady = 0;
      activeOutboxScope[0] = activeOutboxOrigin[0] = 0;
      historySyncNextAt = 0;
      historySyncRequestedAt = 0;
      if (save_auth()) authDone = 1;
      else {
        clear_auth(); authFailed = 1;
        toast(T("WeTrakr credentials could not be saved"), 3500, NULL);
        qrcard_close();
      }
    } else {
      authFailed = 1;
      toast(T("WeTrakr returned an invalid authorization response"), 3500, NULL);
      qrcard_close();
    }
    net_json_free(j);
    return;
  }
  if (status == 400) { /* authorization_pending is the normal polling response */
    cJSON *j = net_json(body);
    const cJSON *err = j ? cJSON_GetObjectItemCaseSensitive(j, "error") : NULL;
    const char *e = cJSON_IsString(err) ? err->valuestring :
                    cJSON_IsObject(err) ? js_str(err, "code", "") : "";
    int pending = !strcmp(e, "authorization_pending") || !strcmp(e, "slow_down");
    if (!strcmp(e, "slow_down")) pollInterval = pollInterval > 3595 ? 3600 : pollInterval + 5;
    net_json_free(j);
    if (pending) return;
  }
  if (status == 429) { pollInterval = pollInterval > 3595 ? 3600 : pollInterval + 5; return; }
  authFailed = 1;
  toast(status == 418 ? T("WeTrakr authorization was denied")
                      : (status == 404 || status == 409 || status == 410)
                            ? T("WeTrakr authorization code expired")
                            : T("WeTrakr authorization failed"), 3500, NULL);
  qrcard_close();
}
static int auth_card_check(void *ud) {
  (void)ud;
  if (authDone) return 1;
  if (authFailed) return 0;
  time_t now = time(NULL);
  if (deviceExpires && now >= deviceExpires) {
    authFailed = 1;
    toast(T("WeTrakr authorization code expired"), 3000, NULL);
    qrcard_close();
    return 0;
  }
  if (deviceCode[0] && !pollRequest && now >= nextPoll) {
    cJSON *j = cJSON_CreateObject();
    if (!j) return 0;
    cJSON_AddStringToObject(j, "code", deviceCode);
    cJSON_AddStringToObject(j, "client_id", clientId);
    char *body = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!body) return 0;
    char h[512];
    headers(h, sizeof h, NULL);
    pollRequest = 1;
    nextPoll = now + pollInterval;
    unsigned id = net_post_hdr_t(WETRAKR_API "/oauth/device/token", body, "application/json", h, 15000,
                                 poll_answer, (void *)(uintptr_t)authGeneration);
    if (!id) pollRequest = 0;
    free(body);
  }
  return 0;
}
static void device_answer(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != authGeneration) return;
  deviceRequest = 0;
  if (status < 200 || status >= 300) {
    toast(status == 401 || status == 403 ? T("WeTrakr rejected the application Client ID")
                                        : T("Could not start WeTrakr authorization"), 3500, NULL);
    return;
  }
  cJSON *j = net_json(body);
  const char *dc = js_str(j, "device_code", "");
  const char *uc = js_str(j, "user_code", "");
  const char *vu = js_str(j, "verification_url", WETRAKR_VERIFY);
  size_t dcl = strlen(dc);
  size_t vul = strlen(vu);
  int hostMain = vul >= 19 && !strncmp(vu, "https://wetrakr.com", 19) &&
                 (vu[19] == 0 || vu[19] == '/' || vu[19] == '?' || vu[19] == '#');
  int hostWww = vul >= 23 && !strncmp(vu, "https://www.wetrakr.com", 23) &&
                (vu[23] == 0 || vu[23] == '/' || vu[23] == '?' || vu[23] == '#');
  int validVerify = hostMain || hostWww;
  double seconds = js_num(j, "expires_in", 600);
  double interval = js_num(j, "interval", 5);
  int ok = safe_token(dc) && dcl < sizeof deviceCode && safe_user_code(uc) && seconds > 0 &&
           seconds <= 3600 && interval >= 1 && interval <= 3600 && validVerify;
  if (ok) {
    snprintf(deviceCode, sizeof deviceCode, "%s", dc);
    snprintf(userCode, sizeof userCode, "%s", uc);
    deviceExpires = time(NULL) + (time_t)seconds;
    pollInterval = (int)interval;
    nextPoll = time(NULL) + pollInterval;
    authGeneration++;
    char url[512], sub[400];
    snprintf(url, sizeof url, "%s?code=%s", WETRAKR_VERIFY, userCode);
    snprintf(sub, sizeof sub, "%s\n\n%s: %s", T("Scan the code or open the page on your phone."), T("Enter this code"), userCode);
    QrCardOpts o;
    memset(&o, 0, sizeof o);
    o.title = T("Connect WeTrakr");
    o.sub = sub;
    o.url = url;
    o.check = auth_card_check;
    o.doneTitle = T("WeTrakr connected");
    o.doneSub = T("Playback tracking can now be enabled");
    o.doneHold = 1.8f;
    o.onClose = auth_card_closed;
    qrcard_show(&o);
  } else {
    toast(T("WeTrakr returned an invalid device authorization response"), 3500, NULL);
  }
  net_json_free(j);
}
static void refresh_answer(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  unsigned generation = (unsigned)(uintptr_t)ud;
  if (generation != tokenGeneration) return;
  refreshRequest = 0;
  if (status >= 200 && status < 300) {
    cJSON *j = net_json(body);
    const char *a = js_str(j, "access_token", "");
    const char *r = js_str(j, "new_refresh_token", "");
    if (!r[0]) r = js_str(j, "refresh_token", "");
    int rotated = r[0] != 0;
    if (!rotated) r = refreshToken; /* some responses rotate only when a new value is supplied */
    double seconds = js_num(j, "expires_in", 7 * 24 * 60 * 60);
    if (safe_token(a) && safe_token(r) && seconds > 0 && seconds <= 365.0 * 24 * 60 * 60) {
      char newAccess[WETRAKR_TOKEN_MAX], newRefresh[WETRAKR_TOKEN_MAX];
      snprintf(newAccess, sizeof newAccess, "%s", a);
      snprintf(newRefresh, sizeof newRefresh, "%s", r);
      snprintf(accessToken, sizeof accessToken, "%s", newAccess);
      if (rotated) snprintf(refreshToken, sizeof refreshToken, "%s", newRefresh);
      expiresAt = time(NULL) + (time_t)seconds;
      refreshRetryAt = 0;
      persistPending = !save_auth();
      persistRetryAt = persistPending ? time(NULL) + 60 : 0;
      if (persistPending)
        fprintf(stderr, "[wetrakr] refreshed credentials could not be saved; retrying persistence\n");
      memset(newAccess, 0, sizeof newAccess);
      memset(newRefresh, 0, sizeof newRefresh);
    } else {
      clear_auth();
      fprintf(stderr, "[wetrakr] invalid refresh response; authorization cleared\n");
    }
    net_json_free(j);
    return;
  }
  if (status == 400 || status == 401) {
    clear_auth();
    fprintf(stderr, "[wetrakr] refresh token rejected; authorization cleared\n");
  } else {
    refreshRetryAt = time(NULL) + 60;
    fprintf(stderr, "[wetrakr] token refresh failed (HTTP %d); will retry\n", status);
  }
}
static int valid_progress(double p) { return p == p && p >= 0.0 && p <= 1000000.0; }
static int valid_id_text(const char *s, size_t max) {
  if (!s || !*s || strlen(s) >= max) return 0;
  for (; *s; s++) if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7e) return 0;
  return 1;
}
static void scrobble_copy_media(WetrakrMedia *dst, const WetrakrMedia *src) {
  *dst = *src;
  snprintf(scrobble.imdb, sizeof scrobble.imdb, "%s", src->imdb ? src->imdb : "");
  snprintf(scrobble.title, sizeof scrobble.title, "%s", src->title ? src->title : "");
  dst->imdb = scrobble.imdb[0] ? scrobble.imdb : NULL;
  dst->title = scrobble.title[0] ? scrobble.title : NULL;
}
static int scrobble_key(const WetrakrMedia *m, char *out, size_t cap) {
  if (!m || (m->type != WETRAKR_MEDIA_MOVIE && m->type != WETRAKR_MEDIA_EPISODE && m->type != WETRAKR_MEDIA_SHOW)) return 0;
  if (m->imdb && *m->imdb && !valid_id_text(m->imdb, 32)) return 0;
  if (m->type != WETRAKR_MEDIA_MOVIE && m->type != WETRAKR_MEDIA_SHOW &&
      (m->episode < 1 || (!m->anime_only && m->season < 0))) return 0;
  if (!(m->imdb && *m->imdb) && m->tmdb <= 0 && m->tvdb <= 0 && m->trakt <= 0 && m->simkl <= 0 && m->myanimelist <= 0 && m->anilist <= 0 && m->kitsu <= 0 && m->anidb <= 0) return 0;
  int n = snprintf(out, cap, "%d:%s:%lld:%lld:%lld:%lld:%lld:%lld:%lld:%lld:%d:%d", (int)m->type,
                   m->imdb ? m->imdb : "", m->tmdb, m->tvdb, m->trakt, m->simkl,
                   m->myanimelist, m->anilist, m->kitsu, m->anidb, m->season, m->episode);
  return n > 0 && (size_t)n < cap;
}
static cJSON *scrobble_ids(const WetrakrMedia *m) {
  cJSON *ids = cJSON_CreateObject();
  if (!ids) return NULL;
  if (m->imdb && *m->imdb) cJSON_AddStringToObject(ids, "imdb", m->imdb);
  if (m->tmdb > 0) cJSON_AddNumberToObject(ids, "tmdb", (double)m->tmdb);
  if (m->tvdb > 0) cJSON_AddNumberToObject(ids, "tvdb", (double)m->tvdb);
  if (m->trakt > 0) cJSON_AddNumberToObject(ids, "trakt", (double)m->trakt);
  if (m->simkl > 0) cJSON_AddNumberToObject(ids, "simkl", (double)m->simkl);
  if (m->myanimelist > 0) cJSON_AddNumberToObject(ids, "myanimelist", (double)m->myanimelist);
  if (m->anilist > 0) cJSON_AddNumberToObject(ids, "anilist", (double)m->anilist);
  if (m->kitsu > 0) cJSON_AddNumberToObject(ids, "kitsu", (double)m->kitsu);
  if (m->anidb > 0) cJSON_AddNumberToObject(ids, "anidb", (double)m->anidb);
  return ids;
}
static void scrobble_answer(int status, const unsigned char *body, size_t len, void *ud) {
  (void)body; (void)len;
  const char *action = ud ? (const char *)ud : "unknown";
  if (status >= 200 && status < 300)
    fprintf(stderr, "[wetrakr] HTTP %d: %s accepted\n", status, action);
  else if (status == 404)
    fprintf(stderr, "[wetrakr] HTTP 404: %s returned not-found\n", action);
  else
    fprintf(stderr, "[wetrakr] %s request failed (HTTP %d)\n", action, status);
}
static void scrobble_post(const char *action, const WetrakrMedia *m, double progress) {
  if (!wetrakr_connected() || !m || !valid_progress(progress) || m->type == WETRAKR_MEDIA_SHOW) return;
  cJSON *root = cJSON_CreateObject();
  cJSON *media = cJSON_CreateObject();
  cJSON *ids = scrobble_ids(m);
  if (!root || !media || !ids) { cJSON_Delete(root); cJSON_Delete(media); cJSON_Delete(ids); return; }
  cJSON_AddItemToObject(media, "ids", ids);
  if (m->title && *m->title) cJSON_AddStringToObject(media, "title", m->title);
  if (m->year > 0) cJSON_AddNumberToObject(media, "year", m->year);
  if (m->type == WETRAKR_MEDIA_MOVIE) cJSON_AddItemToObject(root, "movie", media);
  else {
    cJSON_AddItemToObject(root, "show", media);
    cJSON *ep = cJSON_CreateObject();
    if (!ep) { cJSON_Delete(root); return; }
    if (!m->anime_only && m->season >= 0) cJSON_AddNumberToObject(ep, "season", m->season);
    cJSON_AddNumberToObject(ep, "number", m->episode);
    cJSON_AddItemToObject(root, "episode", ep);
  }
  if (progress < 0.0) progress = 0.0;
  if (progress > 100.0) progress = 100.0;
  progress = ((double)((long)(progress * 100.0))) / 100.0; /* two decimals, round down */
  cJSON_AddNumberToObject(root, "progress", progress);
  cJSON_AddStringToObject(root, "app_version", update_current());
  char *body = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!body) return;
  char h[WETRAKR_TOKEN_MAX + 640];
  headers(h, sizeof h, accessToken);
  char url[256];
  snprintf(url, sizeof url, WETRAKR_API "/scrobble/%s?min_progress=90", action);
  fprintf(stderr, "[wetrakr] queue %s progress=%.2f%% type=%s\n", action, progress,
          m->type == WETRAKR_MEDIA_MOVIE ? "movie" : "episode");
  unsigned id = net_post_hdr_t(url, body, "application/json", h, 15000, scrobble_answer, (void *)action);
  if (!id) fprintf(stderr, "[wetrakr] could not queue scrobble %s request\n", action);
  memset(body, 0, strlen(body));
  free(body);
}
static void scrobble_reset(void) {
  memset(&scrobble, 0, sizeof scrobble);
}
static int scrobble_same(const char *key, uint64_t playbackId) {
  return key && scrobble.key[0] && !strcmp(scrobble.key, key) && scrobble.playbackId == playbackId;
}
void wetrakr_scrobble_start(const WetrakrMedia *media, double progress, double duration, uint64_t playbackId) {
  char key[sizeof scrobble.key];
  if (!wetrakr_connected() || !media || !valid_progress(progress) || !scrobble_key(media, key, sizeof key) ||
      media->type == WETRAKR_MEDIA_SHOW) return;

  /* A resumed, already-live session remains a normal session even after crossing 80%. */
  if (scrobble_same(key, playbackId) && scrobble.live) {
    fprintf(stderr, "[wetrakr] start on live session: progress=%.2f%% playback=%llu\n",
            progress, (unsigned long long)playbackId);
    scrobble_copy_media(&scrobble.media, media);
    scrobble_post("start", &scrobble.media, progress);
    scrobble.progress = progress;
    return;
  }

  /* Nuvio remembers the earliest position of sessionless starts per title, even across
   * multiple short resumes, and only reports a play if that position was below 90%. */
  if (progress >= WETRAKR_SCROBBLE_LATE_START) {
    fprintf(stderr, "[wetrakr] sessionless start: progress=%.2f%% playback=%llu late_previous=%.2f%%\n",
            progress, (unsigned long long)playbackId,
            !strcmp(lateStartKey, key) ? lateStartProgress : 0.0);
    if (strcmp(lateStartKey, key)) {
      snprintf(lateStartKey, sizeof lateStartKey, "%s", key);
      lateStartProgress = progress;
    } else if (progress < lateStartProgress) {
      lateStartProgress = progress;
    }
    scrobble_reset();
    snprintf(scrobble.key, sizeof scrobble.key, "%s", key);
    scrobble_copy_media(&scrobble.media, media);
    scrobble.playbackId = playbackId;
    scrobble.progress = progress;
    return;
  }

  /* A genuine restart from below the late-start boundary clears that title's old marker. */
  if (!strcmp(lateStartKey, key)) {
    lateStartKey[0] = 0;
    lateStartProgress = 0.0;
  }
  if (scrobble_same(key, playbackId)) {
    scrobble_copy_media(&scrobble.media, media);
    if (scrobble.pending) {
      scrobble.progress = progress;
      if (duration > 0.0) scrobble.duration = duration;
    } else if (scrobble.pausedBeforeStart) {
      /* A pause before the confirmation delay expires cancels the timer, but
       * retains the session identity. Resume must start a fresh continuous-
       * playback confirmation window instead of leaving the session inert. */
      scrobble.pausedBeforeStart = 0;
      scrobble.pending = 1;
      scrobble.due = time(NULL) + WETRAKR_SCROBBLE_DELAY;
      scrobble.progress = progress;
      if (duration > 0.0) scrobble.duration = duration;
      fprintf(stderr, "[wetrakr] delayed start rescheduled after pre-confirmation pause: progress=%.2f%% delay=%d playback=%llu\n",
              progress, WETRAKR_SCROBBLE_DELAY, (unsigned long long)playbackId);
    }
    return;
  }
  scrobble_reset();
  scrobble.pending = 1;
  scrobble.due = time(NULL) + WETRAKR_SCROBBLE_DELAY;
  fprintf(stderr, "[wetrakr] delayed start scheduled: progress=%.2f%% delay=%d playback=%llu\n",
          progress, WETRAKR_SCROBBLE_DELAY, (unsigned long long)playbackId);
  snprintf(scrobble.key, sizeof scrobble.key, "%s", key);
  scrobble_copy_media(&scrobble.media, media);
  scrobble.playbackId = playbackId;
  scrobble.progress = progress;
  scrobble.duration = duration > 0.0 ? duration : 0.0;
}
/* Refresh the playback clock while the delayed START is pending. This captures
 * restored resume positions and any natural playback progress before confirmation. */
void wetrakr_scrobble_update_position(const WetrakrMedia *media, double progress,
                                     double duration, uint64_t playbackId) {
  char key[sizeof scrobble.key];
  if (!wetrakr_connected() || !media || !valid_progress(progress) ||
      !scrobble_key(media, key, sizeof key) || media->type == WETRAKR_MEDIA_SHOW)
    return;
  if (!scrobble_same(key, playbackId) || !scrobble.pending)
    return;
  scrobble_copy_media(&scrobble.media, media);
  scrobble.progress = progress;
  if (duration > 0.0) scrobble.duration = duration;
}

/* A confirmed seek updates an existing session without creating a new playback or
 * restarting the 60-second confirmation delay. Sessionless late starts retain their
 * earliest position, matching Nuvio's completion accounting. */
void wetrakr_scrobble_seek(const WetrakrMedia *media, double progress, uint64_t playbackId) {
  char key[sizeof scrobble.key];
  if (!wetrakr_connected() || !media || !valid_progress(progress) ||
      !scrobble_key(media, key, sizeof key) || media->type == WETRAKR_MEDIA_SHOW) return;
  if (!strcmp(lateStartKey, key)) return;
  if (!scrobble_same(key, playbackId)) return;
  scrobble_copy_media(&scrobble.media, media);
  scrobble.progress = progress;
  if (scrobble.pending) return; /* delayed START will use the newly confirmed position */
  if (scrobble.live) scrobble_post("start", &scrobble.media, progress);
}

void wetrakr_scrobble_pause(const WetrakrMedia *media, double progress, uint64_t playbackId) {
  char key[sizeof scrobble.key];
  if (!media || !valid_progress(progress) || !scrobble_key(media, key, sizeof key)) return;
  if (!strcmp(lateStartKey, key)) {
    fprintf(stderr, "[wetrakr] pause suppressed for sessionless playback: progress=%.2f%% playback=%llu\n",
            progress, (unsigned long long)playbackId);
    return; /* sessionless pause: keep the earliest start position */
  }
  if (!scrobble_same(key, playbackId)) {
    fprintf(stderr, "[wetrakr] pause ignored: no matching session progress=%.2f%% playback=%llu\n",
            progress, (unsigned long long)playbackId);
    return;
  }
  if (scrobble.pending) {
    fprintf(stderr, "[wetrakr] pending start cancelled by pause; session retained for resume: progress=%.2f%%\n", progress);
    scrobble.pending = 0;
    scrobble.due = 0;
    scrobble.pausedBeforeStart = 1;
    scrobble.progress = progress;
    scrobble_copy_media(&scrobble.media, media);
    return;
  }
  if (scrobble.live) scrobble_post("pause", &scrobble.media, progress);
}
void wetrakr_scrobble_stop(const WetrakrMedia *media, double progress, uint64_t playbackId) {
  char key[sizeof scrobble.key];
  if (!media || !valid_progress(progress) || !scrobble_key(media, key, sizeof key)) return;
  int same = scrobble_same(key, playbackId);
  int wasLive = same && scrobble.live;
  int lateSession = !strcmp(lateStartKey, key);
  int completes = progress >= WETRAKR_SCROBBLE_COMPLETE;
  int lateCompletion = lateSession && lateStartProgress < WETRAKR_SCROBBLE_COMPLETE && completes;
  int duplicate = playbackId && playbackId == lastCompletedPlaybackId && !strcmp(key, lastCompletedKey);
  fprintf(stderr, "[wetrakr] stop decision: progress=%.2f%% live=%d late=%d late_start=%.2f%% completes=%d late_completion=%d duplicate=%d playback=%llu\n",
          progress, wasLive, lateSession, lateSession ? lateStartProgress : 0.0,
          completes, lateCompletion, duplicate, (unsigned long long)playbackId);

  if (wasLive || (!lateSession && completes) || lateCompletion) {
    if (!duplicate) {
      const WetrakrMedia *target = same ? &scrobble.media : media;
      scrobble_post("stop", target, progress);
      if (completes && playbackId) {
        lastCompletedPlaybackId = playbackId;
        snprintf(lastCompletedKey, sizeof lastCompletedKey, "%s", key);
      }
    }
  }
  if (completes && lateSession) {
    lateStartKey[0] = 0;
    lateStartProgress = 0.0;
  }
  if (same) scrobble_reset();
}
static void scrobble_tick(void) {
  if (!scrobble.pending || time(NULL) < scrobble.due) return;
  scrobble.pending = 0;
  scrobble.pausedBeforeStart = 0;
  scrobble.live = 1;
  /* The player refreshes this position while confirmation is pending. Use the
   * latest playback clock, not an estimate based on the position at scheduling. */
  double progress = scrobble.progress;
  if (progress > 100.0) progress = 100.0;
  fprintf(stderr, "[wetrakr] delayed START fired: actual progress=%.2f%% playback=%llu\n",
          progress, (unsigned long long)scrobble.playbackId);
  scrobble_post("start", &scrobble.media, progress);
}

static int header_uint(const char *headersText, const char *name, int *out) {
  if (!headersText || !name || !out) return 0;
  size_t nn = strlen(name);
  const char *p = headersText;
  while (*p) {
    const char *e = strstr(p, "\r\n");
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n > nn && !strncasecmp(p, name, nn) && p[nn] == ':') {
      const char *v = p + nn + 1;
      while (v < p + n && (*v == ' ' || *v == '\t')) v++;
      if (v == p + n) return -1;
      int value = 0;
      for (; v < p + n; v++) {
        if (*v < '0' || *v > '9' || value > 100000) return -1;
        value = value * 10 + (*v - '0');
      }
      if (value < 1 || value > WETRAKR_SYNC_MAX_PAGES) return -1;
      *out = value;
      return 1;
    }
    if (!e) break;
    p = e + 2;
  }
  return 0;
}
static struct {
  int failed; /* 1: the lists, 2: the watched history */
  time_t last;
  unsigned account, token;
} syncSaid; /* (wetrakr_status) */
static void sync_say(int what, int ok, time_t done) {
  if (syncSaid.account != sb_account_generation() || syncSaid.token != tokenGeneration) {
    memset(&syncSaid, 0, sizeof syncSaid);
    syncSaid.account = sb_account_generation();
    syncSaid.token = tokenGeneration;
  }
  syncSaid.failed = ok ? syncSaid.failed & ~what : syncSaid.failed | what;
  if (done) syncSaid.last = done;
}
static void planning_sync_finish(int ok) {
  sync_say(1, ok, 0);
  int progress_only = planningSync.progressOnly;
  if (ok && progress_only)
    fprintf(stderr, "[wetrakr-progress] Playing refresh finished: movies=%zu episodes=%zu applied=%zu skipped=%zu\n",
            planningSync.playingMovieCount, planningSync.playingEpisodeCount,
            planningSync.progressImported, planningSync.progressSkipped);
  else if (ok)
    fprintf(stderr, "[wetrakr-sync] Planning sync finished: fetched movies=%zu shows=%zu playing-movies=%zu playing-episodes=%zu progress-applied=%zu progress-skipped=%zu imported=%zu already-present=%zu unresolved=%zu export-candidates=%zu export-queued=%zu export-skipped=%zu (origin-in-progress=%zu already-planning=%zu now-playing=%zu) export-rejected=%zu\n",
            planningSync.movieCount, planningSync.showCount, planningSync.playingMovieCount, planningSync.playingEpisodeCount,
            planningSync.progressImported, planningSync.progressSkipped, planningSync.imported,
            planningSync.alreadyPresent, planningSync.unresolved, planningSync.exportCandidates,
            planningSync.exportQueued, planningSync.exportSkipped, planningSync.exportSkippedOriginProgress,
            planningSync.exportSkippedPlanning, planningSync.exportSkippedNowPlaying, planningSync.exportRejected);
  else
    fprintf(stderr, progress_only ? "[wetrakr-progress] Playing refresh failed\n" : "[wetrakr-sync] Planning sync failed\n");
  cJSON_Delete(planningSync.movies);
  cJSON_Delete(planningSync.shows);
  cJSON_Delete(planningSync.playingMovies);
  cJSON_Delete(planningSync.playingEpisodes);
  cJSON_Delete(planningSync.droppedMovies);
  cJSON_Delete(planningSync.droppedShows);
  cJSON_Delete(planningSync.exportEntries);
  cJSON_Delete(planningSync.exportQueuedEntries);
  cJSON_Delete(planningSync.exportMovies);
  cJSON_Delete(planningSync.exportShows);
  cJSON_Delete(planningSync.progressBatch);
  cJSON_Delete(planningSync.progressUpload);
  cJSON_Delete(planningSync.progressUploadMovies);
  cJSON_Delete(planningSync.progressUploadShows);
  cJSON_Delete(planningSync.progressMissingItems);
  cJSON_Delete(planningSync.progressCut);
  time_t now = time(NULL);
  if (planningSync.progressOnly) {
    planningSyncProgressRetryAt = !ok ? now + 300 : planningSync.progressUploadDeferred ? now + 60 : 0;
    if (!planningSyncNextAt) planningSyncNextAt = now + 1800;
  } else {
    planningSyncNextAt = now + (ok ? 1800 : 300);
    planningSyncProgressRetryAt = ok && planningSync.progressUploadDeferred ? now + 60 : 0;
  }
  memset(&planningSync, 0, sizeof planningSync);
}
static int listsDue; /* a sync is over. 1: the automatic import may begin, 2: it did, the lists are compared after it */
static int dropsDue; /* the lists were read: what was dropped is to go out of My List. 2: what was here did */
static int tracking_status_cache_add(cJSON *cache, const cJSON *rows, const char *type, const char *status) {
  const cJSON *row;
  cJSON_ArrayForEach(row, rows) {
    const cJSON *ids = cJSON_GetObjectItemCaseSensitive(row, "ids");
    if (!cJSON_IsObject(ids) || cJSON_GetArraySize(ids) == 0) continue;
    cJSON *entry = cJSON_CreateObject();
    cJSON *copy = cJSON_Duplicate(ids, 1);
    if (!entry || !copy || !cJSON_AddStringToObject(entry, "type", type) ||
        !cJSON_AddStringToObject(entry, "status", status)) {
      cJSON_Delete(copy);
      cJSON_Delete(entry);
      return 0;
    }
    if (!cJSON_AddItemToObject(entry, "ids", copy)) {
      cJSON_Delete(copy);
      cJSON_Delete(entry);
      return 0;
    }
    if (!cJSON_AddItemToArray(cache, entry)) {
      cJSON_Delete(entry);
      return 0;
    }
  }
  return 1;
}

static int tracking_status_cache_replace(void) {
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
  if (!history_origin_identity(scope, sizeof scope)) return 0;
  cJSON *cache = cJSON_CreateArray();
  if (!cache) return 0;
  if (!tracking_status_cache_add(cache, planningSync.movies, "movie", "planning") ||
      !tracking_status_cache_add(cache, planningSync.shows, "show", "planning") ||
      !tracking_status_cache_add(cache, planningSync.droppedMovies, "movie", "dropped") ||
      !tracking_status_cache_add(cache, planningSync.droppedShows, "show", "dropped")) {
    cJSON_Delete(cache);
    return 0;
  }
  cJSON_Delete(trackingStatusCache);
  trackingStatusCache = cache;
  snprintf(trackingStatusScope, sizeof trackingStatusScope, "%s", scope);
  trackingStatusAccountGeneration = sb_account_generation();
  trackingStatusTokenGeneration = tokenGeneration;
  SB_DEBUG_LOG("[wetrakr-tracking] status cache replaced: planning=%d/%d dropped=%d/%d scope=%s\n",
      cJSON_GetArraySize(planningSync.movies), cJSON_GetArraySize(planningSync.shows),
      cJSON_GetArraySize(planningSync.droppedMovies), cJSON_GetArraySize(planningSync.droppedShows), scope);
  return 1;
}

static void tracking_status_cache_invalidate(void) {
  cJSON_Delete(trackingStatusCache);
  trackingStatusCache = NULL;
  trackingStatusScope[0] = 0;
  trackingStatusAccountGeneration = 0;
  trackingStatusTokenGeneration = 0;
}

const cJSON *wetrakr_tracking_list(void) {
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
  return trackingStatusCache && history_origin_identity(scope, sizeof scope) && !strcmp(scope, trackingStatusScope) &&
         trackingStatusAccountGeneration == sb_account_generation() &&
         trackingStatusTokenGeneration == tokenGeneration ? trackingStatusCache : NULL;
}
const char *wetrakr_tracking_status(const char *type, const cJSON *ids) {
  if (!type || !ids || !cJSON_IsObject(ids) || !trackingStatusCache) return NULL;
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP];
  if (!history_origin_identity(scope, sizeof scope) || strcmp(scope, trackingStatusScope) ||
      trackingStatusAccountGeneration != sb_account_generation() ||
      trackingStatusTokenGeneration != tokenGeneration) return NULL;
  const char *remoteType = !strcmp(type, "movie") ? "movie" :
                           !strcmp(type, "series") ? "show" : "";
  if (!remoteType[0]) return NULL;
  const cJSON *entry;
  cJSON_ArrayForEach(entry, trackingStatusCache) {
    if (strcmp(js_str(entry, "type", ""), remoteType)) continue;
    const cJSON *remoteIds = cJSON_GetObjectItemCaseSensitive(entry, "ids");
    const cJSON *id;
    cJSON_ArrayForEach(id, ids) {
      const cJSON *remote = cJSON_GetObjectItemCaseSensitive(remoteIds, id->string);
      if (remote && cJSON_Compare(id, remote, 1))
        return js_str(entry, "status", "");
    }
  }
  return "none";
}

static void planning_sync_page(int status, const unsigned char *body, size_t len, const char *responseHeaders,
                               void *ud);
static void planning_sync_request(void) {
  char h[WETRAKR_TOKEN_MAX + 640], url[320];
  const char *path = planningSync.target < 2 ? "/sync/tracking/planning/" :
                     planningSync.target < 4 ? "/sync/tracking/playing/" :
                     "/sync/tracking/dropped/";
  const char *target = (planningSync.target == 0 || planningSync.target == 2 || planningSync.target == 4) ? "movies" :
                       (planningSync.target == 1 || planningSync.target == 5 ? "shows" : "episodes");
  /* Progress reconciliation needs only the playback block and, for episode
   * rows, the parent's external IDs. Avoid the large extended movie/show field
   * sets on all four lists. */
  const char *extended = planningSync.target == 3 ? "show_level_1" : "";
  headers(h, sizeof h, accessToken);
  if (*extended)
    snprintf(url, sizeof url, WETRAKR_API "%s%s?extended=%s&limit=%d&page=%d",
             path, target, extended, WETRAKR_SYNC_PAGE_SIZE, planningSync.page);
  else
    snprintf(url, sizeof url, WETRAKR_API "%s%s?limit=%d&page=%d",
             path, target, WETRAKR_SYNC_PAGE_SIZE, planningSync.page);
  if (!net_get_hdr_ex(url, h, planning_sync_page, (void *)(uintptr_t)planningSync.generation)) {
    planning_sync_finish(0);
  }
}
static void planning_sync_page(int status, const unsigned char *body, size_t len, const char *responseHeaders,
                               void *ud) {
  (void)len;
  if (!planning_sync_current() || (unsigned)(uintptr_t)ud != planningSync.generation) return;
  if (status != 200 || !responseHeaders) {
    fprintf(stderr, "[wetrakr-sync] %s %s page %d failed: HTTP %d; headers=%s\n",
            planningSync.target < 2 ? "Planning" : planningSync.target < 4 ? "Now Playing" : "Dropped",
            (planningSync.target == 0 || planningSync.target == 2 || planningSync.target == 4) ? "movies" :
                (planningSync.target == 1 || planningSync.target == 5 ? "shows" : "episodes"), planningSync.page, status,
            responseHeaders ? "captured" : "unavailable");
    planning_sync_finish(0);
    return;
  }
  cJSON *page = net_json(body);
  if (!cJSON_IsArray(page)) {
    net_json_free(page);
    planning_sync_finish(0);
    return;
  }
  int n = cJSON_GetArraySize(page);
  if (n < 0 || n > WETRAKR_SYNC_PAGE_SIZE) {
    net_json_free(page);
    planning_sync_finish(0);
    return;
  }
  int pageCount = 0;
  int hasPageCount = header_uint(responseHeaders, "X-Pagination-Page-Count", &pageCount);
  if (hasPageCount < 0) {
    net_json_free(page);
    fprintf(stderr, "[wetrakr-sync] Invalid X-Pagination-Page-Count on page %d\n", planningSync.page);
    planning_sync_finish(0);
    return;
  }
  if (hasPageCount > 0) {
    if (pageCount < planningSync.page) {
      net_json_free(page);
      planning_sync_finish(0);
      return;
    }
    if (planningSync.pageCount && planningSync.pageCount != pageCount) {
      net_json_free(page);
      planning_sync_finish(0);
      return;
    }
    planningSync.pageCount = pageCount;
  }
  cJSON *dest = planningSync.target == 0 ? planningSync.movies :
                planningSync.target == 1 ? planningSync.shows :
                planningSync.target == 2 ? planningSync.playingMovies :
                planningSync.target == 3 ? planningSync.playingEpisodes :
                planningSync.target == 4 ? planningSync.droppedMovies : planningSync.droppedShows;
  if ((size_t)cJSON_GetArraySize(dest) + (size_t)n > WETRAKR_SYNC_MAX_ITEMS) {
    net_json_free(page);
    planning_sync_finish(0);
    return;
  }
  cJSON *entry;
  cJSON_ArrayForEach(entry, page) {
    cJSON *copy = cJSON_Duplicate(entry, 1);
    if (!copy) {
      net_json_free(page);
      planning_sync_finish(0);
      return;
    }
    cJSON_AddItemToArray(dest, copy);
  }
  net_json_free(page);
  if (planningSync.target == 0) planningSync.movieCount += (size_t)n;
  else if (planningSync.target == 1) planningSync.showCount += (size_t)n;
  else if (planningSync.target == 2) planningSync.playingMovieCount += (size_t)n;
  else if (planningSync.target == 3) planningSync.playingEpisodeCount += (size_t)n;
  else if (planningSync.target == 4) planningSync.droppedMovieCount += (size_t)n;
  else planningSync.droppedShowCount += (size_t)n;

  int more = planningSync.pageCount ? planningSync.page < planningSync.pageCount : n == WETRAKR_SYNC_PAGE_SIZE;
  if (more) {
    if (planningSync.page >= WETRAKR_SYNC_MAX_PAGES) {
      planning_sync_finish(0);
      return;
    }
    planningSync.page++;
    planning_sync_request();
    return;
  }
  int lastTarget = planningSync.progressOnly ? 3 : 5;
  if (planningSync.target < lastTarget) {
    planningSync.target++;
    planningSync.page = 1;
    planningSync.pageCount = 0;
    planning_sync_request();
    return;
  }
  SB_DEBUG_LOG( "[wetrakr-sync] %s fetch complete: planning movies=%zu shows=%zu now-playing movies=%zu episodes=%zu dropped movies=%zu shows=%zu\n",
          planningSync.progressOnly ? "Playing-only" : "Planning, Dropped and Now Playing",
          planningSync.movieCount, planningSync.showCount, planningSync.playingMovieCount,
          planningSync.playingEpisodeCount, planningSync.droppedMovieCount, planningSync.droppedShowCount);
  if (!planningSync.progressOnly && tracking_status_cache_replace())
    dropsDue = listsDue = 1;
  else if (!planningSync.progressOnly)
    SB_DEBUG_LOG("[wetrakr-tracking] complete remote lists fetched but status cache replacement failed; retaining prior cache\n");
  cw_places_read();
  if (planningSync.progressOnly) {
    planningSync.progressImporting = 1;
    planningSync.progressTarget = 0;
    planningSync.progressIndex = 0;
    planningSync.progressBatch = cJSON_CreateArray();
    if (!planningSync.progressBatch) planning_sync_finish(0);
    return;
  }
  planningSync.importing = 1;
  planningSync.importTarget = 0;
  planningSync.importIndex = 0;
  SB_DEBUG_LOG( "[wetrakr-sync] Planning and Now Playing fetch complete; beginning safe library import\n");
}

/* ---- what left Continue Watching (wetrakr_places.h) ---- */
static void cw_places_read(void) { /* the Playing lists are here whole */
  cJSON *list = store_branch("wetrakrPlaces", 1);
  if (list && wetrakr_places_read(list, planningSync.playingMovies, planningSync.playingEpisodes, (double)time(NULL) * 1000))
    store_set_node("wetrakrPlaces", list);
}
void wetrakr_place_back(const char *id) {
  cJSON *list = store_node("wetrakrPlaces");
  if (list && wetrakr_places_back(list, id, (double)time(NULL) * 1000)) store_set_node("wetrakrPlaces", list);
  wetrakr_progress_changed();
}
/* 1: the title of this row was taken out of Continue Watching, and not played since: the row goes too */
static int place_leaves(const cJSON *row, int episode, const char *id) {
  cJSON *list = store_node("wetrakrPlaces"), *place = wetrakr_places_of_row(list, row, episode);
  const cJSON *l = lib_get(id);
  double dismissed = lib_cw_dismissed_at(l);
  int64_t last = 0;
  int again;
  if (l && !wetrakr_sync_iso8601_to_ms(js_str(cJSON_GetObjectItemCaseSensitive(l, "state"), "lastWatched", ""), &last)) last = 0;
  if (!place || !strcmp(js_str(cJSON_GetObjectItemCaseSensitive(row, "playback"), "status", ""), "playing")) return 0;
  if (!wetrakr_places_leaves(place, dismissed, (double)last, &again)) {
    if (again && lib_cw_put_back(id, 0)) app_cw_stale();
    return 0;
  }
  if (!planningSync.progressCut) planningSync.progressCut = cJSON_CreateObject();
  if (!planningSync.progressCut || !wetrakr_places_ask(planningSync.progressCut, row, episode)) return 0;
  planningSync.progressCuts++;
  SB_DEBUG_LOG("[wetrakr-progress] %s was removed from Continue Watching: it leaves WeTrakr's too\n", js_str(l, "name", "a title"));
  wetrakr_places_cut(place, id, (double)time(NULL) * 1000);
  store_set_node("wetrakrPlaces", list);
  if (l && !dismissed && lib_cw_remove(id)) app_cw_stale(); /* (in another account of this device) */
  return 1;
}
static int placesWait; /* some are not in the list, and only the watched marks can tell why */
static struct {
  unsigned account, token;
  double at;
} marksRead; /* when the reading of the marks that were taken over last began (ms) */
/* 1: WeTrakr had this place and no longer does, so it is not sent back */
static int place_gone(const cJSON *entry, const char *video, const char *last) {
  const char *id = js_str(entry, "_id", ""), *type = js_str(entry, "type", "");
  const cJSON *meta = sb_meta_cached(type, id);
  int season = 0, episode = 0;
  if (!strcmp(type, "series") && !progress_local_episode(meta, id, video, &season, &episode)) return 0;
  cJSON *ids = progress_meta_ids(meta);
  double history = marksRead.account == sb_account_generation() && marksRead.token == tokenGeneration ? marksRead.at : 0;
  int64_t ms = 0;
  if (!wetrakr_sync_iso8601_to_ms(last, &ms)) ms = 0;
  int v = wetrakr_places_here(store_node("wetrakrPlaces"), id, ids, season, episode, (double)ms, history);
  cJSON_Delete(ids);
  if (v == WT_PLACE_CUT && lib_cw_remove(id)) {
    SB_DEBUG_LOG("[wetrakr-progress] %s left WeTrakr's Continue Watching: it leaves it here too\n", js_str(entry, "name", id));
    app_cw_stale();
  }
  placesWait |= v == WT_PLACE_KEEP;
  return v != WT_PLACE_SEND;
}

static int planning_entry_id(const cJSON *entry, char *out, size_t cap) {
  const cJSON *ids = cJSON_GetObjectItemCaseSensitive(entry, "ids");
  const char *imdb = js_str(ids, "imdb", "");
  if (sb_is_imdb(imdb)) {
    snprintf(out, cap, "%s", imdb);
    return 1;
  }
  double tmdb = js_num(ids, "tmdb", 0);
  if (tmdb > 0 && tmdb <= 2147483647.0 && tmdb == (double)(long long)tmdb) {
    snprintf(out, cap, "tmdb:%lld", (long long)tmdb);
    return 1;
  }
  double tvdb = js_num(ids, "tvdb", 0);
  if (tvdb > 0 && tvdb <= 2147483647.0 && tvdb == (double)(long long)tvdb) {
    snprintf(out, cap, "tvdb:%lld", (long long)tvdb);
    return 1;
  }
  return 0;
}
static int planning_library_has_alias(const char *id) {
  const cJSON *entry;
  cJSON_ArrayForEach(entry, lib_all()) {
    if (js_bool(entry, "removed", 0) && !lib_wetrakr_taken_out(entry)) continue;
    const char *originId = js_str(entry, "_id", "");
    if (!strcmp(originId, id)) return 1;
    const char *type = js_str(entry, "type", "movie");
    cJSON *meta = sb_meta_cached(type, originId);
    if (!meta) continue;
    if (strstr(id, "tt") == id && !strcmp(js_str(meta, "imdb_id", ""), id)) return 1;
    if (!strncmp(id, "tmdb:", 5) && js_num(meta, "tmdb_id", 0) == atof(id + 5)) return 1;
    if (!strncmp(id, "tvdb:", 5) && js_num(meta, "tvdb_id", 0) == atof(id + 5)) return 1;
  }
  return 0;
}
static void planning_import_meta(cJSON *meta, void *ud) {
  unsigned token = (unsigned)(uintptr_t)ud;
  if (!planning_sync_current() || !planningSync.importing || !planningSync.importWaiting ||
      token != planningSync.importRequestToken) return;
  /* sb_meta may call once with disk cache and again with fresh metadata. Consume only
   * the first callback for this request; the second must not advance a later item. */
  planningSync.importWaiting = 0;
  planningSync.importRequestToken = 0;
  if (!cJSON_IsObject(meta)) {
    planningSync.unresolved++;
    return;
  }
  const char *type = planningSync.importTarget == 0 ? "movie" : "series";
  Item it;
  sb_fill_item(&it, meta, type);
  if (!it.id[0] || !it.name[0] || (strcmp(it.type, "movie") && strcmp(it.type, "series"))) {
    planningSync.unresolved++;
    return;
  }
  if (lib_add(&it)) {
    planningSync.imported++;
    SB_DEBUG_LOG( "[wetrakr-sync] imported %s: %s (%s)\n", it.type, it.name, it.id);
  } else {
    planningSync.alreadyPresent++;
  }
}
static long planning_meta_id(const cJSON *meta, const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(meta, key);
  if (cJSON_IsNumber(v) && v->valuedouble > 0 && v->valuedouble <= 2147483647.0 &&
      v->valuedouble == (double)(long long)v->valuedouble)
    return (long)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring && *v->valuestring) {
    char *end = NULL;
    long n = strtol(v->valuestring, &end, 10);
    if (end && !*end && n > 0 && n <= 2147483647L) return n;
  }
  return 0;
}
static int planning_ids_match(const cJSON *ids, const cJSON *meta) {
  const char *imdb = js_str(meta, "imdb_id", "");
  long tmdb = planning_meta_id(meta, "tmdb_id"), tvdb = planning_meta_id(meta, "tvdb_id");
  return (sb_is_imdb(imdb) && !strcmp(js_str(ids, "imdb", ""), imdb)) ||
         (tmdb && js_num(ids, "tmdb", 0) == tmdb) || (tvdb && js_num(ids, "tvdb", 0) == tvdb);
}
static int planning_is_now_playing(const cJSON *meta) {
  const cJSON *rows;
  /* WeTrakr exposes Now Playing separately from Planning. Movies use the row's
   * own IDs; episode playback rows identify their parent series in show.ids. */
  cJSON_ArrayForEach(rows, planningSync.playingMovies)
    if (planning_ids_match(cJSON_GetObjectItemCaseSensitive(rows, "ids"), meta)) return 1;
  cJSON_ArrayForEach(rows, planningSync.playingEpisodes) {
    const cJSON *show = cJSON_GetObjectItemCaseSensitive(rows, "show");
    if (planning_ids_match(cJSON_GetObjectItemCaseSensitive(show, "ids"), meta)) return 1;
  }
  return 0;
}
static void planning_export_answer(int status, const unsigned char *body, size_t len,
                                   const char *responseHeaders, void *ud) {
  (void)len; (void)responseHeaders; (void)ud;
  if (!planning_sync_current() || !planningSync.exporting) return;
  planningSync.exporting = 0;
  if (status < 200 || status >= 300) {
    planningSync.exportRejected++;
    fprintf(stderr, "[wetrakr-sync] Planning upload failed: HTTP %d body=%.*s\n", status,
            512, body ? (const char *)body : "");
    planning_sync_finish(0);
    return;
  }
  cJSON *reply = net_json(body);
  const cJSON *missing = cJSON_GetObjectItemCaseSensitive(reply, "notFound");
  const cJSON *errored = cJSON_GetObjectItemCaseSensitive(reply, "errored");
  const cJSON *added = cJSON_GetObjectItemCaseSensitive(reply, "added");
  const cJSON *existing = cJSON_GetObjectItemCaseSensitive(reply, "existing");
  const cJSON *addedPlanning = cJSON_GetObjectItemCaseSensitive(added, "planning");
  const cJSON *existingPlanning = cJSON_GetObjectItemCaseSensitive(existing, "planning");
  int missingMovies = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(missing, "movies"));
  int missingShows = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(missing, "shows"));
  int errorMovies = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(errored, "movies"));
  int errorShows = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(errored, "shows"));
  int confirmedMovies = (int)js_num(addedPlanning, "movies", 0) +
                        (int)js_num(existingPlanning, "movies", 0) +
                        cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(added, "movies")) +
                        cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(existing, "movies"));
  int confirmedShows = (int)js_num(addedPlanning, "shows", 0) +
                       (int)js_num(existingPlanning, "shows", 0) +
                       cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(added, "shows")) +
                       cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(existing, "shows"));
  /* (what it has already comes as a list too: {"existing":{"movies":[{"ids":{..},"status":"planning"}]}}) */
  planningSync.exportRejected += (size_t)missingMovies + (size_t)missingShows +
                                 (size_t)errorMovies + (size_t)errorShows;
  int expectedMovies = cJSON_GetArraySize(planningSync.exportMovies);
  int expectedShows = cJSON_GetArraySize(planningSync.exportShows);
  int expectedEntries = expectedMovies + expectedShows;
  int queuedEntries = cJSON_GetArraySize(planningSync.exportQueuedEntries);
  /* The public Tracking Update response reports per-list added/existing counts.
   * The local marker ledger must also exactly match the submitted payload: a
   * stale/re-entered stage must never clear markers for an unsubmitted item. */
  int answered = cJSON_IsObject(reply);
  /* A title WeTrakr does not know, or will not take, is answered for good: the
   * same request gets the same answer, so its marker goes as an added one's does. */
  int accounted = answered && queuedEntries == expectedEntries &&
                  confirmedMovies + missingMovies + errorMovies >= expectedMovies &&
                  confirmedShows + missingShows + errorShows >= expectedShows;
  int cleared = accounted ? lib_wetrakr_planning_pending_clear(planningSync.exportQueuedEntries) : 0;
  if (accounted && cleared == 128) {
    planningSyncFullRequested = 1;
    planningSyncProgressOnlyRequested = 0;
    planningSyncRequestedAt = time(NULL) + 3;
  }
  fprintf(stderr, "[wetrakr-sync] Planning upload response: HTTP %d not-found=%d/%d errored=%d/%d confirmed=%d/%d markers-cleared=%d\n",
          status, missingMovies, missingShows, errorMovies, errorShows,
          confirmedMovies, confirmedShows, cleared);
  if (!accounted) SB_DEBUG_LOG("[wetrakr-sync] Planning upload, what WeTrakr says of it: %.600s\n", body ? (const char *)body : "");
  net_json_free(reply);
  /* Markers still kept are sent with the next ordinary pass: the lists were read. */
  planning_sync_finish(answered);
}
static void planning_export_submit(void) {
  if (!planningSync.exportQueued) {
    fprintf(stderr, "[wetrakr-sync] No new supported unwatched library entries to upload\n");
    planning_sync_finish(1); return;
  }
  cJSON *payload = cJSON_CreateObject();
  if (!payload) { planning_sync_finish(0); return; }
  int movieUploads = cJSON_GetArraySize(planningSync.exportMovies);
  int showUploads = cJSON_GetArraySize(planningSync.exportShows);
  if (movieUploads) {
    cJSON *copy = cJSON_Duplicate(planningSync.exportMovies, 1);
    if (!copy || !cJSON_AddItemToObject(payload, "movies", copy)) {
      cJSON_Delete(copy); cJSON_Delete(payload); planning_sync_finish(0); return;
    }
  }
  if (showUploads) {
    cJSON *copy = cJSON_Duplicate(planningSync.exportShows, 1);
    if (!copy || !cJSON_AddItemToObject(payload, "shows", copy)) {
      cJSON_Delete(copy); cJSON_Delete(payload); planning_sync_finish(0); return;
    }
  }
  char *body = cJSON_PrintUnformatted(payload);
  cJSON_Delete(payload);
  if (!body) { planning_sync_finish(0); return; }
  char h[WETRAKR_TOKEN_MAX + 640]; headers(h, sizeof h, accessToken);
  planningSync.exporting = 1;
  SB_DEBUG_LOG( "[wetrakr-sync] Uploading unwatched My List entries: movies=%d shows=%d skipped=%zu\n",
          movieUploads, showUploads, planningSync.exportSkipped);
  unsigned req = net_post_hdr_ex(WETRAKR_API "/sync/tracking", body, "application/json", h, 30000,
                                 planning_export_answer, NULL);
  memset(body, 0, strlen(body)); free(body);
  if (!req) { planningSync.exporting = 0; planning_sync_finish(0); }
}
static void planning_export_add_meta(const cJSON *entry, const cJSON *meta) {
  if (!cJSON_IsObject(meta)) { planningSync.exportSkipped++; return; }
  if (planning_is_now_playing(meta)) {
    planningSync.exportSkipped++;
    planningSync.exportSkippedNowPlaying++;
    return;
  }
  const char *type = js_str(entry, "type", "movie");
  const char *imdb = js_str(meta, "imdb_id", "");
  if (!sb_is_imdb(imdb)) imdb = js_str(entry, "id", ""); /* (details without it: the title's own id may be one) */
  long tmdb = planning_meta_id(meta, "tmdb_id"), tvdb = planning_meta_id(meta, "tvdb_id");
  cJSON *ids = cJSON_CreateObject();
  if (!ids) { planningSync.exportSkipped++; return; }
  if (sb_is_imdb(imdb)) cJSON_AddStringToObject(ids, "imdb", imdb);
  if (tmdb) cJSON_AddNumberToObject(ids, "tmdb", tmdb);
  if (tvdb) cJSON_AddNumberToObject(ids, "tvdb", tvdb);
  if (cJSON_GetArraySize(ids) == 0) {
    cJSON_Delete(ids); planningSync.exportSkipped++; return;
  }
  int duplicateQueued = 0;
  cJSON *queued;
  cJSON_ArrayForEach(queued, planningSync.exportMovies)
    if (planning_ids_match(cJSON_GetObjectItemCaseSensitive(queued, "ids"), meta)) duplicateQueued = 1;
  cJSON_ArrayForEach(queued, planningSync.exportShows)
    if (planning_ids_match(cJSON_GetObjectItemCaseSensitive(queued, "ids"), meta)) duplicateQueued = 1;
  if (duplicateQueued) { cJSON_Delete(ids); planningSync.exportSkipped++; return; }
  cJSON *target = cJSON_CreateObject();
  if (!target) { cJSON_Delete(ids); planningSync.exportSkipped++; return; }
  cJSON_AddItemToObject(target, "ids", ids);
  cJSON_AddStringToObject(target, "status", "planning");
  cJSON *queued_entry = cJSON_Duplicate(entry, 1);
  cJSON *target_array = !strcmp(type, "movie") ? planningSync.exportMovies : planningSync.exportShows;
  if (!queued_entry || !cJSON_AddItemToArray(target_array, target)) {
    cJSON_Delete(queued_entry); cJSON_Delete(target); return;
  }
  if (!cJSON_AddItemToArray(planningSync.exportQueuedEntries, queued_entry)) {
    cJSON *detached = cJSON_DetachItemFromArray(target_array, cJSON_GetArraySize(target_array) - 1);
    cJSON_Delete(detached); cJSON_Delete(queued_entry); return;
  }
  planningSync.exportQueued++;
  SB_DEBUG_LOG( "[wetrakr-sync] queued Planning %s: %s imdb=%s tmdb=%ld tvdb=%ld\n",
          type, js_str(entry, "name", "(untitled)"), sb_is_imdb(imdb) ? imdb : "", tmdb, tvdb);
}
static void planning_export_meta(cJSON *meta, void *ud) {
  unsigned token = (unsigned)(uintptr_t)ud;
  if (!planning_sync_current() || !planningSync.exportResolving || !planningSync.exportWaiting ||
      token != planningSync.exportRequestToken) return;
  cJSON *entry = cJSON_GetArrayItem(planningSync.exportEntries, planningSync.exportIndex - 1);
  planningSync.exportWaiting = 0;
  planningSync.exportRequestToken = 0;
  planning_export_add_meta(entry, meta);
}
static void planning_export_tick(void) {
  if (!planningSync.active || !planningSync.exportResolving || planningSync.exportWaiting) return;
  unsigned long long deadline = wetrakr_tick_deadline();
  int count = cJSON_GetArraySize(planningSync.exportEntries);
  if (planningSync.exportIndex >= count) {
    planningSync.exportResolving = 0;
    planning_export_submit();
    return;
  }
  if (wetrakr_tick_expired(deadline)) return;
  cJSON *entry = cJSON_GetArrayItem(planningSync.exportEntries, planningSync.exportIndex++);
  const char *type = js_str(entry, "type", "movie"), *id = js_str(entry, "id", "");
  cJSON *meta = sb_meta_cached(type, id);
  if (cJSON_IsObject(meta)) {
    planning_export_add_meta(entry, meta);
    return;
  }
  planningSync.exportWaiting = 1;
  planningSync.exportRequestToken = ++planningImportToken;
  if (!planningSync.exportRequestToken) planningSync.exportRequestToken = ++planningImportToken;
  sb_meta(type, id, planning_export_meta, (void *)(uintptr_t)planningSync.exportRequestToken);
}
static int planning_origin_in_progress(const cJSON *entry) {
  const cJSON *state = cJSON_GetObjectItemCaseSensitive(entry, "state");
  double offset = js_num(state, "timeOffset", 0), duration = js_num(state, "duration", 0);
  return offset > 0 && duration > 0 && offset < duration * 0.96;
}
static void planning_export_start(void) {
  /* This is a one-way transition out of local progress export. Do not let a
   * completed progress scan re-enter this stage on subsequent main-loop ticks. */
  planningSync.progressExportScanning = 0;
  planningSync.progressExportWalk = NULL;
  if (!planningSync.active || planningSync.exportResolving || planningSync.exporting) return;
  cJSON_Delete(planningSync.exportEntries);
  cJSON_Delete(planningSync.exportQueuedEntries);
  cJSON_Delete(planningSync.exportMovies);
  cJSON_Delete(planningSync.exportShows);
  planningSync.exportEntries = cJSON_CreateArray();
  planningSync.exportQueuedEntries = cJSON_CreateArray();
  planningSync.exportMovies = cJSON_CreateArray();
  planningSync.exportShows = cJSON_CreateArray();
  if (!planningSync.exportEntries || !planningSync.exportQueuedEntries ||
      !planningSync.exportMovies || !planningSync.exportShows) {
    planning_sync_finish(0); return;
  }
  cJSON *library = lib_all(), *entry;
  unsigned long long deadline = wetrakr_tick_deadline();
  cJSON_ArrayForEach(entry, library) {
    if (wetrakr_tick_expired(deadline)) break;
    if (js_bool(entry, "removed", 1)) continue;
    const char *type = js_str(entry, "type", "movie");
    if (strcmp(type, "movie") && strcmp(type, "series")) continue;
    Item it; memset(&it, 0, sizeof it);
    snprintf(it.id, sizeof it.id, "%s", js_str(entry, "_id", ""));
    snprintf(it.type, sizeof it.type, "%s", type);
    if (!it.id[0] || lib_item_watched(&it) || !lib_wetrakr_planning_wanted(entry) ||
        lib_wetrakr_drop_waiting(type, it.id)) continue;
    /* Only explicit local My List additions are exported. Scanning every
     * unwatched Library item can move remote statuses into Planning or resurrect
     * a title that the user removed from Planning on another device. */
    /* Origin's Continue Watching entries are not Planning entries. Even if a
     * scrobble has not reached WeTrakr yet, never re-add an in-progress title. */
    if (planning_origin_in_progress(entry)) {
      planningSync.exportSkipped++;
      planningSync.exportSkippedOriginProgress++;
      SB_DEBUG_LOG( "[wetrakr-sync] skip Planning export; Origin Continue Watching: %s (%s)\n",
              js_str(entry, "name", "(untitled)"), it.id);
      continue;
    }
    cJSON *candidate = cJSON_CreateObject();
    if (!candidate) { planning_sync_finish(0); return; }
    cJSON_AddStringToObject(candidate, "id", it.id);
    cJSON_AddStringToObject(candidate, "type", type);
    cJSON_AddStringToObject(candidate, "name", js_str(entry, "name", ""));
    cJSON_AddItemToArray(planningSync.exportEntries, candidate);
    planningSync.exportCandidates++;
    /* Keep outbound batches bounded for the TV and the API. Remaining explicit
     * additions retain their durable marker and are handled by the next pass. */
    if (planningSync.exportCandidates >= 128) break;
  }
  SB_DEBUG_LOG( "[wetrakr-sync] Resolving external IDs for %zu explicit My List additions\n",
          planningSync.exportCandidates);
  planningSync.exportResolving = 1;
}
static void planning_import_tick(void) {
  if (!planningSync.active || !planningSync.importing || planningSync.importWaiting) return;
  unsigned long long deadline = wetrakr_tick_deadline();
  for (;;) {
    if (wetrakr_tick_expired(deadline)) return;
    cJSON *rows = planningSync.importTarget == 0 ? planningSync.movies : planningSync.shows;
    int count = cJSON_GetArraySize(rows);
    if (planningSync.importIndex >= count) {
      if (planningSync.importTarget == 0) {
        planningSync.importTarget = 1;
        planningSync.importIndex = 0;
        continue;
      }
      planningSync.importing = 0;
      planningSync.progressImporting = 1;
      planningSync.progressTarget = 0;
      planningSync.progressIndex = 0;
      planningSync.progressBatch = cJSON_CreateArray();
      if (!planningSync.progressBatch) { planning_sync_finish(0); return; }
      SB_DEBUG_LOG("[wetrakr-progress] applying remote Playing positions\n");
      return;
    }
    const cJSON *entry = cJSON_GetArrayItem(rows, planningSync.importIndex++);
    char id[64];
    if (!planning_entry_id(entry, id, sizeof id)) {
      planningSync.unresolved++;
      continue;
    }
    const char *type = planningSync.importTarget == 0 ? "movie" : "series";
    if (planning_library_has_alias(id)) {
      planningSync.alreadyPresent++;
      continue;
    }
    planningSync.importWaiting = 1;
    planningSync.importRequestToken = ++planningImportToken;
    if (!planningSync.importRequestToken) planningSync.importRequestToken = ++planningImportToken;
    sb_meta(type, id, planning_import_meta, (void *)(uintptr_t)planningSync.importRequestToken);
    return; /* callbacks may be synchronous; advance on a later tick to bound stack depth */
  }
}

static void progress_meta_answer(cJSON *meta, void *ud) {
  unsigned token = (unsigned)(uintptr_t)ud;
  if (!planning_sync_current() || !planningSync.progressImporting || !planningSync.progressWaiting ||
      token != planningSync.progressRequestToken) return;
  /* Metadata may answer from disk and then refresh from the network. The first
   * answer is sufficient to map season/episode coordinates for this pass. */
  planningSync.progressWaiting = 0;
  planningSync.progressRequestToken = 0;
  planningSync.progressMeta = cJSON_IsObject(meta) ? meta : NULL;
  planningSync.progressMetaReady = 1;
  planningSync.progressMetaFailed = !cJSON_IsObject(meta);
}

static int progress_batch_add(const cJSON *update) {
  if (!cJSON_IsObject(update) || !planningSync.progressBatch) return 0;
  const char *id = js_str(update, "_id", "");
  if (!id[0]) return 0;
  cJSON *old;
  int is_series = !strcmp(js_str(update, "type", ""), "series");
  cJSON_ArrayForEach(old, planningSync.progressBatch) {
    if (is_series && !strcmp(js_str(old, "type", ""), "series") &&
        strcmp(js_str(old, "_id", ""), id)) return 2; /* flush before another large series record */
    if (strcmp(js_str(old, "_id", ""), id)) continue;
    int newer = wetrakr_progress_remote_is_newer(js_str(update, "lastWatched", ""),
                                                  js_str(old, "lastWatched", ""));
    if (newer < 0) return 0;
    if (newer) {
      cJSON *copy = cJSON_Duplicate(update, 1);
      if (!copy || !cJSON_ReplaceItemViaPointer(planningSync.progressBatch, old, copy)) {
        cJSON_Delete(copy); return 0;
      }
    }
    return 1;
  }
  cJSON *copy = cJSON_Duplicate(update, 1);
  if (!copy || !cJSON_AddItemToArray(planningSync.progressBatch, copy)) {
    cJSON_Delete(copy); return 0;
  }
  return 1;
}

static int progress_flush_batch(void) {
  if (!planningSync.progressBatch || !cJSON_GetArraySize(planningSync.progressBatch)) return 1;
  int applied = lib_history_apply_progress_batch(planningSync.progressBatch);
  if (applied < 0) {
    fprintf(stderr, "[wetrakr-progress] local progress batch could not be persisted; it will be fetched again\n");
    return 0;
  }
  planningSync.progressImported += (size_t)applied;
  cJSON_Delete(planningSync.progressBatch);
  planningSync.progressBatch = cJSON_CreateArray();
  return planningSync.progressBatch != NULL;
}

static int progress_meta_runtime_minutes(const cJSON *meta, int episode, int season, int episode_number) {
  const cJSON *runtime = NULL;
  if (episode) {
    const cJSON *videos = js_arr(meta, "videos"), *video;
    cJSON_ArrayForEach(video, videos) {
      if ((int)js_num(video, "season", -1) == season &&
          (int)js_num(video, "episode", -1) == episode_number) {
        runtime = cJSON_GetObjectItemCaseSensitive(video, "runtime");
        break;
      }
    }
  }
  if (!runtime) runtime = cJSON_GetObjectItemCaseSensitive(meta, "runtime");
  char value[64] = "";
  if (cJSON_IsString(runtime)) snprintf(value, sizeof value, "%s", runtime->valuestring);
  else if (cJSON_IsNumber(runtime)) snprintf(value, sizeof value, "%g", runtime->valuedouble);
  return value[0] ? sb_runtime_min(value) : 0;
}

static int progress_make_update(const cJSON *row, const cJSON *meta, const char *origin_id,
                                cJSON **out) {
  WetrakrProgressPoint point;
  int episode = planningSync.progressTarget == 1;
  if (!(episode ? wetrakr_progress_parse_episode(row, &point) : wetrakr_progress_parse_movie(row, &point)))
    return 0;
  if (point.duration_ms <= 0.0) {
    int minutes = progress_meta_runtime_minutes(meta, episode, point.season_number, point.episode_number);
    if (!minutes || !wetrakr_progress_set_runtime_seconds(&point, (double)minutes * 60.0)) return 0;
  }
  char video_id[WETRAKR_PROGRESS_VIDEO_CAP];
  if (!episode) {
    snprintf(video_id, sizeof video_id, "%s", origin_id);
  } else if (!wetrakr_progress_episode_video_id(meta, point.season_number,
                                                point.episode_number,
                                                video_id, sizeof video_id)) {
    /* Origin resumes episodes by the provider's actual video ID. A fabricated
     * parent:season:episode key is not guaranteed to resolve in playback. */
    return 0;
  }
  cJSON *u = cJSON_CreateObject();
  if (!u || !cJSON_AddStringToObject(u, "_id", origin_id) ||
      !cJSON_AddStringToObject(u, "type", episode ? "series" : "movie") ||
      !cJSON_AddStringToObject(u, "video_id", video_id) ||
      !cJSON_AddNumberToObject(u, "position_ms", point.position_ms) ||
      !cJSON_AddNumberToObject(u, "duration_ms", point.duration_ms) ||
      !cJSON_AddStringToObject(u, "lastWatched", point.tracked_at)) {
    cJSON_Delete(u); return 0;
  }
  *out = u;
  return 1;
}

static int progress_import_resolved(const cJSON *row, const cJSON *meta, const char *origin_id) {
  if (!origin_id || !*origin_id || !lib_get(origin_id)) return 0;
  if (planningSync.progressTarget == 1 && !meta) return 2;
  lib_history_title_details(origin_id, meta); /* (without a name it is not in Continue Watching) */
  cJSON *update = NULL;
  if (!progress_make_update(row, meta, origin_id, &update)) return 0;
  int ok = progress_batch_add(update);
  if (ok == 2) {
    if (!progress_flush_batch()) { cJSON_Delete(update); return -1; }
    ok = progress_batch_add(update);
  }
  cJSON_Delete(update);
  return ok == 1 ? 1 : -1;
}
static int progress_import_one(const cJSON *row, const cJSON *meta, const char *known_origin_id) {
  int episode = planningSync.progressTarget == 1;
  WetrakrProgressPoint point;
  if (!(episode ? wetrakr_progress_parse_episode(row, &point) : wetrakr_progress_parse_movie(row, &point)))
    return 0;
  char origin_id[128] = "";
  if (known_origin_id && *known_origin_id) snprintf(origin_id, sizeof origin_id, "%s", known_origin_id);
  else {
    int resolved = lib_history_resolve_id(episode ? "series" : "movie", point.ids,
                                          origin_id, sizeof origin_id);
    if (resolved == WETRAKR_RESOLVE_PENDING) return 2;
    if (resolved != WETRAKR_RESOLVE_FOUND) return 0;
  }
  return progress_import_resolved(row, meta, origin_id);
}

static void progress_export_keep(void) {
  const cJSON *at = planningSync.progressExportWalk;
  snprintf(planningSync.progressExportNext, sizeof planningSync.progressExportNext, "%s", at && at->string ? at->string : "");
}
static void planning_progress_start_export(void) {
  if (!progress_flush_batch()) { planning_sync_finish(0); return; }
  /* The positions taken in reach the disk with store_pump(), on the writer
   * thread: waiting for a TV's flash here held the picture for up to 2.3 s,
   * also when nothing had been taken in. Lost in a power cut, they are newer
   * on WeTrakr still and are taken in again. */
  planningSync.progressImporting = 0;
  planningSync.progressExportScanning = 1;
  planningSync.progressExportWalk = lib_all() ? lib_all()->child : NULL;
  progress_export_keep();
  planningSync.progressMetaWarmCount = 0;
  planningSync.progressUpload = cJSON_CreateObject();
  planningSync.progressUploadMovies = cJSON_CreateArray();
  planningSync.progressUploadShows = cJSON_CreateArray();
  if (!planningSync.progressUpload || !planningSync.progressUploadMovies || !planningSync.progressUploadShows) {
    planning_sync_finish(0); return;
  }
  SB_DEBUG_LOG("[wetrakr-progress] remote positions applied=%zu skipped=%zu from movies=%zu episodes=%zu; checking saved local resume positions\n",
               planningSync.progressImported, planningSync.progressSkipped,
               planningSync.playingMovieCount, planningSync.playingEpisodeCount);
}

static void planning_progress_tick(void) {
  if (!planning_sync_current() || !planningSync.progressImporting || planningSync.progressWaiting ||
      planningSync.progressMissingActive) return;
  /* Never replace a live local player's resume point. A paused player is safe:
   * the remote timestamp comparison still decides which saved position wins. */
  if (player_open() && !player_paused()) {
    planningSync.progressSkipped += (size_t)(cJSON_GetArraySize(planningSync.playingMovies) +
                                               cJSON_GetArraySize(planningSync.playingEpisodes));
    planning_progress_start_export();
    return;
  }
  if (planningSync.progressMetaReady) {
    const cJSON *row = planningSync.progressPendingRow;
    const cJSON *meta = planningSync.progressMeta;
    const char *origin_id = planningSync.progressPendingOriginId;
    int result = 0;
    if (row && origin_id[0] && (!planningSync.progressMetaFailed || planningSync.progressTarget == 0))
      result = progress_import_resolved(row, meta, origin_id);
    planningSync.progressMetaReady = 0;
    planningSync.progressPendingRow = NULL;
    planningSync.progressPendingOriginId[0] = 0;
    planningSync.progressMeta = NULL;
    planningSync.progressMetaFailed = 0;
    if (result <= 0) planningSync.progressSkipped++;
  }
  unsigned long long deadline = wetrakr_tick_deadline();
  int budget = 8;
  while (budget-- > 0) {
    if (wetrakr_tick_expired(deadline)) return;
    cJSON *rows = planningSync.progressTarget == 0 ? planningSync.playingMovies : planningSync.playingEpisodes;
    int count = cJSON_GetArraySize(rows);
    if (planningSync.progressIndex >= count) {
      if (planningSync.progressTarget == 0) {
        planningSync.progressTarget = 1;
        planningSync.progressIndex = 0;
        continue;
      }
      /* After all remote Playing rows have been scanned, import any titles that
       * were missing from the local Library so their resume positions can be
       * applied on a second pass. Only then move to exporting local paused
       * positions. */
      if (!planningSync.progressMissingDone &&
          planningSync.progressMissingItems &&
          cJSON_GetArraySize(planningSync.progressMissingItems) > 0) {
        planningSync.progressMissingIndex = 0;
        planningSync.progressMissingWaiting = 0;
        planningSync.progressMissingRequestToken = 0;
        planningSync.progressMissingActive = 1;
        return;
      }
      planning_progress_start_export();
      return;
    }
    const cJSON *row = cJSON_GetArrayItem(rows, planningSync.progressIndex++);
    WetrakrProgressPoint point;
    int episode = planningSync.progressTarget == 1;
    if (!(episode ? wetrakr_progress_parse_episode(row, &point) : wetrakr_progress_parse_movie(row, &point))) {
      planningSync.progressSkipped++;
      continue;
    }
    char origin_id[128] = "";
    int resolved = lib_history_resolve_id(episode ? "series" : "movie", point.ids,
                                          origin_id, sizeof origin_id);
    if (resolved == WETRAKR_RESOLVE_PENDING) {
      planningSync.progressIndex--;
      return;
    }
    /* The remote Playing title is known to WeTrakr but not yet in the local
     * Library. Queue it for import so its resume position can be applied once
     * there is a record of it here: it is not added to My List. One the viewer
     * removed has a record still, and the apply step decides on it. */
    if (resolved == WETRAKR_RESOLVE_MISSING && place_leaves(row, episode, "")) continue;
    if (resolved == WETRAKR_RESOLVE_MISSING && !planningSync.progressMissingDone &&
        planning_entry_id(episode ? cJSON_GetObjectItemCaseSensitive(row, "show") : row,
                          origin_id, sizeof origin_id)) {
      cJSON *missing = cJSON_CreateObject();
      cJSON *ids = missing ? cJSON_Duplicate(point.ids, 1) : NULL;
      if (ids && !cJSON_AddItemToObject(missing, "ids", ids)) cJSON_Delete(ids);
      if (missing &&
          cJSON_AddStringToObject(missing, "_id", origin_id) &&
          cJSON_AddStringToObject(missing, "type", episode ? "series" : "movie") &&
          cJSON_AddItemToArray(planningSync.progressMissingItems, missing))
        missing = NULL;
      cJSON_Delete(missing);
      continue; /* (counted when the rows are walked again) */
    }
    if (resolved != WETRAKR_RESOLVE_FOUND) {
      planningSync.progressSkipped++;
      continue;
    }
    if (place_leaves(row, episode, origin_id)) continue;
    const cJSON *meta = sb_meta_cached(episode ? "series" : "movie", origin_id);
    if ((!episode && point.duration_ms > 0.0 && js_str(lib_get(origin_id), "name", "")[0]) || meta) {
      int result = progress_import_one(row, meta, origin_id);
      if (result <= 0) planningSync.progressSkipped++;
      if (cJSON_GetArraySize(planningSync.progressBatch) >= 16 && !progress_flush_batch()) {
        planning_sync_finish(0); return;
      }
      continue;
    }
    /* Episode metadata is needed for the provider's real video ID. Movie
     * metadata is fetched only when the API omits runtime_seconds, or the
     * title has no name here yet. */
    planningSync.progressPendingRow = row;
    snprintf(planningSync.progressPendingOriginId, sizeof planningSync.progressPendingOriginId, "%s", origin_id);
    planningSync.progressWaiting = 1;
    planningSync.progressRequestToken = ++planningImportToken;
    if (!planningSync.progressRequestToken) planningSync.progressRequestToken = ++planningImportToken;
    sb_meta(episode ? "series" : "movie", origin_id, progress_meta_answer,
            (void *)(uintptr_t)planningSync.progressRequestToken);
    return;
  }
}

/* Metadata callback for a remote Playing title the library has no record of. Once the title is kept here (not in My List), a later progress pass applies its
 * resume position. */
static void progress_missing_meta_answer(cJSON *meta, void *ud) {
  unsigned token = (unsigned)(uintptr_t)ud;
  if (!planning_sync_current() || !planningSync.progressMissingWaiting ||
      token != planningSync.progressMissingRequestToken) return;
  planningSync.progressMissingWaiting = 0;
  planningSync.progressMissingRequestToken = 0;
  const cJSON *entry = cJSON_GetArrayItem(planningSync.progressMissingItems,
                                          planningSync.progressMissingIndex - 1);
  const char *type = entry ? js_str(entry, "type", "movie") : "";
  if (!cJSON_IsObject(meta)) {
    /* Metadata unavailable: the index already advanced past this entry; the next
     * tick will continue with the following item. */
    return;
  }
  Item it;
  sb_fill_item(&it, meta, type);
  if (!it.id[0] || !it.name[0] || (strcmp(it.type, "movie") && strcmp(it.type, "series"))) {
    return;
  }
  /* It is here for its place, not because the viewer saved it: Continue Watching
   * shows it, My List does not. */
  char id[128];
  int added = lib_history_title_new(type, js_str(entry, "_id", ""),
                                    cJSON_GetObjectItemCaseSensitive(entry, "ids"), &it, id, sizeof id);
  if (added == 1) {
    SB_DEBUG_LOG("[wetrakr-progress] imported missing Playing %s: %s (%s)\n",
                 it.type, it.name, it.id);
  } else {
    SB_DEBUG_LOG("[wetrakr-progress] missing Playing %s already present: %s\n",
                 it.type, it.id);
  }
}

/* Import remote Playing titles that are missing from the local Library. Runs one
 * metadata resolution per tick, bounded by the main-loop budget. When complete,
 * sets progressMissingDone so the progress import pass can run again and apply
 * resume positions to the newly imported titles. */
static void progress_missing_done(void) {
  planningSync.progressMissingDone = 1;
  planningSync.progressMissingActive = 0;
  cJSON_Delete(planningSync.progressMissingItems);
  planningSync.progressMissingItems = NULL;
  /* The Playing rows are walked once more, for the titles just added. */
  planningSync.progressTarget = 0;
  planningSync.progressIndex = 0;
}
static void planning_progress_import_missing_tick(void) {
  if (!planning_sync_current() || !planningSync.progressMissingActive) return;
  int count = cJSON_GetArraySize(planningSync.progressMissingItems);
  if (planningSync.progressMissingIndex >= count) {
    progress_missing_done();
    return;
  }
  if (planningSync.progressMissingWaiting) return;
  int known = library_known(time(NULL), &planningSync.progressUnknownSince);
  if (!known) return;
  if (known < 0) { progress_missing_done(); return; } /* (the next pass finds them again) */
  unsigned long long deadline = wetrakr_tick_deadline();
  int budget = 8;
  while (budget-- > 0) {
    if (wetrakr_tick_expired(deadline)) return;
    if (planningSync.progressMissingIndex >= count) {
      progress_missing_done();
      return;
    }
    cJSON *entry = cJSON_GetArrayItem(planningSync.progressMissingItems,
                                      planningSync.progressMissingIndex);
    const char *id = js_str(entry, "_id", "");
    const char *type = js_str(entry, "type", "movie");
    if (!id[0] || (strcmp(type, "movie") && strcmp(type, "series"))) {
      planningSync.progressMissingIndex++;
      continue;
    }
    /* Skip if the title was already imported by a previous pass or race. */
    if (lib_get(id) || planning_library_has_alias(id)) {
      planningSync.progressMissingIndex++;
      continue;
    }
    planningSync.progressMissingWaiting = 1;
    planningSync.progressMissingRequestToken = ++planningImportToken;
    if (!planningSync.progressMissingRequestToken)
      planningSync.progressMissingRequestToken = ++planningImportToken;
    planningSync.progressMissingIndex++;
    sb_meta(type, id, progress_missing_meta_answer,
            (void *)(uintptr_t)planningSync.progressMissingRequestToken);
    return;
  }
}

static cJSON *progress_meta_ids(const cJSON *meta) {
  cJSON *ids = cJSON_CreateObject();
  if (!ids) return NULL;
  const char *imdb = js_str(meta, "imdb_id", "");
  long tmdb = planning_meta_id(meta, "tmdb_id"), tvdb = planning_meta_id(meta, "tvdb_id");
  if (sb_is_imdb(imdb)) cJSON_AddStringToObject(ids, "imdb", imdb);
  if (tmdb) cJSON_AddNumberToObject(ids, "tmdb", tmdb);
  if (tvdb) cJSON_AddNumberToObject(ids, "tvdb", tvdb);
  if (!cJSON_GetArraySize(ids)) { cJSON_Delete(ids); return NULL; }
  return ids;
}

static int progress_local_episode(const cJSON *meta, const char *origin_id, const char *video_id,
                                  int *season, int *episode) {
  const cJSON *videos = cJSON_GetObjectItemCaseSensitive(meta, "videos"), *v;
  cJSON_ArrayForEach(v, videos) {
    if (strcmp(js_str(v, "id", ""), video_id)) continue;
    const cJSON *sn = cJSON_GetObjectItemCaseSensitive(v, "season");
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(v, "episode");
    if (!cJSON_IsNumber(sn) || !cJSON_IsNumber(en) || sn->valuedouble < 0 || en->valuedouble < 1) return 0;
    *season = (int)sn->valuedouble; *episode = (int)en->valuedouble; return 1;
  }
  size_t n = strlen(origin_id);
  if (strncmp(video_id, origin_id, n) || video_id[n] != ':') return 0;
  const char *p = video_id + n + 1, *colon = strchr(p, ':');
  if (!colon || !colon[1]) return 0;
  char a[12]; size_t an = (size_t)(colon - p);
  if (!an || an >= sizeof a) return 0;
  memcpy(a, p, an); a[an] = 0;
  char *end = NULL; long sn = strtol(a, &end, 10);
  if (!end || *end || sn < 0 || sn > 999) return 0;
  long en = strtol(colon + 1, &end, 10);
  if (!end || *end || en < 1 || en > 9999) return 0;
  *season = (int)sn; *episode = (int)en; return 1;
}

static int progress_remote_blocks_upload(const cJSON *meta, int episode, int season, int ep,
                                         const char *local_at) {
  const cJSON *row, *playback;
  if (!episode) {
    cJSON_ArrayForEach(row, planningSync.playingMovies) {
      if (!planning_ids_match(cJSON_GetObjectItemCaseSensitive(row, "ids"), meta)) continue;
      playback = cJSON_GetObjectItemCaseSensitive(row, "playback");
      if (!strcmp(js_str(playback, "status", ""), "playing")) return 1;
      const char *remote_at = js_str(playback, "tracked_at", "");
      int local_newer = wetrakr_progress_remote_is_newer(local_at, remote_at);
      return local_newer != 1; /* malformed or equal/newer remote data is never overwritten */
    }
    return 0;
  }
  cJSON_ArrayForEach(row, planningSync.playingEpisodes) {
    const cJSON *show = cJSON_GetObjectItemCaseSensitive(row, "show");
    if (!planning_ids_match(cJSON_GetObjectItemCaseSensitive(show, "ids"), meta) ||
        (int)js_num(row, "season_number", -1) != season ||
        (int)js_num(row, "number", -1) != ep) continue;
    playback = cJSON_GetObjectItemCaseSensitive(row, "playback");
    if (!strcmp(js_str(playback, "status", ""), "playing")) return 1;
    const char *remote_at = js_str(playback, "tracked_at", "");
    int local_newer = wetrakr_progress_remote_is_newer(local_at, remote_at);
    return local_newer != 1;
  }
  return 0;
}

static int progress_upload_add_movie(const cJSON *meta, const cJSON *state, const char *local_at,
                                     double progress) {
  if (progress_remote_blocks_upload(meta, 0, 0, 0, local_at)) return 0;
  cJSON *ids = progress_meta_ids(meta);
  cJSON *item = ids ? wetrakr_progress_paused_item(ids, progress, local_at) : NULL;
  cJSON_Delete(ids);
  if (!item || !cJSON_AddItemToArray(planningSync.progressUploadMovies, item)) {
    cJSON_Delete(item); return 0;
  }
  (void)state;
  planningSync.progressUploadCount++;
  return 1;
}

static int progress_upload_add_episode(const cJSON *meta, const cJSON *state, const char *origin_id,
                                       const char *local_at, double progress) {
  int season = 0, episode = 0;
  if (!progress_local_episode(meta, origin_id, js_str(state, "video_id", ""), &season, &episode) ||
      progress_remote_blocks_upload(meta, 1, season, episode, local_at)) return 0;
  cJSON *ids = progress_meta_ids(meta);
  cJSON *show = ids ? wetrakr_progress_paused_episode_show(ids, season, episode, progress, local_at) : NULL;
  cJSON_Delete(ids);
  if (!show || !cJSON_AddItemToArray(planningSync.progressUploadShows, show)) {
    cJSON_Delete(show); return 0;
  }
  planningSync.progressUploadCount++;
  return 1;
}

static size_t progress_count_items(const cJSON *v) {
  if (!v) return 0;
  if (cJSON_IsArray(v) || cJSON_IsObject(v)) {
    size_t n = 0; const cJSON *child;
    cJSON_ArrayForEach(child, v) n += progress_count_items(child);
    return n;
  }
  return 1;
}

static int progress_retry_after(const char *headersText) {
  if (!headersText) return 0;
  const char *p = headersText;
  while (*p) {
    const char *e = strstr(p, "\r\n");
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if (n > 12 && !strncasecmp(p, "Retry-After:", 12)) {
      const char *v = p + 12;
      while (v < p + n && (*v == ' ' || *v == '\t')) v++;
      int seconds = 0;
      if (v == p + n) return 0;
      for (; v < p + n; v++) {
        if (*v < '0' || *v > '9' || seconds > 86400) return 0;
        seconds = seconds * 10 + (*v - '0');
      }
      return seconds > 0 && seconds <= 86400 ? seconds : 0;
    }
    if (!e) break;
    p = e + 2;
  }
  return 0;
}

static void progress_upload_answer(int status, const unsigned char *body, size_t len,
                                   const char *responseHeaders, void *ud) {
  (void)len; (void)ud;
  if (!planning_sync_current() || !planningSync.progressUploadWaiting) return;
  planningSync.progressUploadWaiting = 0;
  if (status == 401) expiresAt = time(NULL); /* use the existing refresh flow */
  if (status == 429) {
    int retry = progress_retry_after(responseHeaders);
    int progress_only = planningSync.progressOnly;
    planning_sync_finish(0);
    if (retry > 0) {
      if (progress_only) planningSyncProgressRetryAt = time(NULL) + retry;
      else planningSyncNextAt = time(NULL) + retry;
    }
    fprintf(stderr, "[wetrakr-progress] API rate limited paused-position upload; retry in %d seconds\n",
            retry > 0 ? retry : 300);
    return;
  }
  if (status < 200 || status >= 300) {
    fprintf(stderr, "[wetrakr-progress] paused-position upload failed: HTTP %d; local resume points retained\n", status);
    int progress_only = planningSync.progressOnly;
    planning_sync_finish(0);
    if (status == 409) {
      if (progress_only) planningSyncProgressRetryAt = time(NULL) + 60;
      else planningSyncNextAt = time(NULL) + 60;
    }
    return;
  }
  cJSON *reply = net_json(body);
  if (!cJSON_IsObject(reply)) {
    net_json_free(reply);
    fprintf(stderr, "[wetrakr-progress] paused-position response was invalid; local resume points retained\n");
    planning_sync_finish(0); return;
  }
  size_t missing = progress_count_items(cJSON_GetObjectItemCaseSensitive(reply, "notFound"));
  size_t errors = progress_count_items(cJSON_GetObjectItemCaseSensitive(reply, "errored"));
  planningSync.progressUploadRejected += missing + errors;
  fprintf(stderr, "[wetrakr-progress] paused-position upload response: HTTP %d submitted=%zu not-found=%zu errored=%zu\n",
          status, planningSync.progressUploadCount, missing, errors);
  net_json_free(reply);

  /* The Library is the durable source of local resume state. Continue with the
   * next bounded batch; accepted entries disappear from consideration on the
   * next sync because their remote tracked_at is now equal/newer. */
  cJSON_Delete(planningSync.progressUpload);
  planningSync.progressUpload = cJSON_CreateObject();
  planningSync.progressUploadMovies = cJSON_CreateArray();
  planningSync.progressUploadShows = cJSON_CreateArray();
  planningSync.progressUploadCount = 0;
  if (!planningSync.progressUpload || !planningSync.progressUploadMovies || !planningSync.progressUploadShows) {
    planning_sync_finish(0); return;
  }
  planningSync.progressExportScanning = 1;
}

static void planning_progress_after_uploads(void) {
  planningSync.progressExportScanning = 0;
  planningSync.progressExportWalk = NULL;
  if (planningSync.progressOnly) planning_sync_finish(1);
  else planning_export_start();
}
static void planning_progress_upload_submit(void) {
  /* Stop this scan before submitting its batch. A successful response explicitly
   * starts the next bounded scan; a zero-sized batch advances only once. */
  planningSync.progressExportScanning = 0;
  if (!planningSync.progressUploadCount) { planning_progress_after_uploads(); return; }
  if (!outboxScopeReady || !activeOutboxScope[0]) {
    /* The history worker finds the account out, and waits for this pass: the pass goes on without
     * the upload, and only the places are asked for again. */
    fprintf(stderr, "[wetrakr-progress] upload deferred until WeTrakr account scope is known\n");
    planningSync.progressUploadDeferred = 1;
    planning_progress_after_uploads(); return;
  }
  if (player_open() && !player_paused()) {
    fprintf(stderr, "[wetrakr-progress] upload deferred while local playback is active\n");
    planning_progress_after_uploads(); return;
  }
  if (cJSON_GetArraySize(planningSync.progressUploadMovies)) {
    if (!cJSON_AddItemToObject(planningSync.progressUpload, "movies", planningSync.progressUploadMovies)) {
      planning_sync_finish(0); return;
    }
    planningSync.progressUploadMovies = NULL;
  } else {
    cJSON_Delete(planningSync.progressUploadMovies);
    planningSync.progressUploadMovies = NULL;
  }
  if (cJSON_GetArraySize(planningSync.progressUploadShows)) {
    if (!cJSON_AddItemToObject(planningSync.progressUpload, "shows", planningSync.progressUploadShows)) {
      planning_sync_finish(0); return;
    }
    planningSync.progressUploadShows = NULL;
  } else {
    cJSON_Delete(planningSync.progressUploadShows);
    planningSync.progressUploadShows = NULL;
  }
  char *body = cJSON_PrintUnformatted(planningSync.progressUpload);
  if (!body) { planning_sync_finish(0); return; }
  char h[WETRAKR_TOKEN_MAX + 640];
  headers(h, sizeof h, accessToken);
  /* The public WeTrakr API does not document an Idempotency-Key header. Paused
   * tracking writes are naturally repeatable: the same paused_at/status updates
   * the existing session, and the next Playing fetch confirms the saved marker. */
  planningSync.progressUploadWaiting = 1;
  planningSync.progressUploadSent += planningSync.progressUploadCount;
  unsigned req = net_post_hdr_ex(WETRAKR_API "/sync/tracking", body, "application/json", h, 20000,
                                 progress_upload_answer, NULL);
  memset(body, 0, strlen(body)); free(body);
  if (!req) { planningSync.progressUploadWaiting = 0; planning_sync_finish(0); }
}

static void progress_cut_answer(int status, const unsigned char *body, size_t len, const char *responseHeaders, void *ud) {
  (void)len; (void)ud;
  if (!planning_sync_current() || !planningSync.progressUploadWaiting) return;
  planningSync.progressUploadWaiting = 0;
  if (status == 401) expiresAt = time(NULL); /* use the existing refresh flow */
  cJSON *reply = status >= 200 && status < 300 ? net_json(body) : NULL;
  /* What was not taken out is in the list still when it is read again, and asked for again then. */
  fprintf(stderr, "[wetrakr-progress] taken out of WeTrakr's Continue Watching: HTTP %d asked=%d not-found=%zu errored=%zu\n",
          status, planningSync.progressCuts, progress_count_items(cJSON_GetObjectItemCaseSensitive(reply, "notFound")),
          progress_count_items(cJSON_GetObjectItemCaseSensitive(reply, "errored")));
  net_json_free(reply);
  if (status == 401 || status == 429) {
    int retry = progress_retry_after(responseHeaders), progress_only = planningSync.progressOnly;
    planning_sync_finish(0);
    if (retry > 0) {
      if (progress_only) planningSyncProgressRetryAt = time(NULL) + retry;
      else planningSyncNextAt = time(NULL) + retry;
    }
    return;
  }
  planningSync.progressExportScanning = 1;
}
/* 1: the request is on its way, and the places here are looked at after its answer */
static int progress_cut_submit(void) {
  cJSON *ask = planningSync.progressCut;
  planningSync.progressCut = NULL;
  char *body = ask ? cJSON_PrintUnformatted(ask) : NULL;
  cJSON_Delete(ask);
  if (!body) return 0;
  char h[WETRAKR_TOKEN_MAX + 640];
  headers(h, sizeof h, accessToken);
  planningSync.progressExportScanning = 0;
  planningSync.progressUploadWaiting = 1;
  unsigned req = net_post_hdr_ex(WETRAKR_API "/sync/tracking/remove", body, "application/json", h, 20000,
                                 progress_cut_answer, NULL);
  free(body);
  if (req) return 1;
  planningSync.progressUploadWaiting = 0;
  planningSync.progressExportScanning = 1;
  return 0;
}

static void planning_progress_export_tick(void) {
  if (!planning_sync_current() || !planningSync.progressExportScanning) return;
  if (planningSync.progressCut && progress_cut_submit()) return;
  if (player_open() && !player_paused()) {
    planning_progress_upload_submit(); return;
  }
  unsigned long long deadline = wetrakr_tick_deadline();
  int budget = 32;
  /* (a title that is gone ends the pass: the next one has the rest) */
  planningSync.progressExportWalk = planningSync.progressExportNext[0]
      ? cJSON_GetObjectItemCaseSensitive(lib_all(), planningSync.progressExportNext) : NULL;
  while (budget-- > 0 && planningSync.progressExportWalk) {
    if (wetrakr_tick_expired(deadline)) return;
    const cJSON *entry = planningSync.progressExportWalk;
    planningSync.progressExportWalk = planningSync.progressExportWalk->next;
    progress_export_keep();
    /* What Continue Watching shows, saved in My List or only played. */
    if ((js_bool(entry, "removed", 1) && !js_bool(entry, "temp", 0)) || lib_cw_dismissed(entry)) continue;
    const char *type = js_str(entry, "type", ""), *id = js_str(entry, "_id", "");
    if ((strcmp(type, "movie") && strcmp(type, "series")) || !id[0]) continue;
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(entry, "state");
    const char *video_id = js_str(state, "video_id", ""), *last = js_str(state, "lastWatched", "");
    double offset = js_num(state, "timeOffset", 0), duration = js_num(state, "duration", 0);
    if (!video_id[0] || !wetrakr_sync_valid_iso8601(last) || duration < 60000.0 ||
        duration > 86400000.0 || offset <= 0 || offset >= duration * 0.96) continue;
    Item it; memset(&it, 0, sizeof it);
    snprintf(it.id, sizeof it.id, "%s", id); snprintf(it.type, sizeof it.type, "%s", type);
    if (place_gone(entry, video_id, last) || lib_item_watched(&it)) continue;
    const cJSON *meta = sb_meta_cached(type, id);
    if (!meta) {
      if (planningSync.progressMetaWarmCount < 4) {
        sb_meta_warm(type, id);
        planningSync.progressMetaWarmCount++;
      }
      continue;
    }
    double progress = offset * 100.0 / duration;
    if (progress <= 0 || progress >= 96) continue;
    int added = !strcmp(type, "movie") ?
      progress_upload_add_movie(meta, state, last, progress) :
      progress_upload_add_episode(meta, state, id, last, progress);
    (void)added;
    if (planningSync.progressUploadCount >= 64) {
      planning_progress_upload_submit(); return;
    }
  }
  if (!planningSync.progressExportWalk) planning_progress_upload_submit();
}

static void planning_sync_request_debounced(void) {
  /* Keep the request while offline, before initialization, or during token refresh.
   * The main-thread tick starts it once WeTrakr is ready; repeated changes coalesce. */
  planningSyncRequestedAt = time(NULL) + 3;
}

void wetrakr_library_changed(void) {
  if (!initialized || !wetrakr_connected()) return;
  /* Explicit My List additions need the full Planning pass. */
  planningSyncFullRequested = 1;
  planningSyncProgressOnlyRequested = 0;
  planning_sync_request_debounced();
}

void wetrakr_progress_changed(void) {
  if (!initialized || !wetrakr_connected()) return;
  /* A forced local save is a pause/close boundary. Fetch only Playing lists;
   * don't refetch Planning unless a separate full-sync request is pending. */
  if (!planningSyncFullRequested) planningSyncProgressOnlyRequested = 1;
  planning_sync_request_debounced();
}

/* The history is laid over the library whole once a week, else only what changed at WeTrakr: not marks lost here, or
 * titles whose copy from the account had none. "Sync WeTrakr now" and a new sign-in do it whole. */
static int historyAgain;
static double historyStartedAt; /* the history that is read or applied now: when that began (ms) */
#define WETRAKR_ARRIVED_S 60 /* (the device it was watched on may be telling WeTrakr itself) */
void wetrakr_marks_arrived(void) {
  if (!initialized || !wetrakr_connected() || historySyncRequestedAt) return;
  historySyncRequestedAt = time(NULL) + WETRAKR_ARRIVED_S;
}
void wetrakr_history_again(void) {
  historyAgain = 1;
  if (!historySyncRequestedAt) historySyncRequestedAt = time(NULL) + 5;
}
void wetrakr_sync_request(void) {
  tracking_status_cache_invalidate();
  planningSyncFullRequested = 1;
  planningSyncProgressOnlyRequested = 0;
  outboxScopeReady = 0;
  activeOutboxScope[0] = activeOutboxOrigin[0] = 0;
  planning_log_origin_identity("Origin account/profile switched; queueing Planning and watched-history refresh");
  planning_sync_request_debounced();
  historyAgain = 1;
  historySyncRequestedAt = time(NULL) + 3;
}

static void planning_sync_start_mode(int progress_only) {
  time_t now = time(NULL);
  if (planningSync.active || !wetrakr_connected() || refreshRequest || (expiresAt && now >= expiresAt - 600)) return;
  if (planningSyncRequestedAt && now >= planningSyncRequestedAt)
    planningSyncRequestedAt = 0;
  if (!progress_only) {
    planningSyncNextAt = now + 1800;
    planningSyncFullRequested = 0;
    planningSyncProgressOnlyRequested = 0;
    planningSyncProgressRetryAt = 0;
  } else {
    planningSyncProgressOnlyRequested = 0;
    planningSyncProgressRetryAt = 0;
  }
  memset(&planningSync, 0, sizeof planningSync);
  planningSync.progressOnly = progress_only;
  planningSync.target = progress_only ? 2 : 0;
  planningSync.movies = cJSON_CreateArray();
  planningSync.shows = cJSON_CreateArray();
  planningSync.playingMovies = cJSON_CreateArray();
  planningSync.playingEpisodes = cJSON_CreateArray();
  planningSync.droppedMovies = cJSON_CreateArray();
  planningSync.droppedShows = cJSON_CreateArray();
  planningSync.progressMissingItems = cJSON_CreateArray();
  if (!planningSync.movies || !planningSync.shows || !planningSync.playingMovies || !planningSync.playingEpisodes ||
      !planningSync.droppedMovies || !planningSync.droppedShows || !planningSync.progressMissingItems) {
    planning_sync_finish(0);
    return;
  }
  planningSync.active = 1;
  planningSync.page = 1;
  planningSync.generation = ++planningSyncGeneration;
  planningSync.accountGeneration = sb_account_generation();
  planning_log_origin_identity(progress_only ? "Starting Playing progress refresh" : "Starting Planning fetch");
  planning_sync_request();
}
void wetrakr_sync_start(void) { planning_sync_start_mode(0); }

static int history_origin_identity(char *out, size_t cap) {
  const char *id = sb_user_id();
  if (!id || !*id) return 0;
  if (acct_is_nuvio()) {
    int profile = nv_profile_current();
    if (profile <= 0) return 0;
    int n = snprintf(out, cap, "%s|profile:%d", id, profile);
    return n > 0 && (size_t)n < cap;
  }
  int n = snprintf(out, cap, "%s", id);
  return n > 0 && (size_t)n < cap;
}

/* "scope when": when that account's whole history is due again */
static int history_full_due(const char *scope, time_t now) {
  if (historyAgain)
    return 1;
  const char *kept = store_get(WETRAKR_FULL_KEY, "");
  size_t n = strlen(scope);
  if (strncmp(kept, scope, n) || kept[n] != ' ') return 1;
  time_t at = (time_t)strtoll(kept + n + 1, NULL, 10);
  return now >= at || at - now > WETRAKR_FULL_S;
}
static void history_full_next(const char *scope, time_t at) {
  char v[WETRAKR_HISTORY_WORKER_SCOPE_CAP + 32];
  snprintf(v, sizeof v, "%s %lld", scope, (long long)at);
  store_set(WETRAKR_FULL_KEY, v);
  store_remove("wetrakrHistoryFull");
  store_remove("wetrakrHistoryFull2");
  store_remove("wetrakrHistoryFull3");
  store_remove("wetrakrHistoryFull4");
  store_remove("wetrakrHistoryFull5");
}

static void history_apply_reset(void) {
  cJSON_Delete(historyApply.batch);
  cJSON_Delete(historyApply.metaVideos);
  memset(&historyApply, 0, sizeof historyApply);
}

static void history_apply_meta_ready(cJSON *meta, void *ud) {
  unsigned token = (unsigned)(uintptr_t)ud;
  if (!historyApply.active || !historyApply.metaWaiting || token != historyApply.metaToken ||
      historyApply.accountGeneration != sb_account_generation() ||
      historyApply.tokenGeneration != tokenGeneration) return;
  historyApply.metaWaiting = 0;
  historyApply.metaRequestedAt = 0;
  const cJSON *videos = cJSON_GetObjectItemCaseSensitive(meta, "videos");
  if (cJSON_GetArraySize(videos) > 0) {
    if (sb_meta_cached("series", historyApply.seriesOriginId) == meta) return; /* (kept there: read at the next tick) */
    cJSON *copy = cJSON_Duplicate(videos, 1);
    if (copy) {
      cJSON_Delete(historyApply.metaVideos);
      historyApply.metaVideos = copy;
      sb_fill_item(&historyApply.metaItem, meta, "series");
      historyApply.metaFailed = 0;
      return;
    }
  }
  historyApply.metaFailed = 1;
}

static int history_apply_export_start(void) {
  int started = wetrakr_history_transfer_export_start(store_data_dir(), historyApply.scope,
                                                       &historyApply.cursor, 128, historyApply.full);
  if (started == 1) historyApply.exportWaiting = 1;
  return started;
}

static void history_apply_finish(time_t now, int acknowledged) {
  lib_history_push_flush();
  if (historyApply.pages)
    SB_DEBUG_LOG(
        "[wetrakr-history] %s applied: pages=%u titles=%u in %.1f s, without episodes=%d, changes acknowledged=%zu%s\n",
        historyApply.full ? "whole history" : "changes", historyApply.pages, historyApply.titles,
        (double)(wetrakr_now_ms() - historyApply.startedMs) / 1000, historyApply.noMeta,
        acknowledged ? historyApply.queueCount : (size_t)0,
        historyApply.waitLibrary ? " (the library could not be read or matched: tried again)" : "");
  int again = historyApply.waitLibrary;
  sync_say(2, !again, again ? 0 : now);
  if (!again) {
    marksRead.account = sb_account_generation(); marksRead.token = tokenGeneration;
    marksRead.at = historyStartedAt;
  }
  if (!again && placesWait) { /* (the marks are here now) */
    placesWait = 0;
    wetrakr_progress_changed();
  }
  if (!again) lib_wetrakr_tell_ready(historyStartedAt);
  if (acknowledged && historyApply.full)
    history_full_next(historyApply.scope, now + (historyApply.noMeta ? WETRAKR_FULL_SOON_S : WETRAKR_FULL_S));
  history_apply_reset();
  listsDue = 1;
  historySyncNextAt = now + (again ? 3600 : 900);
}

static void history_apply_fail(time_t now, const char *reason) {
  SB_DEBUG_LOG("[wetrakr-history] Library apply deferred: %s\n", reason ? reason : "unknown error");
  historyApply.retryAt = now + 60;
  sync_say(2, 0, 0);
}

static int history_apply_batch_now(time_t now) {
  if (!cJSON_IsArray(historyApply.batch)) return -1;
  int count = cJSON_GetArraySize(historyApply.batch);
  if (!count) return historyApply.pageDone ? 2 : -1;
  const cJSON *first = cJSON_GetArrayItem(historyApply.batch, 0);
  const char *kind = js_str(first, "kind", "");
  cJSON *updates = cJSON_CreateArray();
  if (!updates) return -1;
  int update_count = 0;
  unsigned long long deadline = wetrakr_tick_deadline();

  if (!strcmp(kind, "movie")) {
    for (int i = 0; i < count; i++) {
      if (wetrakr_tick_expired(deadline)) { cJSON_Delete(updates); return 0; }
      const cJSON *row = cJSON_GetArrayItem(historyApply.batch, i);
      const cJSON *ids = cJSON_GetObjectItemCaseSensitive(row, "ids");
      if (js_bool(row, "unresolved", 0) || !cJSON_IsObject(ids)) {
        continue; /* no id at all: it cannot be known here, and nothing waits for it */
      }
      if (strcmp(js_str(row, "kind", ""), "movie")) { cJSON_Delete(updates); return -1; }
      char originId[128] = "";
      int resolved = lib_history_resolve_id("movie", ids, originId, sizeof originId);
      if (resolved == WETRAKR_RESOLVE_PENDING) { cJSON_Delete(updates); return 0; }
      if (resolved == WETRAKR_RESOLVE_MISSING) {
        /* Not in the library: kept there for its mark, not added to My List. Its
         * name and picture are asked for later (lib_history_names_tick). */
        char id[64];
        if (js_num(row, "timesWatched", 0) <= 0 || !planning_entry_id(row, id, sizeof id)) continue;
        int known = library_known(now, &historyApply.unknownSince);
        if (!known) { cJSON_Delete(updates); return 0; }
        if (known < 0) historyApply.waitLibrary = 1;
        else if (lib_history_title_new("movie", id, ids, NULL, originId, sizeof originId))
          resolved = WETRAKR_RESOLVE_FOUND;
      }
      if (resolved == WETRAKR_RESOLVE_INVALID)
        historyApply.waitLibrary = 1; /* (the library could not be matched) */
      if (resolved != WETRAKR_RESOLVE_FOUND) {
        SB_DEBUG_LOG("[wetrakr-history] no place in the library for movie %s\n", js_str(row, "remote_id", "?"));
        continue; /* one unknown title must not block other resolved rows */
      }
      cJSON *u = cJSON_CreateObject();
      if (!u || !cJSON_AddStringToObject(u, "_id", originId) ||
          !cJSON_AddStringToObject(u, "type", "movie") ||
          !cJSON_AddNumberToObject(u, "timesWatched", js_num(row, "timesWatched", -1)) ||
          !cJSON_AddStringToObject(u, "lastWatched", js_str(row, "lastWatched", "")) ||
          !cJSON_AddNumberToObject(u, "unmappedPlays", js_num(row, "unmappedPlays", -1)) ||
          !cJSON_AddItemToObject(u, "play_ids", cJSON_Duplicate(
              cJSON_GetObjectItemCaseSensitive(row, "play_ids"), 1))) {
        cJSON_Delete(u); cJSON_Delete(updates); return -1;
      }
      /* Carry the remote tracking status (planning/dropped/watching/...) so the
       * provider adapter can reconcile local tracking labels. */
      {
        const char *row_status = js_str(row, "status", "");
        if (row_status[0] &&
            !cJSON_AddStringToObject(u, "status", row_status)) {
          cJSON_Delete(u); cJSON_Delete(updates); return -1;
        }
      }
      if (!cJSON_AddItemToArray(updates, u)) {
        cJSON_Delete(u); cJSON_Delete(updates); return -1;
      }
    }
  } else if (!strcmp(kind, "episode")) {
    const cJSON *ids = cJSON_GetObjectItemCaseSensitive(first, "ids");
    const char *remoteShow = js_str(first, "remote_id", "");
    if (!cJSON_IsObject(ids) || !remoteShow[0] || js_bool(first, "unresolved", 0)) {
      if (js_bool(first, "watched", 0))
        SB_DEBUG_LOG("[wetrakr-history] show %s: WeTrakr gave no id to find it by, %d episode(s) not applied\n",
                     remoteShow, count);
      cJSON_Delete(updates);
      goto advance_manifest_page;
    }
    char originId[128] = "";
    int resolved = lib_history_resolve_id("show", ids, originId, sizeof originId), missing = 0;
    if (resolved == WETRAKR_RESOLVE_PENDING) { cJSON_Delete(updates); return 0; }
    if (resolved == WETRAKR_RESOLVE_MISSING) {
      for (int i = 0; i < count && !missing; i++)
        missing = js_bool(cJSON_GetArrayItem(historyApply.batch, i), "watched", 0);
      if (!missing || !planning_entry_id(first, originId, sizeof originId)) {
        cJSON_Delete(updates);
        goto advance_manifest_page;
      }
      int known = library_known(now, &historyApply.unknownSince);
      if (!known) { cJSON_Delete(updates); return 0; }
      if (known < 0) historyApply.waitLibrary = 1;
      else resolved = WETRAKR_RESOLVE_FOUND; /* added below, once its episodes are known */
    }
    if (resolved == WETRAKR_RESOLVE_INVALID)
      historyApply.waitLibrary = 1; /* (the library could not be matched) */
    if (resolved != WETRAKR_RESOLVE_FOUND) {
      SB_DEBUG_LOG("[wetrakr-history] no place in the library for show %s\n", remoteShow);
      cJSON_Delete(updates);
      goto advance_manifest_page;
    }
    for (int i = 0; i < count; i++) {
      if (wetrakr_tick_expired(deadline)) { cJSON_Delete(updates); return 0; }
      const cJSON *row = cJSON_GetArrayItem(historyApply.batch, i);
      if (strcmp(js_str(row, "kind", ""), "episode") ||
          strcmp(js_str(row, "remote_id", ""), remoteShow)) {
        cJSON_Delete(updates); return -1;
      }
    }
    const cJSON *cached = sb_meta_cached("series", originId);
    const cJSON *videos = historyApply.metaVideos;
    if (!cJSON_IsArray(videos) && cJSON_IsObject(cached))
      videos = cJSON_GetObjectItemCaseSensitive(cached, "videos");
    if (!cJSON_IsArray(videos) || cJSON_GetArraySize(videos) <= 0) {
      if (!historyApply.metaWaiting && !historyApply.metaFailed) {
        historyApply.metaWaiting = 1;
        historyApply.metaToken = ++historyApplyMetaToken;
        if (!historyApply.metaToken) historyApply.metaToken = ++historyApplyMetaToken;
        historyApply.metaRequestedAt = now;
        snprintf(historyApply.seriesOriginId, sizeof historyApply.seriesOriginId, "%s", originId);
        sb_meta("series", originId, history_apply_meta_ready,
                (void *)(uintptr_t)historyApply.metaToken);
      }
      cJSON_Delete(updates);
      if (historyApply.metaFailed) {
        historyApply.noMeta++;
        SB_DEBUG_LOG("[wetrakr-history] no addon has the episodes of %s\n", originId);
        historyApply.metaFailed = 0;
        goto advance_manifest_page;
      }
      return 0;
    }
    if (missing) {
      if (!cJSON_IsArray(historyApply.metaVideos)) sb_fill_item(&historyApply.metaItem, cached, "series");
      char id[128];
      snprintf(id, sizeof id, "%s", originId);
      if (!lib_history_title_new("series", id, ids, &historyApply.metaItem, originId, sizeof originId)) {
        SB_DEBUG_LOG("[wetrakr-history] no place in the library for show %s\n", remoteShow);
        cJSON_Delete(updates);
        goto advance_manifest_page;
      }
    }
    cJSON *u = cJSON_CreateObject();
    cJSON *videoCopy = cJSON_CreateArrayReference(videos->child); /* (read alone: a long show's list is not copied) */
    cJSON *episodes = cJSON_CreateArray();
    if (!u || !videoCopy || !episodes) {
      cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes); cJSON_Delete(updates); return -1;
    }
    for (int i = 0; i < count; i++) {
      if (wetrakr_tick_expired(deadline)) { cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes); cJSON_Delete(updates); return 0; }
      const cJSON *row = cJSON_GetArrayItem(historyApply.batch, i);
      cJSON *ep = cJSON_CreateObject();
      if (!ep || !cJSON_AddNumberToObject(ep, "season", js_num(row, "season", -1)) ||
          !cJSON_AddNumberToObject(ep, "episode", js_num(row, "episode", -1)) ||
          !cJSON_AddBoolToObject(ep, "watched", js_bool(row, "watched", 0)) ||
          !cJSON_AddNumberToObject(ep, "unmappedPlays", js_num(row, "unmappedPlays", -1)) ||
          !cJSON_AddStringToObject(ep, "lastWatched", js_str(row, "lastWatched", "")) ||
          !cJSON_AddItemToObject(ep, "play_ids", cJSON_Duplicate(
              cJSON_GetObjectItemCaseSensitive(row, "play_ids"), 1)) ||
          !cJSON_AddItemToArray(episodes, ep)) {
        cJSON_Delete(ep); cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes);
        cJSON_Delete(updates); return -1;
      }
    }
    if (!cJSON_AddStringToObject(u, "_id", originId) ||
        !cJSON_AddStringToObject(u, "type", "series") ||
        !cJSON_AddStringToObject(u, "lastWatched", wetrakr_history_manifest_latest(historyApply.batch))) {
      cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes); cJSON_Delete(updates); return -1;
    }
    /* Carry the remote tracking status for the series. */
    {
      const char *row_status = js_str(first, "status", "");
      if (row_status[0] &&
          !cJSON_AddStringToObject(u, "status", row_status)) {
        cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes);
        cJSON_Delete(updates); return -1;
      }
    }
    if (!cJSON_AddItemToObject(u, "videos", videoCopy) ||
        !cJSON_AddItemToObject(u, "episodes", episodes) ||
        !cJSON_AddItemToArray(updates, u)) {
      cJSON_Delete(u); cJSON_Delete(videoCopy); cJSON_Delete(episodes); cJSON_Delete(updates); return -1;
    }
  } else if (!strcmp(kind, "membership")) {
    /* Watched show/season membership is deliberately separate from individual
     * plays in the WeTrakr API. Origin has no independent show/season membership
     * field: translating it into episode plays or watched bits would invent
     * local episode state (especially for caught-up shows leaving Watched when
     * a new episode airs). The membership is already durably retained in the
     * account/profile-scoped history model, so consuming this manifest row is a
     * successful sidecar-only application and must not trigger metadata work. */
    const char *membership_type = js_str(first, "membership_type", "");
    const char *remoteShow = js_str(first, "remote_id", "");
    if ((!strcmp(membership_type, "show") || !strcmp(membership_type, "season")) &&
        remoteShow[0]) {
      for (int i = 0; i < count; i++) {
        if (wetrakr_tick_expired(deadline)) { cJSON_Delete(updates); return 0; }
        const cJSON *row = cJSON_GetArrayItem(historyApply.batch, i);
        const char *row_type = js_str(row, "membership_type", "");
        if (strcmp(js_str(row, "kind", ""), "membership") ||
            strcmp(js_str(row, "remote_id", ""), remoteShow) ||
            strcmp(row_type, membership_type) ||
            !cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(row, "watched"))) {
          cJSON_Delete(updates); return -1;
        }
      }
      cJSON_Delete(updates);
      goto advance_manifest_page;
    }
    cJSON_Delete(updates);
    return -1;
  } else {
    cJSON_Delete(updates);
    return -1;
  }

  update_count = cJSON_GetArraySize(updates);
  if (update_count > 0) {
    int applied = lib_history_apply_batch(updates);
    if (applied == LIB_HISTORY_REFUSED) {
      /* One title's row the library cannot take: the others go in one by one, and
       * the rest of the history is not kept waiting for it. */
      SB_DEBUG_LOG("[wetrakr-history] manifest page has a title the Library cannot take; applying one by one\n");
      applied = update_count;
      for (cJSON *u; (u = cJSON_DetachItemFromArray(updates, 0));) {
        cJSON *one = cJSON_CreateArray();
        if (!one || !cJSON_AddItemToArray(one, u)) { cJSON_Delete(u); cJSON_Delete(one); applied = -1; break; }
        int r = update_count > 1 ? lib_history_apply_batch(one) : LIB_HISTORY_REFUSED;
        cJSON_Delete(one);
        if (r != 1 && r != LIB_HISTORY_REFUSED) { applied = -1; break; }
      }
    }
    cJSON_Delete(updates);
    if (applied != update_count) {
      history_apply_fail(now, "provider Library persistence did not confirm the complete batch");
      return 0;
    }
  } else cJSON_Delete(updates);
advance_manifest_page:
  historyApply.pages++;
  historyApply.titles += (unsigned)update_count;
  cJSON_Delete(historyApply.batch);
  historyApply.batch = NULL;
  cJSON_Delete(historyApply.metaVideos);
  historyApply.metaVideos = NULL;
  historyApply.cursor = historyApply.nextCursor;
  historyApply.retryAt = 0;
  return historyApply.pageDone ? 2 : 1;
}

static void history_apply_tick(time_t now) {
  if (!historyApply.active) return;
  if (historyApply.accountGeneration != sb_account_generation() ||
      historyApply.tokenGeneration != tokenGeneration) {
    /* The previous profile's durable queue remains on disk. A partially applied
     * batch is safe to replay because the provider merge is monotonic/idempotent. */
    if (historyApply.exportWaiting) {
      cJSON *discard = NULL; WetrakrHistoryManifestCursor next; int done = 0; size_t q = 0;
      int snapshotApplied = 0;
      int r = wetrakr_history_transfer_export_poll(&discard, &next, &done, &q, &snapshotApplied);
      if (r != 0) cJSON_Delete(discard);
      if (r == 0) return;
    }
    if (historyApply.ackWaiting) {
      int r = wetrakr_history_transfer_ack_poll();
      if (r == 0) return;
    }
    history_apply_reset();
    return;
  }
  if (historyApply.retryAt && now < historyApply.retryAt) return;
  if (historyApply.retryAt && now >= historyApply.retryAt) {
    historyApply.retryAt = 0;
    if (historyApply.metaFailed) historyApply.metaFailed = 0;
  }
  if (historyApply.metaWaiting && historyApply.metaRequestedAt &&
      now - historyApply.metaRequestedAt >= 45) {
    historyApply.metaWaiting = 0;
    historyApply.metaRequestedAt = 0;
    historyApply.metaFailed = 1;
  }
  if (historyApply.ackWaiting) {
    int ack = wetrakr_history_transfer_ack_poll();
    if (!ack) return;
    historyApply.ackWaiting = 0;
    if (ack < 0) { history_apply_fail(now, "could not persist Journal acknowledgement"); return; }
    history_apply_finish(now, 1);
    return;
  }
  if (historyApply.exportWaiting) {
    cJSON *batch = NULL; WetrakrHistoryManifestCursor next = {0}; int done = 0;
    size_t queue = 0; int snapshotApplied = 0;
    int result = wetrakr_history_transfer_export_poll(&batch, &next, &done, &queue, &snapshotApplied);
    if (!result) return;
    historyApply.exportWaiting = 0;
    if (result < 0 || !cJSON_IsArray(batch)) {
      cJSON_Delete(batch); history_apply_fail(now, "could not read durable manifest page"); return;
    }
    historyApply.batch = batch;
    historyApply.nextCursor = next;
    historyApply.pageDone = done;
    historyApply.queueCount = queue;
    if (!snapshotApplied) historyApply.full = 1; /* (never gone through to the end yet: it is all sent) */
    if (snapshotApplied && queue == 0 && !historyApply.full) {
      cJSON_Delete(batch);
      historyApply.batch = NULL;
      history_apply_finish(now, 0);
      return;
    }
  }
  if (historyApply.pagesDone) {
    if (!historyApply.save && !(historyApply.save = store_save_begin())) {
      history_apply_fail(now, "the library could not be saved");
      return;
    }
    int saved = store_save_state(historyApply.save);
    if (!saved) return;
    if (saved < 0) {
      historyApply.save = 0;
      history_apply_fail(now, "the library could not be saved");
      return;
    }
    if (historyApply.waitLibrary) { history_apply_finish(now, 0); return; }
    int started = wetrakr_history_transfer_ack_start(store_data_dir(), historyApply.scope, historyApply.queueCount, 1);
    if (started == 1) historyApply.ackWaiting = 1;
    else history_apply_fail(now, "could not start durable Journal acknowledgement");
    return;
  }
  if (!historyApply.batch) {
    int started = history_apply_export_start();
    if (started != 1) history_apply_fail(now, "could not start manifest export worker");
    return;
  }
  if (wetrakr_now_ms() < historyApply.nextMs) return;
  int applied = history_apply_batch_now(now);
  if (applied == 0) return;
  if (applied < 0) { history_apply_fail(now, "invalid or incomplete manifest batch"); return; }
  if (app_idle() < 3) historyApply.nextMs = wetrakr_now_ms() + WETRAKR_PAGE_GAP_MS;
  if (applied == 2) {
    /* The model already has what the Journal took back (a play removed there), and it was applied as it stands: the
     * events are all done with. On the disk first, by the writer thread: what a crash loses is applied again. */
    historyApply.pagesDone = 1;
    return;
  }
  int started = history_apply_export_start();
  if (started == 1) historyApply.exportWaiting = 1;
  else history_apply_fail(now, "could not start next manifest page");
}

static void wetrakr_history_worker_tick(time_t now) {
  wetrakr_history_worker_set_generation(sb_account_generation(), tokenGeneration);
  WetrakrHistoryWorkerResult result;
  char message[WETRAKR_HISTORY_WORKER_MESSAGE_CAP] = "";
  char scope[WETRAKR_HISTORY_WORKER_SCOPE_CAP] = "";
  size_t movies = 0, episodes = 0, journal = 0;
  int playbackChanged = 0;
  if (wetrakr_history_worker_poll(&result, message, sizeof message, scope,
                                  &movies, &episodes, &journal, &playbackChanged)) {
    if (playbackChanged) {
      if (!planningSyncFullRequested) planningSyncProgressOnlyRequested = 1;
      planningSyncRequestedAt = now + 3;
      SB_DEBUG_LOG("[wetrakr-history] playback activity changed; queued Playing-list refresh\n");
    }
    historyWorkerRunning = 0;
    if (result == WETRAKR_HISTORY_WORKER_BOOTSTRAPPED ||
        result == WETRAKR_HISTORY_WORKER_ALREADY_READY) {
      SB_DEBUG_LOG("[wetrakr-history] history model ready scope=%s movie-titles=%zu episode-titles=%zu journal-events=%zu\n",
                   scope, movies, episodes, journal);
      history_apply_reset();
      historyApply.active = 1;
      historyApply.accountGeneration = sb_account_generation();
      historyApply.tokenGeneration = tokenGeneration;
      snprintf(historyApply.scope, sizeof historyApply.scope, "%s", scope);
      historyApply.full = history_full_due(scope, now);
      if (historyAgain)
        store_remove(WETRAKR_FULL_KEY); /* (still due if the app is closed before its end) */
      historyAgain = 0;
      historyApply.startedMs = wetrakr_now_ms();
      char originIdentity[256], originKey[320];
      const char *originKind = acct_is_nuvio() ? "nuvio" : "stremio";
      if (history_origin_identity(originIdentity, sizeof originIdentity)) {
        snprintf(originKey, sizeof originKey, "%s|%s", originKind, originIdentity);
        snprintf(activeOutboxScope, sizeof activeOutboxScope, "%s", scope);
        snprintf(activeOutboxOrigin, sizeof activeOutboxOrigin, "%s", originKey);
        outboxScopeReady = 1;
        if (!outbox_ensure_path(originKey)) outboxScopeReady = 0;
        WetrakrOutbox *pendingOutbox = outbox_load();
        if (pendingOutbox && wetrakr_outbox_bind_scope(pendingOutbox, originKey, scope) > 0)
          outbox_save_async();
      }
      int exportStarted = history_apply_export_start();
      if (exportStarted != 1) history_apply_fail(now, "could not start initial manifest export");
    } else if (result == WETRAKR_HISTORY_WORKER_JOURNAL_EXPIRED) {
      /* Do not classify Journal expiry as cancellation: that used to create a
       * five-second retry loop and burn the API quota. Preserve the old model
       * and pending queue; retry on a long backoff until snapshot-diff recovery
       * is available, rather than deleting state or spinning. */
      SB_DEBUG_LOG("[wetrakr-history] Journal expired; preserving state and pending work; retry deferred: %s\n", message);
      sync_say(2, 0, 0);
      historySyncNextAt = now + 86400;
    } else if (result == WETRAKR_HISTORY_WORKER_CANCELLED) {
      SB_DEBUG_LOG("[wetrakr-history] worker cancelled: %s\n", message);
      if (!historySyncRequestedAt) historySyncNextAt = now + 5;
    } else {
      SB_DEBUG_LOG("[wetrakr-history] bootstrap failed: %s; retry scheduled\n", message);
      sync_say(2, 0, 0);
      historySyncNextAt = now + 300;
    }
  }
  history_apply_tick(now);
  if (historyWorkerRunning || historyApply.active || planningSync.active || !wetrakr_connected() ||
      !sb_signed_in() || refreshRequest || (expiresAt && now >= expiresAt - 600)) return;
  if (historySyncRequestedAt && now < historySyncRequestedAt) return;
  if (!historySyncRequestedAt && historySyncNextAt && now < historySyncNextAt) return;
  char originId[256];
  const char *originKind = acct_is_nuvio() ? "nuvio" : "stremio";
  if (!history_origin_identity(originId, sizeof originId)) {
    historySyncNextAt = now + 60;
    return;
  }
  double startsAt = (double)now * 1000;
  int started = wetrakr_history_worker_start(clientId, accessToken,
      sb_account_generation(), tokenGeneration, originKind, originId, store_data_dir());
  if (started == 1) {
    historyWorkerRunning = 1;
    historyStartedAt = startsAt;
    historySyncRequestedAt = 0;
    historySyncNextAt = now + 300;
    SB_DEBUG_LOG("[wetrakr-history] background watched-history bootstrap started origin=%s\n", originKind);
  } else if (started == 0) {
    historySyncNextAt = now + 60;
    SB_DEBUG_LOG("[wetrakr-history] background worker is already running\n");
  } else {
    historySyncNextAt = now + 300;
    SB_DEBUG_LOG("[wetrakr-history] could not start background worker\n");
  }
}

static int current_origin_scope(char *out, size_t cap) {
  char identity[256];
  const char *kind = acct_is_nuvio() ? "nuvio" : "stremio";
  if (!history_origin_identity(identity, sizeof identity)) return 0;
  int n = snprintf(out, cap, "%s|%s", kind, identity);
  return n > 0 && (size_t)n < cap;
}

int wetrakr_origin_scope(char *out, size_t cap) { return current_origin_scope(out, cap); }

/* Build a per-account outbox path: data_dir/wetrakr.outbox.<sha256(origin)>.json.
 * The hash keeps the filename safe regardless of what the origin string contains. */
static int outbox_path_for_origin(const char *origin, char *out, size_t cap) {
  if (!origin || !*origin || !out || !cap) return 0;
  SHA256_CTX ctx;
  unsigned char digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, (const unsigned char *)origin, strlen(origin));
  sha256_final(&ctx, digest);
  static const char hex[] = "0123456789abcdef";
  char hash[65];
  for (size_t i = 0; i < sizeof digest; i++) {
    hash[i * 2] = hex[digest[i] >> 4];
    hash[i * 2 + 1] = hex[digest[i] & 15];
  }
  hash[64] = 0;
  memset(digest, 0, sizeof digest);
  int n = snprintf(out, cap, "%s/wetrakr.outbox.%s.json", store_data_dir(), hash);
  return n > 0 && (size_t)n < cap;
}

/* Ensure outboxPath matches the given origin. When the account changes, drop the
 * cached in-memory state so it reloads from the new account's file. */
static int outbox_ensure_path(const char *origin) {
  char newpath[1200];
  if (!outbox_path_for_origin(origin, newpath, sizeof newpath)) return 0;
  if (strcmp(outboxPath, newpath) == 0) return 1;
  if (outboxState) { wetrakr_outbox_free(outboxState); outboxState = NULL; }
  snprintf(outboxPath, sizeof outboxPath, "%s", newpath);
  outboxLoadFailed = 0;
  free(outboxSavingSnapshot); outboxSavingSnapshot = NULL;
  free(outboxQueuedSnapshot); outboxQueuedSnapshot = NULL;
  free(outboxDurableSnapshot); outboxDurableSnapshot = NULL;
  outboxDurable = 0; outboxStoreRunning = 0;
  return 1;
}

static WetrakrOutbox *outbox_load(void) {
  if (outboxLoadFailed) return NULL;
  if (outboxState) return outboxState;
  if (!outboxPath[0]) {
    /* No account active yet: empty in-memory outbox, nothing to persist. */
    outboxState = wetrakr_outbox_new();
    return outboxState;
  }
  int status = 0;
  cJSON *saved = wetrakr_outbox_store_load(outboxPath, &status);
  if (status < 0) {
    outboxLoadFailed = 1;
    fprintf(stderr, "[wetrakr-outbox] persisted outbox is unreadable; refusing to overwrite it\\n");
    cJSON_Delete(saved);
    return NULL;
  }
  if (saved) {
    outboxState = wetrakr_outbox_from_json(saved);
    cJSON_Delete(saved);
    if (!outboxState) { outboxLoadFailed = 1; return NULL; }
  } else outboxState = wetrakr_outbox_new();
  if (!outboxState) return NULL;
  cJSON *json = wetrakr_outbox_to_json(outboxState);
  outboxDurableSnapshot = json ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  outboxDurable = outboxDurableSnapshot != NULL;
  return outboxState;
}

static char *outbox_serialize(void) {
  cJSON *json = outboxState ? wetrakr_outbox_to_json(outboxState) : NULL;
  char *raw = json ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  return raw;
}

static int outbox_start_snapshot(char *snapshot) {
  if (!snapshot) return 0;
  if (!wetrakr_outbox_store_start(outboxPath, snapshot)) return 0;
  free(outboxSavingSnapshot);
  outboxSavingSnapshot = snapshot;
  outboxStoreRunning = 1;
  outboxDurable = 0;
  return 1;
}

static int outbox_save_async(void) {
  char *snapshot = outbox_serialize();
  if (!snapshot) return 0;
  if (outboxStoreRunning) {
    free(outboxQueuedSnapshot);
    outboxQueuedSnapshot = snapshot;
    outboxDurable = 0;
    return 1;
  }
  if (outbox_start_snapshot(snapshot)) return 1;
  free(outboxQueuedSnapshot);
  outboxQueuedSnapshot = snapshot;
  outboxDurable = 0;
  outboxStoreRetryAt = time(NULL) + 5;
  return 1;
}

static void outbox_store_tick(time_t now) {
  if (outboxStoreRunning) {
    int success = 0;
    if (wetrakr_outbox_store_poll(&success)) {
      outboxStoreRunning = 0;
      if (success) {
        free(outboxDurableSnapshot);
        outboxDurableSnapshot = outboxSavingSnapshot;
        outboxSavingSnapshot = NULL;
        outboxStoreRetryAt = 0;
      } else {
        fprintf(stderr, "[wetrakr-outbox] async persistence failed; retrying without dropping queued work\\n");
        free(outboxSavingSnapshot); outboxSavingSnapshot = NULL;
        free(outboxQueuedSnapshot); outboxQueuedSnapshot = outbox_serialize();
        outboxStoreRetryAt = now + 10;
      }
    }
  }
  if (!outboxStoreRunning && outboxQueuedSnapshot && now >= outboxStoreRetryAt) {
    char *snapshot = outboxQueuedSnapshot;
    outboxQueuedSnapshot = NULL;
    if (!outbox_start_snapshot(snapshot)) {
      outboxQueuedSnapshot = snapshot;
      outboxStoreRetryAt = now + 10;
    }
  }
  outboxDurable = !outboxStoreRunning && !outboxQueuedSnapshot && outboxDurableSnapshot != NULL;
}

static int outbox_enqueue(const char *type, const char *action, const cJSON *ids,
                          int season, int episode, const char *tracked_at) {
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids)) return 0;
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue(outbox, origin, remoteScope, type, action, ids, season, episode,
                                 tracked_at, key);
  if (ok) ok = outbox_save_async();
  if (!ok) {
    fprintf(stderr, "[wetrakr-outbox] could not durably queue local %s %s\n", action, type);
    return 0;
  }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=%s type=%s origin=%s\n",
          key, action, type, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_watch_movie(const cJSON *ids, int watched, const char *tracked_at) {
  if (watched && (!tracked_at || !*tracked_at)) return 0;
  return outbox_enqueue("movie", watched ? "add" : "unwatch", ids, 0, 0, watched ? tracked_at : NULL);
}

int wetrakr_local_watch_episode(const cJSON *show_ids, int season, int episode,
                                int watched, const char *tracked_at) {
  if (season < 0 || episode < 1 || (watched && (!tracked_at || !*tracked_at))) return 0;
  return outbox_enqueue("episode", watched ? "add" : "unwatch", show_ids, season, episode, watched ? tracked_at : NULL);
}
int wetrakr_local_watch_episodes(const cJSON *show_ids, const cJSON *episodes,
                                 int watched, const char *tracked_at) {
  if (!cJSON_IsArray(episodes) || cJSON_GetArraySize(episodes) <= 0 ||
      (watched && (!tracked_at || !*tracked_at))) return 0;
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_episodes(outbox, origin, remoteScope, watched ? "add" : "unwatch",
                                          show_ids, episodes, watched ? tracked_at : NULL, key);
  if (ok) ok = outbox_save_async();
  if (!ok) {
    fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode batch\n");
    return 0;
  }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=%s episodes=%d origin=%s\n",
          key, watched ? "add" : "unwatch", cJSON_GetArraySize(episodes), origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_drop_movie(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_drop(outbox, origin, remoteScope, "movie", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local movie drop\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=drop type=movie origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_drop_show(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_drop(outbox, origin, remoteScope, "show", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local show drop\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=drop type=show origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_drop_episode(const cJSON *show_ids, int season, int episode) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(show_ids) || !cJSON_GetArraySize(show_ids) || season < 0 || episode < 1 ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_drop(outbox, origin, remoteScope, "episode", show_ids, season, episode, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode drop\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=drop type=episode season=%d episode=%d origin=%s\n",
          key, season, episode, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_delete_play_movie(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) ||
      !cJSON_IsString(cJSON_GetObjectItemCaseSensitive(ids, "play_id")) ||
      !cJSON_GetObjectItemCaseSensitive(ids, "play_id")->valuestring ||
      !cJSON_GetObjectItemCaseSensitive(ids, "play_id")->valuestring[0] ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_delete_play(outbox, origin, remoteScope, "movie", ids, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local movie play delete\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=delete_play type=movie origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_delete_play_episode(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) ||
      !cJSON_IsString(cJSON_GetObjectItemCaseSensitive(ids, "play_id")) ||
      !cJSON_GetObjectItemCaseSensitive(ids, "play_id")->valuestring ||
      !cJSON_GetObjectItemCaseSensitive(ids, "play_id")->valuestring[0] ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_delete_play(outbox, origin, remoteScope, "episode", ids, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode play delete\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=delete_play type=episode origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

/* Remove from WeTrakr Planning (status: planning, endpoint /sync/tracking/remove). */
int wetrakr_local_remove_planning_movie(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_planning(outbox, origin, remoteScope, "movie", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local movie remove from planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_planning type=movie origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_remove_planning_show(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_planning(outbox, origin, remoteScope, "show", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local show remove from planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_planning type=show origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_remove_planning_episode(const cJSON *show_ids, int season, int episode) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(show_ids) || !cJSON_GetArraySize(show_ids) || season < 0 || episode < 1 ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_planning(outbox, origin, remoteScope, "episode", show_ids, season, episode, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode remove from planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_planning type=episode season=%d episode=%d origin=%s\n",
          key, season, episode, origin);
  outboxRetryAt = 0;
  return 1;
}

/* Remove from WeTrakr Dropped (status: dropped, endpoint /sync/tracking/remove). */
int wetrakr_local_remove_dropped_movie(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_dropped(outbox, origin, remoteScope, "movie", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local movie remove from dropped\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_dropped type=movie origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_remove_dropped_show(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_dropped(outbox, origin, remoteScope, "show", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local show remove from dropped\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_dropped type=show origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_remove_dropped_episode(const cJSON *show_ids, int season, int episode) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(show_ids) || !cJSON_GetArraySize(show_ids) || season < 0 || episode < 1 ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_remove_dropped(outbox, origin, remoteScope, "episode", show_ids, season, episode, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode remove from dropped\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=remove_dropped type=episode season=%d episode=%d origin=%s\n",
          key, season, episode, origin);
  outboxRetryAt = 0;
  return 1;
}

/* Restore from Dropped back to Planning (status: planning, endpoint /sync/tracking). */
int wetrakr_local_restore_to_planning_movie(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_restore_to_planning(outbox, origin, remoteScope, "movie", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local movie restore to planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=restore_to_planning type=movie origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_restore_to_planning_show(const cJSON *ids) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_restore_to_planning(outbox, origin, remoteScope, "show", ids, 0, 0, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local show restore to planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=restore_to_planning type=show origin=%s\n", key, origin);
  outboxRetryAt = 0;
  return 1;
}

int wetrakr_local_restore_to_planning_episode(const cJSON *show_ids, int season, int episode) {
  char origin[256], key[WETRAKR_OUTBOX_KEY_CAP] = "";
  if (!cJSON_IsObject(show_ids) || !cJSON_GetArraySize(show_ids) || season < 0 || episode < 1 ||
      !current_origin_scope(origin, sizeof origin)) return 0;
  if (!outbox_ensure_path(origin)) return 0;
  WetrakrOutbox *outbox = outbox_load();
  if (!outbox) return 0;
  const char *remoteScope = outboxScopeReady && !strcmp(activeOutboxOrigin, origin) ? activeOutboxScope : "";
  int ok = wetrakr_outbox_enqueue_restore_to_planning(outbox, origin, remoteScope, "episode", show_ids, season, episode, key);
  if (ok) ok = outbox_save_async();
  if (!ok) { fprintf(stderr, "[wetrakr-outbox] could not durably queue local episode restore to planning\n"); return 0; }
  fprintf(stderr, "[wetrakr-outbox] queued key=%s action=restore_to_planning type=episode season=%d episode=%d origin=%s\n",
          key, season, episode, origin);
  outboxRetryAt = 0;
  return 1;
}

/* What WeTrakr refused for good, told once: after the last answer of a run of them, and not over a film. The mark stays
 * here, so without a word the two would differ and nobody would know why. */
static struct {
  int changes, episodes; /* since the last notice; the episodes of the one title */
  int several;           /* more than one title */
  char title[128];
  time_t at;
} refusals;

/* how many episodes the answer names as not found: of a season, some may have been taken. 0: it does not say */
static int refused_episodes(const cJSON *reply) {
  int n = 0;
  const cJSON *show, *season;
  cJSON_ArrayForEach(show, cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(reply, "notFound"), "shows"))
    cJSON_ArrayForEach(season, cJSON_GetObjectItemCaseSensitive(show, "seasons"))
      n += cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(season, "episodes"));
  return n;
}

static void refusal_note(const cJSON *item, const cJSON *reply) {
  const char *action = js_str(item, "action", ""), *type = js_str(item, "type", "");
  char *why = debug_logs_on() ? cJSON_PrintUnformatted(reply) : NULL;
  if (why) fprintf(stderr, "[wetrakr-outbox] the refusal: %.600s\n", why);
  free(why);
  if (strcmp(action, "add") && strcmp(action, "drop") && strcmp(action, "restore_to_planning"))
    return; /* (nothing there to take away: as wanted) */
  int show = strcmp(type, "movie") != 0;
  int episodes = !strcmp(type, "episodes") ? cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(item, "episodes"))
                                           : !strcmp(type, "episode");
  int named = refused_episodes(reply);
  if (named > 0 && named < episodes) episodes = named;
  char id[128] = "";
  const char *title = "";
  if (lib_history_resolve_id(show ? "show" : "movie", cJSON_GetObjectItemCaseSensitive(item, "ids"), id,
                             sizeof id) == 1)
    title = js_str(lib_get(id), "name", "");
  if (refusals.changes && strcmp(refusals.title, title)) refusals.several = 1;
  if (!refusals.changes) snprintf(refusals.title, sizeof refusals.title, "%s", title);
  refusals.changes++;
  refusals.episodes += episodes;
  refusals.at = time(NULL) + 3;
}

static void refusal_tick(time_t now) {
  if (!refusals.changes || now < refusals.at || app_away() || player_open()) return;
  char n[16];
  if (refusals.several || !refusals.title[0]) {
    snprintf(n, sizeof n, "%d", refusals.changes);
    toast(T1("Saved here, but WeTrakr may not have these titles: {n}", "n", n), 6000, NULL);
  } else if (refusals.episodes) {
    snprintf(n, sizeof n, "%d", refusals.episodes);
    toast(T2("Saved here, but WeTrakr may not have these episodes: {title} ({n})", "title", refusals.title, "n", n),
          6000, NULL);
  } else
    toast(T1("Saved here, but WeTrakr may not have it: {title}", "title", refusals.title), 6000, NULL);
  memset(&refusals, 0, sizeof refusals);
}

static void outbox_answer(int status, const unsigned char *body, size_t len,
                          const char *responseHeaders, void *ud);

/* NetCb-compatible wrapper for DELETE /sync/tracklogs/{id}: no response headers needed. */
static void outbox_delete_answer(int status, const unsigned char *body, size_t len, void *ud) {
  outbox_answer(status, body, len, NULL, ud);
}

static void outbox_answer(int status, const unsigned char *body, size_t len,
                          const char *responseHeaders, void *ud) {
  (void)len; (void)ud;
  outboxRequest = 0;
  char activeOrigin[256];
  if (outboxInFlightTokenGeneration != tokenGeneration ||
      outboxInFlightAccountGeneration != sb_account_generation() ||
      !current_origin_scope(activeOrigin, sizeof activeOrigin) ||
      strcmp(activeOrigin, outboxInFlightOrigin)) {
    fprintf(stderr, "[wetrakr-outbox] stale response ignored after account/profile change\n");
    outboxInFlightKey[0] = outboxInFlightOrigin[0] = 0;
    return;
  }
  const char *action = "";
  WetrakrOutbox *outbox = outbox_load();
  const char *scope = activeOutboxScope;
  const cJSON *queuedItem = outbox ? wetrakr_outbox_peek(outbox, outboxInFlightOrigin, scope) : NULL;
  cJSON *item = queuedItem && !strcmp(js_str(queuedItem, "key", ""), outboxInFlightKey)
      ? cJSON_Duplicate(queuedItem, 1) : NULL;
  if (item) action = js_str(item, "action", "");
  int is_delete_play = !strcmp(action, "delete_play");
  /* A 404 on DELETE /sync/tracklogs/{id} means the play was already gone:
   * the desired state holds, so treat it as confirmed. */
  int is_not_found_delete = is_delete_play && status == 404;
  cJSON *reply = (status >= 200 && status < 300) || is_not_found_delete ? net_json(body) : NULL;
  int confirmed = item && reply && wetrakr_outbox_response_confirmed(reply, action);
  /* DELETE /sync/tracklogs/{id} 404: play already gone, desired state holds. */
  if (!confirmed && is_delete_play && status == 404 && item) confirmed = 1;
  /* Refused for good (a title WeTrakr does not know, or a change it will not make):
   * sent again it gets the same answer, and everything queued after it would wait. */
  int refused = item && !confirmed && wetrakr_outbox_response_refused(reply);
  if ((confirmed || refused) && wetrakr_outbox_ack(outbox, outboxInFlightKey) && outbox_save_async()) {
    outboxRetryDelay = 5;
    outboxRetryAt = 0;
    fprintf(stderr, refused ? "[wetrakr-outbox] refused by WeTrakr, dropped key=%s\n"
                            : "[wetrakr-outbox] confirmed and durably acknowledged key=%s\n", outboxInFlightKey);
    if (refused) refusal_note(item, reply);
    if (!strcmp(action, "drop") || !strcmp(action, "restore_to_planning") ||
        !strcmp(action, "remove_planning") || !strcmp(action, "remove_dropped")) {
      tracking_status_cache_invalidate();
      planningSyncFullRequested = 1;
      planningSyncProgressOnlyRequested = 0;
      planning_sync_request_debounced();
    }
    /* Reconcile local tracking label after a confirmed remote action. */
    const char *new_status = NULL;
    if (!strcmp(action, "drop")) new_status = "dropped";
    else if (!strcmp(action, "restore_to_planning")) new_status = "planning";
    /* remove_planning / remove_dropped clear the local tracking label; the next
     * WeTrakr fetch will restore the correct status if the title is in another list. */
    if (item && confirmed) {
      char origin_id[128] = "";
      int resolved = lib_history_resolve_id(js_str(item, "type", ""),
          cJSON_GetObjectItemCaseSensitive(item, "ids"), origin_id, sizeof origin_id);
      if (resolved == 1)
        lib_history_set_tracking_status(origin_id, new_status);
    }
  } else {
    if (status == 401) expiresAt = time(NULL); /* let the existing refresh flow recover the token */
    unsigned retryAfter = 0;
    if (status == 429 && responseHeaders) {
      const char *p = responseHeaders;
      while (*p) {
        const char *end = strstr(p, "\r\n");
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n > 12 && !strncasecmp(p, "Retry-After:", 12)) {
          const char *v = p + 12; while (v < p + n && (*v == ' ' || *v == '\t')) v++;
          unsigned value = 0; int valid = v < p + n;
          for (; valid && v < p + n; v++) {
            if (*v < '0' || *v > '9' || value > 86400) valid = 0;
            else value = value * 10u + (unsigned)(*v - '0');
          }
          if (valid && value > 0 && value <= 86400) retryAfter = value;
          break;
        }
        if (!end) break;
        p = end + 2;
      }
    }
    if (outboxRetryDelay < 21600) outboxRetryDelay *= 2;
    if (outboxRetryDelay > 21600) outboxRetryDelay = 21600;
    outboxRetryAt = time(NULL) + (retryAfter ? retryAfter : outboxRetryDelay);
    fprintf(stderr, "[wetrakr-outbox] write not confirmed HTTP=%d; retained key=%s retry=%us\n",
            status, outboxInFlightKey, retryAfter ? retryAfter : outboxRetryDelay);
  }
  cJSON_Delete(reply); cJSON_Delete(item);
  outboxInFlightKey[0] = outboxInFlightOrigin[0] = 0;
}

static void wetrakr_outbox_tick(time_t now) {
  outbox_store_tick(now);
  /* The durable watched-event outbox is independent of Library snapshot
   * application. A manifest apply can be retried for minutes (or remain
   * deferred after a provider persistence failure); it must not hold already
   * persisted outbound events hostage. Bootstrap still gates delivery because
   * it establishes the active scope and durable outbox binding. */
  if (!wetrakr_connected() || !outboxScopeReady || outboxRequest || now < outboxRetryAt ||
      planningSync.exporting || planningSync.progressUploadWaiting || /* (WeTrakr takes two writes at once) */
      historyWorkerRunning || refreshRequest) return;
  char origin[256];
  if (!outboxScopeReady || !current_origin_scope(origin, sizeof origin) ||
      strcmp(activeOutboxOrigin, origin)) return;
  if (!outbox_ensure_path(origin)) return;
  const char *scope = activeOutboxScope;
  if (!scope[0]) return;

  WetrakrOutbox *outbox = outbox_load();
  if (!outbox || !outboxDurable) return;
  cJSON *item = wetrakr_outbox_peek(outbox, origin, scope);
  if (!item) return;

  int is_remove = 0, is_delete_play = 0;
  cJSON *bodyRoot = wetrakr_outbox_build_payload(item, &is_remove, &is_delete_play);
  if (!bodyRoot && !is_delete_play) goto fail;

  char *body = NULL;
  char h[WETRAKR_TOKEN_MAX + 800];
  if (!is_delete_play) {
    body = cJSON_PrintUnformatted(bodyRoot);
    if (!body) goto fail;
    char requestId[65];
    if (!wetrakr_request_id(js_str(item, "key", ""), scope, body, requestId)) { free(body); goto fail; }
    headers(h, sizeof h, accessToken);
    size_t used = strlen(h);
    if (used >= sizeof h || snprintf(h + used, sizeof h - used, "\nIdempotency-Key: %s", requestId) >= (int)(sizeof h - used)) {
      free(body); goto fail;
    }
  } else {
    headers(h, sizeof h, accessToken);
  }
  snprintf(outboxInFlightKey, sizeof outboxInFlightKey, "%s", js_str(item, "key", ""));
  snprintf(outboxInFlightOrigin, sizeof outboxInFlightOrigin, "%s", origin);
  outboxInFlightTokenGeneration = tokenGeneration;
  outboxInFlightAccountGeneration = sb_account_generation();
  unsigned req = 0;
  outboxRequest = 1; /* one write at a time: the item stays the first until its answer */
  if (is_delete_play) {
    const char *play_id = js_str(cJSON_GetObjectItemCaseSensitive(item, "ids"), "play_id", "");
    if (!play_id[0]) goto fail;
    char url[256];
    if (snprintf(url, sizeof url, "%s/sync/tracklogs/%s", WETRAKR_API, play_id) >= (int)sizeof url) {
      goto fail;
    }
    req = net_send("DELETE", url, h, NULL, 0, 20000, outbox_delete_answer, NULL);
    cJSON_Delete(bodyRoot); cJSON_Delete(item);
  } else {
    const char *action = js_str(item, "action", "");
    const char *path = !strcmp(action, "unwatch") ? "/sync/tracking/remove/last" :
                       (is_remove ? "/sync/tracking/remove" : "/sync/tracking");
    char url[256];
    if (snprintf(url, sizeof url, "%s%s", WETRAKR_API, path) >= (int)sizeof url) {
      free(body); goto fail;
    }
    req = net_post_hdr_ex(url, body, "application/json", h, 20000, outbox_answer, NULL);
    memset(body, 0, strlen(body)); free(body);
    cJSON_Delete(bodyRoot); cJSON_Delete(item);
  }
  if (!req) { outboxRequest = 0; outboxRetryAt = now + outboxRetryDelay; }
  return;
fail:
  cJSON_Delete(bodyRoot);
  cJSON_Delete(item);
  outboxRequest = 0;
  outboxRetryAt = now + 300;
  fprintf(stderr, "[wetrakr-outbox] could not prepare outbound watched write; retained in queue\n");
}

static void drops_tick(time_t now, int busy) {
  static time_t since, next;
  if (!dropsDue || busy) return;
  if (!wetrakr_tracking_list()) { /* (the next pass reads the lists again) */
    dropsDue = 0;
    return;
  }
  /* At once with what is here; those not found again once the account's own list was read, which may bring them */
  int known = 1;
  if (dropsDue == 1) {
    known = sb_library_known();
    since = next = 0;
  } else {
    if (now < next && next - now < 120) return;
    known = library_known(now, &since);
    if (known < 0) {
      fprintf(stderr, "[wetrakr-tracking] dropped: the account's list was not read, looked at again in a minute\n");
      since = 0;
      next = now + 60;
    }
    if (known <= 0) return;
  }
  dropsDue = known ? 0 : 2;
  int n = lib_wetrakr_drops_apply(known);
  if (known) n += lib_wetrakr_removed_apply();
  if (n) toast(Tn("Removed from My List: {n}", n), 4000, NULL);
}
static void import_tick(time_t now, int busy) {
  int done = 0, unnamed = 0, full = 0, mode = lib_wetrakr_import_state(NULL), automatic = lib_wetrakr_import_automatic();
  if ((!mode && !automatic) || !lib_wetrakr_import_tick(now, busy, &done, &unnamed, &full)) return;
  SB_DEBUG_LOG("[wetrakr-import] %s titles=%d without-name=%d full=%d\n",
               automatic ? "added by itself" : mode == WETRAKR_IMPORT_ADDING ? "added" : "taken back", done, unnamed, full);
  if (automatic && !done) return;
  if (mode == WETRAKR_IMPORT_UNDOING) toast(Tn("Removed from My List: {n}", done), 4000, NULL);
  else if (full) toast(Tn("Added to My List: {n}. Nuvio\xe2\x80\x99s list has no room for more", done), 6000, NULL);
  else if (unnamed) {
    char n[16];
    snprintf(n, sizeof n, "%d", unnamed);
    char all[16];
    snprintf(all, sizeof all, "%d", done);
    toast(T2("Added to My List: {n}. Left out, with no details found: {left}", "n", all, "left", n), 6000, NULL);
  } else toast(Tn("Added to My List: {n}", done), 4000, NULL);
}
/* After a sync: what it brought that is played and not saved goes into My List, if the viewer wants that. Only once the
 * account's own list was read (a title may be saved there already, with more in it than here) and the drops are known */
static void lists_tick(time_t now, int busy) {
  static time_t since, next;
  if (!listsDue || busy || historyAgain || dropsDue == 1 || !wetrakr_tracking_list() ||
      lib_wetrakr_import_state(NULL)) return;
  if (listsDue == 1) {
    if (!strcmp(store_get("wetrakrAutoImport", "false"), "true")) {
      if (now < next && next - now < 120) return;
      int known = library_known(now, &since);
      if (known < 0) {
        since = 0;
        next = now + 60;
      }
      if (known <= 0) return;
      since = next = 0;
      lib_wetrakr_import_auto();
    }
    listsDue = 2;
  }
  if (lib_wetrakr_import_automatic()) return;
  if (debug_logs_on()) {
    if (lib_wetrakr_untold_log() < 0) return;
    lib_wetrakr_lists_log();
  }
  listsDue = 0;
}
void wetrakr_import_auto_changed(void) { listsDue = 1; }
void wetrakr_status(WetrakrStatus *st) {
  memset(st, 0, sizeof *st);
  if (!wetrakr_connected()) return;
  time_t now = time(NULL);
  st->syncing = planningSync.active || historyWorkerRunning || (historyApply.active && !historyApply.retryAt) ||
                (planningSyncRequestedAt && planningSyncRequestedAt <= now + 3) ||
                (historySyncRequestedAt && historySyncRequestedAt <= now + 3);
  if (syncSaid.account == sb_account_generation() && syncSaid.token == tokenGeneration) {
    st->failed = syncSaid.failed != 0;
    st->last = syncSaid.last;
  }
  char origin[256];
  if (current_origin_scope(origin, sizeof origin) && !strcmp(activeOutboxOrigin, origin)) {
    const WetrakrOutbox *box = outbox_load();
    st->waiting = box ? (int)wetrakr_outbox_count(box) : 0;
  }
}

void wetrakr_tick(void) {
  STALL_STEP("WeTrakr: what is playing", scrobble_tick());
  STALL_STEP("WeTrakr: waiting changes", wetrakr_outbox_tick(time(NULL)));
  STALL_STEP("WeTrakr: titles matched", lib_history_resolver_tick());
  /* Drain a short state-file transfer even after logout so its worker thread is
   * joined and a later account can start its own scoped operation. */
  if (historyApply.active && !wetrakr_connected()) history_apply_tick(time(NULL));
  if (planningSync.active && !planning_sync_current()) {
    SB_DEBUG_LOG("[wetrakr-sync] Abandoning stale pass after Origin account/profile switch\n");
    planningSyncGeneration++;
    planningImportToken++;
    cJSON_Delete(planningSync.movies);
    cJSON_Delete(planningSync.shows);
    cJSON_Delete(planningSync.playingMovies);
    cJSON_Delete(planningSync.playingEpisodes);
    cJSON_Delete(planningSync.droppedMovies);
    cJSON_Delete(planningSync.droppedShows);
    cJSON_Delete(planningSync.exportEntries);
    cJSON_Delete(planningSync.exportQueuedEntries);
    cJSON_Delete(planningSync.exportMovies);
    cJSON_Delete(planningSync.exportShows);
    cJSON_Delete(planningSync.progressBatch);
    cJSON_Delete(planningSync.progressUpload);
    cJSON_Delete(planningSync.progressUploadMovies);
    cJSON_Delete(planningSync.progressUploadShows);
    cJSON_Delete(planningSync.progressMissingItems);
    memset(&planningSync, 0, sizeof planningSync);
    /* Keep the existing periodic deadline as well as planningSyncRequestedAt:
     * the queued request, not an unconditional immediate restart, controls timing. */
    /* Keep planningSyncRequestedAt: the new account's queued request must
     * survive disposal of the old account's in-flight pass. */
  }
  if (planningSync.active && planningSync.importing)
    STALL_STEP("WeTrakr: lists taken in", planning_import_tick());
  if (planningSync.active && planningSync.progressImporting)
    STALL_STEP("WeTrakr: positions taken in, and saved", planning_progress_tick());
  if (planningSync.active && planningSync.progressMissingActive)
    STALL_STEP("WeTrakr: positions of titles not here yet", planning_progress_import_missing_tick());
  if (planningSync.active && planningSync.progressExportScanning)
    STALL_STEP("WeTrakr: positions looked through to send", planning_progress_export_tick());
  if (planningSync.active && planningSync.exportResolving)
    STALL_STEP("WeTrakr: My List looked through to send", planning_export_tick());
  if (!initialized || !wetrakr_connected() || refreshRequest) return;
  time_t now = time(NULL);
  int full_due = !planningSyncNextAt || now >= planningSyncNextAt;
  int request_due = planningSyncRequestedAt && now >= planningSyncRequestedAt;
  int progress_retry_due = planningSyncProgressRetryAt && now >= planningSyncProgressRetryAt;
  if (!planningSync.active && !historyWorkerRunning && !historyApply.active &&
      (request_due || progress_retry_due || full_due)) {
    int progress_only = !full_due && !planningSyncFullRequested &&
                        (planningSyncProgressOnlyRequested || progress_retry_due);
    STALL_STEP("WeTrakr: a sync started", planning_sync_start_mode(progress_only));
  }
  STALL_STEP("WeTrakr: watched history", wetrakr_history_worker_tick(now));
  int busy = historyApply.active || planningSync.active || app_away() || (player_open() && !player_paused());
  STALL_STEP("WeTrakr: names looked up", lib_history_names_tick(now, busy));
  STALL_STEP("WeTrakr: dropped titles", drops_tick(now, busy));
  STALL_STEP("WeTrakr: marks from the account", lib_wetrakr_tell_tick(now, busy || historyWorkerRunning));
  refusal_tick(now);
  STALL_STEP("WeTrakr: titles imported", import_tick(now, busy || historyWorkerRunning));
  STALL_STEP("WeTrakr: the accounts' lists", lists_tick(now, busy || historyWorkerRunning));
  if (persistPending) {
    if (now < persistRetryAt) return;
    if (save_auth()) { persistPending = 0; persistRetryAt = 0; }
    else { persistRetryAt = now + 60; return; }
  }
  if (!expiresAt || now < expiresAt - 600 || now < refreshRetryAt) return;
  cJSON *j = cJSON_CreateObject();
  if (!j) return;
  cJSON_AddStringToObject(j, "refresh_token", refreshToken);
  char *body = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (!body) return;
  char h[512];
  headers(h, sizeof h, NULL);
  refreshRequest = 1;
  unsigned id = net_post_hdr_t(WETRAKR_API "/oauth/token/refresh", body, "application/json", h, 15000,
                               refresh_answer, (void *)(uintptr_t)tokenGeneration);
  if (!id) {
    refreshRequest = 0;
    refreshRetryAt = now + 60;
  }
  memset(body, 0, strlen(body));
  free(body);
}

void wetrakr_init(void) {
  if (initialized) return;
  initialized = 1;
  if (SBK_WETRAKR_CLIENT_ID_LEN > 0 && SBK_WETRAKR_CLIENT_ID_LEN < sizeof clientId) {
    for (int i = 0; i < SBK_WETRAKR_CLIENT_ID_LEN; i++)
      clientId[i] = (char)(SBK_WETRAKR_CLIENT_ID[i] ^ SBK_WETRAKR_CLIENT_ID_PAD[i % 32]);
    clientId[SBK_WETRAKR_CLIENT_ID_LEN] = 0;
  }
  snprintf(authPath, sizeof authPath, "%s/wetrakr.auth", store_data_dir());
  outboxPath[0] = 0;
  load_auth();
  (void)outbox_load();
  wetrakr_lib_init();
}
void wetrakr_connect(void) {
  if (!initialized) wetrakr_init();
  if (!clientId[0]) {
    toast(T("Add WETRAKR_CLIENT_ID to your private keys.env before building"), 4000, NULL);
    return;
  }
  if (wetrakr_connected()) {
    toast(T("WeTrakr is already connected"), 2200, NULL);
    return;
  }
  if (deviceRequest) return;
  cJSON *j = cJSON_CreateObject();
  if (!j) return;
  cJSON_AddStringToObject(j, "client_id", clientId);
  char *body = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (!body) return;
  char h[512];
  headers(h, sizeof h, NULL);
  deviceRequest = 1;
  authGeneration++;
  unsigned id = net_post_hdr_t(WETRAKR_API "/oauth/device/code", body, "application/json", h, 15000,
                               device_answer, (void *)(uintptr_t)authGeneration);
  if (!id) {
    deviceRequest = 0;
    toast(T("Could not queue WeTrakr authorization"), 3000, NULL);
  }
  free(body);
}
static void logout_answer(int status, const unsigned char *body, size_t len, void *ud) {
  (void)status; (void)body; (void)len; (void)ud;
}
void wetrakr_disconnect(void) {
  if (!initialized) wetrakr_init();
  scrobble_reset();
  lateStartKey[0] = lastCompletedKey[0] = 0;
  lateStartProgress = 0.0;
  lastCompletedPlaybackId = 0;
  if (!wetrakr_connected()) { clear_auth(); return; }
  cJSON *j = cJSON_CreateObject();
  if (!j) { clear_auth(); return; }
  cJSON_AddStringToObject(j, "refresh_token", refreshToken);
  char *body = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  char h[640];
  headers(h, sizeof h, accessToken);
  clear_auth(); /* local sign-out succeeds even if the network is unavailable */
  if (body) {
    net_post_hdr_t(WETRAKR_API "/oauth/logout", body, "application/json", h, 12000, logout_answer, NULL);
    memset(body, 0, strlen(body));
    free(body);
  }
  toast(T("WeTrakr disconnected"), 2200, NULL);
}
