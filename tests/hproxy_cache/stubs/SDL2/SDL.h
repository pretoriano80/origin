#ifndef SDL_H_STUB
#define SDL_H_STUB
#include <stdint.h>
typedef uint32_t Uint32;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_KeyboardEvent SDL_KeyboardEvent;
typedef struct SDL_Event SDL_Event;
typedef int SDL_atomic_t;
void SDL_Delay(Uint32 ms);
char *SDL_GetBasePath(void);
void SDL_free(void *p);
Uint32 SDL_GetTicks(void);
void SDL_StartTextInput(void);
void SDL_StopTextInput(void);
int SDL_AtomicGet(SDL_atomic_t *a);
int SDL_AtomicSet(SDL_atomic_t *a, int v);
int SDL_AtomicCAS(SDL_atomic_t *a, int oldv, int newv);
#endif
