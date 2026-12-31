/* Where a crash happened on Mac, iPhone, iPad and Apple TV, written into the kept log from the signal handler as the
   other systems do (applog.c; Windows: crash_win.c): the version, the address, the code and its callers, each by
   library and address. "Origin+0x100012345" is an address `atos -o Origin -arch arm64 0x100012345` turns into a
   function; the build line names the binary it needs. Only calls that are safe in a signal handler: the libraries are
   listed as they load, not when it crashes. */
#ifndef SB_CRASH_APPLE_H
#define SB_CRASH_APPLE_H
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ucontext.h>
#include <unistd.h>

typedef struct {
  uintptr_t lo, hi, slide;
  const char *name; /* (dyld's own string: it stays while the library is loaded) */
} CrashImg;
static CrashImg crashImgs[1536];
static int crashImgN;
static char crashUuid[33]; /* of the app itself */

static void crash_image(const struct mach_header *mh, intptr_t slide) {
  int i = __atomic_load_n(&crashImgN, __ATOMIC_SEQ_CST);
  if (mh->magic != MH_MAGIC_64 || i >= (int)(sizeof crashImgs / sizeof crashImgs[0]))
    return;
  const struct mach_header_64 *h = (const struct mach_header_64 *)mh;
  CrashImg m = { (uintptr_t)mh, 0, (uintptr_t)slide, "?" };
  const struct load_command *c = (const struct load_command *)(h + 1);
  for (uint32_t k = 0; k < h->ncmds; k++, c = (const struct load_command *)((const char *)c + c->cmdsize)) {
    if (c->cmd == LC_SEGMENT_64) {
      const struct segment_command_64 *s = (const struct segment_command_64 *)c;
      if (!strcmp(s->segname, "__TEXT"))
        m.hi = (uintptr_t)(s->vmaddr + s->vmsize) + (uintptr_t)slide;
    } else if (c->cmd == LC_UUID && h->filetype == MH_EXECUTE)
      for (int b = 0; b < 16; b++)
        snprintf(crashUuid + 2 * b, 3, "%02X", ((const struct uuid_command *)c)->uuid[b]);
  }
  Dl_info d;
  if (dladdr(mh, &d) && d.dli_fname) {
    const char *base = strrchr(d.dli_fname, '/');
    m.name = base ? base + 1 : d.dli_fname;
  }
  crashImgs[i] = m;
  __atomic_store_n(&crashImgN, i + 1, __ATOMIC_SEQ_CST); /* (dyld calls this for one library at a time) */
}
/* once, early: it is called at once for every library there is, then for each that loads later (mpv) */
static void crash_apple_start(void) {
  _dyld_register_func_for_add_image(crash_image);
}
static void crash_put(int fd, const char *b, int n) {
  if (n > 0 && write(fd, b, (size_t)n) < 0)
    return;
}
static void crash_frame(int fd, const char *tag, uintptr_t a) {
  char b[200];
  a &= 0x7fffffffffffULL; /* (a return address may carry a signature in its upper bits) */
  int n = __atomic_load_n(&crashImgN, __ATOMIC_SEQ_CST);
  for (int i = 0; i < n; i++)
    if (a >= crashImgs[i].lo && a < crashImgs[i].hi) {
      crash_put(fd, b,
                snprintf(b, sizeof b, "[crash] frame %s %.80s+0x%lx\n", tag, crashImgs[i].name,
                         (unsigned long)(a - crashImgs[i].slide)));
      return;
    }
  crash_put(fd, b, snprintf(b, sizeof b, "[crash] frame %s 0x%lx\n", tag, (unsigned long)a));
}
static void crash_apple_write(int fd, const char *ver, const siginfo_t *si, const void *uc) {
#if defined(__arm64__)
  const __typeof__(((ucontext_t *)0)->uc_mcontext->__ss) *r = &((const ucontext_t *)uc)->uc_mcontext->__ss;
  uintptr_t pc = (uintptr_t)arm_thread_state64_get_pc(*r), lr = (uintptr_t)arm_thread_state64_get_lr(*r),
            sp = (uintptr_t)arm_thread_state64_get_sp(*r), fp = (uintptr_t)arm_thread_state64_get_fp(*r);
#else
  const __typeof__(((ucontext_t *)0)->uc_mcontext->__ss) *r = &((const ucontext_t *)uc)->uc_mcontext->__ss;
  uintptr_t pc = (uintptr_t)r->__rip, lr = 0, sp = (uintptr_t)r->__rsp, fp = (uintptr_t)r->__rbp;
#endif
  char b[300], tn[64] = "";
  pthread_getname_np(pthread_self(), tn, sizeof tn);
  crash_put(fd, b,
            snprintf(b, sizeof b, "[crash] version %.24s build %s addr %p thread %s\n", ver, crashUuid,
                     si ? si->si_addr : NULL,
                     pthread_main_np() ? "main"
                     : tn[0]           ? tn
                                       : "?"));
  crash_frame(fd, "pc", pc);
  if (lr)
    crash_frame(fd, "lr", lr);
  /* the callers: each frame holds the address of the one before it and where it returns to. Nothing outside this
     thread's own stack is read */
  uintptr_t hi = (uintptr_t)pthread_get_stackaddr_np(pthread_self());
  for (int i = 0; i < 40 && fp >= sp && fp + 16 <= hi && !(fp & 7); i++) {
    const uintptr_t *f = (const uintptr_t *)fp;
    if (!f[1])
      break;
    crash_frame(fd, "up", f[1]);
    if (f[0] <= fp)
      break;
    fp = f[0];
  }
  crash_put(fd, "[crash] end\n", 12);
}
#endif
