/* ui/assflat.h: libass's images laid over one another */
#include "ui/assflat.h"
#include <stdio.h>
#include <string.h>
static int fails;
static void is(const char *what, const unsigned char *p, int r, int g, int b, int a) {
  int ok = abs(p[0] - r) <= 1 && abs(p[1] - g) <= 1 && abs(p[2] - b) <= 1 && abs(p[3] - a) <= 1;
  printf("%s %s", ok ? "ok  " : "FAIL", what);
  if (!ok)
    printf(": %d %d %d %d, not %d %d %d %d", p[0], p[1], p[2], p[3], r, g, b, a);
  printf("\n");
  fails += !ok;
}
int main(void) {
  enum { W = 8, H = 4 };
  unsigned char full[3 * 5], half[3 * 5];
  memset(full, 255, sizeof full);
  memset(half, 128, sizeof half);
  /* red over all of 0..2, 0..2; blue at half from 1, 1 on; one that begins outside, and one that ends outside */
  ASS_Image out = { .w = 3, .h = 3, .stride = 5, .bitmap = full, .color = 0x00FF0000, .dst_x = 6, .dst_y = 2 };
  ASS_Image in = {
    .w = 3, .h = 3, .stride = 5, .bitmap = full, .color = 0x00FF0080, .dst_x = -2, .dst_y = -2, .next = &out
  };
  ASS_Image blue = {
    .w = 3, .h = 3, .stride = 5, .bitmap = half, .color = 0x0000FF00, .dst_x = 1, .dst_y = 1, .next = &in
  };
  ASS_Image red = {
    .w = 3, .h = 3, .stride = 5, .bitmap = full, .color = 0xFF000000, .dst_x = 0, .dst_y = 0, .next = &blue
  };
  unsigned char *p = assflat(&red, W, H);
  if (!p)
    return 1;
#define AT(x, y) (p + ((y) * W + (x)) * 4)
  is("what covers all is its own colour", AT(2, 0), 255, 0, 0, 255);
  is("half over it mixes the two", AT(1, 1), 127, 0, 128, 255);
  is("half over nothing keeps its colour, and lets half through", AT(3, 3), 0, 0, 255, 128);
  is("an image's own transparency counts", AT(0, 0), 128, 127, 0, 255);
  is("one that ends outside is cut", AT(7, 3), 0, 255, 0, 255);
  is("nothing is nothing", AT(5, 0), 0, 0, 0, 0);
  fails += assflat_px(&red) != 36;
  free(p);
  printf(fails ? "flat frame: FAILED\n" : "flat frame: all passed\n");
  return fails != 0;
}
