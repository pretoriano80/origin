/* tests/contain/contain_test.c : contain_on_plate (src/ui/img_contain.c): a logo whole on a light plate, never
 * stretched */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui/img_contain.h"

static int fails;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                    \
    }                                             \
  } while (0)

static unsigned char *solid(int w, int h, int r, int g, int b, int a) {
  unsigned char *p = malloc((size_t)w * h * 4);
  for (int i = 0; i < w * h; i++) {
    p[i * 4] = (unsigned char)r, p[i * 4 + 1] = (unsigned char)g, p[i * 4 + 2] = (unsigned char)b,
          p[i * 4 + 3] = (unsigned char)a;
  }
  return p;
}
static const unsigned char *px(const unsigned char *o, int bw, int x, int y) {
  return o + ((size_t)y * bw + x) * 4;
}
/* the bounding box of the pixels that are not the plate's colour (the logo) */
static int logo_box(const unsigned char *o, int bw, int bh, int *x0, int *y0, int *x1, int *y1) {
  *x0 = bw, *y0 = bh, *x1 = -1, *y1 = -1;
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      const unsigned char *p = px(o, bw, x, y);
      if (p[3] == 255 && p[0] < 100) {
        if (x < *x0)
          *x0 = x;
        if (x > *x1)
          *x1 = x;
        if (y < *y0)
          *y0 = y;
        if (y > *y1)
          *y1 = y;
      }
    }
  return *x1 >= 0;
}

int main(void) {
  /* a square black logo in a 16:9 tile: it stays square, centred above the band, off the edges */
  {
    int bw = 320, bh = 180, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    unsigned char *in = solid(100, 100, 0, 0, 0, 255);
    unsigned char *o = contain_on_plate(in, 100, 100, bw, bh);
    CHECK(o);
    CHECK(logo_box(o, bw, bh, &x0, &y0, &x1, &y1));
    int lw = x1 - x0 + 1, lh = y1 - y0 + 1, band = contain_band(bw, bh), pm = contain_margin(bw, bh);
    CHECK(band > 0);
    CHECK(lw >= lh - 1 && lw <= lh + 1); /* the aspect is kept */
    CHECK(x0 >= pm && x1 < bw - pm);
    CHECK(y0 >= pm && y1 < bh - band - pm + 1);
    CHECK(abs((x0 + x1) / 2 - bw / 2) <= 1); /* centred */
    CHECK(px(o, bw, 1, 1)[3] == 255 && px(o, bw, 1, 1)[0] > 200); /* the plate is opaque and light */
    CHECK(px(o, bw, bw / 2, bh - 2)[3] == 0); /* the band is clear */
    free(o);
    free(in);
  }
  /* a very wide logo: fills the width inside the margins, the height follows its aspect */
  {
    int bw = 320, bh = 180, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    unsigned char *in = solid(400, 40, 0, 0, 0, 255);
    unsigned char *o = contain_on_plate(in, 400, 40, bw, bh);
    CHECK(o && logo_box(o, bw, bh, &x0, &y0, &x1, &y1));
    int pm = contain_margin(bw, bh);
    CHECK(x1 - x0 + 1 >= bw - 2 * pm - 1);
    CHECK((x1 - x0 + 1) / (y1 - y0 + 1) >= 9 && (x1 - x0 + 1) / (y1 - y0 + 1) <= 11);
    free(o);
    free(in);
  }
  /* a tiny logo is not blown up past three times */
  {
    int bw = 320, bh = 180, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    unsigned char *in = solid(10, 10, 0, 0, 0, 255);
    unsigned char *o = contain_on_plate(in, 10, 10, bw, bh);
    CHECK(o && logo_box(o, bw, bh, &x0, &y0, &x1, &y1));
    CHECK(x1 - x0 + 1 <= 30 && x1 - x0 + 1 >= 28);
    free(o);
    free(in);
  }
  /* a white logo on a clear ground: a dark plate; a white picture without one keeps the light plate */
  {
    unsigned char *in = solid(100, 100, 255, 255, 255, 255);
    for (int y = 0; y < 100; y++)
      for (int x = 0; x < 100; x++)
        if ((x / 10 + y / 10) & 1)
          in[(y * 100 + x) * 4 + 3] = 0;
    unsigned char *o = contain_on_plate(in, 100, 100, 200, 200);
    CHECK(o && px(o, 200, 1, 1)[0] < 80 && px(o, 200, 1, 1)[3] == 255);
    free(o);
    for (int i = 0; i < 100 * 100; i++)
      in[i * 4 + 3] = 255;
    o = contain_on_plate(in, 100, 100, 200, 200);
    CHECK(o && px(o, 200, 1, 1)[0] > 200);
    free(o);
    free(in);
  }
  /* a poster-shaped box has no band: the plate fills it */
  {
    int bw = 200, bh = 300;
    unsigned char *in = solid(50, 50, 0, 0, 0, 255);
    unsigned char *o = contain_on_plate(in, 50, 50, bw, bh);
    CHECK(contain_band(bw, bh) == 0);
    CHECK(o && px(o, bw, bw / 2, bh - 1)[3] == 255);
    free(o);
    free(in);
  }
  /* a fully transparent logo leaves the plate alone (no dark rim, nothing drawn) */
  {
    int bw = 320, bh = 180, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    unsigned char *in = solid(64, 64, 0, 0, 0, 0);
    unsigned char *o = contain_on_plate(in, 64, 64, bw, bh);
    CHECK(o && !logo_box(o, bw, bh, &x0, &y0, &x1, &y1));
    free(o);
    free(in);
  }
  /* a logo with a transparent border: the border shows the plate, not black */
  {
    int bw = 320, bh = 180;
    unsigned char *in = solid(64, 64, 0, 0, 0, 0);
    for (int y = 16; y < 48; y++)
      for (int x = 16; x < 48; x++)
        memcpy(in + ((size_t)y * 64 + x) * 4, (unsigned char[]){ 200, 0, 0, 255 }, 4);
    unsigned char *o = contain_on_plate(in, 64, 64, bw, bh);
    CHECK(o);
    const unsigned char *c = px(o, bw, bw / 2, (bh - contain_band(bw, bh)) / 2);
    CHECK(c[0] > 150 && c[1] < 60); /* the red core */
    int pm = contain_margin(bw, bh);
    const unsigned char *e =
        px(o, bw, bw / 2 - 40, pm + 2); /* near the logo's top-left transparent border, still on the plate */
    CHECK(e[0] > 200 && e[1] > 200);
    free(o);
    free(in);
  }
  CHECK(!contain_on_plate(NULL, 1, 1, 10, 10));
  CHECK(!contain_on_plate((const unsigned char *)"abcd", 0, 1, 10, 10));
  if (fails) {
    printf("%d failed\n", fails);
    return 1;
  }
  return 0;
}
