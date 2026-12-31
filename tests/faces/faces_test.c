/* Whose photo a name of the cast gets (see run.sh). */
#include "screens/faces.c"

/* ---- what stands in ---- */
static struct {
  char key[200], val[800];
} disk[64];
static int diskN;
unsigned char *cache_read(const char *k, long age, size_t *len) {
  (void)age;
  for (int i = 0; i < diskN; i++)
    if (!strcmp(disk[i].key, k)) {
      *len = strlen(disk[i].val);
      return (unsigned char *)strdup(disk[i].val);
    }
  return NULL;
}
void cache_write(const char *k, const unsigned char *d, size_t n) {
  int i = 0;
  while (i < diskN && strcmp(disk[i].key, k))
    i++;
  if (i == diskN)
    diskN++;
  snprintf(disk[i].key, sizeof disk[i].key, "%s", k);
  snprintf(disk[i].val, sizeof disk[i].val, "%.*s", (int)n, (const char *)d);
}
static double now;
double app_now(void) {
  return now;
}
cJSON *net_json(const unsigned char *b) {
  return cJSON_Parse((const char *)b);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
static struct {
  char u[3300];
  NetCb cb;
  void *ud;
} q[64];
static int qn, away; /* away: no network */
unsigned net_get(const char *url, NetCb cb, void *ud) {
  snprintf(q[qn].u, sizeof q[qn].u, "%s", url);
  q[qn].cb = cb;
  q[qn++].ud = ud;
  return 1;
}
/* Wikipedia as it answers: the photo on thumb.wikimedia.org at 330 wide */
#define WIKI(file, d)                                                                                              \
  "{\"type\":\"standard\",\"description\":\"" d "\",\"thumbnail\":{\"source\":\"https://thumb.wikimedia.org/"       \
  "wikipedia/commons/thumb/4/48/" file "/330px-" file "?utm_source=x\"},\"originalimage\":{\"width\":1615}}"
static void answers(void) {
  for (int i = 0; i < qn; i++) {
    const char *b = NULL;
    if (strstr(q[i].u, "imdb.com"))
      b = "{\"d\":[]}";
    else if (strstr(q[i].u, "summary/%E9%BB%92%E6%BE%A4%E6%98%8E")) /* 黒澤明 */
      b = WIKI("Kurosawa.jpg", "Japanese filmmaker");
    else if (strstr(q[i].u, "summary/Jane_Doe"))
      b = WIKI("Jane.jpg", "American actress");
    if (away)
      b = NULL;
    q[i].cb(b ? 200 : away ? 0 : 404, (const unsigned char *)(b ? b : ""), b ? strlen(b) : 0, q[i].ud);
  }
  qn = 0;
}

/* ---- the test ---- */
static char got[MAXN][600];
static void face(int i, const char *id, const char *img, void *ud) {
  (void)id;
  (void)ud;
  snprintf(got[i], sizeof got[i], "%s", img);
}
static void find(const char *const *n, int c) {
  memset(got, 0, sizeof got);
  faces_find(n, c, face, NULL);
  answers();
}
static int bad;
static void is(const char *what, const char *a, const char *b) {
  if (!strcmp(a, b))
    return;
  printf("FAIL %s: \"%s\", not \"%s\"\n", what, a, b);
  bad = 1;
}
#define ANN "{\"d\":[{\"id\":\"nm0000001\",\"l\":\"Ann Actor\"}]}"
static void person(const char *what, int i, int want, const char *id) {
  char b[16] = "";
  int k = faces_person(i, b, sizeof b);
  if (k != want)
    printf("FAIL %s: %d, not %d\n", what, k, want), bad = 1;
  is(what, b, id);
}
int main(void) {
  const char *K = "https://thumb.wikimedia.org/wikipedia/commons/thumb/4/48/Kurosawa.jpg/500px-Kurosawa.jpg?utm_source=x";
  const char *latin[] = { "Jane Doe", "J\xc3\xa0ne Doe" };
  find(latin, 1);
  is("Wikipedia's photo", got[0],
     "https://thumb.wikimedia.org/wikipedia/commons/thumb/4/48/Jane.jpg/500px-Jane.jpg?utm_source=x");
  char one[600];
  snprintf(one, sizeof one, "%s", got[0]);
  find(latin + 1, 1);
  is("the same name with an accent", got[0], one);
  /* 黒澤明, 三船敏郎, Иван Петров */
  const char *others[] = { "\xe9\xbb\x92\xe6\xbe\xa4\xe6\x98\x8e", "\xe4\xb8\x89\xe8\x88\xb9\xe6\x95\x8f\xe9\x83\x8e",
                           "\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd \xd0\x9f\xd0\xb5\xd1\x82\xd1\x80\xd0\xbe\xd0\xb2" };
  find(others, 1);
  is("a Japanese name", got[0], K);
  find(others, 3);
  is("the same again", got[0], K);
  is("another Japanese name", got[1], "");
  is("a Russian name", got[2], "");
  memN = 0; /* (the app started again: what the disk kept) */
  find(others, 3);
  is("from the disk", got[0], K);
  is("from the disk, another", got[1], "");
  /* the network away for the whole visit: the next one asks again, the app started again or not */
  const char *late[] = { "Jane Doe" };
  memN = diskN = 0;
  away = 1;
  find(late, 1);
  for (int i = 0; i < 40; i++) {
    now += 1;
    faces_tick();
    answers();
  }
  is("no network", got[0], "");
  away = 0;
  find(late, 1);
  is("the network back", got[0], one);
  /* who a name is: known as soon as IMDb has said it, while the photo is still looked for or cannot be had */
  memN = diskN = 0;
  const char *who[] = { "Ann Actor", "Nobody Known" };
  faces_find(who, 2, face, NULL);
  person("asked", 0, FACE_ASKING, "");
  q[0].cb(200, (const unsigned char *)ANN, strlen(ANN), q[0].ud);
  person("answered", 0, FACE_KNOWN, "nm0000001");
  person("the other still asked", 1, FACE_ASKING, "");
  q[1].cb(200, (const unsigned char *)"{\"d\":[]}", 8, q[1].ud);
  person("nobody of that name", 1, FACE_NONE, "");
  away = 1;
  memmove(q, q + 2, sizeof q[0] * (size_t)(qn -= 2));
  answers();
  person("the photo service away", 0, FACE_KNOWN, "nm0000001");
  /* no answer: said so, asked again, and still said so once it is given up */
  faces_find(late, 1, NULL, NULL);
  answers();
  person("no answer", 0, FACE_LOST, "");
  for (int i = 0; i < 40; i++) {
    now += 1;
    faces_tick();
    answers();
  }
  person("given up", 0, FACE_LOST, "");
  person("no such place", 5, FACE_LOST, "");
  /* My List by name: a letter with a mark sorts with its plain one, a capital as a small one */
  const char *order[] = { "Gel",
                          "\xc4\x9eit",
                          "Gol",
                          "Kos",
                          "\xc4\xb6us",
                          "Sal",
                          "\xc8\x98"
                          "ef",
                          "Tal",
                          "\xc8\x9a"
                          "epi",
                          "Zab",
                          "\xc5\xb9"
                          "ebro",
                          "\xc5\xbbona",
                          "\xc5\xbduk",
                          "zz" };
  for (int i = 0; i + 1 < (int)(sizeof order / sizeof *order); i++)
    if (name_cmp(order[i], order[i + 1]) >= 0 || name_cmp(order[i + 1], order[i]) <= 0) {
      printf("FAIL %s does not come before %s\n", order[i], order[i + 1]);
      bad = 1;
    }
  puts(bad ? "faces: FAILED" : "faces: ok");
  return bad;
}
