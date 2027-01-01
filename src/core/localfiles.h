/* My files: the video files on this device and on a drive plugged into it (screens/files.c shows them). Folders are
   read by a worker, never the drawing thread. A file plays through this app's own server (/f/<token>/<name>,
   core/hproxy.c), so that every platform's player, the subtitle reader and the converter take it as any other stream.
   Only what was chosen here can be asked for: the token is random. Nothing of it reaches an account: the place reached
   is kept on this device, under a hash of the file's name and size. Development: SB_FILES_DIR=<folder> is a place on
   the desktop. */
#ifndef SB_LOCALFILES_H
#define SB_LOCALFILES_H
#include <stddef.h>

#define LF_PATH 1024
#define LF_MAX 5000 /* entries of one folder */
typedef struct {
  char *name; /* a place's label, a folder's or a file's name */
  char *path; /* a place's own path, else NULL: the folder's path and the name */
  int dir;
  long long size;
  long long mtime;
  double at, dur; /* the place reached and the length (s), 0 when it was not begun */
  int seen; /* played to the end */
} LfEntry;
/* how much the system lets the app read (Android): 2 everything, 1 videos only, 0 nothing yet */
enum { LF_ACCESS_NONE, LF_ACCESS_VIDEOS, LF_ACCESS_ALL };
typedef struct {
  char dir[LF_PATH]; /* "": the places */
  LfEntry *e;
  int n, cut; /* cut: there are more than LF_MAX */
  int err; /* errno: it could not be read */
  int access;
} LfList;

#if SB_HAS_FILES
/* main thread. dir "" asks for the places. The answer: lf_take(), once, NULL until it is there. A newer request drops
   the older one's answer */
void lf_ask(const char *dir);
int lf_asking(void);
void lf_cancel(void); /* the answer still on its way is not wanted */
LfList *lf_take(void);
void lf_read_places(LfList *l); /* each file's place again (a film was played) */
void lf_free(LfList *l);
int lf_join(char *out, size_t cap, const LfList *l, int i); /* entry i's whole path; 0: too long */
/* a file made playable: its local address, and its subtitle files' beside it (up to max; lang: as the name says, or
   ""). Reads the folder: a worker's work, asked for with lf_open and taken with lf_opened() */
#define LF_SUBS 16
typedef struct {
  int ok, err;
  char path[LF_PATH], name[256], url[700], key[24]; /* name: without its ending; key: what its place is kept under */
  long long size;
  int nsubs;
  char sub[LF_SUBS][700], lang[LF_SUBS][24];
} LfOpen;
void lf_open(const char *path);
LfOpen *lf_opened(void); /* once; free() it */
/* the place reached (main thread) */
double lf_place(const char *key); /* 0: from the start */
void lf_save_place(const char *key, double at, double dur);
/* the server's side (its own threads): a request whose path begins with /f/ */
void lf_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx);
#endif
/* (pure, for the tests) */
int lf_is_video(const char *name);
int lf_is_sub(const char *name);
/* 1 when sub is a subtitle file of the video called video (the same name up to the ending, more words may follow);
   lang: the last of those words that looks like a language ("it", "ita", "pt-br"), else "" */
int lf_sub_of(const char *video, const char *sub, char *lang, size_t cap);
int lf_name_cmp(const char *a, const char *b); /* "2" before "10", capitals or not */
#endif
