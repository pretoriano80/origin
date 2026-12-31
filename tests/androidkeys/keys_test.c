#include "core/keys.h"
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

SDL_bool SDL_IsTextInputActive(void) { return SDL_FALSE; }
int android_typed;
#include "android_map_key.inc"

int main(void) {
  SDL_KeyboardEvent key = { 0 };
  key.keysym.scancode = SDL_SCANCODE_EJECT;
  assert(plat_map_key(&key) == K_PLAY);
  key.keysym.scancode = SDL_SCANCODE_MENU; /* SDL's name for KEYCODE_MENU: the card's menu */
  key.keysym.sym = SDLK_MENU;
  assert(plat_map_key(&key) == K_MENU);
  key.keysym.sym = 0;
  key.keysym.scancode = SDL_SCANCODE_UNKNOWN;
  key.keysym.sym = SDLK_EJECT;
  assert(plat_map_key(&key) == K_PLAY);
  key.keysym.scancode = SDL_SCANCODE_AUDIOPLAY;
  key.keysym.sym = SDLK_AUDIOPLAY;
  assert(plat_map_key(&key) == K_PLAYPAUSE);
  /* MEDIA_NEXT / MEDIA_PREVIOUS: the player's next episode, or the one before */
  key.keysym.scancode = SDL_SCANCODE_AUDIONEXT;
  key.keysym.sym = SDLK_AUDIONEXT;
  assert(plat_map_key(&key) == K_NEXT_EP);
  key.keysym.scancode = SDL_SCANCODE_AUDIOPREV;
  key.keysym.sym = SDLK_AUDIOPREV;
  assert(plat_map_key(&key) == K_PREV_EP);
  key.keysym.scancode = SDL_SCANCODE_UNKNOWN; /* (only the key code read) */
  key.keysym.sym = SDLK_AUDIONEXT;
  assert(plat_map_key(&key) == K_NEXT_EP);
  /* a remote's Backspace goes back; once a real keyboard has typed, it deletes */
  key.keysym.sym = SDLK_BACKSPACE;
  assert(plat_map_key(&key) == K_BACK);
  android_typed = 1;
  assert(plat_map_key(&key) == K_ERASE);
  puts("androidkeys: ok");
  return 0;
}
