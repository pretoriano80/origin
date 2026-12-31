/* tests/usbmnt: which /proc/mounts lines are a USB drive (src/core/usbmnt.c), no app */
#include "core/usbmnt.h"
#include <stdio.h>
#include <string.h>

static int fails;

static void t(const char *line, UsbMountVerdict want, const char *wantMnt, const char *wantFs) {
  char mnt[512] = "", fs[32] = "";
  UsbMountVerdict got = usb_mount_line(line, mnt, sizeof mnt, fs, sizeof fs);
  int pass = got == want;
  if (pass && wantMnt)
    pass = !strcmp(mnt, wantMnt) && !strcmp(fs, wantFs);
  fails += !pass;
  printf("%s verdict %d (want %d) \"%s\"\n", pass ? "ok  " : "FAIL", (int)got, (int)want, line);
}

int main(void) {
  t("/dev/sda1 /tmp/usb/sda/sda1 vfat rw,relatime,fmask=0022 0 0", UM_OK, "/tmp/usb/sda/sda1", "vfat");
  t("/dev/sdb1 /tmp/usb/sdb/sdb1 ext4 rw,relatime 0 0", UM_OK, "/tmp/usb/sdb/sdb1", "ext4");
  t("/dev/sdc1 /tmp/usb/sdc/sdc1 tntfs rw,nosuid,nodev 0 0", UM_OK, "/tmp/usb/sdc/sdc1", "tntfs");
  t("/dev/sdaa12 /tmp/usb/sdaa/sdaa12 exfat rw 0 0", UM_OK, "/tmp/usb/sdaa/sdaa12", "exfat");
  t("/dev/fuse /tmp/usb/sda/sda1 fuse.ntfs-3g rw,user_id=0 0 0", UM_OK, "/tmp/usb/sda/sda1", "fuse.ntfs-3g");
  t("/dev/block/sda1 /media/sda1 ext4 rw 0 0", UM_OK, "/media/sda1", "ext4");
  t("/dev/sdb1 /mnt/data xfs rw 0 0", UM_OK, "/mnt/data", "xfs"); /* sdX anywhere: a USB disk */
  t("/dev/sda1 /tmp/usb/sda/sda1\\040x vfat rw 0 0", UM_OK, "/tmp/usb/sda/sda1 x", "vfat");
  /* mounted read-only: said, not used. A name that only contains "ro" is not read-only. */
  t("/dev/sda1 /tmp/usb/sda/sda1 ntfs ro,relatime 0 0", UM_READONLY, "/tmp/usb/sda/sda1", "ntfs");
  t("/dev/sda1 /tmp/usb/sda/sda1 vfat rw,relatime,ro_x=1,iocharset=utf8 0 0", UM_OK, NULL, NULL);
  t("/dev/sda1 /tmp/usb/sda/sda1 vfat rw,errors=remount-ro 0 0", UM_OK, NULL, NULL);
  t("/dev/sda1 /tmp/usb/sda/sda1 vfat rw,ro 0 0", UM_READONLY, NULL, NULL);
  /* an unknown filesystem on a drive is said */
  t("/dev/sda1 /tmp/usb/sda/sda1 zonefs rw 0 0", UM_FS, "/tmp/usb/sda/sda1", "zonefs");
  /* the TV's own storage and virtual mounts are not drives */
  t("/dev/mmcblk0p9 /mnt/lg/appstore ext4 rw 0 0", UM_NOT_USB, NULL, NULL);
  t("/dev/mmcblk0p3 /media/cryptofs ext4 rw 0 0", UM_NOT_USB, NULL, NULL);
  t("tmpfs /tmp tmpfs rw 0 0", UM_NOT_USB, NULL, NULL);
  t("/dev/sda2 / ext4 rw 0 0", UM_NOT_USB, NULL, NULL);
  t("tmpfs /tmp/usb tmpfs rw 0 0", UM_NOT_USB, NULL, NULL);
  t("proc /proc proc rw 0 0", UM_NOT_USB, NULL, NULL);
  t("garbage", UM_BAD, NULL, NULL);
  t("", UM_BAD, NULL, NULL);
  /* two drives: the one the cache is on stays, one that is switched on goes before one that is not, then the room */
  struct {
    int want;
    long mb;
    int bestWant;
    long bestMb;
    int better;
  } B[] = { { 0, 200, 0, 100, 1 }, { 0, 100, 0, 200, 0 }, { 0, 100, 0, 100, 0 }, { 0, 900, 1, 100, 0 },
            { 1, 100, 0, 900, 1 }, { 1, 900, 2, 100, 0 }, { 2, 100, 1, 900, 1 }, { 1, 200, 1, 100, 1 } };
  for (size_t i = 0; i < sizeof B / sizeof *B; i++)
    if (usb_better(B[i].want, B[i].mb, B[i].bestWant, B[i].bestMb) != B[i].better) {
      printf("two drives, case %d: FAILED\n", (int)i);
      fails++;
    }
  if (fails)
    printf("%d FAILED\n", fails);
  else
    printf("ALL OK\n");
  return fails != 0;
}
