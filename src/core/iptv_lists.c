#include "core/iptv_lists.h"
#include "core/iptv.h"
#include "core/iptv_guide.h"
#include "sbcrypto.h"
#include "core/app.h"
#include "core/file_read.h"
#include "core/httpd.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/net.h"
#include "core/sbthread.h"
#include "core/store.h"
#include "platform/plat.h"
#include <ctype.h>
#include <pthread.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define REFRESH_S (12 * 3600) /* a playlist is fetched again after this long */
#define RETRY_S (30 * 60) /* and when the fetch failed: after 1 minute, then 2, 4 ... and this long at most */
#define FETCH_MS 90000 /* big Xtream lists are slow to make */
#define MAX_WAITS 48
#define LIST_FILE_LIMIT (4u << 20) /* includes saved positions for up to three large playlists */

typedef struct {
  char id[IPTV_LIST_ID_LEN + 1], name[IPTV_NAME_MAX];
  char url[IPTV_URL_MAX + 1]; /* (the credentials: never logged, never shown) */
  time_t at, nextTry; /* the last good fetch; the next one */
  int n; /* the channels it had then */
  IptvList data;
  cJSON *order, *prefs, **byChannel;
  int unlocked, misses, guideError, fails; /* fails: fetches in a row that gave no playlist */
  double retry;
  IptvGuide *guide;
  time_t guideDue;
  unsigned guidePending;
  int *channels, groups[IPTV_MAX_GROUPS], start[IPTV_MAX_GROUPS], ng;
  int loaded, diskTried, busy, state, force; /* force: fetched again though Live TV is off */
  uint64_t shape; /* a hash of its channels' ids, names and categories (not their addresses) */
} PL;
static PL lists[IPTV_MAX_LISTS];
static int nlists, inited;
static unsigned gen, metaRev = 1, positionRev, clockGen;
unsigned iptv_position_revision(void) {
  return positionRev;
}

static void fetch_failed(PL *L) { /* (no network yet, a panel that restarts: not half an hour without channels) */
  L->nextTry = time(NULL) + (L->fails < 5 ? 60 << L->fails : RETRY_S);
  L->fails++;
}

/* a row (or a page of it) waiting for a playlist that is being fetched */
typedef struct {
  int used, gi, skip, n, first;
  char list[IPTV_LIST_ID_LEN + 1];
  void (*cb)(ItemList *, int, void *);
  void *ud;
} Wait;
static Wait waits[MAX_WAITS];

/* the phone page's Save, from the server thread */
static pthread_mutex_t pmu = PTHREAD_MUTEX_INITIALIZER;
static char *phonePend;
static int phoneRoom = IPTV_MAX_LISTS; /* the playlists there is room for (kept by the main thread) */
static unsigned phoneGen;
static int whenAsked, looked; /* a phone: nothing old is fetched again before channels were looked at */

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
  const unsigned char *s = p;
  for (size_t i = 0; i < n; i++) {
    h ^= s[i];
    h *= 1099511628211ULL;
  }
  return h;
}
#define FNV0 14695981039346656037ULL

/* ---- the file of playlists ---- */
static void file_path(char *out, size_t cap) {
  snprintf(out, cap, "%s/iptv-lists.json", store_data_dir());
}
/* The file that was there and could not be used is kept beside it, never written over: the playlists' addresses and
   sign-ins are nowhere else. The last good copy (.bak, made at each start that read a good file) is used instead. */
static const char *const SIDE[] = { ".bak", ".corrupt", ".unreadable" };
static const char *stuck; /* the file is in its place still: where it has to go before anything is saved */
static int side_file(int i, char *out, size_t cap) {
  char p[1200];
  file_path(p, sizeof p);
  return snprintf(out, cap, "%s%s", p, SIDE[i]) < (int)cap;
}
static int set_aside(void) {
  char p[1200], to[1220];
  file_path(p, sizeof p);
  snprintf(to, sizeof to, "%s%s", p, stuck);
  if (rename(p, to) && errno != ENOENT)
    return 0;
  fprintf(stderr, "[iptv] the file of playlists could not be used: kept as iptv-lists.json%s\n", stuck);
  stuck = NULL;
  return 1;
}
static cJSON *read_lists(void) {
  char p[1200], bak[1220];
  size_t len, blen;
  file_path(p, sizeof p);
  side_file(0, bak, sizeof bak);
  errno = 0;
  char *t = file_read_all(p, LIST_FILE_LIMIT, &len);
  int gone = !t && errno == ENOENT;
  cJSON *a = t ? cJSON_Parse(t) : NULL;
  if (cJSON_IsArray(a)) {
    char *b = file_read_all(bak, LIST_FILE_LIMIT, &blen);
    if (len > 2 && (!b || blen != len || memcmp(b, t, len))) /* (an empty list needs no copy) */
      store_write_atomic(bak, t, len);
    free(b);
    free(t);
    return a;
  }
  cJSON_Delete(a);
  if (!gone) {
    stuck = SIDE[t ? 1 : 2];
    set_aside();
  }
  free(t);
  char *b = file_read_all(bak, LIST_FILE_LIMIT, &blen);
  a = b ? cJSON_Parse(b) : NULL;
  if (a)
    fprintf(stderr, "[iptv] using the last good copy of the playlists\n");
  free(b);
  return a;
}
static void cache_key(const PL *L, char *out, size_t cap) {
  snprintf(out, cap, "iptv:%s", L->id);
}
/* a playlist that was read again is saved in a pause of the remote: the write stops the drawing until the disk has it
 */
#define SAVE_AT_LATEST_S 60
static double saveDue;
static int save_lists(void) {
  saveDue = 0;
  if (stuck && !set_aside())
    return 0;
  cJSON *a = cJSON_CreateArray();
  if (!a)
    return 0;
  for (int i = 0; i < nlists; i++) {
    cJSON *o = cJSON_CreateObject();
    if (!o) {
      cJSON_Delete(a);
      return 0;
    }
    cJSON_AddStringToObject(o, "id", lists[i].id);
    cJSON_AddStringToObject(o, "name", lists[i].name);
    cJSON_AddStringToObject(o, "url", lists[i].url);
    cJSON_AddNumberToObject(o, "at", (double)lists[i].at);
    cJSON_AddNumberToObject(o, "n", lists[i].n);
    if ((lists[i].prefs && !cJSON_AddItemReferenceToObject(o, "prefs", lists[i].prefs)) ||
        (lists[i].order && !cJSON_AddItemReferenceToObject(o, "order", lists[i].order))) {
      cJSON_Delete(o);
      cJSON_Delete(a);
      return 0;
    }
    cJSON_AddItemToArray(a, o);
  }
  char *t = cJSON_PrintUnformatted(a);
  cJSON_Delete(a);
  if (!t)
    return 0;
  char p[1200];
  file_path(p, sizeof p);
  size_t len = strlen(t);
  int ok = len < LIST_FILE_LIMIT && store_write_atomic(p, t, len);
  free(t);
  pthread_mutex_lock(&pmu);
  phoneRoom = IPTV_MAX_LISTS - nlists;
  pthread_mutex_unlock(&pmu);
#if SB_STATE_MIRROR
  store_touch_lazy(); /* (the copy kept beside the state has it too) */
#endif
  return ok;
}
static void init(void) {
  if (inited)
    return;
  inited = 1;
  cJSON *a = read_lists();
  const cJSON *o;
  cJSON_ArrayForEach(o, a) {
    const char *id = js_str(o, "id", ""), *url = js_str(o, "url", "");
    if (nlists >= IPTV_MAX_LISTS || strlen(id) != IPTV_LIST_ID_LEN || !iptv_url_ok(url))
      continue;
    PL *L = &lists[nlists++];
    memset(L, 0, sizeof *L);
    snprintf(L->id, sizeof L->id, "%s", id);
    snprintf(L->name, sizeof L->name, "%s", js_str(o, "name", ""));
    snprintf(L->url, sizeof L->url, "%s", url);
    cJSON *order = cJSON_GetObjectItemCaseSensitive(o, "order");
    if (cJSON_IsObject(order))
      L->order = cJSON_Duplicate(order, 1);
    cJSON *prefs = cJSON_GetObjectItemCaseSensitive(o, "prefs");
    if (cJSON_IsObject(prefs))
      L->prefs = cJSON_Duplicate(prefs, 1);
    L->at = (time_t)js_num(o, "at", 0);
    L->n = (int)js_num(o, "n", 0);
    L->nextTry = L->at ? L->at + REFRESH_S : 0;
    L->state = L->at ? IPTV_OK : IPTV_NEW;
  }
  cJSON_Delete(a);
  pthread_mutex_lock(&pmu);
  phoneRoom = IPTV_MAX_LISTS - nlists;
  pthread_mutex_unlock(&pmu);
}
static PL *find(const char *id) {
  init();
  for (int i = 0; i < nlists; i++)
    if (!strcmp(lists[i].id, id))
      return &lists[i];
  return NULL;
}

/* ---- the channels of a playlist: its kept copy, read once when they are first wanted ---- */
static uint64_t shape_of(const IptvList *d) {
  uint64_t h = FNV0;
  for (int i = 0; i < d->n; i++) {
    h = fnv(h, d->ch[i].id, strlen(d->ch[i].id));
    h = fnv(h, iptv_name(d, i), strlen(iptv_name(d, i)));
    h = fnv(h, iptv_group(d, i), strlen(iptv_group(d, i)));
    h = fnv(h, iptv_logo(d, i), strlen(iptv_logo(d, i)));
  }
  return h;
}
/* Each row stores the stable keys in display order. Keep the parsed playlist in provider order
   so resetting a row is immediate and changing the view never changes playback or metadata. */
static void order_key(const IptvList *d, int groups, int i, char key[17]) {
  if (groups) {
    const char *name = iptv_group_name(d, i);
    snprintf(key, 17, "%016llx", (unsigned long long)fnv(FNV0, name, strlen(name)));
  } else
    snprintf(key, 17, "%s", strrchr(d->ch[i].id, ':') + 1);
}
typedef struct {
  char key[17];
  int index;
} OrderKey;
static int compare_keys(const void *a, const void *b) {
  return strcmp(((const OrderKey *)a)->key, ((const OrderKey *)b)->key);
}
static void apply_row(const PL *L, int groups, int *row, int n, const char *saved) {
  int width = groups ? 16 : 12;
  if (!saved || !*saved || n < 2)
    return;
  OrderKey *keys = calloc(n, sizeof *keys);
  int *sorted = malloc(n * sizeof *sorted);
  if (!keys || !sorted)
    goto done;
  for (int i = 0; i < n; i++) {
    order_key(&L->data, groups, row[i], keys[i].key);
    keys[i].index = i;
  }
  qsort(keys, n, sizeof *keys, compare_keys);
  int used = 0;
  size_t len = strlen(saved);
  for (size_t j = 0; j + width <= len; j += width) {
    OrderKey k = {0};
    memcpy(k.key, saved + j, width);
    OrderKey *hit = bsearch(&k, keys, n, sizeof *keys, compare_keys);
    if (hit && row[hit->index] >= 0) {
      sorted[used++] = row[hit->index];
      row[hit->index] = -1;
    }
  }
  for (int i = 0; i < n; i++)
    if (row[i] >= 0)
      sorted[used++] = row[i]; /* new channels follow the saved ones */
  memcpy(row, sorted, n * sizeof *row);
done:
  free(keys);
  free(sorted);
}
/* Sparse preferences keyed by stable channel id or group name hash. The in-memory
   index is rebuilt after a playlist update, so paging never scans the JSON per item. */
static int locked(const PL *L) {
  return *js_str(L->prefs, "pin", "") && !L->unlocked;
}
int iptv_allowed(const char *id) {
  char lid[9];
  if (!id || !iptv_id_list(id, lid))
    return 1;
  PL *L = find(lid);
  return L && !locked(L);
}
int iptv_hidden(const char *id) {
  char lid[9];
  PL *L = id && iptv_id_list(id, lid) ? find(lid) : NULL;
  return L && locked(L);
}
static void index_preferences(PL *L) {
  free(L->byChannel);
  L->byChannel = NULL;
  if (!L->prefs || !L->data.n)
    return;
  int n = L->data.n;
  OrderKey *keys = calloc(n, sizeof *keys);
  L->byChannel = calloc(n, sizeof *L->byChannel);
  if (!keys || !L->byChannel) {
    free(keys);
    return;
  }
  for (int i = 0; i < n; i++) {
    order_key(&L->data, 0, i, keys[i].key);
    keys[i].index = i;
  }
  qsort(keys, n, sizeof *keys, compare_keys);
  cJSON *entry;
  cJSON_ArrayForEach(entry, L->prefs) {
    if (!entry->string || strlen(entry->string) != 12)
      continue;
    OrderKey k = {0};
    memcpy(k.key, entry->string, 12);
    OrderKey *hit = bsearch(&k, keys, n, sizeof *keys, compare_keys);
    if (hit)
      L->byChannel[hit->index] = entry;
  }
  free(keys);
}
static const cJSON *channel_pref(const PL *L, int i) {
  return L->byChannel ? L->byChannel[i] : NULL;
}
static int group_hidden(const PL *L, int g) {
  char key[17];
  order_key(&L->data, 1, g, key);
  return js_bool(L->prefs, key, 0);
}
static int save_pref(PL *L, const char *key, cJSON *value) {
  if (!value)
    return 0;
  if (!L->prefs)
    L->prefs = cJSON_CreateObject();
  cJSON *old = cJSON_DetachItemFromObjectCaseSensitive(L->prefs, key);
  int added = cJSON_AddItemToObject(L->prefs, key, value);
  if (!added || !save_lists()) {
    if (added)
      cJSON_DetachItemViaPointer(L->prefs, value);
    cJSON_Delete(value);
    if (old)
      cJSON_AddItemToObject(L->prefs, key, old);
    return 0;
  }
  cJSON_Delete(old);
  index_preferences(L);
  gen++;
  metaRev++;
  return 1;
}
static int pin_hash(const char *pin, const char *salt, char hash[65]) {
  if (!pin || strlen(pin) < 4 || strlen(pin) > 8 || strspn(pin, "0123456789") != strlen(pin))
    return 0;
  uint8_t bytes[32];
  sbc_pbkdf2_sha256((const uint8_t *)pin, strlen(pin), (const uint8_t *)salt, 32, 100000, bytes, sizeof bytes);
  for (int i = 0; i < 32; i++)
    snprintf(hash + 2*i, 3, "%02x", bytes[i]);
  return 1;
}
int iptv_pin(const char *id, int action, const char *pin) {
  PL *L = find(id);
  if (!L)
    return 0;
  const char *saved = js_str(L->prefs, "pin", "");
  char buf[97], hash[65];
  if (action == IPTV_PIN_SET && !*saved) {
    unsigned char salt[16];
    if (!plat_random(salt, sizeof salt))
      return 0;
    for (int i = 0; i < 16; i++)
      snprintf(buf + i*2, 3, "%02x", salt[i]);
    if (!pin_hash(pin, buf, buf + 32) || !save_pref(L, "pin", cJSON_CreateString(buf)))
      return 0;
    L->unlocked = 0;
    return 1;
  }
  if (!*saved)
    return 0;
  if (action == IPTV_PIN_LOCK) {
    L->unlocked = 0;
  } else {
    if ((action != IPTV_PIN_REMOVE && action != IPTV_PIN_UNLOCK) || app_now() < L->retry ||
        strlen(saved) != 96 || !pin_hash(pin, saved, hash))
      return 0;
    if (strcmp(hash, saved + 32)) {
      if (++L->misses >= 5)
        L->retry = app_now() + 30;
      return 0;
    }
    L->misses = 0;
    if (action == IPTV_PIN_REMOVE) {
      L->guideDue = 0;
      return save_pref(L, "pin", cJSON_CreateString(""));
    }
    L->unlocked = 1;
    L->guideDue = 0;
  }
  positionRev++;
  gen++;
  metaRev++;
  return 1;
}

/* a guide asked for: fetched by the network, unpacked and read on a thread of its own (up to 16 MB of text: a TV would
   stand still for it), then taken in by the next iptv_tick */
typedef struct GuideRequest {
  char id[9];
  unsigned serial;
  unsigned char *body;
  size_t len;
  IptvGuide *guide;
  struct GuideRequest *next;
} GuideRequest;
static unsigned guideSerial;
static pthread_mutex_t guideMu = PTHREAD_MUTEX_INITIALIZER;
static GuideRequest *guideRead; /* read, not taken in yet */
static void guide_done(GuideRequest *r) {
  PL *L = find(r->id);
  if (L && r->serial == L->guidePending) {
    L->guidePending = 0;
    time_t now = time(NULL);
    L->guideDue = now + (r->guide ? 6 * 3600 : RETRY_S);
    L->guideError = !r->guide;
    if (r->guide) {
      iptv_guide_free(L->guide);
      L->guide = r->guide;
      r->guide = NULL;
    }
    metaRev++;
    gen++;
    clockGen++; /* (the channels are the same: only what is on is new) */
  }
  iptv_guide_free(r->guide); /* (its playlist left, or its address changed, meanwhile) */
  free(r);
}
static void *guide_main(void *ud) {
  GuideRequest *r = ud;
  r->guide = iptv_guide_read(r->body, r->len, time(NULL));
  free(r->body);
  r->body = NULL;
  pthread_mutex_lock(&guideMu);
  r->next = guideRead;
  guideRead = r;
  pthread_mutex_unlock(&guideMu);
  return NULL;
}
static void guide_take(void) {
  pthread_mutex_lock(&guideMu);
  GuideRequest *r = guideRead;
  guideRead = NULL;
  pthread_mutex_unlock(&guideMu);
  while (r) {
    GuideRequest *next = r->next;
    guide_done(r);
    r = next;
  }
}
static void guide_received(int status, const unsigned char *body, size_t len, void *ud) {
  GuideRequest *r = ud;
  const PL *L = find(r->id);
  pthread_t t;
  if (status == 200 && len && L && r->serial == L->guidePending && (r->body = malloc(len))) {
    memcpy(r->body, body, len);
    r->len = len;
    if (!sb_thread_start(&t, guide_main, r)) {
      pthread_detach(t);
      return;
    }
    free(r->body);
    r->body = NULL;
  }
  guide_done(r);
}
static void guide_fetch(PL *L) {
  const char *url = js_str(L->prefs, "guide", "");
  if (!*url || locked(L)) {
    L->guideDue = time(NULL) + REFRESH_S;
    return;
  }
  if (L->guidePending)
    return;
  GuideRequest *r = malloc(sizeof *r);
  if (!r)
    return;
  memset(r, 0, sizeof *r);
  memcpy(r->id, L->id, sizeof r->id);
  r->serial = L->guidePending = ++guideSerial;
  /* (a guide over the limit: its start, the channels listed first; iptv_guide_read reads up to a cut programme) */
  if (!net_get_bg_start(url, FETCH_MS, IPTV_MAX_BYTES, guide_received, r))
    guide_received(0, NULL, 0, r);
}
int iptv_guide_set(const char *id, const char *url) {
  PL *L = find(id);
  if (!L || locked(L) || !url || (*url && !iptv_url_ok(url)) || !save_pref(L, "guide", cJSON_CreateString(url)))
    return 0;
  iptv_guide_free(L->guide);
  L->guide = NULL;
  L->guidePending = L->guideError = 0;
  L->guideDue = 0;
  guide_fetch(L);
  return 1;
}

static void rebuild_order(PL *L) {
  index_preferences(L);
  const IptvList *d = &L->data;
  free(L->channels);
  L->channels = malloc(d->n * sizeof(int));
  int pos[IPTV_MAX_GROUPS];
  L->ng = 0;
  int off = 0;
  for (int g = 0; g < d->ngroups; g++) {
    if (d->groupCount[g])
      L->groups[L->ng++] = g;
    L->start[g] = pos[g] = off;
    off += d->groupCount[g];
  }
  apply_row(L, 1, L->groups, L->ng, js_str(L->order, "groups", ""));
  if (!L->channels)
    return;
  for (int i = 0; i < d->n; i++)
    L->channels[pos[d->ch[i].group]++] = i;
  for (int g = 0; g < d->ngroups; g++) {
    char key[17];
    order_key(d, 1, g, key);
    apply_row(L, 0, L->channels + L->start[g], d->groupCount[g], js_str(L->order, key, ""));
  }
}
static int load(PL *L) {
  if (L->loaded || L->diskTried)
    return L->loaded;
  L->diskTried = 1;
  char key[24];
  cache_key(L, key, sizeof key);
  size_t len = 0;
  unsigned char *t = cache_read(key, 0, &len);
  if (t && iptv_parse((const char *)t, len, L->id, &L->data) > 0) {
    L->loaded = 1;
    L->shape = shape_of(&L->data);
    rebuild_order(L);
  }
  free(t);
  if (!L->loaded && !L->busy)
    L->nextTry = 0; /* (its kept copy is gone, the cache emptied: fetched again now, not 12 hours after the last time) */
  return L->loaded;
}

static int *order_row(PL *L, int group, int *n) {
  *n = 0;
  if (!L || locked(L) || !load(L) || !L->channels || group < -1 || group >= L->ng)
    return NULL;
  if (group < 0) {
    *n = L->ng;
    return L->groups;
  }
  int g = L->groups[group];
  *n = L->data.groupCount[g];
  return L->channels + L->start[g];
}
int iptv_choice(const char *id, int group, int pos, IptvChoice *out) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  memset(out, 0, sizeof *out);
  if (!row || pos < 0 || pos >= n)
    return 0;
  int i = row[pos];
  if (group < 0) {
    out->hidden = group_hidden(L, i);
    return 1;
  }
  const cJSON *p = channel_pref(L, i);
  out->favorite = js_bool(p, "favorite", 0);
  out->hidden = js_bool(p, "hidden", 0);
  out->number = (int)js_num(p, "number", 0);
  snprintf(out->folder, sizeof out->folder, "%s", js_str(p, "folder", ""));
  return 1;
}
int iptv_customize(const char *id, int group, int pos, const IptvChoice *choice) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  if (!row || pos < 0 || pos >= n || !choice || choice->number < 0 || choice->number > 99999)
    return 0;
  char key[17];
  order_key(&L->data, group < 0, row[pos], key);
  if (group < 0)
    return save_pref(L, key, cJSON_CreateBool(choice->hidden));
  if (choice->number) {
    const cJSON *p;
    cJSON_ArrayForEach(p, L->prefs)
      if (strcmp(key, p->string) && js_num(p, "number", 0) == choice->number)
        return 0;
  }
  cJSON *p = cJSON_CreateObject();
  if (!p || !cJSON_AddBoolToObject(p, "favorite", choice->favorite) ||
      !cJSON_AddBoolToObject(p, "hidden", choice->hidden) ||
      !cJSON_AddNumberToObject(p, "number", choice->number) ||
      !cJSON_AddStringToObject(p, "folder", choice->folder)) {
    cJSON_Delete(p);
    return 0;
  }
  return save_pref(L, key, p);
}
int iptv_order_count(const char *id, int group) {
  int n;
  order_row(find(id), group, &n);
  return n;
}
const char *iptv_order_label(const char *id, int group, int index) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  if (index < 0 || index >= n)
    return "";
  return group < 0 ? iptv_group_name(&L->data, row[index]) : iptv_name(&L->data, row[index]);
}
int iptv_order_move(const char *id, int group, int from, int to) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  int reset = from == -1 && to == -1;
  if (!row || (!reset && (from < 0 || from >= n || to < 0 || to >= n)))
    return 0;
  char key[17] = "groups";
  if (group >= 0)
    order_key(&L->data, 1, L->groups[group], key);
  cJSON *next = L->order ? cJSON_Duplicate(L->order, 1) : cJSON_CreateObject();
  if (!next)
    return 0;
  cJSON_DeleteItemFromObjectCaseSensitive(next, key);
  if (!reset) {
    int width = group < 0 ? 16 : 12;
    char *s = malloc((size_t)n * width + 1);
    if (!s)
      goto fail;
    for (int i = 0; i < n; i++) {
      int j = i;
      if (i == to)
        j = from;
      else if (i >= from && i < to)
        j++;
      else if (i > to && i <= from)
        j--;
      char part[17];
      order_key(&L->data, group < 0, row[j], part);
      memcpy(s + i * width, part, width);
    }
    s[n * width] = 0;
    int ok = cJSON_AddStringToObject(next, key, s) != NULL;
    free(s);
    if (!ok)
      goto fail;
  }
  cJSON *old = L->order;
  L->order = next;
  if (!save_lists()) {
    L->order = old;
    goto fail;
  }
  cJSON_Delete(old);
  rebuild_order(L);
  positionRev++;
  gen++;
  return 1;
fail:
  cJSON_Delete(next);
  return 0;
}

/* ---- answering the rows ---- */
typedef struct {
  ItemList *list;
  int more;
  void (*cb)(ItemList *, int, void *);
  void *ud;
} Deliver;
static void on_deliver(int st, const unsigned char *b, size_t n, void *ud) {
  (void)st;
  (void)b;
  (void)n;
  Deliver *d = ud;
  d->cb(d->list, d->more, d->ud);
  free(d);
}
/* on the next frame, as a network answer would come (a row is asked while the screen is being made) */
static void deliver(ItemList *l, int more, void (*cb)(ItemList *, int, void *), void *ud) {
  Deliver *d = malloc(sizeof *d);
  if (!d) {
    cb(l, more, ud);
    return;
  }
  d->list = l;
  d->more = more;
  d->cb = cb;
  d->ud = ud;
  if (!net_file("", on_deliver, d)) {
    cb(l, more, ud);
    free(d);
  }
}
static void fill_item(Item *it, const PL *L, int i) {
  const IptvList *d = &L->data;
  memset(it, 0, sizeof *it);
  snprintf(it->id, sizeof it->id, "%s", d->ch[i].id);
  snprintf(it->type, sizeof it->type, "tv");
  int number = (int)js_num(channel_pref(L, i), "number", 0);
  if (number)
    snprintf(it->name, sizeof it->name, "%d · %s", number, iptv_name(d, i));
  else
    snprintf(it->name, sizeof it->name, "%s", iptv_name(d, i));
  snprintf(it->poster, sizeof it->poster, "%s", iptv_logo(d, i));
  snprintf(it->logo, sizeof it->logo, "%s", iptv_logo(d, i));
  const char *id = iptv_tvg_id(d, i);
  time_t now = time(NULL);
  if (!iptv_schedule(L->guide, id, now, it->description, sizeof it->description, 6))
    snprintf(it->description, sizeof it->description, "%s", iptv_group(d, i));
  if (!iptv_schedule(L->guide, id, now, it->metaLine, sizeof it->metaLine, 1))
    snprintf(it->metaLine, sizeof it->metaLine, "%s", iptv_group(d, i));
}
int iptv_programme(const char *id, int group, int pos, int offset, char *out, size_t cap) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  if (group < 0 || !row || pos < 0 || pos >= n)
    return 0;
  return iptv_show_at(L->guide, iptv_tvg_id(&L->data, row[pos]), time(NULL), offset, out, cap);
}
int iptv_channel_shows(const char *channelId, time_t from, IptvShow *out, int max) {
  char lid[IPTV_LIST_ID_LEN + 1];
  PL *L = iptv_id_list(channelId, lid) ? find(lid) : NULL;
  if (!L || !L->guide || locked(L) || !L->loaded)
    return 0;
  int i = iptv_find(&L->data, channelId);
  return i < 0 ? 0 : iptv_guide_shows(L->guide, iptv_tvg_id(&L->data, i), from, out, max);
}
/* a channel by its id: its playlist, open and read, and its place in it */
static PL *channel_of(const char *channelId, int *i) {
  char lid[IPTV_LIST_ID_LEN + 1];
  PL *L = channelId && iptv_id_list(channelId, lid) ? find(lid) : NULL;
  return L && !locked(L) && L->loaded && (*i = iptv_find(&L->data, channelId)) >= 0 ? L : NULL;
}
int iptv_channel_desc(const char *channelId, time_t start, char *out, size_t cap) {
  int i;
  const PL *L = channel_of(channelId, &i);
  if (cap)
    *out = 0;
  return L && iptv_guide_desc(L->guide, iptv_tvg_id(&L->data, i), start, out, cap);
}
int iptv_channel_facts(const char *channelId, char *group, size_t gcap, char *list, size_t lcap) {
  int i;
  const PL *L = channel_of(channelId, &i);
  snprintf(group, gcap, "%s", L ? iptv_group(&L->data, i) : "");
  snprintf(list, lcap, "%s", L ? L->name : "");
  return L != NULL;
}
int iptv_channel_favorite(const char *channelId, int set) {
  int i;
  PL *L = channel_of(channelId, &i);
  if (!L)
    return 0;
  const cJSON *was = channel_pref(L, i);
  if (set < 0 || js_bool(was, "favorite", 0) == set)
    return js_bool(was, "favorite", 0);
  char key[17];
  order_key(&L->data, 0, i, key);
  cJSON *p = was ? cJSON_Duplicate(was, 1) : cJSON_CreateObject();
  cJSON_DeleteItemFromObjectCaseSensitive(p, "favorite");
  if (!p || !cJSON_AddBoolToObject(p, "favorite", set)) {
    cJSON_Delete(p);
    return !set;
  }
  return save_pref(L, key, p) ? set : !set;
}
int iptv_item(const char *id, int group, int pos, Item *out) {
  PL *L = find(id);
  int n;
  int *row = order_row(L, group, &n);
  if (group < 0 || !row || pos < 0 || pos >= n)
    return 0;
  fill_item(out, L, row[pos]);
  return 1;
}
/* Negative row numbers below -1 are virtual rows. The same folder name across playlists
   collects channels from both when the viewer has selected all sources. */
#define FAVORITES_ROW (-2)
static int folder_row(const char *name) {
  return -3 - (int)(fnv(FNV0, name, strlen(name)) & 0x3fffffff);
}
static int in_row(const PL *L, int i, int gi) {
  const cJSON *p = channel_pref(L, i);
  if (js_bool(p, "hidden", 0))
    return 0;
  if (gi == FAVORITES_ROW)
    return js_bool(p, "favorite", 0);
  if (gi < FAVORITES_ROW) {
    const char *folder = js_str(p, "folder", "");
    return *folder && folder_row(folder) == gi;
  }
  return 1;
}
static void append_page(const PL *L, int gi, int *skip, int n, ItemList *l, int *more) {
  if (!L || locked(L) || !L->loaded)
    return;
  for (int k = 0; k < L->ng; k++) {
    int g = L->groups[k];
    if ((gi >= 0 && gi != g) || group_hidden(L, g))
      continue;
    int count = L->channels ? L->data.groupCount[g] : L->data.n;
    for (int j = 0; j < count; j++) {
      int i = L->channels ? L->channels[L->start[g] + j] : j;
      if (L->data.ch[i].group != g || !in_row(L, i, gi))
        continue;
      if (*skip > 0) {
        (*skip)--;
        continue;
      }
      if (l->n >= n) {
        *more = 1;
        return;
      }
      fill_item(&l->items[l->n++], L, i);
    }
  }
}
/* the channels of group gi (-1: all of them) from item skip on, up to n */
static ItemList *page_of(const PL *L, int gi, int skip, int n, int *more) {
  ItemList *l = calloc(1, sizeof *l);
  if (!l)
    return NULL;
  l->items = calloc((size_t)(n > 0 ? n : 1), sizeof(Item));
  if (!l->items) {
    free(l);
    return NULL;
  }
  *more = 0;
  if (!L && gi <= FAVORITES_ROW) {
    for (int i = 0; i < nlists && !*more; i++)
      append_page(&lists[i], gi, &skip, n, l, more);
  } else
    append_page(L, gi, &skip, n, l, more);
  l->total = l->n;
  return l;
}
static void answer(const PL *L, int gi, int skip, int n, int first, void (*cb)(ItemList *, int, void *), void *ud,
                   int now) {
  int more = 0;
  ItemList *l = page_of(L, gi, skip, n, &more);
  if (l && gi > FAVORITES_ROW && !(L && L->loaded))
    l->total = -1; /* (a playlist that could not be read: no answer, as a failed request) */
  int arg = first ? 0 : more;
  if (now)
    cb(l, arg, ud);
  else
    deliver(l, arg, cb, ud);
}
static void flush_waits(const PL *L) {
  for (int i = 0; i < MAX_WAITS; i++) {
    Wait *w = &waits[i];
    if (!w->used || strcmp(w->list, L->id))
      continue;
    Wait c = *w;
    w->used = 0;
    answer(L, c.gi, c.skip, c.n, c.first, c.cb, c.ud, 1);
  }
}

/* ---- fetching ---- */
static void fetched(PL *L, int status, const unsigned char *body, size_t len, int last);
/* An Xtream panel that does not give its playlist (get.php is refused, empty or not answered: many are set up so) is
   asked for its channels as a player asks for them: the categories, then the channels */
typedef struct {
  char id[9];
  int st; /* what the playlist's own request came to */
  int whole; /* it has channels from before: half an answer does not take their place */
  char *url, *cats;
  size_t nc;
} Panel;
static void panel_free(Panel *p) {
  free(p->url);
  free(p->cats);
  free(p);
}
static void on_panel_channels(int status, const unsigned char *body, size_t len, void *ud);
static int panel_get(Panel *p, const char *action, NetCb cb) {
  char u[IPTV_URL_MAX + 64];
  return iptv_xtream_api(p->url, action, u, sizeof u) && net_get_bg_start(u, FETCH_MS, IPTV_MAX_BYTES, cb, p);
}
static void panel_none(Panel *p) { /* no channels there either: what was wrong with the playlist is said */
  PL *L = find(p->id);
  if (L && !strcmp(L->url, p->url))
    fetched(L, p->st, (const unsigned char *)"-", 1, 1);
  panel_free(p);
}
static void on_panel_cats(int status, const unsigned char *body, size_t len, void *ud) {
  Panel *p = ud;
  if (status == 200 && len && (p->cats = malloc(len))) {
    memcpy(p->cats, body, len);
    p->nc = len;
  }
  if (!status || (p->whole && !p->cats) || !panel_get(p, "get_live_streams", on_panel_channels))
    panel_none(p);
}
/* films or series in the kept copy: only the playlist itself has those */
static int has_films(PL *L) {
  for (int i = 0; load(L) && i < L->data.n; i++) {
    const char *u = iptv_url(&L->data, i);
    if (strstr(u, "/movie/") || strstr(u, "/series/"))
      return 1;
  }
  return 0;
}
static int panel_ask(PL *L, int status) { /* 1: the playlist stays busy until its answers are in */
  char u[IPTV_URL_MAX + 64];
  Panel *p = iptv_xtream_api(L->url, "x", u, sizeof u) && !has_films(L) ? calloc(1, sizeof *p) : NULL;
  if (!p)
    return 0;
  memcpy(p->id, L->id, sizeof p->id);
  p->st = status;
  p->whole = L->n > 0;
  if ((p->url = strdup(L->url)) && panel_get(p, "get_live_categories", on_panel_cats))
    return 1;
  panel_free(p);
  return 0;
}
/* last: nothing more is asked for when there are no channels in it */
static void fetched(PL *L, int status, const unsigned char *body, size_t len, int last) {
  L->busy = 0;
  time_t now = time(NULL);
  int st = IPTV_NO_ANSWER;
  if (status == 200 && len) {
    IptvList nl;
    int n = iptv_parse((const char *)body, len, L->id, &nl);
    if (n > 0) {
      uint64_t shape = shape_of(&nl);
      int changed = !L->loaded || shape != L->shape;
      if (L->loaded)
        iptv_free(&L->data);
      L->data = nl;
      L->loaded = L->diskTried = 1;
      L->shape = shape;
      rebuild_order(L);
      char key[24];
      cache_key(L, key, sizeof key);
      cache_write(key, body, len); /* the copy that stands in while the playlist can't be reached */
      L->at = now;
      L->n = n;
      L->nextTry = now + REFRESH_S;
      L->fails = 0;
      L->state = IPTV_OK;
      metaRev++; /* (the addresses may have changed) */
      if (changed) {
        positionRev++;
        gen++;
      }
      if (saveDue <= 0) /* (only when it was read, and how many it has) */
        saveDue = app_now() + SAVE_AT_LATEST_S;
      fprintf(stderr, "[iptv] a playlist read: %d channels%s%s\n", n,
              nl.truncated ? " (the start of a larger one)" : "", changed ? "" : ", no change");
      flush_waits(L);
      return;
    }
    st = n < 0 ? IPTV_NO_ANSWER : nl.skipped ? IPTV_NO_ADDRESS : IPTV_NOT_A_LIST;
    iptv_free(&nl);
  }
  if (!last && panel_ask(L, status)) {
    L->busy = 1;
    return;
  }
  L->state = st;
  fetch_failed(L);
  fprintf(stderr, "[iptv] a playlist could not be read (%s%s)\n", status == 200 ? "not a playlist" : "no answer",
          L->loaded ? ", the kept copy stays" : "");
  flush_waits(L);
}
static void on_panel_channels(int status, const unsigned char *body, size_t len, void *ud) {
  Panel *p = ud;
  PL *L = find(p->id);
  size_t n = 0;
  char *t = status == 200 && L && !strcmp(L->url, p->url)
                ? iptv_xtream_m3u(p->url, p->cats, p->nc, (const char *)body, len, p->whole, &n)
                : NULL;
  if (!t) {
    panel_none(p);
    return;
  }
  fprintf(stderr, "[iptv] the panel gives no playlist: its channels came another way\n");
  fetched(L, 200, (const unsigned char *)t, n, 1);
  free(t);
  panel_free(p);
}
static void on_fetch(int status, const unsigned char *body, size_t len, void *ud) {
  char *id = ud;
  PL *L = find(id);
  free(id);
  if (L)
    fetched(L, status, body, len, 0);
}
static int fetching(void) {
  for (int i = 0; i < nlists; i++)
    if (lists[i].busy)
      return 1;
  return 0;
}
static void start_fetch(PL *L) {
  if (L->busy)
    return;
  char *id = strdup(L->id);
  if (!id)
    return;
  L->busy = 1;
  L->force = 0;
  /* a playlist over the limit: its start, one byte more than iptv_parse reads, so that it knows to cut at a line end
     (an Xtream get.php list holds the films and series too, and is often larger) */
  if (!net_get_bg_start(L->url, FETCH_MS, IPTV_MAX_BYTES + 1, on_fetch, id)) {
    free(id);
    L->busy = 0;
    L->state = IPTV_NO_ANSWER;
    fetch_failed(L);
    flush_waits(L);
  }
}
void iptv_refresh_now(void) {
  init();
  for (int i = 0; i < nlists; i++) {
    lists[i].nextTry = 0;
    lists[i].force = 1;
    lists[i].guideDue = 0;
  }
}

/* ---- adding and removing ---- */
static void clean_name(const char *in, char *out, size_t cap) {
  size_t o = 0;
  while (*in == ' ')
    in++;
  for (; *in && o + 1 < cap; in++)
    if ((unsigned char)*in >= 32 && *in != 127)
      out[o++] = *in;
  while (o && out[o - 1] == ' ')
    o--;
  out[o] = 0;
}
static void new_id(char *out) {
  for (;;) {
    unsigned char b[4] = { 0 };
    if (!plat_random(b, 4)) {
      uint64_t h = fnv(FNV0, &gen, sizeof gen);
      time_t t = time(NULL);
      h = fnv(h, &t, sizeof t);
      h = fnv(h, &nlists, sizeof nlists);
      for (int i = 0; i < 4; i++)
        b[i] = (unsigned char)(h >> (8 * i));
    }
    snprintf(out, IPTV_LIST_ID_LEN + 1, "%02x%02x%02x%02x", b[0], b[1], b[2], b[3]);
    if (!find(out))
      return;
  }
}
int iptv_add_url(const char *name, const char *url) {
  init();
  if (!url || !iptv_url_ok(url))
    return 0;
  for (int i = 0; i < nlists; i++)
    if (!strcmp(lists[i].url, url)) {
      lists[i].nextTry = 0; /* already there: fetched again */
      lists[i].force = 1;
      return 1;
    }
  if (nlists >= IPTV_MAX_LISTS)
    return -1;
  PL *L = &lists[nlists];
  memset(L, 0, sizeof *L);
  new_id(L->id);
  snprintf(L->url, sizeof L->url, "%s", url);
  clean_name(name ? name : "", L->name, sizeof L->name);
  if (!L->name[0]) {
    iptv_url_label(url, L->name, sizeof L->name);
    if (!L->name[0])
      snprintf(L->name, sizeof L->name, "%s", T("Playlist"));
  }
  L->state = IPTV_NEW;
  nlists++;
  if (!save_lists()) {
    nlists--;
    memset(L, 0, sizeof *L);
    return -2;
  }
  gen++;
  if (!fetching())
    start_fetch(L);
  else
    L->nextTry = 0;
  return 1;
}
int iptv_add_xtream(const char *name, const char *server, const char *user, const char *pass) {
  char url[IPTV_URL_MAX + 1];
  if (!iptv_xtream_url(server, user, pass, url, sizeof url))
    return 0;
  char label[IPTV_NAME_MAX];
  iptv_url_label(url, label, sizeof label);
  return iptv_add_url(name && *name ? name : label, url);
}
void iptv_remove(const char *id) {
  init();
  for (int i = 0; i < nlists; i++) {
    if (strcmp(lists[i].id, id))
      continue;
    PL *L = &lists[i];
    if (locked(L))
      return;
    char key[24];
    cache_key(L, key, sizeof key);
    cache_write(key, (const unsigned char *)"", 0); /* (its kept copy holds the addresses of the channels: emptied) */
    for (int k = 0; k < MAX_WAITS; k++)
      if (waits[k].used && !strcmp(waits[k].list, L->id)) {
        Wait c = waits[k];
        waits[k].used = 0;
        answer(NULL, c.gi, c.skip, c.n, c.first, c.cb, c.ud, 1);
      }
    if (L->loaded)
      iptv_free(&L->data);
    free(L->channels);
    cJSON_Delete(L->order);
    cJSON_Delete(L->prefs);
    free(L->byChannel);
    iptv_guide_free(L->guide);
    memmove(L, L + 1, (size_t)(nlists - i - 1) * sizeof *L);
    nlists--;
    positionRev++;
    memset(&lists[nlists], 0, sizeof lists[nlists]);
    if (save_lists())
      for (int k = 0; k < 3; k++) { /* (they have its address and sign-in too) */
        char p[1220];
        if (side_file(k, p, sizeof p))
          remove(p);
      }
    gen++;
    metaRev++;
    return;
  }
}
int iptv_count(void) {
  init();
  return nlists;
}
int iptv_info(int i, IptvInfo *out) {
  init();
  if (i < 0 || i >= nlists)
    return 0;
  const PL *L = &lists[i];
  memset(out, 0, sizeof *out);
  snprintf(out->id, sizeof out->id, "%s", L->id);
  snprintf(out->name, sizeof out->name, "%s", L->name);
  out->locked = locked(L);
  out->protectedList = !!*js_str(L->prefs, "pin", "");
  out->guideState = !*js_str(L->prefs, "guide", "") ? 0 : L->guideError ? -1 : L->guide ? 2 : 1;
  out->channels = L->loaded ? L->data.n : L->n;
  out->refreshing = L->busy;
  out->state = L->state;
  out->truncated = L->loaded && L->data.truncated;
  out->skipped = L->loaded ? L->data.skipped : 0;
  return 1;
}

/* ---- the phone page ---- */
static char *line_at(char **p) { /* the next line of a text, cut off in place, its CR dropped */
  char *s = *p, *e = strchr(s, '\n');
  if (e)
    *e = 0;
  *p = e ? e + 1 : s + strlen(s);
  size_t n = strlen(s);
  if (n && s[n - 1] == '\r')
    s[n - 1] = 0;
  return s;
}
/* what the phone sent, checked: 1 for a playlist address, 2 for an Xtream login (both usable), 0 otherwise */
static int phone_check(char *body, char **name, char **a, char **b, char **c) {
  char *p = body, *kind = line_at(&p);
  *name = line_at(&p);
  if (!strcmp(kind, "m3u")) {
    *a = line_at(&p);
    return iptv_url_ok(*a) ? 1 : 0;
  }
  if (!strcmp(kind, "xtream")) {
    *a = line_at(&p);
    *b = line_at(&p);
    *c = line_at(&p);
    char url[IPTV_URL_MAX + 1];
    return iptv_xtream_url(*a, *b, *c, url, sizeof url) ? 2 : 0;
  }
  return 0;
}
int iptv_from_phone(const char *body) {
  char *copy = body ? strdup(body) : NULL;
  if (!copy)
    return 0;
  char *name, *a = NULL, *b = NULL, *c = NULL;
  int kind = phone_check(copy, &name, &a, &b, &c);
  free(copy);
  if (!kind)
    return 0;
  pthread_mutex_lock(&pmu);
  int room = phoneRoom > 0;
  if (room) {
    free(phonePend);
    phonePend = strdup(body);
    room = phonePend != NULL;
  }
  pthread_mutex_unlock(&pmu);
  return room ? 1 : -2;
}
void iptv_phone_ready(void) {
  init();
  httpd_set_iptv_handler(iptv_from_phone);
}
unsigned iptv_phone_generation(void) {
  return phoneGen;
}
static void take_phone(void) {
  pthread_mutex_lock(&pmu);
  char *t = phonePend;
  phonePend = NULL;
  pthread_mutex_unlock(&pmu);
  if (!t)
    return;
  char *name, *a = NULL, *b = NULL, *c = NULL;
  int kind = phone_check(t, &name, &a, &b, &c);
  int r = kind == 1 ? iptv_add_url(name, a) : kind == 2 ? iptv_add_xtream(name, a, b, c) : 0;
  free(t);
  if (r > 0)
    phoneGen++;
}

/* ---- every frame ---- */
void iptv_only_when_asked(int on) {
  whenAsked = on;
}
void iptv_looked(void) {
  looked = 1;
}
unsigned iptv_tick(int busy) {
  init();
  take_phone();
  guide_take();
  if (saveDue > 0 && (app_idle() > 1.5f || app_now() > saveDue))
    save_lists();
  if (!busy && nlists && app_now() > 15 && !fetching()) {
    int wanted = looked || !whenAsked;
    time_t now = time(NULL);
    static time_t minute;
    for (int i = 0; i < nlists; i++) {
      if (now >= lists[i].guideDue && lists[i].prefs && wanted)
        guide_fetch(&lists[i]);
      if (lists[i].guide && minute != now / 60) {
        minute = now / 60;
        gen++;
        clockGen++;
        metaRev++;
      }
    }
    int liveOn = !strcmp(store_get("liveTab", "false"), "true");
    for (int i = 0; i < nlists; i++)
      if (now >= lists[i].nextTry && (!lists[i].at || (liveOn && wanted) || lists[i].force)) {
        start_fetch(&lists[i]);
        break; /* one at a time: the text and its channels are big */
      }
  }
  return gen;
}
unsigned iptv_generation(void) {
  return gen;
}
unsigned iptv_clock_generation(void) {
  return clockGen;
}

/* ---- Live TV ---- */
int iptv_is_def(const char *url) {
  return url && !strncmp(url, "iptv:", 5) && strlen(url) > 5 + IPTV_LIST_ID_LEN && url[5 + IPTV_LIST_ID_LEN] == '/';
}
static int parse_def(const char *url, char id[IPTV_LIST_ID_LEN + 1], int *gi) {
  if (!iptv_is_def(url))
    return 0;
  memcpy(id, url + 5, IPTV_LIST_ID_LEN);
  id[IPTV_LIST_ID_LEN] = 0;
  *gi = atoi(url + 5 + IPTV_LIST_ID_LEN + 1);
  return 1;
}
static void make_def(CatalogDef *d, const char *id, int gi, const char *title) {
  memset(d, 0, sizeof *d);
  snprintf(d->title, sizeof d->title, "%s", title);
  snprintf(d->type, sizeof d->type, "tv");
  snprintf(d->url, sizeof d->url, "iptv:%s/%d", id, gi);
  snprintf(d->path, sizeof d->path, "%s", d->url);
  snprintf(d->key, sizeof d->key, "iptv_%s_%d", id, gi);
  d->skip = 1;
}
int iptv_live_defs(CatalogDef *out, int max, const char *want) {
  init();
  int only = -1;
  if (!want)
    want = "";
  if (!strncmp(want, "iptv:", 5)) {
    for (int i = 0; i < nlists; i++)
      if (!strcmp(lists[i].id, want + 5))
        only = i;
    if (only < 0)
      return 0;
  } else if (*want)
    return 0;
  int n = 0, left = only >= 0 ? 1 : nlists;
  /* Reserve the first rows for favorites and user categories. */
  int rows[LIVE_GENRES], nr = 0, favorites = 0;
  const char *names[LIVE_GENRES];
  for (int i = 0; i < nlists; i++) {
    PL *L = &lists[i];
    if ((only >= 0 && i != only) || locked(L) || !load(L) || !L->byChannel)
      continue;
    for (int k = 0; k < L->ng; k++) {
      int g = L->groups[k];
      if (group_hidden(L, g))
        continue;
      for (int j = 0; j < L->data.groupCount[g]; j++) {
        if (!L->channels)
          break;
        const cJSON *p = channel_pref(L, L->channels[L->start[g] + j]);
        if (!p || js_bool(p, "hidden", 0))
          continue;
        favorites |= js_bool(p, "favorite", 0);
        const char *name = js_str(p, "folder", "");
        if (!*name || nr >= LIVE_GENRES)
          continue;
        int row = folder_row(name), f = 0;
        while (f < nr && rows[f] != row)
          f++;
        if (f == nr) {
          names[nr] = name;
          rows[nr++] = row;
        }
      }
    }
  }
  const char *scope = only < 0 ? "combined" : lists[only].id;
  if (favorites && n < max)
    make_def(&out[n++], scope, FAVORITES_ROW, T("Favorites"));
  for (int i = 0; i < nr && n < max; i++)
    make_def(&out[n++], scope, rows[i], names[i]);
  for (int i = 0; i < nlists && n < max; i++, left--) {
    if (only >= 0 && i != only)
      continue;
    PL *L = &lists[i];
    if (locked(L))
      continue;
    load(L);
    int room = (max - n) / (left > 0 ? left : 1);
    room = room < 1 ? 1 : room > LIVE_GENRES ? LIVE_GENRES : room;
    char title[96];
    if (!L->loaded || L->data.ngroups <= 1) { /* no categories (or none known yet): one row of its channels */
      if (!L->loaded || !group_hidden(L, 0))
        make_def(&out[n++], L->id, -1, L->name);
      continue;
    }
    for (int k = 0; k < L->ng && room > 0 && n < max; k++) {
      int g = L->groups[k];
      if (group_hidden(L, g))
        continue;
      room--;
      const char *gn = iptv_group_name(&L->data, g);
      snprintf(title, sizeof title, "%s \xc2\xb7 %s", *gn ? gn : T("Channels"), L->name);
      make_def(&out[n++], L->id, g, title);
    }
  }
  return n;
}
void iptv_catalog(const char *url, int skip, int n, int first, void (*cb)(ItemList *, int, void *), void *ud) {
  looked = 1;
  char id[IPTV_LIST_ID_LEN + 1];
  int gi = -1;
  PL *L = parse_def(url, id, &gi) ? find(id) : NULL;
  if (!L && gi <= FAVORITES_ROW && strcmp(id, "combined"))
    gi = -1;
  if (L && !locked(L))
    load(L);
  if (L && !L->loaded && L->busy) { /* the first read of a new playlist is under way: answered when it ends */
    for (int i = 0; i < MAX_WAITS; i++)
      if (!waits[i].used) {
        waits[i] = (Wait){ .used = 1, .gi = gi, .skip = skip, .n = n, .first = first, .cb = cb, .ud = ud };
        snprintf(waits[i].list, sizeof waits[i].list, "%s", id);
        return;
      }
  }
  answer(L, gi, skip, n, first, cb, ud, 0);
}
cJSON *iptv_meta(const char *id) {
  looked = 1;
  char lid[IPTV_LIST_ID_LEN + 1];
  if (!iptv_id_list(id, lid))
    return NULL;
  PL *L = find(lid);
  if (!L || locked(L) || !load(L))
    return NULL;
  int i = iptv_find(&L->data, id);
  if (i < 0)
    return NULL;
  cJSON *m = cJSON_CreateObject(), *vids = cJSON_CreateArray(), *v = cJSON_CreateObject(), *ss = cJSON_CreateArray(),
        *s = cJSON_CreateObject();
  if (!m || !vids || !v || !ss || !s) {
    cJSON_Delete(m);
    cJSON_Delete(vids);
    cJSON_Delete(v);
    cJSON_Delete(ss);
    cJSON_Delete(s);
    return NULL;
  }
  const IptvList *d = &L->data;
  cJSON_AddStringToObject(m, "id", id);
  cJSON_AddStringToObject(m, "type", "tv");
  Item item;
  fill_item(&item, L, i);
  cJSON_AddStringToObject(m, "name", item.name);
  cJSON_AddStringToObject(m, "poster", iptv_logo(d, i));
  cJSON_AddStringToObject(m, "logo", iptv_logo(d, i));
  cJSON_AddStringToObject(m, "description", item.description);
  cJSON_AddNumberToObject(m, "_iptvRev", metaRev);
  cJSON_AddStringToObject(s, "url", iptv_url(d, i));
  cJSON_AddStringToObject(s, "name", L->name);
  cJSON_AddStringToObject(s, "title", iptv_name(d, i));
  cJSON_AddItemToArray(ss, s);
  cJSON_AddStringToObject(v, "id", id);
  cJSON_AddStringToObject(v, "title", iptv_name(d, i));
  cJSON_AddItemToObject(v, "streams", ss);
  cJSON_AddItemToArray(vids, v);
  cJSON_AddItemToObject(m, "videos", vids);
  return m;
}
unsigned iptv_meta_rev(void) {
  return metaRev;
}
