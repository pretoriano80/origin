/* Which folder holds the settings and the sign-in. What an installed app may write differs from one webOS to the next,
   and an update or a changed install can open a folder that was closed before: the first one that takes a file is then
   an empty one, and the app starts as if new although everything is still in another. */
#ifndef SB_DATADIR_H
#define SB_DATADIR_H
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* 1 when the folder holds settings: state.json, or the copy kept beside it, with something in it */
static inline int datadir_kept(const char *dir) {
  static const char *const name[] = { "state.json", "state.json.bak" };
  for (int i = 0; i < 2; i++) {
    char p[1100];
    snprintf(p, sizeof p, "%s/%s", dir, name[i]);
    FILE *f = fopen(p, "rb");
    if (!f)
      continue;
    int a = fgetc(f), b = fgetc(f), c = fgetc(f);
    fclose(f);
    if (a == '{' && b != EOF && c != EOF) /* (not the empty file or the bare {} of a start that saved nothing) */
      return 1;
  }
  return 0;
}
/* 1 when the folder's settings were written by the user the app runs as (root takes any): other apps write in the same
   shared folders */
static inline int datadir_own(const char *dir) {
  static const char *const name[] = { "", "/state.json", "/state.json.bak" };
  if (geteuid() == 0)
    return 1;
  for (int i = 0; i < 3; i++) {
    char p[1100];
    struct stat st;
    snprintf(p, sizeof p, "%s%s", dir, name[i]);
    if (!stat(p, &st) && st.st_uid != geteuid())
      return 0;
  }
  return 1;
}
/* The folder to use of n, in the order they are preferred: the first that takes a file (usable), unless it holds no
   settings and a later one that takes a file does. The last `ram` ones are emptied when the TV restarts: they are never
   taken for what they hold. -1: none takes a file */
static inline int datadir_pick(char (*dirs)[1024], int n, int ram, int (*usable)(const char *)) {
  int first = -1;
  for (int i = 0; i < n && first < 0; i++)
    if (usable(dirs[i]))
      first = i;
  if (first < 0 || datadir_kept(dirs[first]))
    return first;
  for (int i = first + 1; i < n - ram; i++)
    if (datadir_kept(dirs[i]) && datadir_own(dirs[i]) && usable(dirs[i]))
      return i;
  return first;
}
#endif
