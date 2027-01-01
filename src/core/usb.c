/* USB drives for the app's caches (see usb.h). Where a drive is mounted is gathered three ways, because a
   developer-mode app runs jailed and may not see what the TV sees: the physical device service (luna, its
   mountName), /proc/mounts, and a walk of /tmp/usb/<disk>/<part> (webOS mounts drives there, the letters follow
   the plug order). A candidate counts only if, from inside the app, it is a mount of its own (another device than
   its parent: a mount point left behind on /tmp after the drive went is not a drive), its block device is still
   there, and a file can be written there. All of it runs on the watcher thread; the drawing thread only copies the
   result.

   webOS developer-mode jails (measured on webOS 4.4): the jail gets a private copy of /tmp/usb with the drives
   mounted when it was set up. A drive pulled out stays mounted inside the jail (its device gone: reads give old
   numbers, writes fail with EIO), and a drive plugged in afterwards (it comes back as the next letter, sdb1…) is
   an empty folder inside the jail while the TV has it mounted. The physical device service still names it, so
   the app can say why it cannot use it instead of retrying it every few seconds. */
#include "core/usb.h"
#include "core/usbmnt.h"
#include "core/app.h"
#include "screens/settings.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/i18n.h"
#include "core/update.h"
#include "core/json.h"
#include "platform/plat.h"
#include "screens/player.h"
#include "cJSON.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#ifdef __linux__
#include <sys/vfs.h>
#include <sys/sysmacros.h>
#else
#include <sys/param.h>
#include <sys/mount.h>
#endif

#define MIN_FREE_MB 512 /* less than this is no help over the TV's own storage */
#define LOOK_S 3 /* seconds between looks */
#ifndef SB_APP_ID
#define SB_APP_ID "io.github.betterstremio.origin"
#endif

void usb_cache_root(char *out, size_t cap, const char *mnt) {
  if (!out || !cap)
    return;
  snprintf(out, cap, "%s/%s-cache", mnt ? mnt : "", SB_APP_ID);
}

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t th;
static int running, quit;
static UsbDrive cur;
static int have, on;
static unsigned serial; /* under mu */
static char key[128]; /* main thread */
static char ids[16][96]; /* under mu: the drives that can be used, and which of them the viewer switched on */
static int idOn[16], nids;
static UsbPlace place[USB_PLACES]; /* under mu: what can be read */
static int nplace;

static int
same_dev_as_parent(const char *p) { /* a mount point left behind (an empty folder) is on its parent's device */
  char par[600];
  snprintf(par, sizeof par, "%s", p);
  char *s = strrchr(par, '/');
  if (!s)
    return 1;
  if (s == par)
    s[1] = 0;
  else
    *s = 0;
  struct stat a, b;
  if (stat(p, &a) || stat(par, &b))
    return 1;
  return a.st_dev == b.st_dev;
}
static void fs_name(const char *p, const char *hint, char *o,
                    size_t n) { /* what the source said, else the filesystem's magic */
  if (hint && *hint && strcmp(hint, "fuseblk")) {
    snprintf(o, n, "%s", hint);
    return;
  }
  struct statfs f;
  const char *k = NULL;
  if (!statfs(p, &f)) {
#ifdef __linux__
    unsigned long t = (unsigned long)f.f_type;
    k = t == 0x4d44         ? "vfat"
        : t == 0x2011BAB0UL ? "exfat"
        : t == 0x5346544eUL ? "ntfs"
        : t == 0x7366746eUL ? "ntfs3"
        : t == 0xEF53       ? "ext4"
        : t == 0x482b       ? "hfsplus"
        : t == 0x65735546UL ? "fuseblk"
                            : NULL;
#else
    k = f.f_fstypename;
#endif
  }
  snprintf(o, n, "%s", k ? k : hint && *hint ? hint : "?");
}
/* the block device under a mount is still there (a drive pulled out leaves its mount behind inside a jail);
   1 when it cannot be told (no /sys/dev/block in view, the Mac, a folder standing in for a drive) */
static int dev_alive(const char *p) {
#ifdef __linux__
  struct stat a;
  if (stat(p, &a))
    return 0;
  struct stat sb;
  if (stat("/sys/dev/block", &sb) || !S_ISDIR(sb.st_mode))
    return 1;
  DIR *d = opendir("/sys/dev/block"); /* a sandbox may show an empty (or no) sysfs: then it says nothing */
  int any = 0;
  if (d) {
    struct dirent *e;
    while (!any && (e = readdir(d)))
      any = e->d_name[0] != '.';
    closedir(d);
  }
  if (!any)
    return 1;
  if (major(a.st_dev) == 0)
    return 1; /* not a block device (tmpfs, fuse…): nothing to look up */
  char q[64];
  snprintf(q, sizeof q, "/sys/dev/block/%u:%u", (unsigned)major(a.st_dev), (unsigned)minor(a.st_dev));
  return !access(q, F_OK);
#else
  (void)p;
  return 1;
#endif
}
/* can the app write in its private cache parent, and punch holes there (the P2P engine keeps segment files) */
static int probe(const char *mnt, int *punch, int development) {
  char root[640], p[800];
  usb_cache_root(root, sizeof root, mnt);
  /* The USB filesystem root belongs to root on webOS (normally 0755). The startup hook prepares this
     app-owned directory; the app probes only inside it and never changes permissions on existing files. */
  if (development && mkdir(root, 0700) && errno != EEXIST)
    return 0;
  struct stat st;
  if (lstat(root, &st))
    return 0;
  if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) {
    errno = ENOTDIR;
    return 0;
  }
  if (access(root, W_OK | X_OK))
    return 0;
  snprintf(p, sizeof p, "%s/.probe-XXXXXX", root);
  int fd = mkstemp(p);
  if (fd < 0)
    return 0;
  char buf[4096];
  memset(buf, 7, sizeof buf);
  int ok = 1;
  for (int i = 0; i < 16 && ok; i++)
    ok = write(fd, buf, sizeof buf) == (ssize_t)sizeof buf;
  if (ok && fsync(fd))
    ok = 0; /* a drive pulled out takes the write into the page cache, and says no here */
  *punch = 0;
  if (ok) {
#ifdef __linux__
    *punch = !fallocate(fd, 0x01 | 0x02 /* KEEP_SIZE | PUNCH_HOLE */, 16 * 1024, 32 * 1024);
#elif defined(__APPLE__)
    struct fpunchhole h;
    memset(&h, 0, sizeof h);
    h.fp_offset = 16 * 1024;
    h.fp_length = 32 * 1024;
    *punch = !fcntl(fd, F_PUNCHHOLE, &h);
#endif
  }
  int er = ok ? 0 : errno;
  if (ok && fsync(fd)) {
    ok = 0;
    er = errno;
  }
  if (close(fd) && ok) {
    ok = 0;
    er = errno;
  }
  unlink(p);
  errno = er;
  return ok;
}

/* why a drive in view is not used, said once per appearance (not every look): the reasons of the last look are
   kept, a line is written only for a path or reason that was not in it */
enum { WHY_WRITE = 1, WHY_STALE, WHY_JAIL, WHY_RO, WHY_FS, WHY_STAT, WHY_SAME, WHY_ALT, WHY_SMALL };
static struct {
  char path[512];
  int why;
} said[16], saying[16];
static int nsaid, nsaying;
static int note(const char *path, int why) {
  if (nsaying < 16) {
    snprintf(saying[nsaying].path, sizeof saying[nsaying].path, "%s", path);
    saying[nsaying++].why = why;
  }
  for (int i = 0; i < nsaid; i++)
    if (said[i].why == why && !strcmp(said[i].path, path))
      return 0;
  return 1;
}
static int unreach;
static char unreachName[64]; /* under mu: the TV has a drive the app cannot reach */

/* the candidates of one look: path, the type the source gave, uuid and label when the source knows them */
typedef struct {
  char path[512], fs[24], uuid[64], label[64];
  int tvHas;
} Cand; /* tvHas: the TV's device service has it mounted there */
/* a filesystem id as a store key: some firmwares hand the UUID with the rest of the probe line glued on
   ('D6F0-1E21" TYPE="vfat'): it ends at the first character that is not part of an id */
static void clean_id(char *s) {
  char *o = s;
  for (; *s; s++) {
    char ch = *s;
    if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '-' || ch == '_')
      *o++ = ch;
    else
      break;
  }
  *o = 0;
}
static int add(Cand *c, int n, int max, const char *path, const char *fs, const char *uuid, const char *label) {
  if (!path || !*path || n >= max)
    return n;
  for (int i = 0; i < n; i++)
    if (!strcmp(c[i].path, path)) {
      if (uuid && *uuid && !c[i].uuid[0]) {
        snprintf(c[i].uuid, sizeof c[i].uuid, "%s", uuid);
        clean_id(c[i].uuid);
      }
      if (label && *label && !c[i].label[0])
        snprintf(c[i].label, sizeof c[i].label, "%s", label);
      if (fs && *fs && !c[i].fs[0])
        snprintf(c[i].fs, sizeof c[i].fs, "%s", fs);
      return n;
    }
  memset(&c[n], 0, sizeof *c);
  snprintf(c[n].path, sizeof c[n].path, "%s", path);
  snprintf(c[n].fs, sizeof c[n].fs, "%s", fs ? fs : "");
  snprintf(c[n].uuid, sizeof c[n].uuid, "%s", uuid ? uuid : "");
  clean_id(c[n].uuid);
  snprintf(c[n].label, sizeof c[n].label, "%s", label ? label : "");
  return n + 1;
}
#ifdef __linux__
static int from_mounts(Cand *c, int n, int max) {
  FILE *f = fopen("/proc/mounts", "r");
  if (!f)
    return n;
  char ln[1200];
  while (fgets(ln, sizeof ln, f)) {
    char mnt[512], fs[32];
    UsbMountVerdict v = usb_mount_line(ln, mnt, sizeof mnt, fs, sizeof fs);
    if (v == UM_READONLY || v == UM_FS) {
      if (note(mnt, v == UM_READONLY ? WHY_RO : WHY_FS))
        fprintf(stderr, "[usb] %s, not used\n",
                v == UM_READONLY ? "mounted read-only" : "a filesystem this app does not know");
      continue;
    }
    if (v == UM_OK)
      n = add(c, n, max, mnt, fs, NULL, NULL);
  }
  fclose(f);
  return n;
}
/* KEY="value" from a probe line ("/dev/sda1: LABEL="GTAVC" UUID="D6F0-1E21" TYPE="vfat"") */
static void probe_val(const char *ln, const char *key, char *o, size_t n) {
  o[0] = 0;
  char k[24];
  snprintf(k, sizeof k, " %s=\"", key);
  const char *q = strstr(ln, k);
  if (!q)
    return;
  q += strlen(k);
  size_t i = 0;
  while (*q && *q != '"' && i + 1 < n)
    o[i++] = *q++;
  o[i] = 0;
}
static int from_walk(Cand *c, int n,
                     int max) { /* /tmp/usb/<disk>/<part>, with what /tmp/usb/blockinfo/<part> says of it */
  DIR *d = opendir("/tmp/usb");
  if (!d)
    return n;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.' || !strcmp(e->d_name, "blockinfo"))
      continue;
    char p[300];
    snprintf(p, sizeof p, "/tmp/usb/%s", e->d_name);
    DIR *d2 = opendir(p);
    if (!d2)
      continue;
    struct dirent *e2;
    while ((e2 = readdir(d2))) {
      if (e2->d_name[0] == '.')
        continue;
      char q[600];
      snprintf(q, sizeof q, "%s/%s", p, e2->d_name);
      char bi[400], ln[512] = "", uuid[64], label[64], type[24];
      snprintf(bi, sizeof bi, "/tmp/usb/blockinfo/%s", e2->d_name);
      FILE *f = fopen(bi, "r");
      if (f) {
        if (!fgets(ln, sizeof ln, f))
          ln[0] = 0;
        fclose(f);
      }
      probe_val(ln, "UUID", uuid, sizeof uuid);
      probe_val(ln, "LABEL", label, sizeof label);
      probe_val(ln, "TYPE", type, sizeof type);
      n = add(c, n, max, q, type, uuid, label);
    }
    closedir(d2);
  }
  closedir(d);
  return n;
}
/* the physical device service: what the TV has mounted (USB storage only, not its own flash), with the
   filesystem's UUID and label */
static int pdmAnswered;
static int from_pdm(Cand *c, int n, int max) {
  char *r = plat_luna_call("luna://com.webos.service.pdm/getAttachedStorageDeviceList", "{\"subscribe\":false}", 2000);
  pdmAnswered = r != NULL;
  if (!r)
    return n;
  cJSON *j = cJSON_Parse(r);
  free(r);
  const cJSON *dl = js_arr(j, "storageDeviceList"), *d;
  cJSON_ArrayForEach(d, dl) {
    const char *ty = js_str(d, "deviceType", "");
    if (*ty && strcmp(ty, "USB_STORAGE"))
      continue;
    const cJSON *vl = js_arr(d, "storageDriveList"), *v;
    cJSON_ArrayForEach(v, vl) {
      if (cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(v, "isMounted"))) /* (absent: say mounted) */
        continue;
      const char *mn = js_str(v, "mountName", "");
      int m = add(c, n, max, mn, js_str(v, "fsType", ""), js_str(v, "uuid", ""), js_str(v, "volumeLabel", ""));
      for (int i = 0; i < m; i++)
        if (!strcmp(c[i].path, mn))
          c[i].tvHas = 1;
      n = m;
    }
  }
  cJSON_Delete(j);
  return n;
}
#endif

#ifdef __linux__
/* Keep shareable diagnostics to counts and whether each source is visible. */
static void log_sources(int ncand) {
  FILE *mounts = fopen("/proc/mounts", "r");
  DIR *usb = opendir("/tmp/usb");
  unsigned sources = (pdmAnswered ? 1u : 0u) | (mounts ? 2u : 0u) | (usb ? 4u : 0u);
  if (mounts)
    fclose(mounts);
  if (usb)
    closedir(usb);
  static int lastCount = -1;
  static unsigned lastSources;
  if (lastCount != ncand || lastSources != sources) {
    lastCount = ncand;
    lastSources = sources;
    fprintf(stderr, "[usb] no usable drive: %d candidates, device service %s, mounts %s, USB directory %s\n",
            ncand, sources & 1 ? "answered" : "unavailable", sources & 2 ? "visible" : "unavailable",
            sources & 4 ? "visible" : "unavailable");
  }
}
#endif
/* 2: the drive the cache is on now, 1: another one that was switched on, 0: neither */
static int wanted(const char *id, const char *inUse) {
  int w = 0;
  pthread_mutex_lock(&mu);
  if (on && !strcmp(id, inUse))
    w = 2;
  for (int i = 0; i < nids && !w; i++)
    w = idOn[i] && !strcmp(ids[i], id);
  pthread_mutex_unlock(&mu);
  return w;
}
/* one look: the writable drive that is switched on, else the one with the most room, or none */
static int look(UsbDrive *best, const UsbDrive *prev, int hadPrev) {
  Cand c[16];
  int n = 0;
  nsaying = 0;
  int jail = 0;
  char jailName[64] = "";
#ifdef __linux__
  n = from_pdm(c, n, 16);
  n = from_mounts(c, n, 16);
  n = from_walk(c, n, 16);
#endif
  const char *dev = getenv("SB_USB_DIR");
  if (dev && *dev)
    n = add(c, n, 16, dev, NULL, NULL, NULL); /* development: a folder (or a disk image's volume) as the drive */
  int found = 0, bestWant = 0, nseen = 0;
  char idsNow[16][96] = { { 0 } };
  static UsbPlace pl[USB_PLACES]; /* (the watcher's alone) */
  int npl = 0;
  for (int i = 0; i < n; i++) {
    int devDir = dev && !strcmp(c[i].path, dev);
    struct statvfs v;
    if (statvfs(c[i].path, &v)) {
      if (note(c[i].path, WHY_STAT))
        fprintf(stderr, "[usb] candidate cannot be read (%s), not used\n", strerror(errno));
      continue;
    }
    if (!devDir && same_dev_as_parent(c[i].path) && c[i].tvHas) {
      /* the TV has it, the app sees an empty folder (an app sandbox that did not get the mount): the same path seen
         from the TV's own root (a process that may look there, a rooted app) is the drive itself */
      char alt[600];
      snprintf(alt, sizeof alt, "/proc/1/root%s", c[i].path);
      struct statvfs av;
      if (strncmp(c[i].path, "/proc/", 6) && !statvfs(alt, &av) && !same_dev_as_parent(alt)) {
        if (note(c[i].path, WHY_ALT))
          fprintf(stderr, "[usb] mount visible through the TV root\n");
        snprintf(c[i].path, sizeof c[i].path, "%s", alt);
        v = av;
      }
    }
    if (!devDir && same_dev_as_parent(c[i].path)) {
      if (!c[i].tvHas && note(c[i].path, WHY_SAME))
        fprintf(stderr, "[usb] candidate is on its parent's device, not used\n");
      if (c[i].tvHas) {
        jail = 1;
        snprintf(jailName, sizeof jailName, "%s", c[i].label);
        if (note(c[i].path, WHY_JAIL))
          fprintf(stderr, "[usb] TV reports a drive that the app sandbox cannot see\n");
      }
      continue;
    }
    if (!devDir && !dev_alive(c[i].path)) {
      if (note(c[i].path, WHY_STALE))
        fprintf(stderr, "[usb] candidate block device is gone, not used\n");
      continue;
    }
    long fr = (long)((unsigned long long)v.f_bavail * v.f_frsize >> 20),
         tot = (long)((unsigned long long)v.f_blocks * v.f_frsize >> 20);
    if (npl < USB_PLACES) {
      snprintf(pl[npl].mnt, sizeof pl[npl].mnt, "%s", c[i].path);
      if (c[i].label[0])
        snprintf(pl[npl].name, sizeof pl[npl].name, "%s", c[i].label);
      else
        snprintf(pl[npl].name, sizeof pl[npl].name, "USB %ld GB", tot / 1024);
      npl++;
    }
    if (fr < MIN_FREE_MB) {
      if (note(c[i].path, WHY_SMALL))
        fprintf(stderr, "[usb] %ld MB free, less than %d MB, not used\n", fr, MIN_FREE_MB);
      continue;
    }
    UsbDrive d;
    memset(&d, 0, sizeof d);
    snprintf(d.mnt, sizeof d.mnt, "%s", c[i].path);
    fs_name(c[i].path, c[i].fs, d.fs, sizeof d.fs);
    d.freeMb = fr;
    d.totalMb = tot;
    snprintf(d.name, sizeof d.name, "%s", c[i].label);
    if (c[i].uuid[0])
      snprintf(d.id, sizeof d.id, "%s", c[i].uuid);
    else
      snprintf(d.id, sizeof d.id, "%s-%ld", d.fs, tot); /* no UUID in view: its type and size */
    snprintf(idsNow[nseen++], sizeof idsNow[0], "%s", d.id);
    int want = wanted(d.id, hadPrev ? prev->id : "");
    if (found && !usb_better(want, fr, bestWant, best->freeMb))
      continue;
    if (hadPrev && !strcmp(prev->mnt, d.mnt) && !strcmp(prev->id, d.id))
      d.punch = prev->punch; /* the same drive: probed already */
    else if (!probe(d.mnt, &d.punch, devDir)) {
      if (note(d.mnt, WHY_WRITE))
        fprintf(stderr, "[usb] candidate write failed (%s), not used\n", strerror(errno));
      continue;
    }
    *best = d;
    bestWant = want;
    found = 1;
  }
#ifdef __linux__
  if (!found)
    log_sources(n);
#endif
  memcpy(said, saying, sizeof said);
  nsaid = nsaying;
  int u = found ? 0 : jail;
  pthread_mutex_lock(&mu);
  if (nseen != nids || memcmp(ids, idsNow, (size_t)nseen * sizeof ids[0])) {
    memset(idOn, 0, sizeof idOn);
    memcpy(ids, idsNow, sizeof ids);
    nids = nseen;
  }
  int moved = npl != nplace;
  for (int i = 0; i < npl && !moved; i++)
    moved = strcmp(pl[i].mnt, place[i].mnt) != 0 || strcmp(pl[i].name, place[i].name) != 0;
  if (u != unreach || moved)
    serial++;
  memcpy(place, pl, sizeof place);
  nplace = npl;
  unreach = u;
  snprintf(unreachName, sizeof unreachName, "%s", jailName);
  pthread_mutex_unlock(&mu);
  return found;
}
static void *watch(void *a) {
  (void)a;
  plat_thread_background(15);
  UsbDrive prev;
  memset(&prev, 0, sizeof prev);
  int had = 0;
  pthread_mutex_lock(&mu);
  while (!quit) {
    pthread_mutex_unlock(&mu);
    UsbDrive d;
    int got = look(&d, &prev, had);
    if (got && (!had || strcmp(d.mnt, prev.mnt) || strcmp(d.id, prev.id)))
      fprintf(stderr, "[usb] drive selected: %ld MB free, hole punching %s\n", d.freeMb, d.punch ? "yes" : "no");
    else if (!got && had)
      fprintf(stderr, "[usb] selected drive unavailable\n");
    pthread_mutex_lock(&mu);
    int changed = got != had || (got && (strcmp(d.mnt, cur.mnt) || strcmp(d.id, cur.id)));
    if (got)
      cur = d;
    else
      memset(&cur, 0, sizeof cur);
    have = got;
    if (changed) {
      serial++;
      if (!got)
        on = 0;
    } /* gone: off at once, before the main thread looks */
    prev = d;
    had = got;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += LOOK_S;
    if (!quit)
      pthread_cond_timedwait(&wake, &mu, &ts);
  }
  pthread_mutex_unlock(&mu);
  return NULL;
}

int usb_drive(UsbDrive *o) {
  pthread_mutex_lock(&mu);
  int h = have;
  if (h && o)
    *o = cur;
  pthread_mutex_unlock(&mu);
  return h;
}
int usb_places(UsbPlace *out, int max) {
  pthread_mutex_lock(&mu);
  int n = nplace < max ? nplace : max;
  memcpy(out, place, (size_t)n * sizeof *out);
  pthread_mutex_unlock(&mu);
  return n;
}
int usb_cache_on(UsbDrive *o) {
  pthread_mutex_lock(&mu);
  int r = have && on;
  if (r && o)
    *o = cur;
  pthread_mutex_unlock(&mu);
  return r;
}
int usb_unreachable(char *name, size_t n) {
  pthread_mutex_lock(&mu);
  int u = unreach;
  if (u && name && n)
    snprintf(name, n, "%s", unreachName);
  pthread_mutex_unlock(&mu);
  return u;
}
unsigned usb_serial(void) {
  pthread_mutex_lock(&mu);
  unsigned s = serial;
  pthread_mutex_unlock(&mu);
  return s;
}

/* the notice: asked once per drive while it was never answered, when no film plays */
static unsigned seen = ~0u;
static int ask, tellJail;
static char askedFor[96];
static void open_usb_setting(void);
static void open_usb_restart(void) {
  open_usb_setting();
} /* (its own name: the drive-found notice is cancelled when the drive goes, this one is not) */
static void open_usb_setting(void) { /* OK on a USB notice: Settings, on the drive's row (it is switched on there) */
  if (app_overlay) {
    app_overlay->key(K_BACK);
    app_overlay = NULL;
  }
  topNav.idx = NAV_SET;
  app_go(SCR_SET, NULL, 1);
  settings_open_usb();
}
static int calm(void) {
  return app_splash_done && SCR != SCR_LOGIN && !app_overlay && !player_open() && app_idle() > 1;
} /* never over sign-in, a sheet or a film */
void usb_pump(void) {
  if (!running) {
    running = 1;
    if (pthread_create(&th, NULL, watch, NULL))
      running = -1;
  }
#if SB_WEBOS
  static unsigned ext4Seen;
  plat_ext4_pump();
  if (ext4Seen != plat_ext4_serial()) { /* mounted, or not any more: looked at now */
    ext4Seen = plat_ext4_serial();
    pthread_mutex_lock(&mu);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mu);
  }
#endif
  static double nextT;
  double t = app_now();
  unsigned s = usb_serial();
  if (s != seen || t >= nextT) { /* a drive came or went; else once a second, Settings may have flipped the switch */
    nextT = t + 1;
    seen = s;
    UsbDrive d;
    int h = usb_drive(&d);
    if (ask && (!h || strcmp(askedFor, d.id)))
      ask = 0; /* another drive now: what waits to be asked was about the one before */
    if (h)
      snprintf(key, sizeof key, "usbCache_%s", d.id);
    else
      key[0] = 0;
    int dev = getenv("SB_USB_ON") != NULL; /* development: the drive counts as switched on, nothing stored */
    int want = h && (dev || !strcmp(store_get(key, "false"), "true"));
    char at[16][96];
    int nat, sw[16] = { 0 }, more = 0,
             other = 0; /* other: another drive is switched on, it is used from the next look */
    pthread_mutex_lock(&mu);
    nat = nids;
    memcpy(at, ids, sizeof at);
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < nat; i++) { /* (the store is read here only: the watcher is another thread) */
      char k[128];
      snprintf(k, sizeof k, "usbCache_%s", at[i]);
      sw[i] = !strcmp(store_get(k, "false"), "true");
      snprintf(k, sizeof k, "debridCache_%s", at[i]);
      sw[i] |= strcmp(store_get(k, "off"), "off") != 0; /* (what the player keeps of Debrid films is there too) */
      snprintf(k, sizeof k, "usbCache_%s", at[i]);
      other |= sw[i] && strcmp(k, key);
    }
    pthread_mutex_lock(&mu);
    if (nat == nids && !memcmp(at, ids, sizeof at)) {
      for (int i = 0; i < nat; i++)
        more |= sw[i] && !idOn[i];
      memcpy(idOn, sw, sizeof idOn);
      if (more)
        pthread_cond_signal(&wake); /* one more is switched on: look again now */
    }
    if (want != on) {
      on = want;
      serial++;
      seen = serial;
    }
    pthread_mutex_unlock(&mu);
    if (!h) {
      ask = 0;
      askedFor[0] = 0;
      update_notice_cancel(open_usb_setting);
    } else if (!dev && !other && !store_get(key, NULL) && strcmp(askedFor, d.id)) {
      ask = 1;
      snprintf(askedFor, sizeof askedFor, "%s", d.id);
      fprintf(stderr, "[usb] first notice for the selected drive queued\n");
    } /* never answered: asked once while it stays */
    else if (!dev && !other && strcmp(askedFor, d.id)) {
      snprintf(askedFor, sizeof askedFor, "%s", d.id);
      fprintf(stderr, "[usb] already answered for the selected drive\n");
    }
    /* the TV has a drive this app cannot reach: said once while it stays */
    char nm[64];
    int u = !h && usb_unreachable(nm, sizeof nm);
    if (!u)
      tellJail = 0;
    else if (tellJail == 0)
      tellJail = 1;
  }
  if (ask && calm()) {
    ask = 0;
    if (key[0])
      store_set(key, "false"); /* asked once and not at every start: the switch stays in Settings */
    fprintf(stderr, "[usb] notice: use the drive for P2P streams?\n");
    update_notice(T("USB drive found"), T("Set up"), open_usb_setting);
  }
  if (tellJail == 1 && calm()) {
    tellJail = 2;
    update_notice(T("Restart the TV for USB"), T("Why"), open_usb_restart);
  } /* (like the update: from the Settings icon) */
}
void usb_shutdown(void) {
  if (running != 1)
    return;
  pthread_mutex_lock(&mu);
  quit = 1;
  pthread_cond_signal(&wake);
  pthread_mutex_unlock(&mu);
  pthread_join(th, NULL);
  running = 0;
}
