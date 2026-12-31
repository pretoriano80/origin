/* img_contain.h : a logo contained whole on a light plate, a white one on a dark plate (img_get_shaped's FIT_CONTAIN),
   a pure function of pixels, tested alone by tests/contain */
#ifndef IMG_CONTAIN_H
#define IMG_CONTAIN_H

/* rgba (w x h, straight alpha) -> a new boxw x boxh rgba (malloc'd; NULL when out of memory): the logo whole at its own
   aspect, centred on an opaque plate, off the box's edges by an inner margin, never scaled up past 3x. A box 1.3
   times wider than tall (a 16:9 tile) keeps a transparent band at its foot, for the card's title */
unsigned char *contain_on_plate(const unsigned char *rgba, int w, int h, int boxw, int boxh);
/* the height of that band, and the inner margin, for a box */
int contain_band(int boxw, int boxh);
int contain_margin(int boxw, int boxh);

#endif
