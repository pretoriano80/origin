#include <math.h>
#include <stdlib.h>
#include "ui/img_contain.h"

/* a contained logo sits on a light plate. A wide card (the open one, a landscape row) keeps a band at its foot for the
   title and the progress line, so the plate and the logo stay above it; the inner margin keeps a logo off the edges */
#define PLATE_R 244
#define PLATE_G 244
#define PLATE_B 246
/* a white logo on a clear ground would be lost on it: that one gets a dark plate */
#define DARK_R 40
#define DARK_G 40
#define DARK_B 45
static int logo_is_white(const unsigned char *px, long n) {
  long seen = 0, light = 0;
  for (long i = 0; i < n; i++, px += 4)
    if (px[3] >= 128) {
      seen++;
      light += px[0] * 3 + px[1] * 6 + px[2] > 2050; /* (of 2550) */
    }
  return seen && seen < n - n / 10 && light * 100 >= seen * 85;
}
int contain_band(int w, int h) {
  return w * 10 >= h * 13 ? (int)(h * 0.32f + 0.5f) : 0;
}
int contain_margin(int w, int h) {
  return (int)((w < h ? w : h) * 0.11f + 0.5f);
}
/* contain (a logo): the colour weighted by its alpha so a transparent border leaves no dark or light rim; a
   shrink is the area average, a growth (never past 3x) is bilinear, not repeated pixels */
static unsigned char *contain_scale(const unsigned char *src, int w, int h, int nw, int nh) {
  unsigned char *out = malloc((size_t)nw * nh * 4);
  if (!out)
    return NULL;
  float fx = (float)w / nw, fy = (float)h / nh;
  for (int y = 0; y < nh; y++)
    for (int x = 0; x < nw; x++) {
      float r = 0, g = 0, b = 0, a = 0, n = 0;
      float sx0, sx1, sy0, sy1;
      if (fx > 1 || fy > 1) { /* the source span of this pixel */
        sx0 = x * fx, sx1 = (x + 1) * fx, sy0 = y * fy, sy1 = (y + 1) * fy;
      } else { /* bilinear: the 2x2 around the pixel's centre */
        float cx = (x + 0.5f) * fx - 0.5f, cy = (y + 0.5f) * fy - 0.5f;
        int x0 = (int)floorf(cx), y0 = (int)floorf(cy);
        float tx = cx - x0, ty = cy - y0;
        for (int j = 0; j < 2; j++)
          for (int i = 0; i < 2; i++) {
            int xx = x0 + i, yy = y0 + j;
            xx = xx < 0 ? 0 : xx >= w ? w - 1 : xx;
            yy = yy < 0 ? 0 : yy >= h ? h - 1 : yy;
            const unsigned char *p = src + ((size_t)yy * w + xx) * 4;
            float k = (i ? tx : 1 - tx) * (j ? ty : 1 - ty), pa = p[3] * k;
            r += p[0] * pa;
            g += p[1] * pa;
            b += p[2] * pa;
            a += pa;
          }
        unsigned char *o = out + ((size_t)y * nw + x) * 4;
        if (a > 0.001f) {
          o[0] = (unsigned char)(r / a + 0.5f);
          o[1] = (unsigned char)(g / a + 0.5f);
          o[2] = (unsigned char)(b / a + 0.5f);
        } else
          o[0] = o[1] = o[2] = 0;
        o[3] = (unsigned char)(a + 0.5f);
        continue;
      }
      int x0 = (int)sx0, x1 = (int)ceilf(sx1), y0 = (int)sy0, y1 = (int)ceilf(sy1);
      x1 = x1 > w ? w : x1 <= x0 ? x0 + 1 : x1;
      y1 = y1 > h ? h : y1 <= y0 ? y0 + 1 : y1;
      for (int yy = y0; yy < y1 && yy < h; yy++)
        for (int xx = x0; xx < x1 && xx < w; xx++) {
          const unsigned char *p = src + ((size_t)yy * w + xx) * 4;
          float pa = (float)p[3];
          r += p[0] * pa;
          g += p[1] * pa;
          b += p[2] * pa;
          a += pa;
          n++;
        }
      unsigned char *o = out + ((size_t)y * nw + x) * 4;
      if (a > 0.001f) {
        o[0] = (unsigned char)(r / a + 0.5f);
        o[1] = (unsigned char)(g / a + 0.5f);
        o[2] = (unsigned char)(b / a + 0.5f);
        o[3] = (unsigned char)(a / (n ? n : 1) + 0.5f);
      } else
        o[0] = o[1] = o[2] = o[3] = 0;
    }
  return out;
}
/* the plate fills the box (a wide one: the part above its text band, the band stays transparent for the card's own
   surface); the logo is centred in it with an inner margin, never more than three times its own pixels (past that a
   small logo only turns to blocks) */
unsigned char *contain_on_plate(const unsigned char *px, int w, int h, int boxw, int boxh) {
  if (!px || w < 1 || h < 1 || boxw < 1 || boxh < 1)
    return NULL;
  int band = contain_band(boxw, boxh), pm = contain_margin(boxw, boxh);
  int aw = boxw - 2 * pm, ah = boxh - band - 2 * pm;
  if (aw < 1)
    aw = 1;
  if (ah < 1)
    ah = 1;
  float sc = (float)aw / w < (float)ah / h ? (float)aw / w : (float)ah / h;
  if (sc > 3.0f)
    sc = 3.0f;
  int dw = (int)(w * sc + 0.5f), dh = (int)(h * sc + 0.5f);
  dw = dw < 1 ? 1 : dw > aw ? aw : dw;
  dh = dh < 1 ? 1 : dh > ah ? ah : dh;
  unsigned char *in = contain_scale(px, w, h, dw, dh);
  if (!in)
    return NULL;
  unsigned char *out = calloc((size_t)boxw * boxh, 4);
  if (out) {
    int dark = logo_is_white(in, (long)dw * dh);
    for (long i = 0, n = (long)boxw * (boxh - band); i < n; i++) {
      out[i * 4] = dark ? DARK_R : PLATE_R;
      out[i * 4 + 1] = dark ? DARK_G : PLATE_G;
      out[i * 4 + 2] = dark ? DARK_B : PLATE_B;
      out[i * 4 + 3] = 255;
    }
    int ox = (boxw - dw) / 2, oy = (boxh - band - dh) / 2;
    for (int y = 0; y < dh; y++)
      for (int x = 0; x < dw; x++) {
        const unsigned char *p = in + ((size_t)y * dw + x) * 4;
        unsigned char *o = out + ((size_t)(oy + y) * boxw + ox + x) * 4;
        int a = p[3];
        for (int c = 0; c < 3; c++)
          o[c] = (unsigned char)((p[c] * a + o[c] * (255 - a) + 127) / 255);
      }
  }
  free(in);
  return out;
}
