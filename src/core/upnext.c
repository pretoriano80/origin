#include "core/upnext.h"
#include "core/json.h"
#include "core/reltime.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

double sb_video_number(const cJSON *v, double none) {
  return js_num(v, "episode", js_num(v, "number", none));
}
int sb_video_is_tba(const cJSON *v) {
  const char *n = js_str(v, "name", js_str(v, "title", "")); /* ("title" is the protocol's own word) */
  while (*n == ' ')
    n++;
  return !strncasecmp(n, "TBA", 3) && (n[3] == 0 || n[3] == ' ');
}
int sb_video_release_at(const cJSON *v, time_t *out) {
  const char *keys[2] = { "released", "firstAired" };
  int found = 0;
  for (int i = 0; i < 2; i++) {
    time_t at;
    if (sb_parse_release(js_str(v, keys[i], NULL), &at) && (!found || at > *out)) {
      *out = at;
      found = 1;
    }
  }
  return found;
}

static int date_alone(time_t at) {
  return at % 86400 == 0;
}
static long day_no(const struct tm *tm) { /* (days between two calendar dates, whatever the clocks do in between) */
  struct tm d = { .tm_year = tm->tm_year, .tm_mon = tm->tm_mon, .tm_mday = tm->tm_mday };
  return (long)(timegm(&d) / 86400);
}
int sb_airs_in(time_t now, time_t at, int *n) {
  struct tm a, b;
  *n = 0;
  if (at <= now)
    return AIRS_NOT;
  if (!date_alone(at) && at - now < 86400) {
    *n = (int)((at - now + 3599) / 3600);
    return AIRS_HOURS;
  }
  localtime_r(&now, &a);
  if (date_alone(at))
    gmtime_r(&at, &b);
  else
    localtime_r(&at, &b);
  long days = day_no(&b) - day_no(&a);
  if (days > AIRS_DAYS_MAX)
    return AIRS_NOT;
  *n = days > 0 ? (int)days : 0;
  return days <= 0 ? AIRS_TODAY : days == 1 ? AIRS_TOMORROW : AIRS_DAYS;
}
time_t sb_airs_change(time_t now, time_t at) {
  if (at <= now)
    return 0;
  if (!date_alone(at) && at - now < 86400)
    return at - (at - now - 1) / 3600 * 3600;
  struct tm tm;
  localtime_r(&now, &tm);
  tm.tm_mday++;
  tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
  tm.tm_isdst = -1;
  time_t next = mktime(&tm), hours = date_alone(at) ? at : at - 86400 + 1;
  if (next <= now) /* (a clock that cannot say) */
    next = now + 3600;
  return next < hours ? next : hours;
}

/* a season or episode number as Stremio's own apps take it: a whole number from 0 */
static int ep_no(const cJSON *n) {
  return cJSON_IsNumber(n) && n->valuedouble >= 0 && n->valuedouble <= UINT_MAX &&
         n->valuedouble == (double)(unsigned)n->valuedouble;
}
typedef struct {
  const char *id;
  double s, e; /* its season (the specials after every other one) and episode */
  time_t at;
  int i, both, dated, series; /* series: some video of the list has both numbers */
} Ord;
static int cmp_id(const void *a, const void *b) {
  const Ord *x = a, *y = b;
  int c = strcmp(x->id, y->id);
  return c ? c : x->i < y->i ? -1 : x->i > y->i;
}
static int cmp_ord(const void *a, const void *b) {
  const Ord *x = a, *y = b;
  if (x->both != y->both)
    return x->both ? -1 : 1;
  if (x->both) {
    if (x->s != y->s)
      return x->s < y->s ? -1 : 1;
    if (x->e != y->e)
      return x->e < y->e ? -1 : 1;
  } else {
    if (x->dated != y->dated)
      return x->dated ? -1 : 1;
    if (x->dated && x->at != y->at)
      return (x->at < y->at) == x->series ? -1 : 1;
  }
  return x->i < y->i ? -1 : x->i > y->i;
}
int *sb_video_order(const cJSON *videos, int *count) {
  int nv = cJSON_GetArraySize(videos), n = 0, series = 0;
  *count = 0;
  Ord *o = malloc(sizeof *o * (size_t)(nv ? nv : 1));
  int *pos = malloc(sizeof *pos * (size_t)(nv ? nv : 1)), *first = malloc(sizeof *first * (size_t)(nv ? nv : 1));
  if (!o || !pos || !first) {
    free(o);
    free(pos);
    free(first);
    return NULL;
  }
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(v, "season"), *e = cJSON_GetObjectItemCaseSensitive(v, "episode");
    Ord *x = &o[n];
    *x = (Ord){ .id = js_str(v, "id", ""), .i = n, .both = ep_no(s) && ep_no(e) };
    if (x->both) {
      x->s = s->valuedouble > 0 ? s->valuedouble : UINT_MAX;
      x->e = e->valuedouble;
      series = 1;
    } else
      x->dated = sb_parse_release(js_str(v, "released", NULL), &x->at);
    n++;
  }
  /* an id listed twice counts once, where it comes first */
  qsort(o, (size_t)n, sizeof *o, cmp_id);
  int nu = 0;
  for (int i = 0; i < n; i++) {
    int same = nu && !strcmp(o[nu - 1].id, o[i].id);
    first[o[i].i] = same ? o[nu - 1].i : o[i].i;
    if (!same)
      o[nu++] = o[i];
  }
  for (int i = 0; i < nu; i++)
    o[i].series = series;
  qsort(o, (size_t)nu, sizeof *o, cmp_ord);
  for (int i = 0; i < nu; i++)
    pos[o[i].i] = i;
  for (int i = 0; i < n; i++)
    pos[i] = pos[first[i]];
  free(o);
  free(first);
  *count = nu;
  return pos;
}
static int b64dec(const char *s, unsigned char *out, int cap) {
  static const char *A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int val = 0, bits = -8, o = 0;
  for (; *s && *s != '='; s++) {
    const char *p = strchr(A, *s);
    if (!p)
      continue;
    val = ((val << 6) | (int)(p - A)) & 0xffff;
    bits += 6;
    if (bits >= 0) {
      if (o < cap)
        out[o++] = (unsigned char)((val >> bits) & 255);
      bits -= 8;
    }
  }
  return o;
}

enum { PH_SETUP, PH_NV, PH_WE, PH_CUR, PH_BEST };
typedef struct {
  char id[64], cur[80];
  unsigned lv, mrev, stamp;
  const cJSON *l, *videos; /* what the cursors point into: used only while these are still the current ones */
  int nv, phase, own;
  int *flags;
  const cJSON *vn, *en; /* the video being read and the entry it is compared with */
  int k, j, mid;
  double cs, ce, bs, be;
  int curDone, haveBest, haveSoon;
  char bestId[80], soonId[80];
  double ss, se; /* the first episode not out yet, and when it airs (0: no date, or no name) */
  time_t airs;
} Scan;

static int spend(long *work, long n) {
  if (*work < n)
    return 0;
  *work -= n;
  return 1;
}
static void rewind_videos(Scan *s) {
  s->vn = s->videos ? s->videos->child : NULL;
  s->en = NULL;
  s->k = s->j = s->mid = 0;
}
/* (at most half of what the caller has for a frame, so the longest list still gets its turn) */
static long setup_cost(int nv) {
  int lg = 0;
  while ((1 << lg) < nv && lg < 24)
    lg++;
  long c = 2L * nv * (lg + 2) + 128;
  return c < 100000 ? c : 100000;
}
#define BITS_MAX 4096 /* bytes: 32768 episodes */
/* the bits of "<anchor video id>:<anchor index+1>:<base64(zlib(bits))>"; how many bytes, 0 when it cannot be read */
static int bits_read(const char *b64, unsigned char bytes[BITS_MAX]) {
  unsigned char comp[BITS_MAX + 64];
  int cn = b64dec(b64, comp, sizeof comp);
  uLongf bn = BITS_MAX;
  return cn > 0 && uncompress(bytes, &bn, comp, (uLong)cn) == Z_OK ? (int)bn : 0;
}
/* the marks of the bitfield, read in one piece. The anchor says where the list it was written for starts in this one */
static int setup_bits(Scan *s, const char *str) {
  const char *b64 = strrchr(str, ':'), *len = b64;
  while (len && len > str && len[-1] != ':')
    len--;
  if (!b64 || len == str)
    return 0;
  size_t an = (size_t)(len - 1 - str);
  unsigned char bytes[BITS_MAX];
  int bn = bits_read(b64 + 1, bytes), nid;
  if (!bn)
    return 0;
  int *pos = sb_video_order(s->videos, &nid);
  if (!pos)
    return -1;
  int ai = -1, k = 0, specials = 0, bare = 0, anchorLate = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, s->videos) {
    const char *id = js_str(v, "id", "");
    const cJSON *se = cJSON_GetObjectItemCaseSensitive(v, "season");
    int nb = !ep_no(se) || !ep_no(cJSON_GetObjectItemCaseSensitive(v, "episode")), sp = !nb && se->valuedouble == 0;
    specials += sp;
    bare += nb;
    if (ai < 0 && !strncmp(id, str, an) && !id[an]) {
      ai = pos[k];
      anchorLate = nb || sp;
    }
    k++;
  }
  if (ai >= 0) {
    long off = strtol(len, NULL, 10) - ai - 1;
    /* this app used to put the videos without numbers and then the specials before the first season instead of after
       the last one: the specials' marks written so are read back (the bits just before the first season's) */
    int regular = nid - specials - bare, old = specials && !anchorLate && off == specials + bare && nid == s->nv;
    for (int i = 0; i < s->nv; i++) {
      long p = pos[i] + off;
      if (old && pos[i] >= regular && pos[i] < regular + specials)
        p = pos[i] - regular + bare;
      if (p >= 0 && p < nid && (p >> 3) < bn && ((bytes[p >> 3] >> (p & 7)) & 1))
        s->flags[i] = 1;
    }
  }
  free(pos);
  return 0;
}
static void b64enc(const unsigned char *in, size_t n, char *out) {
  static const char *A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned)in[i] << 16 | (i + 1 < n ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
    *out++ = A[(v >> 18) & 63];
    *out++ = A[(v >> 12) & 63];
    *out++ = i + 1 < n ? A[(v >> 6) & 63] : '=';
    *out++ = i + 2 < n ? A[v & 63] : '=';
  }
  *out = 0;
}
char *sb_watched_bits(const cJSON *videos, const int *flags) {
  int nid, k = 0, last = 0;
  int *pos = sb_video_order(videos, &nid);
  if (!pos)
    return NULL;
  unsigned char bytes[BITS_MAX] = { 0 }, comp[BITS_MAX + 64];
  const char *anchor = NULL;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    int p = pos[k];
    if (p < BITS_MAX * 8) {
      if (flags[k])
        bytes[p >> 3] |= (unsigned char)(1 << (p & 7));
      if (!anchor ? p == 0 || flags[k] : flags[k] && p > last) {
        anchor = js_str(v, "id", "");
        last = p;
      }
    }
    k++;
  }
  free(pos);
  if (!anchor)
    anchor = "undefined";
  if (nid > BITS_MAX * 8)
    nid = BITS_MAX * 8;
  uLongf cn = sizeof comp;
  if (compress(comp, &cn, bytes, (uLong)(nid + 7) / 8) != Z_OK)
    return NULL;
  size_t cap = strlen(anchor) + 16 + (cn + 2) / 3 * 4 + 1;
  char *out = malloc(cap);
  if (out)
    b64enc(comp, cn, out + snprintf(out, cap, "%s:%d:", anchor, last + 1));
  return out;
}
int sb_watched_bits_count(const char *str) {
  const char *b64 = str ? strrchr(str, ':') : NULL;
  if (!b64)
    return 0;
  unsigned char bytes[BITS_MAX];
  int bn = bits_read(b64 + 1, bytes), n = 0;
  for (int i = 0; i < bn; i++)
    for (unsigned char v = bytes[i]; v; v &= (unsigned char)(v - 1))
      n++;
  return n;
}
double sb_wt_watched_ms(const cJSON *state, int *all) {
  const cJSON *e, *f, *nv = js_arr(state, "nvEps");
  double top = 0;
  int n = 0;
  cJSON_ArrayForEach(e, js_obj(state, "wetrakrOwnership")) {
    double at = 0, aired = 0;
    int plays = 0;
    if (!e->string || strncmp(e->string, "episode:", 8))
      continue;
    cJSON_ArrayForEach(f, e) { /* (once over its few fields: an account has thousands of episodes) */
      if (!f->string)
        continue;
      if (!strcmp(f->string, "at"))
        at = f->valuedouble;
      else if (!strcmp(f->string, "aired"))
        aired = f->valuedouble;
      else if (!strcmp(f->string, "play_ids"))
        plays |= f->child != NULL;
      else if (!strcmp(f->string, "unmapped"))
        plays |= f->valuedouble > 0;
    }
    if (at <= 0)
      at = aired;
    if (!plays || at <= 0)
      continue;
    n++;
    if (at > top)
      top = at;
  }
  /* (watchedEpisodes: noted by their ids, not counted) */
  *all = n > 0 && cJSON_GetArraySize(js_arr(state, "watchedEpisodes")) <= 0 &&
         n >= (nv ? cJSON_GetArraySize(nv) : sb_watched_bits_count(js_str(state, "watched", "")));
  return top;
}
int sb_watched_bits_any(const char *str) {
  return sb_watched_bits_count(str) > 0;
}
/* 1: the flags are complete; 0: out of budget; -1: no memory */
static int map_run(Scan *s, const cJSON *st, long *work) {
  if (s->phase == PH_SETUP) {
    const char *str = js_str(st, "watched", "");
    if (*str && s->nv) {
      if (!spend(work, setup_cost(s->nv)))
        return 0;
      if (setup_bits(s, str) < 0)
        return -1;
    }
    s->phase = PH_NV;
    rewind_videos(s);
  }
  if (s->phase == PH_NV) {
    const cJSON *ne = js_arr(st, "nvEps");
    while (ne && ne->child && s->vn) {
      const cJSON *se = cJSON_GetObjectItemCaseSensitive(s->vn, "season"),
                  *ep = cJSON_GetObjectItemCaseSensitive(s->vn, "episode");
      int has = cJSON_IsNumber(se) && cJSON_IsNumber(ep);
      char key[48] = "";
      if (has)
        snprintf(key, sizeof key, "%d:%d", (int)se->valuedouble, (int)ep->valuedouble);
      if (!s->mid) {
        if (!spend(work, 1))
          return 0;
        s->mid = 1;
        s->en = ne->child;
      }
      for (; has && s->en; s->en = s->en->next) {
        if (!spend(work, 1))
          return 0;
        if (cJSON_IsString(s->en) && !strcmp(s->en->valuestring, key)) {
          s->flags[s->k] = 1;
          break;
        }
      }
      s->vn = s->vn->next;
      s->k++;
      s->mid = 0;
    }
    s->phase = PH_WE;
    rewind_videos(s);
  }
  if (s->phase == PH_WE) {
    const cJSON *we = js_arr(st, "watchedEpisodes");
    while (we && we->child && s->vn) {
      const char *id = js_str(s->vn, "id", "");
      if (!s->mid) {
        if (!spend(work, 1))
          return 0;
        s->mid = 1;
        s->en = we->child;
      }
      for (; s->en; s->en = s->en->next) {
        if (!spend(work, 1))
          return 0;
        if (cJSON_IsString(s->en) && !strcmp(s->en->valuestring, id)) {
          s->flags[s->k] = 1;
          break;
        }
      }
      s->vn = s->vn->next;
      s->k++;
      s->mid = 0;
    }
    s->phase = PH_CUR;
    rewind_videos(s);
  }
  return 1;
}
void sb_watched_map(const cJSON *lit, const cJSON *videos, int *flags) {
  Scan s = { .l = lit, .videos = videos, .nv = cJSON_GetArraySize(videos), .flags = flags };
  for (int i = 0; i < s.nv; i++)
    flags[i] = 0;
  rewind_videos(&s);
  long work = LONG_MAX;
  map_run(&s, js_obj(lit, "state"), &work);
}
/* 1: done; 0: out of budget; -1: no memory */
static int scan_run(Scan *s, long *work, time_t now) {
  const cJSON *st = js_obj(s->l, "state");
  int r = map_run(s, st, work);
  if (r <= 0)
    return r;
  if (s->phase == PH_CUR) {
    double to = js_num(st, "timeOffset", 0), d = js_num(st, "duration", 0);
    while (s->vn) {
      if (!spend(work, 1))
        return 0;
      if (!s->cur[0]) { /* only marked, never played here (a Nuvio account, WeTrakr): on from the last one marked */
        double se = js_num(s->vn, "season", -1), ep = js_num(s->vn, "episode", 0);
        if (s->flags[s->k] && se > 0 && (se > s->cs || (se == s->cs && ep > s->ce))) {
          s->cs = se;
          s->ce = ep;
          s->curDone = 1;
        }
      } else if (!strcmp(js_str(s->vn, "id", ""), s->cur)) {
        s->cs = js_num(s->vn, "season", -1);
        s->ce = sb_video_number(s->vn, 0);
        s->curDone = s->flags[s->k] || (to > 0 && d > 0 && to > d * 0.96);
      }
      s->vn = s->vn->next;
      s->k++;
    }
    s->phase = PH_BEST;
    rewind_videos(s);
  }
  while (s->cs > 0 && s->curDone && s->vn) {
    if (!spend(work, 1))
      return 0;
    const cJSON *v = s->vn;
    double se = js_num(v, "season", -1), ep = sb_video_number(v, 0);
    int seen = s->flags[s->k];
    time_t released;
    s->vn = v->next;
    s->k++;
    if (!js_str(v, "id", "")[0] || seen || se <= 0 || !(se > s->cs || (se == s->cs && ep > s->ce)))
      continue;
    int dated = !sb_video_is_tba(v) && sb_video_release_at(v, &released);
    if (!dated || released > now) {
      if (!s->haveSoon || se < s->ss || (se == s->ss && ep < s->se)) {
        s->haveSoon = 1;
        s->ss = se;
        s->se = ep;
        s->airs = dated ? released : 0;
        snprintf(s->soonId, sizeof s->soonId, "%s", js_str(v, "id", ""));
      }
      continue;
    }
    if (!s->haveBest || se < s->bs || (se == s->bs && ep < s->be)) {
      s->haveBest = 1;
      s->bs = se;
      s->be = ep;
      snprintf(s->bestId, sizeof s->bestId, "%s", js_str(v, "id", ""));
    }
  }
  return 1;
}

#define SCANS 8
static Scan *scans[SCANS];
static unsigned scanStamp;
static void scan_free(int i) {
  if (!scans[i])
    return;
  if (scans[i]->own)
    free(scans[i]->flags);
  free(scans[i]);
  scans[i] = NULL;
}
void sb_next_scan_forget(const char *id) {
  char key[64];
  snprintf(key, sizeof key, "%s", id);
  for (int i = 0; i < SCANS; i++)
    if (scans[i] && !strcmp(scans[i]->id, key))
      scan_free(i);
}
void sb_next_scan_reset(void) {
  for (int i = 0; i < SCANS; i++)
    scan_free(i);
}
int sb_next_scans_open(void) {
  int n = 0;
  for (int i = 0; i < SCANS; i++)
    n += scans[i] != NULL;
  return n;
}
static Scan *scan_new(const cJSON *l, const cJSON *videos, unsigned lv, unsigned mrev, const char *id,
                      const char *cur) {
  Scan *s = calloc(1, sizeof *s);
  if (!s)
    return NULL;
  int nv = cJSON_GetArraySize(videos);
  s->flags = calloc(nv > 0 ? (size_t)nv : 1, sizeof *s->flags);
  if (!s->flags) {
    free(s);
    return NULL;
  }
  s->own = 1;
  snprintf(s->id, sizeof s->id, "%s", id);
  snprintf(s->cur, sizeof s->cur, "%s", cur);
  s->lv = lv;
  s->mrev = mrev;
  s->l = l;
  s->videos = videos;
  s->nv = nv;
  s->cs = -1;
  rewind_videos(s);
  return s;
}
int sb_next_scan_step(const cJSON *l, const cJSON *videos, unsigned lv, unsigned mrev, long *work, time_t now,
                      UpNextPick *pick) {
  *pick = (UpNextPick){ 0 };
  for (int i = 0; i < SCANS; i++)
    if (scans[i] && scans[i]->lv != lv)
      scan_free(i);
  char id[64], cur[80];
  snprintf(id, sizeof id, "%s", js_str(l, "_id", ""));
  snprintf(cur, sizeof cur, "%s", js_str(js_obj(l, "state"), "video_id", ""));
  int at = -1, nv = cJSON_GetArraySize(videos);
  for (int i = 0; i < SCANS; i++)
    if (scans[i] && !strcmp(scans[i]->id, id) && !strcmp(scans[i]->cur, cur)) {
      at = i;
      break;
    }
  if (at >= 0 && (scans[at]->mrev != mrev || scans[at]->videos != videos || scans[at]->l != l || scans[at]->nv != nv)) {
    scan_free(at);
    at = -1;
  }
  if (*work <= 0 || (at < 0 && *work < setup_cost(nv)))
    return 0;
  if (at < 0) {
    for (int i = 0; i < SCANS && at < 0; i++)
      if (!scans[i])
        at = i;
    if (at < 0) {
      at = 0;
      for (int i = 1; i < SCANS; i++)
        if (scans[i]->stamp < scans[at]->stamp)
          at = i;
      scan_free(at);
    }
    scans[at] = scan_new(l, videos, lv, mrev, id, cur);
    if (!scans[at])
      return -1;
  }
  Scan *s = scans[at];
  s->stamp = ++scanStamp;
  int r = scan_run(s, work, now);
  if (r == 1 && s->haveBest) {
    snprintf(pick->next, sizeof pick->next, "%s", s->bestId);
    pick->se = (int)s->bs;
    pick->ep = (int)s->be;
  } else if (r == 1 && s->haveSoon && s->airs) {
    snprintf(pick->soon, sizeof pick->soon, "%s", s->soonId);
    pick->soonSe = (int)s->ss;
    pick->soonEp = (int)s->se;
    pick->airs = s->airs;
  }
  if (r != 0)
    scan_free(at);
  return r;
}
