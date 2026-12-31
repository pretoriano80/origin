#include "ui/textcase.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* -1: a byte that is not UTF-8 and means nothing; a stray byte from 0xA0 up is read as Latin-1 (some addons send it
 * raw) */
int text_utf8_decode(const unsigned char *s, int n, int *i) {
  unsigned c = s[*i];
  if (c < 0x80) {
    (*i)++;
    return c;
  }
  int len = c >= 0xf8 ? 0 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 ? 2 : 0;
  if (len && *i + len <= n) {
    unsigned cp = len == 4 ? c & 7 : len == 3 ? c & 15 : c & 31;
    int k;
    for (k = 1; k < len && (s[*i + k] & 0xc0) == 0x80; k++)
      cp = (cp << 6) | (s[*i + k] & 63);
    if (k == len && cp >= (len == 4 ? 0x10000u : len == 3 ? 0x800u : 0x80u) && cp <= 0x10ffff) {
      *i += len;
      return (int)cp;
    }
  }
  (*i)++;
  return c >= 0xa0 ? (int)c : -1;
}
int text_utf8_count(const char *s) {
  int n = 0;
  for (; *s; s++)
    n += ((unsigned char)*s & 0xc0) != 0x80;
  return n;
}
int text_utf8_add(char *buf, size_t cap, int max, const char *s) {
  size_t n = strlen(buf);
  int len = (int)strlen(s), left = max - text_utf8_count(buf), any = 0;
  for (int i = 0; i < len && left > 0;) {
    int at = i, c = text_utf8_decode((const unsigned char *)s, len, &i);
    size_t m = (size_t)(i - at);
    if (c < ' ' || c == 0x7f || (c >= 0x80 && m == 1)) /* (nothing to type, or half a letter) */
      continue;
    if (n + m >= cap)
      break;
    memcpy(buf + n, s + at, m);
    n += m;
    left--;
    any = 1;
  }
  buf[n] = 0;
  return any;
}

static uint32_t upper_cp(uint32_t c, int turkish) {
  if (c >= 'a' && c <= 'z')
    return turkish && c == 'i' ? 0x130 : c - 32;
  if (c == 0x131)
    return 'I'; /* dotless i is I in every language (the pairs below would give it U+0130) */
  if ((c >= 0xE0 && c <= 0xFE && c != 0xF7))
    return c - 0x20;
  if (c == 0xFF)
    return 0x178;
  if ((c >= 0x100 && c <= 0x137 && (c & 1)) || (c >= 0x14A && c <= 0x177 && (c & 1)))
    return c - 1;
  if ((c >= 0x139 && c <= 0x148 && !(c & 1)) || (c >= 0x179 && c <= 0x17E && !(c & 1)))
    return c - 1;
  if (c >= 0x430 && c <= 0x44F)
    return c - 0x20;
  if (c >= 0x450 && c <= 0x45F)
    return c - 0x50;
  if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2)
    return c - 0x20;
  return c;
}
void text_upper_utf8(char *s, size_t cap, int tr) {
  if (!s || !cap)
    return;
  size_t n = strlen(s);
  char *out = malloc(n * 2 + 1);
  size_t o = 0;
  int i = 0;
  while (i < (int)n) {
    int d = text_utf8_decode((const unsigned char *)s, (int)n, &i);
    if (d < 0)
      continue;
    uint32_t c = upper_cp((uint32_t)d, tr);
    if (c < 0x80)
      out[o++] = (char)c;
    else if (c < 0x800) {
      out[o++] = (char)(0xC0 | (c >> 6));
      out[o++] = (char)(0x80 | (c & 63));
    } else if (c < 0x10000) {
      out[o++] = (char)(0xE0 | (c >> 12));
      out[o++] = (char)(0x80 | ((c >> 6) & 63));
      out[o++] = (char)(0x80 | (c & 63));
    } else {
      out[o++] = (char)(0xF0 | (c >> 18));
      out[o++] = (char)(0x80 | ((c >> 12) & 63));
      out[o++] = (char)(0x80 | ((c >> 6) & 63));
      out[o++] = (char)(0x80 | (c & 63));
    }
  } /* emoji are four bytes */
  out[o] = 0;
  if (o >= cap) {
    o = cap - 1;
    while (o > 0 && ((unsigned char)out[o] & 0xC0) == 0x80)
      o--;
    out[o] = 0;
  } /* never cut a character in half */
  memcpy(s, out, o + 1);
  free(out);
}
