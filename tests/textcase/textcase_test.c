/* tests/textcase/textcase_test.c : text_utf8_decode and text_upper_utf8 (src/ui/textcase.c): reading UTF-8 safely and
 * upper-casing it in place */
#include <stdio.h>
#include <string.h>
#include "ui/textcase.h"

static int fails;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                    \
    }                                             \
  } while (0)

static int dec1(const char *s, int *used) { /* the first code point of s, and the bytes it took */
  int i = 0, c = text_utf8_decode((const unsigned char *)s, (int)strlen(s), &i);
  *used = i;
  return c;
}
#define UP(in, tr, want)                                                                \
  do {                                                                                  \
    char o[256];                                                                        \
    snprintf(o, sizeof o, "%s", in);                                                    \
    text_upper_utf8(o, sizeof o, tr);                                                   \
    if (strcmp(o, want)) {                                                              \
      printf("FAIL line %d: \"%s\" -> \"%s\", wanted \"%s\"\n", __LINE__, in, o, want); \
      fails++;                                                                          \
    }                                                                                   \
  } while (0)

int main(void) {
  int n;
  CHECK(dec1("A", &n) == 'A' && n == 1);
  CHECK(dec1("\xc3\xa9", &n) == 0xE9 && n == 2); /* e acute */
  CHECK(dec1("\xe2\x82\xac", &n) == 0x20AC && n == 3); /* euro sign */
  CHECK(dec1("\xf0\x9f\x98\x80", &n) == 0x1F600 && n == 4); /* an emoji */
  CHECK(dec1("\xc0\x80", &n) == 0xC0 && n == 1); /* an overlong form is refused: its first byte is read as Latin-1 */
  CHECK(dec1("\xe0\x80\x80", &n) == 0xE0 && n == 1);
  CHECK(dec1("\xf4\x90\x80\x80", &n) == 0xF4 && n == 1); /* past U+10FFFF */
  CHECK(dec1("\xc3", &n) == 0xC3 && n == 1); /* cut short: the byte is read as Latin-1 */
  CHECK(dec1("\xe9", &n) == 0xE9 && n == 1); /* a raw Latin-1 byte */
  CHECK(dec1("\x80", &n) == -1 && n == 1); /* a stray continuation byte means nothing */
  CHECK(dec1("\xf8\x88\x80\x80\x80", &n) == 0xF8 && n == 1);

  UP("hello World 123", 0, "HELLO WORLD 123");
  UP("caf\xc3\xa9 \xc3\xa0 \xc3\xb1", 0, "CAF\xc3\x89 \xc3\x80 \xc3\x91"); /* accents */
  UP("\xc3\xbf", 0, "\xc5\xb8"); /* y diaeresis goes up to U+0178 */
  UP("\xc3\xb7", 0, "\xc3\xb7"); /* the division sign is not a letter */
  UP("\xc5\x82\xc3\xb3"
     "d\xc5\xba",
     0,
     "\xc5\x81\xc3\x93"
     "D\xc5\xb9"); /* Polish: l-stroke, o-acute, z-acute */
  UP("\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82", 0,
     "\xd0\x9f\xd0\xa0\xd0\x98\xd0\x92\xd0\x95\xd0\xa2"); /* Cyrillic */
  UP("\xd1\x91", 0, "\xd0\x81"); /* yo */
  UP("\xce\xb1\xce\xb2\xcf\x82", 0, "\xce\x91\xce\x92\xcf\x82"); /* Greek: the final sigma is left alone */
  UP("i\xc4\xb1", 0, "II"); /* English: both are I */
  UP("i\xc4\xb1", 1, "\xc4\xb0I"); /* Turkish: i is dotted I, dotless i is I */
  UP("\xf0\x9f\x98\x80 ok", 0, "\xf0\x9f\x98\x80 OK"); /* a four-byte character passes */
  UP("", 0, "");
  UP("\xe9", 0, "\xc3\x89"); /* a raw Latin-1 byte comes out as UTF-8 */
  UP("a\x80z", 0, "AZ"); /* a meaningless byte is dropped */

  { /* never past cap, never half a character: "e acute" x3 is 6 bytes */
    char b[64];
    snprintf(b, sizeof b, "\xc3\xa9\xc3\xa9\xc3\xa9");
    text_upper_utf8(b, 4, 0); /* room for 3 bytes and the NUL: one whole character, not a cut second */
    CHECK(!strcmp(b, "\xc3\x89"));
    snprintf(b, sizeof b, "abcdef");
    text_upper_utf8(b, 4, 0);
    CHECK(!strcmp(b, "ABC"));
    snprintf(b, sizeof b, "abc");
    text_upper_utf8(b, 0, 0); /* no room: untouched */
    CHECK(!strcmp(b, "abc"));
    text_upper_utf8(NULL, 5, 0);
  }

  { /* a name typed: letters are counted, not bytes, and none goes in by half */
    char b[64] = "";
    CHECK(text_utf8_count("\xd0\x90\xd0\xbb"
                          "a") == 3);
    for (int i = 0; i < 25; i++)
      text_utf8_add(b, sizeof b, 20, "\xd0\x90");
    CHECK(text_utf8_count(b) == 20 && strlen(b) == 40);
    CHECK(!text_utf8_add(b, sizeof b, 20, "a"));
    b[0] = 0;
    CHECK(text_utf8_add(b, sizeof b, 20, "\xe4\xb8\xad\xe6\x96\x87")); /* two letters in one go */
    CHECK(text_utf8_count(b) == 2);
    b[0] = 0;
    for (int i = 0; i < 25; i++)
      text_utf8_add(b, sizeof b, 20, "\xf0\x9f\x98\x80");
    CHECK(strlen(b) == 60); /* 15 of 4 bytes: a 16th would not fit in 64 with its end */
    CHECK(text_utf8_add(b, sizeof b, 20, "abcdef") && !strcmp(b + 60, "abc")); /* what fits */
    char c[8] = "ab";
    CHECK(!text_utf8_add(c, sizeof c, 20, "\b") && !text_utf8_add(c, sizeof c, 20, "\xd0") && !strcmp(c, "ab"));
    CHECK(!text_utf8_add(c, sizeof c, 20, "") && !strcmp(c, "ab"));
    char d[32] = "a name longer than it may"; /* (a name from elsewhere: nothing is added, nothing taken) */
    CHECK(!text_utf8_add(d, sizeof d, 20, "x") && strlen(d) == 25);
  }

  if (fails)
    return 1;
  printf("textcase: all checks passed\n");
  return 0;
}
