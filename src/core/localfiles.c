#include "core/localfiles.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *const VIDEO[] = { "mkv", "mp4", "m4v",  "mov", "webm", "avi", "ts",  "m2ts",
                                     "mts", "mpg", "mpeg", "wmv", "flv",  "3gp", "ogv", "vob" };
static const char *const SUB[] = { "srt", "ass", "ssa", "vtt" };
static const char *ending(const char *name) {
  const char *d = strrchr(name, '.');
  return d && d != name ? d + 1 : "";
}
static int one_of(const char *e, const char *const *l, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (!strcasecmp(e, l[i]))
      return 1;
  return 0;
}
int lf_is_video(const char *name) {
  return name[0] != '.' && one_of(ending(name), VIDEO, sizeof VIDEO / sizeof *VIDEO);
}
int lf_is_sub(const char *name) {
  return name[0] != '.' && one_of(ending(name), SUB, sizeof SUB / sizeof *SUB);
}
int lf_sub_of(const char *video, const char *sub, char *lang, size_t cap) {
  if (cap)
    lang[0] = 0;
  const char *ve = strrchr(video, '.'), *se = strrchr(sub, '.');
  size_t vl = ve ? (size_t)(ve - video) : strlen(video);
  if (!vl || !se || !lf_is_sub(sub) || (size_t)(se - sub) < vl || strncasecmp(video, sub, vl))
    return 0;
  const char *p = sub + vl;
  if (p != se && !strchr("._- [(", *p))
    return 0; /* ("Film 2.srt" is not "Film.mkv"'s, "Film 2" a longer name; "Film2.srt" neither) */
  if (p != se && *p == ' ' && isdigit((unsigned char)p[1]))
    return 0;
  while (p < se) {
    p += strspn(p, "._ [](),");
    size_t l = strcspn(p, "._ [](),");
    if (p >= se)
      break;
    if (p + l > se)
      l = (size_t)(se - p);
    while (l && *p == '-')
      p++, l--;
    size_t a = strcspn(p, "-");
    int region = l == 5 && a == 2 && isalpha((unsigned char)p[3]) && isalpha((unsigned char)p[4]);
    int letters = l == 2 || l == 3 || region;
    for (size_t i = 0; letters && i < l; i++)
      letters = isalpha((unsigned char)p[i]) || (region && i == 2);
    /* (words of two or three letters that subtitle files have and that are no language) */
    static const char *const NOT[] = { "sdh", "cc", "hi", "dv", "hdr", "web", "dl", "hd", "uhd", "fel", "mel", "nf" };
    char w[8] = "";
    if (letters)
      snprintf(w, sizeof w, "%.*s", (int)l, p);
    if (letters && !one_of(w, NOT, sizeof NOT / sizeof *NOT)) {
      for (size_t i = 0; w[i]; i++)
        w[i] = (char)tolower((unsigned char)w[i]);
      snprintf(lang, cap, "%s", w);
    }
    p += l;
  }
  return 1;
}
int lf_name_cmp(const char *a, const char *b) {
  const char *a0 = a, *b0 = b;
  while (*a && *b) {
    if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
      while (*a == '0' && isdigit((unsigned char)a[1]))
        a++;
      while (*b == '0' && isdigit((unsigned char)b[1]))
        b++;
      size_t la = strspn(a, "0123456789"), lb = strspn(b, "0123456789");
      int c = la != lb ? (la < lb ? -1 : 1) : strncmp(a, b, la);
      if (c)
        return c;
      a += la;
      b += lb;
      continue;
    }
    int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
    if (ca != cb)
      return ca < cb ? -1 : 1;
    a++;
    b++;
  }
  return *a ? 1 : *b ? -1 : strcmp(a0, b0);
}

#if SB_HAS_FILES
#include "cJSON.h"
#include "core/hproxy.h"
#include "core/json.h"
#include "core/store.h"
#include "core/usb.h"
#include "platform/plat.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- the place reached: { key: [at, duration, when, seen] } ------------------------------------ */
#define PLACES "filesPlaces"
#define PLACES_MAX 300
static void key_of(const char *name, long long size, char out[24]) { /* (the same file on another drive, or moved) */
  unsigned long long h = 1469598103934665603ULL;
  for (const unsigned char *p = (const unsigned char *)name; *p; p++)
    h = (h ^ *p) * 1099511628211ULL;
  for (int i = 0; i < 8; i++)
    h = (h ^ (unsigned char)(size >> (8 * i))) * 1099511628211ULL;
  snprintf(out, 24, "%016llx", h);
}
static double num_at(const cJSON *a, int i) {
  const cJSON *v = cJSON_GetArrayItem(a, i);
  return cJSON_IsNumber(v) ? v->valuedouble : 0;
}
static int place_of(const char *key, double *at, double *dur) { /* 1: seen to the end */
  const cJSON *a = js_arr(store_node(PLACES), key);
  *at = num_at(a, 0);
  *dur = num_at(a, 1);
  return num_at(a, 3) > 0;
}
double lf_place(const char *key) {
  double at, dur;
  place_of(key, &at, &dur);
  return at > 5 && (dur <= 0 || at < dur - 30) ? at : 0;
}
void lf_save_place(const char *key, double at, double dur) {
  if (!key[0] || dur <= 0 || at < 0)
    return;
  double was, wasDur;
  int seen = place_of(key, &was, &wasDur);
  int end = at >= dur - 30 || at >= dur * 0.95;
  if (at <= 5 && !end && !seen && was <= 0)
    return; /* (opened and closed: not begun) */
  cJSON *all = store_branch(PLACES, 0);
  if (!all)
    return;
  double v[4] = { end ? 0 : (double)(long)at, (double)(long)dur, (double)time(NULL), end || (seen && at <= 5) };
  cJSON *a = cJSON_CreateDoubleArray(v, 4);
  if (!a)
    return;
  cJSON_DeleteItemFromObjectCaseSensitive(all, key);
  cJSON_AddItemToObject(all, key, a);
  while (cJSON_GetArraySize(all) > PLACES_MAX) { /* the one played longest ago goes */
    cJSON *it, *old = NULL;
    cJSON_ArrayForEach(it, all)
      if (!old || num_at(it, 2) < num_at(old, 2))
        old = it;
    cJSON_Delete(cJSON_DetachItemViaPointer(all, old));
  }
  store_touch_lazy();
}

/* ---- the worker -------------------------------------------------------------------------------- */
typedef struct {
  unsigned gen;
  int open; /* lf_open's, else lf_ask's */
  char path[LF_PATH];
} Job;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static LfList *doneL;
static LfOpen *doneO;
static unsigned genL, genO; /* under mu: the newest request of each kind */
static int asking; /* main thread */

static int add(LfList *l, int *cap, const char *name, const char *path, int dir, long long size, long long mtime) {
  if (l->n == *cap) {
    int c = *cap ? *cap * 2 : 64;
    LfEntry *e = realloc(l->e, (size_t)c * sizeof *e);
    if (!e)
      return 0;
    l->e = e;
    *cap = c;
  }
  LfEntry *e = &l->e[l->n];
  memset(e, 0, sizeof *e);
  e->name = strdup(name);
  e->path = path ? strdup(path) : NULL;
  if (!e->name || (path && !e->path)) {
    free(e->name);
    free(e->path);
    return 0;
  }
  e->dir = dir;
  e->size = size;
  e->mtime = mtime;
  l->n++;
  return 1;
}
static int by_name(const void *a, const void *b) { /* folders first */
  const LfEntry *x = a, *y = b;
  return x->dir != y->dir ? y->dir - x->dir : lf_name_cmp(x->name, y->name);
}
#if !defined(__ANDROID__)
static int readable(const char *p) {
  DIR *d = opendir(p);
  if (d)
    closedir(d);
  return d != NULL;
}
#endif
static void places(LfList *l, int *cap) {
  l->access = LF_ACCESS_ALL;
#if defined(__ANDROID__)
  char *s = plat_files_places(&l->access); /* "<path>\t<name>\n" each */
  for (char *p = s; p && *p;) {
    char *nl = strchr(p, '\n'), *tab;
    if (nl)
      *nl = 0;
    if ((tab = strchr(p, '\t'))) {
      *tab = 0;
      add(l, cap, tab + 1, p, 1, 0, 0);
    }
    p = nl ? nl + 1 : NULL;
  }
  free(s);
#else
  const char *dev = getenv("SB_FILES_DIR");
  if (dev && *dev)
    add(l, cap, strrchr(dev, '/') ? strrchr(dev, '/') + 1 : dev, dev, 1, 0, 0);
  UsbPlace *u = calloc(USB_PLACES, sizeof *u);
  int n = u ? usb_places(u, USB_PLACES) : 0;
  for (int i = 0; i < n; i++)
    if (readable(u[i].mnt))
      add(l, cap, u[i].name, u[i].mnt, 1, 0, 0);
  free(u);
#if SB_WEBOS
  if (readable("/media/internal"))
    add(l, cap, "", "/media/internal", 1, 0, 0); /* ("": the TV's own storage, named by the page) */
#endif
#endif
}
static void list(LfList *l, int *cap) {
  DIR *d = opendir(l->dir);
  if (!d) {
    l->err = errno ? errno : EIO;
    return;
  }
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.' || !strcmp(e->d_name, "System Volume Information") || !strcmp(e->d_name, "$RECYCLE.BIN") ||
        !strcmp(e->d_name, "lost+found") || !strcmp(e->d_name, SB_APP_ID "-cache"))
      continue;
    int video = lf_is_video(e->d_name);
#ifdef DT_REG
    if (e->d_type == DT_REG && !video)
      continue; /* (nothing to ask the drive about) */
#endif
    char p[LF_PATH];
    if (snprintf(p, sizeof p, "%s/%s", l->dir, e->d_name) >= (int)sizeof p)
      continue;
    struct stat st;
    if (stat(p, &st))
      continue;
    int dir = S_ISDIR(st.st_mode);
    if (!dir && (!S_ISREG(st.st_mode) || !video))
      continue;
    if (l->n >= LF_MAX) {
      l->cut = 1;
      break;
    }
    if (!add(l, cap, e->d_name, NULL, dir, dir ? 0 : (long long)st.st_size, (long long)st.st_mtime))
      break;
  }
  closedir(d);
  if (l->n > 1)
    qsort(l->e, (size_t)l->n, sizeof *l->e, by_name);
}

/* ---- what may be asked of the server: the file chosen last, its subtitles, and the one before ---- */
#define NSLOT 40
static struct {
  char token[33], path[LF_PATH];
} slot[NSLOT]; /* under mu */
static int slotAt;
static int serve_as(const char *path, const char *name, char *out, size_t cap) {
  unsigned char r[16];
  char base[64], tok[33];
  if (!plat_random(r, sizeof r) || !hproxy_base(base, sizeof base))
    return 0;
  for (int i = 0; i < 16; i++)
    snprintf(tok + 2 * i, 3, "%02x", r[i]);
  size_t n = (size_t)snprintf(out, cap, "%s/f/%s/", base, tok);
  /* the name goes at the end, as the players and the subtitle reader tell the kind of file from it */
  const char *e = ending(name);
  for (const char *p = name; *p && n + 4 + strlen(e) + 2 < cap && p - name < 120; p++)
    if (isalnum((unsigned char)*p) || strchr("-_", *p) ||
        (*p == '.' && p + 1 != e)) /* (no "%": some decode it twice) */
      out[n++] = *p;
    else if (p + 1 == e)
      break;
    else
      out[n++] = '_';
  snprintf(out + n, cap - n, ".%s", e);
  pthread_mutex_lock(&mu);
  snprintf(slot[slotAt].token, sizeof slot[slotAt].token, "%s", tok);
  snprintf(slot[slotAt].path, sizeof slot[slotAt].path, "%s", path);
  slotAt = (slotAt + 1) % NSLOT;
  pthread_mutex_unlock(&mu);
  return 1;
}
static void open_file(LfOpen *o) {
  const char *name = strrchr(o->path, '/');
  name = name ? name + 1 : o->path;
  int fd = open(o->path, O_RDONLY | O_CLOEXEC); /* (opened, not only looked at: the system may refuse it) */
  struct stat st;
  if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
    o->err = errno ? errno : EIO;
    if (fd >= 0)
      close(fd);
    return;
  }
  close(fd);
  o->size = (long long)st.st_size;
  key_of(name, o->size, o->key);
  const char *e = ending(name);
  snprintf(o->name, sizeof o->name, "%.*s", *e ? (int)(e - 1 - name) : (int)strlen(name), name);
  if (!serve_as(o->path, name, o->url, sizeof o->url)) {
    o->err = EIO;
    return;
  }
  o->ok = 1;
  char dir[LF_PATH];
  snprintf(dir, sizeof dir, "%.*s", (int)(name - o->path), o->path);
  DIR *d = opendir(dir);
  struct dirent *de;
  while (d && o->nsubs < LF_SUBS && (de = readdir(d))) {
    char p[LF_PATH];
    if (lf_sub_of(name, de->d_name, o->lang[o->nsubs], sizeof o->lang[0]) &&
        snprintf(p, sizeof p, "%s%s", dir, de->d_name) < (int)sizeof p &&
        serve_as(p, de->d_name, o->sub[o->nsubs], sizeof o->sub[0]))
      o->nsubs++;
  }
  if (d)
    closedir(d);
}
static void *work(void *a) {
  Job *j = a;
  plat_thread_background(5);
  if (j->open) {
    LfOpen *o = calloc(1, sizeof *o), *old = NULL;
    if (o) {
      snprintf(o->path, sizeof o->path, "%s", j->path);
      open_file(o);
    }
    pthread_mutex_lock(&mu);
    if (j->gen == genO)
      old = doneO, doneO = o;
    else
      old = o;
    pthread_mutex_unlock(&mu);
    free(old);
  } else {
    LfList *l = calloc(1, sizeof *l), *old = NULL;
    int cap = 0;
    if (l) {
      snprintf(l->dir, sizeof l->dir, "%s", j->path);
      if (l->dir[0])
        list(l, &cap);
      else
        places(l, &cap);
    }
    pthread_mutex_lock(&mu);
    if (j->gen == genL)
      old = doneL, doneL = l;
    else
      old = l;
    pthread_mutex_unlock(&mu);
    lf_free(old);
  }
  free(j);
  return NULL;
}
static int start(int open, const char *path) {
  Job *j = calloc(1, sizeof *j);
  if (!j)
    return 0;
  j->open = open;
  snprintf(j->path, sizeof j->path, "%s", path);
  LfList *l = NULL;
  LfOpen *o = NULL;
  pthread_mutex_lock(&mu); /* (an older one's answer not taken yet is not this one's either) */
  if (open)
    j->gen = ++genO, o = doneO, doneO = NULL;
  else
    j->gen = ++genL, l = doneL, doneL = NULL;
  pthread_mutex_unlock(&mu);
  lf_free(l);
  free(o);
  pthread_t t;
  if (pthread_create(&t, NULL, work, j)) {
    free(j);
    return 0;
  }
  pthread_detach(t);
  return 1;
}
void lf_ask(const char *dir) {
  asking = start(0, dir);
}
void lf_cancel(void) {
  pthread_mutex_lock(&mu);
  genL++;
  LfList *l = doneL;
  doneL = NULL;
  pthread_mutex_unlock(&mu);
  lf_free(l);
  asking = 0;
}
int lf_asking(void) {
  return asking;
}
void lf_read_places(LfList *l) { /* (the saved places are the main thread's to read) */
  int any = store_node(PLACES) != NULL;
  for (int i = 0; l->dir[0] && i < l->n && any; i++) {
    LfEntry *e = &l->e[i];
    char k[24];
    if (e->dir)
      continue;
    key_of(e->name, e->size, k);
    e->seen = place_of(k, &e->at, &e->dur);
  }
}
LfList *lf_take(void) {
  pthread_mutex_lock(&mu);
  LfList *l = doneL;
  doneL = NULL;
  pthread_mutex_unlock(&mu);
  if (!l)
    return NULL;
  asking = 0;
  lf_read_places(l);
  return l;
}
void lf_free(LfList *l) {
  if (!l)
    return;
  for (int i = 0; i < l->n; i++) {
    free(l->e[i].name);
    free(l->e[i].path);
  }
  free(l->e);
  free(l);
}
int lf_join(char *out, size_t cap, const LfList *l, int i) {
  const LfEntry *e = &l->e[i];
  int n = e->path ? snprintf(out, cap, "%s", e->path)
                  : snprintf(out, cap, "%s%s%s", l->dir, l->dir[strlen(l->dir) - 1] == '/' ? "" : "/", e->name);
  return n > 0 && (size_t)n < cap;
}
void lf_open(const char *path) {
  start(1, path);
}
LfOpen *lf_opened(void) {
  pthread_mutex_lock(&mu);
  LfOpen *o = doneO;
  doneO = NULL;
  pthread_mutex_unlock(&mu);
  return o;
}

/* ---- the server -------------------------------------------------------------------------------- */
static const char *mime(const char *name) {
  const char *e = ending(name);
  return !strcasecmp(e, "mkv")                                                     ? "video/x-matroska"
         : !strcasecmp(e, "webm")                                                  ? "video/webm"
         : !strcasecmp(e, "ts") || !strcasecmp(e, "m2ts") || !strcasecmp(e, "mts") ? "video/mp2t"
         : !strcasecmp(e, "mp4") || !strcasecmp(e, "m4v")                          ? "video/mp4"
         : !strcasecmp(e, "mov")                                                   ? "video/quicktime"
         : lf_is_sub(name)                                                         ? "text/plain"
                                                                                   : "application/octet-stream";
}
static void short_answer(int (*snd)(void *, const void *, size_t), void *ctx, const char *status, const char *more) {
  char h[256];
  int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\n%sContent-Length: 0\r\nConnection: close\r\n\r\n", status, more);
  snd(ctx, h, (size_t)k);
}
void lf_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx) {
  char method[8] = "", tok[33] = "", path[LF_PATH] = "";
  if (sscanf(req, "%7s /f/%32[0-9a-f]/", method, tok) == 2) {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < NSLOT; i++)
      if (strlen(tok) == 32 && !strcmp(slot[i].token, tok))
        snprintf(path, sizeof path, "%s", slot[i].path);
    pthread_mutex_unlock(&mu);
  }
  int fd = path[0] ? open(path, O_RDONLY | O_CLOEXEC) : -1;
  struct stat st;
  if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) {
    short_answer(snd, ctx, "404 Not Found", "");
    if (fd >= 0)
      close(fd);
    return;
  }
  long long total = (long long)st.st_size, a = 0, b = total - 1;
  int ranged = 0;
  const char *rg = strcasestr(req, "\r\nrange:");
  if (rg) {
    rg += 8;
    rg += strspn(rg, " \t");
    if (!strncasecmp(rg, "bytes=", 6)) {
      rg += 6;
      char *e;
      if (*rg == '-' && isdigit((unsigned char)rg[1])) { /* the last N bytes */
        long long n = strtoll(rg + 1, NULL, 10);
        a = n <= 0 ? total : total > n ? total - n : 0;
        ranged = 1;
      } else if (isdigit((unsigned char)*rg)) {
        a = strtoll(rg, &e, 10);
        if (*e == '-' && isdigit((unsigned char)e[1])) {
          long long y = strtoll(e + 1, NULL, 10);
          if (y < b)
            b = y;
        }
        ranged = 1;
      }
    }
  }
  if (ranged && (a > b || a >= total)) {
    char cr[64];
    snprintf(cr, sizeof cr, "Content-Range: bytes */%lld\r\n", total);
    short_answer(snd, ctx, "416 Range Not Satisfiable", cr);
    close(fd);
    return;
  }
  char h[512], cr[100] = "";
  if (ranged)
    snprintf(cr, sizeof cr, "Content-Range: bytes %lld-%lld/%lld\r\n", a, b, total);
  int k = snprintf(h, sizeof h,
                   "HTTP/1.1 %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\nContent-Length: %lld\r\n%s"
                   "Connection: close\r\n\r\n",
                   ranged ? "206 Partial Content" : "200 OK", mime(path), b - a + 1, cr);
  enum { PART = 256 * 1024 };
  char *buf = NULL;
  if (snd(ctx, h, (size_t)k) && strcmp(method, "HEAD") && (buf = malloc(PART))) {
    while (a <= b) {
      size_t want = b - a + 1 < PART ? (size_t)(b - a + 1) : PART;
      ssize_t n = pread(fd, buf, want, (off_t)a);
      if (n < 0 && errno == EINTR)
        continue;
      if (n <= 0) {
        fprintf(stderr, "[files] the file could not be read on: %s\n", n ? strerror(errno) : "it is shorter now");
        break; /* (the drive was pulled out: the connection ends short, and the player says so) */
      }
      if (!snd(ctx, buf, (size_t)n))
        break;
      a += n;
    }
  }
  free(buf);
  close(fd);
}
#endif
