/* My files (core/localfiles.c), with the store, the server's base and the drives made up */
#include "core/localfiles.c"

static int fails, checks;
#define OK(c)                                            \
  do {                                                   \
    checks++;                                            \
    if (!(c)) {                                          \
      fails++;                                           \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
    }                                                    \
  } while (0)

/* ---- made up ---- */
static cJSON *root;
cJSON *store_node(const char *k) {
  return cJSON_GetObjectItemCaseSensitive(root, k);
}
cJSON *store_branch(const char *k, int arr) {
  cJSON *n = cJSON_GetObjectItemCaseSensitive(root, k);
  (void)arr;
  return n ? n : cJSON_AddObjectToObject(root, k);
}
void store_touch_lazy(void) {}
int hproxy_base(char *o, size_t n) {
  return snprintf(o, n, "http://127.0.0.1:1234") > 0;
}
int plat_random(void *b, int n) {
  FILE *f = fopen("/dev/urandom", "rb");
  int ok = f && fread(b, 1, (size_t)n, f) == (size_t)n;
  if (f)
    fclose(f);
  return ok;
}
void plat_thread_background(int n) {
  (void)n;
}
static char drive[600];
int usb_places(UsbPlace *o, int max) {
  if (max < 2)
    return 0;
  snprintf(o[0].mnt, sizeof o[0].mnt, "%.500s", drive);
  snprintf(o[0].name, sizeof o[0].name, "FILMS");
  snprintf(o[1].mnt, sizeof o[1].mnt, "%.500s/not there", drive);
  snprintf(o[1].name, sizeof o[1].name, "GONE");
  return 2;
}

/* ---- helpers ---- */
static void put(const char *dir, const char *name, const char *what) {
  char p[900];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "wb");
  if (f) {
    fputs(what, f);
    fclose(f);
  }
}
static LfList *wait_list(void) {
  LfList *l = NULL;
  for (int i = 0; i < 2000 && !(l = lf_take()); i++)
    usleep(2000);
  return l;
}
static LfOpen *wait_open(void) {
  LfOpen *o = NULL;
  for (int i = 0; i < 2000 && !(o = lf_opened()); i++)
    usleep(2000);
  return o;
}
typedef struct {
  char b[4096];
  size_t n, stop; /* stop: the other side goes away after so many bytes */
} Got;
static int snd(void *c, const void *p, size_t n) {
  Got *g = c;
  if (g->stop && g->n >= g->stop)
    return 0;
  if (g->n + n < sizeof g->b)
    memcpy(g->b + g->n, p, n);
  g->n += n;
  return 1;
}
static Got ask(const char *method, const char *url, const char *range) {
  Got g;
  memset(&g, 0, sizeof g);
  char r[1200];
  snprintf(r, sizeof r, "%s %s HTTP/1.1\r\nHost: x\r\n%s%s%s\r\n", method,
           strstr(url, "/f/") ? strstr(url, "/f/") : url, range ? "Range: " : "", range ? range : "",
           range ? "\r\n" : "");
  lf_serve(r, snd, &g);
  return g;
}
static const char *body(const Got *g) {
  const char *b = strstr(g->b, "\r\n\r\n");
  return b ? b + 4 : "(none)";
}

int main(int c, char **v) {
  setbuf(stdout, NULL);
  if (c < 2)
    return 2;
  root = cJSON_CreateObject();
  snprintf(drive, sizeof drive, "%s", v[1]);

  /* names */
  OK(lf_is_video("A.MKV") && lf_is_video("a.b.m2ts") && !lf_is_video(".mkv") && !lf_is_video("a.srt") &&
     !lf_is_video("mkv") && !lf_is_video("._a.mkv"));
  OK(lf_name_cmp("E2", "E10") < 0 && lf_name_cmp("a", "B") < 0 && lf_name_cmp("E02", "E2") != 0 &&
     lf_name_cmp("same", "same") == 0 && lf_name_cmp("a", "ab") < 0);
  char lang[24];
  OK(lf_sub_of("Film.mkv", "Film.srt", lang, sizeof lang) && !lang[0]);
  OK(lf_sub_of("Film.mkv", "film.it.srt", lang, sizeof lang) && !strcmp(lang, "it"));
  OK(lf_sub_of("Film.mkv", "Film.ITA.forced.ass", lang, sizeof lang) && !strcmp(lang, "ita"));
  OK(lf_sub_of("Film.mkv", "Film.pt-BR.srt", lang, sizeof lang) && !strcmp(lang, "pt-br"));
  OK(lf_sub_of("Film.mkv", "Film.en.sdh.srt", lang, sizeof lang) && !strcmp(lang, "en"));
  OK(!lf_sub_of("Film.mkv", "Film 2.srt", lang, sizeof lang));
  OK(!lf_sub_of("Film.mkv", "Film2.srt", lang, sizeof lang));
  OK(!lf_sub_of("Film.mkv", "Other.srt", lang, sizeof lang) && !lf_sub_of("Film.mkv", "Film.txt", lang, sizeof lang));
  OK(lf_sub_of("Film.mkv", "Film_[eng].vtt", lang, sizeof lang) && !strcmp(lang, "eng"));

  /* a folder */
  char d[700], p[900];
  snprintf(d, sizeof d, "%s/t", drive);
  mkdir(d, 0755);
  put(d, "Show E10.mkv", "x");
  put(d, "Show E2.mkv", "0123456789");
  put(d, "Show E2.it.srt", "subtitle");
  put(d, "Show E2.srt", "other");
  put(d, "notes.txt", "x");
  put(d, ".hidden.mkv", "x");
  const char *dirs[] = { "zeta", "Alpha", "System Volume Information", "test.app-cache", ".Trash" };
  for (int i = 0; i < 5; i++) {
    snprintf(p, sizeof p, "%s/%s", d, dirs[i]);
    mkdir(p, 0755);
  }
  lf_ask("");
  OK(lf_asking());
  LfList *l = wait_list();
  OK(l && l->n == 1 && !strcmp(l->e[0].name, "FILMS") && l->e[0].dir && l->access == LF_ACCESS_ALL);
  OK(l && lf_join(p, sizeof p, l, 0) && !strcmp(p, drive));
  lf_free(l);
  OK(!lf_asking());
  lf_ask("/nowhere at all");
  lf_ask(d); /* (the newer one's answer, never the older's) */
  l = wait_list();
  OK(l && !strcmp(l->dir, d) && !l->err && l->n == 4);
  if (l && l->n == 4) {
    OK(!strcmp(l->e[0].name, "Alpha") && !strcmp(l->e[1].name, "zeta") && l->e[1].dir);
    OK(!strcmp(l->e[2].name, "Show E2.mkv") && l->e[2].size == 10 && !strcmp(l->e[3].name, "Show E10.mkv"));
    OK(lf_join(p, sizeof p, l, 2) && strstr(p, "/t/Show E2.mkv"));
  }
  lf_free(l);
  lf_ask("/nowhere at all");
  l = wait_list();
  OK(l && l->err == ENOENT && !l->n);
  lf_free(l);
  lf_ask(d);
  lf_cancel();
  usleep(100000);
  OK(!lf_take() && !lf_asking());

  /* a file */
  lf_open(p);
  LfOpen *o = wait_open();
  OK(o && o->ok && !strcmp(o->name, "Show E2") && o->nsubs == 2 && strlen(o->key) == 16);
  if (!o)
    return 1;
  OK(!strncmp(o->url, "http://127.0.0.1:1234/f/", 24) && !strcmp(o->url + strlen(o->url) - 12, "/Show_E2.mkv"));
  Got g = ask("GET", o->url, NULL);
  OK(strstr(g.b, "HTTP/1.1 200") && strstr(g.b, "Content-Length: 10\r\n") && !strcmp(body(&g), "0123456789"));
  OK(strstr(g.b, "video/x-matroska") && strstr(g.b, "Accept-Ranges: bytes"));
  g = ask("GET", o->url, "bytes=3-5");
  OK(strstr(g.b, "206") && strstr(g.b, "Content-Range: bytes 3-5/10\r\n") && !strcmp(body(&g), "345"));
  g = ask("GET", o->url, "bytes=7-");
  OK(strstr(g.b, "bytes 7-9/10") && !strcmp(body(&g), "789"));
  g = ask("GET", o->url, "bytes=-4");
  OK(strstr(g.b, "bytes 6-9/10") && !strcmp(body(&g), "6789"));
  g = ask("GET", o->url, "bytes=5-999");
  OK(strstr(g.b, "bytes 5-9/10") && !strcmp(body(&g), "56789"));
  g = ask("GET", o->url, "bytes=10-");
  OK(strstr(g.b, "416") && strstr(g.b, "bytes */10"));
  g = ask("GET", o->url, "bytes=5-3");
  OK(strstr(g.b, "416"));
  g = ask("HEAD", o->url, NULL);
  OK(strstr(g.b, "200") && strstr(g.b, "Content-Length: 10\r\n") && !*body(&g));
  int it = -1;
  for (int i = 0; i < o->nsubs; i++) {
    g = ask("GET", o->sub[i], NULL);
    OK(!strcmp(body(&g), o->lang[i][0] ? "subtitle" : "other"));
    if (!strcmp(o->lang[i], "it"))
      it = i;
  }
  OK(it >= 0);

  /* only what was chosen */
  g = ask("GET", "/f/00000000000000000000000000000000/Show_E2.mkv", NULL);
  OK(strstr(g.b, "404"));
  g = ask("GET", "/f//etc/passwd", NULL);
  OK(strstr(g.b, "404"));
  g = ask("GET", "/f/../../etc/passwd", NULL);
  OK(strstr(g.b, "404"));
  char cut[700];
  snprintf(cut, sizeof cut, "%s", o->url);
  strstr(cut, "/f/")[10] = 0; /* (the beginning of a real token) */
  g = ask("GET", strcat(cut, "/"), NULL);
  OK(strstr(g.b, "404"));

  /* a big one: it is sent in parts, and stops when the player goes */
  char big[900];
  snprintf(big, sizeof big, "%s/big.mkv", d);
  int fd = open(big, O_CREAT | O_RDWR, 0644);
  OK(fd >= 0 && !ftruncate(fd, 5LL * 1024 * 1024 * 1024)); /* (past 4 GB; a hole, no space) */
  OK(pwrite(fd, "END", 3, 5LL * 1024 * 1024 * 1024 - 3) == 3);
  close(fd);
  lf_open(big);
  LfOpen *b = wait_open();
  OK(b && b->ok && b->size == 5LL * 1024 * 1024 * 1024 && b->nsubs == 0);
  if (b) {
    g = ask("GET", b->url, "bytes=5368709117-");
    OK(strstr(g.b, "bytes 5368709117-5368709119/5368709120") && !strcmp(body(&g), "END"));
    memset(&g, 0, sizeof g);
    g.stop = 600000;
    char r[900];
    snprintf(r, sizeof r, "GET %s HTTP/1.1\r\n\r\n", strstr(b->url, "/f/"));
    lf_serve(r, snd, &g);
    OK(g.n >= 600000 && g.n < 1200000);
  }
  free(b);
  lf_open("/nowhere/at all.mkv");
  b = wait_open();
  OK(b && !b->ok && b->err == ENOENT);
  free(b);

  /* places */
  OK(lf_place(o->key) == 0);
  lf_save_place(o->key, 3, 1000); /* (opened and closed) */
  OK(!store_node(PLACES) || !cJSON_GetArraySize(store_node(PLACES)));
  lf_save_place(o->key, 500.7, 1000);
  OK(lf_place(o->key) == 500);
  lf_ask(d);
  l = wait_list();
  OK(l && l->n == 5 && l->e[3].at == 500 && l->e[3].dur == 1000 && !l->e[3].seen && !l->e[4].at);
  lf_save_place(o->key, 980, 1000); /* the end */
  OK(lf_place(o->key) == 0);
  if (l) {
    lf_read_places(l);
    OK(l->e[3].seen && !l->e[3].at);
  }
  lf_save_place(o->key, 200, 1000); /* seen again */
  if (l) {
    lf_read_places(l);
    OK(!l->e[3].seen && l->e[3].at == 200);
  }
  lf_free(l);
  lf_save_place(o->key, 10, 0); /* (no length: nothing) */
  OK(lf_place(o->key) == 200);
  for (int i = 0; i < 400; i++) {
    char k[24];
    snprintf(k, sizeof k, "%016d", i);
    lf_save_place(k, 100, 1000);
  }
  OK(cJSON_GetArraySize(store_node(PLACES)) == PLACES_MAX);
  char *t = cJSON_PrintUnformatted(root);
  OK(t && !strstr(t, "Show")); /* no file's name is kept */
  cJSON_free(t);
  free(o);
  cJSON_Delete(root);
  printf("%s: %d checks, %d failed\n", fails ? "FAILED" : "PASSED", checks, fails);
  return fails != 0;
}
