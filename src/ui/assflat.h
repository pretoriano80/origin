/* A frame of styled subtitles as one picture: libass's images laid over one another on nothing, as RGBA with the
   colours not multiplied by the alpha (what gfx_image draws). For signs too large for the shared pages (ui/atlas.h) */
#ifndef SB_ASSFLAT_H
#define SB_ASSFLAT_H
#include "libass/ass.h"
#include <stdlib.h>
static inline long long assflat_px(const ASS_Image *im) { /* what the images take, one beside the other */
  long long n = 0;
  for (; im; im = im->next)
    n += (long long)im->w * im->h;
  return n;
}
static inline int assflat_div255(int v) {
  v += 128;
  return (v + (v >> 8)) >> 8;
}
static inline unsigned char *assflat(const ASS_Image *im, int fw, int fh) { /* malloc'd, fw * fh * 4; NULL no memory */
  unsigned char *o = calloc((size_t)fw * fh, 4);
  if (!o)
    return NULL;
  for (; im; im = im->next) {
    int r = im->color >> 24, g = im->color >> 16 & 255, b = im->color >> 8 & 255, op = 255 - (int)(im->color & 255);
    int x0 = im->dst_x < 0 ? -im->dst_x : 0, x1 = im->w < fw - im->dst_x ? im->w : fw - im->dst_x;
    int y0 = im->dst_y < 0 ? -im->dst_y : 0, y1 = im->h < fh - im->dst_y ? im->h : fh - im->dst_y;
    for (int y = y0; y < y1 && op; y++) {
      const unsigned char *s = im->bitmap + (size_t)y * im->stride;
      unsigned char *d = o + ((size_t)(im->dst_y + y) * fw + im->dst_x + x0) * 4;
      for (int x = x0; x < x1; x++, d += 4) {
        int a = s[x];
        if (!a)
          continue;
        if (op != 255)
          a = assflat_div255(a * op);
        int k = 255 - a;
        d[0] = (unsigned char)assflat_div255(r * a + d[0] * k);
        d[1] = (unsigned char)assflat_div255(g * a + d[1] * k);
        d[2] = (unsigned char)assflat_div255(b * a + d[2] * k);
        d[3] = (unsigned char)(a + assflat_div255(d[3] * k));
      }
    }
  }
  for (unsigned char *d = o, *end = o + (size_t)fw * fh * 4; d < end; d += 4)
    if (d[3] && d[3] < 255)
      for (int c = 0; c < 3; c++) {
        int v = (d[c] * 255 + d[3] / 2) / d[3];
        d[c] = (unsigned char)(v < 255 ? v : 255);
      }
  return o;
}
#endif
