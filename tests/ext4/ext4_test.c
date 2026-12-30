/* When the app asks for an EXT4 drive, with the TV and the clock played here */
#include "platform/webos/ext4_webos.c"
static char *kept, sent[16][400];
static int nsent, fails;
static const char *say = "off";
static double clk;
double app_now(void) {
  return clk;
}
const char *store_get(const char *k, const char *d) {
  (void)k;
  return kept ? kept : d;
}
void store_set(const char *k, const char *v) {
  (void)k;
  free(kept);
  kept = strdup(v);
}
char *plat_luna_call(const char *uri, const char *p, int ms) {
  (void)uri;
  (void)ms;
  snprintf(sent[nsent++ % 16], sizeof *sent, "%s", p);
  char b[200];
  if (!say)
    return NULL;
  snprintf(b, sizeof b, "{\"returnValue\":true,\"stdoutString\":\"a line\\nORIGIN_EXT4=%s\\n\",\"stderrString\":\"\"}",
           strcmp(say, "allowed") || strstr(p, "adopt") ? say : "ok");
  return strdup(b);
}
static void run_for(double s) { /* frames, each waiting for a worker that runs */
  for (double end = clk + s; clk < end; clk += 0.5) {
    plat_ext4_pump();
    for (;;) {
      pthread_mutex_lock(&mu);
      int b = busy;
      pthread_mutex_unlock(&mu);
      if (b != 1)
        break;
      usleep(200);
    }
  }
}
static void ok(const char *what, int is) {
  printf("%s %s\n", is ? "ok  " : "FAIL", what);
  fails += !is;
}
#define LAST sent[(nsent - 1) % 16]
int main(void) {
  if (!plat_ext4_can()) {
    puts("this kernel has no EXT4: left out");
    return 0;
  }
  say = NULL;
  run_for(30);
  ok("no Homebrew Channel: asked once, nothing decided", nsent == 1 && !kept && plat_ext4_state() == EXT4_OFF);
  adopted = 0;
  say = "off";
  run_for(30);
  ok("no earlier version: off, and never asked again", nsent == 2 && !strcmp(kept, "false"));
  adopted = 0;
  run_for(30);
  ok("off: the TV is not asked for anything", nsent == 2);
  free(kept);
  kept = NULL;
  say = "allowed";
  run_for(1.5);
  ok("an earlier version was allowed: on", !strcmp(kept, "true"));
  say = "ok";
  run_for(60);
  char want[40];
  snprintf(want, sizeof want, "mount %u %u %d\"", (unsigned)getuid(), (unsigned)getgid(), (int)getpid());
  ok("mounted once, for this app's user and process", nsent == 4 && strstr(LAST, want) && plat_ext4_state() == EXT4_OK);
  drives++;
  say = "none";
  unsigned was = plat_ext4_serial();
  run_for(600);
  ok("the drives changed and it is gone: said, tried for a while, then left",
     nsent > 8 && nsent < 16 && plat_ext4_state() == EXT4_NONE && plat_ext4_serial() == was + 1);
  int n = nsent;
  drives++;
  say = "ok";
  run_for(5);
  ok("back: mounted at once", nsent == n + 1 && plat_ext4_state() == EXT4_OK);
  store_set("", "false");
  plat_ext4_remove(1);
  say = "off";
  run_for(5);
  ok("switched off, with the cache", nsent == n + 2 && strstr(LAST, "remove cache\"") && plat_ext4_state() == EXT4_OFF);
  store_set("", "true");
  say = "ok";
  run_for(5);
  store_set("", "false");
  plat_ext4_remove(0);
  store_set("", "true");
  run_for(5);
  ok("off and on again before the TV answered: unmounted, then mounted",
     nsent == n + 5 && strstr(LAST, "mount ") && plat_ext4_state() == EXT4_OK);
  plat_ext4_remove(0);
  store_set("", "false");
  say = "busy";
  run_for(4);
  int tried = nsent - n - 5;
  say = "off";
  run_for(4);
  ok("switched off while the script is still at it: asked again until it is done",
     tried > 1 && tried < 6 && nsent == n + 6 + tried && strstr(LAST, "remove\""));
  store_set("", "true");
  say = "busy";
  run_for(4);
  ok("busy is no failure yet", plat_ext4_state() == EXT4_WAIT);
  n = nsent - 5;
  drives++;
  say = NULL;
  run_for(300);
  ok("no root: said, a few tries", plat_ext4_state() == EXT4_NOROOT && nsent == n + 9);
  char a[24];
  answer_of("{\"stdoutString\":\"ORIGIN_EXT4=a-word-much-longer-than-any-of-ours\"}", a, sizeof a);
  ok("a long answer is cut", strlen(a) == sizeof a - 1);
  answer_of("not json", a, sizeof a);
  ok("no answer at all", !strcmp(a, "noroot"));
  free(kept);
  printf("fails: %d\n", fails);
  return fails != 0;
}
