/* Requests on a kept connection that leads nowhere any more (net.c, SILENT_MS): each lane has its answer after a few
   seconds, on a new connection, not a failure after its whole time; and what comes next does not wait at all. Run by
   tests/netdead/run.sh. */
#include "../../src/core/net.c"
#include <netinet/in.h>
#include <sys/socket.h>
unsigned SDL_GetTicks(void) {
  return (unsigned)ms_now();
}
const char *plat_device_name(void) {
  return "test";
}
int plat_mem_total_mb(void) {
  return 2048;
}
void plat_thread_background(int level) {
  (void)level;
}
const char *update_current(void) {
  return "0";
}
static int fails, status;
static void on_done(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b;
  (void)n;
  (void)ud;
  status = st;
}
static char url[80];
static void more(int slow, int n) { /* n at once, so that the lane keeps some connections */
  for (int i = 0; i < n; i++)
    net_get_timeout(url, slow ? 45000 : 20000, on_done, NULL);
  while (net_pending()) {
    net_pump();
    usleep(2000);
  }
}
/* 0: a quick request, 1: an addon's (45 s), 2: a thread's own, 3: something sent */
static void ask(const char *what, int kind, double least, double most) {
  unsigned long long t0 = ms_now();
  size_t n;
  status = -1;
  if (kind == 2)
    free(net_fetch_sync_hdr(url, NULL, &n, &status, 20000));
  else if (kind == 3)
    net_post_json(url, "{}", on_done, NULL);
  else
    net_get_timeout(url, kind ? 45000 : 20000, on_done, NULL);
  while (status < 0) {
    net_pump();
    usleep(2000);
  }
  double s = (double)(ms_now() - t0) / 1000;
  int ok = status == 200 && s >= least && s <= most;
  printf("  %-52s %4.1f s, %d  %s\n", what, s, status, ok ? "ok" : "FAIL");
  fails += !ok;
}
static void silence(int port) { /* (asked for on a connection of its own) */
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  char b[200];
  static const char ask[] = "GET /silence HTTP/1.1\r\n\r\n";
  if (connect(fd, (struct sockaddr *)&a, sizeof a) || write(fd, ask, sizeof ask - 1) < 0 || read(fd, b, sizeof b) <= 0)
    fails++;
  usleep(400000);
  close(fd);
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 2;
  snprintf(url, sizeof url, "http://127.0.0.1:%s/x", argv[1]);
  net_init(NULL);
  net_keep_this_thread();
  more(0, 20);
  more(1, 6);
  ask("(a connection is kept)", 2, 0, 1);
  silence(atoi(argv[1]));
  ask("a thread's own request on a dead connection", 2, 5, 9);
  ask("then a quick one, on a new one at once", 0, 0, 1);
  ask("and an addon's", 1, 0, 1);
  more(0, 20);
  silence(atoi(argv[1]));
  ask("something sent, on a dead connection", 3, 5, 9);
  ask("and again", 3, 0, 1);
  for (int i = 0; i < 6; i++) /* (the first ones take no kept connection: the last find was not long ago) */
    more(1, 9);
  silence(atoi(argv[1]));
  ask("an addon's, on its two dead connections", 1, 5, 16); /* (it keeps two, and tries both) */
  ask("and a quick one after it", 0, 0, 1);
  return fails != 0;
}
