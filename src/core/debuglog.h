/* Runtime switch for verbose diagnostic logging. Errors and operational warnings
   remain ordinary stderr messages and are never gated by this setting. */
#ifndef SB_DEBUGLOG_H
#define SB_DEBUGLOG_H
#include <stdio.h>

void debug_logs_init(void);
void debug_logs_set(const char *value);
int debug_logs_on(void);

#define SB_DEBUG_LOG(...) do { if (debug_logs_on()) fprintf(stderr, __VA_ARGS__); } while (0)

#endif
