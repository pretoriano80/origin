#ifndef SB_UTF16_H
#define SB_UTF16_H
#include <stddef.h>
#include <stdint.h>
/* UTF-8 as UTF-16; what is not UTF-8 (a text cut inside a character) becomes U+FFFD. */
static inline size_t utf8_to_16(const char *s, uint16_t *o) { /* o: room for strlen(s) */
  const unsigned char *p = (const unsigned char *)s;
  size_t n = 0;
  while (*p) {
    unsigned c = *p++, more = c < 0x80                ? 0
                              : c >= 0xc2 && c < 0xe0 ? 1
                              : (c & 0xf0) == 0xe0    ? 2
                              : c >= 0xf0 && c < 0xf5 ? 3
                                                      : 9;
    if (more == 9) {
      o[n++] = 0xfffd;
      continue;
    }
    unsigned v = more ? c & (0x3fu >> more) : c, i = 0;
    for (; i < more && (p[i] & 0xc0) == 0x80; i++)
      v = v << 6 | (p[i] & 0x3f);
    p += i;
    if (i < more || (more == 2 && (v < 0x800 || (v >= 0xd800 && v < 0xe000))) ||
        (more == 3 && (v < 0x10000 || v > 0x10ffff)))
      o[n++] = 0xfffd;
    else if (v >= 0x10000) {
      o[n++] = (uint16_t)(0xd800 + ((v - 0x10000) >> 10));
      o[n++] = (uint16_t)(0xdc00 + ((v - 0x10000) & 0x3ff));
    } else
      o[n++] = (uint16_t)v;
  }
  return n;
}
#endif
