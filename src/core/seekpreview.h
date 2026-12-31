#ifndef SB_SEEKPREVIEW_H
#define SB_SEEKPREVIEW_H
#include <stdint.h>

#define SP_WIDTH 192
#define SP_HEIGHT 108
#define SP_BYTES (SP_WIDTH * SP_HEIGHT * 3)
typedef int (*SpRead)(void *ctx, int64_t offset, unsigned char *dst, int n, int64_t *size);
typedef struct SpFile SpFile;
/* libseekpreview's calls (tools/seek-decoder.c), by the names sp_open_v2 and so on */
typedef SpFile *(*SpOpen)(SpRead read, void *ctx); /* the container's head and its index */
typedef int (*SpNeed)(const SpFile *f); /* the memory a picture of it takes, in MB */
typedef int (*SpFrame)(SpFile *f, double seconds, unsigned char *rgb);
typedef void (*SpClose)(SpFile *f);
typedef const char *(*SpWhy)(void);

/* What reading a film's head and index, and then each picture, may spend. The reasons are named in the log. The index
   of an MP4 film of two hours is 4 to 8 MB, and it is read beside the film: no seek waits for all of it. */
#define SP_OPEN_MS 25000
#define SP_OPEN_READS 64
#define SP_OPEN_BYTES (16 << 20)
/* An index not read this many times in one film is not tried again */
#define SP_OPEN_TRIES 2
#define SP_BUDGET_MS 2500
#define SP_BUDGET_READS 16
#define SP_BUDGET_BYTES (6 << 20)
/* The free memory (MB) a picture and the reading of the index must leave, and what the latter wants to find */
#define SP_LEAVE_MB 50
#define SP_OPEN_MB 60
/* A queued seek waits for its picture at most this long (s) past its moment, and leaves it on screen this long (ms) */
#define SP_WAIT_S 2.5
#define SP_SHOW_MS 700
enum { SP_LIM_NONE, SP_LIM_TIME, SP_LIM_READS, SP_LIM_BYTES, SP_LIM_MEMORY };
/* The limit the read about to be made (the calls-th of this attempt, after `bytes` bytes) would break, in the order
   the reader checks them; SP_LIM_NONE when it may go ahead */
static inline int sp_limit(int opening, unsigned elapsedMs, int calls, int bytes) {
  return elapsedMs >= (opening ? SP_OPEN_MS : SP_BUDGET_MS)     ? SP_LIM_TIME
         : calls > (opening ? SP_OPEN_READS : SP_BUDGET_READS)  ? SP_LIM_READS
         : bytes >= (opening ? SP_OPEN_BYTES : SP_BUDGET_BYTES) ? SP_LIM_BYTES
                                                                : SP_LIM_NONE;
}
/* Whether an index that was not read would end the same way each time: nothing stopped the reading, or its size did */
static inline int sp_index_never(int limit, int fail) {
  return limit == SP_LIM_READS || limit == SP_LIM_BYTES || (!limit && !fail);
}
static inline const char *sp_limit_name(int limit) {
  return limit == SP_LIM_TIME     ? "time budget used up"
         : limit == SP_LIM_READS  ? "read count used up"
         : limit == SP_LIM_BYTES  ? "byte budget used up"
         : limit == SP_LIM_MEMORY ? "free memory used up"
                                  : "no limit";
}
/* Free memory in MB as the platform reports it (-1: unknown, which is let through) against what is needed */
static inline int sp_memory_ok(int freeMb, int needMb) {
  return freeMb < 0 || freeMb >= needMb;
}

/* Called on the drawing thread. Only an intentional seek asks for a picture. */
#if SB_SEEK_PREVIEW
int seek_preview_available(void);
unsigned seek_preview(const char *url, double seconds);
void seek_preview_clear(void);
/* Whether the seek queued to `seconds`, `late` seconds past its moment, is to wait: its picture is being made or is
   next, or has only just come. */
int seek_preview_wait(double seconds, double late);
/* Reads the film's index ahead of the first seek, once, so that its picture comes in time. */
void seek_preview_warm(const char *url);
/* The film is closed, or another one comes: its connection and index go. */
void seek_preview_end(void);
/* A new play: the log lines below may be written again. */
void seek_preview_begin(void);
/* One "[seek] ..." log line, written once per play for each key (never put an address in it) */
void seek_preview_note(const char *key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#else
static inline int seek_preview_available(void) {
  return 0;
}
static inline unsigned seek_preview(const char *url, double seconds) {
  (void)url;
  (void)seconds;
  return 0;
}
static inline void seek_preview_clear(void) {}
static inline int seek_preview_wait(double seconds, double late) {
  (void)seconds;
  (void)late;
  return 0;
}
static inline void seek_preview_warm(const char *url) {
  (void)url;
}
static inline void seek_preview_end(void) {}
static inline void seek_preview_begin(void) {}
#define seek_preview_note(...) ((void)0)
#endif
#endif
