/* Nuvio's Watch Together: the data and the rules (partysync.h). */
#include "core/utf8fit.h"
#include "core/partysync.h"
#include "core/json.h"
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* ---- the code ---- */
void party_code_normalize(const char *in, char out[PARTY_CODE_LENGTH + 1]) {
  int n = 0;
  for (const char *p = in ? in : ""; *p && n < PARTY_CODE_LENGTH; p++) {
    char c = (char)toupper((unsigned char)*p);
    if (c && strchr(PARTY_CODE_ALPHABET, c))
      out[n++] = c;
  }
  out[n] = 0;
}
int party_code_valid(const char *in) {
  int n = 0;
  for (const char *p = in ? in : ""; *p; p++) {
    char c = (char)toupper((unsigned char)*p);
    if (c && strchr(PARTY_CODE_ALPHABET, c))
      n++;
    else if (*p != ' ' && *p != '-')
      return 0;
  }
  return n == PARTY_CODE_LENGTH;
}
void party_code_format(const char *code, char out[PARTY_CODE_LENGTH + 2]) {
  char c[PARTY_CODE_LENGTH + 1];
  party_code_normalize(code, c);
  if (strlen(c) == PARTY_CODE_LENGTH)
    snprintf(out, PARTY_CODE_LENGTH + 2, "%.3s %s", c, c + 3);
  else
    snprintf(out, PARTY_CODE_LENGTH + 2, "%s", c);
}
int party_code_from_invite(const char *text, char out[PARTY_CODE_LENGTH + 1]) {
  out[0] = 0;
  if (!text)
    return 0;
  const char *at = strstr(text, "/party/");
  char tmp[64];
  size_t n;
  if (at) { /* a link: the code is what follows, up to the end of the address */
    at += 7;
    n = strcspn(at, "?#/ \t\r\n");
  } else {
    at = text;
    n = strlen(text);
  }
  if (n >= sizeof tmp)
    return 0;
  memcpy(tmp, at, n);
  tmp[n] = 0;
  if (!party_code_valid(tmp))
    return 0;
  party_code_normalize(tmp, out);
  return 1;
}

/* ---- the media ---- */
void party_key_of(const char *metaType, const char *metaId, int season, int episode, char out[PARTY_KEY]) {
  char t[32];
  size_t i = 0;
  for (; metaType && metaType[i] && i + 1 < sizeof t; i++)
    t[i] = (char)tolower((unsigned char)metaType[i]);
  t[i] = 0;
  char s[16] = "", e[16] = "";
  if (season >= 0)
    snprintf(s, sizeof s, "%d", season);
  if (episode >= 0)
    snprintf(e, sizeof e, "%d", episode);
  snprintf(out, PARTY_KEY, "%s|%s|%s|%s", t, metaId ? metaId : "", s, e);
}
int party_video_id(const PartyMedia *m, char *out, size_t cap) {
  int series = !strcmp(m->metaType, "series");
  if ((!series && strcmp(m->metaType, "movie")) || !m->metaId[0])
    return 0;
  const char *allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.:";
  if (m->metaId[strspn(m->metaId, allowed)] || m->videoId[strspn(m->videoId, allowed)])
    return 0;
  int n;
  if (m->videoId[0] || !series)
    n = snprintf(out, cap, "%s", m->videoId[0] ? m->videoId : m->metaId);
  else if (m->season >= 0 && m->episode >= 0)
    n = snprintf(out, cap, "%s:%d:%d", m->metaId, m->season, m->episode);
  else
    return 0;
  return n > 0 && (size_t)n < cap;
}
void party_media_key(const PartyMedia *m, char out[PARTY_KEY]) {
  party_key_of(m->metaType, m->metaId, m->season, m->episode, out);
}

static const cJSON *item(const cJSON *o, const char *k) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
  return v && !cJSON_IsNull(v) ? v : NULL;
}
static void copy_str(char *dst, size_t cap, const cJSON *o, const char *k) {
  utf8_fit(dst, cap, js_str(o, k, ""));
}
/* a number another member or the server sent: finite and whole-number safe (up to 2^53), or not there at all, so no
   conversion below is ever out of range */
static int has_num(const cJSON *o, const char *k, double *out) {
  const cJSON *v = item(o, k);
  if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble) || fabs(v->valuedouble) > 9007199254740992.0)
    return 0;
  *out = v->valuedouble;
  return 1;
}
static int opt_int(const cJSON *o, const char *k) {
  double v;
  return has_num(o, k, &v) && v >= 0 && v <= INT_MAX ? (int)v : -1;
}
int party_media_parse(const cJSON *j, PartyMedia *m) {
  memset(m, 0, sizeof *m);
  m->season = m->episode = -1;
  m->source.fileIdx = -1;
  m->source.videoSize = -1;
  if (!cJSON_IsObject(j))
    return 0;
  copy_str(m->type, sizeof m->type, j, "type");
  copy_str(m->metaId, sizeof m->metaId, j, "meta_id");
  copy_str(m->metaType, sizeof m->metaType, j, "meta_type");
  copy_str(m->videoId, sizeof m->videoId, j, "video_id");
  m->season = opt_int(j, "season");
  m->episode = opt_int(j, "episode");
  copy_str(m->title, sizeof m->title, j, "title");
  copy_str(m->episodeTitle, sizeof m->episodeTitle, j, "episode_title");
  copy_str(m->description, sizeof m->description, j, "description");
  copy_str(m->poster, sizeof m->poster, j, "poster");
  copy_str(m->background, sizeof m->background, j, "background");
  copy_str(m->logo, sizeof m->logo, j, "logo");
  const cJSON *src = item(j, "source");
  if (cJSON_IsObject(src)) {
    m->hasSource = 1;
    PartySource *s = &m->source;
    copy_str(s->infoHash, sizeof s->infoHash, src, "info_hash");
    s->fileIdx = opt_int(src, "file_idx");
    copy_str(s->filename, sizeof s->filename, src, "filename");
    double vs;
    s->videoSize = has_num(src, "video_size", &vs) && vs >= 0 ? (long long)vs : -1;
    copy_str(s->bingeGroup, sizeof s->bingeGroup, src, "binge_group");
    copy_str(s->name, sizeof s->name, src, "name");
  }
  return m->metaId[0] && m->metaType[0] && m->type[0];
}
static void add_str(cJSON *o, const char *k, const char *v, int always) {
  if (v && (*v || always))
    cJSON_AddStringToObject(o, k, v);
}
cJSON *party_media_json(const PartyMedia *m) {
  cJSON *o = cJSON_CreateObject();
  if (!o)
    return NULL;
  cJSON_AddStringToObject(o, "type", m->type);
  cJSON_AddStringToObject(o, "meta_id", m->metaId);
  cJSON_AddStringToObject(o, "meta_type", m->metaType);
  add_str(o, "video_id", m->videoId, 0);
  if (m->season >= 0)
    cJSON_AddNumberToObject(o, "season", m->season);
  if (m->episode >= 0)
    cJSON_AddNumberToObject(o, "episode", m->episode);
  cJSON_AddStringToObject(o, "title", m->title); /* (Nuvio's client always sends it, "" included) */
  add_str(o, "episode_title", m->episodeTitle, 0);
  add_str(o, "description", m->description, 0);
  add_str(o, "poster", m->poster, 0);
  add_str(o, "background", m->background, 0);
  add_str(o, "logo", m->logo, 0);
  if (m->hasSource) {
    cJSON *s = cJSON_AddObjectToObject(o, "source");
    const PartySource *p = &m->source;
    add_str(s, "info_hash", p->infoHash, 0);
    if (p->fileIdx >= 0)
      cJSON_AddNumberToObject(s, "file_idx", p->fileIdx);
    add_str(s, "filename", p->filename, 0);
    if (p->videoSize >= 0)
      cJSON_AddNumberToObject(s, "video_size", (double)p->videoSize);
    add_str(s, "binge_group", p->bingeGroup, 0);
    add_str(s, "name", p->name, 0);
  }
  return o;
}

/* ---- playback and presence ---- */
int party_playback_parse(const cJSON *j, PartyPlayback *p) {
  memset(p, 0, sizeof *p);
  p->rate = 1.0f;
  double seq, pos, at = 0, rate;
  const cJSON *paused = item(j, "paused");
  if (!cJSON_IsObject(j) || !has_num(j, "seq", &seq) || !has_num(j, "position_ms", &pos) || !cJSON_IsBool(paused))
    return 0;
  p->seq = (long long)seq;
  p->positionMs = (long long)pos;
  p->paused = cJSON_IsTrue(paused);
  if (has_num(j, "at", &at))
    p->at = (long long)at;
  else
    return 0;
  if (has_num(j, "rate", &rate) && rate > 0) /* (within the speeds this side sends: no stray one reaches the player) */
    p->rate = rate < 0.25 ? 0.25f : rate > 4 ? 4.0f : (float)rate;
  copy_str(p->memberId, sizeof p->memberId, j, "member_id");
  const cJSON *k = item(j, "media_key");
  if (cJSON_IsString(k) && k->valuestring) {
    p->hasMediaKey = 1;
    snprintf(p->mediaKey, sizeof p->mediaKey, "%s", k->valuestring);
  }
  p->waiting = js_bool(j, "waiting", 0);
  return 1;
}
cJSON *party_playback_json(const PartyPlayback *p) {
  cJSON *o = cJSON_CreateObject();
  if (!o)
    return NULL;
  cJSON_AddNumberToObject(o, "seq", (double)p->seq);
  add_str(o, "member_id", p->memberId, 0);
  cJSON_AddBoolToObject(o, "paused", p->paused);
  cJSON_AddNumberToObject(o, "position_ms", (double)p->positionMs);
  cJSON_AddNumberToObject(o, "rate", (double)p->rate);
  cJSON_AddNumberToObject(o, "at", (double)p->at);
  if (p->hasMediaKey)
    cJSON_AddStringToObject(o, "media_key", p->mediaKey);
  cJSON_AddBoolToObject(o, "waiting", p->waiting);
  return o;
}
static const char *const STATUS_NAME[] = { "browsing", "loading", "buffering", "ready", "behind" };
int party_presence_parse(const cJSON *j, PartyPresence *p) {
  memset(p, 0, sizeof *p);
  p->behindMs = -1;
  if (!cJSON_IsObject(j))
    return 0;
  copy_str(p->memberId, sizeof p->memberId, j, "member_id");
  const char *st = js_str(j, "status", "browsing");
  for (int i = 0; i < 5; i++)
    if (!strcmp(st, STATUS_NAME[i]))
      p->status = i;
  const cJSON *k = item(j, "media_key");
  if (cJSON_IsString(k) && k->valuestring) {
    p->hasMediaKey = 1;
    snprintf(p->mediaKey, sizeof p->mediaKey, "%s", k->valuestring);
  }
  double b;
  if (has_num(j, "behind_ms", &b))
    p->behindMs = (long long)b;
  return p->memberId[0] != 0;
}
cJSON *party_presence_json(const PartyPresence *p) {
  cJSON *o = cJSON_CreateObject();
  if (!o)
    return NULL;
  cJSON_AddStringToObject(o, "member_id", p->memberId);
  cJSON_AddStringToObject(o, "status", STATUS_NAME[p->status >= 0 && p->status < 5 ? p->status : 0]);
  if (p->hasMediaKey)
    cJSON_AddStringToObject(o, "media_key", p->mediaKey);
  if (p->behindMs >= 0)
    cJSON_AddNumberToObject(o, "behind_ms", (double)p->behindMs);
  return o;
}

/* ---- the snapshot ---- */
static void member_parse(const cJSON *j, PartyMember *m) {
  memset(m, 0, sizeof *m);
  copy_str(m->id, sizeof m->id, j, "id");
  copy_str(m->name, sizeof m->name, j, "display_name");
  const char *c = js_str(j, "avatar_color", "");
  if (strlen(c) == 7 && c[0] == '#') {
    int ok = 1;
    for (int i = 1; i < 7; i++)
      ok &= isxdigit((unsigned char)c[i]) != 0;
    if (ok)
      snprintf(m->color, sizeof m->color, "%s", c);
  }
}
int party_snapshot_parse(const char *body, size_t n, PartySnapshot *s) {
  memset(s, 0, sizeof *s);
  s->serverTimeMs = -1;
  s->maxMembers = 3;
  cJSON *j = body && n ? cJSON_ParseWithLength(body, n) : NULL;
  if (!cJSON_IsObject(j)) {
    cJSON_Delete(j);
    return 0;
  }
  copy_str(s->error, sizeof s->error, j, "error");
  copy_str(s->memberId, sizeof s->memberId, j, "member_id");
  double t;
  if (has_num(j, "server_time_ms", &t))
    s->serverTimeMs = (long long)t;
  const cJSON *party = item(j, "party");
  if (cJSON_IsObject(party)) {
    copy_str(s->id, sizeof s->id, party, "id");
    copy_str(s->code, sizeof s->code, party, "code");
    copy_str(s->hostMemberId, sizeof s->hostMemberId, party, "host_member_id");
    s->hostOnly = js_bool(party, "host_only", 0);
    double mm;
    if (has_num(party, "max_members", &mm) && mm >= 1 && mm <= INT_MAX)
      s->maxMembers = (int)mm;
    s->hasParty = party_media_parse(item(party, "media"), &s->media) && s->id[0];
    const cJSON *pb = item(party, "playback");
    s->hasPlayback = pb && party_playback_parse(pb, &s->playback);
  }
  const cJSON *members = item(j, "members"), *m;
  if (cJSON_IsArray(members))
    cJSON_ArrayForEach(m, members) {
      if (s->nMembers >= PARTY_MAX_MEMBERS)
        break;
      member_parse(m, &s->members[s->nMembers]);
      if (s->members[s->nMembers].id[0])
        s->nMembers++;
    }
  cJSON_Delete(j);
  return 1;
}
int party_preview_parse(const char *body, size_t n, PartyPreview *p) {
  memset(p, 0, sizeof *p);
  cJSON *j = body && n ? cJSON_ParseWithLength(body, n) : NULL;
  if (!cJSON_IsObject(j)) {
    cJSON_Delete(j);
    return 0;
  }
  copy_str(p->error, sizeof p->error, j, "error");
  p->hasMedia = party_media_parse(item(j, "media"), &p->media);
  PartyMember host;
  member_parse(item(j, "host"), &host);
  snprintf(p->hostName, sizeof p->hostName, "%s", host.name);
  int members = opt_int(j, "members"), maxMembers = opt_int(j, "max_members");
  p->members = members < 0 ? 0 : members;
  p->maxMembers = maxMembers < 0 ? 0 : maxMembers;
  cJSON_Delete(j);
  return 1;
}

/* ---- the rules ---- */
long long party_expected_ms(const PartyPlayback *p, long long nowMs, long long durationMs) {
  long long pos;
  if (p->paused)
    pos = p->positionMs;
  else {
    long long elapsed = nowMs - p->at;
    if (elapsed < 0)
      elapsed = 0;
    pos = p->positionMs + (long long)((double)elapsed * (double)p->rate);
  }
  if (pos < 0)
    pos = 0;
  return durationMs > 0 && pos > durationMs ? durationMs : pos;
}
int party_is_newer(const PartyPlayback *c, const PartyPlayback *cur) {
  if (!cur)
    return 1;
  if (c->seq != cur->seq)
    return c->seq > cur->seq;
  return strcmp(c->memberId, cur->memberId) > 0;
}
int party_correction(long long localMs, long long expectedMs, const PartyPlayback *p, int nudging, double *value) {
  long long drift = localMs - expectedMs, dist = drift < 0 ? -drift : drift;
  if (p->paused) {
    if (dist > PARTY_PAUSED_TOLERANCE_MS) {
      *value = (double)expectedMs;
      return PC_SEEK;
    }
    return PC_INSYNC;
  }
  long long threshold = nudging ? PARTY_NUDGE_STOP_MS : PARTY_NUDGE_START_MS;
  if (dist > PARTY_SEEK_THRESHOLD_MS) {
    *value = (double)expectedMs;
    return PC_SEEK;
  }
  if (dist > threshold) {
    *value = (double)p->rate * (drift > 0 ? 1.0 - PARTY_NUDGE_FACTOR : 1.0 + PARTY_NUDGE_FACTOR);
    return PC_NUDGE;
  }
  return PC_INSYNC;
}
int party_action_of(const PartyPlayback *prev, const PartyPlayback *next) {
  if (!prev || prev->waiting || next->waiting)
    return PN_NONE;
  if (prev->hasMediaKey != next->hasMediaKey || (prev->hasMediaKey && strcmp(prev->mediaKey, next->mediaKey)))
    return PN_NONE;
  if (prev->paused != next->paused)
    return next->paused ? PN_PAUSED : PN_RESUMED;
  if (fabsf(prev->rate - next->rate) > 0.01f)
    return PN_SPEED;
  long long d = next->positionMs - party_expected_ms(prev, next->at, 0);
  if ((d < 0 ? -d : d) > PARTY_SEEK_NOTICE_MS)
    return PN_SEEKED;
  return PN_NONE;
}
int party_own_seek(long long targetMs, long long partyMs, int behind) {
  if (targetMs < partyMs - PARTY_REJOIN_GAP_MS)
    return OS_BEHIND;
  return behind ? OS_CATCH_UP : OS_BLOCKED;
}
int party_should_rejoin(long long gapMs, int playing) {
  return playing && gapMs <= PARTY_REJOIN_GAP_MS;
}
long long party_reported_gap_ms(long long gapMs) {
  if (gapMs < 0)
    gapMs = 0;
  long long r = (gapMs + PARTY_BEHIND_STEP_MS / 2) / PARTY_BEHIND_STEP_MS * PARTY_BEHIND_STEP_MS;
  return r < PARTY_BEHIND_STEP_MS ? PARTY_BEHIND_STEP_MS : r;
}

static int online(const PartyView *v, const char *id) {
  if (!strcmp(id, v->self))
    return 1;
  for (int i = 0; i < v->nPresence; i++)
    if (!strcmp(v->presence[i].memberId, id))
      return 1;
  return 0;
}
const char *party_coordinator(const PartyView *v) {
  if (v->host[0] && online(v, v->host))
    return v->host;
  if (v->hostOnly)
    return v->host;
  for (int i = 0; i < v->nMembers; i++)
    if (online(v, v->members[i].id))
      return v->members[i].id;
  return v->self;
}
int party_waiting_ids(const PartyView *v, const char *const *ignored, int nIgnored, const char **out, int cap) {
  int n = 0;
  for (int i = 0; i < v->nPresence && n < cap; i++) {
    const PartyPresence *p = &v->presence[i];
    if (!p->hasMediaKey || strcmp(p->mediaKey, v->mediaKey))
      continue;
    if (p->status != PM_LOADING && p->status != PM_BUFFERING)
      continue;
    int skip = 0;
    for (int k = 0; k < nIgnored; k++)
      skip |= !strcmp(ignored[k], p->memberId);
    if (!skip)
      out[n++] = p->memberId;
  }
  return n;
}

/* ---- the host's stream ---- */
static void trim_copy(const char *s, char *out, size_t cap) {
  while (*s && isspace((unsigned char)*s))
    s++;
  size_t n = strlen(s);
  while (n && isspace((unsigned char)s[n - 1]))
    n--;
  if (n >= cap)
    n = cap - 1;
  memcpy(out, s, n);
  out[n] = 0;
}
int party_source_matches(const PartySource *src, const char *infoHash, int fileIdx, const char *filename) {
  char hash[48], sh[48];
  trim_copy(src->infoHash, hash, sizeof hash);
  trim_copy(infoHash ? infoHash : "", sh, sizeof sh);
  if (hash[0] && sh[0]) {
    if (strcasecmp(hash, sh))
      return 0;
    return src->fileIdx < 0 || fileIdx < 0 || src->fileIdx == fileIdx;
  }
  char f[256], sf[256];
  trim_copy(src->filename, f, sizeof f);
  trim_copy(filename ? filename : "", sf, sizeof sf);
  return f[0] && sf[0] && !strcasecmp(f, sf);
}
int party_url_shareable(const char *url) {
  const char *p;
  if (!strncasecmp(url, "https://", 8))
    p = url + 8;
  else if (!strncasecmp(url, "http://", 7))
    p = url + 7;
  else
    return 0;
  size_t n = strcspn(p, "/?#");
  char host[256];
  if (!n || n >= sizeof host)
    return 0;
  memcpy(host, p, n);
  host[n] = 0;
  if (strchr(host, '@') || host[0] == '[') /* (credentials, or an IPv6 literal: not a public stream's address) */
    return 0;
  char *colon = strchr(host, ':');
  if (colon)
    *colon = 0;
  for (char *c = host; *c; c++)
    *c = (char)tolower((unsigned char)*c);
  size_t hl = strlen(host);
  if (!hl || !strcmp(host, "localhost") || !strcmp(host, "0.0.0.0") || !strncmp(host, "127.", 4) ||
      !strncmp(host, "10.", 3) || !strncmp(host, "192.168.", 8) || !strncmp(host, "169.254.", 8) ||
      (hl > 6 && !strcmp(host + hl - 6, ".local")) || (hl > 9 && !strcmp(host + hl - 9, ".internal")))
    return 0;
  int a, b;
  if (sscanf(host, "172.%d.%d", &a, &b) == 2 && a >= 16 && a <= 31)
    return 0;
  return 1;
}
