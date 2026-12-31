/* core/partysync.c and core/party.c: the data and rules against the shapes Nuvio's clients exchange, then whole
   parties: two or three devices (each a Party with a fake player), a fake Supabase (the RPCs and a Realtime channel
   that relays broadcasts and presence) and a clock the test moves, with latency and with device clocks that disagree.
   The server's answers are written from what NuvioTV and NuvioTVSmart send and expect (NuvioMedia/NuvioTV 7834d93,
   NuvioTVSmart aeb171a); Nuvio's own server was never asked, so this proves the logic is consistent, not that it is
   accepted there. Run by tests/party/run.sh. */
#include "../../src/core/partysync.c"
#include "../../src/core/realtime.c"
#include "../../src/core/party.c"
#include <assert.h>
#include <unistd.h>

static int fails;
static void verdict(const char *what, int ok) {
  printf("  %-66s %s\n", what, ok ? "ok" : "FAIL");
  if (!ok)
    fails++;
}

/* ===================================================================================================== */
/* the data                                                                                              */
/* ===================================================================================================== */
static void unit_tests(void) {
  char code[8], fmt[10];
  party_code_normalize("ab-c d2e3", code);
  verdict("a code is upper-cased and cleaned (6 kept)", !strcmp(code, "ABCD2E"));
  party_code_normalize("a0O1Il", code);
  verdict("0, O, 1 and I are not in the alphabet (l is: L)", !strcmp(code, "AL"));
  verdict("valid: six characters, spaces and dashes between",
          party_code_valid("abc 234") && party_code_valid("ABC-234") && !party_code_valid("ABC23") &&
              !party_code_valid("ABC2345") && !party_code_valid("ABC23!") && !party_code_valid(""));
  party_code_format("abc234", fmt);
  verdict("formatted as ABC 234", !strcmp(fmt, "ABC 234"));
  verdict("an invite link gives its code",
          party_code_from_invite("nuvio://party/abc234", code) && !strcmp(code, "ABC234") &&
              party_code_from_invite("https://nuvio.tv/party/XYZ789?x=1", code) && !strcmp(code, "XYZ789") &&
              party_code_from_invite("  k7m 2np ", code) && !strcmp(code, "K7M2NP"));
  verdict("a link with a bad code gives none", !party_code_from_invite("https://nuvio.tv/party/ABC", code) &&
                                                   !party_code_from_invite("https://example.com/", code) &&
                                                   !party_code_from_invite(NULL, code));

  /* the media key */
  char key[PARTY_KEY];
  party_key_of("Series", "tt0944947", 1, 2, key);
  verdict("a media key is type|id|season|episode, type lower-cased", !strcmp(key, "series|tt0944947|1|2"));
  party_key_of("movie", "tt0111161", -1, -1, key);
  verdict("a film's key has empty season and episode", !strcmp(key, "movie|tt0111161||"));
  party_key_of("series", "x", 0, 5, key);
  verdict("season 0 (specials) is a season", !strcmp(key, "series|x|0|5"));

  /* a snapshot as Nuvio's server sends it (what NuvioTV's PartySnapshot reads) */
  const char *snap =
      "{\"party\":{\"id\":\"8a1f\",\"code\":\"K7M2NP\",\"host_member_id\":\"m-host\",\"host_only\":false,\"max_members\":3,"
      "\"media\":{\"type\":\"series\",\"meta_id\":\"tt0944947\",\"meta_type\":\"series\",\"video_id\":\"tt0944947:1:2\","
      "\"season\":1,\"episode\":2,\"title\":\"Game of Thrones\",\"episode_title\":\"The Kingsroad\",\"poster\":\"https://x/p.jpg\","
      "\"source\":{\"info_hash\":\"ABCDEF0123456789ABCDEF0123456789ABCDEF01\",\"file_idx\":3,\"filename\":\"GoT.S01E02.mkv\","
      "\"video_size\":1234567890,\"binge_group\":\"torrentio|1080p\",\"name\":\"Torrentio 1080p\"}},"
      "\"playback\":{\"seq\":5,\"member_id\":\"m-host\",\"paused\":false,\"position_ms\":61000,\"rate\":1.0,\"at\":1700000000123,"
      "\"media_key\":\"series|tt0944947|1|2\",\"waiting\":false}},"
      "\"members\":[{\"id\":\"m-host\",\"display_name\":\"Anna\",\"avatar_url\":null,\"avatar_color\":\"#FF8800\"},"
      "{\"id\":\"m-2\",\"display_name\":\"Ben\",\"avatar_url\":\"https://s/x.png\"}],\"member_id\":\"m-2\","
      "\"server_time_ms\":1700000000500,\"future_field\":{\"a\":1}}";
  PartySnapshot s;
  verdict("the snapshot parses", party_snapshot_parse(snap, strlen(snap), &s) && s.hasParty && !strcmp(s.id, "8a1f") &&
                                     !strcmp(s.code, "K7M2NP") && !strcmp(s.hostMemberId, "m-host") &&
                                     s.maxMembers == 3 && !strcmp(s.memberId, "m-2") &&
                                     s.serverTimeMs == 1700000000500LL && s.error[0] == 0);
  verdict("... its media", !strcmp(s.media.metaId, "tt0944947") && s.media.season == 1 && s.media.episode == 2 &&
                               !strcmp(s.media.episodeTitle, "The Kingsroad") && s.media.hasSource &&
                               s.media.source.fileIdx == 3 && s.media.source.videoSize == 1234567890LL);
  verdict("... its playback", s.hasPlayback && s.playback.seq == 5 && !s.playback.paused &&
                                  s.playback.positionMs == 61000 && s.playback.at == 1700000000123LL &&
                                  s.playback.hasMediaKey && !s.playback.waiting);
  verdict("... its members (an avatar_color kept, a missing one empty)",
          s.nMembers == 2 && !strcmp(s.members[0].name, "Anna") && !strcmp(s.members[0].color, "#FF8800") &&
              s.members[1].color[0] == 0);
  const char *err = "{\"error\":\"party_full\"}";
  verdict("an error snapshot",
          party_snapshot_parse(err, strlen(err), &s) && !s.hasParty && !strcmp(s.error, "party_full"));
  verdict("not JSON is not a snapshot", !party_snapshot_parse("oops", 4, &s) && !party_snapshot_parse("[1]", 3, &s) &&
                                            !party_snapshot_parse("", 0, &s));
  const char *prev =
      "{\"media\":{\"type\":\"movie\",\"meta_id\":\"tt1\",\"meta_type\":\"movie\",\"title\":\"X\"},\"host\":{\"id\":\"h\",\"display_name\":\"Anna\"},\"members\":2,\"max_members\":3}";
  PartyPreview pv;
  verdict("a preview parses", party_preview_parse(prev, strlen(prev), &pv) && pv.hasMedia &&
                                  !strcmp(pv.hostName, "Anna") && pv.members == 2 && pv.maxMembers == 3);

  /* what is sent looks like what Nuvio's apps send (no nulls, snake_case, the title always) */
  char vid[80];
  PartyMedia episode = { .metaType = "series", .metaId = "tt1", .season = 0, .episode = 4 };
  verdict("a missing video id uses the season and episode", party_video_id(&episode, vid, sizeof vid) &&
          !strcmp(vid, "tt1:0:4") && !party_video_id(&episode, vid, 4));
  strcpy(episode.videoId, "kitsu:123:4");
  verdict("an explicit addon id wins", party_video_id(&episode, vid, sizeof vid) && !strcmp(vid, "kitsu:123:4"));
  strcpy(episode.videoId, "https://example.org/file");
  verdict("a guest never resolves an invite URL as a video id", !party_video_id(&episode, vid, sizeof vid));
  PartyMedia m;
  memset(&m, 0, sizeof m);
  snprintf(m.type, sizeof m.type, "movie");
  snprintf(m.metaId, sizeof m.metaId, "tt1");
  snprintf(m.metaType, sizeof m.metaType, "movie");
  m.season = m.episode = -1;
  m.source.fileIdx = -1;
  m.source.videoSize = -1;
  cJSON *j = party_media_json(&m);
  char *t = cJSON_PrintUnformatted(j);
  verdict("a media with nothing optional",
          !strcmp(t, "{\"type\":\"movie\",\"meta_id\":\"tt1\",\"meta_type\":\"movie\",\"title\":\"\"}"));
  free(t);
  cJSON_Delete(j);
  m.hasSource = 1;
  snprintf(m.source.infoHash, sizeof m.source.infoHash, "abc");
  m.source.fileIdx = 0;
  j = party_media_json(&m);
  t = cJSON_PrintUnformatted(j);
  verdict("a source with a hash and a file index (0 is a value)",
          strstr(t, "\"source\":{\"info_hash\":\"abc\",\"file_idx\":0}") != NULL);
  free(t);
  cJSON_Delete(j);
  PartyPlayback pb;
  memset(&pb, 0, sizeof pb);
  pb.seq = 3;
  snprintf(pb.memberId, sizeof pb.memberId, "m1");
  pb.positionMs = 5000;
  pb.rate = 1.0f;
  pb.at = 1700000000000LL;
  pb.hasMediaKey = 1;
  snprintf(pb.mediaKey, sizeof pb.mediaKey, "movie|tt1||");
  j = party_playback_json(&pb);
  t = cJSON_PrintUnformatted(j);
  verdict(
      "a playback state, field for field",
      !strcmp(
          t,
          "{\"seq\":3,\"member_id\":\"m1\",\"paused\":false,\"position_ms\":5000,\"rate\":1,\"at\":1700000000000,\"media_key\":\"movie|tt1||\",\"waiting\":false}"));
  free(t);
  cJSON_Delete(j);
  PartyPlayback back;
  j = cJSON_Parse("{\"seq\":9,\"paused\":true,\"position_ms\":100,\"rate\":1.25,\"at\":5}");
  verdict("a state with no member or key (an older writer)", party_playback_parse(j, &back) && back.seq == 9 &&
                                                                 back.paused && !back.hasMediaKey &&
                                                                 back.memberId[0] == 0 && back.rate == 1.25f);
  cJSON_Delete(j);
  j = cJSON_Parse("{\"seq\":9,\"paused\":true}");
  verdict("a state with no position is refused", !party_playback_parse(j, &back));
  cJSON_Delete(j);
  j = cJSON_Parse("{\"seq\":9,\"paused\":false,\"position_ms\":100,\"rate\":50,\"at\":5}");
  verdict("a speed past 4x is taken as 4x", party_playback_parse(j, &back) && back.rate == 4.0f);
  cJSON_Delete(j);
  j = cJSON_Parse("{\"seq\":9,\"paused\":false,\"position_ms\":1e300,\"at\":5}");
  verdict("a position no clock can hold is refused", !party_playback_parse(j, &back));
  cJSON_Delete(j);
  PartyMedia big;
  j = cJSON_Parse("{\"type\":\"series\",\"meta_id\":\"tt1\",\"meta_type\":\"series\",\"season\":1e20,\"episode\":2,"
                  "\"source\":{\"file_idx\":-7,\"video_size\":1e300}}");
  verdict("out-of-range numbers in a media are left out",
          party_media_parse(j, &big) && big.season == -1 && big.episode == 2 && big.source.fileIdx == -1 &&
              big.source.videoSize == -1);
  cJSON_Delete(j);
  PartyPresence pr;
  j = cJSON_Parse("{\"member_id\":\"m2\",\"status\":\"behind\",\"media_key\":\"movie|tt1||\",\"behind_ms\":15000}");
  verdict("a presence",
          party_presence_parse(j, &pr) && pr.status == PM_BEHIND && pr.behindMs == 15000 && pr.hasMediaKey);
  cJSON_Delete(j);
  j = cJSON_Parse("{\"member_id\":\"m2\",\"status\":\"somethingnew\"}");
  verdict("an unknown status is browsing",
          party_presence_parse(j, &pr) && pr.status == PM_BROWSING && pr.behindMs == -1);
  cJSON_Delete(j);

  /* the rules */
  PartyPlayback a;
  memset(&a, 0, sizeof a);
  a.positionMs = 10000;
  a.rate = 1.0f;
  a.at = 1000000;
  verdict("expected: position + elapsed * rate", party_expected_ms(&a, 1004000, 0) == 14000);
  a.rate = 2.0f;
  verdict("... at double speed", party_expected_ms(&a, 1004000, 0) == 18000);
  verdict("... clamped to the duration", party_expected_ms(&a, 1004000, 15000) == 15000);
  verdict("... never before the start, a clock that reads earlier counts as no time",
          party_expected_ms(&a, 900000, 0) == 10000);
  a.paused = 1;
  verdict("... paused: where it stopped", party_expected_ms(&a, 1999999, 0) == 10000);
  PartyPlayback b = a;
  b.seq = 2;
  a.seq = 1;
  snprintf(a.memberId, sizeof a.memberId, "m1");
  snprintf(b.memberId, sizeof b.memberId, "m1");
  verdict("newer: the higher seq", party_is_newer(&b, &a) && !party_is_newer(&a, &b) && party_is_newer(&a, NULL));
  b.seq = 1;
  snprintf(b.memberId, sizeof b.memberId, "m2");
  verdict("newer: equal seq, the higher member id",
          party_is_newer(&b, &a) && !party_is_newer(&a, &b) && !party_is_newer(&a, &a));
  PartyPlayback pl;
  memset(&pl, 0, sizeof pl);
  pl.rate = 1.0f;
  double v;
  verdict("in sync under 250 ms", party_correction(10100, 10000, &pl, 0, &v) == PC_INSYNC);
  verdict("a nudge over 250 ms: slower when ahead",
          party_correction(10300, 10000, &pl, 0, &v) == PC_NUDGE && fabs(v - 0.95) < 1e-6);
  verdict("a nudge over 250 ms: faster when behind",
          party_correction(9700, 10000, &pl, 0, &v) == PC_NUDGE && fabs(v - 1.05) < 1e-6);
  verdict("a nudge keeps going down to 80 ms, and stops under",
          party_correction(10100, 10000, &pl, 1, &v) == PC_NUDGE &&
              party_correction(10060, 10000, &pl, 1, &v) == PC_INSYNC);
  verdict("a seek over 1.5 s", party_correction(11600, 10000, &pl, 0, &v) == PC_SEEK && v == 10000);
  verdict("... exactly 1.5 s is still a nudge", party_correction(11500, 10000, &pl, 0, &v) == PC_NUDGE);
  pl.rate = 1.5f;
  verdict("a nudge is on the party's own speed",
          party_correction(10300, 10000, &pl, 0, &v) == PC_NUDGE && fabs(v - 1.425) < 1e-6);
  pl.paused = 1;
  verdict("paused: only a seek past 500 ms", party_correction(10400, 10000, &pl, 0, &v) == PC_INSYNC &&
                                                 party_correction(10600, 10000, &pl, 0, &v) == PC_SEEK);
  PartyPlayback p1, p2;
  memset(&p1, 0, sizeof p1);
  p1.rate = 1.0f;
  p1.positionMs = 1000;
  p1.at = 100;
  p2 = p1;
  p2.paused = 1;
  p2.at = 200;
  p2.positionMs = 1100;
  verdict("a pause is noted", party_action_of(&p1, &p2) == PN_PAUSED && party_action_of(&p2, &p1) == PN_RESUMED);
  p2 = p1;
  p2.rate = 1.5f;
  p2.at = 200;
  p2.positionMs = 1100;
  verdict("a speed change is noted", party_action_of(&p1, &p2) == PN_SPEED);
  p2 = p1;
  p2.at = 200;
  p2.positionMs = 1100;
  verdict("a state that only continues says nothing", party_action_of(&p1, &p2) == PN_NONE);
  p2.positionMs = 60000;
  verdict("a jump over 2 s is a seek", party_action_of(&p1, &p2) == PN_SEEKED);
  p2.waiting = 1;
  verdict("a wait is not noted", party_action_of(&p1, &p2) == PN_NONE);
  verdict("reported gap: nearest 5 s, at least 5 s",
          party_reported_gap_ms(1000) == 5000 && party_reported_gap_ms(7400) == 5000 &&
              party_reported_gap_ms(7600) == 10000 && party_reported_gap_ms(-5) == 5000);
  verdict("own seek: far back is behind, then catch-up or blocked",
          party_own_seek(1000, 60000, 0) == OS_BEHIND && party_own_seek(59000, 60000, 1) == OS_CATCH_UP &&
              party_own_seek(59000, 60000, 0) == OS_BLOCKED);
  verdict("rejoin within 2 s while playing",
          party_should_rejoin(1500, 1) && !party_should_rejoin(2500, 1) && !party_should_rejoin(100, 0));

  /* coordinator and waiting */
  PartyView view;
  memset(&view, 0, sizeof view);
  snprintf(view.self, sizeof view.self, "m2");
  snprintf(view.host, sizeof view.host, "m1");
  snprintf(view.mediaKey, sizeof view.mediaKey, "movie|tt1||");
  snprintf(view.members[0].id, PARTY_ID, "m1");
  snprintf(view.members[1].id, PARTY_ID, "m2");
  snprintf(view.members[2].id, PARTY_ID, "m3");
  view.nMembers = 3;
  verdict("coordinator: the host when it is not here is not, so the first member here",
          !strcmp(party_coordinator(&view), "m2"));
  view.hostOnly = 1;
  verdict("... in a host-only room the host, here or not", !strcmp(party_coordinator(&view), "m1"));
  view.hostOnly = 0;
  snprintf(view.presence[0].memberId, PARTY_ID, "m1");
  view.nPresence = 1;
  verdict("... the host once it is here", !strcmp(party_coordinator(&view), "m1"));
  view.presence[0].status = PM_LOADING;
  view.presence[0].hasMediaKey = 1;
  snprintf(view.presence[0].mediaKey, PARTY_KEY, "movie|tt1||");
  snprintf(view.presence[1].memberId, PARTY_ID, "m3");
  view.presence[1].status = PM_BUFFERING;
  view.presence[1].hasMediaKey = 1;
  snprintf(view.presence[1].mediaKey, PARTY_KEY, "movie|tt2||");
  view.nPresence = 2;
  const char *ids[4];
  verdict("waiting: loading or buffering with the party's film only",
          party_waiting_ids(&view, NULL, 0, ids, 4) == 1 && !strcmp(ids[0], "m1"));
  const char *ign[] = { "m1" };
  verdict("... not the ignored", party_waiting_ids(&view, ign, 1, ids, 4) == 0);

  /* the host's stream */
  PartySource src;
  memset(&src, 0, sizeof src);
  src.fileIdx = -1;
  src.videoSize = -1;
  snprintf(src.infoHash, sizeof src.infoHash, "ABCDEF0123456789ABCDEF0123456789ABCDEF01");
  src.fileIdx = 2;
  verdict("source: the same hash and file",
          party_source_matches(&src, "abcdef0123456789abcdef0123456789abcdef01", 2, ""));
  verdict("source: the same hash, another file",
          !party_source_matches(&src, "abcdef0123456789abcdef0123456789abcdef01", 3, ""));
  verdict("source: the same hash, no file named on this side",
          party_source_matches(&src, "abcdef0123456789abcdef0123456789abcdef01", -1, ""));
  verdict("source: another hash", !party_source_matches(&src, "0000000000000000000000000000000000000000", 2, "x"));
  src.infoHash[0] = 0;
  snprintf(src.filename, sizeof src.filename, " Movie.2020.1080p.mkv ");
  verdict("source: no hash, the file name (any case, trimmed)",
          party_source_matches(&src, NULL, -1, "movie.2020.1080P.MKV") &&
              !party_source_matches(&src, NULL, -1, "other.mkv") && !party_source_matches(&src, NULL, -1, ""));
  verdict("a shareable address",
          party_url_shareable("https://cdn.example.com/v.mp4?t=1") && party_url_shareable("http://example.com:8080/x"));
  verdict("not a private or local address",
          !party_url_shareable("http://localhost/x") && !party_url_shareable("http://127.0.0.1/x") &&
              !party_url_shareable("http://192.168.1.5:8080/x") && !party_url_shareable("http://10.0.0.2/x") &&
              !party_url_shareable("http://172.20.1.1/x") && !party_url_shareable("http://[::1]/x") &&
              !party_url_shareable("http://169.254.169.254/latest") && !party_url_shareable("http://nas.local/x"));
  verdict("not another scheme, nor a login in the address",
          !party_url_shareable("file:///etc/passwd") && !party_url_shareable("ftp://x/y") &&
              !party_url_shareable("http://user:pw@example.com/") && !party_url_shareable("p2p://abcd"));
  verdict("172.32 is public", party_url_shareable("http://172.32.0.1/x"));
}

/* ===================================================================================================== */
/* whole parties                                                                                         */
/* ===================================================================================================== */
#define SRV_BASE 1700000000000LL /* the server's clock when the test starts */
#define NPEER 3
#define STEP 10

static long long NOW; /* the real time, ms: every device's monotonic clock */
static long long LAT = 40; /* one way, ms */

typedef struct Msg {
  long long due;
  int to; /* peer */
  int kind; /* 0 text, 1 open, 2 closed, 3 rpc reply */
  unsigned gen;
  char *text;
  PartyRpcCb cb;
  void *cbud;
  int status;
  struct Msg *next;
} Msg;
static Msg *mq;

typedef struct {
  Party *p;
  char device[PARTY_ID], name[32];
  long long wallOff; /* this device's clock against the real one */
  int asleep; /* nothing of it runs, its monotonic clock included */
  long long slept;
  /* the socket */
  int sockWanted, sockOpen;
  unsigned sockGen;
  int joined; /* the fake server has it on the channel */
  char tracked[256]; /* its presence, as it tracked it */
  char memberKey[PARTY_ID];
  /* the player */
  int open, loading, playing, seeking, ended, rendered, background;
  char key[PARTY_KEY];
  double pos, dur;
  float speed;
  double clockSkew; /* the device plays this much faster than real time */
  long long renderAt, seekAt;
  double seekTo;
  PartyMedia media;
  int noReply; /* RPCs never answered (a dead network) */
  int slowBy; /* the answer to its next RPC takes this much longer */
  int failFor; /* so many of its next RPCs answer with a server error */
  int freeOnMedia; /* the app lets go of the party while it is being told of a film (its player closed) */
  /* what it was told */
  int nJoined, nLeft, nRemoved, nEnded, nMedia, nControl, nNotice, nCaught, nAway;
  int lastAction;
  char lastName[64];
  PartyMedia lastMedia;
  int nSeeks, nRates, nPauses;
} Peer;
static Peer peers[NPEER];

static void queue_msg(long long due, int to, int kind, unsigned gen, const char *text, PartyRpcCb cb, void *cbud,
                      int status) {
  Msg *m = calloc(1, sizeof *m);
  m->due = due;
  m->to = to;
  m->kind = kind;
  m->gen = gen;
  m->text = text ? strdup(text) : NULL;
  m->cb = cb;
  m->cbud = cbud;
  m->status = status;
  Msg **pp = &mq;
  while (*pp && (*pp)->due <= due)
    pp = &(*pp)->next;
  m->next = *pp;
  *pp = m;
}

/* ---- the fake server ---- */
typedef struct {
  char id[16], code[8], host[PARTY_ID];
  int used, ended, hostOnly, max, nm;
  cJSON *media, *playback;
  struct {
    char id[16], dev[PARTY_ID], name[32];
    int in, kicked;
  } m[8];
  int nextMember;
} SParty;
static SParty sps[4];
static int nsp, nextId;
static int srvEnabled = 1;
static long long srv_now(void) {
  return SRV_BASE + NOW;
}
static int peer_of(Party *p) {
  for (int i = 0; i < NPEER; i++)
    if (peers[i].p == p)
      return i;
  return -1;
}
static SParty *sp_by_id(const char *id) {
  for (int i = 0; i < nsp; i++)
    if (!strcmp(sps[i].id, id))
      return &sps[i];
  return NULL;
}
static SParty *sp_by_code(const char *code) {
  for (int i = 0; i < nsp; i++)
    if (!strcmp(sps[i].code, code))
      return &sps[i];
  return NULL;
}
static int sp_member(SParty *sp, const char *id) {
  for (int i = 0; i < sp->nm; i++)
    if (sp->m[i].in && !strcmp(sp->m[i].id, id))
      return i;
  return -1;
}
static int sp_by_device(SParty *sp, const char *dev) {
  for (int i = 0; i < sp->nm; i++)
    if (sp->m[i].in && !strcmp(sp->m[i].dev, dev))
      return i;
  return -1;
}
static cJSON *snapshot_of(SParty *sp, const char *self) {
  cJSON *o = cJSON_CreateObject(), *party = cJSON_AddObjectToObject(o, "party"),
        *members = cJSON_AddArrayToObject(o, "members");
  cJSON_AddStringToObject(party, "id", sp->id);
  cJSON_AddStringToObject(party, "code", sp->code);
  cJSON_AddStringToObject(party, "host_member_id", sp->host);
  cJSON_AddBoolToObject(party, "host_only", sp->hostOnly);
  cJSON_AddNumberToObject(party, "max_members", sp->max);
  cJSON_AddItemToObject(party, "media", cJSON_Duplicate(sp->media, 1));
  cJSON_AddItemToObject(party, "playback", sp->playback ? cJSON_Duplicate(sp->playback, 1) : cJSON_CreateNull());
  for (int i = 0; i < sp->nm; i++)
    if (sp->m[i].in) {
      cJSON *m = cJSON_CreateObject();
      cJSON_AddStringToObject(m, "id", sp->m[i].id);
      cJSON_AddStringToObject(m, "display_name", sp->m[i].name);
      cJSON_AddNullToObject(m, "avatar_url");
      cJSON_AddItemToArray(members, m);
    }
  cJSON_AddStringToObject(o, "member_id", self);
  cJSON_AddNumberToObject(o, "server_time_ms", (double)srv_now());
  return o;
}
/* a Realtime frame to every device on the party's channel but `except` (-1: all) */
static void to_channel(SParty *sp, int except, const char *event, cJSON *payload) {
  for (int i = 0; i < NPEER; i++) {
    Peer *pe = &peers[i];
    if (i == except || !pe->joined || !pe->sockOpen)
      continue;
    char topic[64];
    snprintf(topic, sizeof topic, "realtime:watch-party:%s", sp->id);
    if (!pe->memberKey[0] || sp_member(sp, pe->memberKey) < 0)
      continue;
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "topic", topic);
    cJSON_AddStringToObject(f, "event", "broadcast");
    cJSON *pl = cJSON_AddObjectToObject(f, "payload");
    cJSON_AddStringToObject(pl, "type", "broadcast");
    cJSON_AddStringToObject(pl, "event", event);
    cJSON_AddItemToObject(pl, "payload", cJSON_Duplicate(payload, 1));
    cJSON_AddNullToObject(f, "ref");
    char *t = cJSON_PrintUnformatted(f);
    queue_msg(NOW + LAT, i, 0, pe->sockGen, t, NULL, NULL, 0);
    free(t);
    cJSON_Delete(f);
  }
  cJSON_Delete(payload);
}
static char *rpc_serve(int from, const char *fn, cJSON *a, int *status) {
  *status = 200;
  Peer *pe = &peers[from];
  const char *dev = js_str(a, "p_device_id", "");
  if (!strcmp(fn, "watch_party_enabled"))
    return strdup(srvEnabled ? "true" : "false");
  if (!strcmp(fn, "watch_party_clock")) {
    char b[32];
    snprintf(b, sizeof b, "%lld", srv_now());
    return strdup(b);
  }
  cJSON *r = NULL;
  SParty *sp = NULL;
  if (!strcmp(fn, "watch_party_create")) {
    sp = &sps[nsp++];
    memset(sp, 0, sizeof *sp);
    sp->used = 1;
    snprintf(sp->id, sizeof sp->id, "pid%d", ++nextId);
    snprintf(sp->code, sizeof sp->code, "KQ2N7%c", 'A' + nextId - 1);
    sp->max = 3;
    sp->media = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(a, "p_media"), 1);
    snprintf(sp->m[0].id, sizeof sp->m[0].id, "m%d", ++sp->nextMember);
    snprintf(sp->m[0].dev, PARTY_ID, "%s", dev);
    snprintf(sp->m[0].name, sizeof sp->m[0].name, "%s", js_str(a, "p_display_name", ""));
    sp->m[0].in = 1;
    sp->nm = 1;
    snprintf(sp->host, sizeof sp->host, "%s", sp->m[0].id);
    r = snapshot_of(sp, sp->m[0].id);
  } else if (!strcmp(fn, "watch_party_join")) {
    sp = sp_by_code(js_str(a, "p_code", ""));
    if (!sp || sp->ended) {
      r = cJSON_CreateObject();
      cJSON_AddStringToObject(r, "error", sp ? "party_ended" : "party_not_found");
    } else {
      int k = sp_by_device(sp, dev);
      int fresh = 0;
      for (int i = 0; i < sp->nm; i++)
        if (sp->m[i].kicked && !strcmp(sp->m[i].dev, dev)) {
          r = cJSON_CreateObject();
          cJSON_AddStringToObject(r, "error", "removed");
        }
      if (!r && k < 0) {
        int count = 0;
        for (int i = 0; i < sp->nm; i++)
          count += sp->m[i].in;
        if (count >= sp->max) {
          r = cJSON_CreateObject();
          cJSON_AddStringToObject(r, "error", "party_full");
        } else {
          k = sp->nm++;
          snprintf(sp->m[k].id, sizeof sp->m[k].id, "m%d", ++sp->nextMember);
          snprintf(sp->m[k].dev, PARTY_ID, "%s", dev);
          snprintf(sp->m[k].name, sizeof sp->m[k].name, "%s", js_str(a, "p_display_name", ""));
          sp->m[k].in = 1;
          fresh = 1;
        }
      }
      if (!r) {
        r = snapshot_of(sp, sp->m[k].id);
        if (fresh) {
          cJSON *pl = cJSON_CreateObject();
          cJSON_AddStringToObject(pl, "member_id", sp->m[k].id);
          to_channel(sp, -1, "member_joined", pl);
        }
      }
    }
  } else if (!strcmp(fn, "watch_party_preview")) {
    sp = sp_by_code(js_str(a, "p_code", ""));
    r = cJSON_CreateObject();
    if (!sp)
      cJSON_AddStringToObject(r, "error", "party_not_found");
    else {
      cJSON_AddItemToObject(r, "media", cJSON_Duplicate(sp->media, 1));
      cJSON_AddNumberToObject(r, "members", sp->nm);
      cJSON_AddNumberToObject(r, "max_members", sp->max);
    }
  } else {
    sp = sp_by_id(js_str(a, "p_party_id", ""));
    int k = sp ? sp_by_device(sp, dev) : -1;
    r = cJSON_CreateObject();
    if (!sp)
      cJSON_AddStringToObject(r, "error", "party_not_found");
    else if (sp->ended)
      cJSON_AddStringToObject(r, "error", "party_ended");
    else if (k < 0)
      cJSON_AddStringToObject(r, "error", "not_member");
    else {
      cJSON_Delete(r);
      r = NULL;
      const char *me = sp->m[k].id;
      if (!strcmp(fn, "watch_party_update")) {
        const cJSON *media = cJSON_GetObjectItemCaseSensitive(a, "p_media"),
                    *pb = cJSON_GetObjectItemCaseSensitive(a, "p_playback");
        int control = !sp->hostOnly || !strcmp(me, sp->host);
        if (control && pb && !cJSON_IsNull(pb)) {
          cJSON_Delete(sp->playback);
          sp->playback = cJSON_Duplicate(pb, 1);
        }
        if (media && !cJSON_IsNull(media) && !strcmp(me, sp->host)) {
          cJSON_Delete(sp->media);
          sp->media = cJSON_Duplicate(media, 1);
          cJSON *pl = cJSON_CreateObject();
          cJSON_AddItemToObject(pl, "media", cJSON_Duplicate(media, 1));
          cJSON_AddItemToObject(pl, "playback", sp->playback ? cJSON_Duplicate(sp->playback, 1) : cJSON_CreateNull());
          to_channel(sp, from, "media", pl);
        }
      } else if (!strcmp(fn, "watch_party_leave")) {
        sp->m[k].in = 0;
        cJSON *pl = cJSON_CreateObject();
        cJSON_AddStringToObject(pl, "member_id", me);
        cJSON_AddStringToObject(pl, "reason", "left");
        if (!strcmp(sp->host, me))
          for (int i = 0; i < sp->nm; i++)
            if (sp->m[i].in) {
              snprintf(sp->host, sizeof sp->host, "%s", sp->m[i].id);
              break;
            }
        cJSON_AddStringToObject(pl, "host_member_id", sp->host);
        to_channel(sp, from, "member_left", pl);
      } else if (!strcmp(fn, "watch_party_remove_member")) {
        int out = sp_member(sp, js_str(a, "p_member_id", ""));
        if (out >= 0 && !strcmp(me, sp->host)) {
          cJSON *pl = cJSON_CreateObject();
          cJSON_AddStringToObject(pl, "member_id", sp->m[out].id);
          cJSON_AddStringToObject(pl, "reason", "removed");
          to_channel(sp, from, "member_left", pl); /* (the one removed is told too) */
          sp->m[out].in = 0;
          sp->m[out].kicked = 1;
        }
      } else if (!strcmp(fn, "watch_party_end")) {
        sp->ended = 1;
        cJSON *pl = cJSON_CreateObject();
        cJSON_AddStringToObject(pl, "reason", "host_ended");
        to_channel(sp, from, "ended", pl);
      } else if (!strcmp(fn, "watch_party_set_host_only")) {
        sp->hostOnly = js_bool(a, "p_host_only", 0);
        cJSON *pl = cJSON_CreateObject();
        cJSON_AddBoolToObject(pl, "host_only", sp->hostOnly);
        to_channel(sp, from, "control", pl);
      }
      r = snapshot_of(sp, me);
    }
  }
  (void)pe;
  char *t = cJSON_PrintUnformatted(r);
  cJSON_Delete(r);
  return t;
}

/* a text frame from a device to the Realtime server */
static void sock_frame(int from, const char *text) {
  Peer *pe = &peers[from];
  cJSON *f = cJSON_Parse(text);
  const char *topic = js_str(f, "topic", ""), *event = js_str(f, "event", ""), *ref = js_str(f, "ref", NULL);
  const cJSON *payload = cJSON_GetObjectItemCaseSensitive(f, "payload");
  if (!strcmp(topic, "phoenix")) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "topic", "phoenix");
    cJSON_AddStringToObject(r, "event", "phx_reply");
    cJSON *pl = cJSON_AddObjectToObject(r, "payload");
    cJSON_AddStringToObject(pl, "status", "ok");
    cJSON_AddObjectToObject(pl, "response");
    cJSON_AddStringToObject(r, "ref", ref ? ref : "");
    char *t = cJSON_PrintUnformatted(r);
    queue_msg(NOW + LAT, from, 0, pe->sockGen, t, NULL, NULL, 0);
    free(t);
    cJSON_Delete(r);
  } else if (!strcmp(event, "phx_join")) {
    const char *id = strncmp(topic, "realtime:watch-party:", 21) ? "" : topic + 21;
    SParty *sp = sp_by_id(id);
    cJSON *cfg = cJSON_GetObjectItemCaseSensitive(payload, "config");
    const char *key = js_str(cJSON_GetObjectItemCaseSensitive(cfg, "presence"), "key", "");
    /* a private channel: the token is checked (the test only checks that there is one) */
    int ok = sp && sp_member(sp, key) >= 0 && js_str(payload, "access_token", NULL) != NULL;
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "topic", topic);
    cJSON_AddStringToObject(r, "event", "phx_reply");
    cJSON *pl = cJSON_AddObjectToObject(r, "payload");
    cJSON_AddStringToObject(pl, "status", ok ? "ok" : "error");
    cJSON_AddObjectToObject(pl, "response");
    cJSON_AddStringToObject(r, "ref", ref ? ref : "");
    char *t = cJSON_PrintUnformatted(r);
    queue_msg(NOW + LAT, from, 0, pe->sockGen, t, NULL, NULL, 0);
    free(t);
    cJSON_Delete(r);
    if (ok) {
      pe->joined = 1;
      snprintf(pe->memberKey, sizeof pe->memberKey, "%s", key);
      pe->tracked[0] = 0;
      /* presence_state: everyone already tracking */
      cJSON *ps = cJSON_CreateObject(), *st = cJSON_CreateObject();
      cJSON_AddStringToObject(st, "topic", topic);
      cJSON_AddStringToObject(st, "event", "presence_state");
      cJSON_AddItemToObject(st, "payload", ps);
      for (int i = 0; i < NPEER; i++)
        if (i != from && peers[i].joined && peers[i].tracked[0] && !strcmp(peers[i].memberKey[0] ? topic : "", topic)) {
          cJSON *e = cJSON_AddObjectToObject(ps, peers[i].memberKey), *metas = cJSON_AddArrayToObject(e, "metas");
          cJSON *meta = cJSON_Parse(peers[i].tracked);
          cJSON_AddStringToObject(meta, "phx_ref", "r");
          cJSON_AddItemToArray(metas, meta);
        }
      cJSON_AddNullToObject(st, "ref");
      char *tt = cJSON_PrintUnformatted(st);
      queue_msg(NOW + LAT, from, 0, pe->sockGen, tt, NULL, NULL, 0);
      free(tt);
      cJSON_Delete(st);
    }
  } else if (!strcmp(event, "presence") && pe->joined) {
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(payload, "payload");
    char *t = cJSON_PrintUnformatted(st);
    snprintf(pe->tracked, sizeof pe->tracked, "%s", t);
    free(t);
    SParty *sp = sp_by_id(topic + 21);
    for (int i = 0; sp && i < NPEER; i++)
      if (i != from && peers[i].joined && peers[i].sockOpen && sp_member(sp, peers[i].memberKey) >= 0) {
        cJSON *d = cJSON_CreateObject(), *pl = cJSON_AddObjectToObject(d, "payload"),
              *joins = cJSON_AddObjectToObject(pl, "joins");
        cJSON_AddStringToObject(d, "topic", topic);
        cJSON_AddStringToObject(d, "event", "presence_diff");
        cJSON *e = cJSON_AddObjectToObject(joins, pe->memberKey), *metas = cJSON_AddArrayToObject(e, "metas");
        cJSON *meta = cJSON_Duplicate(st, 1);
        cJSON_AddStringToObject(meta, "phx_ref", "r2");
        cJSON_AddItemToArray(metas, meta);
        cJSON_AddObjectToObject(pl, "leaves");
        cJSON_AddNullToObject(d, "ref");
        char *tt = cJSON_PrintUnformatted(d);
        queue_msg(NOW + LAT, i, 0, peers[i].sockGen, tt, NULL, NULL, 0);
        free(tt);
        cJSON_Delete(d);
      }
  } else if (!strcmp(event, "broadcast") && pe->joined) {
    SParty *sp = sp_by_id(topic + 21);
    if (sp && sp_member(sp, pe->memberKey) >= 0)
      to_channel(sp, from, js_str(payload, "event", ""),
                 cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(payload, "payload"), 1));
  } else if (!strcmp(event, "phx_leave")) {
    pe->joined = 0;
  }
  cJSON_Delete(f);
}
/* a device's socket is gone: the others see it leave the channel (presence_diff) */
static void sock_gone(int i) {
  Peer *pe = &peers[i];
  int was = pe->joined && pe->tracked[0];
  pe->joined = 0;
  pe->sockOpen = 0;
  pe->sockGen++;
  if (!was)
    return;
  for (int k = 0; k < NPEER; k++)
    if (k != i && peers[k].joined && peers[k].sockOpen) {
      cJSON *d = cJSON_CreateObject(), *pl = cJSON_AddObjectToObject(d, "payload");
      cJSON_AddStringToObject(d, "topic", "realtime:watch-party:x");
      char topic[64];
      for (int s2 = 0; s2 < nsp; s2++)
        if (sp_member(&sps[s2], peers[k].memberKey) >= 0) {
          snprintf(topic, sizeof topic, "realtime:watch-party:%s", sps[s2].id);
          cJSON_ReplaceItemInObject(d, "topic", cJSON_CreateString(topic));
        }
      cJSON_AddStringToObject(d, "event", "presence_diff");
      cJSON_AddObjectToObject(pl, "joins");
      cJSON *lv = cJSON_AddObjectToObject(pl, "leaves"), *e = cJSON_AddObjectToObject(lv, pe->memberKey);
      cJSON *metas = cJSON_AddArrayToObject(e, "metas");
      cJSON *meta = cJSON_CreateObject();
      cJSON_AddStringToObject(meta, "phx_ref", "r");
      cJSON_AddItemToArray(metas, meta);
      cJSON_AddNullToObject(d, "ref");
      char *tt = cJSON_PrintUnformatted(d);
      queue_msg(NOW + LAT, k, 0, peers[k].sockGen, tt, NULL, NULL, 0);
      free(tt);
      cJSON_Delete(d);
    }
}

/* ---- a device's environment ---- */
static long long e_mono(void *ud) {
  return NOW - ((Peer *)ud)->slept;
}
static long long e_wall(void *ud) {
  Peer *pe = ud;
  return srv_now() + pe->wallOff;
}
static void e_rpc(void *ud, const char *fn, const char *json, PartyRpcCb cb, void *cbud) {
  Peer *pe = ud;
  int from = (int)(pe - peers);
  if (pe->noReply)
    return;
  if (pe->failFor > 0) {
    pe->failFor--;
    queue_msg(NOW + 2 * LAT, from, 3, 0, "", cb, cbud, 503);
    return;
  }
  cJSON *a = cJSON_Parse(json);
  int status = 0;
  char *body = rpc_serve(from, fn, a, &status);
  cJSON_Delete(a);
  /* the server acts when the request arrives; the answer takes the same again */
  queue_msg(NOW + 2 * LAT + pe->slowBy, from, 3, 0, body, cb, cbud, status);
  pe->slowBy = 0;
  free(body);
}
static void e_connect(void *ud) {
  Peer *pe = ud;
  pe->sockWanted = 1;
  queue_msg(NOW + 2 * LAT, (int)(pe - peers), 1, pe->sockGen, NULL, NULL, NULL, 0);
}
static int e_send(void *ud, const char *t) {
  Peer *pe = ud;
  if (!pe->sockOpen)
    return 0;
  int from = (int)(pe - peers);
  char *copy = strdup(t);
  /* it reaches the server one latency later: the server's reaction is queued from there */
  queue_msg(NOW + LAT, from, 4, pe->sockGen, copy, NULL, NULL, 0);
  free(copy);
  return 1;
}
static void e_close(void *ud) {
  Peer *pe = ud;
  sock_gone((int)(pe - peers));
  pe->sockWanted = 0;
}
static int e_token(void *ud, char *out, size_t cap) {
  (void)ud;
  snprintf(out, cap, "tok");
  return 1;
}
static void e_identity(void *ud, PartyIdentity *id) {
  Peer *pe = ud;
  memset(id, 0, sizeof *id);
  snprintf(id->deviceId, sizeof id->deviceId, "%s", pe->device);
  snprintf(id->name, sizeof id->name, "%s", pe->name);
  id->profileIndex = 1;
}
static int e_local(void *ud, PartyLocal *l) {
  Peer *pe = ud;
  memset(l, 0, sizeof *l);
  l->open = pe->open;
  snprintf(l->key, sizeof l->key, "%s", pe->key);
  l->hasPos = pe->open && pe->rendered; /* (as player_party_local) */
  l->posMs = pe->pos;
  l->durMs = pe->dur;
  l->playing = pe->playing;
  l->loading = pe->loading;
  l->rendered = pe->rendered;
  l->ended = pe->ended;
  l->background = pe->background;
  l->seeking = pe->seeking;
  l->speed = pe->speed;
  return 1;
}
static void e_set_paused(void *ud, int paused) {
  Peer *pe = ud;
  pe->playing = !paused;
  pe->nPauses++;
}
static void e_seek(void *ud, double posMs) {
  Peer *pe = ud;
  pe->seeking = 1;
  pe->seekAt = NOW + 300;
  pe->seekTo = posMs;
  pe->nSeeks++;
}
static void e_set_rate(void *ud, float r) {
  Peer *pe = ud;
  pe->speed = r;
  pe->nRates++;
}
static int e_describe(void *ud, PartyMedia *m) {
  Peer *pe = ud;
  if (!pe->open)
    return 0;
  *m = pe->media;
  return 1;
}
static void peer_open_film(Peer *pe, const PartyMedia *m, double at);
static void e_event(void *ud, const PartyEvent *e) {
  Peer *pe = ud;
  switch (e->ev) {
  case PE_MEMBER_JOINED:
    pe->nJoined++;
    break;
  case PE_MEMBER_LEFT:
    pe->nLeft++;
    break;
  case PE_REMOVED:
    pe->nRemoved++;
    break;
  case PE_ENDED:
    pe->nEnded++;
    break;
  case PE_CONTROL:
    pe->nControl++;
    break;
  case PE_CAUGHT_UP:
    pe->nCaught++;
    break;
  case PE_HOST_AWAY:
    pe->nAway++;
    break;
  case PE_NOTICE:
    pe->nNotice++;
    pe->lastAction = e->action;
    snprintf(pe->lastName, sizeof pe->lastName, "%s", e->name);
    break;
  case PE_MEDIA:
    pe->nMedia++;
    pe->lastMedia = *e->media;
    if (pe->freeOnMedia) {
      party_free(pe->p);
      pe->p = NULL;
      break;
    }
    /* the app opens the film where the party is */
    peer_open_film(pe, e->media, (double)party_resume_ms(pe->p));
    break;
  }
}
static PartyEnv env_of(Peer *pe) {
  PartyEnv e = { pe,         e_mono,  e_wall,       e_rpc,  e_connect,  e_send,     e_close, e_token,
                 e_identity, e_local, e_set_paused, e_seek, e_set_rate, e_describe, e_event };
  return e;
}

/* ---- the fake player ---- */
static void media_of(PartyMedia *m, const char *type, const char *id, int season, int episode, const char *title) {
  memset(m, 0, sizeof *m);
  snprintf(m->type, sizeof m->type, "%s", type);
  snprintf(m->metaType, sizeof m->metaType, "%s", type);
  snprintf(m->metaId, sizeof m->metaId, "%s", id);
  m->season = season;
  m->episode = episode;
  snprintf(m->title, sizeof m->title, "%s", title);
  m->source.fileIdx = -1;
  m->source.videoSize = -1;
}
static void peer_open_film(Peer *pe, const PartyMedia *m, double at) {
  pe->media = *m;
  party_media_key(m, pe->key);
  pe->open = 1;
  pe->loading = 1;
  pe->rendered = 0;
  pe->playing = 1;
  pe->ended = 0;
  pe->seeking = 0;
  pe->pos = at < 0 ? 0 : at;
  pe->dur = 7200000;
  pe->speed = 1.0f;
  pe->renderAt = NOW + 900;
}
static void peer_close_film(Peer *pe) {
  pe->open = 0;
  pe->key[0] = 0;
  pe->rendered = 0;
}
static void peer_step(Peer *pe, int dt) {
  if (pe->seeking && NOW >= pe->seekAt) {
    pe->seeking = 0;
    pe->pos = pe->seekTo;
  }
  if (!pe->open)
    return;
  if (pe->loading && !pe->rendered && NOW >= pe->renderAt) {
    pe->loading = 0;
    pe->rendered = 1;
  }
  if (pe->rendered && pe->playing && !pe->loading && !pe->seeking && !pe->ended)
    pe->pos += dt * (double)pe->speed * pe->clockSkew;
  if (pe->pos >= pe->dur)
    pe->ended = 1;
}

/* ---- the clock ---- */
static void deliver(Msg *m) {
  Peer *pe = &peers[m->to];
  switch (m->kind) {
  case 0:
    if (pe->sockOpen && m->gen == pe->sockGen)
      party_socket_text(pe->p, m->text, strlen(m->text));
    break;
  case 1:
    if (pe->sockWanted && m->gen == pe->sockGen) {
      pe->sockOpen = 1;
      party_socket_open(pe->p);
    }
    break;
  case 2:
    party_socket_closed(pe->p);
    break;
  case 3:
    m->cb(m->status, m->text ? m->text : "", m->text ? strlen(m->text) : 0, m->cbud);
    break;
  case 4: /* a frame arriving at the server */
    if (pe->sockOpen && m->gen == pe->sockGen)
      sock_frame(m->to, m->text);
    break;
  }
}
static void advance(int ms) {
  for (int t = 0; t < ms; t += STEP) {
    NOW += STEP;
    while (mq && mq->due <= NOW) {
      Msg *m = mq;
      mq = m->next;
      deliver(m);
      free(m->text);
      free(m);
    }
    for (int i = 0; i < NPEER; i++) {
      if (!peers[i].p)
        continue;
      if (peers[i].asleep) {
        peers[i].slept += STEP;
        continue;
      }
      peer_step(&peers[i], STEP);
      party_tick(peers[i].p);
    }
  }
}
static void world_reset(void) {
  for (int i = 0; i < NPEER; i++) {
    if (peers[i].p)
      party_free(peers[i].p);
  }
  while (mq) { /* (what the old parties sent on their way out dies with the old world) */
    Msg *m = mq;
    mq = m->next;
    free(m->text);
    free(m);
  }
  for (int i = 0; i < nsp; i++) {
    cJSON_Delete(sps[i].media);
    cJSON_Delete(sps[i].playback);
  }
  memset(peers, 0, sizeof peers);
  memset(sps, 0, sizeof sps);
  nsp = nextId = 0;
  srvEnabled = 1;
  NOW = 100000;
  LAT = 40;
  const char *names[NPEER] = { "Anna", "Ben", "Cleo" };
  for (int i = 0; i < NPEER; i++) {
    snprintf(peers[i].device, sizeof peers[i].device, "origin-device-%d-xxxxxxxxxxxx", i);
    snprintf(peers[i].name, sizeof peers[i].name, "%s", names[i]);
    peers[i].clockSkew = 1.0;
    PartyEnv e = env_of(&peers[i]);
    peers[i].p = party_new(&e);
  }
}
static int joined_err = -1;
static void done_cb(int err, void *ud) {
  (void)ud;
  joined_err = err;
}
static int do_create(int i, const PartyMedia *m) {
  peer_open_film(&peers[i], m, 0);
  joined_err = -1;
  party_create(peers[i].p, done_cb, NULL);
  for (int k = 0; k < 300 && joined_err < 0; k++)
    advance(STEP);
  return joined_err;
}
static int do_join(int i, const char *code) {
  joined_err = -1;
  party_join(peers[i].p, code, done_cb, NULL);
  for (int k = 0; k < 300 && joined_err < 0; k++)
    advance(STEP);
  return joined_err;
}
/* the viewer seeks, as the player does it: the party is asked first */
static int hand_seek(int i, double to) {
  int r = party_user_seek(peers[i].p, to);
  if (r == PS_GO) {
    peers[i].seeking = 1;
    peers[i].seekAt = NOW + 300;
    peers[i].seekTo = to;
  }
  return r;
}
/* a frame on the channel that no RPC stands behind: any member can send one */
static void forge(int to, const char *event, const char *payload) {
  char f[900];
  snprintf(f, sizeof f,
           "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\","
           "\"event\":\"%s\",\"payload\":%s}}",
           event, payload);
  party_socket_text(peers[to].p, f, strlen(f));
}
/* lets ms pass; the furthest a device's picture jumped back meanwhile */
static double thrown_back(int who, int ms) {
  double worst = 0, last = peers[who].pos;
  for (int t = 0; t < ms; t += 50) {
    advance(50);
    if (last - peers[who].pos > worst)
      worst = last - peers[who].pos;
    last = peers[who].pos;
  }
  return worst;
}
static void two_playing(const PartyMedia *m) {
  world_reset();
  do_create(0, m);
  advance(2000);
  do_join(1, "KQ2N7A");
  advance(15000);
}
static double gap(int a, int b) {
  double d = peers[a].pos - peers[b].pos;
  return d < 0 ? -d : d;
}
static const char *code_of(int i) {
  static PartyInfo in;
  party_info(peers[i].p, &in);
  return in.code;
}

/* a device loses its power or its network, and comes back */
static void lose(int i) {
  sock_gone(i);
  peers[i].asleep = 1;
}
static void come_back(int i) {
  peers[i].asleep = 0;
  party_socket_closed(peers[i].p);
}
/* a host-only room of three; the host's device stops with the film paused, or while it buffers */
static void host_lost(const PartyMedia *film, int buffering) {
  two_playing(film);
  do_join(2, "KQ2N7A");
  advance(5000);
  party_set_host_only(peers[0].p, 1);
  advance(3000);
  if (buffering)
    peers[0].loading = 1;
  else
    peers[0].playing = 0;
  advance(3000);
}
static void host_away_tests(const PartyMedia *film) {
  for (int buffering = 0; buffering < 2; buffering++) {
    host_lost(film, buffering);
    PartyPlayback was = peers[2].p->pb;
    verdict(buffering ? "host-only, the host buffers: the guests wait" : "host-only, the host pauses: the guests pause",
            !peers[1].playing && !peers[2].playing && was.waiting == buffering);
    peers[1].playing = 1;
    advance(3000);
    verdict("... a guest's Play is undone while the host is there", !peers[1].playing && !peers[1].nAway);
    lose(0);
    advance(2000);
    peers[1].playing = 1;
    advance(2500);
    verdict("... nor does it hold in the first seconds without the host", !peers[1].playing && !peers[1].nAway);
    advance(5000);
    verdict("the host is lost: the guests are told once", peers[1].nAway == 1 && peers[2].nAway == 1);
    double at = peers[1].pos;
    peers[1].playing = 1;
    advance(300000);
    verdict("... Play goes on there, for as long as it lasts", peers[1].playing && peers[1].pos > at + 295000);
    verdict("... the other guest and the party's state stay as they were",
            !peers[2].playing && gap(0, 2) < 800 && !strcmp(peers[2].p->pb.memberId, "m1") && peers[2].p->pb.paused &&
                peers[2].p->pb.seq == was.seq && peers[1].p->pb.seq == was.seq);
    verdict("... a seek there is free", hand_seek(1, at + 600000) == PS_GO);
    advance(3000);
    verdict("... and is done", peers[1].pos > at + 600000);
    sock_gone(1); /* this guest's own network goes for a while */
    party_socket_closed(peers[1].p);
    advance(500);
    verdict("... its own network lost: it plays on", peers[1].playing && peers[1].pos > at + 600000);
    advance(20000);
    peers[0].loading = 0;
    come_back(0);
    advance(8000);
    verdict("the host is back: that guest is where the host is",
            peers[1].nCaught == 1 && gap(0, 1) < 800 && peers[1].playing == peers[0].playing);
    peers[0].playing = 0;
    advance(3000);
    peers[1].playing = 1;
    advance(3000);
    verdict("... and the host has the controls again", !peers[0].playing && !peers[1].playing);
  }
  /* the server gives the room to a guest that went on alone: the party goes on from there */
  host_lost(film, 0);
  lose(0);
  advance(8000);
  peers[1].playing = 1;
  advance(60000);
  sps[0].m[0].in = 0;
  snprintf(sps[0].host, sizeof sps[0].host, "%s", peers[1].p->self);
  forge(1, "member_left", "{\"member_id\":\"m1\",\"reason\":\"left\"}");
  forge(2, "member_left", "{\"member_id\":\"m1\",\"reason\":\"left\"}");
  advance(5000);
  verdict("a guest on its own becomes the host: the others go on with it",
          peers[1].playing && peers[2].playing && gap(1, 2) < 800);
  /* off the channel a guest knows nothing of the host: no way round the controls */
  host_lost(film, 0);
  lose(0);
  come_back(0);
  sock_gone(1);
  peers[1].sockWanted = 0;
  party_socket_closed(peers[1].p);
  peers[1].p->env.sock_connect = NULL;
  advance(12000);
  peers[1].playing = 1;
  advance(4000);
  verdict("a guest that is off the channel does not get past the host's pause", !peers[1].playing && !peers[1].nAway);
}

static void sim_tests(void) {
  PartyMedia film, ep1, ep2;
  media_of(&film, "movie", "tt0111161", -1, -1, "The Shawshank Redemption");
  media_of(&ep1, "series", "tt0944947", 1, 1, "Game of Thrones");
  media_of(&ep2, "series", "tt0944947", 1, 2, "Game of Thrones");
  PartyInfo in;

  /* ---- joining and playing together ---- */
  world_reset();
  verdict("a host starts a party for the film that plays",
          do_create(0, &film) == PERR_NONE && party_active(peers[0].p));
  party_info(peers[0].p, &in);
  verdict("... it has a code, it is the host and its own member",
          in.isHost && in.canControl && !strcmp(in.code, "KQ2N7A") && in.nMembers == 1);
  advance(1500);
  party_info(peers[0].p, &in);
  verdict("... the channel is joined with the session token", in.connected);
  verdict("a guest joins with the code, in lower case", do_join(1, "kq2n7a") == PERR_NONE && party_active(peers[1].p));
  advance(300);
  verdict("... it is told the party's film and opens it",
          peers[1].nMedia == 1 && peers[1].open && !strcmp(peers[1].key, "movie|tt0111161||"));
  party_info(peers[1].p, &in);
  verdict("... it is no host, and a member of two",
          !in.isHost && in.canControl && in.nMembers == 2 && in.maxMembers == 3);
  advance(2500);
  verdict("... the host was told someone joined (and the member list is two)", peers[0].nJoined == 1);
  party_info(peers[0].p, &in);
  verdict("... and sees the guest here, ready",
          in.nMembers == 2 && in.members[1].here && in.members[1].status == PM_READY);
  advance(20000);
  verdict("both play: within 300 ms of each other after 25 s", peers[0].playing && peers[1].playing && gap(0, 1) < 300);
  verdict("... the host's position moves with real time", peers[0].pos > 20000 && peers[0].pos < 30000);

  /* ---- pause, resume, seek ---- */
  peers[0].playing = 0; /* the host pauses by hand */
  advance(3000);
  verdict("the host pauses: the guest pauses, a pause noted by name",
          !peers[1].playing && peers[1].lastAction == PN_PAUSED && !strcmp(peers[1].lastName, "Anna"));
  verdict("... both sit at the same moment", gap(0, 1) < 600);
  peers[0].playing = 1;
  advance(4000);
  verdict("the host resumes: the guest resumes, in step",
          peers[1].playing && peers[1].lastAction == PN_RESUMED && gap(0, 1) < 400);
  double before = peers[1].pos;
  hand_seek(0, 3000000);
  advance(4000);
  verdict("the host seeks to 50:00: the guest follows",
          peers[1].pos > 2990000 && peers[1].pos < 3015000 && before < 100000);
  verdict("... and they are in step again", gap(0, 1) < 500);
  verdict("a seek was noted", peers[1].nNotice >= 3);
  /* a guest with the controls changes things too */
  peers[1].playing = 0;
  advance(3500);
  verdict("a guest pauses (no host-only room): the host pauses too",
          !peers[0].playing && peers[0].lastAction == PN_PAUSED && !strcmp(peers[0].lastName, "Ben"));
  peers[1].playing = 1;
  advance(3500);
  verdict("... and resumes", peers[0].playing && gap(0, 1) < 500);
  hand_seek(1, 1000000);
  advance(5000);
  verdict("a guest seeks back to 16:40: the host goes there",
          peers[0].pos > 1000000 && peers[0].pos < 1015000 && gap(0, 1) < 500);

  /* ---- drift: a device whose clock runs fast or slow is held by speed nudges, not seeks ---- */
  int seeks = peers[1].nSeeks;
  peers[1].clockSkew = 1.03; /* 3 % fast */
  advance(60000);
  verdict("a device 3 % fast stays within 300 ms of the host over a minute", gap(0, 1) < 300);
  verdict("... by nudging its speed, not by seeking", peers[1].nSeeks == seeks && peers[1].nRates > 0);
  peers[1].clockSkew = 1.0;
  advance(6000);
  verdict("... and settles back to the party's speed", peers[1].speed == 1.0f && gap(0, 1) < 300);

  /* ---- a third device, then it leaves ---- */
  verdict("a third device joins", do_join(2, "KQ2N7A") == PERR_NONE);
  advance(4000);
  verdict("... all three in step", gap(0, 1) < 300 && gap(0, 2) < 600 && peers[2].playing);
  advance(12000);
  verdict("... and the newcomer closes the last half second by nudging", gap(0, 2) < 150 && peers[2].nSeeks == 0);
  party_info(peers[0].p, &in);
  verdict("... three members", in.nMembers == 3);
  party_leave(peers[2].p);
  advance(1000);
  verdict("it leaves: the others see the member go",
          peers[0].nLeft == 1 && peers[1].nLeft == 1 && !party_active(peers[2].p));
  party_info(peers[0].p, &in);
  verdict("... two members left", in.nMembers == 2);

  /* ---- a guest who is loading holds the party ---- */
  peers[1].loading = 1; /* it buffers */
  advance(2500);
  verdict("a buffering guest: the host pauses the party for it (waiting)", !peers[0].playing);
  advance(500);
  PartyPlayback seen = peers[0].p->pb;
  verdict("... the party's state says waiting", seen.waiting && seen.paused);
  double heldAt = peers[0].pos;
  advance(2000);
  verdict("... the host's picture is held while it waits", peers[0].pos - heldAt < 600);
  peers[1].loading = 0;
  advance(3000);
  verdict("it recovers: the party resumes without a prompt",
          peers[0].playing && peers[1].playing && !peers[0].p->pb.waiting && gap(0, 1) < 600);

  /* a guest that never recovers does not hold the others for ever */
  peers[1].loading = 1;
  advance(2500 + 16000);
  verdict("a guest still loading after 15 s: the party plays on without it",
          peers[0].playing && !peers[0].p->pb.waiting);
  peers[1].loading = 0;
  advance(5000);

  /* ---- a host-only room ---- */
  party_set_host_only(peers[0].p, 1);
  advance(1500);
  party_info(peers[1].p, &in);
  verdict("host-only: the guest is told and can no longer control",
          in.hostOnly && !in.canControl && peers[1].nControl == 1);
  party_info(peers[0].p, &in);
  verdict("... the host still can", in.canControl && in.hostOnly);
  double hostBefore = peers[0].pos;
  peers[1].playing = 0; /* a guest pauses by hand */
  advance(3000);
  party_info(peers[1].p, &in);
  verdict("a guest who pauses in a host-only room goes behind, the party goes on",
          peers[0].playing && peers[0].pos > hostBefore + 2500 && in.behind);
  advance(2000);
  party_info(peers[0].p, &in);
  verdict("... the others see it behind, with a gap",
          in.members[1].status == PM_BEHIND && in.members[1].behindMs >= 5000);
  peers[1].playing = 1;
  advance(1500);
  party_info(peers[1].p, &in);
  verdict("it resumes on its own timeline, still behind (the gap is over 2 s)",
          in.behind && peers[1].playing && gap(0, 1) > 2000);
  party_catch_up(peers[1].p);
  advance(4000);
  party_info(peers[1].p, &in);
  verdict("catching up: it seeks to the party and is no longer behind",
          !in.behind && gap(0, 1) < 600 && peers[1].nCaught == 1);
  peers[1].playing = 0;
  advance(500);
  peers[1].playing = 1;
  advance(1500);
  verdict("a pause shorter than the grace is undone, no harm", peers[1].playing && gap(0, 1) < 800);
  int paused = 0;
  seeks = peers[1].nSeeks;
  verdict("a guest may not seek ahead of a host-only room", hand_seek(1, peers[1].pos + 60000) == PS_BLOCKED);
  hand_seek(1, peers[1].pos - 100000); /* a guest seeks back by hand: no one else follows */
  advance(6000);
  verdict("a guest's own seek in a host-only room does not move the host", peers[0].pos > hostBefore + 8000 && !paused);
  party_info(peers[1].p, &in);
  verdict("... and the guest stays where it went, behind", in.behind && gap(0, 1) > 90000);
  verdict("... until it seeks to the party again", hand_seek(1, peers[0].pos) == PS_CAUGHT_UP);
  advance(3000);
  party_info(peers[1].p, &in);
  verdict("... which brings it back in step", !in.behind && gap(0, 1) < 600);
  party_set_host_only(peers[0].p, 0);
  advance(1500);
  verdict("host-only off: the guest can control again", peers[1].nControl == 2);
  advance(5000);
  verdict("... and is brought back to the party", gap(0, 1) < 800);

  /* ---- the host changes the film (the next episode) ---- */
  peer_open_film(&peers[0], &ep2, 0);
  advance(2500);
  verdict("the host opens another episode: the guest is told and opens it",
          peers[1].nMedia == 2 && !strcmp(peers[1].key, "series|tt0944947|1|2") &&
              !strcmp(peers[1].lastMedia.metaId, "tt0944947"));
  advance(6000);
  verdict("... both play the new episode in step",
          peers[0].playing && peers[1].playing && peers[1].open && gap(0, 1) < 600);
  party_info(peers[1].p, &in);
  verdict("... the party's media key moved",
          !strcmp(in.mediaKey, "series|tt0944947|1|2") && party_is_media(peers[1].p, "series|tt0944947|1|2"));

  /* ---- the channel drops and comes back ---- */
  e_close(&peers[1]);
  advance(100);
  party_socket_closed(peers[1].p);
  party_info(peers[1].p, &in);
  verdict("a lost socket: not connected", !in.connected);
  peers[0].playing = 0;
  advance(1000);
  verdict("(the party moves while it is away)", !peers[0].playing);
  advance(4000);
  party_info(peers[1].p, &in);
  verdict("it reconnects by itself and joins the channel again", in.connected);
  advance(3000);
  verdict("... and catches up with a pause made while it was away", !peers[1].playing && gap(0, 1) < 800);
  peers[0].playing = 1;
  advance(3000);

  /* ---- the host ends it ---- */
  party_end(peers[0].p);
  advance(1500);
  verdict("the host ends: the guest is told, nobody is in a party",
          peers[1].nEnded == 1 && !party_active(peers[1].p) && !party_active(peers[0].p));
  verdict("... the guest's player is left alone", peers[1].open && peers[1].speed == 1.0f);
  verdict("a code of an ended party gives party_ended", do_join(2, "KQ2N7A") == PERR_ENDED);
  verdict("a code nobody has", do_join(2, "ZZZZZZ") == PERR_NOT_FOUND);
  verdict("a code that is not one", do_join(2, "12") == PERR_NOT_FOUND);

  /* ---- errors ---- */
  world_reset();
  srvEnabled = 0;
  verdict("the feature off on the server", do_join(1, "KQ2N7A") == PERR_UNAVAILABLE);
  srvEnabled = 1;
  do_create(0, &film);
  advance(500);
  do_join(1, "KQ2N7A");
  do_join(2, "KQ2N7A");
  advance(500);
  PartyInfo full;
  party_info(peers[2].p, &full);
  verdict("three devices fit", full.nMembers == 3);
  world_reset();
  do_create(0, &film);
  advance(2000);
  peers[1].noReply = 1;
  joined_err = -1;
  party_join(peers[1].p, "KQ2N7A", done_cb, NULL);
  advance(3000);
  verdict("a network that never answers leaves the join waiting (no crash, no party)",
          joined_err == -1 && !party_active(peers[1].p));
  joined_err = -1;
  party_join(peers[1].p, "KQ2N7A", done_cb, NULL);
  verdict("... a second join meanwhile is refused", joined_err == PERR_NETWORK);
  /* a guest in the film another one plays elsewhere */
  world_reset();
  do_create(0, &film);
  advance(2000);
  do_join(1, "KQ2N7A");
  advance(3000);
  peer_close_film(&peers[1]);
  advance(2000);
  party_info(peers[0].p, &in);
  verdict("a guest who leaves the player is browsing for the others",
          in.members[1].status == PM_BROWSING && in.members[1].here);
  verdict("... the host's film plays on", peers[0].playing);
  /* a host who closes the player keeps the party and does not drag the others */
  peer_close_film(&peers[0]);
  advance(3000);
  verdict("a host who closes its player does not end the party", party_active(peers[0].p) && party_active(peers[1].p));
  /* a guest joins a party whose host is paused */
  world_reset();
  do_create(0, &film);
  advance(3000);
  peers[0].playing = 0;
  advance(3000);
  do_join(1, "KQ2N7A");
  advance(5000);
  verdict("a guest joining a paused party opens it paused, where it stopped", !peers[1].playing && gap(0, 1) < 800);
  /* the clocks: a device whose own clock is 9 s off still agrees with the server's */
  world_reset();
  peers[1].wallOff = 9000;
  peers[0].wallOff = -4000;
  do_create(0, &film);
  advance(3000);
  do_join(1, "KQ2N7A");
  advance(30000);
  verdict("device clocks 13 s apart: still in step (the server's time is used)", gap(0, 1) < 300);
  /* latency: 250 ms each way */
  world_reset();
  LAT = 250;
  do_create(0, &film);
  advance(4000);
  do_join(1, "KQ2N7A");
  advance(12000);
  peers[0].playing = 0;
  advance(4000);
  verdict("a slow link (250 ms each way): a pause arrives and holds", !peers[1].playing && gap(0, 1) < 800);
  peers[0].playing = 1;
  advance(9000);
  verdict("... and playing together again", peers[1].playing && gap(0, 1) < 500);
  /* old host leaves: the next member is the host */
  world_reset();
  do_create(0, &film);
  advance(2000);
  do_join(1, "KQ2N7A");
  advance(3000);
  party_leave(peers[0].p);
  advance(1500);
  party_info(peers[1].p, &in);
  verdict("the host leaves: the other becomes the host and carries on",
          in.isHost && in.nMembers == 1 && peers[1].playing);
  advance(3000);
  peers[1].playing = 0;
  advance(2000);
  verdict("... and its own pause is the party's state", !peers[1].p->pb.waiting && peers[1].p->pb.paused);
  /* what a stranger's party does to us: a bad state is ignored */
  world_reset();
  do_create(0, &film);
  advance(2000);
  do_join(1, "KQ2N7A");
  advance(3000);
  Party *g = peers[1].p;
  const char *bad[] = {
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"state\",\"payload\":{\"seq\":99999,\"paused\":true,\"position_ms\":1,\"at\":5,\"media_key\":\"movie|other||\",\"member_id\":\"m1\"}}}",
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"state\",\"payload\":{\"seq\":\"x\"}}}",
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"media\",\"payload\":{\"media\":5}}}",
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"status\",\"payload\":{\"member_id\":\"m1\",\"status\":7}}}",
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"control\",\"payload\":{\"host_only\":\"yes\"}}}",
    "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"member_left\",\"payload\":null}}"
  };
  for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++)
    party_socket_text(g, bad[i], strlen(bad[i]));
  advance(2000);
  verdict("a state for another film, bad shapes and unknown values change nothing",
          peers[1].playing && party_active(g) && gap(0, 1) < 500);
  {
    /* a host-only room ignores a state from a guest */
    party_set_host_only(peers[0].p, 1);
    advance(1500);
    const char *fake =
        "{\"topic\":\"realtime:watch-party:pid1\",\"event\":\"broadcast\",\"payload\":{\"type\":\"broadcast\",\"event\":\"state\",\"payload\":{\"seq\":50000,\"paused\":true,\"position_ms\":1,\"at\":5,\"media_key\":\"movie|tt0111161||\",\"member_id\":\"m2\"}}}";
    party_socket_text(g, fake, strlen(fake));
    advance(1500);
    verdict("host-only: a state from a member who is not the host is dropped", peers[1].playing);
  }

  /* ---- a device that is off catches up; only what a viewer does moves the others ---- */
  two_playing(&film);
  peers[0].loading = 1; /* the host itself buffers */
  advance(5000);
  verdict("the host buffers: the party waits for it too", !peers[1].playing && peers[1].p->pb.waiting);
  advance(5000);
  peers[0].loading = 0;
  verdict("... no one is thrown back when it recovers", thrown_back(1, 6000) < 600 && gap(0, 1) < 600);
  verdict("... the host misses nothing, and both play", !peers[0].nSeeks && peers[0].playing && peers[1].playing);
  two_playing(&film);
  peers[1].loading = 1; /* a slow guest, past the 15 s the party waits */
  advance(30000);
  double ahead = peers[0].pos - peers[1].pos;
  peers[1].loading = 0;
  verdict("a guest far behind after a long wait does not drag the host back",
          ahead > 5000 && thrown_back(0, 8000) < 600);
  verdict("... it catches up itself", gap(0, 1) < 800);
  two_playing(&film);
  peers[1].background = 1; /* it leaves the app, whose player the system pauses */
  peers[1].playing = 0;
  advance(20000);
  peers[1].background = 0;
  verdict("back from the background: the host is not thrown back or paused", thrown_back(0, 8000) < 600 && peers[0].playing);
  verdict("... the one who came back plays on with the party", peers[1].playing && gap(0, 1) < 800);
  two_playing(&film);
  peers[0].loading = peers[1].loading = 1; /* no one can play: no reason to go on without them */
  advance(40000);
  verdict("everyone buffers for 40 s: the film waits for them", peers[0].p->pb.waiting);
  peers[0].loading = peers[1].loading = 0;
  double held = peers[0].pos;
  advance(3000);
  verdict("... and goes on where it stopped", peers[0].playing && peers[0].pos - held < 4000 && gap(0, 1) < 800);

  /* ---- alone in the party: it follows the one who watches ---- */
  world_reset();
  do_create(0, &film);
  advance(10000);
  peers[0].loading = 1;
  advance(40000);
  held = peers[0].pos;
  peers[0].loading = 0;
  advance(5000);
  verdict("a host alone buffers for 40 s: nothing is skipped",
          peers[0].playing && peers[0].pos - held > 4000 && peers[0].pos - held < 5500 && !peers[0].nSeeks);
  held = peers[0].pos;
  peers[0].background = 1;
  peers[0].playing = 0;
  advance(600000);
  peers[0].background = 0;
  advance(3000);
  verdict("... away for ten minutes: the film is where it was left, still paused",
          !peers[0].playing && peers[0].pos == held);

  /* ---- a held key is many seeks: the others are told once ---- */
  two_playing(&film);
  long long seq = peers[0].p->pb.seq;
  for (int i = 1; i <= 20; i++) {
    hand_seek(0, 600000 + i * 10000);
    advance(100);
  }
  advance(5000);
  verdict("a held seek key is one new state for the party", peers[0].p->pb.seq == seq + 1);
  verdict("... and the guest is there", peers[1].pos > 800000 && gap(0, 1) < 800);
  /* a seek while the party waits for someone keeps it waiting */
  peers[1].loading = 1;
  advance(3000);
  hand_seek(0, 2000000);
  advance(1000);
  verdict("a seek while the party waits: it still waits", peers[0].p->pb.waiting && peers[0].p->pb.positionMs == 2000000);
  peers[1].loading = 0;
  advance(4000);
  verdict("... and plays on from there when everyone is ready",
          peers[0].playing && peers[1].playing && peers[1].pos > 2000000 && gap(0, 1) < 800);

  /* ---- what a member says on the channel is asked of the server ---- */
  world_reset();
  do_create(0, &film);
  advance(2000);
  do_join(1, "KQ2N7A");
  do_join(2, "KQ2N7A");
  advance(5000);
  party_set_host_only(peers[0].p, 1);
  advance(1500);
  int films = peers[1].nMedia, ctl = peers[1].nControl;
  forge(1, "control", "{\"host_only\":false}");
  forge(1, "member_left", "{\"member_id\":\"m9\",\"host_member_id\":\"m3\"}");
  forge(1, "media", "{\"media\":{\"type\":\"movie\",\"meta_id\":\"tt9999\",\"meta_type\":\"movie\"}}");
  forge(1, "member_left", "{\"member_id\":\"m2\",\"reason\":\"removed\"}");
  forge(1, "ended", "{}");
  party_info(peers[1].p, &in);
  verdict("a forged control, host, film, removal and end change nothing at once",
          in.active && in.hostOnly && !in.canControl && !strcmp(peers[1].p->host, "m1"));
  advance(2000);
  party_info(peers[1].p, &in);
  verdict("... nor after the server was asked", in.active && in.hostOnly && in.nMembers == 3 && peers[1].playing &&
                                                    peers[1].nMedia == films && peers[1].nControl == ctl &&
                                                    !peers[1].nRemoved && !peers[1].nEnded);
  peers[1].failFor = 1; /* the question about the next film is lost */
  peer_open_film(&peers[0], &ep2, 0);
  advance(9000);
  verdict("a change of film whose question fails is asked again within seconds",
          !strcmp(peers[1].key, "series|tt0944947|1|2"));

  /* a guest seeks in the moment the host takes the controls: the others refuse that state, so it may not keep it */
  two_playing(&film);
  peers[1].playing = 0; /* (the state in force is the guest's) */
  advance(3000);
  peers[1].playing = 1;
  advance(4000);
  hand_seek(1, 3000000);
  advance(USER_SEEK_MS - 20);
  party_set_host_only(peers[0].p, 1);
  advance(12000);
  verdict("the controls taken while a guest seeks: both end where the host is",
          peers[0].pos < 60000 && peers[1].playing && gap(0, 1) < 800);
  do_join(2, "KQ2N7A");
  advance(8000);
  verdict("... and one who joins then is in step too", peers[2].playing && gap(0, 2) < 800);

  /* a real removal: the server says so when asked */
  two_playing(&film);
  party_remove_member(peers[0].p, peers[1].p->self);
  advance(2000);
  party_info(peers[0].p, &in);
  verdict("the host removes a guest: it is told, and out", peers[1].nRemoved == 1 && !party_active(peers[1].p));
  verdict("... the host sees one member, and plays on", in.nMembers == 1 && peers[0].nLeft == 1 && peers[0].playing);
  verdict("... and the guest can't come back with the code", do_join(1, "KQ2N7A") == PERR_REMOVED);

  /* an answer that was overtaken: the guest's own pause is stored, answered late, after the host moved on */
  two_playing(&ep1);
  peers[1].playing = 0;
  while (!peers[1].p->persistAt)
    advance(STEP);
  peers[1].slowBy = 4000;
  while (peers[1].p->persistAt)
    advance(STEP);
  verdict("(the guest's pause is the party's)", !peers[0].playing);
  peer_open_film(&peers[0], &ep2, 0);
  advance(8000);
  verdict("an old answer that comes late does not take the guest back to the last episode",
          peers[1].nMedia == 2 && !strcmp(peers[1].key, "series|tt0944947|1|2"));

  /* the film changes while a guest's connection is down */
  two_playing(&ep1);
  e_close(&peers[1]);
  party_socket_closed(peers[1].p);
  peer_open_film(&peers[0], &ep2, 0);
  advance(15000);
  verdict("a guest back on the channel learns of the film it missed", !strcmp(peers[1].key, "series|tt0944947|1|2"));

  /* ---- a phone or a laptop sleeps for ten minutes with the party on (its monotonic clock does not count that) ---- */
  for (int told = 0; told < 2; told++) {
    two_playing(&film);
    sock_gone(1);
    peers[1].asleep = 1;
    advance(600000);
    peers[1].asleep = 0;
    party_socket_closed(peers[1].p); /* (told 0: its clocks were not compared, the server's answer shows it) */
    if (told)
      party_clock_moved(peers[1].p);
    advance(15000);
    verdict(told ? "a device that slept, seen by its clocks: back with the party"
                 : "a device that slept: back with the party, not ten minutes behind",
            peers[0].playing && peers[1].playing && gap(0, 1) < 800);
    verdict("... the one who stayed was not moved", !peers[0].nSeeks);
    hand_seek(1, 3000000);
    advance(6000);
    verdict("... its seek takes the others where it says, not ten minutes further",
            peers[0].pos > 3000000 && peers[0].pos < 3010000 && gap(0, 1) < 800);
  }

  /* ---- the host's film is the party's ---- */
  PartyMedia ep3;
  media_of(&ep3, "series", "tt0944947", 1, 3, "Game of Thrones");
  world_reset();
  LAT = 300;
  do_create(0, &ep1);
  advance(5000);
  do_join(1, "KQ2N7A");
  advance(8000);
  films = peers[0].nMedia;
  peer_open_film(&peers[0], &ep2, 0);
  advance(400);
  peer_open_film(&peers[0], &ep3, 0);
  advance(8000);
  verdict("the host skips two episodes on a slow link: it is not sent back to the one it left",
          peers[0].nMedia == films && !strcmp(peers[0].key, "series|tt0944947|1|3"));
  verdict("... and the guest ends on the same one", !strcmp(peers[1].key, "series|tt0944947|1|3") && gap(0, 1) < 800);
  peers[0].failFor = 1; /* the server never hears of the next one */
  peer_open_film(&peers[0], &ep1, 0);
  advance(20000);
  verdict("a change the server never got is told again within seconds",
          !strcmp(peers[0].key, "series|tt0944947|1|1") && !strcmp(peers[1].key, "series|tt0944947|1|1"));

  /* ---- the app lets go of the party in the middle of an answer (run with SB_ASAN=1) ---- */
  world_reset();
  do_create(0, &ep1);
  advance(2000);
  do_join(1, "KQ2N7A");
  advance(3000);
  peers[1].freeOnMedia = 1;
  peer_open_film(&peers[0], &ep2, 0);
  advance(4000);
  party_info(peers[0].p, &in);
  verdict("a player that closes while the new film is announced: that device is out, the host goes on",
          !peers[1].p && in.active && in.nMembers == 1);
}

int main(void) {
  unit_tests();
  sim_tests();
  PartyMedia film;
  media_of(&film, "movie", "tt0111161", -1, -1, "The Shawshank Redemption");
  host_away_tests(&film);
  printf(fails ? "%d FAILED\n" : "ALL OK\n", fails);
  return fails != 0;
}
