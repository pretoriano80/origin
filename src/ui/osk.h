/* An on-screen keyboard for typing on the TV (the sign-in fields): the same keys as Search, with symbols for
   addresses and a shift, then a page of the app language's letters and one of symbols. Drawn under a field; the
   remote's arrows move the ring. */
#ifndef SB_OSK_H
#define SB_OSK_H
#include "core/anim.h"
#include "core/app.h"
typedef struct {
  int r, c, shift, open;
  int page; /* the letters, the app language's own, or the symbols (osk.c) */
  Tween a;
  Tween fx, fy, fw;
  int shown;
  Nudge nudge;
} Osk;
/* (where SB_KEYS_NEED_GAMEPAD is set, a Mac or Windows, it opens only while a gamepad is connected: the keyboard types) */
void osk_open(Osk *k);
void osk_close(Osk *k);
/* keys: 1 handled; typed text appended to buf (cap), Backspace removes, OK on Done returns 2 */
int osk_key(Osk *k, int key, char *buf, size_t cap);
/* row r (0 to 3) of the alphabet the app's language is written in, at most 10 keys; NULL for one in Latin letters */
const char *osk_alphabet(int r, int up);
void osk_page_name(char *out, size_t cap); /* the key that opens the language's own page */
int osk_up(void); /* a field is being typed on the drawn keys */
void osk_tick(Osk *k, float dt);
float osk_height(void);
/* The system's own keyboard in place of the drawn one, where there is one for a TV (tvOS: SDL_StartTextInput opens
   Apple's, and an iPhone can type on it; Android TV: the system's input method, a remote's microphone dictates). Every
   field that opens the drawn keyboard opens this instead when nkb_on().
 */
int nkb_on(void);
/* a field that the system types: a phone's keyboard (core/form.h) or this one; the drawn keyboard is not used */
int osk_system(void);
/* text: what the field holds now, which the keyboard shows and edits; kind: KB_* (platform/plat.h) */
void nkb_open(const char *text, int kind);
/* the system keyboard of a field that is not Search: nkb_open on a TV that has one, else a phone's (SDL_StartTextInput)
 */
void osk_system_open(const char *text, int kind);
void nkb_close(void);
/* where the field being typed is (layout units), for the system: iOS lifts the page if its keyboard would cover it */
void nkb_field_rect(float x, float y, float w, float h);
void text_place_top(void); /* a phone, before its keyboard opens: the field's place, just under the status bar */
/* 1 when the keyboard that nkb_open showed has gone without the app closing it (Done, Menu); the app then ends the
   typing. 0 while it is up, and where the platform cannot say: SDL stays "text input active" after the system closed
   it, and a D-pad key that gets to the app is then what ends it (search.c) */
int nkb_lost(void);
void osk_draw(Osk *k, float x, float y, float w); /* x, y = the top-left of the keyboard area */
#endif
