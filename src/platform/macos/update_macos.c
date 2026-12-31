/* macOS: the app replaces itself (SB_PLAT_INSTALLER, plat_install_start / plat_install_poll as on Windows and Android).
   On a worker thread: the DMG is downloaded to a temporary folder and its SHA-256 checked against the release's digest;
   it is mounted read-only; the new Origin.app is copied (ditto) beside the running one, on the same volume, and must have
   the same bundle id, a higher version than the running app and than the one offered, and a signature that verifies
   (codesign --verify; the app is signed ad hoc, there is no Developer ID); its quarantine mark is removed; then the old
   app is renamed aside and the new one renamed into its place, which is atomic. Nothing but the two renames touches the
   running app, and a failure before or between them leaves it exactly as it was (the second rename is undone if the new
   app turns out not to start). The app then quits, and a helper that outlives it waits for it to be gone, opens the new
   app and removes the old one.
   Where the app cannot replace itself (not in an app bundle, run from a disk image or a translocated copy, a folder it
   may not write, a refused rename) nothing is changed and update.c opens the DMG in the browser, saying why. */
#include "platform/plat.h"
#include "core/updlogic.h"
#include "core/net.h"
#include "sha256.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* what the worker reports: a stage the poll words, a size, or a failure (st: 0 working, 1 handed over, -1 failed, -2 the
   app cannot be replaced here: the DMG can still be fetched by hand). why is one of the English keys of
   assets/i18n/<lang>.appleupd.json, translated by update.c */
enum { ST_DOWNLOAD, ST_VERIFY, ST_INSTALL };
static struct {
  char url[512], sha[72], ver[24];
  char app[1024];   /* the running bundle, as a real path */
  char runId[160], runVer[24];
  volatile int st, stage, mb;
  char why[200];
  int quit, refused, manualRestart;
} UP;

static volatile int hold; /* a film is open (plat_install_hold) */

static void set_why(const char *w) {
  snprintf(UP.why, sizeof UP.why, "%s", w);
}
static int refuse(const char *w) {
  set_why(w);
  UP.refused = 1;
  return 0;
}

/* ---- the running app ---- */
static int cf_get(CFStringRef s, char *out, size_t cap) {
  return s && CFStringGetCString(s, out, (CFIndex)cap, kCFStringEncodingUTF8);
}
/* the id and version in an app's Info.plist, read from the file (no bundle cache): 1 when both are there */
static int bundle_info(const char *app, char *id, size_t idCap, char *ver, size_t verCap) {
  CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)app, (CFIndex)strlen(app), true);
  CFDictionaryRef d = u ? CFBundleCopyInfoDictionaryInDirectory(u) : NULL;
  int ok = 0;
  if (d) {
    CFStringRef i = CFDictionaryGetValue(d, CFSTR("CFBundleIdentifier")),
                v = CFDictionaryGetValue(d, CFSTR("CFBundleShortVersionString"));
    ok = i && v && CFGetTypeID(i) == CFStringGetTypeID() && CFGetTypeID(v) == CFStringGetTypeID() &&
         cf_get(i, id, idCap) && cf_get(v, ver, verCap);
    CFRelease(d);
  }
  if (u)
    CFRelease(u);
  return ok;
}
/* the running app's bundle: 1 with its real path in out */
static int running_bundle(char *out, size_t cap) {
  CFURLRef u = CFBundleCopyBundleURL(CFBundleGetMainBundle());
  char p[1024];
  int ok = u && CFURLGetFileSystemRepresentation(u, true, (UInt8 *)p, sizeof p);
  if (u)
    CFRelease(u);
  if (!ok)
    return 0;
  char real[PATH_MAX];
  if (!realpath(p, real) || strlen(real) >= cap)
    return 0;
  snprintf(out, cap, "%s", real);
  return 1;
}
static void parent_of(const char *path, char *out, size_t cap) {
  snprintf(out, cap, "%s", path);
  char *s = strrchr(out, '/');
  if (s && s != out)
    *s = 0;
  else if (s)
    s[1] = 0;
}

/* ---- a program run and waited for (stdout to /dev/null, its errors into the log), killed after sec seconds ---- */
static int run(char *const argv[], int sec) {
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  pid_t pid;
  int r = posix_spawn(&pid, argv[0], &fa, NULL, argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  if (r) {
    fprintf(stderr, "[update] cannot run %s: %s\n", argv[0], strerror(r));
    return -1;
  }
  int status = 0;
  for (int i = 0; i < sec * 10; i++) {
    pid_t w = waitpid(pid, &status, WNOHANG);
    if (w == pid)
      return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (w < 0 && errno != EINTR)
      return -1;
    usleep(100000);
  }
  kill(pid, SIGKILL);
  waitpid(pid, &status, 0);
  fprintf(stderr, "[update] %s took more than %d s: stopped\n", argv[0], sec);
  return -1;
}
static void remove_tree(const char *p) {
  if (!p[0] || !strcmp(p, "/"))
    return;
  char *a[] = { "/bin/rm", "-rf", (char *)p, NULL };
  run(a, 120);
}

/* ---- what an update that was cut short leaves ----
   A crash, a power cut or a helper that never ran leaves ".Origin-new-<version>-<pid>.app" and ".Origin-old-<version>-<pid>.app"
   beside the app (a few hundred MB each) and an "origin-update-XXXXXX" folder, maybe with the image still mounted, in the
   temporary folder. Taken away before a new update starts: only one whose process is gone (the number in the name, for
   the copies; the lock in it, for the work folder), that this user owns, and that is not young. For the copies the
   age says little: ditto and rename keep the bundle's own date, often days old, so the process check is what keeps a
   copy another Origin is still installing; the age guards the work folder. The running app is never one of them. */
#define LEFT_AGE_S 600
static int leftover_idle(const char *path, int pidFromName, int dirOnly) {
  struct stat sb;
  if (lstat(path, &sb) || !S_ISDIR(sb.st_mode) || sb.st_uid != getuid())
    return 0;
  if (time(NULL) - sb.st_mtime < (dirOnly ? 3600 : LEFT_AGE_S))
    return 0;
  return !(pidFromName > 0 && kill((pid_t)pidFromName, 0) == 0); /* (a process with that number: left alone) */
}
static void sweep_leftovers(const char *parent, const char *tmp) {
  DIR *d = opendir(parent);
  if (d) {
    struct dirent *e;
    while ((e = readdir(d))) {
      if (!upd_leftover_app_ok(e->d_name)) /* (only the exact names an update makes) */
        continue;
      char p[1200];
      snprintf(p, sizeof p, "%s/%s", parent, e->d_name);
      if (!strcmp(p, UP.app))
        continue;
      const char *dash = strrchr(e->d_name, '-'); /* ".Origin-old-3.2.1-4242.app": the number before ".app" */
      int pid = dash ? atoi(dash + 1) : 0;
      if (!leftover_idle(p, pid, 0))
        continue;
      fprintf(stderr, "[update] removing what an earlier update left: %s\n", p);
      remove_tree(p);
    }
    closedir(d);
  }
  d = opendir(tmp);
  if (d) {
    struct dirent *e;
    while ((e = readdir(d))) {
      if (!upd_work_name_ok(e->d_name))
        continue;
      char p[1200], mnt[1300];
      snprintf(p, sizeof p, "%s/%s", tmp, e->d_name);
      if (!leftover_idle(p, 0, 1) || upd_dir_busy(p) || !upd_work_marked(p)) /* (an update that still runs holds a lock
                                                                                   in its folder; one that is not an
                                                                                   update's holds nothing of its own) */
        continue;
      fprintf(stderr, "[update] removing what an earlier update left: %s\n", p);
      snprintf(mnt, sizeof mnt, "%s/mnt", p);
      char *de[] = { "/usr/bin/hdiutil", "detach", "-quiet", "-force", mnt, NULL };
      run(de, 60); /* (still mounted when that update was cut short; a failure here is "not mounted") */
      remove_tree(p);
    }
    closedir(d);
  }
}

/* ---- the download ---- */
#define DL_STALL_S 60 /* given up when nothing comes for this long; a slow line may take its time */
static time_t now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec;
}
typedef struct {
  int fd, bad;
  long long n;
  time_t at; /* when the last bytes came */
  SHA256_CTX sha;
} Dl;
static int dl_sink(const unsigned char *p, size_t n, void *ud) {
  Dl *d = ud;
  if (!p || !n) { /* (asked about once a second while nothing comes) */
    if (now_s() - d->at > DL_STALL_S) {
      fprintf(stderr, "[update] nothing came for %d s\n", DL_STALL_S);
      d->bad = 1;
    }
    return !d->bad;
  }
  d->at = now_s();
  while (n) {
    ssize_t w = write(d->fd, p, n);
    if (w < 0 && errno == EINTR)
      continue;
    if (w <= 0) {
      d->bad = 1;
      return 0;
    }
    sha256_update(&d->sha, p, (size_t)w);
    d->n += w;
    p += w;
    n -= (size_t)w;
  }
  UP.mb = (int)(d->n >> 20);
  return 1;
}

/* ---- the worker ---- */
static void *up_thread(void *a) {
  (void)a;
  plat_thread_background(5);
  char tmp[1024], work[1100] = "", dmg[1200], mnt[1200], fresh[1200] = "", old[1200] = "", parent[1024];
  const char *why = NULL;
  int code = -1, mounted = 0, swapped = 0, workLock = -1;
  const char *t = getenv("TMPDIR");
  snprintf(tmp, sizeof tmp, "%s", t && *t ? t : "/tmp");
  size_t tl = strlen(tmp);
  while (tl > 1 && tmp[tl - 1] == '/')
    tmp[--tl] = 0;
  parent_of(UP.app, parent, sizeof parent);
  sweep_leftovers(parent, tmp);
  char tpl[1200];
  snprintf(tpl, sizeof tpl, "%s/origin-update-XXXXXX", tmp);
  if (!mkdtemp(tpl)) {
    why = "The update could not be installed here";
    goto done;
  }
  snprintf(work, sizeof work, "%s", tpl);
  workLock = upd_dir_claim(work); /* held until this update ends: another Origin's sweep leaves the folder alone */
  if (workLock < 0) { /* without it another Origin's sweep could remove the folder under this update */
    fprintf(stderr, "[update] the work folder %s could not be locked\n", work);
    why = "The update could not be installed here";
    goto done;
  }
  snprintf(dmg, sizeof dmg, "%s/Origin.dmg", work);
  snprintf(mnt, sizeof mnt, "%s/mnt", work);

  { /* download, and the checksum as it arrives */
    Dl d;
    memset(&d, 0, sizeof d);
    d.fd = open(dmg, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (d.fd < 0) {
      why = "The download failed";
      goto done;
    }
    sha256_init(&d.sha);
    d.at = now_s();
    int st = net_stream_sync(UP.url, 6 * 3600 * 1000, dl_sink, &d);
    close(d.fd);
    if (st != 200 || d.bad || d.n <= 0) {
      fprintf(stderr, "[update] download: http %d, %lld bytes%s\n", st, d.n, d.bad ? ", stopped" : "");
      why = "The download failed";
      goto done;
    }
    UP.stage = ST_VERIFY;
    unsigned char h[32];
    char hex[65];
    sha256_final(&d.sha, h);
    for (int i = 0; i < 32; i++)
      snprintf(hex + i * 2, 3, "%02x", h[i]);
    if (!upd_sha_match(hex, UP.sha)) {
      fprintf(stderr, "[update] checksum %s, expected %s\n", hex, UP.sha);
      why = "The download does not match its checksum";
      goto done;
    }
  }

  UP.stage = ST_INSTALL;
  mkdir(mnt, 0700);
  {
    char *at[] = { "/usr/bin/hdiutil", "attach", "-nobrowse", "-readonly", "-noverify", "-noautoopen", "-mountpoint", mnt,
                   dmg, NULL };
    if (run(at, 180) != 0) {
      why = "The new version could not be opened";
      goto done;
    }
    mounted = 1;
  }
  { /* the new app in the image */
    const char *names[64];
    char store[64][256];
    int n = 0;
    DIR *dp = opendir(mnt);
    for (struct dirent *e; dp && n < 64 && (e = readdir(dp));) {
      snprintf(store[n], sizeof store[n], "%s", e->d_name);
      names[n] = store[n];
      n++;
    }
    if (dp)
      closedir(dp);
    const char *me = strrchr(UP.app, '/');
    char pick[256], src[1500];
    if (!upd_pick_app(names, n, me ? me + 1 : NULL, pick, sizeof pick)) {
      why = "The new version could not be opened";
      goto done;
    }
    snprintf(src, sizeof src, "%s/%s", mnt, pick);
    struct stat sb;
    if (lstat(src, &sb) || !S_ISDIR(sb.st_mode)) {
      why = "The new version could not be opened";
      goto done;
    }
    /* beside the running app: the same volume, so that the swap is a rename */
    parent_of(UP.app, parent, sizeof parent);
    char sv[32];
    upd_safe_name(UP.ver, sv, sizeof sv);
    snprintf(fresh, sizeof fresh, "%s/.Origin-new-%s-%d.app", parent, sv, (int)getpid());
    snprintf(old, sizeof old, "%s/.Origin-old-%s-%d.app", parent, sv, (int)getpid());
    remove_tree(fresh);
    char *dt[] = { "/usr/bin/ditto", src, fresh, NULL };
    int r = run(dt, 300);
    if (r != 0) {
      why = "The new version could not be installed";
      goto done;
    }
  }
  { /* the image is not needed any more */
    char *de[] = { "/usr/bin/hdiutil", "detach", "-quiet", mnt, NULL };
    if (run(de, 60) != 0) {
      char *df[] = { "/usr/bin/hdiutil", "detach", "-quiet", "-force", mnt, NULL };
      run(df, 60);
    }
    mounted = 0;
    unlink(dmg);
  }
  { /* is it this app, and newer */
    char id[160], ver[24];
    if (!bundle_info(fresh, id, sizeof id, ver, sizeof ver)) {
      why = "The new version does not match this app";
      goto done;
    }
    int ref = upd_bundle_refusal(UP.runId, UP.runVer, id, ver, UP.ver);
    if (ref) {
      fprintf(stderr, "[update] new app %s %s refused (%d): running %s %s, offered %s\n", id, ver, ref, UP.runId,
              UP.runVer, UP.ver);
      why = "The new version does not match this app";
      goto done;
    }
    char *cv[] = { "/usr/bin/codesign", "--verify", "--strict", "--deep", fresh, NULL };
    /* The ad-hoc signature checks the copied bundle's integrity. The download is checked against the digest
       from the GitHub release listing. */
    if (run(cv, 120) != 0) {
      why = "The copied app did not pass its integrity check";
      goto done;
    }
    char *xa[] = { "/usr/bin/xattr", "-dr", "com.apple.quarantine", fresh, NULL };
    run(xa, 60); /* (a file this code wrote has none; the copy could have kept one) */
  }
  while (__atomic_load_n(&hold, __ATOMIC_SEQ_CST)) /* the app closes right after the swap: not under a film */
    usleep(200 * 1000);
  { /* the swap: the old app aside, the new one in */
    if (rename(UP.app, old)) {
      int e = errno;
      fprintf(stderr, "[update] cannot move the app aside: %s\n", strerror(e));
      why = e == EPERM || e == EACCES ? "macOS did not let Origin replace itself" : "The new version could not be installed";
      code = e == EPERM || e == EACCES ? -2 : -1;
      goto done;
    }
    swapped = 1;
    if (rename(fresh, UP.app)) {
      int e = errno;
      fprintf(stderr, "[update] cannot move the new app in: %s\n", strerror(e));
      if (rename(old, UP.app))
        fprintf(stderr, "[update] cannot put the old app back: %s\n", strerror(errno));
      else
        swapped = 0;
      why = "The new version could not be installed";
      goto done;
    }
    char ex[1400];
    snprintf(ex, sizeof ex, "%s/Contents/MacOS/Origin", UP.app);
    if (access(ex, X_OK)) { /* (not what was checked: the old one goes back) */
      if (!rename(UP.app, fresh) && !rename(old, UP.app))
        swapped = 0;
      why = "The new version could not be installed";
      goto done;
    }
  }
  { /* a helper that outlives this app: opens the new one once this one is gone, then removes the old one */
    static char script[] = "p=$1; i=0; while kill -0 \"$p\" 2>/dev/null && [ $i -lt 200 ]; do sleep 0.3; i=$((i+1)); done; "
                           "/usr/bin/open \"$2\"; sleep 5; /bin/rm -rf \"$3\"";
    char pid[24];
    snprintf(pid, sizeof pid, "%d", (int)getpid());
    char *sh[] = { "/bin/sh", "-c", script, "sh", pid, UP.app, old, NULL };
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t hp;
    int r = posix_spawn(&hp, sh[0], &fa, &at, sh, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (r) {
      fprintf(stderr, "[update] relaunch helper not started: %s\n", strerror(r));
      remove_tree(old);
      UP.manualRestart = 1;
    }
  }
  fprintf(stderr, "[update] %s checked and swapped in at %s\n", UP.ver, UP.app);
  code = 1;

done:
  if (mounted) {
    char *de[] = { "/usr/bin/hdiutil", "detach", "-quiet", "-force", mnt, NULL };
    run(de, 60);
  }
  if (code != 1 && fresh[0])
    remove_tree(fresh);
  if (work[0])
    remove_tree(work);
  if (workLock >= 0)
    close(workLock);
  if (swapped && code != 1)
    fprintf(stderr, "[update] the old app could not be put back: it is at %s\n", old);
  if (code != 1 && why)
    set_why(why);
  __atomic_store_n(&UP.st, code, __ATOMIC_SEQ_CST);
  return NULL;
}

int plat_install_start(const char *url, const char *sha256, const char *version) {
  memset(&UP, 0, sizeof UP);
  if (!url || !url[0] || !sha256 || !upd_sha_match(sha256, sha256))
    return refuse("The update could not be installed here");
  snprintf(UP.url, sizeof UP.url, "%s", url);
  snprintf(UP.sha, sizeof UP.sha, "%s", sha256);
  snprintf(UP.ver, sizeof UP.ver, "%s", version ? version : "0");
  if (!running_bundle(UP.app, sizeof UP.app) ||
      !bundle_info(UP.app, UP.runId, sizeof UP.runId, UP.runVer, sizeof UP.runVer)) {
    return refuse("Origin is not running from an installed app");
  }
  struct statfs fs;
  char parent[1024];
  parent_of(UP.app, parent, sizeof parent);
  int ro = statfs(UP.app, &fs) == 0 && (fs.f_flags & MNT_RDONLY);
  switch (upd_bundle_blocker(UP.app, ro, access(parent, W_OK) == 0)) {
  case UPD_BLOCK_NONE:
    break;
  case UPD_BLOCK_NOT_APP:
    return refuse("Origin is not running from an installed app");
  case UPD_BLOCK_TEMPORARY:
  case UPD_BLOCK_READONLY:
    return refuse("Origin runs from a disk image or a temporary place. Move it to Applications and open it from there");
  default:
    return refuse("Origin has no permission to change its own folder");
  }
  pthread_t th;
  if (pthread_create(&th, NULL, up_thread, NULL)) {
    return refuse("The update could not be installed here");
  }
  pthread_detach(th);
  fprintf(stderr, "[update] downloading %s for %s\n", UP.url, UP.app);
  return 1;
}

void plat_install_hold(int on) {
  __atomic_store_n(&hold, on, __ATOMIC_SEQ_CST);
}
int plat_install_poll(char *msg, int cap) {
  int st = __atomic_load_n(&UP.st, __ATOMIC_SEQ_CST);
  if (st < 0) {
    snprintf(msg, (size_t)cap, "%s", UP.why);
    return st;
  }
  if (st == 1) {
    if (UP.manualRestart) {
      snprintf(msg, (size_t)cap, "Installed: restart Origin to use the update");
      return 1;
    }
    snprintf(msg, (size_t)cap, "Installed: the app opens again in a moment");
    if (!UP.quit) {
      UP.quit = 1;
      SDL_Event q;
      memset(&q, 0, sizeof q);
      q.type = SDL_QUIT;
      SDL_PushEvent(&q);
    } /* (the helper waits for the app to be gone) */
    return 1;
  }
  if (UP.refused) { /* a start that was refused: nothing runs, the reason is here */
    snprintf(msg, (size_t)cap, "%s", UP.why);
    return -1;
  }
  switch (UP.stage) {
  case ST_VERIFY:
    snprintf(msg, (size_t)cap, "Verifying…");
    break;
  case ST_INSTALL:
    snprintf(msg, (size_t)cap, "Installing…");
    break;
  default:
    if (UP.mb > 0)
      snprintf(msg, (size_t)cap, "Downloading… %d MB", UP.mb);
    else
      snprintf(msg, (size_t)cap, "Downloading…");
  }
  return 0;
}
