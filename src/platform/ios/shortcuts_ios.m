/* iOS: the long press on the app's icon (core/shortcuts.c). The system keeps the entries and shows them without the
   app. One that is tapped comes to the scene's delegate, which is SDL's (tools/apple/sdl-uiscene.patch): with the
   options that start the app, or as a message to the app that runs. */
#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include "core/shortcuts.h"
#include "platform/plat.h"

#define KIND @"io.github.betterstremio.origin."

static void tapped(UIApplicationShortcutItem *it) {
  if ([it.type hasPrefix:KIND])
    shortcuts_open([it.type substringFromIndex:KIND.length].UTF8String);
}
static void perform(id self, SEL c, UIWindowScene *s, UIApplicationShortcutItem *it, void (^done)(BOOL)) {
  tapped(it);
  if (done)
    done(YES);
}
static void (*connect_sdl)(id, SEL, UIScene *, UISceneSession *, UISceneConnectionOptions *);
static void connect(id self, SEL c, UIScene *s, UISceneSession *ses, UISceneConnectionOptions *o) {
  tapped(o.shortcutItem);
  connect_sdl(self, c, s, ses, o); /* (starts the app: it returns first, the app's main comes a turn later) */
}
/* before UIKit makes the scene, so before the app's own main */
__attribute__((constructor)) static void hear(void) {
  Class k = objc_getClass("SDLUIKitSceneDelegate");
  Method m = k ? class_getInstanceMethod(k, @selector(scene:willConnectToSession:options:)) : NULL;
  if (!m)
    return;
  connect_sdl = (void (*)(id, SEL, UIScene *, UISceneSession *, UISceneConnectionOptions *))method_setImplementation(
      m, (IMP)connect);
  class_addMethod(k, @selector(windowScene:performActionForShortcutItem:completionHandler:), (IMP)perform, "v@:@@@?");
}

/* the list of core/shortcuts.c: a line each, what it opens, a tab, its name; "-" is not offered now */
void plat_shortcuts(const char *list) {
  NSMutableArray<UIApplicationShortcutItem *> *all = [NSMutableArray array];
  for (NSString *l in [@(list) componentsSeparatedByString:@"\n"]) {
    NSRange t = [l rangeOfString:@"\t"];
    if (t.location == NSNotFound || [l hasPrefix:@"-"])
      continue;
    NSString *what = [l substringToIndex:t.location], *name = [l substringFromIndex:t.location + 1];
    NSString *icon = [what isEqualToString:@"search"]    ? @"magnifyingglass"
                     : [what isEqualToString:@"library"] ? @"bookmark"
                                                         : @"play.fill";
    if (name.length)
      [all addObject:[[UIApplicationShortcutItem alloc]
                             initWithType:[KIND stringByAppendingString:what]
                           localizedTitle:name
                        localizedSubtitle:nil
                                     icon:[UIApplicationShortcutIcon iconWithSystemImageName:icon]
                                 userInfo:nil]];
  }
  void (^set)(void) = ^{
    UIApplication.sharedApplication.shortcutItems = all;
  };
  if ([NSThread isMainThread]) /* (at once: the app may be stopped a moment later) */
    set();
  else
    dispatch_async(dispatch_get_main_queue(), set);
}
