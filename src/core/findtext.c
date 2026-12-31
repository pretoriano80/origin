#include "core/findtext.h"
#include "ui/textcase.h"
#include <string.h>

/* U+00E0..U+017F without their accents ('.': none of its own, two letters or a sign) */
static const char LATIN1[] = "aaaaaa.ceeeeiiiidnooooo.ouuuuy.y";
static const char LATINA[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii..jjkkkllllllllllnnnnnnnnnoooooo.."
                             "rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
_Static_assert(sizeof LATIN1 == 0x20 + 1 && sizeof LATINA == 0x80 + 1, "a letter for each");

/* c as one or two plain ASCII letters in t, else 0 and *cp the letter to compare by (0: leaves nothing) */
static int latin_more(unsigned c) { /* beyond U+017F: the plain letter of Romanian and Vietnamese, 0 for none */
  static const struct {
    unsigned short from, to;
    char l;
  } R[] = { { 0x1A0, 0x1A1, 'o' },   { 0x1AF, 0x1B0, 'u' },   { 0x218, 0x219, 's' },   { 0x21A, 0x21B, 't' },
            { 0x1EA0, 0x1EB7, 'a' }, { 0x1EB8, 0x1EC7, 'e' }, { 0x1EC8, 0x1ECB, 'i' }, { 0x1ECC, 0x1EE3, 'o' },
            { 0x1EE4, 0x1EF1, 'u' }, { 0x1EF2, 0x1EF9, 'y' } };
  for (size_t i = 0; i < sizeof R / sizeof *R; i++)
    if (c >= R[i].from && c <= R[i].to)
      return R[i].l;
  return 0;
}
static unsigned greek_plain(unsigned c) { /* without its accent */
  static const unsigned short G[][2] = { { 0x386, 0x3B1 }, { 0x388, 0x3B5 }, { 0x389, 0x3B7 }, { 0x38A, 0x3B9 },
                                         { 0x38C, 0x3BF }, { 0x38E, 0x3C5 }, { 0x38F, 0x3C9 }, { 0x390, 0x3B9 },
                                         { 0x3AA, 0x3B9 }, { 0x3AB, 0x3C5 }, { 0x3AC, 0x3B1 }, { 0x3AD, 0x3B5 },
                                         { 0x3AE, 0x3B7 }, { 0x3AF, 0x3B9 }, { 0x3B0, 0x3C5 }, { 0x3C2, 0x3C3 },
                                         { 0x3CA, 0x3B9 }, { 0x3CB, 0x3C5 }, { 0x3CC, 0x3BF }, { 0x3CD, 0x3C5 },
                                         { 0x3CE, 0x3C9 } };
  for (size_t i = 0; i < sizeof G / sizeof *G; i++)
    if (c == G[i][0])
      return G[i][1];
  return c;
}
static int plain(unsigned c, char t[2], unsigned *cp) {
  if (c >= 'A' && c <= 'Z')
    c += 32;
  if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
    c += 0x20;
  *cp = c;
  if (c < 0x80) {
    t[0] = (char)c;
    return 1;
  }
  const char *two = c == 0xDF ? "ss" : c == 0xE6 ? "ae" : c == 0xFE ? "th" : c == 0x152 || c == 0x153 ? "oe" : NULL;
  if (two) {
    memcpy(t, two, 2);
    return 2;
  }
  t[0] = c >= 0xE0 && c <= 0xFF ? LATIN1[c - 0xE0] : c >= 0x100 && c <= 0x17F ? LATINA[c - 0x100] : '.';
  if (t[0] != '.')
    return 1;
  if ((c >= 0x660 && c <= 0x669) || (c >= 0x6F0 && c <= 0x6F9)) /* the digits of Arabic and Persian keyboards */
    t[0] = (char)('0' + (c & 15));
  else
    t[0] = (char)latin_more(c);
  if (t[0])
    return 1;
  if (c >= 0x410 && c <= 0x42F)
    c += 0x20;
  else if (c >= 0x400 && c <= 0x40F)
    c += 0x50;
  else if (c >= 0x391 && c <= 0x3A9)
    c += 0x20;
  if (c >= 0x386 && c <= 0x3CE)
    c = greek_plain(c);
  if (c == 0x490 || c == 0x491) /* the Ukrainian g with its upturn */
    c = 0x433;
  if (c == 0x451) /* ё is mostly typed as е */
    c = 0x435;
  if (c == 0x622 || c == 0x623 || c == 0x625) /* an alef with its hamza or madda */
    c = 0x627;
  if (c == 0x649)
    c = 0x64A;
  if (c == 0x629)
    c = 0x647;
  if ((c >= 0x300 && c <= 0x36F) || c == 0x640 || (c >= 0x64B && c <= 0x652)) /* marks over letters, a long line */
    c = 0;
  *cp = c;
  return 0;
}
static int sign(unsigned c) { /* between words: not a letter or a digit (above ASCII: the usual punctuation) */
  if (c < 0x80)
    return !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'));
  return c < 0xC0 || c == 0xD7 || c == 0xF7 || (c >= 0x2000 && c <= 0x2BFF) || c == 0x60C || c == 0x61B || c == 0x61F ||
         (c >= 0x3000 && c <= 0x303F);
}
static void fold(const char *s, char *out, size_t cap, int signs) {
  size_t o = 0;
  int n = (int)strlen(s), i = 0;
  if (!cap)
    return;
  while (i < n) {
    int d = text_utf8_decode((const unsigned char *)s, n, &i);
    char t[4];
    unsigned cp;
    if (d < 0)
      continue;
    int k = plain((unsigned)d, t, &cp);
    if (!k && !cp)
      continue;
    if (sign(k ? (unsigned char)t[0] : cp) && !(signs && k && strchr("+#&", t[0]))) {
      if (o && out[o - 1] != ' ' && o + 1 < cap)
        out[o++] = ' ';
      continue;
    }
    if (!k) {
      if (cp < 0x800) {
        t[k++] = (char)(0xC0 | cp >> 6);
      } else {
        if (cp >= 0x10000) {
          t[k++] = (char)(0xF0 | cp >> 18);
          t[k++] = (char)(0x80 | (cp >> 12 & 63));
        } else
          t[k++] = (char)(0xE0 | cp >> 12);
        t[k++] = (char)(0x80 | (cp >> 6 & 63));
      }
      t[k++] = (char)(0x80 | (cp & 63));
    }
    if (!o && cap > 1)
      out[o++] = ' ';
    if (o + (size_t)k + 1 >= cap) /* (room for the last space) */
      break;
    memcpy(out + o, t, (size_t)k);
    o += (size_t)k;
  }
  if (o && out[o - 1] != ' ' && o + 1 < cap)
    out[o++] = ' ';
  out[o] = 0;
}
void find_fold(const char *s, char *out, size_t cap) {
  fold(s, out, cap, 0);
}
void find_fold_for(const char *typed, const char *s, char *out, size_t cap) {
  fold(s, out, cap, strpbrk(typed, "+#&") != NULL);
}
int find_in(const char *text, const char *typed) {
  char t[512], q[256], *w = q;
  find_fold_for(typed, typed, q, sizeof q);
  while (*w == ' ')
    w++;
  size_t n = strlen(w);
  while (n && w[n - 1] == ' ')
    w[--n] = 0;
  if (!n)
    return strstr(text, typed) != NULL;
  find_fold_for(typed, text, t, sizeof t);
  return strstr(t, w) != NULL;
}

static int in(const char *text, const char *word, size_t n) { /* word: its space first. 2 begins a word, 1 inside one */
  size_t len = strlen(text);
  int r = 0;
  for (size_t i = 0; i + n <= len; i++) {
    if (!memcmp(text + i, word, n))
      return 2;
    if (!r && n > 1 && !memcmp(text + i, word + 1, n - 1))
      r = 1;
  }
  return r || (len >= n - 1 && !memcmp(text + len - (n - 1), word + 1, n - 1));
}
int find_score(const char *query, const char *name, const char *more) {
  int score = 0;
  for (const char *w = query; *w == ' ' && w[1];) {
    size_t n = 1 + strcspn(w + 1, " "), letters = 0;
    for (size_t i = 1; i < n; i++)
      letters += ((unsigned char)w[i] & 0xC0) != 0x80;
    int a = in(name, w, n), b = in(more, w, n);
    if (letters < 3) { /* one or two letters are inside nearly every text */
      a = a == 2 ? 2 : 0;
      b = b == 2 ? 2 : 0;
    }
    if (!a && !b)
      return 0;
    score += a == 2 ? 6 : a ? 4 : b == 2 ? 2 : 1;
    w += n;
  }
  size_t q = strlen(query);
  if (score && q > 1) { /* the name itself, or its beginning */
    if (!strcmp(query, name))
      score += 6;
    else if (!strncmp(query, name, q - 1))
      score += 3;
  }
  return score;
}
