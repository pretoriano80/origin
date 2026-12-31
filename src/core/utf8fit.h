#ifndef SB_UTF8FIT_H
#define SB_UTF8FIT_H
#include <stddef.h>
#include <string.h>
/* A text into a field of `cap` bytes, cut before a character that does not fit whole: half an emoji at the end made
   the saved file and what is sent to others invalid UTF-8. Bytes that are no UTF-8 are copied as they are. The two may
   overlap; NULL gives an empty text. */
static inline void utf8_fit(char *dst, size_t cap, const char *s) {
  if (!cap)
    return;
  size_t n = s ? strlen(s) : 0;
  if (n >= cap) {
    size_t k = n = cap - 1;
    while (k && n - k < 3 && ((unsigned char)s[k] & 0xc0) == 0x80)
      k--;
    if ((unsigned char)s[k] >= 0xc0)
      n = k; /* (the first byte of the one that is cut) */
  }
  if (n)
    memmove(dst, s, n);
  dst[n] = 0;
}
/* the same for a text put together with snprintf: the piece of a character at its end is taken off */
static inline void utf8_end(char *s) {
  size_t n = strlen(s), k = n;
  while (k && n - k < 3 && ((unsigned char)s[k - 1] & 0xc0) == 0x80)
    k--;
  unsigned char c = k ? (unsigned char)s[k - 1] : 0;
  size_t want = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 0;
  if (want > n - k + 1)
    s[k - 1] = 0;
}
#endif
