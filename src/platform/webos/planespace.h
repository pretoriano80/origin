/* The space the TV reads a video rectangle in on webOS 3/4 (libAcbAPI): not the drawable's pixels but the TV's own
   display mode, and the sets differ. On one webOS 4.4 set the mode is 1280x720: a rectangle in 1920x1080 units falls
   outside it and the picture blanks while the sound plays. An OLED55C9 (webOS 4.10) and a 50UK6510 (webOS 4.4 too, so
   the release can't tell) read 1920x1080: a rectangle scaled to 1280x720 draws the film at two thirds in the
   upper-left corner. Kept apart from video_webos.c so tests/webos-plane can build it on a desktop. */
#ifndef SB_WEBOS_PLANESPACE_H
#define SB_WEBOS_PLANESPACE_H
#include <stdio.h>

typedef struct {
  int w, h;
} PlaneSpace;

/* forced: "WxH" or NULL (development). modeW x modeH: the display mode, 0 when the TV gave none: then 1280x720, where a
   wrong guess shows a small picture and not a black one. */
static PlaneSpace webos_plane_space(const char *forced, int modeW, int modeH) {
  PlaneSpace s = { 0, 0 };
  if (forced && sscanf(forced, "%dx%d", &s.w, &s.h) == 2 && s.w > 0 && s.h > 0)
    return s;
  s.w = 1280;
  s.h = 720;
  if (modeW > 0 && modeH > 0) {
    s.w = modeW < 1920 ? modeW : 1920; /* the app is a 1920x1080 one: never more, whatever the panel has */
    s.h = modeW < 1920 ? modeH : 1080;
  }
  return s;
}
#endif
