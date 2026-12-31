/* The memory figures of macOS, iOS and tvOS: the app's own size counts what the system counts against its limit
   (pictures shared with the graphics, not a file that is only mapped), and the free memory is never more than what the
   app may still take. */
#include "platform/mem.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int bad;
static void check(int ok, const char *what) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  bad += !ok;
}
static int self(void) {
  int mb, swap;
  plat_mem_self(&mb, &swap);
  return mb;
}
/* a picture of 64 MB in memory shared with the graphics, written once and no longer mapped here, as a decoder's are */
static IOSurfaceRef frame(void) {
  int w = 4096, h = 4096, b = 4;
  CFMutableDictionaryRef d =
      CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  const void *k[] = { kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement };
  int *v[] = { &w, &h, &b };
  for (int i = 0; i < 3; i++) {
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, v[i]);
    CFDictionarySetValue(d, k[i], n);
    CFRelease(n);
  }
  IOSurfaceRef s = IOSurfaceCreate(d);
  CFRelease(d);
  if (s && !IOSurfaceLock(s, 0, NULL)) {
    memset(IOSurfaceGetBaseAddress(s), 7, IOSurfaceGetAllocSize(s));
    IOSurfaceUnlock(s, 0, NULL);
  }
  return s;
}

int main(void) {
  unsetenv("SB_MEMFREE");
  unsetenv("SB_MEMLEFT");
  int a = self();
  check(a > 0, "the app's size is known");
  IOSurfaceRef s[4];
  for (int i = 0; i < 4; i++)
    s[i] = frame();
  int b = self();
  printf("     four pictures of 64 MB: the app's size %d to %d MB\n", a, b);
  check(b - a >= 200, "pictures shared with the graphics count in the app's size");
  for (int i = 0; i < 4; i++)
    if (s[i])
      CFRelease(s[i]);

  /* a file read through a mapping: its pages can go at any time, so the system does not count them */
  FILE *f = tmpfile();
  static char block[1 << 20];
  memset(block, 7, sizeof block);
  for (int i = 0; f && i < 100; i++)
    fwrite(block, 1, sizeof block, f);
  if (f)
    fflush(f);
  a = self();
  volatile const char *m = f ? mmap(NULL, 100 << 20, PROT_READ, MAP_SHARED, fileno(f), 0) : MAP_FAILED;
  long sum = 0;
  for (int i = 0; m != MAP_FAILED && i < 100 << 20; i += 4096)
    sum += m[i];
  b = self();
  printf("     a mapped file of 100 MB read whole: %d to %d MB\n", a, b);
  check(sum > 0 && b - a < 20, "a file that is only mapped does not");

  check(plat_mem_left_mb() == -1, "a Mac app has no limit of its own");
  int fr = plat_mem_free_mb();
  check(fr > 0, "the Mac's free memory is known");
  setenv("SB_MEMLEFT", "5", 1);
  check(plat_mem_free_mb() == 5, "near its limit, the app has only what is left up to it");
  setenv("SB_MEMLEFT", "99999999", 1);
  check(plat_mem_free_mb() < 99999999, "far from its limit, it has what the machine has");
  unsetenv("SB_MEMLEFT");
  plat_mem_warning();
  check(plat_mem_warning_take() && !plat_mem_warning_take(), "a warning is taken once");
  check(plat_mem_free_mb() == 0, "and nothing is free for a few seconds after it");
  printf(bad ? "applemem: %d FAILED\n" : "applemem: all passed\n", bad);
  return bad != 0;
}
