/* A crash on an Apple system is written with its place (src/core/crash_apple.h): a child process crashes a few calls
   deep, on its main thread and on another one, and the lines it leaves name this program, the thread and the callers.
 */
#include "core/crash_apple.h"
#include <stdlib.h>
#include <sys/wait.h>

static int fd, fails;
#define CHECK(c, what)                                     \
  do {                                                     \
    if (!(c)) {                                            \
      fails++;                                             \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, what); \
    }                                                      \
  } while (0)
static void on_sig(int sig, siginfo_t *si, void *uc) {
  (void)sig;
  crash_apple_write(fd, "1.2.3", si, uc);
  _exit(7);
}
__attribute__((noinline)) static int deep(int n, volatile int *p) {
  int v = n ? deep(n - 1, p) : (*p = 1);
  __asm__ volatile("" : : "r"(v)); /* (kept a real call) */
  return v + 1;
}
static void *on_thread(void *a) {
  (void)a;
  pthread_setname_np("worker");
  deep(3, NULL);
  return NULL;
}
static int count(const char *s, const char *w) {
  int n = 0;
  for (; (s = strstr(s, w)); s++)
    n++;
  return n;
}
static void run(int thread) {
  char path[] = "/tmp/crashapple-XXXXXX", b[8192];
  fd = mkstemp(path);
  pid_t pid = fork();
  if (!pid) {
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = on_sig;
    a.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &a, NULL);
    sigaction(SIGBUS, &a, NULL);
    pthread_t t;
    if (!thread)
      deep(3, NULL);
    else if (!pthread_create(&t, NULL, on_thread, NULL))
      pthread_join(t, NULL);
    _exit(0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  ssize_t n = pread(fd, b, sizeof b - 1, 0);
  b[n > 0 ? n : 0] = 0;
  close(fd);
  unlink(path);
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 7, "the report came to its end");
  CHECK(strstr(b, "[crash] version 1.2.3 build ") && !strstr(b, "build  addr"), "the version and the build");
  CHECK(strstr(b, thread ? "thread worker" : "thread main"), "the thread");
  CHECK(strstr(b, "frame pc crashapple_test+0x"), "the place");
  CHECK(count(b, "frame up crashapple_test+0x") >= 3, "the callers");
  CHECK(strstr(b, "[crash] end\n"), "the end");
  if (fails)
    printf("%s", b);
}
int main(void) {
  crash_apple_start();
  run(0);
  run(1);
  printf(fails ? "%d FAILED\n" : "all ok\n", fails);
  return fails != 0;
}
