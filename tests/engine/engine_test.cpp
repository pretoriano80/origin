/* The app's side of the torrent engine (tools/engine/sbengine.cpp) on an engine made here. It behaves as the real one
   where it matters: a torrent goes in the background, and one that is added again before that is over is answered with
   the old one, which then goes. */
#include "../../tools/engine/sbengine.cpp"
#include <deque>

struct nuvio_engine {};
static nuvio_engine one;
static std::mutex em;
static std::uint64_t ids;
static std::deque<nuvio_engine_event> out;
struct Cmd {
  char what;
  std::string id;
  std::uint64_t rid;
};
static std::deque<Cmd> cmds;               // asked for, not looked at yet
static std::map<std::string, int> have;    // torrents the engine holds
static std::deque<Cmd> removing;           // on their way out
static int adds, removes;

static void say(std::uint32_t type, std::uint64_t rid, const std::string &id, const char *msg = "") {
  nuvio_engine_event e{};
  e.type = type;
  e.request_id = rid;
  std::snprintf(e.torrent_id, sizeof e.torrent_id, "%s", id.c_str());
  std::snprintf(e.message, sizeof e.message, "%s", msg);
  if (type == NUVIO_ENGINE_EVENT_STREAM_PREPARED) {
    std::snprintf(e.stream_id, sizeof e.stream_id, "s%d", (int)rid);
    std::snprintf(e.stream_url, sizeof e.stream_url, "http://127.0.0.1:1/%d", (int)rid);
  }
  out.push_back(e);
}
const char *nuvio_engine_version_string() { return "test"; }
const char *nuvio_engine_protocol_backend_version() { return "test"; }
const char *nuvio_engine_status_message(nuvio_engine_status) { return "status"; }
nuvio_engine_status nuvio_engine_create(const nuvio_engine_config *, nuvio_engine **e) { *e = &one; return 0; }
void nuvio_engine_destroy(nuvio_engine *) {}
nuvio_engine_status nuvio_engine_add_torrent(nuvio_engine *, const nuvio_engine_torrent_request *q, std::uint64_t *rid) {
  std::lock_guard<std::mutex> l(em);
  adds++;
  cmds.push_back({ 'a', std::string(std::strstr(q->magnet_uri, "btih:") + 5).substr(0, 40), *rid = ++ids });
  return 0;
}
nuvio_engine_status nuvio_engine_remove_torrent(nuvio_engine *, const char *id, std::uint64_t *rid) {
  std::lock_guard<std::mutex> l(em);
  removes++;
  cmds.push_back({ 'r', id, *rid = ++ids });
  return 0;
}
nuvio_engine_status nuvio_engine_prepare_stream(nuvio_engine *, const nuvio_engine_stream_request *q, std::uint64_t *rid) {
  std::lock_guard<std::mutex> l(em);
  cmds.push_back({ 'p', q->torrent_id, *rid = ++ids });
  return 0;
}
nuvio_engine_status nuvio_engine_poll_event(nuvio_engine *, nuvio_engine_event *e) {
  std::lock_guard<std::mutex> l(em);
  if (out.empty()) return NUVIO_ENGINE_STATUS_EMPTY;
  *e = out.front();
  out.pop_front();
  return 0;
}
nuvio_engine_status nuvio_engine_get_file_count(nuvio_engine *, const char *, std::size_t *n) { *n = 2; return 0; }
nuvio_engine_status nuvio_engine_get_file(nuvio_engine *, const char *, std::size_t i, nuvio_engine_file *f) {
  std::snprintf(f->path, sizeof f->path, "E0%d.mkv", (int)i + 1);
  f->size = 100;
  return 0;
}
nuvio_engine_status nuvio_engine_get_stats(nuvio_engine *, nuvio_engine_stats *) { return 0; }
nuvio_engine_status nuvio_engine_set_streaming_window(nuvio_engine *, std::uint64_t) { return 0; }
nuvio_engine_status nuvio_engine_relocate(nuvio_engine *, const char *, std::uint64_t) { return 0; }
nuvio_engine_status nuvio_engine_apply_setting(nuvio_engine *, const char *, int) { return 0; }
nuvio_engine_status nuvio_engine_set_rate_limits(nuvio_engine *, std::uint64_t, std::uint64_t) { return 0; }

static void hear() { // the app's side has taken every event
  for (;;) {
    { std::lock_guard<std::mutex> l(em); if (out.empty()) break; }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  std::lock_guard<std::mutex> l(mu);
}
static void work() { // the engine does what it was asked
  {
    std::lock_guard<std::mutex> l(em);
    for (; !cmds.empty(); cmds.pop_front()) {
      Cmd c = cmds.front();
      if (c.what == 'a') {
        have[c.id] = 1; // (one on its way out is taken for it)
        say(NUVIO_ENGINE_EVENT_TORRENT_ADDED, c.rid, c.id);
        say(NUVIO_ENGINE_EVENT_TORRENT_METADATA_READY, c.rid, c.id);
      } else if (!have.count(c.id))
        say(NUVIO_ENGINE_EVENT_TORRENT_ERROR, c.rid, "", "torrent not found");
      else if (c.what == 'r')
        removing.push_back(c);
      else
        say(NUVIO_ENGINE_EVENT_STREAM_PREPARED, c.rid, c.id);
    }
  }
  hear();
}
static void let_them_go(bool tell = true) { // what was on its way out is gone now
  {
    std::lock_guard<std::mutex> l(em);
    for (; !removing.empty(); removing.pop_front()) {
      have.erase(removing.front().id);
      if (tell) say(NUVIO_ENGINE_EVENT_TORRENT_REMOVED, removing.front().rid, removing.front().id);
    }
  }
  hear();
}
static int held(const std::string &h) { std::lock_guard<std::mutex> l(em); return (int)have.count(h); }
static int failed;
static void check(const char *name, bool ok) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
  failed += !ok;
}
int main() {
  const sbe_api *E = sbe_get();
  const std::string A(40, 'a'), B(40, 'b');
  const std::string mA = "magnet:?xt=urn:btih:" + A, mB = "magnet:?xt=urn:btih:" + B;
  sbe_file f[4];
  char url[200];
  auto open = [&](const std::string &m, const std::string &h) { return E->open(m.c_str(), h.c_str()); };
  auto plays = [&](const std::string &h, unsigned i) {
    if (E->files(h.c_str(), f, 4) != 2) return false;
    if (E->stream(h.c_str(), i, url, sizeof url) == 0) work();
    return E->stream(h.c_str(), i, url, sizeof url) == 1 && held(h);
  };
  check("starts", E->start("d", "c", 1, 1, 1, 0) == 0);
  check("a film plays", !open(mA, A) && (work(), plays(A, 0)));

  /* the engine could not delete the old one's state file: that one is on its way out all the same */
  E->remove_all();
  open(mA, A);
  {
    std::lock_guard<std::mutex> l(em);
    say(NUVIO_ENGINE_EVENT_TORRENT_ERROR, cmds.front().rid, A,
        "failed to remove persisted torrent state: Read-only file system");
  }
  hear();
  work();
  check("state file not deleted: it waits all the same", E->files(A.c_str(), f, 4) == -1);
  let_them_go();
  work();
  check("... and plays", plays(A, 1));

  /* another episode of the same pack: closed and opened in one frame */
  E->remove_all();
  check("the same one again at once: taken", !open(mA, A));
  work();
  check("... it waits: the old one's files are not its own", E->files(A.c_str(), f, 4) == -1);
  let_them_go();
  work();
  check("... and plays once the old one is gone", plays(A, 1));

  E->remove_all();
  open(mA, A);
  E->remove_all();
  open(mA, A);
  work();
  let_them_go();
  work();
  let_them_go();
  work();
  check("closed and opened twice", plays(A, 0));

  E->remove(A.c_str());
  open(mA, A);
  E->remove_all();
  open(mB, B);
  work();
  let_them_go();
  work();
  check("another film chosen while the first waits: only that one", plays(B, 0) && !held(A));
  check("... a film that is closed has no files", E->files(A.c_str(), f, 4) == -2);

  /* Back within a frame of the choice */
  open(mA, A);
  E->remove_all();
  work();
  work();
  let_them_go();
  check("closed before the engine had added it: it goes", !held(A) && !held(B));
  open(mA, A);
  E->remove_all();
  int was = adds;
  open(mA, A);
  work();
  check("... unless it is opened again: the same one goes on", plays(A, 0) && adds == was);

  /* the engine had lost it */
  { std::lock_guard<std::mutex> l(em); have.erase(A); }
  E->remove_all();
  open(mA, A);
  work();
  work();
  check("nothing there to remove: the next one plays", plays(A, 0));

  /* a full disk */
  { std::lock_guard<std::mutex> l(em); say(NUVIO_ENGINE_EVENT_TORRENT_ERROR, 0, A, "failed to persist torrent state: No space left on device"); }
  hear();
  check("the engine's own notes do not fit on the disk: the film plays", plays(A, 1));
  { std::lock_guard<std::mutex> l(em); say(NUVIO_ENGINE_EVENT_TORRENT_ERROR, 0, A, "file: Input/output error"); }
  hear();
  check("another error ends it, and is named",
        E->files(A.c_str(), f, 4) == -2 && !std::strcmp(E->error(A.c_str()), "file: Input/output error"));

  /* the word that it is gone gets lost */
  E->remove_all();
  open(mA, A);
  work();
  let_them_go(false);
  { std::lock_guard<std::mutex> l(mu); torrents[A].since -= std::chrono::seconds(20); }
  std::this_thread::sleep_for(std::chrono::milliseconds(80));
  work();
  check("no word that it went: the open goes on all the same", plays(A, 0));
  E->remove_all();
  open(mA, A);
  E->stop();
  check("stopped while one waits", E->start("d", "c", 1, 1, 1, 0) == 0 && E->files(A.c_str(), f, 4) == -2);
  E->stop();
  std::puts(failed ? "engine: FAILED" : "engine: all passed");
  return failed != 0;
}
