/* Which file of a P2P stream plays (core/p2p.c): the engine is a table here, whose files the test sets. */
#undef SB_P2P_DISK_ONLY
#define SB_P2P_DISK_ONLY 1 /* (nothing of a running app in /tmp is swept) */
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
static void fake_limits(uint64_t a, uint64_t b) {
  (void)a;
  (void)b;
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
const char *store_get(const char *k, const char *d) {
  (void)k;
  return d;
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
static int played(const char *want) {
  char url[200];
  streamed = -1;
  snprintf(url, sizeof url, "p2p://0123456789abcdef0123456789abcdef01234567/%s?", want);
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
  puts(failed ? "p2p: FAILED" : "p2p: all passed");
  return failed != 0;
}
