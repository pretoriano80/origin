/* stderr becomes a pipe; a thread reads it, passes every byte on to where stderr went before (so the terminal
   and /tmp/<appid>.log read as they always did) and keeps each line scrubbed and time-stamped in applog.log in
   the data folder (400 KB, then the newer half is kept) and in memory (the last 300). A crash puts stderr back
   before the crash report is written, so the report reaches the terminal / device log even though this
   thread never sees it. */
#include "core/applog.h"
#include "core/logseal.h"
#include "core/sbthread.h"
#include "core/net.h"
#include "core/update.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#if defined(__linux__) && (defined(__arm__) || defined(__aarch64__))
#define SB_CRASH_FRAMES 1
#include <ucontext.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#ifdef __APPLE__
#include "core/crash_apple.h"
#endif
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#ifdef __ANDROID__
#include <sys/socket.h>
#endif
#ifndef SB_APP_ID
#define SB_APP_ID "io.github.betterstremio.origin"
#endif

#define APPLOG_MAX (400 * 1024)
#define RING 300
static int teeFd = -1, fileFd = -1, pipeR = -1;
static int errFd =
    2; /* stderr's own fd: 2, except in a Windows app started without a console, where it is whatever freopen gave */
static volatile int exiting, drained;
static int sideR = -1, sideW = -1;
/* this build's id: tools/elfstrip.py writes a hash of the linked binary over the dots, so a crash report names the
   exact build its addresses belong to (getlogs.js names them only from that build's symbols) */
__attribute__((used)) static const char buildId[] = "SBBUILDID:................................";
const char *applog_build_id(void) {
  return buildId + 10;
}
static char filePath[1100],
    crashVer[32] = "?"; /* (the version read before any crash: nothing is read in the handler) */
static long fileSize;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
/* Keep a fixed-size display summary even if the startup lines rotate out. */
static int firstW, firstH, lastW, lastH, ram, resizes;
void applog_display(int width, int height, int ramMb) {
  if (width <= 0 || height <= 0)
    return;
  pthread_mutex_lock(&mu);
  if (!firstW) {
    firstW = width;
    firstH = height;
  } else if (lastW != width || lastH != height)
    resizes++;
  lastW = width;
  lastH = height;
  if (ramMb > 0)
    ram = ramMb;
  pthread_mutex_unlock(&mu);
}
static char *ring[RING];
static int ringHead, ringN;

static void write_all(int fd, const char *p, size_t n) {
  while (n && fd >= 0) {
    ssize_t w = write(fd, p, n);
    if (w < 0) {
      if (errno == EINTR)
        continue;
      return;
    }
    p += w;
    n -= (size_t)w;
  }
}
/* 2026-10-25T10:33:00.123Z, as new Date().toISOString() */
static void iso_now(char out[32]) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  time_t t = tv.tv_sec;
  struct tm tm;
  gmtime_r(&t, &tm);
  snprintf(out, 32, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
           tm.tm_min, tm.tm_sec, (int)(tv.tv_usec / 1000));
}
static void rotate(void) {
  FILE *f = fopen(filePath, "rb");
  if (!f)
    return;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  long from = n - APPLOG_MAX / 2;
  if (from < 0)
    from = 0;
  char *b = malloc((size_t)(n - from) + 1);
  fseek(f, from, SEEK_SET);
  size_t g = fread(b, 1, (size_t)(n - from), f);
  fclose(f);
  size_t k = 0;
  if (from > 0) {
    while (k < g && b[k] != '\n')
      k++;
    if (k < g)
      k++;
  } /* from the next whole line */
  char tmp[1200];
  snprintf(tmp, sizeof tmp, "%s.tmp", filePath);
  FILE *o = fopen(tmp, "wb");
  if (o) {
    fwrite(b + k, 1, g - k, o);
    fclose(o);
  }
  close(fileFd); /* first: Windows replaces no file that is open, and the log grew on and on */
  fileFd = -1;
  if (o)
    rename(tmp, filePath);
  free(b);
  fileFd = open(filePath, O_WRONLY | O_CREAT | O_APPEND, 0644);
  fileSize = (long)(g - k);
}
static void take_line(const char *line) {
  if (!*line)
    return;
  char *s = logscrub_line(line), ts[32];
  iso_now(ts);
  size_t n = strlen(ts) + 1 + strlen(s) + 1;
  char *e = malloc(n + 1);
  snprintf(e, n + 1, "%s %s\n", ts, s);
  free(s);
  write_all(fileFd, e, n);
  fileSize += (long)n;
  if (fileSize > APPLOG_MAX)
    rotate();
  e[n - 1] = 0;
  pthread_mutex_lock(&mu);
  if (ringN == RING) {
    free(ring[ringHead]);
    ring[ringHead] = e;
    ringHead = (ringHead + 1) % RING;
  } else
    ring[(ringHead + ringN++) % RING] = e;
  pthread_mutex_unlock(&mu);
}
static void feed_lines(const char *buf, size_t n, char *line, size_t *ln) {
  for (size_t i = 0; i < n; i++) {
    if (buf[i] == '\n' || *ln == 4095) {
      line[*ln] = 0;
      take_line(line);
      *ln = 0;
      if (buf[i] == '\n')
        continue;
    }
    line[(*ln)++] = buf[i];
  }
}
#ifdef __ANDROID__
static void take_side(void) {
  static char sideBuf[32768], sideLine[4096];
  ssize_t m;
  while ((m = recv(sideR, sideBuf, sizeof sideBuf, MSG_DONTWAIT)) > 0) {
    write_all(teeFd, sideBuf, (size_t)m);
    size_t sl = 0;
    feed_lines(sideBuf, (size_t)m, sideLine, &sl);
    if (sl) {
      sideLine[sl] = 0;
      take_line(sideLine);
    }
  }
}
#endif
static void *reader(void *arg) {
  (void)arg;
  static char buf[8192], line[4096];
  size_t ln = 0;
  for (;;) {
    struct pollfd p[2] = { { pipeR, POLLIN, 0 }, { sideR, POLLIN, 0 } };
    int r = poll(p, sideR >= 0 ? 2 : 1, exiting ? 0 : 250);
    if (r <= 0) {
      if (exiting)
        break;
      continue;
    }
#ifdef __ANDROID__
    if (sideR >= 0 && (p[1].revents & POLLIN))
      take_side();
#endif
    if (!(p[0].revents & (POLLIN | POLLHUP | POLLERR)))
      continue;
    ssize_t n = read(pipeR, buf, sizeof buf);
    if (n == 0)
      break;
    if (n < 0) {
      if (errno == EAGAIN || errno == EINTR)
        continue;
      break;
    }
    write_all(teeFd, buf, (size_t)n);
    feed_lines(buf, (size_t)n, line, &ln);
  }
#ifdef __ANDROID__
  if (sideR >= 0)
    take_side();
#endif
  drained = 1;
  return NULL;
}
/* the normal end: what is still in the pipe reaches the terminal before the process goes */
static void at_exit(void) {
  if (teeFd < 0)
    return;
  fflush(stderr);
  dup2(teeFd, errFd);
  exiting = 1;
  for (int i = 0; i < 100 && !drained; i++)
    usleep(5000);
}
/* ---- crashes: stderr straight to its old place, the pipe's rest after it, then the app's own handler ---- */
static const int SIGS[] = { SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE, SIGALRM };
static struct sigaction oldAct[sizeof SIGS / sizeof SIGS[0]];
static void drain_now(void) {
  char b[4096];
  ssize_t n;
  dup2(teeFd, errFd);
  while ((n = read(pipeR, b, sizeof b)) > 0)
    write_all(teeFd, b, (size_t)n);
#ifdef __ANDROID__
  if (sideR >= 0) {
    static char sideBuf[32768];
    while ((n = recv(sideR, sideBuf, sizeof sideBuf, MSG_DONTWAIT)) > 0)
      write_all(teeFd, sideBuf, (size_t)n);
  }
#endif
}
#ifdef SB_CRASH_FRAMES
/* The code of the app's libraries, the engine and the C library, as the kernel lists it when a crash happens: the
   report names a code address by library and offset, which a build's symbols can turn into a function (the app is a
   library on Android, so no address range of the main program says where its code is; and Thumb code has odd
   addresses). The offset is the address the build's symbols use: the address less where the library starts (its first
   mapping), or the address itself for a program that is not position-independent (webOS's), else the offset into the
   file. */
typedef struct {
  unsigned long lo, hi, bias;
  char name[64];
} CrashMod;
static CrashMod crashMods[48];
static int crashN;
static unsigned long crashStackHi; /* the end of the readable mapping that holds the stack pointer (0: none) */
static unsigned long crash_hex(const char **p) {
  unsigned long v = 0;
  for (;; (*p)++) {
    char c = **p;
    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (d < 0)
      return v;
    v = v * 16 + (unsigned long)d;
  }
}
static void crash_maps(unsigned long sp) {
  crashN = 0;
  crashStackHi = 0;
  int mf = open("/proc/self/maps", O_RDONLY);
  if (mf < 0)
    return;
  static char mb[4096];
  static char ln[512];
  size_t ll = 0;
  unsigned long fileLo = 0, fileHash = 0; /* the last file mapped from its start, and its path's hash */
  int fileElf = 0; /* 0: not an ELF file's start, 2: a program, 3: a library */
  ssize_t r; /* line by line, the whole file */
  while ((r = read(mf, mb, sizeof mb)) > 0)
    for (ssize_t q = 0; q < r; q++) {
      if (mb[q] != '\n') {
        if (ll < sizeof ln - 1)
          ln[ll++] = mb[q];
        continue;
      }
      ln[ll] = 0;
      /* "lo-hi perms offset dev inode path" */
      const char *c = ln;
      unsigned long lo = crash_hex(&c), hi = 0;
      if (*c == '-') {
        c++;
        hi = crash_hex(&c);
      }
      int wf = *c == ' ' && c[1] && c[2] && c[3] && c[4] && c[5] == ' '; /* (a well-formed line) */
      const char *perm = wf ? c + 1 : "----";
      if (sp >= lo && sp < hi && perm[0] == 'r')
        crashStackHi = hi;
      const char *path = strchr(ln, '/');
      c = perm + 5;
      unsigned long off = wf ? crash_hex(&c) : 1, hash = 2166136261UL;
      for (const char *h = path; h && *h; h++)
        hash = (hash ^ (unsigned char)*h) * 16777619UL;
      if (path && off == 0) { /* a file's start: its ELF header (the mapping is readable) says program or library */
        const unsigned char *e = (const unsigned char *)lo;
        fileLo = lo;
        fileHash = hash;
        fileElf = perm[0] == 'r' && hi - lo >= 18 && e[0] == 0x7f && e[1] == 'E' && e[2] == 'L' && e[3] == 'F' &&
                          (e[16] == 2 || e[16] == 3) && !e[17]
                      ? e[16]
                      : 0;
      }
      if (path && perm[2] == 'x' && hi > lo && crashN < 48 &&
          (strstr(path, "/data/app/") || strstr(path, "libc.so") || strstr(path, "libc-") || strstr(path, "libstdc") ||
           strstr(path, "libc++") || strstr(path, "stremioorigin") || strstr(path, "libsbengine") ||
           strstr(path, "libsbdts"))) {
        CrashMod *m = &crashMods[crashN++];
        m->lo = lo;
        m->hi = hi;
        m->bias = fileElf && fileHash == hash ? (fileElf == 2 ? 0 : fileLo) : lo - off;
        const char *base = strrchr(path, '/');
        snprintf(m->name, sizeof m->name, "%s", base ? base + 1 : path);
        ln[ll] = '\n';
        write_all(fileFd, "[crash] map ", 12);
        write_all(fileFd, ln, ll + 1);
      }
      ll = 0;
    }
  close(mf);
}
/* one code address on its own line, when it lies in one of those libraries (1), else nothing (0) */
static int crash_frame(const char *tag, unsigned long a) {
  unsigned long v = a & ~1UL; /* (Thumb: the lowest bit marks the mode, not the place) */
  for (int i = 0; i < crashN; i++)
    if (v >= crashMods[i].lo && v < crashMods[i].hi) {
      char b[160];
      int n = snprintf(b, sizeof b, "[crash] frame %s %s+0x%lx\n", tag, crashMods[i].name, v - crashMods[i].bias);
      if (n > 0)
        write_all(fileFd, b, (size_t)n);
      return 1;
    }
  return 0;
}
/* one report at a time: the first thread to crash writes it; another that crashes meanwhile waits for its end (a while
   at most: the default end that follows would cut it short), and the same thread failing again while writing it goes
   straight on to the app's handler (both would otherwise share the buffers above) */
static int crashOwner, crashDone;
static int crash_claim(void) {
  int me = (int)syscall(SYS_gettid), none = 0;
  if (__atomic_compare_exchange_n(&crashOwner, &none, me, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
    return 1;
  for (int i = 0; none != me && i < 200 && !__atomic_load_n(&crashDone, __ATOMIC_SEQ_CST); i++) {
    struct timespec ts = { 0, 10000000 };
    nanosleep(&ts, NULL);
  }
  return 0;
}
#endif
static void on_signal(int sig, siginfo_t *si, void *uc) {
#ifdef __APPLE__
  if (sig == SIGABRT) /* the reason (an exception's name, a failed check) was just printed: the log's thread keeps it */
    usleep(100000);
#endif
  drain_now();
#ifdef SB_CRASH_FRAMES
  int mine = crash_claim();
#endif
  if (fileFd >= 0) { /* a mark in the kept log: the next share shows that the app died here */
    char m[64] = "[crash] signal ";
    size_t k = strlen(m);
    char d[8];
    int nd = 0, v = sig;
    do {
      d[nd++] = (char)('0' + v % 10);
      v /= 10;
    } while (v && nd < 8);
    while (nd)
      m[k++] = d[--nd];
    m[k++] = '\n';
    write_all(fileFd, m, k);
#ifdef __APPLE__
    static int once; /* (another thread that crashes meanwhile, or this one again: only the mark above) */
    if (!__atomic_exchange_n(&once, 1, __ATOMIC_SEQ_CST))
      crash_apple_write(fileFd, crashVer, si, uc);
#endif
#ifdef SB_CRASH_FRAMES
    if (mine) { /* where: the version, the address, the code and its caller, the thread, the code addresses found on the
         stack (the calls that led there) named by library and offset, and where each of those libraries was loaded */
      ucontext_t *u = uc;
#if defined(__aarch64__)
      unsigned long pc = (unsigned long)u->uc_mcontext.pc, lr = (unsigned long)u->uc_mcontext.regs[30],
                    spv = (unsigned long)u->uc_mcontext.sp;
#else
      unsigned long pc = (unsigned long)u->uc_mcontext.arm_pc, lr = (unsigned long)u->uc_mcontext.arm_lr,
                    spv = (unsigned long)u->uc_mcontext.arm_sp;
#endif
      char b[600], tn[24] = "?";
      prctl(PR_GET_NAME, (unsigned long)tn, 0, 0, 0);
      tn[sizeof tn - 1] = 0;
      int n = snprintf(b, sizeof b, "[crash] version %s build %.12s addr %p pc %lx lr %lx thread %s tid %ld\n", crashVer,
                       buildId + 10, si ? si->si_addr : NULL, pc, lr, tn, (long)syscall(SYS_gettid));
      if (n > 0)
        write_all(fileFd, b, (size_t)n);
      crash_maps(spv);
      crash_frame("pc", pc);
      crash_frame("lr", lr);
      /* the stack's words up to the end of its mapping at most (one past it would fault in here, and end the app
         before its own handler) */
      const unsigned long *sp = (const unsigned long *)spv;
      unsigned long words = crashStackHi > spv && !(spv & (sizeof *sp - 1)) ? (crashStackHi - spv) / sizeof *sp : 0;
      for (unsigned long w = 0, got = 0; w < words && w < 256 && got < 24; w++)
        got += (unsigned long)crash_frame("sp", sp[w]);
      write_all(fileFd, "[crash] end\n", 12);
    }
#endif
  }
#ifdef SB_CRASH_FRAMES
  if (mine)
    __atomic_store_n(&crashDone, 1, __ATOMIC_SEQ_CST);
#endif
  for (size_t i = 0; i < sizeof SIGS / sizeof SIGS[0]; i++)
    if (SIGS[i] == sig) {
      struct sigaction *o = &oldAct[i];
      if (o->sa_flags & SA_SIGINFO) {
        if (o->sa_sigaction)
          o->sa_sigaction(sig, si, uc);
      } else if (o->sa_handler != SIG_DFL && o->sa_handler != SIG_IGN)
        o->sa_handler(sig);
      signal(sig, SIG_DFL);
      raise(sig); /* the app's handler came back (or there was none): the default end */
    }
}
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SB_ASAN_ON 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(SB_ASAN_ON)
void __sanitizer_set_death_callback(void (*cb)(void));
static void on_asan_death(void) {
  drain_now();
} /* its report went into the pipe: hand it on before the exit */
#endif

void applog_start(const char *dataDir) {
  if (teeFd >= 0)
    return;
  snprintf(crashVer, sizeof crashVer, "%s", update_current());
  snprintf(filePath, sizeof filePath, "%s/applog.log", dataDir);
  fileFd = open(filePath, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (fileFd < 0 && (errno == EACCES || errno == EPERM)) {
    unlink(filePath);
    fileFd = open(filePath, O_WRONLY | O_CREAT | O_APPEND, 0644);
  } /* left by another user (a development run as root): a new one, or nothing would be kept, a crash's mark included */
  if (fileFd >= 0) {
    struct stat st;
    if (!fstat(fileFd, &st))
      fileSize = (long)st.st_size;
    if (fileSize > APPLOG_MAX)
      rotate();
  }
  int unclean =
      0; /* did the last session end with its own exit line? (the TV ends an app for memory without a word to it) */
  {
    int fd = open(filePath, O_RDONLY);
    if (fd >= 0) {
      static char t[16385];
      off_t n = lseek(fd, 0, SEEK_END), from = n > 16384 ? n - 16384 : 0;
      lseek(fd, from, SEEK_SET);
      ssize_t g = read(fd, t, 16384);
      close(fd);
      if (g > 0) {
        t[g] = 0;
        char *st = NULL;
        for (char *q = t; (q = strstr(q, "[start] ")); q++)
          st = q;
        if (st && !strstr(st, "[exit]") && !strstr(st, "[crash]"))
          unclean = 1;
      }
    }
  }
  int p[2];
  fflush(stderr);
  if (pipe(p))
    return;
  {
    int f = fileno(stderr);
    errFd = f >= 0 ? f : 2;
  }
  teeFd = dup(errFd);
  if (teeFd < 0) {
    close(p[0]);
    close(p[1]);
    return;
  }
  fcntl(teeFd, F_SETFD, FD_CLOEXEC);
  fcntl(p[0], F_SETFD, FD_CLOEXEC);
  if (fileFd >= 0)
    fcntl(fileFd, F_SETFD, FD_CLOEXEC);
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
#ifdef F_SETPIPE_SZ
  fcntl(p[1], F_SETPIPE_SZ,
        1 << 20); /* room for bursts while the thread writes the file: the main thread must never wait on a log line */
#endif
  pipeR = p[0];
#ifdef __ANDROID__
  {
    int sp[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sp) == 0) {
      sideR = sp[0];
      sideW = sp[1];
    }
  }
#endif
  dup2(p[1], errFd);
  close(p[1]);
  setvbuf(stderr, NULL, _IOLBF, 0);
  pthread_t t;
  if (sb_thread_start(&t, reader, NULL)) {
    dup2(teeFd, errFd);
#ifdef __ANDROID__
    if (sideR >= 0) {
      close(sideR);
      close(sideW);
      sideR = sideW = -1;
    }
#endif
    return;
  }
  pthread_detach(t);
#ifdef __APPLE__
  crash_apple_start();
#endif
  for (size_t i = 0; i < sizeof SIGS / sizeof SIGS[0]; i++) {
    struct sigaction o;
    sigaction(SIGS[i], NULL, &o);
    oldAct[i] = o;
    if (SIGS[i] == SIGALRM && !(o.sa_flags & SA_SIGINFO) && (o.sa_handler == SIG_DFL || o.sa_handler == SIG_IGN))
      continue; /* nobody listens for it */
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = on_signal;
    a.sa_flags = SA_SIGINFO;
    sigemptyset(&a.sa_mask);
    sigaction(SIGS[i], &a, NULL);
  }
#if defined(__SANITIZE_ADDRESS__) || defined(SB_ASAN_ON)
  __sanitizer_set_death_callback(on_asan_death);
#endif
  atexit(at_exit);
  if (unclean)
    fprintf(
        stderr,
        "[start] the last session ended without its exit line: the TV ended it (memory) or it stopped answering (its last [mem] lines above say how big it was)\n");
}

int applog_side_fd(void) {
  return sideW;
}

/* ---- the bundle ---- */
typedef struct {
  char *p;
  size_t n, cap;
} Buf;
static void b_add(Buf *b, const char *s) {
  size_t l = strlen(s);
  if (b->n + l + 1 > b->cap) {
    size_t cap = (b->n + l + 1) * 2 + 256;
    char *np = realloc(b->p, cap);
    if (!np)
      return; /* no memory: the text stops here, what is kept stays */
    b->p = np;
    b->cap = cap;
  }
  memcpy(b->p + b->n, s, l + 1);
  b->n += l;
}
static char *read_file(const char *p, size_t max) {
  FILE *f = fopen(p, "rb");
  if (!f)
    return NULL;
  char *b = malloc(max + 1);
  size_t n = fread(b, 1, max, f);
  b[n] = 0;
  fclose(f);
  return b;
}
static void json_str(const char *j, const char *key, char *out,
                     size_t cap) { /* a flat "key": "value" from a small system file */
  out[0] = 0;
  char k[64];
  snprintf(k, sizeof k, "\"%s\"", key);
  const char *p = j ? strstr(j, k) : NULL;
  if (!p)
    return;
  p = strchr(p + strlen(k), ':');
  if (!p)
    return;
  p = strchr(p, '"');
  if (!p)
    return;
  p++;
  size_t i = 0;
  while (*p && *p != '"' && i + 1 < cap)
    out[i++] = *p++;
  out[i] = 0;
}
static long proc_kb(const char *file, const char *key) {
  char *t = read_file(file, 16384);
  if (!t)
    return -1;
  char *p = strstr(t, key);
  long v = p ? atol(p + strlen(key)) : -1;
  free(t);
  return v;
}
/* the device lines both the Share logs bundle and the network log start with */
static void bundle_head(Buf *bp) {
  Buf b = *bp;
  char ts[32], l[512];
  iso_now(ts);
  snprintf(l, sizeof l, "Origin logs - %s\n", ts);
  b_add(&b, l);
  snprintf(l, sizeof l, "app %s %s (build %.12s)", SB_APP_ID, update_current(), buildId + 10);
  b_add(&b, l);
  char *os = read_file("/var/run/nyx/os_info.json", 8192), *di = read_file("/var/run/nyx/device_info.json", 8192);
  if (os) {
    char r[64], c[64], n[64], bid[64];
    json_str(os, "webos_release", r, sizeof r);
    json_str(os, "core_os_release", c, sizeof c);
    json_str(os, "webos_name", n, sizeof n);
    json_str(os, "webos_build_id", bid, sizeof bid);
    snprintf(l, sizeof l, "\nwebOS %s (%s) %s", r[0] ? r : c[0] ? c : "?", n, bid);
    b_add(&b, l);
  } else {
    snprintf(l, sizeof l, "\n%s", plat_device_name());
    b_add(&b, l);
  }
  if (di) {
    char m[96], h[96];
    json_str(di, "device_name", m, sizeof m);
    json_str(di, "hardware_id", h, sizeof h);
    snprintf(l, sizeof l, "\nmodel %s", m[0] ? m : h);
    b_add(&b, l);
  }
  free(os);
  free(di);
  long rss = proc_kb("/proc/self/status", "VmRSS:"), avail = proc_kb("/proc/meminfo", "MemAvailable:");
  char rs[24] = "?", av[24] = "?";
  if (rss >= 0)
    snprintf(rs, sizeof rs, "%ld", rss / 1024);
  if (avail >= 0)
    snprintf(av, sizeof av, "%ld", avail / 1024);
  snprintf(l, sizeof l, "\nnative · app %s MB · TV free %s MB · up %u s", rs, av, (unsigned)(SDL_GetTicks() / 1000));
  b_add(&b, l);
  pthread_mutex_lock(&mu);
  snprintf(l, sizeof l, "\ndrawable %dx%d -> %dx%d, %d changes, RAM %d MB", firstW, firstH, lastW, lastH, resizes, ram);
  int haveDisplay = firstW > 0;
  pthread_mutex_unlock(&mu);
  if (haveDisplay)
    b_add(&b, l);
  *bp = b;
}
char *applog_bundle(void) {
  Buf b = { 0 };
  bundle_head(&b);
#ifdef __ANDROID__
  const char *lastExit = getenv("SB_ANDROID_LAST_EXIT");
  if (lastExit && *lastExit) {
    char l[512];
    snprintf(l, sizeof l, "\n\n[android] previous process exit: %s", lastExit);
    b_add(&b, l);
  }
  const char *lastJava =
      getenv("SB_ANDROID_LAST_CRASH"); /* a Java crash's exception and memory (MainActivity.crashNote) */
  if (lastJava && *lastJava) {
    char l[700];
    snprintf(l, sizeof l, "\n[android] previous Java crash: %s", lastJava);
    b_add(&b, l);
  }
#endif
  b_add(&b, "\n\n== app ==\n");
  /* the last 400 lines of the kept file (each scrubbed again, as the helper did), else the ones in memory */
  char *f = fileFd >= 0 ? read_file(filePath, APPLOG_MAX + 65536) : NULL, *p = NULL;
  int lines = 0; /* (a file it could not write to: the lines in memory) */
  long lastCrash = -1;
  if (f) {
    for (char *q = f; (q = strstr(q, "[crash] signal")); q++)
      lastCrash = q - f;
  } /* (found before the lines below are cut up) */
  if (f && *f) {
    size_t n = strlen(f);
    p = f + n;
    while (p > f && lines <= 400) {
      p--;
      if (*p == '\n')
        lines++;
    }
    if (*p == '\n')
      p++;
    for (char *s = p; *s;) {
      char *e = strchr(s, '\n');
      if (e)
        *e = 0;
      if (*s) {
        char *c = logscrub_line(s);
        b_add(&b, c);
        b_add(&b, "\n");
        free(c);
      }
      if (!e)
        break;
      s = e + 1;
    }
  } else {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < ringN; i++) {
      b_add(&b, ring[(ringHead + i) % RING]);
      b_add(&b, "\n");
    }
    pthread_mutex_unlock(&mu);
  }
  /* the last crash, with the lines before it, when it is further back than the lines above (the app was opened again
     and used before the logs were shared: its report must still be there) */
  if (f && *f && lastCrash >= 0) {
    char *c = f + lastCrash;
    if (c < p) {
      char *from = c;
      int back = 0;
      while (from > f && back <= 60) {
        from--;
        if (*from == '\n')
          back++;
      }
      if (*from == '\n')
        from++;
      char *to = strstr(c, "[crash] end");
      to = to ? strchr(to, '\n') : NULL;
      if (!to) {
        to = c;
        for (int q = 0; q < 40 && to && *to; q++) {
          to = strchr(to, '\n');
          if (to)
            to++;
        }
      }
      b_add(&b, "\n== the last crash ==\n");
      for (char *s = from; *s && (!to || s < to);) {
        char *e = strchr(s, '\n');
        if (e)
          *e = 0;
        if (*s) {
          char *cl = logscrub_line(s);
          b_add(&b, cl);
          b_add(&b, "\n");
          free(cl);
        }
        if (!e)
          break;
        s = e + 1;
      }
    }
  }
  free(f);
  /* what the TV itself said about this app: its memory manager's lists (which apps were biggest when it ended one)
     and the launches (an "autoReload" is the TV starting it again after ending it) */
  char *m = read_file("/var/log/messages", 262144);
  if (m) {
    b_add(&b, "\n== system ==\n");
    const char *lns[60];
    int k = 0;
    for (char *s = m; *s;) {
      char *e = strchr(s, '\n');
      if (e)
        *e = 0;
      if (strstr(s, SB_APP_ID) || strstr(s, "stremioorigin") || strstr(s, "memchute") || strstr(s, "Out of memory") ||
          strstr(s, "Killed process")) {
        lns[k % 60] = s;
        k++;
      }
      if (!e)
        break;
      s = e + 1;
    }
    for (int i = k > 60 ? k - 60 : 0; i < k; i++) {
      char *c = logscrub_line(lns[i % 60]);
      b_add(&b, c);
      b_add(&b, "\n");
      free(c);
    }
    free(m);
  }
  return b.p;
}

/* Logs over the network: the header, then the whole kept file, each line scrubbed again (a line the file took before a
   scrub rule existed), the last `tail` lines when tail > 0. Runs on the HTTP thread: it only reads the file (the writer
   appends whole lines and rotate() renames over it, so a read sees an old or a new file, never a torn one) without locking
   the file. */
char *applog_text(int tail) {
  Buf b = { 0 };
  bundle_head(&b);
  b_add(&b, "\n\n== app ==\n");
  char *f = filePath[0] ? read_file(filePath, APPLOG_MAX + 65536) : NULL, *p = f;
  if (f && tail > 0) {
    size_t n = strlen(f);
    int lines = 0;
    p = f + n;
    if (p > f && p[-1] == '\n')
      p--;
    while (p > f && lines < tail) {
      p--;
      if (*p == '\n')
        lines++;
    }
    if (*p == '\n')
      p++;
  }
  if (f)
    for (char *s = p; *s;) {
      char *e = strchr(s, '\n');
      if (e)
        *e = 0;
      if (*s) {
        char *c = logscrub_line(s);
        b_add(&b, c);
        b_add(&b, "\n");
        free(c);
      }
      if (!e)
        break;
      s = e + 1;
    }
  else {
    pthread_mutex_lock(&mu);
    for (int i = 0; i < ringN; i++) {
      b_add(&b, ring[(ringHead + i) % RING]);
      b_add(&b, "\n");
    }
    pthread_mutex_unlock(&mu);
  }
  free(f);
  return b.p;
}

/* ---- Share logs: the bundle without secrets, sealed to the public keys listed in core/logkeys.inc (the people who
   may read shared logs: the maintainer and the contributors the maintainer approved; only a matching private key, which
   never leaves its owner's computer, opens it) and left on telegra.ph (a free public pages
   service, no account) as a page named after a 4-character code and the day. The code finds the page and works for
   a week; opened again within 10 minutes, the same code. Where telegra.ph does not take it (some networks block it,
   and its handshakes are often reset: #43), its address is first looked up over DNS-over-HTTPS (net.c, "ISP
   blocks"); still nothing, the same sealed text goes to paste.rs, then to bpa.st (no account either), whose address
   the card shows with the code. Each service has its own share of the time, so the next one always gets a turn, and
   each request is tried again while that can help (share_post). When none took it, the card says what each one
   answered (SH.why), so a photo of it tells why. All of it on one worker, within SHARE_SECS. ---- */
#define SHARE_SECS 78.0 /* (the card waits 90 s from opening and starts the share 0.6 s in) */
#define TG_SECS 36.0 /* telegra.ph's part: until then; paste.rs's until PR_SECS; bpa.st's until SHARE_SECS */
#define PR_SECS 57.0
static struct {
  int running, state;
  double at;
  char out[64], code[5], where[48], why[200];
} SH; /* state: 0 working, 1 ok, -1 failed; touched under mu */
static void share_set(int st, const char *out, const char *where, const char *why) {
  pthread_mutex_lock(&mu);
  SH.state = st;
  snprintf(SH.out, sizeof SH.out, "%s", out);
  snprintf(SH.where, sizeof SH.where, "%s", where ? where : "");
  snprintf(SH.why, sizeof SH.why, "%s", why ? why : "");
  SH.running = 0;
  pthread_mutex_unlock(&mu);
}
static const char *api_base(void) {
  const char *r = getenv("SB_LOGS_RELAY");
  return r ? r : "https://api.telegra.ph";
} /* development: a local stand-in */
static const char *paste_base(void) {
  const char *r = getenv("SB_LOGS_RELAY2");
  return r ? r : "https://paste.rs";
} /* (the same for the second one) */
static const char *bpa_base(void) {
  const char *r = getenv("SB_LOGS_RELAY3");
  return r ? r : "https://bpa.st";
} /* (and the third) */
/* application/x-www-form-urlencoded, as querystring.stringify */
static void form_add(Buf *b, const char *k, const char *v) {
  if (b->n)
    b_add(b, "&");
  b_add(b, k);
  b_add(b, "=");
  char e[4];
  for (const unsigned char *p = (const unsigned char *)v; *p; p++) {
    if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || strchr("-_.!~*'()", *p)) {
      e[0] = (char)*p;
      e[1] = 0;
    } else
      snprintf(e, sizeof e, "%%%02X", *p);
    b_add(b, e);
  }
}
static double now_s(void) {
  return SDL_GetTicks() / 1000.0;
}
static void sleep_s(double s) {
  struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
  nanosleep(&ts, NULL);
}
/* an id the services give: letters and digits, 1..24 of them */
static int plain_id(const char *id) {
  size_t n = strlen(id);
  return n >= 1 && n <= 24 && strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") == n;
}
/* one POST to a log service, sent again while that can still help, within `until` (each send 15 s at most):
   - nothing was sent (no address, no connection, the handshake reset): again at once when a newer address came over
     DNS-over-HTTPS (net.c, "ISP blocks"), else after a pause
   - sent, but no answer came (lost, or the time ran out): again after a pause. A second copy may then be left on the
     service: harmless, the text is sealed and the code finds either
   - 429, 500, 502, 503, 504 (busy, or down for a moment, as paste.rs and bpa.st often are): again after a pause, or
     after the Retry-After it gave when that fits the time (else the next service has its turn at once)
   - a 2xx whose body was cut off on the way (the paste's address lost with it): as no answer
   - any other answer is the service's own: its body goes back to the caller as it is
   After a failed name lookup, and wherever libcurl's lookups can outlast the timeout (a system libcurl:
   net_dns_async), nothing is sent again by the same name (only by the DoH address, which needs no lookup): a lookup
   that hangs can hold the request past its timeout (libcurl waits for it), and two of them would eat the next
   service's time. TRIES sends at most. *answered: an HTTP answer came. *cut: the last was a 2xx cut off. why: what the
   last one came to, for the card. The body, malloc'd (NULL for a whole but empty answer too) */
#define TRIES 3
static void *shareCache; /* the running share's own name cache (net_post_cache_new; one share runs at a time) */
static char *share_post(const char *url, const char *ctype, const char *body, size_t blen0, double until, int *status,
                        size_t *blen, int *answered, int *cut, char *why, size_t wcap) {
  char h[96], *b = NULL;
  snprintf(h, sizeof h, "Content-Type: %s", ctype);
  *status = 0;
  *blen = 0;
  *cut = 0;
  snprintf(why, wcap, "no time left");
  for (int n = 0; n < TRIES; n++) {
    double left = until - now_s();
    if (left < 2)
      break;
    if (net_host_skipped(url)) { /* (it kept failing: net.c skips it for a while) */
      snprintf(why, wcap, "unreachable");
      break;
    }
    size_t len = 0;
    int unsent = 1, gen = -1;
    NetPost np = { shareCache, 0, 0, 0 };
    free(b);
    b = (char *)net_post_sync(url, h, body, blen0, &len, status, (int)((left < 15 ? left : 15) * 1000), &unsent, &gen,
                              &np);
    int ra = np.retryAfter, whole = np.complete, nameFailed = np.nameFailed;
    *blen = b ? len : 0;
    int st = *status;
    *answered |= st > 0;
    int ok2xx = st >= 200 && st <= 299;
    *cut = ok2xx && !whole;
    if (ok2xx && !*cut)
      return b; /* (the caller judges what it says) */
    if (*cut)
      snprintf(why, wcap, "http %d, answer cut off", st);
    else if (st)
      snprintf(why, wcap, "http %d", st);
    else
      snprintf(why, wcap, "%s", nameFailed ? "name lookup failed" : unsent ? "no connection" : "no answer");
    if ((st && !ok2xx && st != 429 && st != 500 && st != 502 && st != 503 && st != 504) || n + 1 >= TRIES)
      break;
    left = until - now_s();
    if (!st && unsent && left >= 4 && net_dns_retry(url, (int)((left - 2) * 1000), gen)) {
      fprintf(stderr, "[logs] trying again by the address DNS-over-HTTPS gave\n");
      continue;
    }
    if (nameFailed || !net_dns_async())
      break;
    double pause = ra > 0 ? ra : n ? 3 : 1.5;
    if (until - now_s() < pause + 3) {
      if (ra > 0)
        snprintf(why, wcap, "http %d, asked to wait %d s", st, ra);
      break;
    }
    fprintf(stderr, "[logs] trying again after %s\n", why);
    sleep_s(pause);
  }
  return b;
}
/* one telegra.ph method: j.result when j.ok. Not ok: its error says why ("FLOOD_WAIT_7": asked to wait 7 s, which
   is done once when that fits the time) */
static cJSON *tg_call(const char *method, const char *form, double until, int *answered, char *why, size_t wcap) {
  char url[256];
  snprintf(url, sizeof url, "%s/%s", api_base(), method);
  for (int waited = 0;; waited = 1) {
    size_t bl;
    int st, cut;
    char *b = share_post(url, "application/x-www-form-urlencoded", form, strlen(form), until, &st, &bl, answered, &cut,
                         why, wcap);
    cJSON *j = st == 200 && b ? cJSON_ParseWithLength(b, bl) : NULL;
    free(b);
    if (!j) {
      if (st >= 200 && st <= 299 && !cut) /* (a 2xx cut off already says so) */
        snprintf(why, wcap, "http %d, not its answer", st);
      return NULL;
    }
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "ok"))) {
      cJSON *r = cJSON_DetachItemFromObjectCaseSensitive(j, "result");
      cJSON_Delete(j);
      if (!r)
        snprintf(why, wcap, "no result");
      return r;
    }
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(j, "error");
    char err[40] = "refused";
    if (cJSON_IsString(e) && *e->valuestring) { /* (its words, kept to letters, digits and _ for the card) */
      size_t k = 0;
      for (const char *q = e->valuestring; *q && k + 1 < sizeof err; q++)
        err[k++] = (*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') ? *q : '_';
      err[k] = 0;
    }
    cJSON_Delete(j);
    snprintf(why, wcap, "%s", err);
    const char *ws = !strncmp(err, "FLOOD_WAIT_", 11) ? err + 11 : ""; /* (1 to 3 digits, else not a wait) */
    size_t wn = strlen(ws);
    int wait = wn >= 1 && wn <= 3 && strspn(ws, "0123456789") == wn ? atoi(ws) : -1;
    if (waited || wait < 0 || now_s() + wait + 4 > until || !net_dns_async()) /* (no new lookup where it may hang) */
      return NULL;
    fprintf(stderr, "[logs] telegra.ph asks to wait %d s\n", wait);
    sleep_s(wait + 0.2);
  }
}
/* the page on telegra.ph: a throwaway author, then the page. 1 when it is there. The author's tries and waits leave
   the page TG_PAGE_SECS of the time at least */
#define TG_PAGE_SECS 12.0
static int to_telegraph(const char *page, double until, int *answered, char *why, size_t wcap) {
  char w[64];
  Buf f = { 0 };
  form_add(&f, "short_name", "Origin");
  cJSON *r = tg_call("createAccount", f.p, until - TG_PAGE_SECS, answered, w, sizeof w);
  free(f.p);
  const cJSON *t = cJSON_GetObjectItemCaseSensitive(r, "access_token");
  if (!cJSON_IsString(t) || !*t->valuestring) {
    if (r)
      snprintf(w, sizeof w, "no token");
    snprintf(why, wcap, "telegra.ph account: %s", w);
    fprintf(stderr, "[logs] %s\n", why);
    cJSON_Delete(r);
    return 0;
  }
  char title[16], *content;
  snprintf(title, sizeof title, "sbl %s", SH.code);
  size_t cl = strlen(page) + 64;
  content = malloc(cl);
  snprintf(content, cl, "[{\"tag\":\"p\",\"children\":[\"%s\"]}]", page); /* base64 needs no JSON escaping */
  f = (Buf){ 0 };
  form_add(&f, "access_token", t->valuestring);
  form_add(&f, "title", title);
  form_add(&f, "content", content);
  free(content);
  cJSON_Delete(r);
  r = tg_call("createPage", f.p, until, answered, w, sizeof w);
  free(f.p);
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(r, "path");
  int ok = cJSON_IsString(p) && *p->valuestring;
  if (ok) /* (a page sent twice, its first answer lost, is "-2": the code finds either) */
    fprintf(stderr, "[logs] telegra.ph page %.40s\n", p->valuestring);
  else {
    if (r)
      snprintf(w, sizeof w, "no path");
    snprintf(why, wcap, "telegra.ph page: %s", w);
    fprintf(stderr, "[logs] %s\n", why);
  }
  cJSON_Delete(r);
  return ok;
}
/* the same text on paste.rs: where (e.g. "paste.rs/AbC1") when it is there whole (201; 206 = cut short) */
static int to_paste(const char *page, double until, int *answered, char *where, size_t cap, char *why, size_t wcap) {
  char url[256], w[64];
  int st, cut;
  snprintf(url, sizeof url, "%s/", paste_base());
  size_t bl;
  char *b =
      share_post(url, "text/plain; charset=utf-8", page, strlen(page), until, &st, &bl, answered, &cut, w, sizeof w);
  int ok = 0;
  if (st == 201 && b && strlen(b) == bl) { /* the answer: the paste's address (text alone) */
    char *e = b + strlen(b);
    while (e > b && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '))
      *--e = 0;
    char *id = !strncmp(b, "https://paste.rs/", 17) ? b + 17 : NULL; /* (its own address, nothing else) */
    if (id && plain_id(id)) {
      snprintf(where, cap, "paste.rs/%s", id);
      ok = 1;
    }
  }
  if (!ok) {
    if (st == 206)
      snprintf(w, sizeof w, "cut short (206)");
    else if (st >= 200 && st <= 299 && !cut)
      snprintf(w, sizeof w, "http %d, no address", st);
    snprintf(why, wcap, "paste.rs: %s", w);
    fprintf(stderr, "[logs] %s\n", why);
  }
  free(b);
  return ok;
}
/* the same text on bpa.st (pinnwand's API: POST /api/v1/paste, JSON in and out; kept a week): where (e.g.
   "bpa.st/AB3CD"; its text at bpa.st/raw/AB3CD) when it answers with its own address */
static int to_bpa(const char *page, double until, int *answered, char *where, size_t cap, char *why, size_t wcap) {
  char url[256], w[64];
  int st = 0, ok = 0, cut = 0;
  snprintf(url, sizeof url, "%s/api/v1/paste", bpa_base());
  /* the request by hand: the sealed page is base64, which a JSON string takes as it is */
  size_t pl = strlen(page);
  char *b = NULL, *body = NULL;
  size_t bl = 0;
  if (strspn(page, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") != pl)
    snprintf(w, sizeof w, "not base64");
  else if (!(body = malloc(pl + 96)))
    snprintf(w, sizeof w, "no memory");
  else {
    snprintf(body, pl + 96, "{\"expiry\":\"1week\",\"files\":[{\"lexer\":\"text\",\"content\":\"%s\"}]}", page);
    b = share_post(url, "application/json", body, strlen(body), until, &st, &bl, answered, &cut, w, sizeof w);
    free(body);
  }
  cJSON *a = st >= 200 && st <= 299 && b ? cJSON_ParseWithLength(b, bl) : NULL;
  const cJSON *l = cJSON_GetObjectItemCaseSensitive(a, "link");
  const char *id = cJSON_IsString(l) && !strncmp(l->valuestring, "https://bpa.st/", 15) ? l->valuestring + 15 : NULL;
  if (id && plain_id(id)) {
    snprintf(where, cap, "bpa.st/%s", id);
    ok = 1;
  }
  cJSON_Delete(a);
  if (!ok) {
    if (st >= 200 && st <= 299 && !cut)
      snprintf(w, sizeof w, "http %d, no address", st);
    snprintf(why, wcap, "bpa.st: %s", w);
    fprintf(stderr, "[logs] %s\n", why);
  }
  free(b);
  return ok;
}
static void *share_job(void *arg) {
  (void)arg;
  double t0 = now_s();
  {
    char u[256]; /* asked for again by hand: telegra.ph is tried, even when net.c had given up on it for a while */
    snprintf(u, sizeof u, "%s/createAccount", api_base());
    net_host_retry_now(u);
  }
  char *b = applog_bundle(), *t = logscrub_share(b);
  free(b);
  if (!t) {
    share_set(-1, "seal", NULL, NULL);
    return NULL;
  }
  unsigned char pubs[LOGSEAL_MAX_RECIPIENTS][65];
  size_t np = logkeys_load(pubs, LOGSEAL_MAX_RECIPIENTS);
  char *page = np ? logseal_seal(SH.code, (const unsigned char(*)[65])pubs, np, t, strlen(t)) : NULL;
  free(t);
  if (!page) {
    share_set(-1, "seal", NULL, NULL);
    return NULL;
  }
  int answered = 0;
  char where[48] = "", w1[64] = "", w2[64] = "", w3[64] = "";
  shareCache = net_post_cache_new(); /* (a name looked up once serves the whole share, and leaves with it) */
  int done = to_telegraph(page, t0 + TG_SECS, &answered, w1, sizeof w1)                     ? 1
             : to_paste(page, t0 + PR_SECS, &answered, where, sizeof where, w2, sizeof w2)  ? 2
             : to_bpa(page, t0 + SHARE_SECS, &answered, where, sizeof where, w3, sizeof w3) ? 3
                                                                                            : 0;
  net_post_cache_free(shareCache); /* (before the result is out: a new share may start right after it) */
  shareCache = NULL;
  if (done == 1) {
    fprintf(stderr, "[logs] shared\n");
    share_set(1, SH.code, NULL, NULL);
  } else if (done) {
    fprintf(stderr, "[logs] shared on %s\n", where);
    share_set(1, SH.code, where, NULL);
  } else {
    char why[200];
    snprintf(why, sizeof why, "%s · %s · %s", w1, w2, w3);
    fprintf(stderr, "[logs] share failed: %s (%s)\n", answered ? "relay" : "net", why);
    share_set(-1, answered ? "relay" : "net", NULL, why);
  }
  free(page);
  return NULL;
}
int applog_share_start(void) {
  pthread_mutex_lock(&mu);
  int busy = SH.running, fresh = SH.state == 1 && SDL_GetTicks() / 1000.0 - SH.at < 600;
  pthread_mutex_unlock(&mu);
  if (busy || fresh)
    return 1; /* the running share answers this one too; opened again soon after: the same code */
  char code[5];
  if (!logseal_code(code)) {
    share_set(-1, "seal", NULL, NULL);
    return 1;
  }
  pthread_mutex_lock(&mu);
  SH.running = 1;
  SH.state = 0;
  SH.out[0] = 0;
  SH.where[0] = 0;
  SH.why[0] = 0;
  memcpy(SH.code, code, 5);
  SH.at = SDL_GetTicks() / 1000.0;
  pthread_mutex_unlock(&mu);
  fprintf(stderr, "[logs] sharing\n");
  fflush(stderr); /* the latest lines reach the kept file first */
  pthread_t th;
  if (pthread_create(&th, NULL, share_job, NULL)) {
    share_set(-1, "seal", NULL, NULL);
    return 1;
  }
  pthread_detach(th);
  return 1;
}
int applog_share_state(char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  int st = SH.state;
  if (out)
    snprintf(out, cap, "%s", SH.out);
  pthread_mutex_unlock(&mu);
  return st;
}
void applog_share_why(char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  snprintf(out, cap, "%s", SH.state == -1 ? SH.why : "");
  pthread_mutex_unlock(&mu);
}
void applog_share_where(char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  snprintf(out, cap, "%s", SH.state == 1 ? SH.where : "");
  pthread_mutex_unlock(&mu);
}
