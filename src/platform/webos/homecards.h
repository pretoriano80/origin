/* The cards an app gives the TV's application manager for the home screen (setContents), and the link a card comes back
   with. LG's Home and other launchers read every app's cards with getAllContents, and open one by launching its app
   with {"contentTarget": the card's onClick.contentId}. LG does not document these calls. Pure, for tests/homecards */
#ifndef SB_HOMECARDS_H
#define SB_HOMECARDS_H
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HC_ID, HC_LINK, HC_NAME, HC_PIC, HC_WHEN, HC_FILM, HC_UP, HC_WIDE, HC_SE, HC_EP, HC_AT, HC_DUR, HC_FIELDS };

/* list: plat_watch_next's. The payload of setContents (to free), and how many cards it has; NULL without any */
static inline char *homecards_json(const char *list, const char *app, const char *watching, const char *next, int *n) {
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
    cJSON_AddStringToObject(c, "category", atoi(f[HC_UP]) ? next : watching);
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

/* Which cards come first, as a launcher may show only the first ones (Glasshouse: 12): six titles that were begun, six
   next episodes, then the others of each. up[i]: title i is a next episode; order: n places */
#define HOMECARDS_FIRST 6
static inline void homecards_order(const unsigned char *up, int n, int *order) {
  int k = 0;
  for (int late = 0; late < 2; late++)
    for (int kind = 0; kind < 2; kind++)
      for (int i = 0, seen = 0; i < n; i++) {
        if (!!up[i] != kind)
          continue;
        if ((seen++ >= HOMECARDS_FIRST) == late)
          order[k++] = i;
      }
}
#endif
