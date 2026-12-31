/* The TV's refresh rate following the film (displayrate.m; the rule is core/matchrate.h) */
#ifndef SB_DISPLAYRATE_H
#define SB_DISPLAYRATE_H
int tv_rate_supported(void); /* tvOS 17 or later */
void tv_rate_follow(float fps); /* once a frame: the frame rate of the video loaded now, 0 when it is not known */
#endif
