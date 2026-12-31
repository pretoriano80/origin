/* The mini player of a desktop window (Mac, Windows): the film goes on in a small window with no title bar, in a corner
   of the screen, over the other apps. The app's window itself takes that shape and gets its own back afterwards; the
   film is not loaded again. What is drawn in it and its buttons: screens/player.c */
#ifndef SB_MINIWIN_H
#define SB_MINIWIN_H
#include "core/form.h"
#if SB_WINDOWED
int window_on_a_screen(int x, int y, int w, int h); /* most of it on some display (one unplugged must not strand it) */
int mini_on(void); /* the window is the small one, or on its way there */
void mini_set(int on);
int mini_just_left(void); /* the window has just grown back: it moved under the pointer, nobody moved the mouse */
void mini_tick(float aspect); /* once a frame, with the picture's shape (width / height) */
void mini_drag(int phase); /* the mouse on the picture, 0 down, 1 moved, 2 up: the window goes with it */
int mini_dragged(void); /* the press that just ended moved the window: it was no click */
float mini_unit(void); /* layout units in one point of the window: its buttons keep their size as it grows */
#endif
#endif
