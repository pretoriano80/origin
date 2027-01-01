/* TorBox's clean-up, with the clock, the network and the player made here. torbox.c is included whole */
#include <time.h>
static time_t clockNow = 1800000000;
static time_t test_time(time_t *t) {
  if (t)
    *t = clockNow;
  return clockNow;
}
#define time test_time
#include "core/torbox.c"
#undef time

static int fails, checks;
#define OK(c, ...)                   \
  do {                               \
    checks++;                        \
    if (!(c)) {                      \
      fails++;                       \
      printf("FAIL %d: ", __LINE__); \
      printf(__VA_ARGS__);           \
      printf("\n");                  \
    }                                \
  } while (0)

/* ---- the app around it ---- */
static const char *dir, *option = "now", *scope = "me";
static int playing;
void (*lib_marked)(const cJSON *, const cJSON *, const int *, const char *const *, int, int);
const char *store_data_dir(void) {
  return dir;
}
const char *store_get(const char *k, const char *d) {
  return !strcmp(k, "torboxDelete") ? option : d;
}
static pthread_mutex_t slowMu = PTHREAD_MUTEX_INITIALIZER; /* held: the disk is busy */
void plat_thread_background(int nice) {
  (void)nice;
  pthread_mutex_lock(&slowMu);
  pthread_mutex_unlock(&slowMu);
}
int player_open(void) {
  return playing;
}
int wetrakr_origin_scope(char *o, size_t cap) {
  snprintf(o, cap, "%s", scope);
  return 1;
}
const char *T(const char *s) {
  return s;
}
const char *T1(const char *en, const char *k, const char *v) {
  (void)k;
  (void)v;
  return en;
}
static char said[200];
void toast(const char *m, int ms, const char *k) {
  (void)ms;
  (void)k;
  snprintf(said, sizeof said, "%s", m);
}
void subs_filename_from_url(const char *u, char *f, size_t cap) {
  (void)u;
  if (cap)
    f[0] = 0;
}
static QrCardOpts card;
static int cardOn;
static char cardUrl[300];
void qrcard_show(const QrCardOpts *o) {
  card = *o;
  cardOn = 1;
  snprintf(cardUrl, sizeof cardUrl, "%s", o->url);
}
void qrcard_close(void) {
  if (cardOn) {
    cardOn = 0;
    card.onClose(NULL);
  }
}

/* ---- TorBox ---- */
static cJSON *account; /* its downloads */
static struct {
  NetCb cb;
  void *ud;
  char url[300], body[300], hdr[400];
  int on;
} req;
static int listStatus = 200, delStatus = 200, lists, deletes;
static int allOk, allFail; /* everything may go now; the path that fails then (1: the line, 2: torrents...) */
static char allSaid[400];
static char lastDel[300], lastUrl[300];
static unsigned take(const char *url, const char *body, const char *h, NetCb cb, void *ud) {
  OK(!req.on, "one request at a time");
  req.cb = cb;
  req.ud = ud;
  req.on = 1;
  snprintf(req.url, sizeof req.url, "%s", url);
  snprintf(req.body, sizeof req.body, "%s", body ? body : "");
  snprintf(req.hdr, sizeof req.hdr, "%s", h ? h : "");
  return 1;
}
unsigned net_get_hdr(const char *u, const char *h, NetCb cb, void *ud) {
  return take(u, NULL, h, cb, ud);
}
unsigned net_get_timeout(const char *u, int ms, NetCb cb, void *ud) {
  (void)ms;
  return take(u, NULL, NULL, cb, ud);
}
unsigned net_post_hdr_t(const char *u, const char *b, const char *ct, const char *h, int ms, NetCb cb, void *ud) {
  (void)ct;
  (void)ms;
  return take(u, b, h, cb, ud);
}
cJSON *net_json(const unsigned char *b) {
  return cJSON_Parse((const char *)b);
}
void net_json_free(cJSON *j) {
  cJSON_Delete(j);
}
static void answer(int status, const char *body) {
  NetCb cb = req.cb;
  void *ud = req.ud;
  req.on = 0;
  cb(status, (const unsigned char *)body, strlen(body), ud);
}
static void serve(void) { /* every request waiting, and those they lead to */
  while (req.on) {
    if (strstr(req.url, "/mylist")) {
      lists++;
      OK(!strcmp(req.hdr, "Authorization: Bearer tok-1"), "the token goes in the header");
      cJSON *j = cJSON_CreateObject();
      cJSON_AddBoolToObject(j, "success", listStatus == 200);
      cJSON_AddStringToObject(j, "error", listStatus == 200 ? "" : "DATABASE_ERROR");
      if (cJSON_GetArraySize(account))
        cJSON_AddItemReferenceToObject(j, "data", account);
      else
        cJSON_AddNullToObject(j, "data");
      char *t = cJSON_PrintUnformatted(j);
      cJSON_Delete(j);
      answer(listStatus, t);
      free(t);
    } else {
      deletes++;
      snprintf(lastDel, sizeof lastDel, "%s", req.body);
      snprintf(lastUrl, sizeof lastUrl, "%s", strstr(req.url, "/v1/api") + 7);
      OK(allOk || !strstr(req.body, "all"), "never everything");
      if (strstr(req.body, "all")) {
        static const char *const K[] = { "queued", "torrents", "usenet", "webdl" }, *const Y[] = { "", "torrent",
                                                                                                   "usenet", "webdl" };
        int k = 0;
        while (strncmp(lastUrl + 1, K[k], strlen(K[k])))
          k++;
        OK(!strcmp(req.body, "{\"operation\":\"delete\",\"all\":true}"), "what is asked: %s", req.body);
        snprintf(allSaid + strlen(allSaid), sizeof allSaid - strlen(allSaid), "%s ", K[k]);
        if (allFail == k + 1) {
          answer(500, "{\"success\":false,\"error\":\"DATABASE_ERROR\"}");
          continue;
        }
        for (int i = cJSON_GetArraySize(account); i-- > 0;)
          if (!strcmp(js_str(cJSON_GetArrayItem(account, i), "download_type", ""), Y[k]))
            cJSON_DeleteItemFromArray(account, i);
        answer(k ? 200 : 404, k ? "{\"success\":true}" : "{\"success\":false,\"error\":\"ITEM_NOT_FOUND\"}");
        continue;
      }
      if (delStatus == 200) {
        double id = atof(strchr(req.body, ':') + 1);
        for (int i = cJSON_GetArraySize(account); i-- > 0;)
          if (js_num(cJSON_GetArrayItem(account, i), "id", 0) == id)
            cJSON_DeleteItemFromArray(account, i);
      }
      answer(delStatus, delStatus == 200 ? "{\"success\":true}" : "{\"success\":false,\"error\":\"DATABASE_ERROR\"}");
    }
  }
}
static void run(int seconds) {
  for (int i = 0; i < seconds; i++) {
    clockNow++;
    torbox_tick();
    serve();
  }
}
static void item(const char *type, int id, const char *hash, const char *name, int age, const char *files) {
  char at[40], *b = malloc(20000);
  time_t c = clockNow - age;
  strftime(at, sizeof at, "%Y-%m-%dT%H:%M:%SZ", gmtime(&c));
  snprintf(b, 20000,
           "{\"download_type\":\"%s\",\"id\":%d,\"hash\":\"%s\",\"name\":\"%s\",\"created_at\":\"%s\",\"files\":[%s]}",
           type, id, hash, name, at, files);
  cJSON *j = cJSON_Parse(b);
  OK(j != NULL, "the account's item");
  cJSON_AddItemToArray(account, j);
  free(b);
}
#define F(n, s) "{\"name\":\"d/" n "\",\"short_name\":\"" n "\",\"size\":" s ",\"mimetype\":\"video/x-matroska\"}"
static void fresh(void) {
  forget_all();
  cJSON_Delete(account);
  account = cJSON_CreateArray();
  lists = deletes = 0;
  listStatus = delStatus = 200;
  listFails = 0;
  listRetryAt = 0;
  playing = 0;
  option = "now";
  scope = "me";
  said[0] = lastDel[0] = 0;
  clockNow += 100000;
}
static Stream st;
static void link_(const char *addon, const char *url, const char *file) {
  memset(&st, 0, sizeof st);
  snprintf(st.addon, sizeof st.addon, "%s", addon);
  snprintf(st.url, sizeof st.url, "%s", url);
  snprintf(st.filename, sizeof st.filename, "%s", file);
}
static void film(const char *id, double size) { /* played for an hour, to the end */
  torbox_played(&st, id, id, id, 0, 0, 0);
  if (size)
    torbox_size(id, id, size);
  playing = 1;
  run(3600);
}
static void mark(const char *id, int on) {
  cJSON *l = cJSON_CreateObject();
  cJSON_AddStringToObject(l, "_id", id);
  lib_marked(l, NULL, NULL, NULL, 0, on);
  cJSON_Delete(l);
}
static void mark_ep(const char *id, int nv, int upto, int ep,
                    int on) { /* season 1 of nv episodes, the first upto seen */
  cJSON *l = cJSON_CreateObject(), *vs = cJSON_CreateArray();
  int flags[40] = { 0 };
  char vid[40];
  cJSON_AddStringToObject(l, "_id", id);
  for (int i = 1; i <= nv; i++) {
    cJSON *v = cJSON_CreateObject();
    snprintf(vid, sizeof vid, "%s:1:%d", id, i);
    cJSON_AddStringToObject(v, "id", vid);
    cJSON_AddNumberToObject(v, "season", 1);
    cJSON_AddNumberToObject(v, i % 2 ? "episode" : "number", i);
    cJSON_AddItemToArray(vs, v);
    flags[i - 1] = i <= upto;
  }
  snprintf(vid, sizeof vid, "%s:1:%d", id, ep);
  const char *ids[1] = { vid };
  lib_marked(l, vs, flags, ids, 1, on);
  cJSON_Delete(l);
  cJSON_Delete(vs);
}
static void close_(void) {
  playing = 0;
  run(60);
}
static void signin(void) {
  torbox_connect();
  OK(strstr(req.url, "/user/auth/device/start") != NULL, "a code is asked for");
  answer(200,
         "{\"success\":true,\"data\":{\"device_code\":\"dev-1\",\"code\":\"123456\",\"interval\":0,\"expires_in\":0,"
         "\"verification_url_complete\":\"https://torbox.app/oauth/device?app=Origin&code=123456\"}}");
  OK(cardOn && strstr(cardUrl, "code=123456") != NULL, "the card shows it");
  OK(!card.check(NULL) && !req.on, "not asked at once");
  clockNow += 6;
  OK(!card.check(NULL) && req.on && strstr(req.body, "dev-1"), "then it is");
  answer(400, "{\"success\":false,\"error\":\"DEVICE_CODE_NOT_USED\",\"data\":null}");
  OK(cardOn && !torbox_connected(), "not approved yet");
  clockNow += 6;
  card.check(NULL);
  answer(200, "{\"success\":true,\"data\":{\"access_token\":\"tok-1\",\"token_type\":\"Bearer\"}}");
  OK(torbox_connected() && card.check(NULL), "approved");
  qrcard_close();
}
#define H40 "0123456789abcdef0123456789ABCDEF01234567"
int main(int argc, char **argv) {
  dir = argc > 1 ? argv[1] : ".";
  int se, a, b;
  OK(name_eps("Show.S02E05.1080p", &se, &a, &b) && se == 2 && a == 5 && b == 5, "S02E05");
  OK(name_eps("Show 1080p s1.e10-720p", &se, &a, &b) && se == 1 && a == 10 && b == 10, "a resolution is no range");
  OK(name_eps("Show.S01E01-1080p", &se, &a, &b) && b == 1, "nor this one");
  OK(name_eps("Show.S01E01E02.mkv", &se, &a, &b) && a == 1 && b == 2, "two in one");
  OK(name_eps("Show.S01E01-E03.mkv", &se, &a, &b) && b == 3, "three in one");
  OK(name_eps("Show.S01E04-05.mkv", &se, &a, &b) && b == 5, "with a dash");
  OK(name_eps("Show.2x05.mkv", &se, &a, &b) && se == 2 && a == 5, "2x05");
  OK(!name_eps("Film.1920x1080.x264.DDP5.1.mkv", &se, &a, &b), "a film has none");

  torbox_init();
  account = cJSON_CreateArray();
  link_("Torbox", "https://a/x", "");
  torbox_played(&st, "tt1", "tt1", "F", 0, 0, 0);
  OK(!nrecs, "nothing is noted before the sign-in");
  signin();
  struct stat sb;
  OK(!stat(authPath, &sb) && (sb.st_mode & 0777) == 0600, "only this user reads the sign-in");
  option = "off";
  torbox_played(&st, "tt1", "tt1", "F", 0, 0, 0);
  OK(!nrecs, "nor while it is off");

  fresh(); /* by its exact size, though its link says nothing */
  item("torrent", 7, "aa", "Other", 9000, F("other.mkv", "5000000000"));
  item("usenet", 8, "bb", "Film", 900000, F("film.mkv", "7000000001") "," F("sample.mkv", "9000000"));
  link_("Torbox", "https://cdn/x?sig=1", "");
  torbox_played(&st, "tt1", "tt1", "", 0, 0, 0);
  OK(!strcmp(recs[0].name, "tt1"), "without its name yet");
  film("tt1", 7000000001);
  mark("tt1", 1);
  run(30);
  OK(!lists && !deletes, "nothing while it plays");
  close_();
  OK(deletes == 1 && !strcmp(lastDel, "{\"usenet_id\":8,\"operation\":\"delete\"}"), "deleted: %s", lastDel);
  OK(!strcmp(lastUrl, "/usenet/controlusenetdownload"), "its own address: %s", lastUrl);
  OK(!nrecs && cJSON_GetArraySize(account) == 1 && said[0], "the other stays, and it is said");
  int l0 = lists;
  run(3600);
  OK(lists == l0, "nothing is asked once there is nothing to do");

  fresh(); /* not watched */
  item("torrent", 7, "aa", "Film", 0, F("film.mkv", "7000000001"));
  film("tt1", 7000000001);
  close_();
  OK(!lists && !deletes, "a film left half way stays");
  mark("tt1", 1);
  run(60);
  OK(deletes == 1, "marked by hand later, it goes");

  fresh(); /* by the hash, by the id in the link, by the name */
  item("torrent", 21, "0123456789abcdef0123456789abcdef01234567", "A", 1e6, "");
  item("webdl", 22, "cc", "B", 1e6, "");
  item("torrent", 23, "dd", "C", 1e6, F("The.Film.2020.mkv", "123456789"));
  item("torrent", 24, "ee", "D", 1e6, F("other.mkv", "5555555"));
  link_("Torrentio", "https://t/resolve/torbox/k/" H40 "/0/x.mkv", "");
  film("tt21", 0);
  mark("tt21", 1);
  close_();
  OK(strstr(lastDel, "\"torrent_id\":21,"), "by its hash: %s", lastDel);
  link_("Torbox", "https://api.torbox.app/v1/api/webdl/requestdl?token=z&web_id=22&file_id=0", "");
  film("tt22", 0);
  mark("tt22", 1);
  close_();
  OK(strstr(lastDel, "\"webdl_id\":22,"), "by the link's id: %s", lastDel);
  link_("Torbox", "https://cdn/3", "the.film.2020.mkv");
  film("tt23", 0);
  mark("tt23", 1);
  close_();
  OK(strstr(lastDel, "\"torrent_id\":23,") && cJSON_GetArraySize(account) == 1, "by its name: %s", lastDel);
  link_("Real-Debrid", "https://rd/4", "nothing.like.it.mkv");
  film("tt24", 99999999);
  mark("tt24", 1);
  close_();
  run(20000);
  OK(cJSON_GetArraySize(account) == 1 && !nrecs && lists < 12, "not in the account: given up, after %d looks", lists);

  fresh(); /* the only one added when it began */
  item("torrent", 30, "aa", "Old", 50000, F("old.mkv", "5000000000"));
  link_("Torbox", "https://cdn/x", "");
  torbox_played(&st, "tt3", "tt3", "Film", 0, 0, 0);
  clockNow += 5;
  item("torrent", 31, "bb", "New", 0, F("new.mkv", "6000000000"));
  mark("tt3", 1);
  close_();
  OK(deletes == 1 && strstr(lastDel, ":31,"), "the new one: %s", lastDel);
  torbox_played(&st, "tt4", "tt4", "Film", 0, 0, 0);
  item("torrent", 32, "cc", "N1", 0, F("n1.mkv", "6000000000"));
  item("torrent", 33, "dd", "N2", 0, F("n2.mkv", "6100000000"));
  mark("tt4", 1);
  close_();
  OK(deletes == 1, "two were added: neither goes");

  fresh(); /* a season */
  item("torrent", 40, "aa", "Show S01", 0,
       F("Show.S01E01.mkv", "2000000001") "," F("Show.S01E02.mkv", "2000000002") "," F(
           "Show.S01E03.mkv", "2000000003") "," F("Extra.mkv", "1900000000"));
  for (int e = 1; e <= 3; e++) {
    char vid[40];
    snprintf(vid, sizeof vid, "tt5:1:%d", e);
    torbox_played(&st, "tt5", vid, "Show", 1, 0, 0);
    torbox_size("tt5", vid, 2000000000.0 + e);
    OK(!deletes, "the season is whole before episode %d", e);
    mark_ep("tt5", 8, e, e, 1);
    close_();
    int l = lists;
    run(600);
    OK(lists == l, "a season waiting asks nothing");
  }
  OK(deletes == 1 && strstr(lastDel, ":40,") && !nrecs && !seen->child, "gone with its last episode");

  fresh(); /* its last ones watched elsewhere, then marked by hand */
  item("torrent", 41, "aa", "Show S01", 0, F("Show.S01E01.mkv", "2000000001") "," F("Show.S01E02.mkv", "2000000002"));
  torbox_played(&st, "tt5", "tt5:1:1", "Show", 1, 0, 0);
  torbox_size("tt5", "tt5:1:1", 2000000001);
  mark_ep("tt5", 8, 1, 1, 1);
  close_();
  OK(!deletes, "kept for its second");
  mark_ep("tt5", 8, 2, 2, 1);
  run(60);
  OK(deletes == 1, "which was not played here");

  fresh(); /* a single episode; and two films in one */
  item("torrent", 42, "aa", "Show.S01E04", 0, F("Show.S01E04.mkv", "2000000004"));
  item("torrent", 43, "bb", "Both", 0, F("One.mkv", "2000000011") "," F("Two.mkv", "2000000012"));
  torbox_played(&st, "tt6", "tt6:1:4", "Show", 1, 0, 0);
  torbox_size("tt6", "tt6:1:4", 2000000004);
  mark_ep("tt6", 8, 0, 4, 1);
  close_();
  OK(deletes == 1 && strstr(lastDel, ":42,"), "a single episode");
  film("tt7", 2000000011);
  mark("tt7", 1);
  close_();
  OK(deletes == 1, "one of two films");
  film("tt8", 2000000012);
  mark("tt8", 1);
  close_();
  OK(deletes == 2 && strstr(lastDel, ":43,") && !nrecs, "and the other");

  fresh(); /* a day later; a restart in between; not watched after all; seen again */
  option = "1";
  item("torrent", 50, "aa", "Film", 0, F("f.mkv", "2000000050"));
  film("tt9", 2000000050);
  mark("tt9", 1);
  close_();
  OK(lists == 1 && !deletes && recs[0].kind, "found at once, deleted later");
  run(3600);
  OK(lists == 1, "not asked for again meanwhile");
  torbox_flush();
  nrecs = 0;
  load();
  OK(nrecs == 1 && recs[0].item == 50 && recs[0].watched, "it is kept over a restart");
  scope = "other";
  clockNow += 86400;
  run(60);
  OK(!deletes, "not from another profile");
  scope = "me";
  mark("tt9", 0);
  run(60);
  OK(!deletes && nrecs, "marked not watched: it stays");
  mark("tt9", 1);
  clockNow += 80000;
  film("tt9", 2000000050);
  close_();
  clockNow += 80000;
  run(60);
  OK(!deletes, "seen again: its day begins again");
  clockNow += 86400;
  run(60);
  OK(deletes == 1, "then it goes");

  fresh(); /* a busy disk: nothing waits for it, and the newest is what stays */
  torbox_flush();
  pthread_mutex_lock(&slowMu);
  film("tt70", 2000000070);
  film("tt71", 2000000071);
  torbox_size("tt71", "tt71", 2000000072);
  OK(saving && access(dataPath, F_OK), "not written yet, and not waited for");
  pthread_mutex_unlock(&slowMu);
  torbox_flush();
  nrecs = 0;
  load();
  OK(nrecs == 2 && recs[1].size == 2000000072, "the newest is written");
  forget_all();
  torbox_flush();
  OK(access(dataPath, F_OK), "nothing to keep: no file");

  fresh(); /* removed from Continue Watching half way */
  option = "1";
  item("torrent", 80, "aa", "Film", 0, F("f.mkv", "2000000080"));
  film("tt20", 2000000080);
  close_();
  torbox_removed("tt99");
  run(60);
  OK(!lists, "another title's says nothing of this one");
  torbox_removed("tt20");
  run(60);
  OK(lists == 1 && !deletes && recs[0].item == 80, "removed: found, deleted later");
  torbox_flush();
  nrecs = 0;
  load();
  OK(nrecs == 1 && recs[0].gone == G_LEFT, "kept over a restart");
  clockNow += 50000;
  film("tt20", 2000000080);
  close_();
  clockNow += 200000;
  run(60);
  OK(!deletes && nrecs == 1 && !recs[0].watched, "played again: it stays");
  torbox_removed("tt20");
  link_("Local", "http://10.0.0.2/f.mkv", "");
  torbox_played(&st, "tt20", "tt20", "Film", 0, 0, 0);
  OK(!recs[0].gone, "from somewhere else too");
  torbox_removed("tt20");
  mark("tt20", 0);
  OK(!recs[0].gone && !recs[0].watched, "marked not watched: it stays");
  torbox_removed("tt20");
  mark("tt20", 1);
  torbox_put_back("tt20");
  OK(recs[0].watched > 0, "watched since: played again takes only the removal back");
  torbox_removed("tt20");
  clockNow += 86400;
  run(60);
  OK(deletes == 1 && strstr(lastDel, ":80,") && !nrecs, "a day later it goes");

  fresh(); /* a series removed, its season half watched; first gone on with */
  option = "1";
  link_("Torbox", "https://cdn/x", "");
  item(
      "torrent", 81, "aa", "Show S01", 0,
      F("Show.S01E01.mkv", "2000000001") "," F("Show.S01E02.mkv", "2000000002") "," F("Show.S01E03.mkv", "2000000003"));
  item("torrent", 82, "bb", "Other S01", 0,
       F("Other.S01E01.mkv", "3000000001") "," F("Other.S01E02.mkv", "3000000002"));
  torbox_played(&st, "tt21", "tt21:1:1", "Show", 1, 0, 0);
  torbox_size("tt21", "tt21:1:1", 2000000001);
  mark_ep("tt21", 3, 1, 1, 1);
  torbox_played(&st, "tt21", "tt21:1:2", "Show", 1, 0, 0);
  torbox_size("tt21", "tt21:1:2", 2000000002);
  torbox_played(&st, "tt22", "tt22:1:1", "Other", 1, 0, 0);
  torbox_size("tt22", "tt22:1:1", 3000000001);
  mark_ep("tt22", 2, 1, 1, 1);
  close_();
  torbox_removed("tt21");
  run(60);
  torbox_played(&st, "tt21", "tt21:1:3", "Show", 1, 0, 0);
  torbox_size("tt21", "tt21:1:3", 2000000003);
  close_();
  clockNow += 90000;
  run(60);
  OK(!deletes && nrecs == 4, "another episode played: the season stays");
  torbox_removed("tt21");
  run(60);
  clockNow += 86400;
  run(60);
  OK(deletes == 1 && strstr(lastDel, ":81,"), "removed: the season goes, not all watched: %s", lastDel);
  OK(nrecs == 1 && !strcmp(recs[0].id, "tt22"), "the other series stays");

  fresh(); /* two films in one: one watched, one removed */
  item("torrent", 83, "bb", "Both", 0, F("One.mkv", "2000000011") "," F("Two.mkv", "2000000012"));
  film("tt23", 2000000011);
  close_();
  torbox_removed("tt23");
  run(60);
  OK(!deletes && nrecs == 1, "one removed, the other not seen");
  film("tt24", 2000000012);
  mark("tt24", 1);
  close_();
  OK(deletes == 1 && !nrecs, "both done with");

  fresh(); /* failures */
  item("torrent", 60, "aa", "Film", 0, F("f.mkv", "2000000060"));
  film("tt10", 2000000060);
  mark("tt10", 1);
  listStatus = 503;
  close_();
  OK(lists == 1 && nrecs, "TorBox is down");
  listStatus = 200;
  delStatus = 500;
  run(300);
  OK(deletes == 1 && nrecs, "it does not delete");
  delStatus = 200;
  run(900);
  OK(deletes == 2 && !nrecs, "later it does");
  item("torrent", 61, "aa", "Film", 0, F("f.mkv", "2000000061"));
  film("tt11", 2000000061);
  mark("tt11", 1);
  delStatus = 500;
  close_();
  run(20000);
  OK(!nrecs && deletes == 2 + TRIES, "tried %d times", deletes - 2);

  fresh(); /* the option put to Never */
  option = "3";
  film("tt12", 0);
  mark("tt12", 1);
  option = "off";
  torbox_option_changed();
  close_();
  run(60);
  OK(!nrecs && !lists, "nothing is left to delete");

  int n = -1; /* everything, asked for in Settings */
  fresh();
  torbox_count();
  OK(!torbox_counted(&n), "no answer yet");
  serve();
  OK(torbox_counted(&n) && n == 0 && !torbox_counted(&n), "an empty account, said once");
  item("torrent", 90, "aa", "Film", 0, F("f.mkv", "2000000090"));
  item("webdl", 91, "", "Mine", 90000, F("m.mkv", "2000000091"));
  option = "3";
  film("tt30", 2000000090);
  mark("tt30", 1);
  film("tt31", 0); /* not watched: what is known of it stays */
  close_();
  torbox_count();
  serve();
  OK(torbox_counted(&n) && n == 2 && !deletes, "counting deletes nothing");
  allOk = 1;
  allSaid[0] = 0;
  allFail = 2;
  torbox_delete_all();
  serve();
  OK(!strcmp(allSaid, "queued torrents webdl ") && cJSON_GetArraySize(account) == 1, "only the kinds there are: %s",
     allSaid);
  OK(strstr(said, "Some TorBox") && nrecs == 2, "a failure is said, and nothing forgotten");
  allSaid[0] = 0;
  allFail = 0;
  torbox_count();
  serve();
  OK(torbox_counted(&n) && n == 1, "one is left");
  torbox_delete_all();
  torbox_delete_all();
  OK(req.on, "pressed twice: asked once");
  serve();
  OK(!strcmp(allSaid, "queued torrents ") && !cJSON_GetArraySize(account), "the rest: %s", allSaid);
  OK(strstr(said, "is deleting all") && nrecs == 1 && !recs[0].watched, "nothing waits to be deleted any more");
  allOk = 0;
  listStatus = 500;
  torbox_count();
  serve();
  OK(!torbox_counted(&n) && strstr(said, "did not answer"), "no list: no question");
  listStatus = 200;
  torbox_count();
  torbox_count_drop();
  serve();
  OK(!torbox_counted(&n), "the page was left: no question");

  fresh();
  item("torrent", 70, "aa", "Film", 0, F("f.mkv", "2000000070"));
  film("tt13", 2000000070);
  mark("tt13", 1);
  listStatus = 401;
  close_();
  OK(!torbox_connected() && access(authPath, F_OK), "a refused sign-in is given up");
  cJSON_Delete(account);
  forget_all();
  cJSON_Delete(seen);
  free(recs);
  free(dels);
  printf("torbox: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
  return fails != 0;
}
