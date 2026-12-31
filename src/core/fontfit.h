/* The size of a font that stands in for another. libass, as Windows does, takes a line's size for the height of the
   whole font (OS/2 usWinAscent + usWinDescent), so the letters come out the smaller, the taller the font says it is.
   Scripts are written for fonts like Arial (1.12 em); the app's own are 1.55 (Onest) and 2.17 (Noto Sans Arabic), and
   their letters were 28 % and 48 % smaller than the script asks for. fontfit gives the font, in memory, the height
   it should have. In a header of its own for tests/fontfit. */
#pragma once

/* d, n: a TrueType or OpenType file; up, down: the height over and under the base line, in em. 1 done, 0 not a font
   it knows (nothing is changed) */
static inline int fontfit(unsigned char *d, long n, float up, float down) {
  if (n < 12 || (d[0] == 't' && d[1] == 't')) /* (a collection has several) */
    return 0;
  long head = 0, os2 = 0;
  for (int i = 0, k = d[4] << 8 | d[5]; i < k && 12 + 16 * (i + 1) <= n; i++) {
    const unsigned char *t = d + 12 + 16 * i;
    long at = (long)t[8] << 24 | t[9] << 16 | t[10] << 8 | t[11];
    if (t[0] == 'h' && t[1] == 'e' && t[2] == 'a' && t[3] == 'd')
      head = at;
    else if (t[0] == 'O' && t[1] == 'S' && t[2] == '/' && t[3] == '2')
      os2 = at;
  }
  if (head <= 0 || os2 <= 0 || head > n - 20 || os2 > n - 78)
    return 0;
  int em = d[head + 18] << 8 | d[head + 19], a = (int)((float)em * up + 0.5f), b = (int)((float)em * down + 0.5f);
  if (em <= 0 || a <= 0 || b <= 0 || a > 32767 || b > 32767)
    return 0;
  d[os2 + 74] = (unsigned char)(a >> 8);
  d[os2 + 75] = (unsigned char)a;
  d[os2 + 76] = (unsigned char)(b >> 8);
  d[os2 + 77] = (unsigned char)b;
  return 1;
}
