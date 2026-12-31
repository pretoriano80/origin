/* A large piece of a file on the network, read in parts: each has its own time limit and may be tried again, so a slow
   connection takes longer and does not fail. In a header of its own for tests/partread. */
#pragma once
#include "core/net.h"
#include <stdlib.h>
#include <string.h>

#define PART_BYTES (1 << 20)
#define PART_MS 15000 /* for a part (70 KB/s is enough; a slower one goes on from where it came) */
#define PART_TRIES 4 /* answers in a row that bring nothing */

/* [at, at + len) of url, malloc'd; NULL when it cannot be read whole. go(ud, missed) is asked before each part and
   gives 0 to stop; missed: how many answers in a row brought nothing (it may wait before the next try) */
static inline unsigned char *part_read(NetRange *r, const char *url, long long at, long len,
                                       int (*go)(void *ud, int missed), void *ud) {
  unsigned char *all = len > 0 ? malloc((size_t)len) : NULL;
  long have = 0;
  for (int missed = 0; all && have < len;) {
    if (!go(ud, missed))
      break;
    unsigned char *b = NULL;
    long got = 0, want = len - have < PART_BYTES ? len - have : PART_BYTES;
    long long total;
    int st;
    int e = net_range_get(r, url, at + have, want, &b, &got, &total, &st, PART_MS);
    if (b && got > 0) {
      if (got > want)
        got = want;
      memcpy(all + have, b, (size_t)got);
      have += got;
      missed = 0;
    } else if ((e != NR_OK && e != NR_NET && e != NR_TIMEOUT && e != NR_BUSY) || ++missed >= PART_TRIES) {
      free(b);
      break;
    }
    free(b);
  }
  if (all && have == len)
    return all;
  free(all);
  return NULL;
}
