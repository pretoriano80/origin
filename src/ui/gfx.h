/* The renderer: screens draw in layout units, normally 1920x1080; Windows expands that space
   for other window shapes. Quads are batched into one stream per shader
   (shapes with rounded corners and soft edges, textured quads, text) and flushed when the
   shader, texture or clip changes. Only GLES2-level GL is used, so the same code runs on the TV
   (GLES2) and the Mac preview (OpenGL 2.1). */
#ifndef SB_GFX_H
#define SB_GFX_H
#include <stdint.h>
#include "ui/gl.h"

#if SB_ADAPTIVE_LAYOUT
extern float gfx_layout_w, gfx_layout_h;
#define SB_W gfx_layout_w
#define SB_H gfx_layout_h
void gfx_touch_layout(float density); /* phones: layout units become dp (0: the 16:9 design again, as for a film) */
void gfx_film_layout(
    float designW); /* phones, a film: a canvas that wide (0: the 16:9 design, widened to the surface) */
float gfx_touch_dp(void); /* the density in use, 0 when the canvas is the 16:9 design */
void gfx_set_ui_zoom(float z); /* a desktop's Interface size: 1 as designed, 0.7 = everything 70 % as large */
#else
static inline void gfx_set_ui_zoom(float z) {
  (void)z;
}
static inline void gfx_touch_layout(float density) {
  (void)density;
}
static inline void gfx_film_layout(float designW) {
  (void)designW;
}
static inline float gfx_touch_dp(void) {
  return 0;
}
#define SB_W 1920.0f
#define SB_H 1080.0f
#endif
#if SB_SCREEN_FIT
void gfx_set_screen_fit(float k); /* a TV that cuts its edges off: everything drawn k of the screen in from each side */
/* a layout rectangle as the video plane, which spans the whole screen, must get it */
void gfx_layout_to_panel(float *x, float *y, float *w, float *h);
#else
static inline void gfx_set_screen_fit(float k) {
  (void)k;
}
static inline void gfx_layout_to_panel(float *x, float *y, float *w, float *h) {
  (void)x, (void)y, (void)w, (void)h;
}
#endif

/* colours are 0xAARRGGBB */
#define RGBA(r, g, b, a) ((uint32_t)(((a) & 255u) << 24 | ((r) & 255) << 16 | ((g) & 255) << 8 | ((b) & 255)))
#define RGB(r, g, b) RGBA(r, g, b, 255)
#define WHITE_A(a) RGBA(255, 255, 255, (a))
#define BLACK_A(a) RGBA(0, 0, 0, (a))
static inline uint32_t col_alpha(uint32_t c, float k) { /* multiply the alpha */
  float a = ((c >> 24) & 255) * k;
  if (a < 0)
    a = 0;
  if (a > 255)
    a = 255;
  return (c & 0x00ffffffu) | ((uint32_t)(a + 0.5f) << 24);
}
static inline uint32_t col_mix(uint32_t a, uint32_t b, float t) {
  uint32_t o = 0;
  for (int s = 0; s < 32; s += 8) {
    float x = (a >> s) & 255, y = (b >> s) & 255;
    o |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
  }
  return o;
}

typedef struct {
  float x, y, w, h;
} SbRect;
static inline SbRect rect(float x, float y, float w, float h) {
  SbRect r = { x, y, w, h };
  return r;
}

int gfx_init(int surfaceW, int surfaceH);
void gfx_resize(int surfaceW, int surfaceH);
void gfx_viewport(int *x, int *y, int *w, int *h); /* layout viewport in surface pixels from the top left */
void gfx_begin(uint32_t clear); /* clears to the colour (alpha included: the video shows through alpha 0) */
void gfx_end(void); /* flushes what is left */
void gfx_flush(void);
void gfx_invalidate_state(void);
float gfx_scale(void); /* surface pixels per layout unit */
void gfx_xform_point(float *x, float *y); /* layout -> surface pixels, through the offset and scale stacks */

/* shapes (SDF rounded rectangles) */
void gfx_rect(float x, float y, float w, float h, uint32_t color);
void gfx_rrect(float x, float y, float w, float h, float radius, uint32_t color);
void gfx_rrect_v(float x, float y, float w, float h, float radius, uint32_t top,
                 uint32_t bottom); /* vertical gradient */
void gfx_rrect_h(float x, float y, float w, float h, float radius, uint32_t left, uint32_t right);
void gfx_hole(float x, float y, float w, float h, float radius,
              float a); /* the window made see-through there by a (0..1): the video plane under it shows */
#if SB_VIDEO_UNDER
void gfx_under(GLuint tex, float x, float y, float w, float h, float u0, float v0, float u1,
               float v1); /* a picture put under what is drawn, showing where that is see-through (the video) */
void gfx_restore_state(void); /* GL as gfx left it, after another renderer drew in its context (mpv) */
#endif
void gfx_ring(float x, float y, float w, float h, float radius, float thickness,
              uint32_t color); /* outline, drawn inside */
void gfx_ring_out(float x, float y, float w, float h, float radius, float thickness,
                  uint32_t color); /* outline outside the rect */
void gfx_shadow(float x, float y, float w, float h, float radius, float blur, uint32_t color);
void gfx_glare_at(float x, float y, float w, float h, float r, float pos, uint32_t c,
                  float shift); /* the glint moved along the top */
void gfx_glare(
    float x, float y, float w, float h, float radius, float pos,
    uint32_t color); /* a soft slanted band of light across a rounded box; pos 0..1 from its left edge to its right */
void gfx_shadow_under(float x, float y, float w, float h, float r, float blur, uint32_t c, float bx, float by, float bw,
                      float bh, float br); /* the shadow of an opaque box drawn over it */
float gfx_opacity_now(void);
void gfx_circle(float cx, float cy, float r, uint32_t color);
void gfx_quad_pts(const float *px, const float *py,
                  const uint32_t *c); /* four free corners, each its own colour: curved bands in strips */

/* textures */
void gfx_tex_recycle(GLuint t, int w, int h, int ch,
                     int linear); /* a picture's texture let go: kept a moment for the next one of its size */
GLuint gfx_tex_create(const unsigned char *rgba, int w, int h, int channels, int linear); /* channels 1 (alpha), 3, 4 */
/* pictures kept compressed (ETC1 / ETC2, ui/etc.c). gfx_etc_caps: bit 1 = ETC2 RGB and RGBA (EAC) usable, bit 2 = ETC1
   (0: none; always 0 on a desktop, whose driver would emulate them in software; SB_TEXC=0 off, =1 on where supported).
   fmt 1 = RGB, 2 = RGBA (EAC). data NULL allocates, the bands follow with gfx_ctex_update (y and rows in multiples of
   4, the last band may end at the picture's edge; blocks = the blocks of those rows; not on an ETC1-only device: whole
   pictures only) */
int gfx_etc_caps(void);
GLuint gfx_ctex_create(int fmt, const unsigned char *data, int w, int h);
void gfx_ctex_update(GLuint tex, int fmt, const unsigned char *blocks, int y, int w, int rows);
/* a picture kept without corners of its own: gfx_image, asked for radius 0, rounds it with this radius (texture pixels,
   scaled to the drawn size). Forgotten with the texture */
void gfx_tex_set_corner(GLuint tex, float rpx);
void gfx_tex_free(GLuint tex);
/* a picture that just arrived fades in over 0.2 s wherever it is drawn (never pops in); gfx_tex_fade is its
   opacity now (1 = settled), so a placeholder under it can stay until it is */
void gfx_tex_fade_in(GLuint tex);
float gfx_tex_fade(GLuint tex);
int gfx_fading(void); /* the last frame drew a picture that had not faded in yet */
/* an image in a rounded rectangle; uv = the part of the texture shown (cover-crop), tint = colour multiplier */
/* liquid glass: tex a blurred picture of what is behind (u0..v1 the part under this box), drawn in towards the edges
   by up to `pull` units with a colour fringe, its colours richer */
void gfx_liquid_spot(float u, float v, float k); /* the next liquid quad: a moving spot of light at (u, v) of the box
                                                    (0..1) bending the picture under it, k 0..1 */
void gfx_liquid(GLuint tex, float x, float y, float w, float h, float r, float pull, float alpha, float u0, float v0,
                float u1, float v1);
void gfx_image(GLuint tex, float x, float y, float w, float h, float radius, uint32_t tint, float u0, float v0,
               float u1, float v1);
/* the same turned in depth (rx about its horizontal middle, ry about its vertical one, degrees), seen from dist layout
 * units */
/* an alpha texture (text) coloured */
void gfx_alpha_tex_rot(GLuint tex, float x, float y, float w, float h, float deg, uint32_t c, float u0, float v0,
                       float u1, float v1); /* turned about its centre */
void gfx_alpha_tex(GLuint tex, float x, float y, float w, float h, uint32_t color);
void gfx_alpha_tex_r(GLuint tex, float x, float y, float w, float h, uint32_t color, float r);
void gfx_alpha_tex_uv(GLuint tex, float x, float y, float w, float h, uint32_t color, float u0, float v0, float u1,
                      float v1);
void gfx_alpha_tex_uv_r(GLuint tex, float x, float y, float w, float h, uint32_t color, float u0, float v0, float u1,
                        float v1, float r);
void gfx_tex_update(GLuint tex, const unsigned char *px, int x, int y, int w, int h,
                    int channels); /* replaces a part of a texture */

/* offscreen pictures: draw once into a texture, then show it as one quad (the texture is upside
   down: show it with v0 = 1, v1 = 0) */
typedef struct {
  GLuint tex, fbo;
  int w, h;
} GfxTarget;
static inline void gfx_screen_target_size(int maxw, int maxh, int *w, int *h) {
  float s = (float)maxw / SB_W, sy = (float)maxh / SB_H;
  if (sy < s)
    s = sy;
  *w = (int)(SB_W * s + 0.5f);
  *h = (int)(SB_H * s + 0.5f);
  if (*w < 1)
    *w = 1;
  if (*h < 1)
    *h = 1;
}
int gfx_target_create(GfxTarget *t, int w, int h); /* 0 when the driver cannot draw into textures */
void gfx_target_free(GfxTarget *t);
unsigned gfx_frame(void); /* frames begun so far */
int gfx_target_begin(GfxTarget *t, uint32_t clear); /* what is drawn next goes into t, in layout units (until the
                                                   matching gfx_target_end, always called; 0: too deep, dropped) */
void gfx_target_end(void);
int gfx_blur_pass(GfxTarget *dst, unsigned src, int srcW, int srcH, int vertical,
                  float spread); /* one gaussian pass of a target into another (0: not begun) */
void gfx_set_screen_fbo(GLuint fbo); /* frames go to this framebuffer instead of the window (0 = the window) */
/* a group shown at one opacity (letters over their own outline, seen through as one): drawn into a screen-sized
   picture only when sig changes, then shown as one quad. gfx_layer_begin: 1 = draw the group now (it goes into the
   picture), 0 = the picture already holds it (draw nothing), -1 = no offscreen drawing here (draw it straight).
   Always follow with gfx_layer_end, which shows it at alpha with its top left at x,y (a place pushed between the two
   would go into the picture) */
typedef struct {
  GfxTarget t;
  unsigned sig, last;
  int open;
} GfxLayer; /* (its picture is let go by itself some 120 frames after it was last shown) */
int gfx_layer_begin(GfxLayer *l, unsigned sig);
void gfx_layer_end(GfxLayer *l, float alpha, float x, float y);
void gfx_layer_free(GfxLayer *l);

/* state */
void gfx_clip_push(float x, float y, float w, float h); /* intersects with the current clip */
void gfx_clip_pop(void);
int gfx_clip_get(float *x, float *y, float *w, float *h); /* the current clip in screen space; 0 when none */
/* mirrored drawing (a left-to-right picture shown right to left): where everything lands is flipped about the
   vertical line at cx; pictures and words keep their own way round. Not nested */
void gfx_mirror_push(float cx);
void gfx_mirror_pop(void);
int gfx_mirrored(void);
/* a span in screen space turned about the mirror's axis (nothing when not mirrored) */
void gfx_mirror_span(float *x0, float *x1);
void gfx_opacity_push(float k); /* multiplies the alpha of everything drawn until the pop */
void gfx_opacity_pop(void);
void gfx_offset_push(float dx, float dy); /* translates everything drawn until the pop */
void gfx_offset_pop(void);
void gfx_scale_push(float sx, float sy, float ox, float oy); /* scales around (ox,oy), layout units */
void gfx_scale_pop(void);

/* stats for the overlay / logs */
int gfx_draw_calls(void);
int gfx_quads(void);
double gfx_flush_ms(int reset);
void gfx_mem(long *bytes, int *count, long *pooled);
void gfx_pool_clear(void); /* lets go of the textures kept for reuse */ /* the textures made and alive (pooled ones
                                                                           included), for the memory line */
void gfx_fill_report(char *out, int cap); /* SB_FILL=1: the screen area drawn per frame, by kind (development) */
/* a radial glow (the box gx,gy,gw,gh) seen only inside the rounded box x,y,w,h: glows in a rounded picture keep its
 * corners */
void gfx_glow_round(float gx, float gy, float gw, float gh, uint32_t c, float x, float y, float w, float h, float r);
GLuint gfx_radial_tex(void);
/* a soft disc, alpha only, 128x128: glows and vignettes as one textured quad */ /* milliseconds spent in buffer
                                                                                    uploads + draw calls since the
                                                                                    last reset */
#endif
