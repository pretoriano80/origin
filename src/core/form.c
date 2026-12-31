#include "core/form.h"
#include "platform/plat.h"
#include "ui/gfx.h"
#include <stdlib.h>
#include <string.h>

static int formRead, touch, tablet;
static float density, textK = 1;
#if SB_SYSTEM_DENSITY
static float systemD;
#endif
/* the system's text size (Android's font size, iOS's Text Size; SB_FONTSCALE on the desktop preview) on a phone or a
   tablet: a dp is that much larger, so everything grows together, as the system's own display zoom does. 1 to 1.3: a
   smaller size would shrink the touch targets, and at 1.3 a 360 dp phone still gets about 280 dp for the pages */
static float text_k(void) {
  if (!touch)
    return 1;
  const char *s = getenv("SB_FONTSCALE");
#if SB_SYSTEM_TEXT_SCALE
  float k = s ? (float)atof(s) : plat_text_scale();
#else
  float k = s ? (float)atof(s) : 1;
#endif
  k = k < 1 ? 1 : k > 1.3f ? 1.3f : k;
  return (int)(k * 100 + 0.5f) / 100.0f; /* (whole percent: a float read again compares equal) */
}
/* the system's display size: 1 when it is another than when it was last asked */
static int density_changed(void) {
#if SB_SYSTEM_DENSITY
  float d = plat_density(), was = systemD;
  if (d <= 0.3f || d == was)
    return 0;
  systemD = d;
  if (was > 0) {
    density = d;
    return 1;
  }
#endif
  return 0;
}
static void form_read(void) {
  if (formRead)
    return;
  formRead = 1;
  const char *f = getenv("SB_FORM");
  touch = f && (!strcmp(f, "phone") || !strcmp(f, "tablet"));
  tablet = f && !strcmp(f, "tablet");
  const char *d = getenv("SB_DENSITY");
  density = d ? (float)atof(d) : 0;
  textK = text_k();
  if (touch)
    density_changed();
}
int form_touch(void) {
  form_read();
  return touch;
}
int form_tablet(void) {
  form_read();
  return tablet;
}
float form_density(void) {
  form_read();
  return (density > 0.3f ? density : 1.0f) * textK;
}
int form_text_scale_changed(void) {
  form_read();
  int d = touch && density_changed();
  float k = text_k();
  if (k == textK)
    return d;
  textK = k;
  return 1;
}
void form_set_density(float d) {
  form_read();
  if (d > 0.3f && !getenv("SB_DENSITY"))
    density = d;
}

static int safePx[4], safeAsked;
static unsigned safeFrame;
void form_safe_refresh(void) {
  safeAsked = 0;
}
void form_safe(float *top, float *bottom, float *left, float *right) {
  unsigned fr = gfx_frame();
  if (!safeAsked || fr - safeFrame > 30) {
    safeAsked = 1;
    safeFrame = fr;
    plat_safe_area(&safePx[0], &safePx[1], &safePx[2], &safePx[3]);
  }
  float s = gfx_scale();
  if (s <= 0)
    s = 1;
  *top = safePx[0] / s;
  *bottom = safePx[1] / s;
  *left = safePx[2] / s;
  *right = safePx[3] / s;
}
