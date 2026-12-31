/* The Siri Remote's touch surface (remote_tvos.m): its swipes as steps of the focus. main.c has three hooks. */
#ifndef SB_REMOTE_H
#define SB_REMOTE_H
#include <SDL2/SDL.h>

/* 1: the event was the surface's (a touch, or a mouse event SDL made of one) and is taken; a click (an arrow, Select)
   only ends the swipe in progress, and is not taken */
int remote_pad_event(const SDL_Event *e);
/* once a frame: the next step of the swipe that is due goes to the app as an arrow's press */
void remote_pad_tick(void);
/* the app went away: a swipe in progress is dropped */
void remote_pad_reset(void);
/* the YouTube app at a video; 0 when it is not installed */
int remote_open_youtube(const char *id);
#endif
