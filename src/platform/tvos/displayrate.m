/* tvOS: the TV follows the film's frame rate (Settings > Playback). At 60 Hz a film of 24 frames a second shows each of
   them for two and three refreshes in turns, which makes slow camera moves stutter. The system is told the rate of the
   film and picks the output mode; it does so only when its own Match Content setting allows it, and never for a card's
   trailer here. Always an SDR picture: that is what the app draws. Main thread. */
#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <UIKit/UIKit.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <stdio.h>
#include "core/matchrate.h"
#include "core/store.h"
#include "platform/tvos/displayrate.h"
#include "screens/player.h"

int tv_rate_supported(void) {
  if (@available(tvOS 17.0, *))
    return 1;
  return 0;
}

static UIWindow *app_window(void) {
  SDL_Window *w = SDL_GL_GetCurrentWindow();
  SDL_SysWMinfo i;
  SDL_VERSION(&i.version);
  return w && SDL_GetWindowWMInfo(w, &i) && i.subsystem == SDL_SYSWM_UIKIT ? i.info.uikit.window : nil;
}

void tv_rate_follow(float fps) {
  static MatchRate m;
  static float now;
  if (@available(tvOS 17.0, *)) {
    int open = player_open(), on = open && !strcmp(store_get("matchFrameRate", "true"), "true");
    float want = match_rate(&m, on || !open, open, fps, SDL_GetTicks());
    if (want == now)
      return;
    now = want;
    AVDisplayManager *d = app_window().avDisplayManager;
    if (!want) {
      d.preferredDisplayCriteria = nil;
      fprintf(stderr, "[video] refresh rate: the system's own again\n");
      return;
    }
    if (!d.displayCriteriaMatchingEnabled) {
      fprintf(stderr, "[video] refresh rate: %.3f fps, but the Apple TV's Match Content is off\n", want);
      return;
    }
    CMVideoFormatDescriptionRef f = NULL;
    if (CMVideoFormatDescriptionCreate(kCFAllocatorDefault, kCMVideoCodecType_H264, 1920, 1080, NULL, &f) || !f)
      return;
    d.preferredDisplayCriteria = [[AVDisplayCriteria alloc] initWithRefreshRate:want formatDescription:f];
    CFRelease(f);
    fprintf(stderr, "[video] refresh rate: the TV is asked for %.3f Hz\n", want);
  }
}
