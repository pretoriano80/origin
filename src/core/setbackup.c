#include "core/setbackup.h"
#include "core/store.h"
#include "core/storescope.h"
#include "core/usb.h"
#include "platform/plat.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* a new setting is added here to be kept (tests/setbackup says which of Settings' rows are not) */
static const char *const KEYS[] = {
  /* appearance and tabs */
  "uiLang", "accent", "posterCards", "cwCards", "cwNext", "cwUpcoming", "homeNext", "homeMyList", "browseLayout",
  "browseFilters", "watchNextRow", "watchNextOpen", "watchNextCw", "watchNextEp", "watchNextRecs", "watchNextList",
  "watchNextCats", "iconTitle", "titleHide", "reduceMotion", "cardGrow", "cardDelay", "posterShine", "ssDelay",
  "uiScale", "screenFit", "showsTab", "moviesTab", "animeTab", "catalogueTab", "liveTab", "videosTab", "filesTab",
  "liveOpen", "liveAddon", "homeRows", "catalogueRows", "homeCollections", "homeLayout", "heroSource", "searchFrom",
  "sugLang", "services", "addonMeta", "libSort", "libPick", "uiSound", "uiSoundVol",
  /* recommendations and trailers */
  "recsOn", "recsRegion", "recsHideCinema", "recsPaused", "recsNoAnime", "bgPreview", "bgTrailer", "bgTrailerVol",
  "trailerLang", "trailerQuality",
  /* playback */
  "seekStep", "instantSeek", "seekPreview", "bingeWatch", "autoSkipIntro", "bufferAhead", "startBuffer", "debridAhead",
  "aspectMode", "ownConnectionFirst", "discordStatus", "matchFrameRate", "sleepTimer", "holdToBoost", "bgAudio",
  "pictureInPicture", "externalPlayer", "pipAuto", "resumeLast", "dvPrefer", "dv5Convert", "dv7Convert", "autoBest",
  "autoBestMode", "autoBestWait", "autoBestNoLang", "autoBestOrder", "autoBestRank", "autoAddonOrder",
  "preserveAddonOrder", "prefRes", "prefQuality", "prefStreamType", "prefMaxGB", "prefAvoid", "streamOnly",
  "streamOnlyLangs", "stillWatching",
  /* sound and subtitles */
  "enableDefaultAudioTrack", "defaultAudioTrack", "defaultAudioTrack2", "forceOrigAudio", "dtsMode", "truehdMode",
  "audioStereo", "audioVoices", "subsLang", "subsLang2", "subsProvider", "subsOpenSubtitles", "subtitleSize",
  "subsColor", "subsOpacity", "subsOutlineColor", "subsBgStyle", "subsPos", "subsAssStyle", "subsAutoSync", "subsShown",
  "subsShownLanguages", "subsEdge", "subsFileFirst", "subsForced", "subsFont", "subsFontName", "subsFontPath",
  "subsNeeded", "subsHdrOpacity",
  /* the app */
  "persistentCache", "persistentCachePct", "imgDecode", "imgMemory", "updAuto", "nerdStats", "debugLogs", "partyOn",
  "askProfile", "wetrakrAutoImport", "torboxDelete"
};
/* one for each addon, catalogue, language or drive. whole: those not in the file are taken out */
static const struct {
  const char *begins;
  int whole;
} EACH[] = {
  { "adOn_", 1 }, { "seOn_", 1 }, { "hrow_", 1 }, { "recsLang", 1 }, { "debridCache", 0 }, { "usbCache_", 0 }
};
#define NKEYS (sizeof KEYS / sizeof *KEYS)
#define NEACH (sizeof EACH / sizeof *EACH)

static int each_of(const char *k) {
  for (size_t i = 0; i < NEACH; i++)
    if (!strncmp(k, EACH[i].begins, strlen(EACH[i].begins)))
      return (int)i;
  return -1;
}
int setbackup_key(const char *k) {
  if (!k || strstr(k, "://"))
    return 0; /* (an addon known by its address alone: it may hold a sign-in) */
  for (size_t i = 0; i < NKEYS; i++)
    if (!strcmp(k, KEYS[i]))
      return 1;
  return each_of(k) >= 0;
}
static int is_node(const char *k) { /* the ones that are not a string */
  return !strcmp(k, "services") || !strcmp(k, "homeRows") || !strcmp(k, "catalogueRows") ||
         !strcmp(k, "streamOnlyLangs") || !strcmp(k, "subsShownLanguages");
}
static int fits(const char *k, const cJSON *v) { /* the kind of value it has, and no address in it */
  if (cJSON_IsString(v))
    return !is_node(k) && v->valuestring && strlen(v->valuestring) < 4096 && !strstr(v->valuestring, "://");
  if (!is_node(k) || !(cJSON_IsArray(v) || cJSON_IsObject(v)))
    return 0;
  char *t = cJSON_PrintUnformatted(v);
  int ok = t && strlen(t) < 65536 && !strstr(t, "://");
  free(t);
  return ok;
}
cJSON *setbackup_pick(const cJSON *state) {
  cJSON *o = cJSON_CreateObject();
  const cJSON *v;
  int ok = o != NULL;
  for (size_t i = 0; ok && i < NKEYS; i++) { /* (one never chosen is said too: restoring makes it so again) */
    v = cJSON_GetObjectItemCaseSensitive(state, KEYS[i]);
    if (v && !fits(KEYS[i], v))
      continue;
    cJSON *c = v ? cJSON_Duplicate(v, 1) : cJSON_CreateNull();
    ok = c && cJSON_AddItemToObject(o, KEYS[i], c);
  }
  cJSON_ArrayForEach(v, state) {
    if (!ok)
      break;
    if (!v->string || each_of(v->string) < 0 || !setbackup_key(v->string) || !fits(v->string, v))
      continue;
    cJSON *c = cJSON_Duplicate(v, 1);
    ok = c && cJSON_AddItemToObject(o, v->string, c);
  }
  if (!ok) {
    cJSON_Delete(o);
    return NULL;
  }
  return o;
}
int setbackup_apply(cJSON *state, const cJSON *settings) {
  int n = 0;
  const cJSON *v;
  if (!cJSON_IsObject(state) || !cJSON_IsObject(settings))
    return 0;
  for (cJSON *c = state->child, *next; c; c = next) {
    next = c->next;
    int e = c->string ? each_of(c->string) : -1;
    if (e >= 0 && EACH[e].whole && setbackup_key(c->string) && !cJSON_GetObjectItemCaseSensitive(settings, c->string)) {
      cJSON_Delete(cJSON_DetachItemViaPointer(state, c));
      n++;
    }
  }
  cJSON_ArrayForEach(v, settings) {
    if (!v->string || !setbackup_key(v->string))
      continue; /* (whatever else a file may hold is left alone) */
    cJSON *old = cJSON_GetObjectItemCaseSensitive(state, v->string);
    if (cJSON_IsNull(v)) {
      if (old) {
        cJSON_DeleteItemFromObjectCaseSensitive(state, v->string);
        n++;
      }
      continue;
    }
    if (!fits(v->string, v) || (old && cJSON_Compare(old, v, 1)))
      continue;
    cJSON *c = cJSON_Duplicate(v, 1);
    if (!c)
      continue;
    if (old ? cJSON_ReplaceItemInObjectCaseSensitive(state, v->string, c) : cJSON_AddItemToObject(state, v->string, c))
      n++;
    else
      cJSON_Delete(c);
  }
  return n;
}

#ifndef SETBACKUP_PURE
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static SetBackupState state;
static cJSON *found; /* what a file read holds, until it is put back or dropped */
typedef struct {
  char path[1200];
  char *text; /* to write; NULL: read */
} Job;
static void *run(void *a) {
  Job *j = a;
  SetBackupState end;
  cJSON *got = NULL;
  plat_thread_background(10);
  if (j->text)
    end = store_write_atomic(j->path, j->text, strlen(j->text)) ? SETBACKUP_SAVED : SETBACKUP_SAVE_FAILED;
  else {
    struct stat st;
    int there = !stat(j->path, &st), present = 0;
    if (there && S_ISREG(st.st_mode) && st.st_size < 1 << 20)
      got = store_load_json(j->path, &present);
    if (got && cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(got, "settings")))
      end = SETBACKUP_LOADED;
    else {
      cJSON_Delete(got);
      got = NULL;
      end = there ? SETBACKUP_BAD_FILE : SETBACKUP_NO_FILE;
    }
  }
  fprintf(stderr, "[backup] settings %s: %s\n", j->text ? "to the USB drive" : "from the USB drive",
          end == SETBACKUP_SAVED      ? "saved"
          : end == SETBACKUP_LOADED   ? "found"
          : end == SETBACKUP_NO_FILE  ? "none there"
          : end == SETBACKUP_BAD_FILE ? "not readable"
                                      : strerror(errno));
  pthread_mutex_lock(&mu);
  cJSON_Delete(found);
  found = got;
  state = end;
  pthread_mutex_unlock(&mu);
  free(j->text);
  free(j);
  return NULL;
}
static int start(char *text) { /* takes text */
  UsbDrive d;
  Job *j = usb_drive(&d) ? calloc(1, sizeof *j) : NULL;
  pthread_t th;
  pthread_mutex_lock(&mu);
  int ok = j && state != SETBACKUP_BUSY;
  if (ok) {
    char root[1100];
    usb_cache_root(root, sizeof root, d.mnt);
    snprintf(j->path, sizeof j->path, "%s/%s", root, SETBACKUP_FILE);
    j->text = text;
    ok = !pthread_create(&th, NULL, run, j);
    if (ok) {
      pthread_detach(th);
      state = SETBACKUP_BUSY;
    }
  }
  pthread_mutex_unlock(&mu);
  if (!ok) {
    free(j);
    free(text);
  }
  return ok;
}
int setbackup_save(void) {
  cJSON *o = cJSON_CreateObject(), *s = setbackup_pick(store_root_live());
  char *t = NULL;
  if (o && s && cJSON_AddItemToObject(o, "settings", s)) {
    s = NULL;
    cJSON_AddNumberToObject(o, "version", 1);
    cJSON_AddNumberToObject(o, "at", (double)time(NULL));
    t = cJSON_Print(o);
  }
  cJSON_Delete(s);
  cJSON_Delete(o);
  return t && start(t);
}
int setbackup_load(void) {
  return start(NULL);
}
SetBackupState setbackup_poll(double *at) {
  pthread_mutex_lock(&mu);
  SetBackupState s = state;
  if (s != SETBACKUP_BUSY)
    state = SETBACKUP_NONE;
  if (at) {
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(found, "at");
    *at = cJSON_IsNumber(n) ? n->valuedouble : 0;
  }
  pthread_mutex_unlock(&mu);
  return s;
}
int setbackup_restore(void) {
  pthread_mutex_lock(&mu);
  cJSON *f = found;
  found = NULL;
  pthread_mutex_unlock(&mu);
  if (!f)
    return 0;
  int n = setbackup_apply(store_root_live(), cJSON_GetObjectItemCaseSensitive(f, "settings"));
  cJSON_Delete(f);
  store_root_touched();
  int ok = store_flush();
  fprintf(stderr, "[backup] %d settings put back%s\n", n, ok ? "" : ", but not saved yet");
  return ok;
}
void setbackup_drop(void) {
  pthread_mutex_lock(&mu);
  cJSON_Delete(found);
  found = NULL;
  pthread_mutex_unlock(&mu);
}
#endif
