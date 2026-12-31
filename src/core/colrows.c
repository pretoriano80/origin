#include "core/colrows.h"
#include "core/colstore.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/saved_collections.h"
#include "core/store.h"
#include <stdio.h>
#include <string.h>

static void take(int at, const char *kind, const char *key, const char *title, const cJSON *saved,
                 const Collection *col, ColRow *out, int *n, int max) {
  if (*n >= max)
    return;
  ColRow c = { .saved = saved, .col = col };
  char k[160];
  snprintf(k, sizeof k, "%s:%s", kind, key);
  homerow_id(k, c.id);
  snprintf(c.title, sizeof c.title, "%s", title);
  c.hidden = sb_home_row_hidden(at, c.id);
  c.place = sb_home_row_place(at, c.id);
  int i = (*n)++;
  for (; i > 0 && c.place < out[i - 1].place; i--)
    out[i] = out[i - 1];
  out[i] = c;
}
int colrows(int at, ColRow *out, int max) {
  int n = 0;
  const cJSON *l;
  if (at == ROWS_HOME && strcmp(store_get("homeCollections", "false"), "true"))
    return 0;
  cJSON_ArrayForEach(l, saved_collections()) {
    const char *nm = saved_collection_name(l);
    if (cJSON_GetArraySize(js_arr(l, "items")) > 0)
      take(at, "list", nm, nm, l, NULL, out, &n, max);
  }
  const ColSet *s = colstore();
  for (int pin = 1; pin >= 0; pin--)
    for (int i = 0; i < s->n; i++) {
      const Collection *c = &s->c[i];
      if (!c->pinTop == !pin && c->nfolders)
        take(at, "col", c->id[0] ? c->id : c->title, c->title, NULL, c, out, &n, max);
    }
  return n;
}
void colrows_check(int at) {
  static ColRow one;
  if (!strcmp(sb_home_addon(at), HOME_NO_ADDON) && !colrows(at, &one, 1))
    sb_home_addon_set(at, "");
}
int colrow_before(const ColRow *c, int place) {
  return place < 0 || c->place < place;
}
void colrow_home(const ColRow *c, HomeRow *out) {
  memset(out, 0, sizeof *out); /* (Settings compares whole lists) */
  snprintf(out->title, sizeof out->title, "%s", c->title);
  snprintf(out->addon, sizeof out->addon, "%s", T("Collections"));
  snprintf(out->addonId, sizeof out->addonId, "%s", COLROWS_ADDON);
  snprintf(out->id, sizeof out->id, "%s", c->id);
  out->hidden = c->hidden;
}
int colrows_order(int at, HomeRow *out, int max) {
  static ColRow c[COLROWS_MAX]; /* (the main thread only) */
  static HomeRow cat[COLROWS_MAX];
  int nc = colrows(at, c, COLROWS_MAX), k = sb_home_order(at, cat, max < COLROWS_MAX ? max : COLROWS_MAX), n = 0, i = 0;
  for (int j = 0; j <= k; j++) {
    int place = j < k ? sb_home_row_place(at, cat[j].id) : -1;
    for (; i < nc && n < max && colrow_before(&c[i], place); i++)
      if (!c[i].hidden)
        colrow_home(&c[i], &out[n++]);
    if (j < k && n < max)
      out[n++] = cat[j];
  }
  return n;
}
