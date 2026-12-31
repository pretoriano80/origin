/* iOS: what only UIKit and AVFoundation can do, for plat_ios.c. Every call may come from any thread; UIKit gets them on
   the main one. */
#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <SafariServices/SafariServices.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <stdatomic.h>
#import <objc/runtime.h>
#include "platform/plat.h"

static atomic_int bright = -1; /* the screen's brightness 0-100, kept for the thread that asks */
/* (main thread) the brightness the screen had before the app first moved it, and the one the app set; -1: none */
static CGFloat brightSys = -1, brightSet = -1;

static UIWindow *ui_window(SDL_Window *w) {
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  return w && SDL_GetWindowWMInfo(w, &i) && i.subsystem == SDL_SYSWM_UIKIT ? i.info.uikit.window : nil;
}
static void on_main(void (^b)(void)) {
  if ([NSThread isMainThread])
    b();
  else
    dispatch_async(dispatch_get_main_queue(), b);
}

/* SDL's own view (SDL_uikitview, and the GL view that is one) is given a frame by SDL at the creation of the window,
   at every keyboard change and at every border change: UIKit_ComputeViewFrame takes the window's bounds and turns them
   to the orientation of UIApplication.statusBarOrientation. On iPadOS 27, for this app (scene life cycle), that
   orientation is not the window's (an iPad held sideways reports it as not landscape): SDL put a portrait 834x1194
   frame into the 1194x834 window, and the GL surface followed it, the app drawing on the left 70% and cutting the
   bottom. The window's own bounds are what UIKit keeps right at every turn, so the view takes their size, whatever
   SDL asked for. Only the origin (the keyboard lifts the view by it) is SDL's. */
static void (*ui_set_frame)(id, SEL, CGRect);
static void fit_set_frame(UIView *v, SEL c, CGRect f) {
  UIWindow *w = v.window;
  if (w && w.bounds.size.width > 0 && w.bounds.size.height > 0)
    f.size = w.bounds.size;
  ui_set_frame(v, c, f);
}
/* (main thread) one generator of each kind for the app, kept prepared: a new one for each buzz wakes the Taptic Engine
   late. The impact is a long press's or a confirmation's, the selection the light tick of a chip, tab or season */
static UIImpactFeedbackGenerator *haptic;
static UISelectionFeedbackGenerator *hapticTick;
static void haptic_ready(void) {
  if (!haptic)
    haptic = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
  if (!hapticTick)
    hapticTick = [[UISelectionFeedbackGenerator alloc] init];
  [haptic prepare];
  [hapticTick prepare];
}
/* The status bar: SDL hides it for good (its view controller answers prefersStatusBarHidden for a full-screen window),
   so the time, the battery and the signal were never seen. The app's view controller answers here instead: shown in
   light text over the app's dark pages, hidden while a film is up (ios_ui_status_bar). The Info.plist hands the choice
   to the view controller (UIViewControllerBasedStatusBarAppearance) and keeps it hidden on the launch screen. */
static atomic_int barHidden;
static BOOL bar_hidden(id vc, SEL c) {
  return atomic_load(&barHidden) != 0;
}
static UIStatusBarStyle bar_style(id vc, SEL c) {
  return UIStatusBarStyleLightContent;
}
static UIStatusBarAnimation bar_animation(id vc, SEL c) {
  return UIStatusBarAnimationFade;
}
static void bar_answer(Class k, SEL s, IMP i) {
  Method m = class_getInstanceMethod(UIViewController.class, s);
  if (m)
    class_replaceMethod(k, s, i, method_getTypeEncoding(m));
}
static void bar_install(void) {
  Class k = objc_getClass("SDL_uikitviewcontroller");
  if (!k)
    return;
  bar_answer(k, @selector(prefersStatusBarHidden), (IMP)bar_hidden);
  bar_answer(k, @selector(preferredStatusBarStyle), (IMP)bar_style);
  bar_answer(k, @selector(preferredStatusBarUpdateAnimation), (IMP)bar_animation);
}
void ios_ui_status_bar(SDL_Window *w, int shown) {
  if (atomic_exchange(&barHidden, !shown) == !shown)
    return;
  UIWindow *uw = ui_window(w);
  on_main(^{
    [uw.rootViewController setNeedsStatusBarAppearanceUpdate];
  });
}
void ios_ui_install(void) {
  bar_install();
  on_main(^{
    haptic_ready();
  });
  Class k = objc_getClass("SDL_uikitview");
  Method m = class_getInstanceMethod(UIView.class, @selector(setFrame:));
  if (!k || !m || ui_set_frame)
    return;
  ui_set_frame = (void (*)(id, SEL, CGRect))method_getImplementation(m);
  class_addMethod(k, @selector(setFrame:), (IMP)fit_set_frame, method_getTypeEncoding(m));
}
/* one [ios] line of what UIKit says now, next to what SDL and the GL surface say (the log is the only way to see the
   screen of a device in someone's hands) */
void ios_ui_log_geometry(SDL_Window *w, const char *why, int dw, int dh) {
  int ww = 0, wh = 0;
  SDL_GetWindowSize(w, &ww, &wh);
  void (^say)(void) = ^{
    UIWindow *uw = ui_window(w);
    UIView *v = uw.rootViewController.view;
    UIWindowScene *sc = uw.windowScene;
    long so = 0, to = 0;
    if (sc)
      so = (long)sc.interfaceOrientation;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    to = (long)UIApplication.sharedApplication.statusBarOrientation;
#pragma clang diagnostic pop
    CGRect sb = UIScreen.mainScreen.bounds;
    fprintf(stderr,
            "[ios] %s: sdl window %dx%d, drawable %dx%d, screen %.0fx%.0f, uiwindow %.0fx%.0f (scene %s), view %.0fx%.0f "
            "frame %.0f,%.0f, orientation scene %ld app %ld\n",
            why, ww, wh, dw, dh, sb.size.width, sb.size.height, uw ? uw.bounds.size.width : 0.,
            uw ? uw.bounds.size.height : 0., sc ? "yes" : "no", v ? v.bounds.size.width : 0.,
            v ? v.bounds.size.height : 0., v ? v.frame.size.width : 0., v ? v.frame.size.height : 0., so, to);
  };
  if ([NSThread isMainThread])
    say();
  else
    dispatch_sync(dispatch_get_main_queue(), say);
}

/* the screen's turn: 0 as the device browses (a phone upright, a tablet either way), 1 sideways for a film. SDL reads
   its hint when UIKit asks which turns are allowed; the system is asked to ask again */
void ios_ui_orientation(int landscape) {
  BOOL pad = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
  SDL_SetHint(SDL_HINT_ORIENTATIONS, landscape ? "LandscapeLeft LandscapeRight"
                                      : pad     ? "Portrait PortraitUpsideDown LandscapeLeft LandscapeRight"
                                                : "Portrait");
  on_main(^{
    UIInterfaceOrientationMask m = landscape ? UIInterfaceOrientationMaskLandscape
                                   : pad     ? UIInterfaceOrientationMaskAll
                                             : UIInterfaceOrientationMaskPortrait;
    for (UIScene *s in UIApplication.sharedApplication.connectedScenes) {
      if (![s isKindOfClass:UIWindowScene.class])
        continue;
      UIWindowScene *ws = (UIWindowScene *)s;
      if (@available(iOS 16.0, *)) {
        [ws.windows.firstObject.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
        [ws requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                     initWithInterfaceOrientations:m]
                                    errorHandler:^(NSError *e) {
                                      (void)e;
                                    }];
      } else { /* (iOS 15: the device is told which way to turn) */
        [UIDevice.currentDevice setValue:@(landscape ? UIInterfaceOrientationLandscapeRight
                                                      : UIInterfaceOrientationPortrait)
                                  forKey:@"orientation"];
        [UIViewController attemptRotationToDeviceOrientation];
      }
    }
  });
}
void ios_ui_immersive(SDL_Window *w, int on) {
  /* 2 for a film: the home indicator dims and every edge defers the system's swipe (Home, Control Center, the
     notifications) to a second one, so a brightness or volume swipe that starts near an edge stays in the film;
     0: shown, the edges the system's */
  SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, on ? "2" : "0");
  UIWindow *uw = ui_window(w);
  on_main(^{
    [uw.rootViewController setNeedsUpdateOfHomeIndicatorAutoHidden];
    [uw.rootViewController setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
  });
}
/* AirPlay: the system's route button (AirPlay speakers and TVs, Bluetooth, the phone itself) laid over the film's top
   row, in points; alpha 0 hides it. The film's sound is mpv's AudioUnit, which follows the route picked; the picture
   stays on the device (a TV gets it by Screen Mirroring, which the app leaves to the system) */
static AVRoutePickerView *picker;
static atomic_int soundAway;
int ios_ui_route_sound_only(void) {
  return atomic_exchange(&soundAway, 0);
}
static void route_changed(void) { /* on the main queue */
  if (UIScreen.mainScreen.captured) /* (mirrored: the picture is there too) */
    return;
  for (AVAudioSessionPortDescription *p in AVAudioSession.sharedInstance.currentRoute.outputs)
    if ([p.portType isEqualToString:AVAudioSessionPortAirPlay])
      atomic_store(&soundAway, 1);
}
void ios_ui_route_picker(SDL_Window *w, float x, float y, float size, float alpha) {
  UIWindow *uw = ui_window(w);
  on_main(^{
    UIView *v = uw.rootViewController.view;
    if (!picker && alpha > 0 && v) {
      picker = [[AVRoutePickerView alloc] initWithFrame:CGRectZero];
      picker.tintColor = UIColor.whiteColor;
      [v addSubview:picker];
      [NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionRouteChangeNotification
                                                      object:nil
                                                       queue:NSOperationQueue.mainQueue
                                                  usingBlock:^(NSNotification *n) {
                                                    route_changed();
                                                  }];
    }
    if (!picker)
      return;
    if (picker.superview != v && v)
      [v addSubview:picker];
    [picker.superview bringSubviewToFront:picker];
    picker.frame = CGRectMake(x, y, size, size);
    picker.alpha = alpha;
    picker.hidden = alpha <= 0;
  });
}
void ios_ui_haptic(int kind) {
  on_main(^{
    if (!haptic)
      haptic_ready();
    if (kind == HAPTIC_TICK) {
      [hapticTick selectionChanged];
      [hapticTick prepare]; /* (the next chip or tab is often a moment away) */
      return;
    }
    [haptic impactOccurred];
    [haptic prepare]; /* (a long press is often followed by another, or by the player's hold for 2x) */
  });
}
/* the status bar, notch and home indicator's room, in points (the caller turns them into pixels) */
void ios_ui_safe_area(SDL_Window *w, float *top, float *bottom, float *left, float *right) {
  UIWindow *uw = ui_window(w);
  UIEdgeInsets i = uw ? uw.safeAreaInsets : UIEdgeInsetsZero;
  *top = (float)i.top;
  *bottom = (float)i.bottom;
  *left = (float)i.left;
  *right = (float)i.right;
}
int ios_ui_brightness_get(void) {
  if ([NSThread isMainThread]) { /* (the app's own loop: read it now) */
    int now = (int)(UIScreen.mainScreen.brightness * 100 + .5);
    atomic_store(&bright, now);
    return now;
  }
  int b = atomic_load(&bright);
  on_main(^{
    atomic_store(&bright, (int)(UIScreen.mainScreen.brightness * 100 + .5));
  });
  return b;
}
/* the system's Text Size (Settings > Display & Brightness, or Accessibility's larger sizes) as the body text's growth
   over the usual 17 points, in percent; read on the main thread (the app's own loop), kept for any other */
static atomic_int textPct = 100;
int ios_ui_text_pct(void) {
  if ([NSThread isMainThread]) {
    UIFontMetrics *m = [UIFontMetrics metricsForTextStyle:UIFontTextStyleBody];
    atomic_store(&textPct, (int)([m scaledValueForValue:1700] / 17 + .5));
  }
  return atomic_load(&textPct);
}
int ios_ui_brightness_set(int pct) {
  if (pct > 100)
    pct = 100;
  atomic_store(&bright, pct);
  on_main(^{
    if (brightSys < 0)
      brightSys = UIScreen.mainScreen.brightness;
    brightSet = pct / 100.0;
    UIScreen.mainScreen.brightness = brightSet;
  });
  return 1;
}
/* iOS keeps an app's brightness for the whole phone (Home, the other apps) until it locks: the one it had before is
   given back when the film closes (forget) or the app goes to the back, and the film's set again when it comes back */
void ios_ui_brightness_restore(int forget) {
  on_main(^{
    if (brightSys >= 0) {
      UIScreen.mainScreen.brightness = brightSys;
      atomic_store(&bright, (int)(brightSys * 100 + .5));
    }
    if (forget)
      brightSys = brightSet = -1;
  });
}
void ios_ui_brightness_again(void) {
  on_main(^{
    if (brightSet < 0)
      return;
    brightSys = UIScreen.mainScreen.brightness; /* (the user may have moved it meanwhile) */
    UIScreen.mainScreen.brightness = brightSet;
    atomic_store(&bright, (int)(brightSet * 100 + .5));
  });
}
int ios_ui_volume_get(void) {
  return (int)([AVAudioSession sharedInstance].outputVolume * 100 + .5);
}
int ios_ui_open_url(const char *url) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  if (!u)
    return 0;
  on_main(^{
    [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
  });
  return 1;
}
/* a page over the app, in the system's own browser view: the app stays in front, so it goes on running */
int ios_ui_open_page(SDL_Window *w, const char *url) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  if (!u)
    return 0;
  on_main(^{
    UIViewController *vc = ui_window(w).rootViewController;
    if (!vc || vc.presentedViewController)
      return;
    SFSafariViewController *page = [[SFSafariViewController alloc] initWithURL:u];
    page.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    page.modalPresentationStyle = UIModalPresentationPageSheet;
    [vc presentViewController:page animated:YES completion:nil];
  });
  return 1;
}
/* another app's own link (altstore://, sidestore://), opened only when an app that handles it is installed: canOpenURL
   knows the scheme only when the Info.plist lists it under LSApplicationQueriesSchemes (packaging/ios/Info.plist).
   1 when it was opened */
int ios_ui_open_if_handled(const char *url) {
  NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url]];
  if (!u)
    return 0;
  __block BOOL can = NO;
  void (^ask)(void) = ^{
    can = [UIApplication.sharedApplication canOpenURL:u];
  };
  if ([NSThread isMainThread])
    ask();
  else
    dispatch_sync(dispatch_get_main_queue(), ask);
  if (!can)
    return 0;
  on_main(^{
    [UIApplication.sharedApplication openURL:u options:@{} completionHandler:nil];
  });
  return 1;
}
