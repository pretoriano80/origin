/* Memory on macOS, iOS and tvOS: what the machine can still give (free, inactive and purgeable pages: what it hands out
   before it compresses or swaps), and what this process takes. On iOS and tvOS the system also ends an app that passes
   its own limit, however much the device has free: what is left up to that limit counts there too. */
#include "platform/mem.h"
#include <TargetConditionals.h>
#include <mach/mach.h>
#if !TARGET_OS_OSX
#include <os/proc.h>
#endif
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

/* Keep the warning queued while the app is away. Only the frame loop may consume it and start the trim window. */
#define WARN_NS 8000000000ull
static _Atomic int warningPending;
static _Atomic uint64_t trimAt;

void plat_mem_warning(void) {
  atomic_store(&warningPending, 1);
}

int plat_mem_warned(void) {
  return atomic_load(&warningPending);
}

int plat_mem_warning_take(void) {
  if (!atomic_exchange(&warningPending, 0))
    return 0;
  atomic_store(&trimAt, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
  return 1;
}

int plat_mem_left_mb(void) {
  const char *e = getenv("SB_MEMLEFT"); /* development: act like an app near its limit */
  if (e)
    return atoi(e);
#if TARGET_OS_OSX
  return -1;
#else
  static _Atomic int known; /* (0 also means "no limit here", as in the simulator: only after another answer is it 0) */
  size_t n = os_proc_available_memory();
  if (n)
    atomic_store(&known, 1);
  return n || atomic_load(&known) ? (int)(n >> 20) : -1;
#endif
}

int plat_mem_free_mb(void) {
  const char *e = getenv("SB_MEMFREE"); /* development: act like a TV short of memory */
  if (e)
    return atoi(e);
  uint64_t w = atomic_load(&trimAt);
  if (w && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - w < WARN_NS)
    return 0;
  vm_statistics64_data_t v;
  mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
  vm_size_t page;
  if (host_page_size(mach_host_self(), &page) != KERN_SUCCESS ||
      host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&v, &n) != KERN_SUCCESS)
    return -1;
  int mb = (int)(((uint64_t)v.free_count + v.inactive_count + v.purgeable_count) * page >> 20),
      left = plat_mem_left_mb();
  return left >= 0 && left < mb ? left : mb;
}
/* the footprint, which is what the system holds against the limit. The resident size is another count, without what is
   compressed: 616 to 667 MB where the footprint of a 4K film was 733 */
void plat_mem_self(int *rssMb, int *swapMb) {
  task_vm_info_data_t i;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  *rssMb =
      task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n) == KERN_SUCCESS && n >= TASK_VM_INFO_REV1_COUNT
          ? (int)(i.phys_footprint >> 20)
          : -1;
  *swapMb = -1;
}
