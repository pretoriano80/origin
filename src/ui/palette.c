#include "ui/palette.h"
#include <math.h>
#include <string.h>

void rgb2hsl(float r, float g, float b, float *h, float *s, float *l) {
  r /= 255;
  g /= 255;
  b /= 255;
  float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), L = (mx + mn) / 2, d = mx - mn, H = 0, S = 0;
  if (d > 0) {
    S = d / (1 - fabsf(2 * L - 1));
    if (mx == r)
      H = fmodf((g - b) / d, 6);
    else if (mx == g)
      H = (b - r) / d + 2;
    else
      H = (r - g) / d + 4;
    H *= 60;
    if (H < 0)
      H += 360;
  }
  *h = H;
  *s = S > 1 ? 1 : S;
  *l = L;
}
static float f_(float n, float h, float s, float l) {
  float k = fmodf(n + h / 30, 12), a = s * fminf(l, 1 - l);
  return l - a * fmaxf(-1, fminf(fminf(k - 3, 9 - k), 1));
}
unsigned hsl2rgb(float h, float s, float l) {
  int r = (int)(f_(0, h, s, l) * 255 + 0.5f), g = (int)(f_(8, h, s, l) * 255 + 0.5f),
      b = (int)(f_(4, h, s, l) * 255 + 0.5f);
  return 0xff000000u | ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}
#define NBOX (19 * 6 * 2)
typedef struct {
  int n;
  double r, g, b;
} Box;
static int pick(Swatch *sw, int ns, int maxN, float ts, float tl, float minS, float maxS, float minL, float maxL,
                unsigned char *used, Swatch *out) {
  int best = -1;
  float bs = -1;
  for (int j = 0; j < ns; j++) {
    Swatch *w = &sw[j];
    if (used[j] || w->s < minS || w->s > maxS || w->l < minL || w->l > maxL)
      continue;
    float sc = (1 - fabsf(w->s - ts)) * 3 + (1 - fabsf(w->l - tl)) * 6.5f + ((float)w->n / maxN) * 2.2f;
    if (sc > bs) {
      bs = sc;
      best = j;
    }
  }
  if (best < 0) {
    out->ok = 0;
    return 0;
  }
  used[best] = 1;
  *out = sw[best];
  out->ok = 1;
  return 1;
}
void palette_of(const unsigned char *px, int w, int h, int alpha, int stride, Palette *out) {
  Box box[NBOX];
  memset(box, 0, sizeof box);
  int n = 0;
  if (stride < 1)
    stride = 1;
  for (int y = 0; y < h; y += stride)
    for (int x = 0; x < w; x += stride) {
      const unsigned char *p = px + ((size_t)y * w + x) * 4;
      if (alpha && p[3] < 200)
        continue;
      float H, S, L;
      rgb2hsl(p[0], p[1], p[2], &H, &S, &L);
      if (L < 0.06f || L > 0.97f)
        continue;
      n++;
      int hb = S < 0.12f ? 18 : (int)(H / 20), lb = (int)(L * 5), sb = S < 0.4f ? 0 : 1;
      if (hb > 18)
        hb = 18;
      if (lb > 5)
        lb = 5;
      Box *b = &box[(hb * 6 + lb) * 2 + sb];
      b->n++;
      b->r += p[0];
      b->g += p[1];
      b->b += p[2];
    }
  Swatch sw[NBOX];
  int ns = 0, maxN = 1;
  int minN = (int)(n * 0.006f);
  if (minN < 2)
    minN = 2;
  for (int i = 0; i < NBOX; i++) {
    if (box[i].n < minN)
      continue;
    Swatch *s = &sw[ns++];
    rgb2hsl((float)(box[i].r / box[i].n), (float)(box[i].g / box[i].n), (float)(box[i].b / box[i].n), &s->h, &s->s,
            &s->l);
    s->n = box[i].n;
    if (s->n > maxN)
      maxN = s->n;
  }
  unsigned char used[NBOX];
  memset(used, 0, sizeof used);
  memset(out, 0, sizeof *out);
  out->n = n;
  pick(sw, ns, maxN, 1, .5f, .35f, 1, .3f, .7f, used, &out->vibrant);
  pick(sw, ns, maxN, 1, .26f, .35f, 1, 0, .45f, used, &out->dark);
  pick(sw, ns, maxN, 1, .74f, .35f, 1, .55f, 1, used, &out->light);
  pick(sw, ns, maxN, .3f, .5f, 0, .4f, .3f, .7f, used, &out->muted);
  pick(sw, ns, maxN, .3f, .26f, 0, .4f, 0, .45f, used, &out->darkMuted);
}
/* The edge of the picture says whether it has a ground; the drawing's own outline (its pixels next to nothing) says
   whether it would be lost on a dark card: a black word with a red dot still needs the plate, a dark badge inside a
   white ring does not */
void logo_look(const unsigned char *px, int w, int h, LogoLook *out) {
  *out = (LogoLook){ .ground = LOGO_BARE };
  if (w < 3 || h < 3)
    return;
  int edge = 0, solid = 0, lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
  long sum[3] = { 0, 0, 0 };
  int sx = w > 64 ? w / 32 : 1, sy = h > 64 ? h / 32 : 1;
  for (int side = 0; side < 4; side++)
    for (int i = 0, n = side < 2 ? w : h; i < n; i += side < 2 ? sx : sy) {
      int x = side < 2 ? i : side == 2 ? 0 : w - 1, y = side == 0 ? 0 : side == 1 ? h - 1 : i;
      const unsigned char *p = px + ((size_t)y * w + x) * 4;
      edge++;
      if (p[3] < 200)
        continue;
      solid++;
      for (int c = 0; c < 3; c++) {
        sum[c] += p[c];
        lo[c] = p[c] < lo[c] ? p[c] : lo[c];
        hi[c] = p[c] > hi[c] ? p[c] : hi[c];
      }
    }
  if (solid * 10 >= edge * 9) {
    int even = hi[0] - lo[0] < 40 && hi[1] - lo[1] < 40 && hi[2] - lo[2] < 40;
    out->ground = even ? LOGO_OWN : LOGO_PICTURE;
    out->r = (unsigned char)(sum[0] / solid);
    out->g = (unsigned char)(sum[1] / solid);
    out->b = (unsigned char)(sum[2] / solid);
    return;
  }
  int st = 1, n = 0, dark = 0;
  while ((w / st) * (long)(h / st) > 40000)
    st++;
  for (int y = 1; y + 1 < h; y += st) {
    const unsigned char *row = px + (size_t)y * w * 4;
    for (int x = 1; x + 1 < w; x++) {
      const unsigned char *p = row + (size_t)x * 4;
      if (p[3] < 200)
        continue;
      int out4 = 0; /* (a soft edge: nothing within two pixels) */
      for (int d = 1; d <= 2 && !out4; d++)
        out4 = (x >= d && p[3 - 4 * d] < 60) || (x + d < w && p[3 + 4 * d] < 60) ||
               (y >= d && p[3 - (long)w * 4 * d] < 60) || (y + d < h && p[3 + (long)w * 4 * d] < 60);
      if (!out4)
        continue;
      n++;
      dark += p[0] * 299 + p[1] * 587 + p[2] * 114 < 62000;
    }
  }
  if (n && dark * 2 > n)
    out->ground = LOGO_LIGHT;
}
int logo_ink(unsigned char *px, int w, int h) {
  LogoLook l;
  logo_look(px, w, h, &l);
  if (l.ground != LOGO_LIGHT)
    return 0;
  long seen = 0, black = 0, n = (long)w * h;
  for (long i = 0; i < n; i++) {
    const unsigned char *p = px + i * 4;
    if (p[3] < 128)
      continue;
    int hi = p[0] > p[1] ? p[0] : p[1], lo = p[0] < p[1] ? p[0] : p[1];
    hi = p[2] > hi ? p[2] : hi;
    lo = p[2] < lo ? p[2] : lo;
    seen++;
    black += hi < 90 && hi - lo < 24;
  }
  if (black * 100 < seen * 97)
    return 0;
  for (long i = 0; i < n * 4; i += 4)
    px[i] = px[i + 1] = px[i + 2] = 245;
  return 1;
}
/* deep enough for white words over it, however bright the logo is */
unsigned logo_tint(const Palette *p) {
  const Swatch *s = p->vibrant.ok ? &p->vibrant : p->dark.ok ? &p->dark : p->light.ok ? &p->light : NULL;
  if (!s)
    return 0;
  float sat = s->s < .25f ? .25f : s->s > .62f ? .62f : s->s;
  return hsl2rgb(s->h, sat, .27f);
}
