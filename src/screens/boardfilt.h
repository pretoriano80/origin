/* The browse filters (Settings > Appearance > Browse layout and Browse filters): the Catalogue, Shows and Movies tabs
   narrowed to a type, one catalogue and a genre. A part of screens/board.c, included there once.
   Type: all, movies or series (the Catalogue only: the other two tabs are one). Catalogue: one of the installed addons'
   that can be asked with nothing chosen, less the ones Settings > Catalogue rows hides, in its order. Genre: the
   options its manifest gives the "genre" property (years, where the addon uses it so); with no catalogue picked, those
   of all of them. Nothing picked: the tab as it is without filters. The choices stand until the app closes, each tab
   its own */
#define FILT_CATS 64
#define FILT_GENRES 256
/* what is picked on each tab: 0 the Catalogue, 1 Shows, 2 Movies. The catalogue and the genre by name, so they stay
   right when the addons change; one that is gone counts as none */
static struct {
  int type; /* 0 all, 1 movies, 2 series */
  char cat[48], genre[48];
} filtPick[3];
/* what can be picked, worked out for one tab at a time (the one on screen, or the one a build is for) */
static struct {
  int tab, made; /* made: the lists below are tab's, for these addons and this language */
  unsigned lang, addons;
  int n, cat; /* the catalogues, and the one picked (0: all; i stands for cats[i - 1]) */
  char title[FILT_CATS + 1][128];
  int ng, genre, years; /* the genres, the one picked (0: any); years: they are all years */
  struct {
    char key[48], text[48]; /* what it is known by whatever its language, and as it shows */
  } g[FILT_GENRES + 1];
  int focus; /* -1 elsewhere, 0 Type, 1 Catalogue, 2 Genre; the panel's: 3 Reset filters, 4 Close */
  int open, pend, scroll; /* the panel; the genre its cursor is on (OK takes it), the first one in view */
  double at;
} filt = { .tab = -1, .focus = -1 };
static VideoCat filtCats[FILT_CATS]; /* (their manifests are the account's: read only while a page is built) */

static int filt_tab(const Board *b) { /* -1: a page without filters */
  return b && b->kind == 1 ? (b->dtype == 3 ? 0 : b->dtype == 1 ? 1 : b->dtype == 2 ? 2 : -1) : -1;
}
/* 0 no filters, 1 the bar above the first row (the Catalogue's), 2 the panel that opens from the left edge */
static int filt_mode(const Board *b) {
  int tab = filt_tab(b);
  if (tab < 0 || form_touch())
    return 0;
  const char *v = store_get("browseFilters", "auto"), *l = store_get("browseLayout", "original");
  if (!strcmp(v, "hide"))
    return 0;
  if (!strcmp(l, "sidebar"))
    return 2;
  return tab == 0 && (!strcmp(v, "show") || strcmp(l, "original"));
}
static int filt_on(const Board *b) { /* something is picked */
  int t = filt_mode(b) ? filt_tab(b) : -1;
  return t >= 0 && ((t == 0 && filtPick[0].type) || filtPick[t].cat[0] || filtPick[t].genre[0]);
}
#define FILT_H 56.0f /* the bar */
#define FILT_GAP 12.0f /* between the bar and the first row under it */
#define FILT_BAND (20.0f + FILT_H + FILT_GAP) /* what the first row gives up under the top bar */
/* the bar sits above the first row, which docks that much lower; focus on a later row docks as always */
static int filt_band(Board *b) {
  return filt_mode(b) == 1 && first_visible_row(b, b->rowIdx - 1, -1) < 0;
}

/* ---- genres ---- */
static char genre_fold(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}
/* A genre goes by one name in each language the add-ons list it in ("Family" from Cinemeta, "Famiglia" from the Italian
   TMDB): the filter shows it once, in the app's language, and every catalogue is asked with the spelling it has itself.
   key: the English name the app's dictionaries translate; names: the spellings known for it, "|" apart (the app
   language's own comes from the dictionary); en, it: what shows when the dictionary has no translation of key. */
static const struct {
  const char *key, *names, *en, *it;
} GENRES[] = {
  { "Action", "Action|Azione|Acción|Ação|Aktion", "Action", NULL },
  { "Adventure", "Adventure|Avventura|Aventura|Aventure|Abenteuer", "Adventure", NULL },
  { "Animation", "Animation|Animazione|Animación|Animação", "Animation", NULL },
  { "Comedy", "Comedy|Commedia|Comedia|Comédie|Komödie|Comédia", "Comedy", NULL },
  { "Crime", "Crime|Crimine|Crimen|Krimi", "Crime", NULL },
  { "Documentary", "Documentary|Documentario|Documental|Documentaire|Dokumentarfilm|Documentário", "Documentary",
    NULL },
  { "Drama", "Drama|Dramma|Drammatico|Drame", "Drama", NULL },
  { "Family", "Family|Famiglia|Familia|Famille|Familie|Família", "Family", NULL },
  { "Fantasy", "Fantasy|Fantasia|Fantasía|Fantastique", "Fantasy", NULL },
  { "History", "History|Storia|Storico|Historia|Histoire|Historie|História", "History", NULL },
  { "Horror", "Horror|Terror|Horreur", "Horror", NULL },
  { "Music", "Music|Musica|Música|Musique|Musik", "Music", NULL },
  { "Musical", "Musical", "Musical", NULL },
  { "Mystery", "Mystery|Mistero|Misterio|Mystère|Mistério", "Mystery", NULL },
  { "Romance", "Romance|Sentimentale|Romantica|Romántica|Romantique|Romântico", "Romance", NULL },
  { "Sci-Fi", "Sci-Fi|Science Fiction|Fantascienza|Ciencia ficción|Science-Fiction|Sciencefiction|Ficção científica",
    "Science Fiction", NULL },
  { "Thriller", "Thriller", "Thriller", NULL },
  { "War", "War|Guerra|Guerre|Krieg", "War", NULL },
  { "Western", "Western|Faroeste", "Western", NULL },
  { "TV Movie", "TV Movie|televisione film|Film TV|Película de TV|Téléfilm|TV-Film|Filme de TV", "TV Movie",
    "Film TV" },
  { "Reality-TV", "Reality-TV|Reality", "Reality", NULL },
  { "Talk-Show", "Talk-Show|Talk Show|Talk", "Talk Show", NULL },
  { "Game-Show", "Game-Show|Game Show|Quiz", "Game Show", NULL },
  { "Kids", "Kids|Children|Bambini|Ragazzi|Niños|Enfants|Kinder|Crianças", "Kids", "Bambini" },
  { "News", "News|Notizie|Noticias|Actualités|Nachrichten|Notícias", "News", NULL },
  { "Biography", "Biography|Biografico|Biografia|Biografía|Biographie", "Biography", NULL },
  { "Sport", "Sport|Sports|Deporte|Deportes|Esporte", "Sport", NULL },
  { "Soap", "Soap|Soap Opera|Telenovela", "Soap", "Soap" },
  { "Film-Noir", "Film-Noir|Noir", "Film-Noir", NULL },
  { "Short", "Short|Cortometraggio|Cortometraje|Court métrage|Kurzfilm", "Short", NULL },
};
static int genre_has_name(const char *names, const char *raw) {
  size_t n = strlen(raw);
  for (const char *p = names; *p;) {
    const char *e = strchr(p, '|');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == n && !strncasecmp(p, raw, n))
      return 1;
    p += l + (e ? 1 : 0);
  }
  return 0;
}
static int genre_group(const char *raw) { /* its entry in GENRES, or -1: a genre only one language has */
  for (size_t i = 0; i < sizeof GENRES / sizeof GENRES[0]; i++)
    if (genre_has_name(GENRES[i].names, raw) || !strcasecmp(raw, T(GENRES[i].key)))
      return (int)i;
  return -1;
}
static int genre_is_year(const char *s) {
  if (!s || strlen(s) != 4)
    return 0;
  for (const char *p = s; *p; p++)
    if (*p < '0' || *p > '9')
      return 0;
  return 1;
}
/* what two spellings of one genre share */
static void genre_key(const char *raw, char *out, size_t cap) {
  int g = genre_is_year(raw) ? -1 : genre_group(raw);
  if (g >= 0) {
    snprintf(out, cap, "%s", GENRES[g].key);
    return;
  }
  size_t i = 0;
  for (; raw[i] && i + 1 < cap; i++)
    out[i] = genre_fold(raw[i]);
  out[i] = 0;
}
/* how it shows: in the app's language (its dictionary, else what the table has for Italian, else English) */
static void genre_display(const char *raw, char *out, size_t cap) {
  int g = genre_is_year(raw) ? -1 : genre_group(raw);
  if (g < 0) {
    snprintf(out, cap, "%s", genre_is_year(raw) ? raw : T(raw));
    return;
  }
  const char *t = T(GENRES[g].key);
  if (strcmp(t, GENRES[g].key))
    snprintf(out, cap, "%s", t);
  else if (GENRES[g].it && !strncmp(i18n_lang(), "it", 2))
    snprintf(out, cap, "%s", GENRES[g].it);
  else
    snprintf(out, cap, "%s", GENRES[g].en);
}
/* a genre as one catalogue spells it ("Action", "Azione"), or NULL when it has no such option: what a request asks with
 */
static const char *genre_option(const cJSON *cat, const char *wantKey) {
  int req = 0;
  const cJSON *opts = NULL, *o;
  char key[48];
  if (!wantKey || !addon_cat_extra(cat, "genre", &req, &opts, NULL) || !opts)
    return NULL;
  cJSON_ArrayForEach(o, opts)
    if (cJSON_IsString(o) && o->valuestring[0]) {
      genre_key(o->valuestring, key, sizeof key);
      if (!strcmp(key, wantKey))
        return o->valuestring;
    }
  return NULL;
}
/* a "genre" property that lists something else (the countries of an airing-today catalogue, Day / Week): not for the
   list of all the genres */
static int genre_not_genres(const cJSON *opts) {
  const cJSON *o;
  int n = 0, other = 0;
  cJSON_ArrayForEach(o, opts) {
    if (!cJSON_IsString(o) || !o->valuestring[0])
      continue;
    const char *v = o->valuestring;
    n++;
    other += (strlen(v) == 2 && v[0] >= 'A' && v[0] <= 'Z' && v[1] >= 'A' && v[1] <= 'Z') || !strcmp(v, "Day") ||
             !strcmp(v, "Week") || !strcmp(v, "None");
  }
  return n > 0 && other == n;
}
static void filt_genre_add(const char *raw) { /* once, whichever language it comes in */
  char key[48];
  genre_key(raw, key, sizeof key);
  for (int i = 1; i <= filt.ng; i++)
    if (!strcmp(filt.g[i].key, key))
      return;
  if (filt.ng >= FILT_GENRES)
    return;
  filt.ng++;
  snprintf(filt.g[filt.ng].key, sizeof filt.g[0].key, "%s", key);
  genre_display(raw, filt.g[filt.ng].text, sizeof filt.g[0].text);
  if (!genre_is_year(raw))
    filt.years = 0;
}
static int filt_genre_cmp(const void *a, const void *b) {
  const char *x = (const char *)a + sizeof filt.g[0].key, *y = (const char *)b + sizeof filt.g[0].key;
  int xy = genre_is_year(x), yy = genre_is_year(y);
  if (xy != yy)
    return xy - yy; /* genres first, years last */
  return xy ? strcmp(y, x) : strcasecmp(x, y); /* years newest first; genres A-Z */
}
/* the genre picked, as a catalogue spells it; NULL: it has none such */
static const char *filt_spelling(const cJSON *cat) {
  return genre_option(cat, filtPick[filt.tab].genre);
}

/* ---- the lists ---- */
static void filt_make(int tab) {
  static const char *const types[3] = { NULL, "movie", "series" };
  filt.tab = tab;
  filt.made = 1;
  filt.lang = i18n_gen();
  filt.addons = store_serial();
  int type = tab == 1 ? 2 : tab == 2 ? 1 : filtPick[0].type;
  filt.n = sb_browse_cats(filtCats, FILT_CATS, types[type]);
  snprintf(filt.title[0], sizeof filt.title[0], "%s", T("All"));
  filt.cat = 0;
  for (int i = 0; i < filt.n; i++) {
    const VideoCat *c = &filtCats[i];
    int dup = 0;
    for (int j = 0; j < filt.n && !dup; j++)
      dup = j != i && !strcasecmp(c->name, filtCats[j].name) && !strcmp(c->def.type, filtCats[j].def.type);
    snprintf(filt.title[i + 1], sizeof filt.title[0], "%s%s%s%s", type ? c->name : c->def.title, dup ? " (" : "",
             dup ? c->addon : "", dup ? ")" : ""); /* (with both types, the row's title says which) */
    char id[48];
    sb_catalog_id(&c->def, id, sizeof id);
    if (!strcmp(id, filtPick[tab].cat))
      filt.cat = i + 1;
  }
  filt.ng = 0;
  filt.years = 1;
  snprintf(filt.g[0].text, sizeof filt.g[0].text, "%s", T("All"));
  filt.g[0].key[0] = 0;
  for (int i = filt.cat ? filt.cat - 1 : 0; i < (filt.cat ? filt.cat : filt.n); i++) {
    int req = 0;
    const cJSON *opts = NULL, *o;
    if (!addon_cat_extra(filtCats[i].cat, "genre", &req, &opts, NULL) || !opts || (!filt.cat && genre_not_genres(opts)))
      continue;
    cJSON_ArrayForEach(o, opts)
      if (cJSON_IsString(o) && o->valuestring[0])
        filt_genre_add(o->valuestring);
  }
  filt.years = filt.years && filt.ng;
  qsort(filt.g + 1, (size_t)filt.ng, sizeof filt.g[0], filt_genre_cmp);
  filt.genre = 0;
  for (int i = 1; i <= filt.ng; i++)
    if (!strcmp(filt.g[i].key, filtPick[tab].genre))
      filt.genre = i;
  if (filt.pend > filt.ng)
    filt.pend = filt.genre;
}
/* the lists are this page's (a background build of another tab may have changed them) */
static void filt_ready(const Board *b) {
  int t = filt_tab(b);
  if (t >= 0 && (!filt.made || filt.tab != t || filt.lang != i18n_gen()))
    filt_make(t);
}
/* the rows of a page with something picked: the catalogue picked, or all the ones that have the genre */
static int filt_defs(const Board *b, CatalogDef *out, int max) {
  int n = 0;
  filt_make(filt_tab(b));
  if ((filtPick[filt.tab].cat[0] && !filt.cat) || (filtPick[filt.tab].genre[0] && !filt.genre)) {
    /* what was picked is gone with its addon: none in its place */
    if (!filt.cat)
      filtPick[filt.tab].cat[0] = 0;
    if (!filt.genre)
      filtPick[filt.tab].genre[0] = 0;
    filt_make(filt.tab);
  }
  for (int i = filt.cat ? filt.cat - 1 : 0; i < (filt.cat ? filt.cat : filt.n) && n < max; i++) {
    const VideoCat *c = &filtCats[i];
    const char *g = filt.genre ? filt_spelling(c->cat) : NULL;
    if (filt.genre && !g)
      continue;
    out[n] = c->def;
    if (g) {
      if (!sb_video_cat_with(c, g, &out[n]))
        continue;
      size_t l = strlen(out[n].title);
      snprintf(out[n].title + l, sizeof out[n].title - l, " · %s", filt.g[filt.genre].text);
    }
    n++;
  }
  return n;
}

/* ---- changing them ---- */
static void load_catalog_rows(Board *b, int disc, int keep);
static void hero_soon(Board *b, int ms);
static void spot_leave(Board *b);
static void filt_changed(Board *b) { /* another set of results: from its first row and card */
  int tab = filt_tab(b), focus = filt.focus;
  b->actionFocus = 0;
  b->built = 1;
  load_catalog_rows(b, 1, 0);
  int at = first_visible_row(b, 0, 1);
  if (tab > 0 && filt_on(b)) {
    if (spotOn(b))
      spot_leave(b);
    for (int i = 0; i < b->n; i++)
      if (b->rows[i].hasDef) {
        at = i;
        break;
      }
  }
  if (at >= 0) {
    Row *r = &b->rows[at];
    b->rowIdx = at;
    r->col = 0;
    tween_set(&r->off, 0);
    tween_set(&r->pos, 0);
    r->popCol = -1;
    memset(&r->nudge, 0, sizeof r->nudge);
  }
  rows_window(b);
  hero_soon(b, 70);
  filt_make(tab);
  filt.focus = focus;
  filt.pend = filt.genre;
  sound_focus();
}
static int filt_enabled(int i) { /* a control with nothing to pick from is off */
  return (i == 0 && filt.tab == 0) || (i == 1 && filt.n > 0) || (i == 2 && filt.ng > 0);
}
static void filt_pick_cat(int i) {
  filtPick[filt.tab].cat[0] = filtPick[filt.tab].genre[0] = 0;
  if (i > 0)
    sb_catalog_id(&filtCats[i - 1].def, filtPick[filt.tab].cat, sizeof filtPick[0].cat);
}
static void filt_pick_genre(int i) {
  snprintf(filtPick[filt.tab].genre, sizeof filtPick[0].genre, "%s", filt.g[i].key);
}
static void filt_step(Board *b, int dir) { /* the focused control's next or previous choice */
  if (!filt_enabled(filt.focus))
    return;
  if (filt.focus == 0) {
    filtPick[0].type = (filtPick[0].type + dir + 3) % 3;
    filt_pick_cat(0);
  } else if (filt.focus == 1)
    filt_pick_cat((filt.cat + dir + filt.n + 1) % (filt.n + 1));
  else
    filt_pick_genre((filt.genre + dir + filt.ng + 1) % (filt.ng + 1));
  filt_changed(b);
}
static void filt_reset(Board *b) {
  filtPick[0].type = filt.tab == 0 ? 0 : filtPick[0].type;
  filt_pick_cat(0);
  filt.scroll = 0;
  filt_changed(b);
  filt.focus = filt.tab == 0 ? 0 : 1;
}
static void filt_leave(void) {
  filt.focus = -1;
  filt.open = 0;
}
static void filt_open(const Board *b) {
  filt_make(filt_tab(b)); /* (the addons may have changed since the page was built) */
  filt.open = 1;
  filt.at = app_now();
  filt.pend = filt.genre;
  filt.scroll = 0;
  filt.focus = filt.tab == 0 ? 0 : filt_enabled(1) ? 1 : 4;
  sound_focus();
}
static void filt_close(void) {
  filt_leave();
  sound_focus();
}

/* ---- the panel: its places, shared by the keys and the drawing ---- */
#define FP_W 430.0f
#define FP_Y (CINE_TOP + 12)
#define FP_CTL_H 84.0f
#define FP_ITEM_H 44.0f
static float fp_genres_y(void) {
  return FP_Y + 92 + (filt_enabled(0) + filt_enabled(1)) * (FP_CTL_H + 14) + 2;
}
static float fp_reset_y(void) {
  return SB_H - 18 - 142;
}
static int fp_visible(void) { /* genres in view */
  int v = (int)((fp_reset_y() - 22 - (fp_genres_y() + 34)) / FP_ITEM_H);
  return v < 1 ? 1 : v;
}
static void fp_move(int dir) {
  if (filt.focus == 2 && filt.pend + dir >= 0 && filt.pend + dir <= filt.ng) {
    filt.pend += dir;
    if (filt.pend < filt.scroll)
      filt.scroll = filt.pend;
    if (filt.pend >= filt.scroll + fp_visible())
      filt.scroll = filt.pend - fp_visible() + 1;
    sound_focus();
    return;
  }
  int i = filt.focus + dir;
  while (i >= 0 && i < 3 && !filt_enabled(i))
    i += dir;
  if (i < 0 || i > 4)
    return;
  filt.focus = i;
  sound_focus();
}
/* the keys while a control has the focus; 1: taken */
static int filt_key(Board *b, int k) {
  int mode = filt_mode(b);
  if (mode == 2 && filt.open) {
    filt_ready(b);
    if (k == K_UP)
      fp_move(-1);
    else if (k == K_DOWN)
      fp_move(1);
    else if (k == K_LEFT && filt.focus == 2) {
      filt.focus = 1; /* out of the list, nothing taken */
      sound_focus();
    } else if ((k == K_LEFT || k == K_OK) && filt.focus < 2)
      filt_step(b, k == K_OK ? 1 : -1);
    else if (k == K_OK && filt.focus == 2) {
      if (filt.pend != filt.genre) {
        filt_pick_genre(filt.pend);
        filt_changed(b);
      }
    } else if (k == K_OK && filt.focus == 3)
      filt_reset(b);
    else if (k == K_RIGHT || k == K_BACK || k == K_OK)
      filt_close();
    return 1;
  }
  if (mode != 1 || filt.focus < 0)
    return 0;
  filt_ready(b);
  if (k == K_LEFT || k == K_RIGHT) { /* (the bar reads left to right in every language) */
    int d = k == K_RIGHT ? 1 : -1, i = filt.focus + d;
    while (i >= 0 && i < 3 && !filt_enabled(i))
      i += d;
    if (i >= 0 && i < 3) {
      filt.focus = i;
      sound_focus();
    }
  } else if (k == K_OK)
    filt_step(b, 1);
  else if (k == K_UP) {
    filt.focus = -1;
    topnav_focus();
  } else if (k == K_DOWN || k == K_BACK)
    filt_close();
  return 1;
}

/* ---- the pointer ---- */
static void filt_hover(int i, int unused) {
  (void)unused;
  Board *b = cur();
  if (!b || !filt_mode(b))
    return;
  topnav_leave();
  b->actionFocus = 0;
  if (filt.focus != i) {
    filt.focus = i;
    sound_focus();
  }
}
static void filt_click(int i, int unused) { /* the next choice of that control */
  (void)unused;
  Board *b = cur();
  if (!b || !filt_mode(b))
    return;
  filt_ready(b);
  topnav_leave();
  filt.focus = i;
  filt_step(b, 1);
}
static void fp_genre_hover(int i, int unused) {
  (void)unused;
  if (i > filt.ng || (filt.focus == 2 && filt.pend == i))
    return;
  filt.pend = i;
  filt.focus = 2;
  sound_focus();
}
static void fp_genre_click(int i, int unused) {
  (void)unused;
  Board *b = cur();
  if (!b || filt_mode(b) != 2 || i > filt.ng)
    return;
  filt.pend = i;
  filt.focus = 2;
  if (i != filt.genre) {
    filt_pick_genre(i);
    filt_changed(b);
  }
}
enum { FP_OPEN, FP_CLOSE, FP_RESET };
static void fp_act(int a, int unused) { /* the edge's handle, a click beside the panel, its two buttons */
  (void)unused;
  Board *b = cur();
  if (!b || filt_mode(b) != 2)
    return;
  if (a == FP_OPEN)
    filt_open(b);
  else if (a == FP_RESET && filt.open)
    filt_reset(b);
  else
    filt_close();
}

/* ---- drawing ---- */
static void filt_text(int i, const char **label, const char **value) {
  static const char *const types[] = { "All", "Movies", "Series" };
  *label = i == 0 ? T("Type") : i == 1 ? T("Catalogue") : filt.years ? T("Year") : T("Genre");
  *value = i == 0             ? T(types[filtPick[0].type])
           : !filt_enabled(i) ? "–"
           : i == 1           ? filt.title[filt.cat]
                              : filt.g[filt.genre].text;
}
/* One quiet, outlined control shared by the horizontal bar and the drawer. The selected state
   is a light neutral surface, like the focus treatment in Origin's existing navigation. */
static void filt_control_draw(int i, float x, float y, float w, float h, int focused, int on, int compact) {
  const char *label, *value;
  filt_text(i, &label, &value);
  float r = compact ? 13.0f : 17.0f;
  /* Match the profile menu's charcoal card and the top navigation's light focus pill.
     Avoid lglass_shell here: its global accent tint can turn the drawer blue/purple. */
  gfx_rrect(x, y, w, h, r,
            focused ? col_alpha(RGB(0xd9, 0xd9, 0xd9), compact ? 0.92f : 0.88f)
                    : RGBA(0x20, 0x20, 0x23, on ? 132 : 76));
  gfx_ring(x, y, w, h, r, focused ? 1.6f : 1.0f, focused ? WHITE_A(210) : WHITE_A(on ? 72 : 32));
  float a = on ? 1.0f : 0.42f;
  uint32_t fg = focused ? RGB(0x14, 0x14, 0x14) : WHITE_A(238);
  float lx = compact ? 16.0f : 18.0f;
  int labelPx = compact ? 14 : 15;
  int valuePx = compact ? 21 : 23;
  text_draw(label, x + lx, y + (compact ? 6.0f : 9.0f), labelPx, 600, col_alpha(fg, 0.66f * a), 0, w - lx * 2,
            ALIGN_LEFT);
  text_draw(value, x + lx, y + (compact ? 27.0f : 36.0f), valuePx, 650, col_alpha(fg, a), 0, w - lx * 2, ALIGN_LEFT);
}
static void filt_bar_draw(Board *b) {
  if (filt_mode(b) != 1)
    return;
  filt_ready(b);
  static const float widths[3] = { 190, 440, 260 };
  float x = 48, y = (lay0(b) ? b->topY.v : ROWS_TOP) - FILT_H - FILT_GAP + (b->combo ? b->hostY.v : 0);
  if (!filt_band(b) && filt.focus < 0)
    return;
  for (int i = 0; i < 3; i++) {
    int on = filt_enabled(i);
    if (on)
      hit_add(x, y, widths[i], FILT_H, filt_hover, filt_click, i, 0);
    filt_control_draw(i, x, y, widths[i], FILT_H, filt.focus == i, on, 1);
    x += widths[i] + 14;
  }
}
static void fp_draw(Board *b) {
  if (filt_mode(b) != 2)
    return;
  if (!filt.open) { /* the handle at the edge */
    float hy = SB_H * 0.5f - 60;
    gfx_rrect(-12, hy, 26, 120, 10, WHITE_A(48));
    hit_act(0, hy - 20, 44, 160, fp_act, FP_OPEN, 0);
    return;
  }
  filt_ready(b);
  float k = ease_apply(EASE_OUT, clampf((float)((app_now() - filt.at) / 0.18), 0, 1));
  float x = -FP_W * (1 - k), y = FP_Y, h = SB_H - y - 18, bx = x + 24, bw = FP_W - 48;
  int settled = k > 0.9f;
  gfx_rrect(0, CINE_TOP, SB_W, SB_H - CINE_TOP, 0, RGBA(0, 0, 0, (int)(46 * k)));
  hit_act(0, CINE_TOP, SB_W, SB_H - CINE_TOP, fp_act, FP_CLOSE, 0);
  gfx_rrect(x, y, FP_W, h, 22, RGBA(0x31, 0x31, 0x34, 236)); /* the profile menu's charcoal */
  gfx_ring(x, y, FP_W, h, 22, 1.2f, WHITE_A(54));
  hit_shield(x, y, FP_W, h);
  text_draw(T("Filters"), bx, y + 24, 28, 650, WHITE_A(238), 0, bw, ALIGN_LEFT);
  float cy = y + 92;
  for (int i = 0; i < 2; i++) {
    if (!filt_enabled(i))
      continue;
    if (settled)
      hit_add(bx, cy, bw, FP_CTL_H, filt_hover, filt_click, i, 0);
    filt_control_draw(i, bx, cy, bw, FP_CTL_H, filt.focus == i, 1, 0);
    cy += FP_CTL_H + 14;
  }
  float gy = fp_genres_y(), ly = gy + 34;
  const char *label, *value;
  filt_text(2, &label, &value);
  text_draw(label, bx + 4, gy, 19, 650, WHITE_A(218), 0, bw - 8, ALIGN_LEFT);
  int vis = fp_visible(), most = filt.ng + 1 - vis;
  if (filt.scroll > most)
    filt.scroll = most;
  if (filt.scroll < 0)
    filt.scroll = 0;
  if (!filt.ng)
    text_draw(value, bx + 8, ly + 4, 19, 500, WHITE_A(125), 0, bw - 16, ALIGN_LEFT);
  for (int i = filt.scroll; filt.ng && i < filt.scroll + vis && i <= filt.ng; i++) {
    float iy = ly + (i - filt.scroll) * FP_ITEM_H;
    int f = filt.focus == 2 && filt.pend == i;
    uint32_t fg = f ? RGB(0x14, 0x14, 0x14) : WHITE_A(222);
    gfx_rrect(bx + 2, iy + 2, bw - 4, FP_ITEM_H - 4, 12, f ? RGBA(0xd9, 0xd9, 0xd9, 230) : WHITE_A(18));
    if (settled)
      hit_add(bx + 2, iy + 2, bw - 4, FP_ITEM_H - 4, fp_genre_hover, fp_genre_click, i, 0);
    text_draw(filt.g[i].text, bx + 16, iy + (FP_ITEM_H - text_line_height(19)) / 2, 19, 600, fg, 0, bw - 64,
              ALIGN_LEFT);
    if (filt.genre == i)
      icon_draw("check", bx + bw - 40, iy + 10, 24, fg);
  }
  for (int i = 0; i < 2; i++) { /* Reset filters, Close */
    float by = fp_reset_y() + i * 66;
    int f = filt.focus == 3 + i;
    if (settled)
      hit_act(bx, by - 8, bw, 52, fp_act, i ? FP_CLOSE : FP_RESET, 0);
    if (f)
      gfx_rrect(bx + 8, by - 7, bw - 16, 48, 16, RGBA(0xd9, 0xd9, 0xd9, 225));
    text_draw(i ? T("Close") : T("Reset Filters"), bx + bw / 2, by, 21, 600, f ? RGB(0x14, 0x14, 0x14) : WHITE_A(190),
              0, bw, ALIGN_CENTER);
  }
}
