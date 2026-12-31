/* Which file of a P2P stream plays (core/p2p.c): the engine is a table here, whose files the test sets. */
#undef SB_P2P_DISK_ONLY
#define SB_P2P_DISK_ONLY 1 /* (nothing of a running app in /tmp is swept) */
#include "platform/plat.h"
static int phoneData; /* the phone is on its own data */
static int phone_data(void) {
  return phoneData;
}
#define plat_mobile_data phone_data
#include "core/p2p.c"

static sbe_file list[2000];
static int nlist, streamed;
static int fake_files(const char *ih, sbe_file *out, int max) {
  (void)ih;
  for (int i = 0; i < nlist && i < max; i++)
    out[i] = list[i];
  return nlist;
}
static int fake_open(const char *magnet, const char *ih) {
  (void)magnet;
  (void)ih;
  return 0;
}
static int fake_stream(const char *ih, uint32_t idx, char *url, int cap) {
  (void)ih;
  streamed = (int)idx;
  snprintf(url, (size_t)cap, "http://127.0.0.1:1/%u", idx);
  return 1;
}
static const char *fake_error(const char *ih) {
  (void)ih;
  return "";
}
static int fake_stats(sbe_stats *out) {
  (void)out;
  return -1;
}
static uint64_t down, up;
static void fake_limits(uint64_t a, uint64_t b) {
  down = a;
  up = b;
}
static void fake_remove(const char *ih) {
  (void)ih;
}
static void fake_remove_all(void) {}
static void fake_window(uint64_t b) {
  (void)b;
}
static const sbe_api FAKE = { .files = fake_files,
                              .open = fake_open,
                              .stream = fake_stream,
                              .error = fake_error,
                              .stats = fake_stats,
                              .limits = fake_limits,
                              .remove = fake_remove,
                              .remove_all = fake_remove_all,
                              .window = fake_window };

/* ---- the rest of the app ---- */
VidState video_state(void) {
  return VID_PLAYING;
}
static const char *server; /* the setting's address, NULL none */
const char *store_get(const char *k, const char *d) {
  return server && !strcmp(k, "lanStream") ? server : d;
}
const char *store_data_dir(void) {
  return "/nonexistent";
}
long long cache_cap_bytes(void) {
  return 0;
}
long long cache_kept_bytes(void) {
  return 0;
}
int plat_mem_total_mb(void) {
  return 4096;
}
int plat_mem_free_mb(void) {
  return 2048;
}
void plat_thread_background(int n) {
  (void)n;
}
int usb_cache_on(UsbDrive *d) {
  (void)d;
  return 0;
}
void usb_cache_root(char *out, size_t cap, const char *mnt) {
  snprintf(out, cap, "%s/io.github.betterstremio.origin-cache", mnt);
}
int usb_drive(UsbDrive *d) {
  (void)d;
  return 0;
}
unsigned usb_serial(void) {
  return 0;
}
void usb_pump(void) {}
void usb_shutdown(void) {}
const char *T(const char *s) {
  return s;
}
const char *Tn(const char *en, long n) {
  (void)n;
  return en;
}
const char *T1(const char *s, const char *k, const char *v) {
  (void)k;
  (void)v;
  return s;
}
const char *T2(const char *s, const char *k, const char *v, const char *l, const char *w) {
  (void)k;
  (void)v;
  (void)l;
  (void)w;
  return s;
}

static int failed;
static void on_stream(void *ud, const char *url, const char *err, uint64_t size, P2pBackend kind) {
  (void)ud;
  (void)size;
  (void)kind;
  if (!url)
    fprintf(stderr, "     (%s)\n", err);
}
/* the file that plays when the addon names `want` (-1: none), or -1 */
#define TORRENT "p2p://0123456789abcdef0123456789abcdef01234567/"
static int played(const char *want) {
  char url[200];
  streamed = -1;
  snprintf(url, sizeof url, TORRENT "%s?", want);
  p2p_resolve_local(url, on_stream, NULL);
  for (int i = 0; i < 4 && R.on; i++)
    p2p_pump();
  p2p_player_closed();
  return streamed;
}
static void check(const char *name, int got, int want) {
  printf("%s %s\n", got == want ? "ok  " : "FAIL", name);
  if (got != want)
    printf("     file %d, not %d\n", got, want);
  failed += got != want;
}
static void pack(int n, const char *ext) {
  nlist = n;
  for (int i = 0; i < n; i++) {
    snprintf(list[i].path, sizeof list[i].path, "Pack/Episode %04d%s", i + 1, ext);
    list[i].size = 300000000u + (uint64_t)(i == 7) * 1000;
  }
}

static int yes(void) {
  return 1;
}
static int no(void) {
  return 0;
}
int main(void) {
  E = &FAKE;
  ENG_SET(ENG_ON);
  __atomic_store_n(&cleaning, 0, __ATOMIC_RELEASE);
  pack(24, ".mkv");
  check("an episode of a season", played("3"), 3);
  check("no file named: the largest video", played(""), 7);
  check("a file the pack does not have: none, not another episode", played("30"), -1);
  pack(1100, ".mkv");
  check("episode 1000 of a series in one stream", played("999"), 999);
  check("... its last", played("1099"), 1099);
  check("... one past it", played("1100"), -1);
  static const char *const ext[] = { ".wmv", ".m2ts", ".mpg", ".flv", ".ogm", ".rmvb" };
  for (unsigned i = 0; i < sizeof ext / sizeof *ext; i++) {
    char name[60];
    pack(12, ext[i]);
    snprintf(name, sizeof name, "an episode of a pack of %s files", ext[i]);
    check(name, played("3"), 3);
  }
  /* a paused film stops giving after five minutes, and gives again when it plays */
  memset(&A, 0, sizeof A);
  snprintf(A.ih, sizeof A.ih, "x");
  limits_set();
  int full = (int)up;
  double t = 1000;
  rest_watch(t, VID_PLAYING);
  for (int i = 0; i < 299; i++)
    rest_watch(++t, VID_PAUSED);
  check("paused for a while: sends as before", (int)up, full);
  for (int i = 0; i < 3; i++)
    rest_watch(++t, VID_PAUSED);
  check("paused for five minutes: almost nothing", (int)up, 16 * 1024);
  A.size = 7200ull * 1048576;
  for (int i = 0; i < 20; i++)
    p2p_pace(1, 0, 7200, 60); /* (the pace changes as it starts again) */
  check("a new pace keeps the rest", (int)up, 16 * 1024);
  check("... and takes its own cap", (int)down, 2 * 1048576);
  rest_watch(++t, VID_PLAYING);
  check("plays again: sends as before", (int)up, full);
  check("... at the pace it had", (int)down, 2 * 1048576);
  for (int i = 0; i < 2000; i++)
    rest_watch(++t, i % 200 ? VID_PAUSED : VID_BUFFERING);
  check("short pauses are no rest", (int)up, full);
  for (int i = 0; i < 2000; i++)
    rest_watch(++t, VID_IDLE);
  check("a film in another player app is no pause", (int)up, full);
  /* a phone that leaves the Wi-Fi sends little, and as before when it is back */
  mobile_watch(++t, no);
  check("on Wi-Fi: sends as before", (int)up, full);
  mobile_watch(t + 5, yes);
  check("... asked every ten seconds only", (int)up, full);
  mobile_watch(t += 10, yes);
  check("on mobile data: little", (int)up, 64 * 1024);
  for (int i = 0; i < 302; i++)
    rest_watch(++t, VID_PAUSED);
  check("... and paused for five minutes: less", (int)up, 16 * 1024);
  rest_watch(++t, VID_PLAYING);
  check("... and plays again: little", (int)up, 64 * 1024);
  mobile_watch(t += 10, no);
  check("back on Wi-Fi: sends as before", (int)up, full);
  /* it counts from the start: no list of files yet, and the engine sends already */
  phoneData = 1;
  nlist = -1;
  up = (uint64_t)full;
  p2p_resolve_local("p2p://0123456789abcdef0123456789abcdef01234567/3?", on_stream, NULL);
  for (int i = 0; i < 4; i++)
    p2p_pump();
  check("on mobile data while the film loads: little", R.on && !A.ih[0] ? (int)up : -1, 64 * 1024);
  pack(12, ".mkv");
  for (int i = 0; i < 4 && R.on; i++)
    p2p_pump();
  check("... and once it is ready", (int)up, 64 * 1024);
  p2p_player_closed();
  /* the addon names no file: the episode by its name, not the largest file */
  static const struct {
    const char *path[4]; /* (the last is the largest) */
    int season, episode, want;
  } P[] = {
    { { "Show.S01/Show.S01E01.mkv", "Show.S01/Show.S01E02.mkv", "Show.S01/Show.S01E02.nfo",
        "Show.S01/Show.S01E10.mkv" },
      1,
      2,
      1 },
    { { "Show/S01E05.mkv", "Show/S02E05.mkv", "Show/S02E06.mkv", "Show/S03E05.mkv" }, 2, 5, 1 },
    { { "Show/Season 1/05.mkv", "Show/Season 2/05.mkv", "Show/Season 2/06.mkv", "Show/Extras.mkv" }, 2, 5, 1 },
    { { "[G] Show - 04.mkv", "[G] Show - 05.mkv", "[G] Show - 06.mkv", "[G] Show - 07.mkv" }, -1, 5, 1 },
    { { "Show.S01E01.mkv", "Show.S01E02.mkv", "Show.S01E03.mkv", "Show.S01E04.mkv" }, 1, 9, 3 }, /* (not there) */
    { { "[G] Show S3 - 04.mkv", "[G] Show S3 - 05.mkv", "[G] Show S3 - 06.mkv", "[G] Show S3 - 08.mkv" }, -1, 5, 1 },
    { { "Sample.S01E05.mkv", "Subs/S01E05.srt", "readme.txt", "a8f7c9.mkv" }, 1, 5, 3 },
    { { "Film.mkv", "Sample.mkv", "Film 2.mkv", "Film 3.mkv" }, 0, 0, 3 },
  };
  for (unsigned i = 0; i < sizeof P / sizeof *P; i++) {
    nlist = 4;
    for (int k = 0; k < 4; k++) {
      snprintf(list[k].path, sizeof list[k].path, "%s", P[i].path[k]);
      list[k].size = 300000000u + (uint64_t)k * 1000;
    }
    p2p_episode(P[i].season, P[i].episode, i % 2 ? NULL : "Show.S01");
    check(P[i].path[P[i].want], played(""), P[i].want);
    check("... found by the episode, or known to be wrong", p2p_pack_wrong(TORRENT "?"), P[i].want == 3);
  }
  p2p_episode(1, 1, NULL);
  check("a file named by the addon goes first", played("2"), 2);
  check("... and the episode is forgotten after it", played(""), 3);
  p2p_episode(0, 0, "film 2.MKV");
  check("a film of a collection by the name the addon gave", played(""), 2);
  check("... found so", p2p_pack_wrong(TORRENT "?"), 0);
  check("... and the name is forgotten after it", played(""), 3);
  check("the largest one only: not found by an episode", p2p_pack_wrong(TORRENT "?"), 1);
  check("... nothing is said of another torrent", p2p_pack_wrong("p2p://89abcdef0123456789abcdef0123456789abcdef/?"),
        0);
  check("... nor of a link", p2p_pack_wrong("https://example.com/a.mkv"), 0);
  server = "192.168.1.2";
  check("a server that chooses the file: a pack not tried yet",
        p2p_pack_wrong("p2p://89abcdef0123456789abcdef0123456789abcdef/?tr=a"), 1);
  check("... not one whose file is named", p2p_pack_wrong("p2p://89abcdef0123456789abcdef0123456789abcdef/2?tr=a"), 0);
  server = NULL;
  p2p_episode(0, 0, "Film 2.mkv");
  check("... a number goes before a name", played("0"), 0);
  puts(failed ? "p2p: FAILED" : "p2p: all passed");
  return failed != 0;
}
