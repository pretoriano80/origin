/* tests/pointclip: a TV with a pointer (LG's Magic Remote), a grid scrolled up under the filters above it. The grid is
   drawn inside a clip that begins under the filters; a click on a filter acts on the filter, not on the poster that
   is behind it and not seen. core/hit.c is built as it is; the drawing is stubbed. */
#include "core/hit.h"
#include <stdio.h>

static int fails;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                    \
    }                                             \
  } while (0)

static int clip;
int form_touch(void) {
  return 0;
}
void gfx_xform_point(float *x, float *y) {
  (void)x;
  (void)y;
}
int gfx_mirrored(void) {
  return 0;
}
void gfx_mirror_span(float *x0, float *x1) {
  (void)x0;
  (void)x1;
}
int gfx_clip_get(float *x, float *y, float *w, float *h) { /* the grid's: from 200 down */
  *x = 34;
  *y = 200;
  *w = 1886;
  *h = 880;
  return clip;
}
static void filter(int a, int b) {
  (void)a;
  (void)b;
}
static void poster(int a, int b) {
  (void)a;
  (void)b;
}

int main(void) {
  hit_begin();
  clip = 0;
  hit_act(100, 120, 200, 60, filter, 1, 0);
  hit_text_last();
  clip = 1;
  hit_add(80, 40, 220, 155, poster, NULL, 0, 0); /* a row scrolled wholly under the filters */
  hit_peek_last(); /* (said of the one just left out: not of the filter before it) */
  hit_add(80, 100, 220, 330, poster, NULL, 1, 0); /* a row half under them */
  hit_add(400, 500, 220, 330, poster, NULL, 2, 0);
  clip = 0;

  const Hit *h = hit_at(200, 150);
  CHECK(h && h->act == filter && h->text && !h->peek);
  h = hit_at(200, 199);
  CHECK(!h || h->focus != poster);
  h = hit_at(200, 210); /* the part that is seen still takes the click */
  CHECK(h && h->focus == poster && h->a == 1);
  h = hit_at(410, 510);
  CHECK(h && h->a == 2);
  CHECK(hit_count() == 3);

  /* what is meant for the whole screen is not cut (a panel's shield) */
  hit_begin();
  clip = 1;
  hit_shield(0, 0, 1920, 1080);
  CHECK(hit_at(200, 100) != NULL);
  printf(fails ? "pointclip: %d FAILED\n" : "pointclip: ok\n", fails);
  return fails != 0;
}
