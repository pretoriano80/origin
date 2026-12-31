/* textcase.h : UTF-8 reading and upper-casing, pure functions split from text.c so tests/textcase can run them alone */
#ifndef SB_TEXTCASE_H
#define SB_TEXTCASE_H
#include <stddef.h>

/* the code point at s[*i] (n bytes in all), *i moved past it. -1: a byte that is not UTF-8 and means nothing; a stray
   byte from 0xA0 up is read as Latin-1 (some addons send it raw) */
int text_utf8_decode(const unsigned char *s, int n, int *i);
/* upper case in place (Latin with accents, Polish, Cyrillic, Greek; turkish: dotted and dotless i), never past cap
   bytes and never in the middle of a character */
void text_upper_utf8(char *s, size_t cap, int turkish);
/* how many letters (code points) there are in s */
int text_utf8_count(const char *s);
/* typed text put at the end of buf (cap bytes), letter by letter while there are fewer than max of them: a letter that
   does not fit is left out whole, control characters are dropped. 1 when something went in */
int text_utf8_add(char *buf, size_t cap, int max, const char *s);
#endif
