#include "core/namecut.h"
#include <assert.h>

static float letters(const char *s) { /* every letter one wide */
  int n = 0;
  for (; *s; s++)
    n += ((unsigned char)*s & 0xc0) != 0x80;
  return (float)n;
}
static void is(const char *s, float room, const char *want) {
  int k = name_cut(s, room, letters);
  char t[NAMECUT_MAX + 8];
  if (!want) {
    assert(!k);
    return;
  }
  assert(k > 0);
  name_cut_text(s, k, t, sizeof t);
  assert(!strcmp(t, want) && letters(t) <= room);
}
int main(void) {
  is("English 2", 9, NULL); /* it fits */
  is("English 2", 8, "Engli\xe2\x80\xa6 2");
  is("English 12", 8, "Engl\xe2\x80\xa6 12");
  is("English", 4, NULL); /* no number: the usual cut */
  is("English2", 4, NULL);
  is("2012", 2, NULL);
  is(" 2", 1, NULL);
  is("", 1, NULL);
  is("English 2", 3, NULL); /* no room for a letter */
  is("English 2", 4, "E\xe2\x80\xa6 2");
  /* never inside a letter of two bytes */
  is("\xd0\x90\xd0\xbd\xd0\xb3\xd0\xbb 1", 5, "\xd0\x90\xd0\xbd\xe2\x80\xa6 1");
  /* no space left before the ellipsis */
  is("Portuguese (Brazil) 3", 14, "Portuguese\xe2\x80\xa6 3");
  char longest[NAMECUT_MAX];
  memset(longest, 'a', sizeof longest);
  memcpy(longest + sizeof longest - 4, " 12", 4);
  int k = name_cut(longest, 50, letters);
  assert(k == 46);

  puts("namecut ok");
  return 0;
}
