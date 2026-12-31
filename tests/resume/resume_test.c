/* The app suspended and back (iOS, tvOS): the system has taken the listening sockets of its local servers, whose
   descriptors stay open. The stream proxy, the phone page and the receiver for a phone must answer again, on the ports
   they had. On a Mac the sockets are taken by the call the system itself uses for it; elsewhere they are shut down,
   which leaves accept() failing in the same way. Built and run by tests/resume/run.sh. */
#include "core/app.h"
#include "core/applog.h"
#include "core/cast.h"
#include "core/collections.h"
#include "core/hproxy.h"
#include "core/httpd.h"
#include "core/i18n.h"
#include "core/logseal.h"
#include "core/net.h"
#include "core/usenet.h"
#include "platform/plat.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/* ---- what the code under test takes from the rest of the app ---- */
uint32_t ACC, ACC2;
void SDL_Delay(Uint32 ms) {
  usleep(ms * 1000);
}
int plat_random(void *p, int n) {
  memset(p, 7, (size_t)n);
  return 1;
}
void plat_thread_background(int level) {}
void usenet_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx) {}
int plat_mem_free_mb(void) {
  return 600;
}
NetJar *net_jar_new(const char *url, const char *headers) {
  return NULL;
}
NetJar *net_jar_ref(NetJar *j) {
  return j;
}
void net_jar_unref(NetJar *j) {}
int net_pipe_jar(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec,
                 NetJar *jar) {
  hs("HTTP/1.1 200 OK\r\n", ud);
  hs("Content-Length: 4\r\n", ud);
  hs("\r\n", ud);
  sink((const unsigned char *)"film", 4, ud);
  return 200;
}
int net_pipe_sync(const char *url, const char *headers, int head, NetHdrSink hs, NetSink sink, void *ud, int stallSec) {
  return net_pipe_jar(url, headers, head, hs, sink, ud, stallSec, NULL);
}
int col_parse_text(const char *text, ColSet *out) {
  return -1;
}
void col_free(ColSet *s) {}
const char *i18n_lang(void) {
  return "en";
}
int i18n_rtl(void) {
  return 0;
}
const char *T(const char *s) {
  return s;
}
char *applog_text(int tail) {
  return NULL;
}
char *logscrub_share(const char *s) {
  return NULL;
}
static const char *kept(const char *key, const char *def) {
  return def;
}
static void keep(const char *key, const char *value) {}

static int fails;
static void verdict(const char *what, int ok) {
  printf("  %s: %s\n", what, ok ? "ok" : "FAIL");
  fails += !ok;
}
static int port_of(int fd) { /* of a socket that listens; 0: it is none */
  struct sockaddr_in a;
  socklen_t l = sizeof a;
  int on = 0;
  socklen_t ol = sizeof on;
  if (getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &on, &ol) || !on || getsockname(fd, (struct sockaddr *)&a, &l) ||
      a.sin_family != AF_INET)
    return 0;
  return ntohs(a.sin_port);
}
static void suspended(void) {
#ifdef __APPLE__
  if (!syscall(SYS_pid_shutdown_sockets, getpid(), 2))
    return;
  printf("  (the system's own call was refused: %s)\n", strerror(errno));
#endif
  for (int fd = 3; fd < 200; fd++)
    if (port_of(fd))
      shutdown(fd, SHUT_RDWR);
}
/* the first line of the answer to GET path on this port; "" when nobody is there */
static const char *ask(int port, const char *path) {
  static char out[4096];
  out[0] = 0;
  int s = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons((unsigned short)port);
  struct timeval tv = { 2, 0 };
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  if (!connect(s, (struct sockaddr *)&a, sizeof a)) {
    char req[600];
    int k = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: x\r\n\r\n", path);
    if (send(s, req, (size_t)k, 0) == k) {
      size_t got = 0;
      ssize_t r;
      while (got < sizeof out - 1 && (r = recv(s, out + got, sizeof out - 1 - got, 0)) > 0)
        got += (size_t)r;
      out[got] = 0;
    }
  }
  close(s);
  return out;
}
static int soon(int port, const char *path, const char *want) { /* within 5 s or so */
  for (time_t end = time(NULL) + 5; time(NULL) <= end;) {
    if (strstr(ask(port, path), want))
      return 1;
    usleep(100000);
  }
  return 0;
}
static int phone_connects(void) { /* the receiver runs on this thread: connected, then taken by its next ticks */
  int s = socket(AF_INET, SOCK_STREAM, 0), ok = 0;
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons(CAST_WS_PORT);
  ok = !connect(s, (struct sockaddr *)&a, sizeof a);
  close(s);
  return ok;
}

int main(void) {
  char film[600], page[200];
  int fp = 0, pp = 0;
  signal(SIGPIPE, SIG_IGN);
  verdict("the film has a local address", hproxy_url("http://a.example/film.mkv", "X: 1", "", film, sizeof film) &&
                                              sscanf(film, "http://127.0.0.1:%d", &fp) == 1);
  const char *filmPath = strstr(film, "/s/");
  verdict("it answers", filmPath && soon(fp, filmPath, "film"));
  setenv("SB_PHONE_TOKEN", "0123456789abcdef", 1);
  int up = httpd_start();
  for (int p = HTTPD_PORT; up && p < HTTPD_PORT + HTTPD_PORTS && !pp; p++)
    if (strstr(ask(p, "/t/0123456789abcdef"), "200 OK"))
      pp = p;
  verdict("the phone page answers", pp != 0);
  CastHooks h = { .plat = "tv", .ver = "0", .get = kept, .set = keep };
  int cast = cast_start(&h);
  cast_tick();
  verdict("a phone reaches the receiver", cast && phone_connects());
  for (int turn = 1; turn <= 2; turn++) {
    printf(" suspended and back, %d\n", turn);
    suspended();
    verdict("the film's address answers again", soon(fp, filmPath, "film"));
    snprintf(page, sizeof page, "/t/0123456789abcdef");
    verdict("the phone page answers again, on its port", soon(pp, page, "200 OK"));
    int ok = 0;
    for (int i = 0; i < 100 && !ok; i++) {
      cast_tick();
      ok = phone_connects();
      usleep(50000);
    }
    verdict("a phone reaches the receiver again", ok);
  }
  cast_stop();
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
