/* Colours of a picture: pixels grouped into hue/lightness/saturation boxes, the best swatch of
   each kind picked (vibrant, dark, light, muted, dark muted). The dynamic accent comes from it. */
#ifndef SB_PALETTE_H
#define SB_PALETTE_H
typedef struct {
  float h, s, l;
  int n;
  int ok;
} Swatch;
typedef struct {
  Swatch vibrant, dark, light, muted, darkMuted;
  int n;
} Palette;
/* rgba pixels; alpha = ignore transparent pixels (logos); stride = sample every n-th pixel */
void palette_of(const unsigned char *px, int w, int h, int alpha, int stride, Palette *out);
/* What a logo needs behind it to be read on a dark card, from its pixels */
enum {
  LOGO_BARE, /* transparent around it and light or coloured enough: the card's own colour */
  LOGO_LIGHT, /* transparent around it and dark: a light plate */
  LOGO_OWN, /* on a ground of its own of one colour (r, g, b): that colour goes on around it */
  LOGO_PICTURE /* a whole picture */
};
typedef struct {
  unsigned char ground, r, g, b;
  unsigned tint; /* the card's colour that goes with it, 0xffRRGGBB (0: it has no colour of its own) */
} LogoLook;
unsigned logo_tint(const Palette *p);
void logo_look(const unsigned char *px, int w, int h, LogoLook *out);
/* a black logo on a clear ground, which the app's dark pages would hide, made white in place. 1 when it was one: all of
   it black or dark grey, no colour in it */
int logo_ink(unsigned char *px, int w, int h);
void rgb2hsl(float r, float g, float b, float *h, float *s, float *l);
unsigned hsl2rgb(float h, float s, float l); /* 0xffRRGGBB */
#endif
