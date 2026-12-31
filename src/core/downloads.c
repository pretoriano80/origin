#include "core/utf8fit.h"
#include "core/downloads.h"

#ifdef __ANDROID__
#include "core/app.h"
#include "core/audiolang.h"
#include "core/best.h"
#include "core/form.h"
#include "core/json.h"
#include "core/net.h"
#include "core/prof.h"
#include "core/stprof.h"
#include "core/store.h"
#include "platform/plat.h"
#include "sha256.h"
#include <SDL2/SDL.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* Only the app thread edits the queue and asks addons for sources. The transfer thread owns its files. */
typedef struct {
  Download item;
  char owner[256], link[SHA256_BLOCK_SIZE * 2 + 1], hash[24], filename[256], name[256], description[512];
  unsigned long long addon;
  double size; /* of the chosen source, as its addon says (0: not said) */
  int exact, maxRes, refreshed;
  Stream *source; /* URLs and request headers stay in memory */
} Entry;

typedef struct {
  Stream source;
  char part[512], validator[512], final[512];
  SDL_atomic_t stop, done;
  SDL_SpinLock progressLock;
  long long bytes, total;
  DownloadState result;
  int expired;
} Transfer;

static Entry *entries;
static int count, nextKey, loaded, active, allowed, background, connected;
static int dirty, saveOk = 1;
static Uint32 lastSaveAttempt;
static Uint32 netChecked;
static unsigned lookup;
static Stream candidate;
static int candidateFound, twins;
static int candidateWorse; /* 1: there is no room for it */
static SDL_Thread *worker;
static Transfer transfer;
static char directory[448];

int downloads_enabled(void) {
  return form_touch();
}

int downloads_eligible(const Stream *s) {
  if (!s || s->p2p || s->cache == STREAM_CACHE_PENDING || sb_stream_is_limit(s) ||
      (strncasecmp(s->url, "http://", 7) && strncasecmp(s->url, "https://", 8)))
    return 0;
  const char *end = s->url + strcspn(s->url, "?#");
  return (end - s->url < 5 || strncasecmp(end - 5, ".m3u8", 5)) &&
         (end - s->url < 4 || strncasecmp(end - 4, ".mpd", 4));
}

static int owner_key(char *out, size_t cap) {
  if (!sb_signed_in())
    return 0;
  const char *id = sb_user_id();
  if (!*id)
    id = sb_user_email();
  if (!*id)
    return 0;
  /* (a Nuvio id names its profile; a Stremio account's own profile has the plain id, the others made here add their
     number and when they were made: the number is given again once one is removed) */
  int n = !acct_is_nuvio() && sp_local_only()
              ? snprintf(out, cap, "stremio:%s#%d.%lld", id, sp_current(), sp_made(sp_current()))
              : snprintf(out, cap, "%s:%s", acct_is_nuvio() ? "nuvio" : "stremio", id);
  return n > 0 && (size_t)n < cap;
}

static int visible(const Entry *e) {
  char owner[256];
  return owner_key(owner, sizeof owner) && !strcmp(owner, e->owner);
}

static Entry *find(int key) {
  for (int i = 0; i < count; i++)
    if (entries[i].item.key == key)
      return &entries[i];
  return NULL;
}

/* one title per show, whatever language each episode was added in: the list is sorted and grouped by it */
static void share_title(Entry *e) {
  for (const Entry *o = entries; o < e; o++)
    if (!strcmp(o->item.id, e->item.id) && !strcmp(o->owner, e->owner)) {
      memcpy(e->item.title, o->item.title, sizeof e->item.title);
      return;
    }
}

static void path(int key, const char *suffix, char *out, size_t cap) {
  snprintf(out, cap, "%s/%d.%s", directory, key, suffix);
}

static long long file_size(const char *file) {
  struct stat st;
  return !stat(file, &st) && S_ISREG(st.st_mode) ? st.st_size : 0;
}
static void delete_files(int key) {
  const char *suffixes[] = { "video", "part", "etag" };
  char file[512];
  for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; i++) {
    path(key, suffixes[i], file, sizeof file);
    unlink(file);
  }
}

/* what cannot be written is told as a failure and tried again when the user asks, not kept going in the back */
static void save_failed(int err) {
  fprintf(stderr, "[downloads] the list could not be saved: %s\n", strerror(err));
  for (int i = 0; i < count; i++)
    if (entries[i].item.state == DL_QUEUED)
      entries[i].item.state = err == ENOSPC || err == EDQUOT ? DL_NO_SPACE : DL_FAILED;
}

static int add_entry(cJSON *list, const Entry *e) { /* 0: out of memory */
  const Download *d = &e->item;
  cJSON *o = cJSON_CreateObject();
  if (!o || !cJSON_AddItemToArray(list, o)) {
    cJSON_Delete(o);
    return 0;
  }
  char addon[24];
  snprintf(addon, sizeof addon, "%llu", e->addon);
  return cJSON_AddNumberToObject(o, "key", d->key) && cJSON_AddStringToObject(o, "owner", e->owner) &&
         cJSON_AddStringToObject(o, "id", d->id) && cJSON_AddStringToObject(o, "vid", d->vid) &&
         cJSON_AddStringToObject(o, "type", d->type) && cJSON_AddStringToObject(o, "title", d->title) &&
         cJSON_AddStringToObject(o, "label", d->label) && cJSON_AddNumberToObject(o, "season", d->season) &&
         cJSON_AddNumberToObject(o, "episode", d->episode) && cJSON_AddNumberToObject(o, "state", d->state) &&
         cJSON_AddNumberToObject(o, "position", d->position) &&
         cJSON_AddNumberToObject(o, "positionAt", d->positionAt) && cJSON_AddNumberToObject(o, "maxRes", e->maxRes) &&
         (!e->exact ||
          (cJSON_AddStringToObject(o, "addon", addon) && cJSON_AddStringToObject(o, "link", e->link) &&
           cJSON_AddNumberToObject(o, "size", e->size) && cJSON_AddStringToObject(o, "hash", e->hash) &&
           cJSON_AddStringToObject(o, "filename", e->filename) && cJSON_AddStringToObject(o, "name", e->name) &&
           cJSON_AddStringToObject(o, "description", e->description)));
}

static void save(void) {
  cJSON *root = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(root, "items");
  int ok = list && cJSON_AddNumberToObject(root, "next", nextKey);
  for (int i = 0; ok && i < count; i++)
    ok = add_entry(list, &entries[i]);
  char *json = ok ? cJSON_PrintUnformatted(root) : NULL;
  cJSON_Delete(root);
  if (!json) {
    save_failed(ENOMEM);
    return;
  }
  char file[512], temp[512];
  snprintf(file, sizeof file, "%s/index.json", directory);
  snprintf(temp, sizeof temp, "%s/index.tmp", directory);
  errno = 0;
  FILE *f = fopen(temp, "wb");
  ok = f && fputs(json, f) >= 0 && !fflush(f) && !fsync(fileno(f));
  int err = errno;
  if (f && fclose(f) && ok) {
    ok = 0;
    err = errno;
  }
  if (ok && rename(temp, file)) {
    ok = 0;
    err = errno;
  }
  if (ok) {
    dirty = 0;
  } else {
    unlink(temp);
    save_failed(err);
  }
  free(json);
}

/* every entry names its files, its video and whose it is, and no two have the same files */
static int list_ok(const cJSON *list) {
  const cJSON *o, *p;
  if (!list)
    return 0;
  cJSON_ArrayForEach(o, list) {
    double key = js_num(o, "key", 0);
    if (!(key >= 1 && key < INT_MAX) || key != (int)key || !*js_str(o, "owner", "") || !*js_str(o, "id", "") ||
        !*js_str(o, "vid", ""))
      return 0;
    for (p = list->child; p != o; p = p->next)
      if (js_num(p, "key", 0) == key)
        return 0;
  }
  return 1;
}

/* An index that is there but cannot be read leaves "loaded" off: nothing is added or written over it, and it is tried
   again later. shortcut: a damaged index keeps downloads off until the app's data is cleared; rebuild it from the files
   if that is ever reported. */
static void load(void) {
  static Uint32 failedAt;
  if (loaded || !downloads_enabled() || (failedAt && SDL_GetTicks() - failedAt < 5000))
    return;
  failedAt = SDL_GetTicks() | 1;
  int len = snprintf(directory, sizeof directory, "%s/downloads", store_data_dir());
  if (len < 0 || (size_t)len >= sizeof directory || (mkdir(directory, 0700) && errno != EEXIST))
    return;
  char file[512];
  snprintf(file, sizeof file, "%s/index.json", directory);
  cJSON *root = NULL;
  FILE *f = fopen(file, "rb");
  if (!f && errno != ENOENT)
    return;
  if (f) {
    size_t n = (size_t)file_size(file);
    char *json = malloc(n + 1);
    if (json && fread(json, 1, n, f) == n) {
      json[n] = 0;
      root = cJSON_Parse(json);
    }
    free(json);
    fclose(f);
  }
  const cJSON *list = js_arr(root, "items"), *o;
  entries = f && !list_ok(list) ? NULL : calloc((size_t)cJSON_GetArraySize(list) + 1, sizeof *entries);
  if (!entries) {
    fprintf(stderr, "[downloads] the saved list could not be read\n");
    cJSON_Delete(root);
    return;
  }
  loaded = 1;
  failedAt = 0;
  nextKey = (int)js_num(root, "next", 1);
  if (nextKey < 1)
    nextKey = 1;
  cJSON_ArrayForEach(o, list) {
    Entry *e = &entries[count];
    Download *d = &e->item;
    d->key = (int)js_num(o, "key", 0);
    d->season = (int)js_num(o, "season", -1);
    d->episode = (int)js_num(o, "episode", 0);
    d->state = (int)js_num(o, "state", DL_FAILED);
    d->position = js_num(o, "position", 0);
    d->positionAt = js_num(o, "positionAt", 0);
    e->maxRes = (int)js_num(o, "maxRes", 0);
    snprintf(d->id, sizeof d->id, "%s", js_str(o, "id", ""));
    snprintf(d->vid, sizeof d->vid, "%s", js_str(o, "vid", ""));
    snprintf(d->type, sizeof d->type, "%s", js_str(o, "type", ""));
    utf8_fit(d->title, sizeof d->title, js_str(o, "title", ""));
    utf8_fit(d->label, sizeof d->label, js_str(o, "label", ""));
    snprintf(e->owner, sizeof e->owner, "%s", js_str(o, "owner", ""));
    const char *addon = js_str(o, "addon", NULL);
    e->exact = addon != NULL;
    e->addon = addon ? strtoull(addon, NULL, 10) : 0;
    snprintf(e->link, sizeof e->link, "%s", js_str(o, "link", ""));
    e->size = js_num(o, "size", 0);
    snprintf(e->hash, sizeof e->hash, "%s", js_str(o, "hash", ""));
    utf8_fit(e->filename, sizeof e->filename, js_str(o, "filename", ""));
    utf8_fit(e->name, sizeof e->name, js_str(o, "name", ""));
    utf8_fit(e->description, sizeof e->description, js_str(o, "description", ""));
    utf8_end(e->name); /* (older versions saved half a character at the end) */
    utf8_end(e->description);
    utf8_end(e->filename);
    if (nextKey <= d->key)
      nextKey = d->key + 1;
    if (d->state == DL_REMOVING) {
      delete_files(d->key);
      dirty = 1;
      continue;
    }
    path(d->key, "video", file, sizeof file);
    d->bytes = file_size(file);
    if (d->bytes) {
      d->total = d->bytes;
      d->state = DL_READY;
    } else {
      path(d->key, "part", file, sizeof file);
      d->bytes = file_size(file);
      if (d->state == DL_RUNNING || d->state == DL_FINDING)
        d->state = DL_QUEUED;
      if (d->state == DL_READY)
        d->state = DL_FAILED;
    }
    share_title(e);
    count++;
  }
  cJSON_Delete(root);
}

/* a link and its headers as a digest: they can hold credentials, so they are never written to disk */
static void link_digest(const Stream *s, char out[SHA256_BLOCK_SIZE * 2 + 1]) {
  SHA256_CTX hash;
  unsigned char sum[SHA256_BLOCK_SIZE];
  sha256_init(&hash);
  sha256_update(&hash, (const unsigned char *)s->url, strlen(s->url) + 1);
  sha256_update(&hash, (const unsigned char *)s->hdrs, strlen(s->hdrs));
  sha256_final(&hash, sum);
  for (size_t i = 0; i < sizeof sum; i++)
    snprintf(out + 2 * i, 3, "%02x", sum[i]);
}

static int select_source(Entry *e, const Stream *s) {
  Stream *copy = malloc(sizeof *copy);
  if (!copy)
    return 0;
  *copy = *s;
  free(e->source);
  e->source = copy;
  e->exact = 1;
  e->addon = s->addonKey;
  link_digest(s, e->link);
  e->size = s->size > 0 ? s->size : 0;
  utf8_fit(e->name, sizeof e->name, s->name);
  utf8_fit(e->filename, sizeof e->filename, s->filename);
  snprintf(e->hash, sizeof e->hash, "%s", s->hash);
  utf8_fit(e->description, sizeof e->description, s->title);
  return 1;
}

int downloads_add(const Download *item, const Stream *source, int maxResolution) {
  load();
  char owner[256];
  if (!loaded || !item->id[0] || !item->vid[0] || !owner_key(owner, sizeof owner) ||
      (source && !downloads_eligible(source)))
    return DL_ADD_FAILED;
  for (int i = 0; i < count; i++) {
    Entry *e = &entries[i];
    if (strcmp(e->owner, owner) || strcmp(e->item.id, item->id) || strcmp(e->item.vid, item->vid))
      continue;
    if (item->season >= 0 && (e->item.season != item->season || e->item.episode != item->episode)) {
      e->item.season = item->season;
      e->item.episode = item->episode;
      dirty = 1;
    }
    if (!source || e->item.key == active ||
        (e->item.state != DL_FAILED && e->item.state != DL_UNAVAILABLE && e->item.state != DL_NO_SPACE))
      return DL_ADD_EXISTS;
    if (!select_source(e, source))
      return DL_ADD_FAILED;
    downloads_retry(e->item.key);
    return DL_ADD_OK;
  }
  Entry *next = realloc(entries, (size_t)(count + 1) * sizeof *entries);
  if (!next)
    return DL_ADD_FAILED;
  entries = next;
  Entry *e = &entries[count];
  *e = (Entry){ .item = *item, .maxRes = maxResolution };
  if (source && !select_source(e, source))
    return DL_ADD_FAILED;
  snprintf(e->owner, sizeof e->owner, "%s", owner);
  e->item.key = nextKey++;
  e->item.state = DL_QUEUED;
  share_title(e);
  count++;
  dirty = 1;
  saveOk = 1;
  netChecked = 0; /* Android is asked for background time now, not at the next check: the user may leave at once */
  return DL_ADD_OK;
}

int downloads_count(void) {
  load();
  int n = 0;
  for (int i = 0; i < count; i++)
    n += entries[i].item.state != DL_REMOVING && visible(&entries[i]);
  return n;
}

const Download *downloads_at(int i) {
  for (int j = 0; j < count; j++)
    if (entries[j].item.state != DL_REMOVING && visible(&entries[j]) && i-- == 0)
      return &entries[j].item;
  return NULL;
}

int downloads_list(const Download **out, int max) {
  char owner[256];
  int n = 0;
  if (!owner_key(owner, sizeof owner))
    return 0;
  for (int i = 0; i < count && n < max; i++)
    if (entries[i].item.state != DL_REMOVING && !strcmp(entries[i].owner, owner))
      out[n++] = &entries[i].item;
  return n;
}

const Download *downloads_get(int key) {
  Entry *e = find(key);
  return e && e->item.state != DL_REMOVING && visible(e) ? &e->item : NULL;
}

const Download *downloads_ready(const char *id, const char *vid) {
  char owner[256];
  load();
  if (!count || !owner_key(owner, sizeof owner))
    return NULL;
  for (int i = 0; i < count; i++) {
    const Download *d = &entries[i].item;
    if (d->state == DL_READY && !strcmp(d->vid, vid) && !strcmp(d->id, id) && !strcmp(entries[i].owner, owner))
      return d;
  }
  return NULL;
}

int downloads_ready_season(const char *id, int season) {
  char owner[256];
  int n = 0;
  load();
  if (!count || !owner_key(owner, sizeof owner))
    return 0;
  for (int i = 0; i < count; i++) {
    const Download *d = &entries[i].item;
    n += d->state == DL_READY && d->season == season && !strcmp(d->id, id) && !strcmp(entries[i].owner, owner);
  }
  return n;
}

const Download *downloads_next(int key, const char *vid) {
  const Download *now = downloads_get(key);
  if (!now || now->season < 0)
    return NULL;
  if (vid)
    return *vid ? downloads_ready(now->id, vid) : NULL;
  for (int i = 0; i < count; i++) {
    const Download *d = &entries[i].item;
    if (d->state == DL_READY && d->season == now->season && d->episode == now->episode + 1 && !strcmp(d->id, now->id) &&
        visible(&entries[i]))
      return d;
  }
  return NULL;
}

double downloads_start(const Download *d, double libSec, double libAt) {
  if (libAt <= 0)
    return d->position;
  if (d->positionAt > 0)
    return libAt >= d->positionAt ? libSec : d->position;
  return libSec > d->position ? libSec : d->position; /* (left by an older version, with no date: the farther one) */
}

int downloads_path(int key, char *out, size_t cap) {
  const Download *d = downloads_get(key);
  if (!d || d->state != DL_READY)
    return 0;
  path(key, "video", out, cap);
  return file_size(out) > 0;
}

void downloads_save_position(int key, double position) {
  Entry *e = find(key);
  if (e && visible(e) && e->item.state == DL_READY) {
    e->item.position = position;
    e->item.positionAt = time(NULL) * 1000.0; /* (whole seconds, as the library's) */
    dirty = 1;
  }
}

int downloads_wifi_only(void) {
  return strcmp(store_get("downloadsWifi", "true"), "false") != 0;
}
void downloads_set_wifi_only(int on) {
  store_set("downloadsWifi", on ? "true" : "false");
  netChecked = 0;
}
int downloads_waiting_wifi(void) {
  return downloads_wifi_only() && !allowed;
}
int downloads_busy(void) {
  return active != 0;
}

/* Keep a partial file only with a strong validator for the exact request. Signed URLs can be issued again, but if
   they change the transfer starts from zero. The sidecar contains a digest, never the URL or credentials. */
typedef struct {
  Transfer *t;
  FILE *file;
  long long offset, bytes, total, length, from, to, rangeTotal;
  char digest[SHA256_BLOCK_SIZE * 2 + 1], etag[256], previous[256];
  unsigned char probe[12];
  size_t probed;
  int status, checked, rejected, encoded, failed, space, badRange, notice;
} Response;

static void response_header(const char *line, void *ud) {
  Response *r = ud;
  if (!strncasecmp(line, "HTTP/", 5)) {
    const char *p = strchr(line, ' ');
    r->status = p ? atoi(p + 1) : 0;
    r->length = r->from = r->to = r->rangeTotal = -1;
    r->etag[0] = 0;
    r->rejected = r->encoded = 0;
  } else if (!strncasecmp(line, "Content-Range:", 14)) {
    sscanf(line + 14, " bytes %lld-%lld/%lld", &r->from, &r->to, &r->rangeTotal);
  } else if (!strncasecmp(line, "Content-Length:", 15)) {
    sscanf(line + 15, "%lld", &r->length);
  } else if (!strncasecmp(line, "ETag:", 5)) {
    const char *p = line + 5 + strspn(line + 5, " \t");
    size_t n = strcspn(p, "\r\n");
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
      n--;
    if (n > 1 && n < sizeof r->etag && p[0] == '"' && p[n - 1] == '"')
      snprintf(r->etag, sizeof r->etag, "%.*s", (int)n, p);
  } else if (!strncasecmp(line, "Content-Type:", 13)) {
    const char *p = line + 13 + strspn(line + 13, " \t");
    r->rejected = !strncasecmp(p, "text/", 5) || strcasestr(p, "mpegurl") || strcasestr(p, "dash+xml") ||
                  strcasestr(p, "application/json");
  } else if (!strncasecmp(line, "Content-Encoding:", 17)) {
    const char *p = line + 17 + strspn(line + 17, " \t");
    r->encoded = strncasecmp(p, "identity", 8) != 0;
  }
}

static int check_space(long long remaining) {
  struct statvfs fs;
  if (!statvfs(directory, &fs)) {
    unsigned long long freeBytes = (unsigned long long)fs.f_bavail * fs.f_frsize;
    if (freeBytes < 32 * 1024 * 1024ULL ||
        (remaining > 0 && freeBytes - 32 * 1024 * 1024ULL < (unsigned long long)remaining))
      return 0;
  }
  return 1;
}

static int fail_io(Response *r) {
  r->space = errno == ENOSPC || errno == EDQUOT;
  r->failed = 1;
  return 0;
}

/* a link that has run out often answers with a short clip saying so: a few MB where the addon told of a whole film */
static int is_notice(const Response *r, long long bytes) {
  return bytes >= 0 && bytes < 50 * 1000 * 1000 && r->t->source.size > bytes * 10.0;
}

static int start_response(Response *r) {
  if (r->encoded || (r->status != 200 && r->status != 206))
    return 0;
  if (r->status == 206) {
    if (!r->offset || r->from != r->offset || r->rangeTotal <= r->from || r->to != r->rangeTotal - 1 ||
        strcmp(r->etag, r->previous) || (r->length >= 0 && r->length != r->rangeTotal - r->from)) {
      r->badRange = 1;
      return 0;
    }
    r->total = r->rangeTotal;
  } else {
    r->offset = 0; /* If-Range failed or the server ignored Range: write a fresh file */
    r->total = r->length;
    if (is_notice(r, r->total)) {
      r->notice = 1;
      return 0;
    }
  }
  if (!check_space(r->total - file_size(r->t->part))) { /* (what is there is gone on with, or makes room) */
    r->space = 1;
    return 0;
  }
  r->checked = 1;
  r->bytes = r->offset;
  if (r->offset) {
    r->file = fopen(r->t->part, "ab");
    return r->file ? 1 : fail_io(r);
  }
  /* Invalidate the old sidecar before truncating, then save the new validator before writing to the file. */
  unlink(r->t->validator);
  r->file = fopen(r->t->part, "wb");
  if (!r->file)
    return fail_io(r);
  if (r->etag[0]) {
    FILE *v = fopen(r->t->validator, "w");
    if (v) {
      int ok = fprintf(v, "%s\n%s\n", r->digest, r->etag) > 0 && !fflush(v) && !fsync(fileno(v));
      if (fclose(v) || !ok)
        unlink(r->t->validator);
    }
  }
  return 1;
}

static int write_data(Response *r, const unsigned char *p, size_t n) {
  if (r->total >= 0 && (long long)n > r->total - r->bytes) {
    r->rejected = 1;
    return 0;
  }
  if (r->total < 0 && (r->bytes / (8 * 1024 * 1024) != (r->bytes + (long long)n) / (8 * 1024 * 1024)) &&
      !check_space((long long)n)) {
    r->space = 1;
    return 0;
  }
  if (fwrite(p, 1, n, r->file) != n)
    return fail_io(r);
  r->bytes += (long long)n;
  SDL_AtomicLock(&r->t->progressLock);
  r->t->bytes = r->bytes;
  r->t->total = r->total;
  SDL_AtomicUnlock(&r->t->progressLock);
  return 1;
}

static int response_data(const unsigned char *p, size_t n, void *ud) {
  Response *r = ud;
  if (SDL_AtomicGet(&r->t->stop))
    return 0;
  if (!p || (r->status >= 300 && r->status < 400))
    return 1;
  if (r->status != 200 && r->status != 206)
    return 0;
  if (r->rejected || (!r->checked && !start_response(r)))
    return 0;
  if (!r->offset && r->probed < sizeof r->probe) {
    size_t k = sizeof r->probe - r->probed;
    if (k > n)
      k = n;
    memcpy(r->probe + r->probed, p, k);
    r->probed += k;
    if (r->probed < sizeof r->probe)
      return 1;
    /* MP4/MOV or Matroska/WebM. Also catches manifests and add-on error pages served as octet-stream. */
    if (memcmp(r->probe + 4, "ftyp", 4) && memcmp(r->probe + 4, "moov", 4) && memcmp(r->probe + 4, "mdat", 4) &&
        memcmp(r->probe, "\x1a\x45\xdf\xa3", 4)) {
      r->rejected = 1;
      return 0;
    }
    if (!write_data(r, r->probe, sizeof r->probe))
      return 0;
    p += k;
    n -= k;
  }
  return !n || write_data(r, p, n);
}

static void resume_info(Response *r) {
  link_digest(&r->t->source, r->digest);
  FILE *v = fopen(r->t->validator, "r");
  if (!v)
    return;
  char digest[sizeof r->digest + 1];
  if (fgets(digest, sizeof digest, v) && !strncmp(digest, r->digest, sizeof r->digest - 1) &&
      digest[sizeof r->digest - 1] == '\n' && fgets(r->previous, sizeof r->previous, v)) {
    r->previous[strcspn(r->previous, "\r\n")] = 0;
    size_t n = strlen(r->previous);
    if (n > 1 && r->previous[0] == '"' && r->previous[n - 1] == '"')
      r->offset = file_size(r->t->part);
  }
  fclose(v);
}

static void request_headers(const Response *r, char *out, size_t cap) {
  /* The transfer owns the byte range and encoding; other headers are supplied by the selected addon. */
  out[0] = 0;
  const char *p = r->t->source.hdrs;
  size_t used = 0;
  while (*p) {
    size_t n = strcspn(p, "\r\n");
    if (n && strncasecmp(p, "Range:", 6) && strncasecmp(p, "If-Range:", 9) && strncasecmp(p, "Accept-Encoding:", 16) &&
        used + n + 2 < cap)
      used += (size_t)snprintf(out + used, cap - used, "%.*s\n", (int)n, p);
    p += n + strspn(p + n, "\r\n");
  }
  used += (size_t)snprintf(out + used, cap - used, "Accept-Encoding: identity");
  if (r->offset)
    snprintf(out + used, cap - used, "\nRange: bytes=%lld-\nIf-Range: %s", r->offset, r->previous);
}

static int run_transfer(void *ud) {
  Transfer *t = ud;
  Response r = { .t = t, .length = -1, .total = -1 };
  resume_info(&r);
  char headers[sizeof t->source.hdrs + 512]; /* (and the byte range) */
  request_headers(&r, headers, sizeof headers);
  int st = net_pipe_sync(t->source.url, headers, 0, response_header, response_data, &r, 30);
  if (r.file) {
    if (fflush(r.file) || fsync(fileno(r.file)))
      fail_io(&r);
    if (fclose(r.file))
      fail_io(&r);
  }
  if (r.file && (st == 200 || st == 206) && is_notice(&r, r.bytes)) /* (its length was not told before) */
    r.notice = r.rejected = 1;
  int answered = r.status == 200 || r.status == 206; /* (an error page says nothing about the file) */
  if (r.rejected && r.file) { /* what was written is no video */
    unlink(t->part);
    unlink(t->validator);
  }
  t->result = r.space ? DL_NO_SPACE : (r.rejected && answered) || r.notice ? DL_UNAVAILABLE : DL_FAILED;
  if ((st == 200 || st == 206) && r.checked && !r.rejected && !r.failed && r.bytes >= (long long)sizeof r.probe &&
      (r.total < 0 || r.bytes == r.total) && !rename(t->part, t->final)) {
    unlink(t->validator);
    t->result = DL_READY;
  } else if (r.status == 416 || r.badRange) {
    unlink(t->validator); /* the next attempt starts over */
  }
  t->expired = r.notice || r.status == 401 || r.status == 403 || r.status == 404 || r.status == 410;
  SDL_AtomicSet(&t->done, 1);
  return 0;
}

static void begin_transfer(Entry *e, const Stream *source) {
  memset(&transfer, 0, sizeof transfer);
  transfer.source = *source;
  path(active, "part", transfer.part, sizeof transfer.part);
  path(active, "etag", transfer.validator, sizeof transfer.validator);
  path(active, "video", transfer.final, sizeof transfer.final);
  transfer.bytes = e->item.bytes;
  transfer.total = source->size > 0 ? (long long)source->size : -1;
  e->item.total = transfer.total;
  e->item.state = DL_RUNNING;
  worker = SDL_CreateThread(run_transfer, "video-download", &transfer);
  if (!worker) {
    e->item.state = DL_FAILED;
    active = 0;
  }
  dirty = 1;
}

/* how surely this is the source that was chosen: 3 the same link, 2 the same file, 1 only the same name or words, 0
 * another */
static int match(const Entry *e, const Stream *s) {
  char link[sizeof e->link];
  if (s->addonKey != e->addon)
    return 0;
  link_digest(s, link);
  if (!strcmp(e->link, link))
    return 3;
  if (e->hash[0] && s->hash[0])
    return strcmp(e->hash, s->hash) ? 0 : 2;
  if (e->filename[0] && s->filename[0]) {
    if (strcmp(e->filename, s->filename) || (e->size > 0 && s->size > 0 && e->size != s->size))
      return 0;
    return e->size > 0 && s->size > 0 ? 2 : 1;
  }
  return (e->name[0] || e->description[0]) && !strcmp(e->name, s->name) && !strcmp(e->description, s->title);
}

/* the line a source is weighed against: a phone's storage is what is short, not the line. A file of up to about 16 Mbps
   goes before a remux of twice that and more, which is still taken when there is nothing lighter */
#define LINE_MBPS 40
static int resolution(const Stream *s) {
  char label[850];
  best_stream_info(s, label, sizeof label);
  const char *res = best_res_of(label);
  if (!res || !*res)
    return -1;
  if (!strcmp(res, "SD"))
    return 480;
  return !strcmp(res, "8K") ? 4320 : !strcmp(res, "4K") ? 2160 : atoi(res);
}

static void on_sources(StreamGroup *group, int index, void *ud) {
  (void)index;
  Entry *e = find(active);
  if ((unsigned)(uintptr_t)ud == lookup && e && visible(e) && e->item.state == DL_FINDING) {
    BestLangs langs; /* the user's audio languages, as for a stream that is played */
    audiolang_langs(e->item.type, e->item.id, &langs);
    for (int i = 0; i < group->n; i++) {
      const Stream *s = &group->items[i];
      if (!downloads_eligible(s))
        continue;
      if (e->exact) {
        int sure = match(e, s);
        twins = sure == 1 && candidateFound == 1 ? 1 : sure > candidateFound ? 0 : twins;
        if (sure > candidateFound) {
          candidate = *s;
          candidateFound = sure;
        }
        continue;
      }
      if (best_src_tier(s, &langs, 0) == BEST_TIER_HIDDEN)
        continue;
      if (e->maxRes) {
        int height = resolution(s);
        if (height < 0 || height > e->maxRes)
          continue;
      }
      double dur = best_dur(NULL, e->item.type);
      BestRate rate = { 0 };
      best_pick_l(&s, 1, dur, NULL, LINE_MBPS, &rate, &langs);
      /* (not dropped: a text can give the size of the whole season) */
      int large = rate.sized && !check_space((long long)(rate.need * dur * 60 / 8 * 1e6) - e->item.bytes);
      int worse = large;
      if (worse > candidateWorse && candidateFound)
        continue;
      int rival =
          candidateFound && worse == candidateWorse; /* (a better one takes its place only if it can be played) */
      const Stream *both[] = { &candidate, s }, **options = both + !rival; /* (the first is scored too) */
      if (best_pick_l(options, 1 + rival, dur, NULL, LINE_MBPS, &rate, &langs) == s && !rate.noPicture) {
        candidate = *s;
        candidateWorse = worse;
        candidateFound = 1;
      }
    }
  }
  free(group->items);
}

/* (sb_streams_ex reads an addon's whole list only for a caller that follows the answers) */
static void on_answer(int pending, int addons, int index, void *ud) {
  (void)pending;
  (void)addons;
  (void)index;
  (void)ud;
}

static void sources_done(int total, void *ud) {
  (void)total;
  Entry *e = find(active);
  if ((unsigned)(uintptr_t)ud != lookup || !e || e->item.state != DL_FINDING)
    return;
  if (!visible(e) || !allowed) {
    e->item.state = DL_QUEUED;
  } else if (candidateFound && !twins) { /* (two that only read the same: which was chosen cannot be told) */
    begin_transfer(e, &candidate);
    return;
  } else {
    e->item.state = DL_UNAVAILABLE;
  }
  active = 0;
  dirty = 1;
}

/* the title's details are in memory now if there are any: they can hold the video's own links */
static void on_title(cJSON *meta, void *ud) {
  (void)meta;
  Entry *e = find(active);
  if ((unsigned)(uintptr_t)ud == lookup && e && e->item.state == DL_FINDING)
    sb_streams_ex(e->item.type, e->item.vid, on_sources, sources_done, on_answer, ud);
}

static void stop_active(Entry *e) {
  if (e->item.key != active)
    return;
  if (worker) {
    SDL_AtomicSet(&transfer.stop, 1);
  } else {
    lookup++;
    active = 0;
  }
}

void downloads_pause(int key) {
  Entry *e = find(key);
  if (e && visible(e) && (e->item.state == DL_QUEUED || e->item.state == DL_FINDING || e->item.state == DL_RUNNING)) {
    stop_active(e);
    e->item.state = DL_PAUSED;
    dirty = 1;
  }
}

void downloads_retry(int key) {
  Entry *e = find(key);
  if (e && visible(e) &&
      (e->item.state == DL_PAUSED || e->item.state == DL_FAILED || e->item.state == DL_UNAVAILABLE ||
       e->item.state == DL_NO_SPACE)) {
    e->refreshed = 0;
    e->item.state = DL_QUEUED;
    dirty = saveOk = 1; /* (the user asks: saved now, whatever happened before) */
    netChecked = 0;
  }
}

static void remove_entry(Entry *e) {
  delete_files(e->item.key);
  free(e->source);
  count--;
  memmove(e, e + 1, (entries + count - e) * sizeof *e);
  dirty = 1;
}

static void drop(Entry *e) {
  stop_active(e);
  if (e->item.key == active && worker) {
    e->item.state = DL_REMOVING;
    dirty = 1;
  } else {
    remove_entry(e);
  }
}

void downloads_remove(int key) {
  Entry *e = find(key);
  if (e && visible(e))
    drop(e);
}

/* A profile that was removed takes its downloads with it. (An account with no profile list yet loses nothing.) */
static void drop_lost_profiles(void) {
  char own[256];
  int here = prof_count();
  if (!owner_key(own, sizeof own) || (acct_is_nuvio() && !here))
    return;
  size_t n = strcspn(own, "#");
  for (int i = count - 1; i >= 0; i--) {
    Entry *e = &entries[i];
    if (e->item.state == DL_REMOVING || strncmp(e->owner, own, n) || e->owner[n] != '#')
      continue;
    int there = 0;
    NvProfile p;
    for (int k = 0; k < here && !there; k++)
      if (prof_get(k, &p)) {
        char tail[48];
        if (acct_is_nuvio())
          snprintf(tail, sizeof tail, "%d", p.index);
        else
          snprintf(tail, sizeof tail, "%d.%lld", p.index, sp_made(p.index));
        there = !strcmp(e->owner + n + 1, tail);
      }
    if (!there)
      drop(e);
  }
}

static void worker_update(Entry *e) {
  SDL_AtomicLock(&transfer.progressLock);
  e->item.bytes = transfer.bytes;
  e->item.total = transfer.total;
  SDL_AtomicUnlock(&transfer.progressLock);
  if (!SDL_AtomicGet(&transfer.done))
    return;
  SDL_WaitThread(worker, NULL);
  worker = NULL;
  active = 0;
  if (e->item.state == DL_REMOVING) {
    remove_entry(e);
    return;
  }
  if (transfer.result == DL_READY) {
    free(e->source);
    e->source = NULL;
    e->item.state = DL_READY;
    e->item.bytes = e->item.total = file_size(transfer.final);
  } else {
    e->item.bytes = file_size(transfer.part);
    if (e->item.state == DL_RUNNING) {
      if (transfer.expired && !e->refreshed) {
        e->refreshed = 1;
        free(e->source);
        e->source = NULL;
        e->item.state = DL_QUEUED;
      } else {
        e->item.state = transfer.result;
      }
    }
  }
  dirty = 1;
}

void downloads_pump(void) {
  if (!downloads_enabled())
    return;
  load();
  if (!loaded)
    return;
  Uint32 now = SDL_GetTicks();
  if (dirty && now - lastSaveAttempt >= (saveOk ? 100 : 5000)) {
    lastSaveAttempt = now;
    save();
    saveOk = !dirty;
  }
  int check = !netChecked || now - netChecked >= 1000;
  if (check)
    drop_lost_profiles();
  Entry *e = find(active);
  if (check) {
    netChecked = now ? now : 1;
    connected = plat_download_network(downloads_wifi_only());
    int progress = -2; /* idle */
    if (connected) {
      for (int i = 0; i < count; i++) {
        Entry *pending = &entries[i];
        if (pending->item.state <= DL_RUNNING && visible(pending)) {
          progress = -1;
          break;
        }
      }
      if (progress == -1 && e && e->item.state == DL_RUNNING && e->item.total > 0) {
        long long pct = e->item.bytes * 100 / e->item.total;
        progress = pct > 100 ? 100 : (int)pct;
      }
    }
    background = plat_download_status(progress, !app_away());
  }
  allowed = connected && (!app_away() || background);
  if (e && (!allowed || !visible(e)) && (e->item.state == DL_FINDING || e->item.state == DL_RUNNING)) {
    stop_active(e);
    e->item.state = DL_QUEUED;
    dirty = 1;
  }
  if (worker)
    worker_update(e);
  if (active || !allowed || dirty)
    return;
  for (int i = 0; i < count; i++) {
    e = &entries[i];
    if (e->item.state != DL_QUEUED || !visible(e))
      continue;
    active = e->item.key;
    if (e->source) {
      begin_transfer(e, e->source);
    } else {
      e->item.state = DL_FINDING;
      candidateWorse = 0;
      candidateFound = twins = 0;
      sb_meta(e->item.type, e->item.id, on_title, (void *)(uintptr_t)++lookup);
    }
    break;
  }
}

void downloads_shutdown(void) {
  Entry *e = find(active);
  if (e) {
    stop_active(e);
    if (e->item.state == DL_RUNNING || e->item.state == DL_FINDING)
      e->item.state = DL_QUEUED;
  }
  if (worker)
    SDL_WaitThread(worker, NULL);
  worker = NULL;
  if (e && e->item.state == DL_REMOVING)
    remove_entry(e);
  if (loaded) {
    save();
    plat_download_status(-2, 0);
  }
  for (int i = 0; i < count; i++)
    free(entries[i].source);
  free(entries);
  entries = NULL;
  count = loaded = active = 0;
}
#else
int downloads_enabled(void) {
  return 0;
}
void downloads_pump(void) {}
void downloads_shutdown(void) {}
int downloads_eligible(const Stream *s) {
  return 0;
}
int downloads_add(const Download *item, const Stream *source, int maxResolution) {
  return DL_ADD_FAILED;
}
int downloads_count(void) {
  return 0;
}
const Download *downloads_at(int i) {
  return NULL;
}
int downloads_list(const Download **out, int max) {
  return 0;
}
const Download *downloads_get(int key) {
  return NULL;
}
const Download *downloads_ready(const char *id, const char *vid) {
  return NULL;
}
int downloads_ready_season(const char *id, int season) {
  return 0;
}
const Download *downloads_next(int key, const char *vid) {
  return NULL;
}
double downloads_start(const Download *d, double libSec, double libAt) {
  return 0;
}
int downloads_waiting_wifi(void) {
  return 0;
}
int downloads_busy(void) {
  return 0;
}
int downloads_wifi_only(void) {
  return 0;
}
void downloads_set_wifi_only(int on) {}
int downloads_path(int key, char *out, size_t cap) {
  return 0;
}
void downloads_pause(int key) {}
void downloads_retry(int key) {}
void downloads_remove(int key) {}
void downloads_save_position(int key, double position) {}
#endif
