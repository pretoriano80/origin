/* The Nuvio merge, alone: tests/nuvio/run.sh builds this under AddressSanitizer with nuvio_merge.c and cJSON. */
#include "core/epid.h"
#include "core/nuvio_merge.h"
#include "core/json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, what)                               \
  do {                                               \
    checks++;                                        \
    if (!(c)) {                                      \
      fails++;                                       \
      printf("FAIL %s (line %d)\n", what, __LINE__); \
    }                                                \
  } while (0)

#define NOW 1800000000000.0
#define LAST 1790000000000.0
static cJSON *J(const char *s) {
  cJSON *j = cJSON_Parse(s);
  if (!j) {
    printf("bad json: %s\n", s);
    exit(2);
  }
  return j;
}
static cJSON *item(const char *id, const char *type, int removed, const char *mtime, const char *lastW, double off,
                   double dur, const char *vid) {
  char b[900];
  snprintf(
      b, sizeof b,
      "{\"_id\":\"%s\",\"name\":\"N %s\",\"type\":\"%s\",\"poster\":\"\",\"background\":\"\",\"removed\":%s,\"temp\":false,\"_ctime\":\"2026-01-01T00:00:00.000Z\",\"_mtime\":\"%s\",\"state\":{\"lastWatched\":\"%s\",\"timeOffset\":%.0f,\"duration\":%.0f,\"timesWatched\":0,\"video_id\":\"%s\",\"watched\":\"\"}}",
      id, id, type, removed ? "true" : "false", mtime, lastW, off, dur, vid);
  return J(b);
}
#define OLD "2026-01-01T00:00:00.000Z" /* before LAST */
#define NEW "2027-01-01T00:00:00.000Z" /* after LAST, before NOW */
static NmIn base(cJSON *lib, cJSON *rl, cJSON *rp, cJSON *rw) {
  NmIn in;
  memset(&in, 0, sizeof in);
  in.lib = lib;
  in.rLib = rl;
  in.rProg = rp;
  in.rWat = rw;
  in.last = LAST;
  in.now = NOW;
  in.profile = 2;
  in.client = "c1";
  return in;
}
static int has_changed(const NmOut *o, const char *id) {
  for (int i = 0; i < o->nChanged; i++)
    if (!strcmp(js_str(o->changed[i], "_id", ""), id))
      return 1;
  return 0;
}
static cJSON *obj_with(cJSON *a) {
  cJSON *o = cJSON_CreateObject();
  if (a)
    cJSON_AddItemToObject(o, js_str(a, "_id", ""), a);
  return o;
}

/* watched on another device since the last sync: noted for WeTrakr on the title, with the day; a first sync notes
   nothing, nor does what was here */
static void t_told(void) {
  cJSON *
      a = item("tt1", "movie", 0, OLD, OLD, 0, 0, ""),
     *lib = obj_with(a), *rl = J("[]"), *rp = J("[]"),
     *rw = J(
         "[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"watched_at\":1790000005000},"
         "{\"content_id\":\"tt2\",\"content_type\":\"series\",\"season\":1,\"episode\":2,\"watched_at\":1790000006000},"
         "{\"content_id\":\"tt2\",\"content_type\":\"series\",\"season\":1,\"episode\":3,\"watched_at\":9990000006000}]");
  NmIn in = base(lib, rl, rp, rw);
  NmOut o;
  cJSON *first = cJSON_Duplicate(lib, 1);
  nm_merge(&in, &o);
  CHECK(!o.nTold && !cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "_wetrakrTell"), "without WeTrakr no note");
  nm_out_free(&o);
  cJSON_Delete(lib);
  in.lib = lib = first;
  first = cJSON_Duplicate(lib, 1);
  in.tell = 1;
  in.last = 0;
  nm_merge(&in, &o);
  CHECK(!o.nTold, "a first sync brings what is old");
  nm_out_free(&o);
  cJSON_Delete(lib);
  in.lib = lib = first;
  in.last = LAST;
  nm_merge(&in, &o);
  cJSON *t1 = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "_wetrakrTell"),
        *t2 = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt2"), "_wetrakrTell"), "eps");
  CHECK(o.nTold == 3 && js_num(t1, "film", 0) == 1790000005000.0 && js_num(t1, "at", 0) == NOW, "a film is noted");
  CHECK(js_num(t2, "1:2", 0) == 1790000006000.0 && js_num(t2, "1:3", 0) == NOW,
        "and episodes, none of them ahead of now");
  nm_out_free(&o);
  nm_merge(&in, &o);
  CHECK(!o.nTold, "once");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
}
/* saved in Nuvio's own app since the last sync: noted for WeTrakr's Planning */
static void t_told_saved(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 0, OLD, OLD, 0, 0, "")), *rp = J("[]"), *rw = J("[]"),
        *rl = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"A\",\"added_at\":1700000000000},"
                "{\"content_id\":\"tt2\",\"content_type\":\"movie\",\"name\":\"B\",\"added_at\":1790000005000}]"),
        *ids = J("[\"tt1\"]");
  for (int k = 0; k < 4; k++) { /* 0: noted; 1: no WeTrakr; 2: a first sync; 3: it was there at the last sync */
    cJSON *l = cJSON_Duplicate(lib, 1), *both = J("[\"tt1\",\"tt2\"]");
    NmIn in = base(l, rl, rp, rw);
    NmOut o;
    in.tell = k != 1;
    in.last = k == 2 ? 0 : LAST;
    in.prevIds = k == 3 ? both : ids;
    nm_merge(&in, &o);
    cJSON *t2 = cJSON_GetObjectItem(l, "tt2");
    CHECK(!js_bool(t2, "removed", 1), "it is in My List");
    CHECK((k == 0) == (js_num(cJSON_GetObjectItem(t2, "_wetrakrTell"), "saved", 0) == NOW) && o.nTold == (k == 0),
          "only one saved since is noted");
    CHECK(!cJSON_GetObjectItem(cJSON_GetObjectItem(l, "tt1"), "_wetrakrTell"), "one that was here is not");
    nm_out_free(&o);
    cJSON_Delete(l);
    cJSON_Delete(both);
  }
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
  cJSON_Delete(ids);
}
/* taken back in Nuvio's own app: noted with WeTrakr's plays of it */
static void t_told_undone(void) {
  cJSON *a = item("tt1", "movie", 0, OLD, OLD, 0, 0, ""), *b = item("tt2", "series", 0, OLD, OLD, 0, 0, ""),
        *d = item("tt3", "movie", 0, OLD, OLD, 0, 0, ""), *lib = obj_with(a), *rl, *rp = J("[]"), *rw = J("[]"),
        *ids = J("[\"tt1\",\"tt2\",\"tt3\"]"), *keys = J("[\"tt1\",\"tt2|1|1\",\"tt3\"]");
  rl = J(
      "[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"A\"},{\"content_id\":\"tt3\",\"content_type\":\"movie\",\"name\":\"C\"}]");
  cJSON_AddItemToObject(lib, "tt2", b);
  cJSON_AddItemToObject(lib, "tt3", d);
  cJSON *s1 = cJSON_GetObjectItem(a, "state"), *s2 = cJSON_GetObjectItem(b, "state"),
        *s3 = cJSON_GetObjectItem(d, "state");
  cJSON_ReplaceItemInObject(s1, "timesWatched", cJSON_CreateNumber(1));
  cJSON_ReplaceItemInObject(s3, "timesWatched", cJSON_CreateNumber(1)); /* WeTrakr has no play of this one */
  cJSON_AddItemToObject(s1, "wetrakrOwnership", J("{\"movie\":{\"play_ids\":[\"p1\"]}}"));
  cJSON_AddItemToObject(s2, "wetrakrOwnership", J("{\"episode:1:1\":{\"play_ids\":[\"p2\"]}}"));
  cJSON_AddItemToObject(s2, "nvEps", J("[\"1:1\"]"));
  NmIn in = base(lib, rl, rp, rw);
  NmOut o;
  in.tell = 1;
  in.prevIds = ids;
  in.prevW = keys;
  nm_merge(&in, &o);
  cJSON *t1 = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "_wetrakrTell"),
        *t2 = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt2"), "_wetrakrTell");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(t1, "undo"), "movie")) == 1,
        "a film unmarked there");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(t2, "undo"), "episode:1:1")) == 1, "an episode");
  CHECK(cJSON_GetObjectItem(t2, "taken") && !cJSON_GetObjectItem(t1, "taken"), "one taken out of My List there");
  cJSON *t3 = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt3"), "_wetrakrTell"), "undo");
  CHECK(t3 && !cJSON_GetArraySize(cJSON_GetObjectItem(t3, "movie")), "a film with no play of its own");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
  cJSON_Delete(ids);
  cJSON_Delete(keys);
}
static void t_pull_new_title(void) {
  cJSON *
      lib = cJSON_CreateObject(),
     *rl = J(
         "[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"One\",\"poster\":\"p\",\"added_at\":1700000000000}]"),
     *rp = J("[]"), *rw = J("[]");
  NmIn in = base(lib, rl, rp, rw);
  NmOut o;
  nm_merge(&in, &o);
  cJSON *l = cJSON_GetObjectItem(lib, "tt1");
  CHECK(l && !js_bool(l, "removed", 1), "a saved title comes down visible");
  CHECK(has_changed(&o, "tt1"), "and is reported");
  CHECK(!strcmp(js_str(l, "poster", ""), "p"), "with its poster");
  CHECK(!o.nPushLib && !o.nDelLib, "nothing to send back");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
}
static void t_removed_here_stays(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 1, NEW, OLD, 0, 0, "")),
        *rl = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"One\"}]"), *e = J("[]"),
        *ids = J("[\"tt1\"]");
  NmIn in = base(lib, rl, e, e);
  in.prevIds = ids;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0), "removed on the TV stays removed");
  CHECK(!o.nPushLib, "nothing to save there");
  CHECK(o.nDelLib == 1 && strstr(o.delLib[0], "\"tt1\"") && strstr(o.delLib[0], "\"movie\""), "it is removed there by name");
  CHECK(o.nDelLib && strstr(o.delLib[0], "\"p_origin_client_id\":\"c1\""), "and the request says which device asks");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(e);
  cJSON_Delete(ids);
}
static void t_unconfirmed_save(void) {
  cJSON *lib = obj_with(item("tt1", "series", 0, OLD, OLD, 0, 0, "")), *empty = J("[]");
  NmIn in = base(lib, empty, empty, empty);
  NmOut first, next;
  nm_merge(&in, &first);
  CHECK(first.nPushLib && strstr(first.pushLib[0], "tt1"), "send the local addition");
  in.prevIds = first.libIds; /* push failed or the next pull still has the old list */
  nm_merge(&in, &next);
  CHECK(!js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 1), "unconfirmed save stays saved");
  CHECK(next.nPushLib && strstr(next.pushLib[0], "tt1"), "retry the addition");
  nm_out_free(&next);
  nm_out_free(&first);
  cJSON_Delete(lib);
  cJSON_Delete(empty);
}
/* a channel whose id is a whole address: not sent while Nuvio does not have it (its server could refuse the whole list
   for it) and not taken for one removed on the phone; one that Nuvio has stays in the list */
static void t_long_id(void) {
  char id[3001], row[3200];
  memset(id, 'a', 3000);
  id[3000] = 0;
  cJSON *lib = obj_with(item("tt1", "movie", 0, NEW, OLD, 0, 0, "")), *ch = item("x", "tv", 0, OLD, OLD, 0, 0, "");
  cJSON_ReplaceItemInObject(ch, "_id", cJSON_CreateString(id));
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(ch, "state"), "timesWatched", cJSON_CreateNumber(1));
  cJSON_AddItemToObject(lib, id, ch);
  cJSON *empty = J("[]");
  NmIn in = base(lib, empty, empty, empty);
  NmOut o, next;
  nm_merge(&in, &o);
  CHECK(o.nPushLib == 1 && strstr(o.pushLib[0], "\"tt1\"") && !strstr(o.pushLib[0], id),
        "a new long id is not sent, the rest is");
  CHECK(!o.pushW || !strstr(o.pushW, id), "nor its watched mark");
  in.prevIds = o.libIds;
  in.prevLocalIds = o.libLocalIds;
  nm_merge(&in, &next);
  CHECK(!js_bool(cJSON_GetObjectItem(lib, id), "removed", 1), "and stays saved here");
  nm_out_free(&next);
  nm_out_free(&o);
  snprintf(row, sizeof row, "[{\"content_id\":\"%s\",\"content_type\":\"tv\",\"name\":\"x\"}]", id);
  cJSON *rl = J(row);
  in = base(lib, rl, empty, empty);
  nm_merge(&in, &o);
  CHECK(o.nPushLib == 1 && strstr(o.pushLib[0], "\"tt1\"") && !o.nDelLib, "one that Nuvio has stays in the list");
  nm_out_free(&o);
  cJSON_Delete(rl);
  cJSON_Delete(lib);
  cJSON_Delete(empty);
}
/* a long id that is sent: unwatched on the phone, it is unwatched here and not sent again. And one that is not sent is
   known here all the same: removed here, a list that has it does not bring it back */
static void t_long_id_back(void) {
  char id[241], b[600];
  memset(id, 'a', 240);
  id[240] = 0;
  cJSON *ch = item("x", "tv", 0, OLD, OLD, 0, 0, ""), *empty = J("[]");
  cJSON_ReplaceItemInObject(ch, "_id", cJSON_CreateString(id));
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(ch, "state"), "timesWatched", cJSON_CreateNumber(1));
  cJSON *lib = obj_with(ch);
  NmIn in = base(lib, empty, empty, empty);
  NmOut o;
  snprintf(b, sizeof b, "[\"%s\"]", id);
  in.prevW = J(b);
  nm_merge(&in, &o);
  CHECK(js_num(js_obj(cJSON_GetObjectItem(lib, id), "state"), "timesWatched", 9) == 0, "unwatched on the phone");
  CHECK(!o.pushW || !strstr(o.pushW, id), "and not sent back");
  nm_out_free(&o);
  cJSON_Delete(in.prevW);
  cJSON_Delete(lib);
  char far[301];
  memset(far, 'b', 300);
  far[300] = 0;
  ch = item("x", "tv", 0, OLD, OLD, 0, 0, "");
  cJSON_ReplaceItemInObject(ch, "_id", cJSON_CreateString(far));
  lib = obj_with(ch);
  in = base(lib, empty, empty, empty);
  in.libCapped = 1;
  nm_merge(&in, &o);
  cJSON *l = cJSON_GetObjectItem(lib, far);
  cJSON_ReplaceItemInObject(l, "removed", cJSON_CreateTrue());
  cJSON_ReplaceItemInObject(l, "_mtime", cJSON_CreateString(NEW));
  snprintf(b, sizeof b, "[{\"content_id\":\"%s\",\"content_type\":\"tv\",\"name\":\"x\"}]", far);
  cJSON *rl = J(b);
  NmOut next;
  in = base(lib, rl, empty, empty);
  in.prevIds = o.libIds;
  in.prevLocalIds = o.libLocalIds;
  nm_merge(&in, &next);
  CHECK(js_bool(cJSON_GetObjectItem(lib, far), "removed", 0), "removed here, it stays removed");
  nm_out_free(&next);
  nm_out_free(&o);
  cJSON_Delete(rl);
  cJSON_Delete(lib);
  cJSON_Delete(empty);
}
static void t_remove_before_confirmation(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 0, OLD, OLD, 0, 0, "")), *empty = J("[]");
  cJSON *remote = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\"}]");
  NmIn in = base(lib, empty, empty, empty);
  NmOut first, next;
  nm_merge(&in, &first);
  cJSON_ReplaceItemInObject(lib, "tt1", item("tt1", "movie", 1, NEW, OLD, 0, 0, ""));
  in.prevIds = first.libIds;
  in.prevLocalIds = first.libLocalIds;
  in.rLib = remote;
  nm_merge(&in, &next);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0), "remove before upload confirmation wins");
  CHECK(next.nDelLib == 1 && !next.nLib, "propagate local removal");
  nm_out_free(&next);
  nm_out_free(&first);
  cJSON_Delete(remote);
  cJSON_Delete(lib);
  cJSON_Delete(empty);
}
static void t_partial_pull(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 0, OLD, OLD, 0, 0, "")), *empty = J("[]"), *ids = J("[\"tt1\"]");
  NmIn in = base(lib, empty, empty, empty);
  NmOut partial, full;
  in.prevIds = ids;
  in.libCapped = 1;
  nm_merge(&in, &partial);
  CHECK(!js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 1), "partial pull cannot remove");
  in.prevIds = partial.libIds;
  in.prevLocalIds = partial.libLocalIds;
  in.libCapped = 0;
  nm_merge(&in, &full);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0), "full pull remembers earlier confirmation");
  nm_out_free(&full);
  nm_out_free(&partial);
  cJSON_Delete(ids);
  cJSON_Delete(lib);
  cJSON_Delete(empty);
}
static void t_removed_on_phone(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 0, OLD, OLD, 0, 0, "")), *e = J("[]"), *ids = J("[\"tt1\"]");
  NmIn in = base(lib, e, e, e);
  in.prevIds = ids;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0), "removed on the phone goes here too");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(ids);
}
static void
t_other_type_stays(void) { /* a saved title of type "other" was dropped from the account by the first sync */
  cJSON *lib = cJSON_CreateObject();
  cJSON *rl = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"A\",\"added_at\":1000},"
                "{\"content_id\":\"lec:9\",\"content_type\":\"other\",\"name\":\"Lecture\",\"added_at\":1000}]");
  NmIn in = base(lib, rl, NULL, NULL);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(!o.pushLib, "a title of type other: nothing to send");
  cJSON *l = cJSON_GetObjectItem(lib, "lec:9");
  CHECK(l && !cJSON_IsTrue(cJSON_GetObjectItem(l, "removed")), "and it is saved here");
  nm_out_free(&o);
  cJSON_AddItemToObject(lib, "tt2", item("tt2", "movie", 0, NEW, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib, "lec:1", item("lec:1", "other", 0, NEW, OLD, 0, 0, ""));
  nm_merge(&in, &o);
  CHECK(o.nPushLib == 1 && o.nLib == 1 && strstr(o.pushLib[0], "tt2") && !o.nDelLib,
        "another title saved: it goes up, and the other's row is left there");
  CHECK(o.nPushLib == 1 && !strstr(o.pushLib[0], "lec:1"), "one saved here only is not sent");
  nm_out_free(&o);
  cJSON_Delete(rl);
  cJSON_Delete(lib);
}
static void t_one_id_two_types(void) { /* TMDB's film 1399 and series 1399 */
  cJSON *lib = cJSON_CreateObject();
  cJSON *rl = J(
      "[{\"content_id\":\"tmdb:1399\",\"content_type\":\"series\",\"name\":\"Show\",\"description\":\"S\",\"added_at\":1000},"
      "{\"content_id\":\"tmdb:1399\",\"content_type\":\"movie\",\"name\":\"Film\",\"description\":\"F\",\"genres\":[\"Drama\"],"
      "\"added_at\":2000}]");
  NmIn in = base(lib, rl, NULL, NULL);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(!o.pushLib, "one id twice, two types: nothing to send");
  nm_out_free(&o);
  cJSON_AddItemToObject(lib, "tt2", item("tt2", "movie", 0, NEW, OLD, 0, 0, ""));
  nm_merge(&in, &o);
  cJSON *p = cJSON_Parse(o.nPushLib ? o.pushLib[0] : "{}"), *a = cJSON_GetObjectItem(p, "p_items");
  CHECK(cJSON_GetArraySize(a) == 1 && !strcmp(js_str(a->child, "content_id", ""), "tt2") && !o.nDelLib,
        "another title saved: both rows are left as they are");
  cJSON_Delete(p);
  nm_out_free(&o);
  cJSON *l = cJSON_GetObjectItem(lib, "tmdb:1399");
  cJSON_ReplaceItemInObject(l, "removed", cJSON_CreateTrue());
  cJSON_ReplaceItemInObject(l, "_mtime", cJSON_CreateString(NEW));
  in.prevLocalIds = J("[\"tmdb:1399\"]");
  nm_merge(&in, &o);
  CHECK(o.nLib == 1 && !strstr(o.pushLib[0], "1399") && o.nLibDel == 2 && strstr(o.delLib[0], "1399"),
        "taken out here: out of the account");
  cJSON_Delete((cJSON *)in.prevLocalIds);
  nm_out_free(&o);
  /* the series is taken off on the phone, the film stays there; then another title is saved here */
  cJSON *lib3 = cJSON_CreateObject(),
        *r3 = J("[{\"content_id\":\"tmdb:1399\",\"content_type\":\"movie\",\"name\":\"Film\",\"description\":\"F\","
                "\"added_at\":2000}]");
  cJSON_AddItemToObject(lib3, "tmdb:1399", item("tmdb:1399", "series", 0, OLD, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib3, "tt2", item("tt2", "movie", 0, NEW, OLD, 0, 0, ""));
  in = base(lib3, r3, NULL, NULL);
  nm_merge(&in, &o);
  p = cJSON_Parse(o.nPushLib ? o.pushLib[0] : "{}");
  a = cJSON_GetObjectItem(p, "p_items");
  CHECK(cJSON_GetArraySize(a) == 1 && !strstr(o.pushLib[0], "1399") && !o.nDelLib,
        "the film stays the film, and the series does not come back");
  cJSON_Delete(p);
  nm_out_free(&o);
  cJSON_Delete(r3);
  cJSON_Delete(lib3);
  /* the only row says another type than here: one row, not two */
  cJSON *lib2 = cJSON_CreateObject(),
        *r2 = J("[{\"content_id\":\"kitsu:1\",\"content_type\":\"anime\",\"name\":\"A\",\"added_at\":1000}]");
  cJSON_AddItemToObject(lib2, "kitsu:1", item("kitsu:1", "series", 0, OLD, OLD, 0, 0, ""));
  in = base(lib2, r2, NULL, NULL);
  nm_merge(&in, &o);
  CHECK(!o.pushLib, "one row of another type than here: still one");
  nm_out_free(&o);
  cJSON_Delete(r2);
  cJSON_Delete(lib2);
  cJSON_Delete(rl);
  cJSON_Delete(lib);
}
static void t_shrink_refused(void) {
  cJSON *lib = cJSON_CreateObject(), *rl = cJSON_CreateArray(), *e = J("[]"), *ids = cJSON_CreateArray();
  for (int i = 0; i < 40; i++) {
    char b[120];
    snprintf(b, sizeof b, "{\"content_id\":\"tt%d\",\"content_type\":\"movie\",\"name\":\"x\"}", i);
    cJSON_AddItemToArray(rl, J(b));
    snprintf(b, sizeof b, "tt%d", i);
    cJSON_AddItemToArray(ids, cJSON_CreateString(b));
    cJSON_AddItemToObject(lib, b, item(b, "movie", i >= 5, NEW, OLD, 0, 0, ""));
  }
  NmIn in = base(lib, rl, e, e);
  in.prevIds = ids;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.refusedShrink && !o.nPushLib && !o.nDelLib, "a push that empties most of the list is not sent");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(e);
  cJSON_Delete(ids);
}
/* an import from WeTrakr taken back is many titles at once, and meant: they leave Nuvio, and do not come back from it */
static void t_import_undone(void) {
  cJSON *lib = cJSON_CreateObject(), *rl = cJSON_CreateArray(), *e = J("[]"), *ids = cJSON_CreateArray(),
        *mine = cJSON_CreateArray();
  for (int i = 0; i < 40; i++) {
    char b[120];
    snprintf(b, sizeof b, "{\"content_id\":\"tt%d\",\"content_type\":\"movie\",\"name\":\"x\"}", i);
    cJSON_AddItemToArray(rl, J(b));
    snprintf(b, sizeof b, "tt%d", i);
    cJSON_AddItemToArray(ids, cJSON_CreateString(b));
    cJSON_AddItemToArray(mine, cJSON_CreateString(b));
    cJSON *it = item(b, "movie", i >= 5, i >= 5 ? NEW : OLD, OLD, 0, 0, "");
    if (i >= 5) {
      cJSON_ReplaceItemInObject(it, "temp", cJSON_CreateTrue());
      cJSON_AddTrueToObject(it, "_wetrakrUndone");
    }
    cJSON_AddItemToObject(lib, b, it);
  }
  NmIn in = base(lib, rl, e, e);
  in.prevIds = ids;
  in.prevLocalIds = mine;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(!o.refusedShrink && o.nLibDel == 35, "an import taken back leaves Nuvio too");
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt7"), "removed", 0), "and stays out of the library here");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(e);
  cJSON_Delete(ids);
  cJSON_Delete(mine);
}
static void t_capped_no_push(void) {
  cJSON *lib = obj_with(item("tt9", "movie", 0, NEW, OLD, 0, 0, "")), *e = J("[]"), *ids = J("[\"tt9\"]");
  NmIn in = base(lib, e, e, e);
  in.prevIds = ids;
  in.libCapped = 1;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(!o.nPushLib && !o.nDelLib, "a partly fetched library is never pushed");
  CHECK(!js_bool(cJSON_GetObjectItem(lib, "tt9"), "removed", 0), "nor anything inferred from it");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(ids);
}
static void t_progress_down(void) {
  cJSON *
      lib = cJSON_CreateObject(),
     *e = J("[]"),
     *rp = J(
         "[{\"content_id\":\"tt5\",\"content_type\":\"series\",\"video_id\":\"tt5:1:2\",\"season\":1,\"episode\":2,\"position\":1000,\"duration\":90000,\"last_watched\":1795000000000,\"progress_key\":\"tt5_s1e2\"},{\"content_id\":\"tt5\",\"content_type\":\"series\",\"video_id\":\"tt5:1:1\",\"season\":1,\"episode\":1,\"position\":5,\"duration\":90000,\"last_watched\":1794000000000,\"progress_key\":\"tt5_s1e1\"}]");
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  const cJSON *s = js_obj(cJSON_GetObjectItem(lib, "tt5"), "state");
  CHECK(s && !strcmp(js_str(s, "video_id", ""), "tt5:1:2"), "the newest row decides");
  CHECK(js_num(s, "timeOffset", 0) == 1000, "at its position");
  CHECK(!o.pushProg, "nothing changed here: nothing sent");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
static void t_progress_up(void) {
  cJSON *
      lib = obj_with(item("tt6", "movie", 0, NEW, NEW, 7000, 120000, "tt6")),
     *e = J("[]"),
     *rp = J(
         "[{\"content_id\":\"tt7\",\"content_type\":\"movie\",\"video_id\":\"tt7\",\"position_ms\":9,\"duration_ms\":100000,\"last_watched\":1,\"progress_key\":\"tt7\"}]");
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.pushProg && strstr(o.pushProg, "\"tt6\"") && !strstr(o.pushProg, "tt7") && o.nProg == 1,
        "only what was watched here goes up, not the rows another device sent");
  CHECK(o.pushProg && strstr(o.pushProg, "\"p_profile_id\":2") && strstr(o.pushProg, "\"p_origin_client_id\":\"c1\""),
        "for this profile");
  CHECK(o.pushProg && !strstr(o.pushProg, "position_ms"), "only Nuvio's fields");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
/* a film finished on the phone (its row at 95%) and unmarked here: playing another must not send that row again, or
   Nuvio marks the film watched once more */
static void t_unwatched_stays(void) {
  cJSON *film = item("tt9", "movie", 1, NEW, OLD, 5700000, 6000000, "tt9"), *lib = obj_with(film), *e = J("[]"),
        *rp = J("[{\"content_id\":\"tt9\",\"content_type\":\"movie\",\"video_id\":\"tt9\",\"position\":5700000,"
                "\"duration\":6000000,\"last_watched\":1000,\"progress_key\":\"tt9\"}]");
  cJSON_AddItemToObject(lib, "tt6", item("tt6", "movie", 1, NEW, NEW, 7000, 120000, "tt6"));
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.nProg == 1 && strstr(o.pushProg, "\"tt6\"") && !strstr(o.pushProg, "tt9"), "the old finished row stays home");
  CHECK(!o.delProg && !o.pushW, "and nothing else about it is sent");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
/* an anime id has no season in it: its number is the title's ("kitsu:7442:5" was sent as season 7442) */
static void t_hidden_goes_up(void) { /* what WeTrakr brought: watched, and a place older than the last sync; not saved */
  cJSON *film = item("tt1", "movie", 1, NEW, OLD, 0, 0, ""), *show = item("tt2", "series", 1, NEW, OLD, 6e5, 3e6, "tt2:1:3"),
        *old = item("tt3", "movie", 1, NEW, OLD, 6e5, 6e6, "tt3"), *e = J("[]"), *lib = cJSON_CreateObject();
  cJSON_ReplaceItemInObject(film, "temp", cJSON_CreateTrue());
  cJSON_ReplaceItemInObject(show, "temp", cJSON_CreateTrue());
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(film, "state"), "timesWatched", cJSON_CreateNumber(1));
  cJSON_AddItemToObject(cJSON_GetObjectItem(show, "state"), "nvEps", J("[\"1:2\"]"));
  cJSON_AddNumberToObject(cJSON_GetObjectItem(show, "state"), "nvPlayed", LAST + 5000);
  cJSON_AddItemToObject(lib, "tt1", film);
  cJSON_AddItemToObject(lib, "tt2", show);
  cJSON_AddItemToObject(lib, "tt3", old);
  NmIn in = base(lib, e, e, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.nW == 2 && strstr(o.pushW, "\"tt1\"") && strstr(o.pushW, "\"tt2\""), "marks of titles not saved go up");
  CHECK(o.nProg == 1 && strstr(o.pushProg, "tt2:1:3"), "and a place taken over since the last sync, whatever its date");
  CHECK(!o.nPushLib && js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0), "none of them becomes a saved title");
  nm_out_free(&o);
  in.last = LAST + 9000;
  nm_merge(&in, &o);
  CHECK(!o.nProg, "a place already sent is not sent again");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
static void t_progress_anime(void) {
  long s = 0, n = 0;
  CHECK(epid_read("tt123:2:5", &s, &n) == EPID_SEASON && s == 2 && n == 5, "an IMDb episode");
  CHECK(epid_read("tmdb:1399:2:5", &s, &n) == EPID_SEASON && s == 2 && n == 5, "a TMDB one");
  CHECK(epid_read("some:show:2:5", &s, &n) == EPID_SEASON && s == 2 && n == 5, "an addon's own");
  CHECK(epid_read("kitsu:7442:5", &s, &n) == EPID_ANIME && s == 1 && n == 5, "Kitsu");
  CHECK(epid_read("mal:21:1000", &s, &n) == EPID_ANIME && s == 1 && n == 1000, "MyAnimeList");
  CHECK(!epid_read("kitsu:7442", &s, &n) && !epid_read("tt123", &s, &n) && !epid_read("", &s, &n) &&
            !epid_read(NULL, &s, &n) && !epid_read("a:b:c", &s, &n) && !epid_read(":", &s, &n) &&
            !epid_read("1:2", &s, &n) && !epid_read("x:1:", &s, &n) && !epid_read("x::2", &s, &n),
        "no episode");
  cJSON *lib = obj_with(item("kitsu:7442", "series", 0, NEW, NEW, 7000, 120000, "kitsu:7442:5")), *e = J("[]"),
        *rp = J(
            "[{\"content_id\":\"kitsu:7442\",\"content_type\":\"series\",\"video_id\":\"kitsu:7442:5\",\"season\":7442,"
            "\"episode\":5,\"position\":9,\"duration\":100000,\"last_watched\":1,\"progress_key\":"
            "\"kitsu:7442_s7442e5\"}]");
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.pushProg && strstr(o.pushProg, "\"kitsu:7442_s1e5\"") && strstr(o.pushProg, "\"season\":1,"),
        "sent as season 1");
  CHECK(o.pushProg && !strstr(o.pushProg, "s7442e5") && o.delProg && strstr(o.delProg, "kitsu:7442_s7442e5"),
        "the row an older version sent goes");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
static void t_progress_finished(void) {
  cJSON *
      lib = obj_with(item("tt6", "movie", 0, NEW, NEW, 0, 120000, "tt6")),
     *e = J("[]"),
     *rp = J(
         "[{\"content_id\":\"tt6\",\"content_type\":\"movie\",\"video_id\":\"tt6\",\"position\":9,\"duration\":100000,\"last_watched\":1,\"progress_key\":\"tt6\"}]");
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.delProg && strstr(o.delProg, "tt6"), "a finished title's row is deleted");
  CHECK(!o.pushProg, "and no empty list goes up");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
static void
t_progress_finished_sent_again(void) { /* an old place a phone sent again after the film was finished here */
  cJSON *
      lib = obj_with(item("tt6", "movie", 0, NEW, NEW, 0, 120000, "tt6")),
     *e = J("[]"),
     *rp = J(
         "[{\"content_id\":\"tt6\",\"content_type\":\"movie\",\"video_id\":\"tt6\",\"position\":9000,"
         "\"duration\":100000,\"last_watched\":1,\"updated_at\":\"2099-01-01T00:00:00.000Z\",\"progress_key\":\"tt6\"}]");
  NmIn in = base(lib, e, rp, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.delProg && strstr(o.delProg, "tt6"), "an old place sent again is deleted all the same");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
}
static void
t_progress_watched_since(void) { /* Nuvio's app goes on showing an episode's place after it was watched elsewhere */
  cJSON *
      lib = cJSON_CreateObject(),
     *e = J("[]"),
     *rp = J("[{\"content_id\":\"tt8\",\"content_type\":\"series\",\"video_id\":\"tt8:1:1\",\"season\":1,\"episode\":1,"
             "\"position\":9000,\"duration\":100000,\"last_watched\":1700000000000,\"progress_key\":\"tt8_s1e1\"},"
             "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"video_id\":\"tt8:1:2\",\"season\":1,\"episode\":2,"
             "\"position\":9000,\"duration\":100000,\"last_watched\":1700000000000,\"progress_key\":\"tt8_s1e2\"},"
             "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"video_id\":\"tt8:1:3\",\"season\":1,\"episode\":3,"
             "\"position\":95000,\"duration\":100000,\"last_watched\":1700000000000,\"progress_key\":\"tt8_s1e3\"},"
             "{\"content_id\":\"tt6\",\"content_type\":\"movie\",\"video_id\":\"tt6\",\"season\":null,\"episode\":null,"
             "\"position\":9000,\"duration\":100000,\"last_watched\":1700000000000,\"progress_key\":\"tt6\"}]"),
     *rw = J(
         "[{\"content_id\":\"tt8\",\"content_type\":\"series\",\"season\":1,\"episode\":1,\"watched_at\":1700000900000},"
         "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"season\":1,\"episode\":2,\"watched_at\":1690000000000},"
         "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"season\":1,\"episode\":3,\"watched_at\":1700000900000},"
         "{\"content_id\":\"tt6\",\"content_type\":\"movie\",\"watched_at\":1700000900000}]");
  NmIn in = base(lib, e, rp, rw);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.delProg && strstr(o.delProg, "\"tt8_s1e1\"") && strstr(o.delProg, "\"tt6\""),
        "watched since: the place goes");
  CHECK(o.delProg && !strstr(o.delProg, "tt8_s1e2"), "begun again since it was watched: it stays");
  CHECK(o.delProg && !strstr(o.delProg, "tt8_s1e3"), "nearly through: not shown there, left alone");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
}
static void t_watched(void) {
  cJSON *
      lib = obj_with(item("tt8", "series", 0, OLD, OLD, 0, 0, "")),
     *e = J("[]"),
     *rw = J(
         "[{\"content_id\":\"tt8\",\"content_type\":\"series\",\"title\":\"E\",\"season\":1,\"episode\":3,\"watched_at\":1795000000000}]"),
     *pw = J("[\"tt8|1|2\"]");
  cJSON *s = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt8"), "state");
  cJSON_AddItemToObject(s, "nvEps", J("[\"1:2\"]"));
  NmIn in = base(lib, e, e, rw);
  in.prevW = pw;
  NmOut o;
  nm_merge(&in, &o);
  const cJSON *a = js_arr(s, "nvEps");
  int has3 = 0, has2 = 0;
  const cJSON *x;
  cJSON_ArrayForEach(x, a) {
    has3 |= !strcmp(x->valuestring, "1:3");
    has2 |= !strcmp(x->valuestring, "1:2");
  }
  CHECK(has3, "an episode watched on the phone is watched here");
  CHECK(!has2, "one unwatched on the phone is unwatched here");
  CHECK(!o.pushW, "nothing new to send");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rw);
  cJSON_Delete(pw);
}
/* episodes go up with the day they were watched, and the ones sent before with the time of a sync are given theirs */
static void t_watched_dates(void) {
  cJSON *
      lib = obj_with(item("tt8", "series", 0, OLD, OLD, 0, 0, "")),
     *e = J("[]"),
     *rw = J(
         "[{\"content_id\":\"tt8\",\"content_type\":\"series\",\"title\":\"E\",\"season\":1,\"episode\":1,\"watched_at\":1795000000000},"
         "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"title\":\"E\",\"season\":1,\"episode\":2,\"watched_at\":1795000000000},"
         "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"title\":\"E\",\"season\":1,\"episode\":3,\"watched_at\":1795000000123},"
         "{\"content_id\":\"tt8\",\"content_type\":\"series\",\"title\":\"E\",\"season\":1,\"episode\":4,\"watched_at\":1795000005000}]");
  cJSON *s = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt8"), "state");
  cJSON_AddItemToObject(s, "nvEps", J("[\"1:1\",\"1:2\",\"1:3\",\"1:4\",\"1:5\",\"1:6\"]"));
  cJSON_AddItemToObject(s, "wetrakrOwnership",
                        J("{\"episode:1:1\":{\"at\":1700000001000},\"episode:1:3\":{\"at\":1700000003000},"
                          "\"episode:1:4\":{\"at\":1700000004000},\"episode:1:5\":{\"at\":1700000005000}}"));
  NmIn in = base(lib, e, e, rw);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.nW == 3 && o.nDated == 1, "one date put right, two new episodes, and nothing else goes up");
  CHECK(o.pushW && strstr(o.pushW, "\"episode\":1,\"watched_at\":1700000001000"),
        "a time shared by one sync gives way");
  CHECK(o.pushW && !strstr(o.pushW, "\"episode\":2,"), "one with no known date stays");
  CHECK(o.pushW && !strstr(o.pushW, "\"episode\":3,") && !strstr(o.pushW, "\"episode\":4,"),
        "so does one another app dated, and one watched by itself");
  CHECK(o.pushW && strstr(o.pushW, "\"episode\":5,\"watched_at\":1700000005000"), "a new one has its own day");
  char lw[80];
  snprintf(lw, sizeof lw, "\"episode\":6,\"watched_at\":%.0f", nm_row_ms(cJSON_GetObjectItem(s, "lastWatched")));
  CHECK(o.pushW && strstr(o.pushW, lw), "or the title's");
  CHECK(!has_changed(&o, "tt8"), "the title here is not touched");
  nm_out_free(&o);
  in.watCapped = 1;
  nm_merge(&in, &o);
  CHECK(!o.pushW && !o.nDated, "a list too long to read whole is left alone");
  nm_out_free(&o);
  in.watCapped = 0;
  cJSON_Delete(rw);
  in.rWat = rw = J(
      "[{\"content_id\":\"tt8\",\"season\":1,\"episode\":1,\"watched_at\":1700000001000},{\"content_id\":\"tt8\",\"season\":1,\"episode\":2,\"watched_at\":1700000001000},"
      "{\"content_id\":\"tt8\",\"season\":1,\"episode\":3,\"watched_at\":5},{\"content_id\":\"tt8\",\"season\":1,\"episode\":4,\"watched_at\":5},"
      "{\"content_id\":\"tt8\",\"season\":1,\"episode\":5,\"watched_at\":5},{\"content_id\":\"tt8\",\"season\":1,\"episode\":6,\"watched_at\":5}]");
  nm_merge(&in, &o);
  CHECK(!o.pushW, "and it is done once");
  nm_out_free(&o);
  /* WeTrakr does not know when: the day it aired, until it does */
  cJSON_ReplaceItemInObject(s, "wetrakrOwnership",
                            J("{\"episode:1:1\":{\"aired\":1600000001000},\"episode:1:2\":{\"aired\":1600000001000},"
                              "\"episode:1:3\":{\"at\":1700000003000,\"aired\":1600000001000},"
                              "\"episode:1:4\":{\"aired\":1600000001000},\"episode:1:5\":{\"aired\":1600000005000}}"));
  cJSON_ReplaceItemInObject(s, "nvEps", J("[\"1:1\",\"1:2\",\"1:3\",\"1:4\",\"1:5\"]"));
  cJSON_Delete(rw);
  in.rWat = rw = J("[{\"content_id\":\"tt8\",\"season\":1,\"episode\":1,\"watched_at\":1795000000000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":2,\"watched_at\":1795000000000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":3,\"watched_at\":1600000001000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":4,\"watched_at\":1795000000123}]");
  nm_merge(&in, &o);
  CHECK(o.nW == 4 && o.nDated == 3 && strstr(o.pushW, "\"episode\":1,\"watched_at\":1600000001000") &&
            strstr(o.pushW, "\"episode\":2,\"watched_at\":1600000001000"),
        "an unknown day gives way to the day it aired");
  CHECK(o.pushW && strstr(o.pushW, "\"episode\":3,\"watched_at\":1700000003000"),
        "and that one to the real day, known since");
  CHECK(o.pushW && !strstr(o.pushW, "\"episode\":4,"), "another app's date stays");
  CHECK(o.pushW && strstr(o.pushW, "\"episode\":5,\"watched_at\":1600000005000"), "a new one goes up with it");
  nm_out_free(&o);
  cJSON_Delete(rw);
  in.rWat = rw = J("[{\"content_id\":\"tt8\",\"season\":1,\"episode\":1,\"watched_at\":1600000001000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":2,\"watched_at\":1600000001000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":3,\"watched_at\":1700000003000},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":4,\"watched_at\":1795000000123},"
                   "{\"content_id\":\"tt8\",\"season\":1,\"episode\":5,\"watched_at\":1600000005000}]");
  nm_merge(&in, &o);
  CHECK(!o.pushW, "once as well");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(rw);
}
static void t_watched_up(void) {
  cJSON *lib = obj_with(item("tt3", "movie", 0, NEW, NEW, 0, 0, "")), *e = J("[]");
  cJSON *s = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt3"), "state");
  cJSON_ReplaceItemInObject(s, "timesWatched", cJSON_CreateNumber(1));
  NmIn in = base(lib, e, e, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.pushW && strstr(o.pushW, "tt3"), "watched here goes up");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
/* a watched push that was not taken: the keys kept list the title, the answer of the next sync does not. Read against
   the sync that failed (nvLastSync moved) it is unwatched here; against the one before (nvLastSync kept, as nuvio.c
   does after a failed push) it stays watched and goes up again */
static void t_watched_push_failed(void) {
  cJSON *lib = obj_with(item("tt4", "movie", 0, NEW, NEW, 0, 0, "")), *e = J("[]");
  cJSON *s = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt4"), "state");
  cJSON_ReplaceItemInObject(s, "timesWatched", cJSON_CreateNumber(1));
  NmIn in = base(lib, e, e, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.pushW && strstr(o.pushW, "tt4"), "watched here goes up");
  cJSON *kept = cJSON_Duplicate(o.wKeys, 1);
  nm_out_free(&o);
  in.prevW = kept;
  in.last = NOW; /* the failed sync's start */
  in.now = NOW + 60000;
  nm_merge(&in, &o);
  CHECK(js_num(s, "timesWatched", 1) == 0, "nvLastSync moved past a failed push: the title is unwatched here");
  nm_out_free(&o);
  cJSON_ReplaceItemInObject(s, "timesWatched", cJSON_CreateNumber(1));
  in.last = LAST; /* kept where it was */
  nm_merge(&in, &o);
  CHECK(js_num(s, "timesWatched", 0) == 1 && o.pushW && strstr(o.pushW, "tt4"),
        "nvLastSync kept: still watched here, and pushed again");
  nm_out_free(&o);
  cJSON_Delete(kept);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
/* a removal here whose request failed: the next sync asks again instead of bringing the title back */
static void t_removal_retried(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 1, NEW, OLD, 0, 0, "")), *e = J("[]"), *ids = J("[\"tt1\"]"),
        *rl = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\"}]");
  NmIn in = base(lib, rl, e, e);
  in.prevIds = in.prevLocalIds = ids;
  NmOut first, next;
  nm_merge(&in, &first);
  CHECK(first.nLibDel == 1, "the removal is sent");
  in.prevIds = first.libIds;
  in.prevLocalIds = first.libLocalIds;
  nm_merge(&in, &next);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt1"), "removed", 0) && next.nLibDel == 1, "and sent again while it is there");
  nm_out_free(&first);
  nm_out_free(&next);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(e);
  cJSON_Delete(ids);
}
static void t_unwatched_retried(void) {
  cJSON *lib = obj_with(item("tt1", "movie", 0, NEW, OLD, 0, 0, "")), *e = J("[]"), *keys = J("[\"tt1\"]"),
        *rl = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\"}]"),
        *rw = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"watched_at\":1}]");
  cJSON_AddItemToObject(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "state"), "nvMine", J("{}"));
  cJSON_AddNumberToObject(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "state"), "nvMine"),
                          "film", -(LAST + 1000));
  NmIn in = base(lib, rl, e, rw);
  in.prevW = keys;
  NmOut first, next;
  nm_merge(&in, &first);
  CHECK(first.delW && strstr(first.delW, "p_origin_client_id"), "unwatched here goes there");
  CHECK(cJSON_GetArraySize(first.wOff) == 1, "and is named, to be asked again if it fails");
  nm_merge(&in, &next);
  CHECK(next.delW && !js_num(cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt1"), "state"), "timesWatched", 0),
        "asked again after a failure, not marked watched here");
  nm_out_free(&first);
  nm_out_free(&next);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(rw);
  cJSON_Delete(e);
  cJSON_Delete(keys);
}
static void t_watched_capped(void) {
  cJSON *lib = cJSON_CreateObject(), *e = J("[]"), *old = J("[\"tt-old|1|2\"]");
  NmIn in = base(lib, e, e, e);
  in.prevW = old;
  in.watCapped = 1;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(cJSON_GetArraySize(o.wKeys) == 1 && !strcmp(cJSON_GetArrayItem(o.wKeys, 0)->valuestring, "tt-old|1|2"),
        "a partial watched pull keeps the last whole list");
  CHECK(!o.pushW && !o.delW, "and nothing is sent from it");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
  cJSON_Delete(old);
}
static int count_in(char *const *bodies, int n, const char *key) { /* the rows of all bodies, -1 when one is too big */
  int all = 0;
  for (int i = 0; i < n; i++) {
    cJSON *b = J(bodies[i]);
    int k = cJSON_GetArraySize(js_arr(b, key));
    all = all < 0 || k > NM_LIB_BATCH || strcmp(js_str(b, "p_origin_client_id", ""), "c1") ? -1 : all + k;
    cJSON_Delete(b);
  }
  return all;
}
static void t_library_batches(void) {
  cJSON *lib = cJSON_CreateObject(), *e = J("[]"), *remote = cJSON_CreateArray();
  for (int i = 0; i < 1001; i++) {
    char id[32];
    snprintf(id, sizeof id, "add-%d", i);
    cJSON_AddItemToObject(lib, id, item(id, "movie", 0, OLD, OLD, 0, 0, ""));
  }
  for (int i = 0; i < 1200; i++) {
    char id[32], row[160];
    snprintf(id, sizeof id, "both-%d", i);
    snprintf(row, sizeof row, "{\"content_id\":\"%s\",\"content_type\":\"movie\"}", id);
    cJSON_AddItemToArray(remote, J(row));
    cJSON_AddItemToObject(lib, id, item(id, "movie", i >= 600, i >= 600 ? NEW : OLD, OLD, 0, 0, ""));
  }
  cJSON *ids = cJSON_CreateArray();
  for (int i = 0; i < 1200; i++) {
    char id[32];
    snprintf(id, sizeof id, "both-%d", i);
    cJSON_AddItemToArray(ids, cJSON_CreateString(id));
  }
  NmIn in = base(lib, remote, e, e);
  in.prevIds = ids;
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.nPushLib == 3 && count_in(o.pushLib, o.nPushLib, "p_items") == 1001,
        "only the new titles go up, 500 a request, each with the device's id");
  CHECK(o.nDelLib == 2 && o.nLibDel == 600 && count_in(o.delLib, o.nDelLib, "p_keys") == 600,
        "the removals too, and never the rows that are the same on both sides");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(remote);
  cJSON_Delete(ids);
  cJSON_Delete(e);
}
static cJSON *detailed(const char *id) {
  cJSON *l = item(id, "movie", 0, OLD, OLD, 0, 0, "");
  cJSON_AddStringToObject(l, "description", "Ours");
  cJSON_DeleteItemFromObject(l, "year");
  cJSON_AddStringToObject(l, "year", "2026");
  cJSON_AddNumberToObject(l, "imdbRating", 9.2);
  cJSON_AddItemToObject(l, "genres", J("[\"Action\",\"Thriller\"]"));
  cJSON_AddStringToObject(l, "addonBaseUrl", "https://a.example");
  return l;
}
static void t_library_details(void) { /* an empty or broken detail there is filled from here; a good one stays */
  cJSON *lib = obj_with(detailed("tt1")), *e = J("[]"),
        *remote = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"T\",\"description\":\"\","
                    "\"release_info\":\"\\u0003\\u0001\\u00FA\",\"imdb_rating\":null,\"genres\":[],"
                    "\"addon_base_url\":null,\"added_at\":1700000000000}]");
  NmIn in = base(lib, remote, e, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(o.nLib == 1, "a row without its details is sent");
  cJSON *b = o.nPushLib ? J(o.pushLib[0]) : NULL;
  const cJSON *r = cJSON_GetArrayItem(js_arr(b, "p_items"), 0);
  CHECK(!strcmp(js_str(r, "description", ""), "Ours") && !strcmp(js_str(r, "release_info", ""), "2026") &&
            js_num(r, "imdb_rating", 0) == 9.2 && cJSON_GetArraySize(js_arr(r, "genres")) == 2 &&
            !strcmp(js_str(r, "addon_base_url", ""), "https://a.example"),
        "with every detail known here");
  CHECK(js_num(r, "added_at", 0) == 1700000000000., "and the time it was saved there");
  cJSON_Delete(b);
  nm_out_free(&o);
  cJSON_Delete(remote);
  remote = J("[{\"content_id\":\"tt1\",\"content_type\":\"movie\",\"name\":\"T\",\"description\":\"Theirs\","
             "\"release_info\":\"2021\",\"imdb_rating\":8.1,\"genres\":[\"Drama\"],\"addon_base_url\":\"https://b.example\"}]");
  in = base(lib, remote, e, e);
  nm_merge(&in, &o);
  CHECK(!o.nPushLib, "a complete row is left as it is");
  nm_out_free(&o);
  cJSON_Delete(remote);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
static void t_big(void) { /* linear: 20000 rows against a library of 20000 */
  cJSON *lib = cJSON_CreateObject(), *rl = cJSON_CreateArray(), *e = J("[]");
  for (int i = 0; i < 20000; i++) {
    char b[160];
    snprintf(b, sizeof b, "{\"content_id\":\"tt%d\",\"content_type\":\"movie\",\"name\":\"x\"}", i);
    cJSON_AddItemToArray(rl, J(b));
    snprintf(b, sizeof b, "tt%d", i);
    cJSON_AddItemToObject(lib, b, item(b, "movie", 0, OLD, OLD, 0, 0, ""));
  }
  NmIn in = base(lib, rl, e, e);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(cJSON_GetArraySize(o.libIds) == 20000, "a big library merges whole");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rl);
  cJSON_Delete(e);
}
static void t_absurd(void) { /* numbers and dates of any size: no overflow, no garbage out (run with UBSan) */
  char iso[40];
  nm_ms_iso(1e308, iso, sizeof iso);
  CHECK(!strcmp(iso, "9999-12-31T23:59:59.000Z"), "a time far past year 9999 stops at its end");
  nm_ms_iso(-1e308, iso, sizeof iso);
  CHECK(!strcmp(iso, "0001-01-01T00:00:00.000Z"), "a time far before year 1 stops at its start");
  nm_ms_iso(0.0 / 0.0, iso, sizeof iso);
  CHECK(!strcmp(iso, "1970-01-01T00:00:00.000Z"), "NaN is the epoch");
  nm_ms_iso(1790000000000.0, iso, sizeof iso);
  CHECK(!strcmp(iso, "2026-09-21T14:13:20.000Z"), "a plain time is still a date");
  nm_ms_iso(2147483648000., iso, sizeof iso);
  CHECK(!strcmp(iso, "2038-01-19T03:14:08.000Z"), "output just beyond signed 32-bit seconds");
  nm_ms_iso(-2147483649000., iso, sizeof iso);
  CHECK(!strcmp(iso, "1901-12-13T20:45:51.000Z"), "output just below signed 32-bit seconds");
  cJSON *date = cJSON_CreateString("2038-01-19T03:14:08.000Z");
  CHECK(nm_row_ms(date) == 2147483648000., "input just beyond signed 32-bit seconds");
  cJSON_Delete(date);
  date = cJSON_CreateString("2026-01-01T00:00:99999999999Z");
  CHECK(nm_row_ms(date) == 0, "oversized timestamp fields are rejected");
  cJSON_Delete(date);
  /* the ends of the supported range, and the leap-day rules, without a time_t on the way (32-bit targets) */
  date = cJSON_CreateString("9999-12-31T23:59:59Z");
  CHECK(nm_row_ms(date) == 253402300799000., "the last second of year 9999 is read");
  cJSON_Delete(date);
  date = cJSON_CreateString("0001-01-01T00:00:00Z");
  CHECK(nm_row_ms(date) == -62135596800000., "the first second of year 1 is read");
  cJSON_Delete(date);
  date = cJSON_CreateString("2000-02-29T00:00:00Z");
  CHECK(nm_row_ms(date) == 951782400000., "29 February 2000 exists");
  cJSON_Delete(date);
  const char *no_day[] = { "1900-02-29T00:00:00Z", "2100-02-29T00:00:00Z", "2026-04-31T00:00:00Z",
                           "2026-13-01T00:00:00Z", "2026-00-10T00:00:00Z", "0000-01-01T00:00:00Z",
                           "2026-01-01T25:00:00Z", "2026-01-01T00:60:00Z" };
  for (size_t i = 0; i < sizeof no_day / sizeof no_day[0]; i++) {
    date = cJSON_CreateString(no_day[i]);
    CHECK(nm_row_ms(date) == 0, no_day[i]);
    cJSON_Delete(date);
  }
  nm_ms_iso(253402300799000., iso, sizeof iso);
  CHECK(!strcmp(iso, "9999-12-31T23:59:59.000Z"), "the last second of year 9999 is written");
  nm_ms_iso(-62135596800000., iso, sizeof iso);
  CHECK(!strcmp(iso, "0001-01-01T00:00:00.000Z"), "the first second of year 1 is written");
  nm_ms_iso(951782400000., iso, sizeof iso);
  CHECK(!strcmp(iso, "2000-02-29T00:00:00.000Z"), "29 February 2000 is written");
  nm_ms_iso(1e308, iso, 8);
  CHECK(strlen(iso) < 8, "a short buffer holds a whole string");
  cJSON *y = cJSON_CreateString("99999999999999-01-01T00:00:00Z"),
        *z = cJSON_CreateString("-2147483648-01-01T00:00:00Z");
  CHECK(nm_row_ms(y) == 0 && nm_row_ms(z) == 0, "a year that does not fit an int is no date");
  cJSON_Delete(y);
  cJSON_Delete(z);
  /* a row newer than this device, whose season, episode and position are enormous */
  cJSON *
      lib = cJSON_CreateObject(),
     *e = J("[]"),
     *rp = J(
         "[{\"content_id\":\"tt9\",\"content_type\":\"series\",\"video_id\":\"\",\"season\":1e30,\"episode\":-1e30,\"position\":1e300,\"duration\":1e300,\"last_watched\":1e308,\"progress_key\":\"tt9_x\"},{\"content_id\":\"tt8\",\"content_type\":\"series\",\"season\":1e30,\"episode\":1e30,\"position\":5,\"duration\":90000}]"),
     *rw = J("[{\"content_id\":\"tt7\",\"content_type\":\"series\",\"season\":1e30,\"episode\":-1e300}]");
  NmIn in = base(lib, e, rp, rw);
  NmOut o;
  nm_merge(&in, &o);
  CHECK(cJSON_GetObjectItem(lib, "tt9") != NULL, "the row with enormous numbers is merged");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(rp);
  cJSON_Delete(rw);
  /* this device's own progress, with a position and an episode out of range, goes up clamped */
  lib = obj_with(item("tt6", "series", 0, NEW, NEW, 1000, 90000, "tt6:99999999999999999999:-99999999999999999999"));
  cJSON *st = cJSON_GetObjectItem(cJSON_GetObjectItem(lib, "tt6"), "state");
  cJSON_ReplaceItemInObject(st, "timeOffset", cJSON_CreateNumber(1e300));
  cJSON_ReplaceItemInObject(st, "duration", cJSON_CreateNumber(1e300));
  in = base(lib, e, e, e);
  nm_merge(&in, &o);
  CHECK(o.pushProg && strstr(o.pushProg, "\"tt6\""), "own progress with enormous numbers is sent");
  nm_out_free(&o);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
/* the pulled pages into rows: whole pages are all taken; one page that does not parse makes the pull unusable */
static void t_pages(void) {
  char *b[4] = { strdup("[{\"content_id\":\"tt1\"},{\"content_id\":\"tt2\"}]"), strdup("[{\"content_id\":\"tt3\"}]"),
                 strdup("[]"), strdup("[{\"content_id\":\"tt1\",\"video_id\":\"tt1\"}]") };
  int kind[4] = { 0, 0, 1, 2 }, again[3];
  cJSON *rows[3];
  CHECK(nm_rows_from_pages(b, kind, 4, rows, again) == 1, "whole pages: usable");
  CHECK(cJSON_GetArraySize(rows[0]) == 3 && cJSON_GetArraySize(rows[1]) == 0 && cJSON_GetArraySize(rows[2]) == 1,
        "each page's rows under its kind, both library pages in one list");
  CHECK(!b[0] && !b[1] && !b[2] && !b[3], "each body freed once read");
  for (int k = 0; k < 3; k++)
    cJSON_Delete(rows[k]);
  char *c[3] = { strdup("[{\"content_id\":\"tt1\"}]"), strdup("[{\"content_id\":\"tt2\",\"na"),
                 strdup("[{\"content_id\":\"tt3\"}]") };
  int ck[3] = { 0, 0, 2 };
  CHECK(nm_rows_from_pages(c, ck, 3, rows, again) == 0, "a page cut short: the pull is not to be merged");
  CHECK(!c[0] && !c[1] && !c[2], "and every body is freed all the same");
  for (int k = 0; k < 3; k++)
    cJSON_Delete(rows[k]);
  char *d[1] = { strdup("{\"message\":\"not a list\"}") };
  int dk[1] = { 1 };
  CHECK(nm_rows_from_pages(d, dk, 1, rows, again) == 0, "an object where a list was expected: not merged");
  for (int k = 0; k < 3; k++)
    cJSON_Delete(rows[k]);
}
/* rows of one date in another order for each page: some come twice, and as many not at all */
static void t_short_pull(void) {
  char *b[4] = { strdup("[{\"id\":\"a\",\"content_id\":\"tt1\"},{\"id\":\"b\",\"content_id\":\"tt2\"}]"),
                 strdup("[{\"id\":\"b\",\"content_id\":\"tt2\"}]"),
                 strdup("[{\"id\":\"a\",\"content_id\":\"tt9\",\"season\":1,\"episode\":1,\"watched_at\":1000}]"),
                 strdup("[{\"id\":\"a\",\"content_id\":\"tt9\",\"season\":1,\"episode\":1,\"watched_at\":1000}]") };
  int kind[4] = { 0, 0, 2, 2 }, again[3];
  cJSON *rows[3];
  CHECK(nm_rows_from_pages(b, kind, 4, rows, again) == 1 && again[0] == 1 && !again[1] && again[2] == 1,
        "a row that comes twice is told");
  CHECK(cJSON_GetArraySize(rows[0]) == 2 && cJSON_GetArraySize(rows[2]) == 1, "and there once");
  /* tt3 and 1:2 did not come; tt4 and 1:4 were taken out here since; tt5 and 1:3 are new here */
  cJSON *nine = item("tt9", "series", 0, OLD, OLD, 0, 0, "tt9:1:2"), *s = cJSON_GetObjectItem(nine, "state");
  cJSON_AddItemToObject(s, "nvEps", J("[\"1:1\",\"1:2\",\"1:3\"]"));
  cJSON_ReplaceItemInObject(nine, "_mtime", cJSON_CreateString(OLD));
  cJSON *lib = obj_with(nine), *e = J("[]");
  cJSON_AddItemToObject(lib, "tt1", item("tt1", "movie", 0, OLD, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib, "tt2", item("tt2", "movie", 0, OLD, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib, "tt3", item("tt3", "movie", 0, OLD, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib, "tt4", item("tt4", "movie", 1, NEW, OLD, 0, 0, ""));
  cJSON_AddItemToObject(lib, "tt5", item("tt5", "movie", 0, NEW, OLD, 0, 0, ""));
  NmIn in = base(lib, rows[0], e, rows[2]);
  NmOut o, next;
  in.tell = 1;
  in.libShort = in.watShort = 1;
  in.prevIds = J("[\"tt1\",\"tt2\",\"tt3\",\"tt4\",\"tt9\"]");
  in.prevLocalIds = J("[\"tt1\",\"tt2\",\"tt3\",\"tt4\",\"tt9\"]");
  in.prevW = J("[\"tt9|1|1\",\"tt9|1|2\",\"tt9|1|4\"]");
  nm_merge(&in, &o);
  CHECK(!js_bool(cJSON_GetObjectItem(lib, "tt3"), "removed", 1), "a title that did not come stays");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(s, "nvEps")) == 3 && !js_obj(nine, "_wetrakrTell"),
        "so does an episode's mark, and WeTrakr is told nothing");
  CHECK(o.nLib == 1 && strstr(o.pushLib[0], "tt5") && !o.nLibDel, "only the title that is new here goes up");
  CHECK(o.nW == 1 && strstr(o.pushW, "\"episode\":3"), "and the mark that is");
  /* the next one is whole: what was not seen counts now */
  cJSON *lib2 = J(
      "[{\"id\":\"a\",\"content_id\":\"tt1\"},{\"id\":\"b\",\"content_id\":\"tt2\"},{\"id\":\"d\",\"content_id\":\"tt4\"},{\"id\":\"e\",\"content_id\":\"tt5\"},{\"id\":\"f\",\"content_id\":\"tt9\"}]");
  cJSON *wat2 = J(
      "[{\"id\":\"a\",\"content_id\":\"tt9\",\"season\":1,\"episode\":1,\"watched_at\":1000},{\"id\":\"c\",\"content_id\":\"tt9\",\"season\":1,\"episode\":3,\"watched_at\":1000}]");
  NmIn in2 = base(lib, lib2, e, wat2);
  in2.prevIds = o.libIds;
  in2.prevLocalIds = o.libLocalIds;
  in2.prevW = o.wKeys;
  nm_merge(&in2, &next);
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt3"), "removed", 0), "really removed there: seen by the next whole one");
  CHECK(js_bool(cJSON_GetObjectItem(lib, "tt4"), "removed", 0) && next.nLibDel == 1, "removed here: told there then");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(s, "nvEps")) == 2, "and the mark taken back there goes");
  nm_out_free(&next);
  nm_out_free(&o);
  cJSON_Delete((cJSON *)in.prevIds);
  cJSON_Delete((cJSON *)in.prevLocalIds);
  cJSON_Delete((cJSON *)in.prevW);
  for (int k = 0; k < 3; k++)
    cJSON_Delete(rows[k]);
  cJSON_Delete(lib2);
  cJSON_Delete(wat2);
  cJSON_Delete(lib);
  cJSON_Delete(e);
}
/* a title changed here while the sync ran keeps its own state; what another device did still reaches WeTrakr, but for
   what was settled here meanwhile */
static void t_told_into_live(void) {
  cJSON *merged = J("{\"_wetrakrTell\":{\"at\":500,\"film\":7,\"had\":0,\"gone\":0,\"saved\":500,"
                    "\"eps\":{\"1:1\":5,\"1:2\":6},\"undo\":{\"episode:2:1\":[\"9\"],\"episode:2:2\":[\"8\"]}}}"),
        *live = J("{\"_wetrakrTell\":{\"at\":400,\"settled\":1,\"eps\":{\"1:9\":4}},"
                  "\"state\":{\"nvMine\":{\"1:2\":-200,\"2:2\":300,\"film\":90}}}");
  nm_tell_into_live(live, merged, 100, 501);
  const cJSON *n = cJSON_GetObjectItem(live, "_wetrakrTell");
  CHECK(js_num(n, "at", 0) == 400, "notes of an earlier sync are not taken again");
  nm_tell_into_live(live, merged, 100, 500);
  const cJSON *eps = cJSON_GetObjectItem(n, "eps"), *undo = cJSON_GetObjectItem(n, "undo");
  CHECK(js_num(n, "at", 0) == 500 && !cJSON_GetObjectItem(n, "settled"), "the note is there, to be looked at");
  CHECK(js_num(eps, "1:1", 0) == 5 && js_num(eps, "1:9", 0) == 4 && !cJSON_GetObjectItem(eps, "1:2"),
        "the marks made there, without the one taken off here since");
  CHECK(cJSON_GetObjectItem(undo, "episode:2:1") && !cJSON_GetObjectItem(undo, "episode:2:2"),
        "and those taken off there, without the one marked here since");
  CHECK(js_num(n, "film", 0) == 7 && js_num(n, "saved", 0) == 500, "(what was settled before the sync does not count)");
  cJSON_AddNumberToObject(live, "nvSaved", -300);
  cJSON_DeleteItemFromObject((cJSON *)n, "saved");
  nm_tell_into_live(live, merged, 100, 500);
  CHECK(!cJSON_GetObjectItem(n, "saved"), "taken out here since: not told as saved");
  cJSON_Delete(merged);
  cJSON_Delete(live);
}
/* an episode marked watched on the phone while this device plays the series: it stays there, comes here, and WeTrakr is
   told of it, though the title changed here during the sync */
static void t_marked_there_played_here(void) {
  cJSON *
      lib = obj_with(item("tt2", "series", 0, NEW, NEW, 6e5, 3e6, "tt2:1:5")),
     *e = J("[]"), *keys = J("[\"tt2|1|1\"]"), *rl = J("[{\"content_id\":\"tt2\",\"content_type\":\"series\"}]"),
     *rw = J(
         "[{\"content_id\":\"tt2\",\"content_type\":\"series\",\"season\":1,\"episode\":1,\"watched_at\":5},"
         "{\"content_id\":\"tt2\",\"content_type\":\"series\",\"season\":1,\"episode\":4,\"watched_at\":1790000005000}]");
  cJSON *l = cJSON_GetObjectItem(lib, "tt2"), *s = cJSON_GetObjectItem(l, "state");
  cJSON_AddItemToObject(s, "nvEps", J("[\"1:1\"]"));
  cJSON_AddNumberToObject(l, "nvAt", LAST + 1000);
  cJSON_AddNumberToObject(s, "nvPlayed", LAST + 1000);
  cJSON *live = cJSON_Duplicate(lib, 1), *ll = cJSON_GetObjectItem(live, "tt2"), *ls = cJSON_GetObjectItem(ll, "state");
  cJSON_ReplaceItemInObject(ll, "nvAt", cJSON_CreateNumber(LAST + 9000)); /* (the player saved its place meanwhile) */
  cJSON_ReplaceItemInObject(ls, "timeOffset", cJSON_CreateNumber(7e5));
  NmIn in = base(lib, rl, e, rw);
  in.prevIds = in.prevLocalIds = J("[\"tt2\"]");
  in.prevW = keys;
  in.tell = 1;
  NmOut o, next;
  nm_merge(&in, &o);
  CHECK(!o.delW && !o.pushW, "the phone's mark is not taken off there");
  nm_into_live(ll, l, LAST + 5000);
  nm_tell_into_live(ll, l, LAST + 5000, NOW);
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(ls, "nvEps")) == 2, "it is watched here too");
  CHECK(js_num(ls, "timeOffset", 0) == 7e5, "and the place played to since stays");
  CHECK(js_num(cJSON_GetObjectItem(cJSON_GetObjectItem(ll, "_wetrakrTell"), "eps"), "1:4", 0) == 1790000005000.0,
        "WeTrakr is told, with its day");
  in.lib = live;
  in.prevW = o.wKeys;
  in.last = LAST + 5000;
  nm_merge(&in, &next);
  CHECK(!next.delW && !next.pushW && next.nProg == 0 && !next.nTold, "nothing to put right at the next sync");
  nm_out_free(&next);
  nm_out_free(&o);
  cJSON_Delete((cJSON *)in.prevIds);
  cJSON_Delete(lib);
  cJSON_Delete(live);
  cJSON_Delete(rl);
  cJSON_Delete(rw);
  cJSON_Delete(e);
  cJSON_Delete(keys);
}
int main(void) {
  t_marked_there_played_here();
  t_told_into_live();
  t_short_pull();
  t_told();
  t_told_saved();
  t_told_undone();
  t_pull_new_title();
  t_removed_here_stays();
  t_unconfirmed_save();
  t_long_id();
  t_long_id_back();
  t_remove_before_confirmation();
  t_partial_pull();
  t_removed_on_phone();
  t_other_type_stays();
  t_one_id_two_types();
  t_shrink_refused();
  t_import_undone();
  t_capped_no_push();
  t_progress_down();
  t_progress_up();
  t_unwatched_stays();
  t_progress_anime();
  t_hidden_goes_up();
  t_progress_finished();
  t_progress_finished_sent_again();
  t_progress_watched_since();
  t_watched();
  t_watched_up();
  t_watched_dates();
  t_watched_push_failed();
  t_removal_retried();
  t_unwatched_retried();
  t_watched_capped();
  t_library_batches();
  t_library_details();
  t_big();
  t_absurd();
  t_pages();
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
