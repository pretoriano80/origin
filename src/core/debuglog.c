#include "core/debuglog.h"
#include <stdatomic.h>
#include <string.h>

static atomic_int enabled;

void debug_logs_init(void) {
  atomic_store_explicit(&enabled, 0, memory_order_release);
}

void debug_logs_set(const char *value) {
  atomic_store_explicit(&enabled, value && !strcmp(value, "true"), memory_order_release);
}

int debug_logs_on(void) {
  return atomic_load_explicit(&enabled, memory_order_acquire);
}
