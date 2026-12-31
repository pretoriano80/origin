#include "core/trackmem.h"
#include "core/subs.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static void cp(char *d, size_t cap, const char *s) {
  snprintf(d, cap, "%s", s ? s : "");
}
static const char *str_at(const cJSON *a, int i) {
  const cJSON *x = cJSON_GetArrayItem(a, i);
  return cJSON_IsString(x) ? x->valuestring : "";
}
/* Replaces one member ("a": audio, "s": subtitle) of the series' entry, which becomes the newest; the oldest series
   goes when there are too many. Takes ownership of value; a NULL value clears the member. The new entry is built before
   the old one is let go: when it cannot be made, the old choices stay as they were */
static void save_member(cJSON *root, const char *key, const char *member, cJSON *value) {
  cJSON *old = cJSON_GetObjectItemCaseSensitive(root, key);
  cJSON *next = cJSON_IsObject(old) ? cJSON_Duplicate(old, 1) : cJSON_CreateObject();
  if (!next) {
    cJSON_Delete(value);
    return;
  }
  cJSON_DeleteItemFromObjectCaseSensitive(next, member);
  if (value && !cJSON_AddItemToObject(next, member, value)) {
    cJSON_Delete(value);
    cJSON_Delete(next);
    return;
  }
  if (!next->child) {
    cJSON_Delete(next); /* nothing left in it: the series is forgotten */
  } else if (!cJSON_AddItemToObject(root, key, next)) {
    cJSON_Delete(next);
    return;
  }
  cJSON_Delete(cJSON_DetachItemViaPointer(root, old)); /* (the new one went in last: it is the newest) */
  while (cJSON_GetArraySize(root) > TM_MAX)
    cJSON_DeleteItemFromArray(root, 0);
}
/* the language as the app's canonical code ("pt-BR" gives "pob"); "" for none or "und" */
static void lang_of(const char *in, char out[8]) {
  out[0] = 0;
  if (!in || !*in || !strcasecmp(in, "und") || !strcasecmp(in, "mis") || !strcasecmp(in, "zxx"))
    return;
  char b[24];
  const char *c = subs_lang_canon(in, b, sizeof b);
  if (c && strlen(c) == 3)
    cp(out, 8, c);
}
/* a text cut to fit cap, never inside a UTF-8 letter (the end of a text cut by the caller is mended too) */
static void clip(char *d, size_t cap, const char *s) {
  cp(d, cap, s);
  size_t n = strlen(d), k = n;
  while (k && ((unsigned char)d[k - 1] & 0xc0) == 0x80)
    k--;
  if (k && (unsigned char)d[k - 1] >= 0xc0) {
    unsigned char c = (unsigned char)d[k - 1];
    size_t need = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
    if (n - (k - 1) < need)
      d[k - 1] = 0;
  }
}
void tm_put_audio(cJSON *root, const char *key, const char *lang, const char *label) {
  if (!cJSON_IsObject(root) || !key || !*key)
    return;
  char lg[8], lb[TM_LABEL_CAP];
  lang_of(lang, lg);
  clip(lb, sizeof lb, label);
  const char *fields[] = { lg, lb };
  int told = *lg || *lb; /* (a track without a language is told by its name, as a subtitle is) */
  cJSON *a = told ? cJSON_CreateStringArray(fields, 2) : NULL;
  if (!told || a)
    save_member(root, key, "a", a);
}
int tm_get_audio(const cJSON *root, const char *key, TmPick *out) {
  const cJSON *e = cJSON_IsObject(root) && key ? cJSON_GetObjectItemCaseSensitive(root, key) : NULL;
  const cJSON *a = e ? cJSON_GetObjectItemCaseSensitive(e, "a") : NULL;
  if (!cJSON_IsArray(a) || (!*str_at(a, 0) && !*str_at(a, 1)))
    return 0;
  memset(out, 0, sizeof *out);
  out->kind = TM_AUDIO;
  cp(out->lang, sizeof out->lang, str_at(a, 0));
  cp(out->label, sizeof out->label, str_at(a, 1));
  return 1;
}
void tm_put_sub(cJSON *root, const char *key, const TmPick *p) {
  if (!cJSON_IsObject(root) || !key || !*key || !p || p->kind < TM_SUB_OFF || p->kind > TM_SUB_ADDON)
    return;
  char lg[8], lb[sizeof p->label], ad[sizeof p->addon];
  lang_of(p->lang, lg);
  clip(lb, sizeof lb, p->label);
  clip(ad, sizeof ad, p->addon);
  cJSON *s = cJSON_CreateArray();
  if (!s)
    return;
  if (!cJSON_AddItemToArray(s, cJSON_CreateNumber(p->kind)) ||
      !cJSON_AddItemToArray(s, cJSON_CreateString(p->kind == TM_SUB_OFF ? "" : lg)) ||
      !cJSON_AddItemToArray(s, cJSON_CreateString(p->kind == TM_SUB_OFF ? "" : lb)) ||
      !cJSON_AddItemToArray(s, cJSON_CreateString(p->kind == TM_SUB_ADDON ? ad : "")) ||
      !cJSON_AddItemToArray(s, cJSON_CreateNumber(p->forced ? 1 : 0))) {
    cJSON_Delete(s);
    return;
  }
  save_member(root, key, "s", s);
}
int tm_get_sub(const cJSON *root, const char *key, TmPick *out) {
  const cJSON *e = cJSON_IsObject(root) && key ? cJSON_GetObjectItemCaseSensitive(root, key) : NULL;
  const cJSON *s = e ? cJSON_GetObjectItemCaseSensitive(e, "s") : NULL;
  if (!cJSON_IsArray(s) || cJSON_GetArraySize(s) < 5)
    return 0;
  const cJSON *kind = cJSON_GetArrayItem(s, 0), *forced = cJSON_GetArrayItem(s, 4);
  if (!cJSON_IsNumber(kind) || kind->valuedouble != kind->valueint || kind->valueint < TM_SUB_OFF ||
      kind->valueint > TM_SUB_ADDON || !cJSON_IsNumber(forced) ||
      (forced->valuedouble != 0 && forced->valuedouble != 1))
    return 0; /* (a damaged entry: the automatic choice, not "Off") */
  memset(out, 0, sizeof *out);
  out->kind = (TmKind)kind->valueint;
  cp(out->lang, sizeof out->lang, str_at(s, 1));
  cp(out->label, sizeof out->label, str_at(s, 2));
  cp(out->addon, sizeof out->addon, str_at(s, 3));
  out->forced = forced->valueint;
  return 1;
}
static void norm(const char *s, char *out, size_t cap) {
  size_t k = 0;
  for (; s && *s && k + 1 < cap; s++)
    if (isalnum((unsigned char)*s) || (unsigned char)*s >= 0x80)
      out[k++] = (char)tolower((unsigned char)*s);
  out[k] = 0;
}
int tm_same_label(const char *a, const char *b) {
  char x[TM_LABEL_CAP], y[sizeof x];
  norm(a, x, sizeof x);
  norm(b, y, sizeof y);
  return x[0] && !strcmp(x, y);
}
int tm_match_score(const TmPick *want, const TmCand *candidate) {
  if (!want || !candidate || want->kind == TM_SUB_OFF)
    return 0;
  char lang[8], chosen[8];
  int file = want->kind != TM_SUB_ADDON; /* a track of a file without a language: the one its name says, if any */
  lang_of(file ? subs_track_lang(candidate->lang, candidate->label) : candidate->lang, lang);
  lang_of(file ? subs_track_lang(want->lang, want->label) : want->lang, chosen);
  int same = tm_same_label(want->label, candidate->label);
  if (chosen[0] ? !subs_lang_match(chosen, lang) : (lang[0] || !same))
    return 0;
  if (want->kind == TM_SUB_EMBEDDED && !!candidate->forced != !!want->forced)
    return 0;
  if (want->kind == TM_SUB_ADDON && (!want->addon[0] || !candidate->addon || strcmp(want->addon, candidate->addon)))
    return 0;
  return 1 + same;
}
int tm_pick(const TmPick *want, const TmCand *c, int n) {
  int best = -1, bestSc = 0;
  for (int i = 0; i < n; i++) {
    int sc = tm_match_score(want, &c[i]);
    if (sc > bestSc) {
      bestSc = sc;
      best = i;
    }
  }
  return best;
}
