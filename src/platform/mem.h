/* The memory the device can still give (Linux's MemAvailable), for work that holds a lot of it while the
   user browses (the background trailer keeps a whole video pipeline open). */
#ifndef SB_PLAT_MEM_H
#define SB_PLAT_MEM_H
int plat_mem_free_mb(void); /* -1 when unknown */
void plat_mem_self(int *rssMb, int *swapMb); /* this process: resident and swapped out (-1 when unknown) */
#if defined(__APPLE__)
int plat_mem_warned(void); /* a warning waits to be taken (it stays) */
int plat_mem_left_mb(void); /* what this app may still take before the system ends it, -1 with no such limit */
#endif
#if SB_APPLE_MEM_WARNING || defined(__ANDROID__)
void plat_mem_warning(void);
int plat_mem_warning_take(void); /* frame loop only: take a warning when the cache can be trimmed */
int plat_mem_trim_recent(void); /* Android: a warning was taken in the last few seconds, keep trimming */
#endif
#endif
