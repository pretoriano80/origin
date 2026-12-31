#ifndef SB_CRASHREC_H
#define SB_CRASHREC_H
#include <stddef.h>
#include <stdio.h>
/* The record Android itself keeps of the last crash or "not responding" (ApplicationExitInfo.getTraceInputStream), in a
   few lines for the log. `d` is the file as given: a native crash (Android 12 on) is a protobuf, debuggerd's
   tombstone.proto; a "not responding" is ART's text with the stack of every thread. Damaged or cut data gives fewer
   lines. Returns the number of lines written. */
int crashrec_native(const unsigned char *d, size_t n, FILE *out);
int crashrec_anr(const char *d, size_t n, FILE *out);
void crashrec_log(const char *path, int anr, FILE *out); /* reads the file, writes its lines, removes it */
#endif
