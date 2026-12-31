/* tvOS: the Siri Remote's touch surface. SDL's view reads a swipe two ways at once: as arrow keys (four swipe
   recognizers, one key at the end of a swipe) and as touches (SDL_FINGER* events). The app steps the focus from the
   touches itself (core/swipe.c, main.c), so the recognizers go, or each swipe would move twice. Called on the main
   thread after the window exists.
   And its Menu button at the top of the app: SDL's view takes every press for itself (a key for the app, never passed
   on), so the app could only end itself there. When Back would now leave the app (app_back_leaves), the press goes on
   to UIKit instead, as an app's unhandled Menu does: the system shows the Apple TV's Home screen and keeps the app
   suspended, so coming back finds it where it was. */
#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include "platform/tvos/remote.h"
#include "platform/plat.h"
#include "core/swipe.h"
#include "core/app.h"
#include "core/keys.h"
#include "screens/player.h"

static void drop_swipes(UIView *v) {
  for (UIGestureRecognizer *g in [v.gestureRecognizers copy])
    if ([g isKindOfClass:UISwipeGestureRecognizer.class])
      [v removeGestureRecognizer:g];
  for (UIView *s in v.subviews)
    drop_swipes(s);
}

typedef void (*PressFn)(id, SEL, NSSet<UIPress *> *, UIPressesEvent *);
static PressFn sdlBegan, sdlEnded, sdlCancelled;
static NSMutableSet<UIPress *> *passed; /* the Menu presses given to the system: their end goes there too */
static PressFn responder(SEL s) { /* UIResponder's own: the press goes up the chain to the window and the app */
  return (PressFn)class_getMethodImplementation(UIResponder.class, s);
}
static void menu_began(id v, SEL s, NSSet<UIPress *> *presses, UIPressesEvent *e) {
  for (UIPress *p in presses)
    if (p.type == UIPressTypeMenu && app_back_leaves()) {
      fprintf(stderr, "[life] Menu at the top: the Apple TV's Home screen\n");
      [passed unionSet:presses];
      responder(s)(v, s, presses, e);
      return;
    }
  sdlBegan(v, s, presses, e);
}
static void menu_end(PressFn sdl, id v, SEL s, NSSet<UIPress *> *presses, UIPressesEvent *e) {
  if ([presses intersectsSet:passed]) {
    [passed minusSet:presses];
    responder(s)(v, s, presses, e);
    return;
  }
  sdl(v, s, presses, e);
}
static void menu_ended(id v, SEL s, NSSet<UIPress *> *presses, UIPressesEvent *e) {
  menu_end(sdlEnded, v, s, presses, e);
}
static void menu_cancelled(id v, SEL s, NSSet<UIPress *> *presses, UIPressesEvent *e) {
  menu_end(sdlCancelled, v, s, presses, e);
}
static PressFn wrap(Class k, SEL s, PressFn fn) {
  Method m = class_getInstanceMethod(k, s);
  return m ? (PressFn)method_setImplementation(m, (IMP)fn) : NULL;
}
static void menu_install(void) {
  Class k = objc_getClass("SDL_uikitview");
  if (!k || sdlBegan)
    return;
  PressFn b = (PressFn)class_getMethodImplementation(k, @selector(pressesBegan:withEvent:));
  PressFn n = (PressFn)class_getMethodImplementation(k, @selector(pressesEnded:withEvent:));
  PressFn c = (PressFn)class_getMethodImplementation(k, @selector(pressesCancelled:withEvent:));
  if (!b || !n || !c)
    return;
  passed = [NSMutableSet set];
  sdlBegan = b;
  sdlEnded = n;
  sdlCancelled = c;
  /* (SDL's view has its own three; were one only inherited, class_getInstanceMethod would hand UIResponder's, whose
     implementation would change for every view: so each is added to SDL's class first, then set) */
  for (int i = 0; i < 3; i++) {
    SEL s = i == 0 ? @selector(pressesBegan:withEvent:)
            : i == 1 ? @selector(pressesEnded:withEvent:)
                     : @selector(pressesCancelled:withEvent:);
    PressFn f = i == 0 ? menu_began : i == 1 ? menu_ended : menu_cancelled;
    Method m = class_getInstanceMethod(k, s);
    if (!class_addMethod(k, s, (IMP)f, method_getTypeEncoding(m)))
      wrap(k, s, f);
  }
}

void tvos_remote_prepare(SDL_Window *w) {
  menu_install();
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  if (!w || !SDL_GetWindowWMInfo(w, &i) || i.subsystem != SDL_SYSWM_UIKIT)
    return;
  UIWindow *win = i.info.uikit.window;
  if (win.rootViewController.view)
    drop_swipes(win.rootViewController.view);
  drop_swipes(win);
}

static Swipe pad; /* the Siri Remote's touch surface */
static SDL_FingerID padFinger;

void remote_pad_reset(void) {
  swipe_reset(&pad);
}
int remote_pad_event(const SDL_Event *e) {
  if (e->type == SDL_KEYDOWN) {
    int k = plat_map_key(&e->key);
    if ((k >= K_LEFT && k <= K_DOWN) || k == K_OK)
      swipe_cancel(&pad); /* a click on the surface (its edge is an arrow, its middle Select): not a swipe too */
    return 0;
  }
  if (e->type == SDL_FINGERDOWN) {
    padFinger = e->tfinger.fingerId;
    swipe_down(&pad, e->tfinger.x, e->tfinger.y, e->tfinger.timestamp);
    return 1;
  }
  if (e->type == SDL_FINGERMOTION || e->type == SDL_FINGERUP) {
    if (e->tfinger.fingerId == padFinger) { /* (one finger: a second is not a swipe) */
      if (e->type == SDL_FINGERMOTION)
        swipe_move(&pad, e->tfinger.x, e->tfinger.y, e->tfinger.timestamp);
      else
        swipe_up(&pad, e->tfinger.x, e->tfinger.y, e->tfinger.timestamp);
    }
    return 1;
  }
  /* (the surface is no mouse: a touch that SDL made a click of would press what the finger's place maps to) */
  return (e->type == SDL_MOUSEMOTION && e->motion.which == SDL_TOUCH_MOUSEID) ||
         ((e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP) && e->button.which == SDL_TOUCH_MOUSEID);
}
void remote_pad_tick(void) {
  int dx, dy;
  if (!swipe_take(&pad, SDL_GetTicks(), &dx, &dy)) /* (one step a frame, spaced by the swipe) */
    return;
  if (player_open())
    swipe_cancel(&pad); /* the player: one press per swipe (seek_by speeds up presses that come fast) */
  int k = dx < 0 ? K_LEFT : dx > 0 ? K_RIGHT : dy < 0 ? K_UP : K_DOWN;
  app_key(k, 1, 0); /* a step of the focus, as the arrow's own press and release */
  app_key(k, 0, 0);
}

int remote_open_youtube(const char *id) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithFormat:@"youtube://watch/%s", id]];
  if (!u || ![UIApplication.sharedApplication canOpenURL:u]) /* (packaging/tvos/Info.plist names the scheme) */
    return 0;
  [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
  return 1;
}
