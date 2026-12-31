/* Picture in picture, iPhone and iPad: the system's small window over the other apps (core/video.h, SB_PIP).
   The window shows what an AVSampleBufferDisplayLayer holds. That layer lies under the app's own OpenGL view, never
   seen itself, and is made only when it may be needed: the setting is on, or the button was pressed. While the window
   is open mpv draws with the CPU (video_apple.c, pip_engine), as iOS ends an app that uses OpenGL in the back.
   Everything here runs on the main thread, the app's own, but for pip_buffer and pip_show. */
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <UIKit/UIKit.h>
#include "core/video.h"
#include "platform/apple/nowplaying_queue.h"
#include "platform/ios/pip_ios.h"
#include "screens/player.h"
#include <OpenGLES/ES2/gl.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <math.h>
#include <pthread.h>

@interface PipView : UIView
@end
@implementation PipView
+ (Class)layerClass {
  return AVSampleBufferDisplayLayer.class;
}
@end
@interface PipDelegate : NSObject <AVPictureInPictureControllerDelegate, AVPictureInPictureSampleBufferPlaybackDelegate>
@end

static PipView *view;
static AVSampleBufferDisplayLayer *layer;
static AVPictureInPictureController *ctl;
static PipDelegate *del;
static CMTimebaseRef clk; /* the film's time, for the window's progress bar */
static int on; /* the window is open, or opening */
static int leaving; /* the window opens by itself when the app is left (the setting) */
static int isLive;
static int asked; /* the app closes the window itself */
static int restoring; /* the window's own button back to the app */
static int closed; /* the user closed the window */
static int failed;
static Uint32 wantAt; /* the button: the window opens as soon as the system is ready for it */
static Uint32 saidAt; /* the system was last told to open or close it: it passes over the word while it is not ready, so
                         it is told again */

static int away(void) {
  return UIApplication.sharedApplication.applicationState == UIApplicationStateBackground;
}
static void ended(void) {
  if (!on)
    return;
  on = 0;
  pip_engine(0);
  if (!asked && !restoring) { /* its X: the film stops where it is */
    closed = 1;
    player_cast(1, 0);
  }
  fprintf(stderr, "[pip] closed by %s\n", asked ? "the app" : restoring ? "its button back to the app" : "its X");
  asked = restoring = 0;
}

@implementation PipDelegate
- (void)pictureInPictureControllerWillStartPictureInPicture:(AVPictureInPictureController *)c {
  pip_still();
  on = 1;
  asked = restoring = closed = 0;
  wantAt = 0;
  pip_engine(1);
  if (UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
    /* leaving: plat_lifecycle let SDL's own word of it pass (video_pip_leaving), it is said now. No frame is drawn from
       here on, long before the system forbids it */
    SDL_Event e = { .type = SDL_APP_WILLENTERBACKGROUND };
    SDL_PushEvent(&e);
  }
}
- (void)pictureInPictureControllerDidStartPictureInPicture:(AVPictureInPictureController *)c {
  fprintf(stderr, "[pip] open\n");
}
- (void)pictureInPictureController:(AVPictureInPictureController *)c
    failedToStartPictureInPictureWithError:(NSError *)e {
  fprintf(stderr, "[pip] could not open: %s\n", e.description.UTF8String);
  wantAt = 0;
  failed = 1;
  asked = !away(); /* (in the back nothing shows the film any more: it pauses, as when the window is closed) */
  ended();
}
- (void)pictureInPictureController:(AVPictureInPictureController *)c
    restoreUserInterfaceForPictureInPictureStopWithCompletionHandler:(void (^)(BOOL))done {
  restoring = 1; /* (the film's page is still there) */
  done(YES);
}
- (void)pictureInPictureControllerDidStopPictureInPicture:(AVPictureInPictureController *)c {
  ended();
}
- (void)pictureInPictureController:(AVPictureInPictureController *)c setPlaying:(BOOL)playing {
  fprintf(stderr, "[pip] %s\n", playing ? "play" : "pause");
  player_cast(playing ? 2 : 1, 0);
}
- (CMTimeRange)pictureInPictureControllerTimeRangeForPlayback:(AVPictureInPictureController *)c {
  if (isLive)
    return CMTimeRangeMake(kCMTimeNegativeInfinity, kCMTimePositiveInfinity);
  return CMTimeRangeMake(kCMTimeZero, CMTimeMakeWithSeconds(video_duration(), 1000));
}
- (BOOL)pictureInPictureControllerIsPlaybackPaused:(AVPictureInPictureController *)c {
  VidState s = video_state();
  return s != VID_PLAYING && s != VID_BUFFERING && s != VID_LOADING;
}
- (void)pictureInPictureController:(AVPictureInPictureController *)c
         didTransitionToRenderSize:(CMVideoDimensions)size {
}
- (void)pictureInPictureController:(AVPictureInPictureController *)c
                    skipByInterval:(CMTime)by
                 completionHandler:(void (^)(void))done {
  double pos, dur, s = CMTimeGetSeconds(by);
  int st = player_cast_state(&pos, &dur, NULL, 0);
  if (isfinite(s) && player_cast_seekable()) {
    NpqCommand cmd = { NPQ_SEEK, pos + s };
    npq_run(&cmd, 1, st, pos, dur, player_cast);
  }
  done();
}
@end

/* ---- the pictures ---- */
static pthread_mutex_t subM = PTHREAD_MUTEX_INITIALIZER;
static CGImageRef subImg; /* the subtitle that shows now (subM) */

CVPixelBufferRef pip_buffer(int w, int h) {
  static CVPixelBufferPoolRef pool;
  static int pw, ph;
  if (!pool || pw != w || ph != h) {
    CVPixelBufferPoolRelease(pool);
    pool = NULL;
    NSDictionary *a = @{
      (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
      (id)kCVPixelBufferWidthKey : @(w),
      (id)kCVPixelBufferHeightKey : @(h),
      (id)kCVPixelBufferBytesPerRowAlignmentKey : @64,
      (id)kCVPixelBufferIOSurfacePropertiesKey : @{}
    };
    if (CVPixelBufferPoolCreate(NULL, NULL, (__bridge CFDictionaryRef)a, &pool))
      return NULL;
    pw = w;
    ph = h;
  }
  CVPixelBufferRef b = NULL;
  return CVPixelBufferPoolCreatePixelBuffer(NULL, pool, &b) ? NULL : b;
}
static void sub_over(CVPixelBufferRef b) {
  pthread_mutex_lock(&subM);
  CGImageRef img = CGImageRetain(subImg);
  pthread_mutex_unlock(&subM);
  if (!img)
    return;
  CVPixelBufferLockBaseAddress(b, 0);
  size_t w = CVPixelBufferGetWidth(b), h = CVPixelBufferGetHeight(b), iw = CGImageGetWidth(img), ih = CGImageGetHeight(img);
  CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
  CGContextRef g = CGBitmapContextCreate(CVPixelBufferGetBaseAddress(b), w, h, 8, CVPixelBufferGetBytesPerRow(b), cs,
                                         (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
  if (g)
    CGContextDrawImage(g, CGRectMake(((double)w - iw) / 2, h * 0.05, iw, ih), img);
  CGContextRelease(g);
  CGColorSpaceRelease(cs);
  CVPixelBufferUnlockBaseAddress(b, 0);
  CGImageRelease(img);
}
void pip_show(CVPixelBufferRef b) {
  CMVideoFormatDescriptionRef f = NULL;
  CMSampleBufferRef s = NULL;
  sub_over(b);
  CMSampleTimingInfo t = { kCMTimeInvalid, clk ? CMTimebaseGetTime(clk) : kCMTimeZero, kCMTimeInvalid };
  if (!CMVideoFormatDescriptionCreateForImageBuffer(NULL, b, &f) &&
      !CMSampleBufferCreateReadyWithImageBuffer(NULL, b, f, &t, &s)) {
    CFMutableDictionaryRef d =
        (CFMutableDictionaryRef)CFArrayGetValueAtIndex(CMSampleBufferGetSampleAttachmentsArray(s, YES), 0);
    CFDictionarySetValue(d, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
    if (layer.status == AVQueuedSampleBufferRenderingStatusFailed)
      [layer flush]; /* (the system took its decoder away in the back) */
    [layer enqueueSampleBuffer:s];
  }
  if (s)
    CFRelease(s);
  if (f)
    CFRelease(f);
  CVPixelBufferRelease(b);
}
/* the app draws the text subtitles itself, over a picture the window does not get: the words are drawn into the
   window's pictures instead, larger than on the film's page, as the window is small */
void video_pip_sub(const char *text) {
  static char shown[1024];
  if (!strcmp(shown, text))
    return;
  snprintf(shown, sizeof shown, "%s", text);
  int w, h;
  pip_shape(&w, &h);
  CGImageRef img = NULL;
  @autoreleasepool { /* (the main thread never goes back to the system's own loop, which would empty it) */
    NSString *str = text[0] && w > 0 ? [NSString stringWithUTF8String:text] : nil;
    if (str) {
      CGFloat px = (w < h ? w : h) * 0.075;
      NSMutableParagraphStyle *p = [NSMutableParagraphStyle new];
      p.alignment = NSTextAlignmentCenter;
      NSDictionary *fill = @{
        NSFontAttributeName : [UIFont systemFontOfSize:px weight:UIFontWeightSemibold],
        NSForegroundColorAttributeName : UIColor.whiteColor,
        NSParagraphStyleAttributeName : p
      };
      NSMutableDictionary *edge = [fill mutableCopy];
      edge[NSStrokeColorAttributeName] = UIColor.blackColor;
      edge[NSStrokeWidthAttributeName] = @16;
      CGRect r = [str boundingRectWithSize:CGSizeMake(w * 0.92, h * 0.6)
                                   options:NSStringDrawingUsesLineFragmentOrigin
                                attributes:fill
                                   context:nil];
      CGRect in = CGRectMake(px / 4, px / 4, ceil(r.size.width), ceil(r.size.height));
      UIGraphicsImageRendererFormat *f = [UIGraphicsImageRendererFormat new];
      f.scale = 1;
      f.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
      UIImage *i = [[[UIGraphicsImageRenderer alloc]
          initWithSize:CGSizeMake(ceil(in.size.width + px / 2), ceil(in.size.height + px / 2))
                format:f] imageWithActions:^(UIGraphicsImageRendererContext *g) {
        [str drawWithRect:in options:NSStringDrawingUsesLineFragmentOrigin attributes:edge context:nil];
        [str drawWithRect:in options:NSStringDrawingUsesLineFragmentOrigin attributes:fill context:nil];
      }];
      img = CGImageRetain(i.CGImage);
    }
  }
  pthread_mutex_lock(&subM);
  CGImageRef old = subImg;
  subImg = img;
  pthread_mutex_unlock(&subM);
  CGImageRelease(old);
}

/* ---- the window ---- */
static int setup(void) {
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  SDL_Window *w = SDL_GL_GetCurrentWindow();
  if (!w || !SDL_GetWindowWMInfo(w, &i) || i.subsystem != SDL_SYSWM_UIKIT)
    return 0;
  UIWindow *uw = i.info.uikit.window;
  view = [[PipView alloc] initWithFrame:uw.bounds];
  view.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  view.userInteractionEnabled = NO;
  [uw insertSubview:view atIndex:0];
  layer = (AVSampleBufferDisplayLayer *)view.layer;
  layer.videoGravity = AVLayerVideoGravityResizeAspect;
  CMTimebaseCreateWithSourceClock(NULL, CMClockGetHostTimeClock(), &clk);
  layer.controlTimebase = clk;
  del = [PipDelegate new];
  ctl = [[AVPictureInPictureController alloc]
      initWithContentSource:[[AVPictureInPictureControllerContentSource alloc] initWithSampleBufferDisplayLayer:layer
                                                                                               playbackDelegate:del]];
  ctl.delegate = del;
  static id seen;
  if (!seen) /* the frames of the way out are finished before the system forbids OpenGL */
    seen = [NSNotificationCenter.defaultCenter addObserverForName:UISceneDidEnterBackgroundNotification
                                                           object:nil
                                                            queue:nil
                                                       usingBlock:^(NSNotification *n) {
                                                         if (ctl)
                                                           glFinish();
                                                       }];
  pip_still(); /* (without a picture in the layer the system does not open the window) */
  return 1;
}
static void drop(void) {
  ctl.canStartPictureInPictureAutomaticallyFromInline = NO;
  ctl.delegate = nil;
  ctl = nil;
  del = nil;
  layer.controlTimebase = NULL;
  [layer flushAndRemoveImage];
  layer = nil;
  [view removeFromSuperview];
  view = nil;
  if (clk)
    CFRelease(clk);
  clk = NULL;
  wantAt = 0;
  leaving = 0;
}
static int say_again(void) {
  Uint32 now = SDL_GetTicks();
  if (saidAt && now - saidAt < 250)
    return 0;
  saidAt = now | 1;
  return 1;
}
static void say_stop(void) {
  if (on && asked && say_again())
    [ctl stopPictureInPicture];
}
int video_pip_supported(void) {
  static int v = -1;
  if (v < 0)
    v = AVPictureInPictureController.isPictureInPictureSupported;
  return v;
}
int video_pip(void) {
  return on;
}
int video_pip_leaving(void) {
  return ctl && !on && leaving && ctl.isPictureInPicturePossible && pip_rate() > 0;
}
int video_pip_closed(void) {
  int c = closed;
  closed = 0;
  return c;
}
int video_pip_failed(void) {
  int f = failed;
  failed = 0;
  return f;
}
void video_pip_stop(void) {
  wantAt = 0;
  if (on && !asked) {
    asked = 1;
    saidAt = 0;
  }
}
void video_pip_toggle(void) {
  if (on)
    video_pip_stop();
  else {
    wantAt = SDL_GetTicks() | 1;
    saidAt = 0;
  }
}
void video_pip_tick(int film, int byItself, int live) {
  /* mpv takes the picture up again where the sound is by reading that part of the film once more. From a server that
     cannot send it, it would go on at the end of what is loaded, a minute or more ahead: no window for such a film. (A
     live channel is loaded no further than it has got to) */
  if (film && !live && !on && !pip_seekable()) {
    if (wantAt)
      failed = 1;
    film = 0;
  }
  /* (a film that was in the window once goes there again by itself when the app is left, whatever was asked for: with
     the setting off nothing is kept after the button's window) */
  if (ctl && !on && !byItself && !wantAt)
    drop();
  if (!film) {
    video_pip_stop();
    if (ctl && !on)
      drop();
    say_stop();
    return;
  }
  if (!ctl && (!(byItself || wantAt) || !video_pip_supported() || !setup()))
    return;
  if (byItself != leaving) {
    leaving = byItself;
    ctl.canStartPictureInPictureAutomaticallyFromInline = byItself;
  }
  if (wantAt && !on) {
    if (SDL_GetTicks() - wantAt > 3000) {
      fprintf(stderr, "[pip] the system does not offer it now\n");
      wantAt = 0;
      failed = 1;
    } else if (ctl.isPictureInPicturePossible && say_again())
      [ctl startPictureInPicture];
  }
  say_stop();
  if (live != isLive || !!ctl.requiresLinearPlayback != live) {
    isLive = live;
    ctl.requiresLinearPlayback = live;
  }
  static double durTold;
  static int stTold = -1;
  double r = pip_rate(), t = video_time(), d = video_duration();
  int st = video_state();
  if (CMTimebaseGetRate(clk) != r)
    CMTimebaseSetRate(clk, r);
  if (fabs(CMTimeGetSeconds(CMTimebaseGetTime(clk)) - t) > 0.3)
    CMTimebaseSetTime(clk, CMTimeMakeWithSeconds(t, 1000));
  if (st != stTold || fabs(d - durTold) > 0.5) {
    stTold = st;
    durTold = d;
    [ctl invalidatePlaybackState];
  }
  if (on && !away() && (st == VID_ENDED || st == VID_ERROR))
    video_pip_stop(); /* (what comes after the film is on the app's own page. With the app in the back the system does not
                         close the window for it: the last picture stays, until the user closes it or comes back) */
}
