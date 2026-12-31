/* Interlaced video on the Mac: many TV channels, and discs of old series, send each picture as two halves taken
   a moment apart, every other line. Shown as it is, whatever moves has a comb at its edges. mpv's own filter for it
   (Windows has it: video_win.c) is not in the libraries used here and does not take pictures the hardware decoded, so
   it is mended where the picture is drawn, by a shader: a line of the second half that stands out
   from both of its neighbours, more than from the lines of its own half, is made from the neighbours. What stands still
   keeps all its lines. (iPhone, iPad and Apple TV draw with OpenGL ES 2, where mpv takes no shaders.) */
#ifndef SB_FIELDS_H
#define SB_FIELDS_H
#include <stdio.h>
#include <string.h>

#define FIELDS_PASS(plane)                                                                                                \
  "//!HOOK " plane "\n//!BIND HOOKED\n//!DESC interlaced lines (" plane ")\n"                                             \
  "float comb(float x) {\n"                                                                                               \
  "  vec2 c = HOOKED_texOff(vec2(x, 0.0)).xy, u = HOOKED_texOff(vec2(x, -1.0)).xy, d = HOOKED_texOff(vec2(x, 1.0)).xy;\n" \
  "  vec2 u2 = HOOKED_texOff(vec2(x, -2.0)).xy, d2 = HOOKED_texOff(vec2(x, 2.0)).xy;\n"                                   \
  "  vec2 out1 = min(abs(c - u), abs(c - d)) * step(0.0, (c - u) * (c - d));\n"                                           \
  "  vec2 own = max(min(abs(c - u2), abs(c - d2)), abs(u - d) * 0.5);\n"                                                  \
  "  vec2 k = out1 - own;\n"                                                                                              \
  "  return max(k.x, k.y);\n"                                                                                             \
  "}\n"                                                                                                                   \
  "vec4 hook() {\n"                                                                                                       \
  "  vec4 c = HOOKED_texOff(vec2(0.0));\n"                                                                                \
  "  if (mod(floor(HOOKED_pos.y * HOOKED_size.y), 2.0) < 0.5)\n"                                                          \
  "    return c;\n"                                                                                                       \
  "  float k = max(comb(0.0), max(comb(-1.0), comb(1.0)));\n"                                                             \
  "  vec4 m = (HOOKED_texOff(vec2(0.0, -1.0)) + HOOKED_texOff(vec2(0.0, 1.0))) * 0.5;\n"                                  \
  "  return mix(c, m, smoothstep(0.012, 0.035, k));\n"                                                                    \
  "}\n"

/* the shader as a file in dir, for mpv's glsl-shaders; 0: it could not be written */
static int fields_file(const char *dir, char *out, size_t cap) {
  static const char SRC[] = FIELDS_PASS("LUMA") FIELDS_PASS("CHROMA");
  if (snprintf(out, cap, "%s/fields.glsl", dir) >= (int)cap)
    return 0;
  FILE *f = fopen(out, "wb");
  if (!f)
    return 0;
  int ok = fwrite(SRC, 1, sizeof SRC - 1, f) == sizeof SRC - 1;
  return !fclose(f) && ok;
}
#endif
