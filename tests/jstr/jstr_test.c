/* Titles as Java gets them: UTF-8 to UTF-16, with emoji, cut texts and bytes that are not UTF-8. */
#include "platform/android/utf16.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails;
static void is(const char *s, int n, const uint16_t *want) {
  uint16_t *o = malloc((strlen(s) ? strlen(s) : 1) * sizeof *o); /* just the room asked for: more is seen by ASan */
  size_t got = utf8_to_16(s, o);
  if (got != (size_t)n || memcmp(o, want, got * sizeof *o)) {
    fails++;
    fprintf(stderr, "FAIL \"%s\": %zu units, %d wanted\n", s, got, n);
  }
  free(o);
}
#define IS(s, ...) is(s, sizeof((uint16_t[]){ __VA_ARGS__ }) / 2, (uint16_t[]){ __VA_ARGS__ })
int main(void) {
  is("", 0, (uint16_t[]){ 0 });
  IS("Up", 'U', 'p');
  IS("\xc3\xa9\xe6\x97\xa5", 0xe9, 0x65e5);
  IS("a\xf0\x9f\x8d\xbf!", 'a', 0xd83c, 0xdf7f, '!'); /* popcorn */
  IS("\xf4\x8f\xbf\xbf", 0xdbff, 0xdfff); /* the last character there is */
  IS("a\xf0\x9f\x8d", 'a', 0xfffd); /* cut */
  IS("\xe6\x97x", 0xfffd, 'x'); /* cut, then a letter */
  IS("\xff\x80z", 0xfffd, 0xfffd, 'z'); /* never UTF-8 */
  IS("\xc0\xaf", 0xfffd, 0xfffd); /* too long a form */
  IS("\xe0\x80\xaf", 0xfffd); /* the same in three bytes */
  IS("\xed\xa0\xbc", 0xfffd); /* half a pair: Java's own form */
  IS("\xf5\x80", 0xfffd, 0xfffd);
  srand(3);
  for (int k = 0; k < 200000; k++) {
    char s[13];
    int n = rand() % 12;
    for (int i = 0; i < n; i++)
      s[i] = (char)(rand() % 3 ? 0x80 + rand() % 128 : 1 + rand() % 255);
    s[n] = 0;
    uint16_t *o = malloc((strlen(s) ? strlen(s) : 1) * sizeof *o);
    utf8_to_16(s, o);
    free(o);
  }
  fprintf(stderr, fails ? "%d FAILED\n" : "jstr: ok\n", fails);
  return fails != 0;
}
