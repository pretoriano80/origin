/* The cards an app gives the TV's application manager for the home screen (setContents), and the link a card comes back
   with. LG's Home and other launchers read every app's cards with getAllContents, and open one by launching its app
   with {"contentTarget": the card's onClick.contentId}. LG does not document these calls. Pure, for tests/homecards */
#ifndef SB_HOMECARDS_H
#define SB_HOMECARDS_H
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  HC_ID,
  HC_LINK,
  HC_NAME,
  HC_PIC,
  HC_WHEN,
  HC_FILM,
  HC_UP,
  HC_WIDE,
  HC_SE,
  HC_EP,
  HC_AT,
  HC_DUR,
  HC_ROW,
  HC_FIELDS
};

/* list: plat_watch_next's. The payload of setContents (to free), and how many cards it has; NULL without any */
static inline char *homecards_json(const char *list, const char *app, int *n) {
  char lp[200];
  *n = 0;
  cJSON *root = cJSON_CreateObject(), *all = cJSON_CreateArray(), *head = cJSON_CreateObject();
  snprintf(lp, sizeof lp, "%s_default", app);
  cJSON_AddStringToObject(root, "launchPointId", lp);
  cJSON_AddItemToObject(root, "contents", all);
  cJSON_AddStringToObject(head, "type", "title"); /* (each app's list opens with one, empty) */
  cJSON_AddStringToObject(head, "titleText", "");
  cJSON_AddItemToArray(all, head);
  char *copy = strdup(list), *line = copy;
  while (line && *line) {
    char *f[HC_FIELDS] = { 0 }, *end = strchr(line, '\n'), *p = line;
    if (end)
      *end = 0;
    int k = 0;
    for (; p && k < HC_FIELDS; k++) {
      f[k] = p;
      p = strchr(p, '\t');
      if (p)
        *p++ = 0;
    }
    line = end ? end + 1 : NULL;
    if (k < HC_FIELDS || !*f[HC_LINK] || !*f[HC_NAME])
      continue;
    char title[400];
    int se = atoi(f[HC_SE]), ep = atoi(f[HC_EP]);
    if (ep > 0 && se > 0)
      snprintf(title, sizeof title, "%s · S%d E%d", f[HC_NAME], se, ep);
    else if (ep > 0)
      snprintf(title, sizeof title, "%s · E%d", f[HC_NAME], ep);
    else
      snprintf(title, sizeof title, "%s", f[HC_NAME]);
    cJSON *c = cJSON_CreateObject(), *click = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "type", "content");
    cJSON_AddStringToObject(c, "contentId", f[HC_ID]);
    cJSON_AddStringToObject(c, "titleText", title);
    cJSON_AddStringToObject(c, "category", f[HC_ROW]);
    if (*f[HC_PIC]) {
      int wide = atoi(f[HC_WIDE]);
      cJSON *img = cJSON_CreateObject();
      cJSON_AddStringToObject(img, "url", f[HC_PIC]);
      cJSON_AddNumberToObject(img, "width", wide ? 480 : 270);
      cJSON_AddNumberToObject(img, "height", wide ? 270 : 405);
      cJSON_AddItemToObject(c, "image", img);
    }
    cJSON_AddStringToObject(click, "targetAppId", app);
    cJSON_AddStringToObject(click, "contentId", f[HC_LINK]);
    cJSON_AddStringToObject(click, "launchParam", "");
    cJSON_AddItemToObject(c, "onClick", click);
    cJSON_AddItemToArray(all, c);
    ++*n;
  }
  free(copy);
  char *out = *n ? cJSON_PrintUnformatted(root) : NULL;
  cJSON_Delete(root);
  return out;
}

static inline const char *homecards_find(const cJSON *o, int depth) {
  const cJSON *c;
  cJSON_ArrayForEach(c, o) {
    if (cJSON_IsString(c) && c->string && !strcmp(c->string, "contentTarget"))
      return c->valuestring;
    const char *in = cJSON_IsObject(c) && depth < 4 ? homecards_find(c, depth + 1) : NULL;
    if (in)
      return in;
  }
  return NULL;
}
/* The title's link in the text a launch came with. 1: there is one of ours (what it names is checked by app_link_tick)
 */
static inline int homecards_target(const char *json, char *out, size_t cap) {
  out[0] = 0;
  if (!json || !strstr(json, "contentTarget"))
    return 0;
  cJSON *j = cJSON_Parse(json);
  const char *t = j ? homecards_find(j, 0) : NULL;
  if (t && strlen(t) < cap && (!strncmp(t, "origin://", 9) || !strncmp(t, "stremio:///detail/", 18)))
    snprintf(out, cap, "%s", t);
  cJSON_Delete(j);
  return out[0] != 0;
}

/* a text as one word of a shell's command line (to free) */
static inline char *homecards_quote(const char *s) {
  size_t n = 3;
  for (const char *p = s; *p; p++)
    n += *p == '\'' ? 4 : 1;
  char *out = malloc(n), *q = out;
  if (!out)
    return NULL;
  *q++ = '\'';
  for (; *s; s++) {
    if (*s == '\'') {
      memcpy(q, "'\\''", 4);
      q += 4;
    } else
      *q++ = *s;
  }
  *q++ = '\'';
  *q = 0;
  return out;
}

/* How the rows share the room for cards: one each in turn while they have titles, so a short row leaves its places to
   the others. The shares for less room are the beginning of the ones for more */
static inline void homecards_share(const int *have, int rows, int room, int *take) {
  for (int i = 0; i < rows; i++)
    take[i] = 0;
  for (int gave = 1; gave && room > 0;) {
    gave = 0;
    for (int i = 0; i < rows && room > 0; i++)
      if (take[i] < have[i]) {
        take[i]++;
        room--;
        gave = 1;
      }
  }
}

/* "id,id,...": whether id is among them; and out: the list with it added at the end, or taken out. 0: no room */
static inline int homecards_has(const char *list, const char *id) {
  size_t n = strlen(id);
  for (const char *p = list; n && (p = strstr(p, id)) != NULL; p += n)
    if ((p == list || p[-1] == ',') && (p[n] == ',' || !p[n]))
      return 1;
  return 0;
}
static inline int homecards_with(const char *list, const char *id, int on, char *out, size_t cap) {
  size_t n = 0;
  out[0] = 0;
  for (const char *p = list; *p;) {
    size_t l = strcspn(p, ",");
    if (l && !(l == strlen(id) && !strncmp(p, id, l))) {
      if (n + l + 2 > cap)
        return 0;
      n += (size_t)snprintf(out + n, cap - n, "%s%.*s", n ? "," : "", (int)l, p);
    }
    p += l + (p[l] == ',');
  }
  if (on) {
    if (n + strlen(id) + 2 > cap)
      return 0;
    snprintf(out + n, cap - n, "%s%s", n ? "," : "", id);
  }
  return 1;
}
#endif
