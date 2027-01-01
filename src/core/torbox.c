/* TorBox: deletes what was streamed from the viewer's account once it is watched, or taken out of Continue Watching.
   A link does not always say which download it is, so each film or episode played is written down (torbox.json) with
   what is known of its file. When it is marked watched here, by the player or by hand, and the player is closed, the
   account's list is read and the download found in it: by the ids or the hash in the link, the file's size, its name,
   or as the only thing added when the playback began. It is deleted when its time comes. TorBox deletes whole
   downloads only, so a season waits until every episode in it is watched. Settings can also delete everything in the
   account at once, after a question. */
#include "core/torbox.h"
#include "core/app.h"
#include "core/epid.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/net.h"
#include "core/store.h"
#include "core/streamid.h"
#include "core/subs.h"
#include "core/wetrakr.h"
#include "platform/plat.h"
#include "screens/player.h"
#include "ui/qrcard.h"
#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef TORBOX_API
#define TORBOX_API "https://api.torbox.app/v1/api"
#endif
#define RECS_MAX 150
#define DAY 86400
#define HEX_N 3
#define TRIES 6 /* this many looks for a download, or tries to delete it */

enum { G_NO, G_LEFT, G_SEEN };
enum { K_NONE, K_TORRENT, K_USENET, K_WEB };
static const struct {
  const char *type, *linkId, *path, *id;
} KIND[] = { { "", "", "", "" },
             { "torrent", "torrent_id=", "/torrents/controltorrent", "torrent_id" },
             { "usenet", "usenet_id=", "/usenet/controlusenetdownload", "usenet_id" },
             { "webdl", "web_id=", "/webdl/controlwebdownload", "webdl_id" } };

typedef struct {
  char id[64], vid[80], name[160]; /* the library's title, its video, and both as words */
  unsigned who; /* the account and profile it was played in */
  int series, se, ep;
  double first, at; /* played first, and last (s) */
  int tb; /* its addon or its label names TorBox */
  int linkKind; /* the download, from the link itself */
  double linkId;
  char hex[HEX_N][65], osHash[24], file[256];
  double size;
  double watched; /* when it was marked, or removed; 0: not yet */
  int gone; /* removed from Continue Watching: G_LEFT not watched, G_SEEN watched too */
  int kind; /* the download, found in the account's list */
  double item;
  int waits; /* a season not all watched: looked at again when a mark changes */
  int tries;
  double retryAt;
} Rec;

static Rec *recs;
static int nrecs, started;
static cJSON *seen; /* {series id: " 1:1 1:2 "}: its watched episodes, for the seasons waiting */
static char token[256], authPath[1200], dataPath[1200];
static unsigned gen; /* a sign-in, a sign-out: older answers are not wanted */
static unsigned listReq, delReq;
static double lookAt, listRetryAt, lastOpen, offAt;
static int listFails;
/* "Delete all TorBox downloads": the count for its question, then one request for each kind */
static unsigned countReq, allReq;
static int countN = -1, allKind, allFailed;
static int countHas[K_WEB + 1]; /* the kinds the account has: the others are not asked for */
static const char *const ALL_PATH[] = { "/queued/controlqueued", "/torrents/controltorrent",
                                        "/usenet/controlusenetdownload", "/webdl/controlwebdownload" };
#define ALL_N (int)(sizeof ALL_PATH / sizeof *ALL_PATH)
static struct {
  int kind;
  double item;
  char name[160];
} *dels;
static int ndels;
/* the code being approved */
static char deviceCode[256];
static unsigned codeGen;
static int codeAsked, polling, pollEvery, codeDone;
static double codeEnds, pollAt;

static double now_s(void) {
  return (double)time(NULL);
}
/* ---- what is kept on this device ---- */
static int write_file(const char *path, const char *text, int private) {
  char tmp[1210];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, private ? 0600 : 0644), ok = 0;
  if (fd < 0)
    return 0;
  size_t n = strlen(text), at = 0;
  while (at < n) {
    ssize_t w = write(fd, text + at, n - at);
    if (w <= 0)
      break;
    at += (size_t)w;
  }
  ok = at == n;
  if (close(fd))
    ok = 0;
  if (ok && rename(tmp, path))
    ok = 0;
  if (!ok)
    unlink(tmp);
  return ok;
}
static cJSON *read_file(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  cJSON *j = NULL;
  long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
  char *b = n > 0 && n < 4 * 1024 * 1024 ? malloc((size_t)n + 1) : NULL;
  if (b && !fseek(f, 0, SEEK_SET)) {
    b[fread(b, 1, (size_t)n, f)] = 0;
    j = cJSON_Parse(b);
  }
  free(b);
  fclose(f);
  return j;
}
/* torbox.json is written off the main thread: a write waited 0.4 s on the TV's flash. Only the newest is kept waiting,
   and one thread at a time writes, so they reach the disk in order */
static pthread_mutex_t saveMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t saveEnd = PTHREAD_COND_INITIALIZER;
static char *saveText; /* what to write next; NULL with saveAsked: the file goes */
static int saveAsked, saving;
static void *save_run(void *arg) {
  (void)arg;
  pthread_mutex_lock(&saveMu);
  while (saveAsked) {
    char *t = saveText;
    saveText = NULL;
    saveAsked = 0;
    pthread_mutex_unlock(&saveMu);
    if (!t)
      unlink(dataPath);
    else if (!write_file(dataPath, t, 1))
      fprintf(stderr, "[torbox] what was played could not be saved\n");
    free(t);
    pthread_mutex_lock(&saveMu);
  }
  saving = 0;
  pthread_cond_broadcast(&saveEnd);
  pthread_mutex_unlock(&saveMu);
  return NULL;
}
static void *save_thread(void *arg) {
  plat_thread_background(10);
  return save_run(arg);
}
static void save_later(char *text) { /* takes text */
  pthread_t th;
  pthread_mutex_lock(&saveMu);
  free(saveText);
  saveText = text;
  saveAsked = 1;
  int start = !saving;
  saving = 1;
  pthread_mutex_unlock(&saveMu);
  if (!start)
    return;
  if (pthread_create(&th, NULL, save_thread, NULL))
    save_run(NULL); /* (no thread to be had: here) */
  else
    pthread_detach(th);
}
void torbox_flush(void) {
  pthread_mutex_lock(&saveMu);
  while (saving)
    pthread_cond_wait(&saveEnd, &saveMu);
  pthread_mutex_unlock(&saveMu);
}
static void seen_prune(void) { /* a series with nothing left to delete needs no list */
  cJSON *s = seen ? seen->child : NULL;
  while (s) {
    cJSON *next = s->next;
    int used = 0;
    for (int i = 0; i < nrecs && !used; i++)
      used = recs[i].series && !strcmp(recs[i].id, s->string);
    if (!used)
      cJSON_Delete(cJSON_DetachItemViaPointer(seen, s));
    s = next;
  }
}
static void save(void) {
  seen_prune();
  if (!nrecs) {
    save_later(NULL);
    return;
  }
  cJSON *j = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(j, "played");
  for (int i = 0; a && i < nrecs; i++) {
    const Rec *r = &recs[i];
    cJSON *o = cJSON_CreateObject();
    if (!o)
      break;
    cJSON_AddStringToObject(o, "id", r->id);
    cJSON_AddStringToObject(o, "vid", r->vid);
    cJSON_AddStringToObject(o, "name", r->name);
    cJSON_AddNumberToObject(o, "who", r->who);
    cJSON_AddNumberToObject(o, "series", r->series);
    cJSON_AddNumberToObject(o, "se", r->se);
    cJSON_AddNumberToObject(o, "ep", r->ep);
    cJSON_AddNumberToObject(o, "first", r->first);
    cJSON_AddNumberToObject(o, "at", r->at);
    cJSON_AddNumberToObject(o, "tb", r->tb);
    cJSON_AddNumberToObject(o, "linkKind", r->linkKind);
    cJSON_AddNumberToObject(o, "linkId", r->linkId);
    cJSON *h = cJSON_AddArrayToObject(o, "hex");
    for (int k = 0; h && k < HEX_N && r->hex[k][0]; k++)
      cJSON_AddItemToArray(h, cJSON_CreateString(r->hex[k]));
    cJSON_AddStringToObject(o, "osHash", r->osHash);
    cJSON_AddStringToObject(o, "file", r->file);
    cJSON_AddNumberToObject(o, "size", r->size);
    cJSON_AddNumberToObject(o, "watched", r->watched);
    cJSON_AddNumberToObject(o, "gone", r->gone);
    cJSON_AddNumberToObject(o, "kind", r->kind);
    cJSON_AddNumberToObject(o, "item", r->item);
    cJSON_AddNumberToObject(o, "waits", r->waits);
    cJSON_AddNumberToObject(o, "tries", r->tries);
    cJSON_AddItemToArray(a, o);
  }
  if (seen)
    cJSON_AddItemReferenceToObject(j, "seen", seen);
  char *t = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (t)
    save_later(t);
  else
    fprintf(stderr, "[torbox] what was played could not be saved\n");
}
static Rec *rec_new(void) {
  if (nrecs == RECS_MAX) { /* the oldest one not watched goes, or else the oldest */
    int old = 0;
    for (int i = 1; i < nrecs; i++)
      if (!recs[i].watched != !recs[old].watched ? !recs[i].watched : recs[i].at < recs[old].at)
        old = i;
    recs[old] = recs[--nrecs];
  }
  Rec *p = realloc(recs, sizeof *recs * (size_t)(nrecs + 1));
  if (!p)
    return NULL;
  recs = p;
  memset(&recs[nrecs], 0, sizeof *recs);
  return &recs[nrecs++];
}
static int kind_ok(double k) {
  return k >= K_TORRENT && k <= K_WEB ? (int)k : K_NONE;
}
static void load(void) {
  cJSON *j = read_file(dataPath);
  const cJSON *o;
  double now = now_s();
  cJSON_ArrayForEach(o, js_arr(j, "played")) {
    double at = js_num(o, "at", 0), watched = js_num(o, "watched", 0);
    if (nrecs >= RECS_MAX)
      break;
    if (now - (watched > at ? watched : at) > (watched ? 180 : 60) * (double)DAY)
      continue;
    Rec *r = rec_new();
    if (!r)
      break;
    snprintf(r->id, sizeof r->id, "%s", js_str(o, "id", ""));
    snprintf(r->vid, sizeof r->vid, "%s", js_str(o, "vid", ""));
    snprintf(r->name, sizeof r->name, "%s", js_str(o, "name", ""));
    r->who = (unsigned)js_num(o, "who", 0);
    r->series = js_num(o, "series", 0) != 0;
    r->se = (int)js_num(o, "se", 0);
    r->ep = (int)js_num(o, "ep", 0);
    r->first = js_num(o, "first", at);
    r->at = at;
    r->tb = js_num(o, "tb", 0) != 0;
    r->linkKind = kind_ok(js_num(o, "linkKind", 0));
    r->linkId = js_num(o, "linkId", 0);
    int k = 0;
    const cJSON *h;
    cJSON_ArrayForEach(h, js_arr(o, "hex"))
      if (k < HEX_N && cJSON_IsString(h))
        snprintf(r->hex[k++], sizeof r->hex[0], "%s", h->valuestring);
    snprintf(r->osHash, sizeof r->osHash, "%s", js_str(o, "osHash", ""));
    snprintf(r->file, sizeof r->file, "%s", js_str(o, "file", ""));
    r->size = js_num(o, "size", 0);
    r->watched = watched > now ? now : watched; /* (a clock put back) */
    int gone = (int)js_num(o, "gone", 0);
    r->gone = r->watched && gone >= G_LEFT && gone <= G_SEEN ? gone : G_NO;
    r->kind = kind_ok(js_num(o, "kind", 0));
    r->item = js_num(o, "item", 0);
    r->waits = js_num(o, "waits", 0) != 0;
    r->tries = (int)js_num(o, "tries", 0);
  }
  seen = cJSON_DetachItemFromObjectCaseSensitive(j, "seen");
  if (!cJSON_IsObject(seen)) {
    cJSON_Delete(seen);
    seen = NULL;
  }
  cJSON_Delete(j);
}
static int safe_token(const char *t) {
  size_t n = strlen(t);
  if (!n || n >= sizeof token)
    return 0;
  for (; *t; t++)
    if (*t <= ' ' || *t > '~' || *t == '"' || *t == '\\')
      return 0;
  return 1;
}
static void forget_all(void) {
  nrecs = ndels = 0;
  cJSON_Delete(seen);
  seen = NULL;
  save();
}
static void sign_out(void) {
  gen++;
  listReq = delReq = countReq = allReq = 0;
  countN = -1;
  memset(token, 0, sizeof token);
  unlink(authPath);
}
int torbox_connected(void) {
  return token[0] != 0;
}
void torbox_disconnect(void) {
  sign_out();
  forget_all();
}
/* ---- the option: seconds to wait after watching, -1 never ---- */
static double wait_s(void) {
  const char *v = store_get("torboxDelete", "off");
  return !strcmp(v, "now") ? 0 : atoi(v) > 0 ? atoi(v) * (double)DAY : -1;
}
void torbox_option_changed(void) { /* (the choice may still be moving through the list) */
  if (started && listRetryAt < now_s() + 30)
    listRetryAt = now_s() + 30;
}
static unsigned who_now(void) {
  char s[512] = "";
  unsigned h = 2166136261u;
  if (!wetrakr_origin_scope(s, sizeof s))
    return 0;
  for (const char *p = s; *p; p++)
    h = (h ^ (unsigned char)*p) * 16777619u;
  return h;
}
/* ---- what is played ---- */
static void off_tick(double now,
                     unsigned who) { /* "Never" for a minute: what this profile had to delete is forgotten */
  int n = nrecs;
  if (wait_s() >= 0)
    offAt = 0;
  else if (!offAt)
    offAt = now;
  else if (now - offAt > 60) {
    for (int i = nrecs; i-- > 0;)
      if (recs[i].who == who)
        recs[i] = recs[--nrecs];
    if (nrecs != n)
      save();
  }
}
static Rec *rec_of(const char *id, const char *vid) {
  unsigned who = who_now();
  for (int i = 0; i < nrecs; i++)
    if (recs[i].who == who && !strcmp(recs[i].vid, vid) && !strcmp(recs[i].id, id))
      return &recs[i];
  return NULL;
}
static void link_hex(const char *u, Rec *r) { /* the hashes a link carries: 32, 40 or 64 hex digits */
  size_t run = 0;
  int k = 0;
  for (const char *p = u;; p++) {
    if (*p && isxdigit((unsigned char)*p)) {
      run++;
      continue;
    }
    if ((run == 32 || run == 40 || run == 64) && k < HEX_N)
      snprintf(r->hex[k++], sizeof r->hex[0], "%.*s", (int)run, p - run);
    run = 0;
    if (!*p)
      return;
  }
}
static int names_torbox(const Stream *s) {
  return strcasestr(s->addon, "torbox") || strcasestr(s->name, "torbox") || strcasestr(s->title, "torbox") ||
         strstr(s->name, "[TB") || strstr(s->name, "TB+") || strcasestr(s->url, "torbox.app");
}
static void name_set(Rec *r, const char *title) {
  if (r->series)
    snprintf(r->name, sizeof r->name, "%.120s S%d E%d", title, r->se, r->ep);
  else
    snprintf(r->name, sizeof r->name, "%s", title);
}
/* removed from Continue Watching by the viewer: not to be gone on with, so all that was played of it goes in its time
 */
void torbox_removed(const char *id) {
  unsigned who = who_now();
  int n = 0;
  for (int i = 0; i < nrecs; i++) {
    Rec *r = &recs[i];
    if (r->who != who || strcmp(r->id, id) || r->gone)
      continue;
    r->gone = r->watched ? G_SEEN : G_LEFT;
    if (!r->watched)
      r->watched = now_s();
    r->waits = r->tries = 0;
    r->retryAt = 0;
    n++;
    fprintf(stderr, "[torbox] %s is removed from Continue Watching: its download is to be deleted\n", r->name);
  }
  if (n)
    save();
}
/* played again, from anywhere and in any profile: gone on with after all */
static void not_removed(const char *id, const char *why) {
  int n = 0;
  for (int i = 0; i < nrecs; i++) {
    Rec *r = &recs[i];
    if (!r->gone || strcmp(r->id, id))
      continue;
    if (r->gone == G_LEFT)
      r->watched = 0;
    r->gone = G_NO;
    n++;
    fprintf(stderr, "[torbox] %s is %s: %s\n", r->name, why, r->watched ? "it goes as watched" : "kept");
  }
  if (n)
    save();
}
void torbox_put_back(const char *id) {
  not_removed(id, "back in Continue Watching");
}
void torbox_played(const Stream *s, const char *id, const char *vid, const char *name, int series, int se, int ep) {
  not_removed(id, "played again");
  if (!started || !token[0] || wait_s() < 0 || !sb_stream_is_debrid_link(s) || strncmp(s->url, "http", 4))
    return;
  static Rec n;
  memset(&n, 0, sizeof n);
  snprintf(n.id, sizeof n.id, "%s", id);
  snprintf(n.vid, sizeof n.vid, "%s", vid);
  long ls, le;
  if (series && epid_read(vid, &ls, &le) != EPID_NONE) {
    se = (int)ls;
    ep = (int)le;
  }
  n.who = who_now();
  n.series = series;
  n.se = se;
  n.ep = ep;
  name_set(&n, *name ? name : id);
  n.first = n.at = now_s();
  n.tb = names_torbox(s);
  if (strcasestr(s->url, "torbox"))
    for (int k = K_TORRENT; k <= K_WEB && !n.linkKind; k++) {
      const char *p = strstr(s->url, KIND[k].linkId);
      if (p && (p == s->url || p[-1] == '?' || p[-1] == '&') && atof(p + strlen(KIND[k].linkId)) > 0) {
        n.linkKind = k;
        n.linkId = (double)atoll(p + strlen(KIND[k].linkId));
      }
    }
  link_hex(s->url, &n);
  snprintf(n.osHash, sizeof n.osHash, "%s", s->hash);
  snprintf(n.file, sizeof n.file, "%s", s->filename);
  if (!n.file[0])
    subs_filename_from_url(s->url, n.file, sizeof n.file);
  n.size = s->size;
  Rec *r = rec_of(id, vid);
  if (r) {
    int same = r->linkKind == n.linkKind && r->linkId == n.linkId && !strcmp(r->file, n.file) &&
               !memcmp(r->hex, n.hex, sizeof n.hex);
    n.first = r->first;
    if (r->watched)
      n.watched = n.at; /* seen again before it went: its time begins again */
    if (same) {
      n.kind = r->kind;
      n.item = r->item;
      n.waits = r->waits;
      if (r->size > 0)
        n.size = r->size;
    }
  } else if (!(r = rec_new()))
    return;
  *r = n;
  fprintf(stderr, "[torbox] playing %s: %s%s%s%s%s\n", n.name, n.tb ? "from TorBox" : "not named as TorBox's",
          n.linkKind ? ", its download is in the link" : "", n.hex[0][0] ? ", a hash is in the link" : "",
          n.file[0] ? ", its file is named" : "", n.size > 0 ? ", its size is known" : "");
  save();
}
void torbox_size(const char *id, const char *vid, double bytes) {
  Rec *r = started && nrecs ? rec_of(id, vid) : NULL;
  if (!r || r->size == bytes || bytes <= 0)
    return;
  r->size = bytes;
  save();
}
/* ---- marked watched, or not, here (never by a sync) ---- */
static int ep_no(const cJSON *v) {
  return (int)js_num(v, "episode", js_num(v, "number", 0));
}
static void on_marked(const cJSON *lit, const cJSON *videos, const int *flags, const char *const *ids, int n, int on) {
  if (!nrecs)
    return;
  const char *id = js_str(lit, "_id", "");
  unsigned who = who_now();
  int mine = 0;
  for (int i = 0; i < nrecs; i++) {
    Rec *r = &recs[i];
    if (r->who != who || strcmp(r->id, id) || r->series != !!videos)
      continue;
    mine = 1;
    r->waits = 0;
    int hit = !videos;
    for (int k = 0; k < n && !hit; k++)
      hit = !strcmp(ids[k], r->vid);
    if (!hit)
      continue;
    if (r->gone)
      r->gone = on ? G_SEEN : G_NO;
    if (on && r->watched)
      continue;
    if (*js_str(lit, "name", ""))
      name_set(r, js_str(lit, "name", "")); /* (not known yet when it began, perhaps) */
    r->watched = on ? now_s() : 0;
    r->tries = 0;
    r->retryAt = 0;
    fprintf(stderr, "[torbox] %s is %s\n", r->name,
            on ? "watched: its download is to be deleted" : "not watched: kept");
  }
  if (!mine)
    return;
  if (videos) {
    int nv = cJSON_GetArraySize(videos), k = 0;
    size_t cap = (size_t)nv * 26 + 2, at = 1;
    char *s = malloc(cap);
    if (s) {
      strcpy(s, " ");
      const cJSON *v;
      cJSON_ArrayForEach(v, videos) {
        if (flags[k++])
          at += (size_t)snprintf(s + at, cap - at, "%d:%d ", (int)js_num(v, "season", 0), ep_no(v));
      }
      if (!seen)
        seen = cJSON_CreateObject();
      cJSON_DeleteItemFromObjectCaseSensitive(seen, id);
      cJSON_AddStringToObject(seen, id, s);
      free(s);
    }
  }
  save();
}
/* ---- which download it is ---- */
static int video_name(const char *f) {
  static const char *const X[] = { ".mkv", ".mp4", ".avi", ".m4v", ".mov", ".ts", ".m2ts", ".wmv", ".webm", ".mpg" };
  const char *e = strrchr(f, '.');
  for (size_t i = 0; e && i < sizeof X / sizeof *X; i++)
    if (!strcasecmp(e, X[i]))
      return 1;
  return 0;
}
static const char *base_name(const char *f) {
  const char *s = strrchr(f, '/');
  return s ? s + 1 : f;
}
static const char *file_name(const cJSON *f) {
  const char *s = js_str(f, "short_name", "");
  return base_name(*s ? s : js_str(f, "name", ""));
}
static int is_video(const cJSON *f) {
  return !strncmp(js_str(f, "mimetype", ""), "video/", 6) || video_name(file_name(f));
}
static int same_name(const char *a, const char *b) { /* the extension aside */
  size_t na = video_name(a) ? (size_t)(strrchr(a, '.') - a) : strlen(a),
         nb = video_name(b) ? (size_t)(strrchr(b, '.') - b) : strlen(b);
  return na && na == nb && !strncasecmp(a, b, na);
}
/* "S02E05", "s2.e5", "S01E01E02", "S01E01-E03", "S01E01-03", "2x05": the season and its episodes, first to last */
static int name_eps(const char *s, int *se, int *e1, int *e2) {
  for (const char *p = s; *p; p++) {
    if (p > s && isalnum((unsigned char)p[-1]))
      continue;
    const char *q = p;
    int S = (*q == 's' || *q == 'S');
    q += S;
    const char *d = q;
    while (isdigit((unsigned char)*q))
      q++;
    if (q == d || q - d > (S ? 4 : 2))
      continue;
    *se = atoi(d);
    if (S) {
      while (*q == ' ' || *q == '.' || *q == '_' || *q == '-')
        q++;
      if (*q != 'e' && *q != 'E')
        continue;
    } else if (*q != 'x' && *q != 'X')
      continue;
    d = ++q;
    while (isdigit((unsigned char)*q))
      q++;
    if (q - d < (S ? 1 : 2) || q - d > 4 || (!S && isalnum((unsigned char)*q)))
      continue;
    *e1 = *e2 = atoi(d);
    for (;;) {
      const char *w = q;
      int dash = *w == '-', E;
      w += dash;
      E = *w == 'e' || *w == 'E';
      w += E;
      d = w;
      while (isdigit((unsigned char)*w))
        w++;
      if ((!dash && !E) || w - d < 2 || w - d > 4 ||
          (isalnum((unsigned char)*w) && !(E && (*w == 'e' || *w == 'E')))) /* ("E01-1080p" is no range) */
        break;
      int v = atoi(d);
      if (v <= *e2 || (!E && v > *e2 + 30))
        break;
      *e2 = v;
      q = w;
    }
    return 1;
  }
  return 0;
}
static int item_kind(const cJSON *it) {
  const char *t = js_str(it, "download_type", "");
  for (int k = K_TORRENT; k <= K_WEB; k++)
    if (!strcmp(t, KIND[k].type))
      return k;
  return K_NONE;
}
static double utc_s(const char *s) {
  struct tm t;
  memset(&t, 0, sizeof t);
  if (sscanf(s, "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6)
    return 0;
  t.tm_year -= 1900;
  t.tm_mon--;
  return (double)timegm(&t);
}
static int has_hash(const cJSON *it, const Rec *r) {
  const char *h = js_str(it, "hash", "");
  const cJSON *a;
  for (int k = 0; k < HEX_N && r->hex[k][0]; k++) {
    if (!strcasecmp(h, r->hex[k]))
      return 1;
    cJSON_ArrayForEach(a, js_arr(it, "alternative_hashes"))
      if (cJSON_IsString(a) && !strcasecmp(a->valuestring, r->hex[k]))
        return 1;
  }
  return 0;
}
static int in_window(const cJSON *it, const Rec *r) {
  double c = utc_s(js_str(it, "created_at", ""));
  return (c > r->first - 600 && c < r->first + 900) || (c > r->at - 600 && c < r->at + 900);
}
static int may_hold(const cJSON *it, const Rec *r) { /* 0: its files name other episodes only */
  int se, a, b, named = 0;
  const cJSON *f;
  cJSON_ArrayForEach(f, js_arr(it, "files"))
    if (is_video(f) && name_eps(file_name(f), &se, &a, &b)) {
      if (r->series && se == r->se && r->ep >= a && r->ep <= b)
        return 1;
      named = 1;
    }
  return !named;
}
static const cJSON *match(const cJSON *list, const Rec *r, const char **how) {
  const cJSON *it, *f, *bySize = NULL, *byName = NULL, *byTime = NULL;
  int times = 0, sizeNamed = 0;
  cJSON_ArrayForEach(it, list) {
    int k = item_kind(it);
    if (!k)
      continue;
    if (r->linkKind == k && r->linkId == js_num(it, "id", -1)) {
      *how = "the link names it";
      return it;
    }
  }
  *how = "the hash in the link";
  cJSON_ArrayForEach(it, list)
    if (item_kind(it) && has_hash(it, r))
      return it;
  cJSON_ArrayForEach(it, list) {
    if (!item_kind(it))
      continue;
    cJSON_ArrayForEach(f, js_arr(it, "files")) {
      int named = r->file[0] && same_name(r->file, file_name(f));
      if (r->osHash[0] && !strcasecmp(r->osHash, js_str(f, "opensubtitles_hash", ""))) {
        *how = "its file's hash";
        return it;
      }
      if (r->size > 1e6 && js_num(f, "size", 0) == r->size && (!bySize || (named && !sizeNamed))) {
        bySize = it;
        sizeNamed = named;
      }
      if (named && !byName)
        byName = it;
    }
    if (!byName && r->file[0] && same_name(r->file, js_str(it, "name", "")))
      byName = it;
    if (r->tb && in_window(it, r) && may_hold(it, r)) {
      byTime = it;
      times++;
    }
  }
  *how = bySize ? "its file's size" : byName ? "its file's name" : "the only one added when it began";
  return bySize ? bySize : byName ? byName : times == 1 ? byTime : NULL;
}
static const cJSON *item_find(const cJSON *list, int kind, double id) {
  const cJSON *it;
  cJSON_ArrayForEach(it, list)
    if (item_kind(it) == kind && js_num(it, "id", -1) == id)
      return it;
  return NULL;
}
static int ep_seen(const Rec *of, int se, int ep) {
  char k[32];
  snprintf(k, sizeof k, " %d:%d ", se, ep);
  if (strstr(js_str(seen, of->id, ""), k))
    return 1;
  for (int i = 0; i < nrecs; i++)
    if (recs[i].watched && !strcmp(recs[i].id, of->id) && recs[i].se == se && recs[i].ep == ep)
      return 1;
  return 0;
}
/* every film or episode of the download is watched, or its series removed; left: how many are not */
static int all_seen(const cJSON *it, const Rec *r, int *left) {
  const cJSON *f;
  double big = 0;
  int films = 0, eps = 0, se, a, b, had = 0;
  *left = 0;
  if (r->series && r->gone)
    return 1;
  cJSON_ArrayForEach(f, js_arr(it, "files"))
    if (is_video(f) && js_num(f, "size", 0) > big)
      big = js_num(f, "size", 0);
  cJSON_ArrayForEach(f, js_arr(it, "files")) {
    if (!is_video(f))
      continue;
    films += js_num(f, "size", 0) >= big * 0.3; /* (samples and extras aside) */
    if (r->series && js_num(f, "size", 0) >= big * 0.05 &&
        (name_eps(file_name(f), &se, &a, &b) || name_eps(js_str(f, "name", ""), &se, &a, &b))) {
      eps++;
      for (int e = a; e <= b; e++)
        if (!ep_seen(r, se, e)) {
          ++*left;
          break;
        }
    }
  }
  if (films <= 1 && eps <= 1) {
    *left = 0;
    return 1;
  }
  if (eps)
    return !*left;
  for (int i = 0; i < nrecs; i++) /* no episode numbers, or several films: as many watched as there are */
    had += recs[i].watched && recs[i].kind == r->kind && recs[i].item == r->item;
  *left = films > had ? films - had : 0;
  return !*left;
}
/* ---- the account's list, then the deleting ---- */
static void drop(int i) {
  recs[i] = recs[--nrecs];
}
static void drop_item(int kind, double item) {
  for (int i = nrecs; i-- > 0;)
    if (recs[i].watched && recs[i].kind == kind && recs[i].item == item)
      drop(i);
}
static void later(int kind, double item, double s) { /* a delete that failed; for good after a few times */
  for (int i = nrecs; i-- > 0;)
    if (recs[i].watched && recs[i].kind == kind && recs[i].item == item) {
      recs[i].retryAt = now_s() + s;
      if (++recs[i].tries >= TRIES) {
        fprintf(stderr, "[torbox] %s: given up\n", recs[i].name);
        drop(i);
      }
    }
}
static void auth_header(char *out, size_t cap) {
  snprintf(out, cap, "Authorization: Bearer %s", token);
}
static int refused(int status) { /* the sign-in itself is no longer good */
  if (status != 401)
    return 0;
  fprintf(stderr, "[torbox] the sign-in was refused: signed out\n");
  sign_out();
  ndels = 0;
  toast(T("TorBox signed you out. Connect it again in Settings"), 5000, NULL);
  return 1;
}
static void why(const unsigned char *body, char *out, size_t cap) { /* TorBox's own word for a failure */
  cJSON *j = body ? cJSON_Parse((const char *)body) : NULL;
  snprintf(out, cap, "%.60s", js_str(j, "error", "no reason given"));
  cJSON_Delete(j);
}
static void delete_next(void);
static void on_deleted(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != gen || !delReq)
    return;
  delReq = 0;
  if (!ndels || refused(status))
    return;
  if (status >= 200 && status < 300) {
    fprintf(stderr, "[torbox] deleted: %s\n", dels[0].name);
    toast(T1("Deleted from TorBox: {n}", "n", dels[0].name), 3500, NULL);
    drop_item(dels[0].kind, dels[0].item);
  } else {
    char w[64];
    why(body, w, sizeof w);
    fprintf(stderr, "[torbox] not deleted: %s (%d, %s)\n", dels[0].name, status, w);
    later(dels[0].kind, dels[0].item, 600);
  }
  memmove(dels, dels + 1, sizeof *dels * (size_t)--ndels);
  save();
  delete_next();
}
static void delete_next(void) {
  if (!ndels || delReq || !token[0])
    return;
  if (player_open()) { /* a film began meanwhile: after it */
    ndels = 0;
    return;
  }
  char url[200], body[120], h[300];
  snprintf(url, sizeof url, "%s%s", TORBOX_API, KIND[dels[0].kind].path);
  snprintf(body, sizeof body, "{\"%s\":%.0f,\"operation\":\"delete\"}", KIND[dels[0].kind].id, dels[0].item);
  auth_header(h, sizeof h);
  delReq = net_post_hdr_t(url, body, "application/json", h, 30000, on_deleted, (void *)(uintptr_t)gen);
  if (!delReq)
    ndels = 0; /* (asked again at the next look) */
}
static int is_due(const Rec *r, double now) {
  double w = wait_s();
  return r->watched && w >= 0 && now >= r->watched + w;
}
static void del_add(const Rec *r) {
  for (int i = 0; i < ndels; i++)
    if (dels[i].kind == r->kind && dels[i].item == r->item)
      return;
  void *p = realloc(dels, sizeof *dels * (size_t)(ndels + 1));
  if (!p)
    return;
  dels = p;
  dels[ndels].kind = r->kind;
  dels[ndels].item = r->item;
  snprintf(dels[ndels++].name, sizeof dels[0].name, "%s", r->name);
}
static void list_apply(const cJSON *list) {
  double now = now_s();
  unsigned who = who_now();
  for (int i = nrecs; i-- > 0;) { /* first which one each is, as the films of one download are counted together */
    Rec *r = &recs[i];
    if (r->who != who || !r->watched || r->kind)
      continue;
    const char *how = "";
    const cJSON *it = match(list, r, &how);
    if (it) {
      r->kind = item_kind(it);
      r->item = js_num(it, "id", 0);
      r->tries = 0;
      r->retryAt = 0;
      double w = r->watched + wait_s() - now;
      fprintf(stderr, "[torbox] %s is %s %.0f, by %s: to be deleted in %.1f h\n", r->name, KIND[r->kind].type, r->item,
              how, w > 0 ? w / 3600 : 0);
    } else if (++r->tries >= TRIES) {
      fprintf(stderr, "[torbox] %s: not among the %d downloads of the account, given up\n", r->name,
              cJSON_GetArraySize(list));
      drop(i);
    } else {
      r->retryAt = now + 120 * r->tries * r->tries;
      fprintf(stderr, "[torbox] %s: not among the %d downloads of the account\n", r->name, cJSON_GetArraySize(list));
    }
  }
  for (int i = nrecs; i-- > 0;) {
    Rec *r = &recs[i];
    int left;
    if (r->who != who || !r->kind || r->waits || !is_due(r, now) || now < r->retryAt)
      continue;
    const cJSON *it = item_find(list, r->kind, r->item);
    if (!it) {
      fprintf(stderr, "[torbox] %s: already gone from the account\n", r->name);
      drop(i);
    } else if (all_seen(it, r, &left))
      del_add(r);
    else {
      r->waits = 1;
      fprintf(stderr, "[torbox] %s: kept, its download has %d more not watched\n", r->name, left);
    }
  }
  save();
  delete_next();
}
static void on_list(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != gen || !listReq)
    return;
  listReq = 0;
  if (refused(status))
    return;
  cJSON *j = status >= 200 && status < 300 ? net_json(body) : NULL;
  const cJSON *list = js_arr(j, "data");
  if (!js_bool(j, "success", 0)) {
    char w[64];
    why(status > 0 ? body : NULL, w, sizeof w);
    listFails += listFails < 6;
    listRetryAt = now_s() + 60 * (1 << listFails);
    fprintf(stderr, "[torbox] the account's list could not be read (%d, %s)\n", status, w);
  } else if (!player_open()) {
    listFails = 0;
    cJSON *none = list ? NULL : cJSON_CreateArray(); /* (an empty account answers null) */
    list_apply(list ? list : none);
    cJSON_Delete(none);
  }
  net_json_free(j);
}
/* ---- everything in the account, asked for in Settings ---- */
static void on_count(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != gen || !countReq)
    return;
  countReq = 0;
  if (refused(status))
    return;
  cJSON *j = status >= 200 && status < 300 ? net_json(body) : NULL;
  if (js_bool(j, "success", 0)) {
    const cJSON *it;
    countN = cJSON_GetArraySize(js_arr(j, "data"));
    for (int k = 0; k <= K_WEB; k++)
      countHas[k] = countN >= 1000; /* (more than one answer holds: any may be among the rest) */
    cJSON_ArrayForEach(it, js_arr(j, "data"))
      countHas[item_kind(it)] = 1;
  } else {
    char w[64];
    why(status > 0 ? body : NULL, w, sizeof w);
    fprintf(stderr, "[torbox] the account's list could not be read (%d, %s)\n", status, w);
    toast(T("TorBox did not answer. Try again in a moment"), 3500, NULL);
  }
  net_json_free(j);
}
void torbox_count(void) {
  if (!token[0] || countReq || allReq)
    return;
  countN = -1;
  if (!listReq && !delReq) { /* (the clean-up is at it: one thing at a time) */
    char h[300];
    auth_header(h, sizeof h);
    countReq = net_get_hdr(TORBOX_API "/downloads/mylist?files=false&limit=1000&bypass_cache=true", h, on_count,
                           (void *)(uintptr_t)gen);
  }
  if (!countReq)
    toast(T("TorBox did not answer. Try again in a moment"), 3500, NULL);
}
int torbox_counted(int *n) {
  if (countN < 0)
    return 0;
  *n = countN;
  countN = -1;
  return 1;
}
void torbox_count_drop(void) {
  countReq = 0;
  countN = -1;
}
static void all_next(void);
static void on_all(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != gen || !allReq)
    return;
  allReq = 0;
  if (refused(status))
    return;
  cJSON *j = status >= 200 && status < 300 ? net_json(body) : NULL;
  if (js_bool(j, "success", 0))
    fprintf(stderr, "[torbox] all deleted: %s\n", ALL_PATH[allKind]);
  else if (allKind || status != 404) { /* (nothing waits in line: that is a 404) */
    char w[64];
    why(status > 0 ? body : NULL, w, sizeof w);
    fprintf(stderr, "[torbox] not all deleted: %s (%d, %s)\n", ALL_PATH[allKind], status, w);
    allFailed++;
  }
  net_json_free(j);
  allKind++;
  all_next();
}
static void all_next(void) {
  while (allKind && allKind < ALL_N && !countHas[allKind])
    allKind++;
  if (allKind < ALL_N) {
    char url[200], h[300];
    snprintf(url, sizeof url, "%s%s", TORBOX_API, ALL_PATH[allKind]);
    auth_header(h, sizeof h);
    allReq = net_post_hdr_t(url, "{\"operation\":\"delete\",\"all\":true}", "application/json", h, 60000, on_all,
                            (void *)(uintptr_t)gen);
    if (allReq)
      return;
    allFailed++;
  }
  if (allFailed) {
    toast(T("Some TorBox downloads could not be deleted. Try again in a moment"), 5000, NULL);
    return;
  }
  toast(T("TorBox is deleting all your downloads"), 3500, NULL);
  for (int i = nrecs; i-- > 0;) /* what waited for its time is gone with them */
    if (recs[i].watched)
      drop(i);
  save();
}
void torbox_delete_all(void) {
  if (!token[0] || allReq)
    return;
  if (listReq || delReq) {
    toast(T("TorBox did not answer. Try again in a moment"), 3500, NULL);
    return;
  }
  allKind = allFailed = 0; /* those waiting in line first: none of them starts in a place that comes free */
  all_next();
}
void torbox_tick(void) {
  double now = now_s();
  if (!started || now == lookAt)
    return;
  lookAt = now; /* once a second */
  if (!nrecs)
    return;
  unsigned who = who_now();
  off_tick(now, who);
  if (player_open())
    lastOpen = now;
  if (!token[0] || !nrecs || listReq || delReq || countReq || allReq || now < listRetryAt ||
      (now >= lastOpen && now - lastOpen < 5) || wait_s() < 0)
    return;
  int want = 0;
  for (int i = 0; i < nrecs && !want; i++)
    want = recs[i].who == who && recs[i].watched && now >= recs[i].retryAt &&
           (!recs[i].kind || (!recs[i].waits && is_due(&recs[i], now)));
  if (!want)
    return;
  char h[300];
  auth_header(h, sizeof h);
  listRetryAt = now + 30; /* never one after another */
  listReq = net_get_hdr(TORBOX_API "/downloads/mylist?files=true&limit=1000", h, on_list, (void *)(uintptr_t)gen);
}
/* ---- the sign-in: a code shown here, approved on the phone ---- */
static void card_closed(void *ud) {
  (void)ud;
  codeGen++;
  memset(deviceCode, 0, sizeof deviceCode);
  polling = codeDone = 0;
}
static void on_token(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != codeGen || !deviceCode[0])
    return;
  polling = 0;
  cJSON *j = net_json(body);
  const char *t = js_str(js_obj(j, "data"), "access_token", ""), *e = js_str(j, "error", "");
  if (status >= 200 && status < 300 && safe_token(t)) {
    char text[320];
    snprintf(text, sizeof text, "{\"access_token\":\"%s\"}", t);
    if (write_file(authPath, text, 1)) {
      gen++;
      listReq = delReq = countReq = allReq = 0;
      countN = -1;
      ndels = 0;
      snprintf(token, sizeof token, "%s", t);
      listRetryAt = listFails = 0;
      codeDone = 1;
      fprintf(stderr, "[torbox] connected\n");
    } else {
      toast(T("The TorBox sign-in could not be saved"), 3500, NULL);
      qrcard_close();
    }
    memset(text, 0, sizeof text);
  } else if (status == 429)
    pollEvery += 5;
  else if (status > 0 && status < 500 && strcmp(e, "DEVICE_CODE_NOT_USED")) {
    fprintf(stderr, "[torbox] the code was refused (%d, %.60s)\n", status, e);
    toast(T("The TorBox code has expired. Try again"), 3500, NULL);
    qrcard_close();
  }
  net_json_free(j);
}
static int card_check(void *ud) {
  (void)ud;
  double now = now_s();
  if (codeDone)
    return 1;
  if (!deviceCode[0])
    return 0;
  if (now >= codeEnds) {
    toast(T("The TorBox code has expired. Try again"), 3500, NULL);
    qrcard_close();
    return 0;
  }
  if (polling || now < pollAt)
    return 0;
  char body[300];
  snprintf(body, sizeof body, "{\"device_code\":\"%s\"}", deviceCode);
  pollAt = now + pollEvery;
  polling = net_post_hdr_t(TORBOX_API "/user/auth/device/token", body, "application/json", NULL, 15000, on_token,
                           (void *)(uintptr_t)codeGen) != 0;
  return 0;
}
static int torbox_page(const char *u) {
  static const char *const H[] = { "https://torbox.app", "https://www.torbox.app", "https://tor.box" };
  for (size_t i = 0; i < sizeof H / sizeof *H; i++) {
    size_t n = strlen(H[i]);
    if (!strncmp(u, H[i], n) && (!u[n] || u[n] == '/' || u[n] == '?'))
      return 1;
  }
  return 0;
}
static void on_code(int status, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if ((unsigned)(uintptr_t)ud != codeGen)
    return;
  codeAsked = 0;
  cJSON *j = status >= 200 && status < 300 ? net_json(body) : NULL;
  const cJSON *d = js_obj(j, "data"), *c = d ? cJSON_GetObjectItemCaseSensitive(d, "code") : NULL;
  const char *dc = js_str(d, "device_code", ""), *u = js_str(d, "verification_url_complete", "");
  char code[40] = "";
  if (cJSON_IsNumber(c))
    snprintf(code, sizeof code, "%.0f", c->valuedouble);
  else
    snprintf(code, sizeof code, "%s", js_str(d, "code", ""));
  if (!torbox_page(u))
    u = js_str(d, "verification_url", "");
  if (!safe_token(dc) || !code[0] || !torbox_page(u)) {
    fprintf(stderr, "[torbox] no code to approve (%d)\n", status);
    toast(T("Could not start the TorBox sign-in"), 3500, NULL);
    net_json_free(j);
    return;
  }
  double ends = js_num(d, "expires_in", 0), every = js_num(d, "interval", 0);
  snprintf(deviceCode, sizeof deviceCode, "%s", dc);
  codeEnds = now_s() + (ends > 0 && ends <= 600 ? ends : 600);
  pollEvery = every >= 3 && every <= 30 ? (int)every : 5;
  pollAt = now_s() + pollEvery;
  codeDone = polling = 0;
  char sub[400];
  snprintf(sub, sizeof sub, "%s\n\n%s: %s", T("Scan the code or open the page on your phone."), T("Enter this code"),
           code);
  QrCardOpts o;
  memset(&o, 0, sizeof o);
  o.title = T("Connect TorBox");
  o.sub = sub;
  o.url = u;
  o.check = card_check;
  o.doneTitle = T("TorBox connected");
  o.doneSub = T("Choose when watched films are deleted");
  o.doneHold = 1.8f;
  o.onClose = card_closed;
  qrcard_show(&o);
  net_json_free(j);
}
void torbox_connect(void) {
  if (!started || codeAsked)
    return;
  codeGen++;
  codeAsked =
      net_get_timeout(TORBOX_API "/user/auth/device/start?app=Origin", 15000, on_code, (void *)(uintptr_t)codeGen) != 0;
}
void torbox_init(void) {
  if (started)
    return;
  started = 1;
  snprintf(authPath, sizeof authPath, "%s/torbox.auth", store_data_dir());
  snprintf(dataPath, sizeof dataPath, "%s/torbox.json", store_data_dir());
  cJSON *j = read_file(authPath);
  const char *t = js_str(j, "access_token", "");
  if (safe_token(t))
    snprintf(token, sizeof token, "%s", t);
  cJSON_Delete(j);
  load();
  lib_marked = on_marked;
}
