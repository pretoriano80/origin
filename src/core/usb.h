/* USB drives for the app's caches. A background thread looks at mounted filesystems every few seconds (never the
   drawing thread) and keeps the best writable drive. P2P caching has its own per-drive switch; the debrid HTTP cache
   has a separate mode. Both live below usb_cache_root(), outside the USB filesystem root and each other's cleanup.
   Development: SB_USB_DIR=<folder> stands in for a drive mounted there, SB_USB_ON=1 counts it as switched on. */
#ifndef SB_USB_H
#define SB_USB_H
#include <stddef.h>
typedef struct {
  char mnt[512]; /* where it is mounted */
  char fs[24]; /* vfat, exfat, ntfs, ext4… (msdos, exfat… on the Mac) */
  char id[96]; /* the filesystem's UUID, else its type and size: the answer is kept under it */
  char name[64]; /* its label, else "" */
  long freeMb, totalMb;
  int punch; /* it can free bytes inside a file; 0 (FAT32, exFAT): the window is kept as segment files */
} UsbDrive;
/* a drive whose files can be read (core/localfiles.c): also one that is full, or that cannot be written to */
#define USB_PLACES 16
typedef struct {
  char mnt[512], name[80]; /* name: its label, else its size */
} UsbPlace;
#if SB_HAS_USB
int usb_places(UsbPlace *out, int max); /* as the last look found them (any thread) */
void usb_pump(void); /* main thread, every frame: what the watcher found, the notice */
int usb_drive(UsbDrive *out); /* 1 and the drive when one is there (any thread) */
int usb_cache_on(UsbDrive *out); /* 1 when P2P streams should use it now: there and switched on (any thread) */
void usb_cache_root(char *out, size_t cap, const char *mnt); /* this app's writable parent on a mounted drive */
int usb_unreachable(char *name, size_t n); /* 1 when the TV has a drive mounted that this app cannot reach (a jail made
                                              before it came); its label */
unsigned usb_serial(void); /* changes when a drive comes or goes, or its switch changes */
void usb_shutdown(void); /* the watcher ends (at exit) */
#else
static inline int usb_places(UsbPlace *out, int max) {
  (void)out;
  (void)max;
  return 0;
}
static inline void usb_pump(void) {}
static inline int usb_drive(UsbDrive *out) {
  (void)out;
  return 0;
}
static inline int usb_cache_on(UsbDrive *out) {
  (void)out;
  return 0;
}
static inline void usb_cache_root(char *out, size_t cap, const char *mnt) {
  (void)mnt;
  if (out && cap)
    out[0] = 0;
}
static inline int usb_unreachable(char *name, size_t n) {
  (void)name;
  (void)n;
  return 0;
}
static inline unsigned usb_serial(void) {
  return 0;
}
static inline void usb_shutdown(void) {}
#endif
#endif
