/* The Mac's menu bar: Origin (About, Settings, Hide, Quit), Edit, View, Go (the bar's tabs), Playback, Window and Help,
   and the Dock icon's menu, in the app's language. It
   replaces the stock one SDL puts up (English only, no Settings). What the app itself carries out (Settings, Search,
   full screen, closing the film, Paste, Cut, Copy and Select All on a text line or a code card) goes into a queue the
   frame loop reads (plat_menu_poll), so nothing runs inside AppKit's event dispatch; the rest are AppKit's own actions
   (hide, minimise, zoom, quit). */
#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#include <SDL2/SDL_syswm.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform/plat.h"
#include "core/app.h"
#include "core/i18n.h"
#include "screens/player.h"
#include "ui/tedit.h"

#define HELP_URL "https://github.com/betterstremio/origin"
#define ISSUES_URL "https://github.com/betterstremio/origin/issues/new"

/* a page chosen in the Dock's menu, with another app in front or the window in the Dock too */
static void to_front(void) {
  [NSApp activateIgnoringOtherApps:YES];
  for (NSWindow *w in NSApp.windows)
    if (w.miniaturized)
      [w deminiaturize:nil];
}
static void add_tabs(NSMenu *m, BOOL keys);
static NSMenu *dock_menu(void);
static int queue[16], qn;
static void push(int cmd) {
  if (qn < 16)
    queue[qn++] = cmd;
}
static NSString *S(const char *en) {
  return [NSString stringWithUTF8String:T(en)];
}

static NSMenu *dock_asked(id self, SEL c, NSApplication *app) {
  return dock_menu();
}

@interface OriginMenu : NSObject <NSMenuItemValidation>
@end
@implementation OriginMenu
- (void)settings:(id)sender {
  push(PM_SETTINGS);
}
- (void)fullscreen:(id)sender {
  push(PM_FULLSCREEN);
}
- (void)paste:(id)sender {
  push(PM_PASTE);
}
- (void)cut:(id)sender {
  push(PM_CUT);
}
- (void)copy:(id)sender {
  push(PM_COPY);
}
- (void)selectAll:(id)sender {
  push(PM_SELALL);
}
- (void)search:(id)sender {
  to_front();
  push(PM_SEARCH);
}
- (void)playback:(NSMenuItem *)sender {
  push((int)sender.tag);
}
- (void)go:(NSMenuItem *)sender {
  to_front();
  push((int)sender.tag);
}
/* Command+W: the window's one document is the film, so Close closes it (Back would step through its panel first);
   with no film open it closes the window the way a one-window Mac app does: hidden, the app running, and a click on
   its Dock icon brings it back */
- (void)closeTop:(id)sender {
  if (player_open())
    push(PM_CLOSE);
  else
    [NSApp hide:nil];
}
- (void)help:(id)sender {
  plat_open_url(HELP_URL);
}
- (void)issue:(id)sender {
  plat_open_url(ISSUES_URL);
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
  if (item.action == @selector(settings:))
    return app_settings_ok();
  if (item.action == @selector(search:))
    return app_search_ok();
  if (item.action == @selector(fullscreen:)) {
    item.title = S(plat_fullscreen_on() ? "Exit Full Screen" : "Enter Full Screen");
    return YES;
  }
  if (item.action == @selector(go:))
    return app_search_ok();
  if (item.action == @selector(playback:)) {
    double at, len;
    int st = player_cast_state(&at, &len, NULL, 0), steps = player_episode_steps();
    if (item.tag == PM_PLAY)
      item.title = S(st == 2 ? "Pause" : "Play");
    return item.tag == PM_NEXT_EP   ? steps & 1
           : item.tag == PM_PREV_EP ? steps >> 1 & 1
           : item.tag == PM_PLAY    ? st == 2 || st == 3
           : item.tag == PM_MUTE || item.tag == PM_MINI ? st != 0
                                                        : (st == 2 || st == 3) && len > 0;
  }
  if (item.action == @selector(cut:) || item.action == @selector(copy:) || item.action == @selector(selectAll:))
    return app_edit(TE_PROBE); /* a text line is being edited; else they stay dimmed */
  return [self respondsToSelector:item.action];
}
@end

static OriginMenu *handler;
static unsigned builtGen;
static NSMenu *goMenu;
static unsigned goTabs; /* the tabs it lists, a bit each */

static NSMenuItem *add(NSMenu *m, NSString *title, SEL act, NSString *key, NSEventModifierFlags mods, id target) {
  NSMenuItem *it = [m addItemWithTitle:title action:act keyEquivalent:key];
  it.keyEquivalentModifierMask = mods;
  it.target = target;
  return it;
}
static NSMenu *sub(NSMenu *bar, NSString *title) {
  NSMenuItem *host = [bar addItemWithTitle:title action:nil keyEquivalent:@""];
  NSMenu *m = [[NSMenu alloc] initWithTitle:title];
  host.submenu = m;
  return m;
}
static void add_play(NSMenu *m, const char *en, int cmd) {
  add(m, S(en), @selector(playback:), @"", 0, handler).tag = cmd;
}
static void add_tabs(NSMenu *m, BOOL keys) {
  const char *word;
  for (int n = 0, tab; (tab = app_menu_tab(n, &word)) >= 0; n++) {
    NSString *key = keys && n < 9 ? [NSString stringWithFormat:@"%d", n + 1] : @"";
    add(m, [NSString stringWithUTF8String:word], @selector(go:), key, NSEventModifierFlagCommand, handler).tag =
        PM_TAB + tab;
  }
}
/* the Go menu lists the tabs that are on the bar: one can come and go (Settings, an addon with channels) */
static void go_tick(void) {
  unsigned now = 0;
  const char *word;
  for (int n = 0, tab; (tab = app_menu_tab(n, &word)) >= 0; n++)
    now |= 1u << tab;
  if (now == goTabs)
    return;
  goTabs = now;
  [goMenu removeAllItems];
  add_tabs(goMenu, YES);
}
/* the Dock icon's: a film's Play and Next episode, else the first of Continue Watching and the tabs */
static NSMenu *dock_menu(void) {
  NSMenu *m = [[NSMenu alloc] initWithTitle:@""];
  char name[256];
  if (player_open()) {
    add_play(m, "Play", PM_PLAY);
    if (player_episode_steps())
      add_play(m, "Next episode", PM_NEXT_EP);
    return m;
  }
  for (int n = 0; app_menu_continue(n, name, sizeof name); n++) {
    if (!n)
      add(m, S("Continue Watching"), nil, @"", 0, nil);
    NSMenuItem *it = add(m, [NSString stringWithUTF8String:name] ?: @"?", @selector(go:), @"", 0, handler);
    it.tag = PM_CONTINUE + n;
    it.indentationLevel = 1;
  }
  if (m.numberOfItems)
    [m addItem:[NSMenuItem separatorItem]];
  if (app_search_ok()) {
    add(m, S("Search"), @selector(search:), @"", 0, handler);
    add_tabs(m, NO);
  }
  return m;
}
static void build(void) {
  const NSEventModifierFlags CMD = NSEventModifierFlagCommand;
  NSMenu *bar = [[NSMenu alloc] initWithTitle:@""];
  NSString *app = @"Origin";

  NSMenu *a = sub(bar, app);
  add(a, S("About Origin"), @selector(orderFrontStandardAboutPanel:), @"", 0, nil);
  [a addItem:[NSMenuItem separatorItem]];
  add(a, [S("Settings") stringByAppendingString:@"…"], @selector(settings:), @",", CMD, handler);
  [a addItem:[NSMenuItem separatorItem]];
  NSMenu *svc = sub(a, S("Services"));
  NSApp.servicesMenu = svc;
  [a addItem:[NSMenuItem separatorItem]];
  add(a, S("Hide Origin"), @selector(hide:), @"h", CMD, nil);
  add(a, S("Hide Others"), @selector(hideOtherApplications:), @"h", CMD | NSEventModifierFlagOption, nil);
  add(a, S("Show All"), @selector(unhideAllApplications:), @"", 0, nil);
  [a addItem:[NSMenuItem separatorItem]];
  add(a, S("Quit Origin"), @selector(terminate:), @"q", CMD, nil);

  /* Cut, Copy and Select All act on the text line being edited and are dimmed when there is none; Paste also goes to a
     card that wants a pasted code. The menu owns these keys, so the app's text lines get them from here */
  NSMenu *e = sub(bar, S("Edit"));
  add(e, S("Cut"), @selector(cut:), @"x", CMD, handler);
  add(e, S("Copy"), @selector(copy:), @"c", CMD, handler);
  add(e, S("Paste"), @selector(paste:), @"v", CMD, handler);
  add(e, S("Select All"), @selector(selectAll:), @"a", CMD, handler);
  [e addItem:[NSMenuItem separatorItem]];
  add(e, S("Search"), @selector(search:), @"f", CMD, handler);

  NSMenu *v = sub(bar, S("View"));
  add(v, S("Enter Full Screen"), @selector(fullscreen:), @"f", CMD | NSEventModifierFlagControl, handler);

  goMenu = sub(bar, S("Go"));
  goTabs = 0;

  /* (without the letters the keyboard has for these over a film: as a menu's keys they would take the letters of every
     text line) */
  NSMenu *p = sub(bar, S("Playback"));
  add_play(p, "Play", PM_PLAY);
  add_play(p, "Skip Back", PM_BACKW);
  add_play(p, "Skip Forward", PM_FORW);
  [p addItem:[NSMenuItem separatorItem]];
  add_play(p, "Next episode", PM_NEXT_EP);
  add_play(p, "Previous episode", PM_PREV_EP);
  [p addItem:[NSMenuItem separatorItem]];
  add_play(p, "Faster", PM_FASTER);
  add_play(p, "Slower", PM_SLOWER);
  [p addItem:[NSMenuItem separatorItem]];
  add_play(p, "Sound on or off", PM_MUTE);
  add_play(p, "Mini player", PM_MINI);

  NSMenu *w = sub(bar, S("Window"));
  add(w, S("Close"), @selector(closeTop:), @"w", CMD, handler);
  add(w, S("Minimize"), @selector(performMiniaturize:), @"m", CMD, nil);
  add(w, S("Zoom"), @selector(performZoom:), @"", 0, nil);
  [w addItem:[NSMenuItem separatorItem]];
  add(w, S("Bring All to Front"), @selector(arrangeInFront:), @"", 0, nil);

  NSMenu *h = sub(bar, S("Help"));
  add(h, S("Origin on GitHub"), @selector(help:), @"", 0, handler);
  add(h, S("Report an Issue…"), @selector(issue:), @"", 0, handler);

  NSApp.mainMenu = bar;
  NSApp.windowsMenu = w;
  NSApp.helpMenu = h;
  builtGen = i18n_gen();
}
static void dump(void) {
  [NSApp.mainMenu update];
  NSMenuItem *dock = [[NSMenuItem alloc] initWithTitle:@"(Dock)" action:nil keyEquivalent:@""];
  dock.submenu = dock_menu();
  for (NSMenuItem *top in [NSApp.mainMenu.itemArray arrayByAddingObject:dock]) {
    [top.submenu update];
    fprintf(stderr, "[menu] %s\n", top.title.UTF8String);
    for (NSMenuItem *it in top.submenu.itemArray) {
      if (it.separatorItem)
        continue;
      fprintf(stderr, "[menu]   %-34s key=%s%s%s%s %s\n", it.title.UTF8String,
              (it.keyEquivalentModifierMask & NSEventModifierFlagControl) ? "ctrl+" : "",
              (it.keyEquivalentModifierMask & NSEventModifierFlagOption) ? "opt+" : "",
              (it.keyEquivalentModifierMask & NSEventModifierFlagCommand) ? "cmd+" : "", it.keyEquivalent.UTF8String,
              it.enabled ? "enabled" : "disabled");
    }
  }
}

static int fineWheel;
int plat_wheel_fine(void) {
  return fineWheel;
}
void plat_menu_init(void) {
  @autoreleasepool {
    handler = [OriginMenu new];
    if (NSApp.delegate) /* (SDL's: it has no Dock menu of its own) */
      class_addMethod([NSApp.delegate class], @selector(applicationDockMenu:), (IMP)dock_asked, "@@:@");
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel handler:^NSEvent *(NSEvent *ev) {
      fineWheel = ev.hasPreciseScrollingDeltas; /* (seen before SDL turns it into its event) */
      return ev.momentumPhase != NSEventPhaseNone && player_open() ? nil : ev;
    }];
    /* (on the main thread, and the Mac waits for it to return before it sleeps) */
    [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceWillSleepNotification
                                                                object:nil
                                                                 queue:nil
                                                            usingBlock:^(NSNotification *n) {
                                                              app_sleeps();
                                                            }];
    build();
    if (getenv("SB_MENU_DUMP"))
      dump();
  }
}
/* development: SB_MENU_KEY=",": after a second of frames, Command plus that key goes through the menu bar as a real
   key press would (a script cannot click a menu); SB_MENU_DUMP=1 lists the menus */
static void test_key(void) {
  const char *k = getenv("SB_MENU_KEY");
  if (!k || !*k)
    return;
  NSString *c = [NSString stringWithUTF8String:k];
  NSEventModifierFlags mods = NSEventModifierFlagCommand;
  NSEvent *ev = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:mods timestamp:0
                              windowNumber:0 context:nil characters:c charactersIgnoringModifiers:c isARepeat:NO
                                   keyCode:0];
  fprintf(stderr, "[menu] Command+%s -> %s\n", k, [NSApp.mainMenu performKeyEquivalent:ev] ? "handled" : "not a menu key");
}
int plat_menu_poll(void) {
  static int polls;
  if (!handler)
    return 0;
  @autoreleasepool {
    if (builtGen != i18n_gen()) {
      build();
      if (getenv("SB_MENU_DUMP"))
        dump();
    }
    if (polls % 30 == 0)
      go_tick();
    if (++polls == 60) {
      test_key();
      if (getenv("SB_MENU_DUMP"))
        dump();
    }
  }
  if (!qn)
    return 0;
  int c = queue[0];
  memmove(queue, queue + 1, (size_t)--qn * sizeof queue[0]);
  return c;
}
/* AppKit's own word on whether any of the window shows (it follows covering windows, Spaces and the display's sleep;
   asking is cheap, once a frame) */
int plat_window_occluded(SDL_Window *w) {
  static SDL_Window *was;
  static NSWindow *nw;
  if (w != was) {
    was = w;
    nw = nil;
    SDL_SysWMinfo i;
    SDL_VERSION(&i.version);
    if (SDL_GetWindowWMInfo(w, &i) && i.subsystem == SDL_SYSWM_COCOA)
      nw = i.info.cocoa.window;
  }
  return nw && !(nw.occlusionState & NSWindowOcclusionStateVisible);
}
/* the mini player goes along to every Space and stays over another app's fullscreen, and keeps the corners of a window */
void plat_mini_window(SDL_Window *w, int on) {
  static NSWindowCollectionBehavior was;
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  if (!SDL_GetWindowWMInfo(w, &i) || i.subsystem != SDL_SYSWM_COCOA)
    return;
  NSWindow *nw = i.info.cocoa.window;
  if (on) {
    was = nw.collectionBehavior;
    nw.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
  } else
    nw.collectionBehavior = was;
}
/* Low Power Mode (macOS 12 on), or the power coming from the battery */
int plat_power_saving(void) {
  static Uint32 at;
  static int lv = -1;
  if (lv >= 0 && SDL_GetTicks() - at < 5000)
    return lv;
  at = SDL_GetTicks();
  int was = lv;
  lv = 0;
  @autoreleasepool {
    if (@available(macOS 12.0, *))
      if (NSProcessInfo.processInfo.lowPowerModeEnabled)
        lv = 2;
    CFTypeRef info = lv ? NULL : IOPSCopyPowerSourcesInfo();
    if (info) {
      CFStringRef src = IOPSGetProvidingPowerSourceType(info);
      lv = src && CFStringCompare(src, CFSTR(kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo;
      CFRelease(info);
    }
  }
  if (lv != was && (was >= 0 || lv))
    fprintf(stderr, "[power] %s\n", lv == 2 ? "Low Power Mode" : lv ? "on battery" : "plugged in");
  return lv;
}
