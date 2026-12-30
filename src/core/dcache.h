/* Reading ahead for a Debrid / TorBox film: the local proxy (core/hproxy.c) answers the player from here. The file is
   cut into fixed pieces of 8 MiB. They come in on a connection of their own, which runs ahead of the player and goes on
   while it is paused; they wait in memory, and with a USB drive each whole one is written there, a file of its own (so
   it works on FAT32 too), by a thread playback never waits for. What is on the drive is not downloaded again. */
#ifndef SB_DCACHE_H
#define SB_DCACHE_H
#include <stddef.h>
#include <stdint.h>
#define DC_INFO "info" /* the file that names a title's folder as one of these */
typedef struct {
  const char *url, *req, *resp; /* the link; "Name: value" lines for the server, and those that replace its answer's */
  unsigned char key[32]; /* what the file is known by: the same for a refreshed link */
  char dir[1200]; /* the title's own folder on the drive; "" memory only */
  uint64_t minTotal; /* a shorter file is not the one meant (a host's notice clip): not kept, and passed on as it is */
  uint64_t cap; /* the most all titles may take on the drive */
  /* makes room beside dir's title (other titles go); the bytes that can be written now, below need when they can't */
  long long (*room)(const char *dir, uint64_t cap, uint64_t need);
  int (*opened)(const char *dir); /* the folder is in use from now on (0: it can't be) ... */
  void (*closed)(const char *dir); /* ... until here */
} DcOpen;
/* answers one request (a thread of its own; it blocks). 1: answered; 0: the caller passes the link on as it is */
int dc_serve(int fd, const DcOpen *o, const char *range, int head);
void dc_end(void); /* the film was left: the reading stops and its memory is given back */
typedef struct {
  long long total, play, ahead; /* bytes: the file, where the player reads, and what is ready from there on */
  int ramMb, usb; /* the memory held; 1: a drive is in use */
  double mbps; /* how fast it came in over the last seconds; 0 not known yet */
  int full; /* as far ahead as it goes */
  double waited; /* seconds the player waited for the network so far */
  long long fromRam, fromUsb, fromNet; /* bytes given to the player; fromNet: it had to wait for them */
} DcState;
/* the player shows a picture and is about to be held on it: the request it reads the film with is known by its length
   only after 8 MB, which a held one may never take. The one that took the most so far is it. Never waits */
void dc_playing(void);
int dc_state(DcState *out); /* 0: nothing is read ahead. Any thread, it never waits */
#endif
