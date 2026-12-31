/* A text cut to the size of its field ends with a whole character (#860). */
#include "core/utf8fit.h"
#include <stdio.h>
#include <stdlib.h>
static int fails;
static void is(size_t cap, const char *s, const char *want) {
  char *d = malloc(cap ? cap : 1); /* just the room there is: a write past it is seen by ASan */
  utf8_fit(d, cap, s);
  if (cap && strcmp(d, want)) {
    fails++;
    fprintf(stderr, "FAIL cap %zu: \"%s\", wanted \"%s\"\n", cap, d, want);
  }
  free(d);
}
#define FLAG "\xf0\x9f\x87\xb8" /* one half of a flag: four bytes */
static void ends(const char *s, const char *want) {
  char *d = strdup(s);
  utf8_end(d);
  if (strcmp(d, want))
    fails++, fprintf(stderr, "FAIL the end of \"%s\": \"%s\"\n", s, d);
  free(d);
}
int main(void) {
  is(4, "abc", "abc");
  is(4, "abcd", "abc");
  is(1, "abc", "");
  is(0, "abc", "");
  is(4, NULL, "");
  is(6, "a" FLAG, "a" FLAG); /* it just fits */
  for (size_t cap = 2; cap < 6; cap++)
    is(cap, "a" FLAG, "a");
  is(4, "a\xc3\xa9\xc3\xa9", "a\xc3\xa9"); /* e acute */
  is(5, "a\xe6\x97\xa5\xe6\x97\xa5", "a\xe6\x97\xa5"); /* a character of three bytes */
  is(6, "a\xe6\x97\xa5\xe6\x97\xa5", "a\xe6\x97\xa5");
  is(4, "\x80\x80\x80\x80\x80", "\x80\x80\x80"); /* no UTF-8: as it is */
  ends("", "");
  ends("abc", "abc");
  ends("a\xc3\xa9", "a\xc3\xa9");
  ends("a\xe6\x97\xa5", "a\xe6\x97\xa5");
  ends("a" FLAG, "a" FLAG);
  ends("a\xc3", "a");
  ends("a\xe6\x97", "a");
  ends("a\xe6", "a");
  ends("a\xf0\x9f\x87", "a");
  ends("\xf0", "");
  ends("\x80\x80\x80\x80", "\x80\x80\x80\x80"); /* no UTF-8: as it is */
  char big[1200] = "", d[512], same[12] = "ab" FLAG FLAG;
  while (strlen(big) < 1000)
    strcat(big, FLAG " / ");
  utf8_fit(d, sizeof d, big); /* the issue's own case: a description of 512 bytes */
  size_t n = strlen(d);
  if (n < 508 || n > 511 || strncmp(d, big, n) || ((unsigned char)big[n] & 0xc0) == 0x80)
    fails++, fprintf(stderr, "FAIL a long description: %zu bytes\n", n);
  utf8_fit(same, 9, same); /* onto itself */
  if (strcmp(same, "ab" FLAG))
    fails++, fprintf(stderr, "FAIL onto itself\n");
  fprintf(stderr, fails ? "%d FAILED\n" : "utf8fit: ok\n", fails);
  return fails != 0;
}
