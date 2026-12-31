/* Now Playing and the system's media commands (nowplaying.h). The player is only read and driven through the calls a
   phone's remote uses (player_cast_state, player_cast): this file holds no state of the film. The system calls the
   command handlers on a thread of its own: they only note the command, and nowplaying_tick runs it on the app thread. */
#import <MediaPlayer/MediaPlayer.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <AVFoundation/AVFoundation.h>
#else
#import <AppKit/AppKit.h>
#endif
#include "platform/apple/nowplaying.h"
#include "platform/apple/nowplaying_queue.h"
#include "screens/player.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static int started;
static MPRemoteCommandHandlerStatus note(NpqKind kind, double position) {
  return npq_note(kind, position) ? MPRemoteCommandHandlerStatusSuccess : MPRemoteCommandHandlerStatusCommandFailed;
}

static void audio_session(int on) {
  /* SDL's own sounds (the interface's, when its device opens again) take the film's category only while a film plays,
     so a click then does not make the app a mixable one that Now Playing passes over; the rest of the time SDL's
     default (Playback mixed with the other apps, which it ducks), so a click never stops someone's music */
  if (on)
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");
  else
    SDL_ResetHint(SDL_HINT_AUDIO_CATEGORY);
#if TARGET_OS_IPHONE
  /* the film's sound is not silenced by a phone's ring switch, and it is the session Now Playing follows */
  AVAudioSession *s = [AVAudioSession sharedInstance];
  NSError *err = nil;
  if (on) {
    [s setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeMoviePlayback options:0 error:&err];
    [s setActive:YES error:&err];
  } else
    [s setActive:NO withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:&err]; /* (busy: kept) */
#else
  (void)on;
#endif
}

#if TARGET_OS_IPHONE
static atomic_int filmOn; /* a film has the session (read on the system's threads) */
/* worn or carried: the ones whose going away means that nobody is listening. A TV's cable that is switched is not */
static int worn(AVAudioSessionRouteDescription *r) {
  for (AVAudioSessionPortDescription *p in r.outputs)
    if ([@[ AVAudioSessionPortHeadphones, AVAudioSessionPortBluetoothA2DP, AVAudioSessionPortBluetoothLE,
            AVAudioSessionPortBluetoothHFP, AVAudioSessionPortUSBAudio, AVAudioSessionPortCarAudio ]
            containsObject:p.portType])
      return 1;
  return 0;
}
static void cuts_watch(void) {
  NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
  [c addObserverForName:AVAudioSessionRouteChangeNotification
                 object:nil
                  queue:nil
             usingBlock:^(NSNotification *n) {
               if ([n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue] ==
                       AVAudioSessionRouteChangeReasonOldDeviceUnavailable &&
                   worn(n.userInfo[AVAudioSessionRouteChangePreviousRouteKey]))
                 npq_cut(NPQ_CUT_ROUTE);
             }];
  [c addObserverForName:AVAudioSessionInterruptionNotification
                 object:nil
                  queue:nil
             usingBlock:^(NSNotification *n) {
               if ([n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] ==
                   AVAudioSessionInterruptionTypeBegan) {
                 npq_cut(NPQ_CUT_BEGAN);
                 return;
               }
               if (atomic_load(&filmOn)) /* (the system took it: no sound until it is asked for again) */
                 [[AVAudioSession sharedInstance] setActive:YES error:nil];
               npq_cut([n.userInfo[AVAudioSessionInterruptionOptionKey] unsignedIntegerValue] &
                               AVAudioSessionInterruptionOptionShouldResume
                           ? NPQ_CUT_RESUME
                           : NPQ_CUT_ENDED);
             }];
}
#endif

void nowplaying_init(void) {
  if (started)
    return;
  started = 1;
#if TARGET_OS_IPHONE
  AVAudioSession *s = [AVAudioSession sharedInstance];
  /* (not active yet: music goes on until a film plays) */
  [s setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeMoviePlayback options:0 error:nil];
  cuts_watch();
#endif
  MPRemoteCommandCenter *c = [MPRemoteCommandCenter sharedCommandCenter];
  [c.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_PLAY, 0);
  }];
  [c.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_PAUSE, 0);
  }];
  [c.togglePlayPauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_TOGGLE, 0);
  }];
  c.skipBackwardCommand.preferredIntervals = @[ @(NPQ_SKIP_S) ];
  c.skipForwardCommand.preferredIntervals = @[ @(NPQ_SKIP_S) ];
  [c.skipBackwardCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_SKIP_BACK, 0);
  }];
  [c.skipForwardCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_SKIP_FWD, 0);
  }];
  [c.changePlaybackPositionCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    if (![e isKindOfClass:[MPChangePlaybackPositionCommandEvent class]])
      return MPRemoteCommandHandlerStatusCommandFailed;
    double position = ((MPChangePlaybackPositionCommandEvent *)e).positionTime;
    return isfinite(position) && position >= 0 ? note(NPQ_SEEK, position) : MPRemoteCommandHandlerStatusCommandFailed;
  }];
#if TARGET_OS_OSX /* a Mac's Next and Previous media keys: the next episode, or the one before (a phone's and an Apple
                     TV's controls keep their 10-second skips) */
  [c.nextTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_NEXT, 0);
  }];
  [c.previousTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    return note(NPQ_PREV, 0);
  }];
#endif
  /* off until a film plays; the ones this app has no use for are never on */
  c.nextTrackCommand.enabled = c.previousTrackCommand.enabled = c.stopCommand.enabled = NO;
  c.seekForwardCommand.enabled = c.seekBackwardCommand.enabled = c.changePlaybackRateCommand.enabled = NO;
  c.playCommand.enabled = c.pauseCommand.enabled = c.togglePlayPauseCommand.enabled = NO;
  c.skipBackwardCommand.enabled = c.skipForwardCommand.enabled = c.changePlaybackPositionCommand.enabled = NO;
}

static void commands_enable(int on) {
  MPRemoteCommandCenter *c = [MPRemoteCommandCenter sharedCommandCenter];
  c.playCommand.enabled = c.pauseCommand.enabled = c.togglePlayPauseCommand.enabled = on;
}
/* skip and scrub are separate: on only while the film can be sought (not while it loads) */
static void seek_commands_enable(int on) {
  MPRemoteCommandCenter *c = [MPRemoteCommandCenter sharedCommandCenter];
  c.skipBackwardCommand.enabled = c.skipForwardCommand.enabled = c.changePlaybackPositionCommand.enabled = on;
}

static void cast_command(int cmd, double pos) { player_cast(cmd, pos); }

/* the poster beside the title: fetched once per address by the system's own loader, on its thread; the tick takes it
   when it is in (artUrl names the one wanted: an answer for an earlier film is dropped) */
#if TARGET_OS_OSX
typedef NSImage ArtImage;
#else
typedef UIImage ArtImage;
#endif
static char artUrl[512];
static ArtImage *artIn;
static MPMediaItemArtwork *art;
static int art_take(void) { /* 1: a new picture is in */
  ArtImage *img = nil;
  @synchronized([MPNowPlayingInfoCenter class]) {
    img = artIn;
    artIn = nil;
  }
  if (!img)
    return 0;
  art = [[MPMediaItemArtwork alloc] initWithBoundsSize:img.size
                                        requestHandler:^ArtImage *(CGSize size) {
                                          return img;
                                        }];
  return 1;
}
static void art_want(const char *url) {
  if (!strcmp(url, artUrl))
    return;
  @synchronized([MPNowPlayingInfoCenter class]) {
    snprintf(artUrl, sizeof artUrl, "%s", url);
    artIn = nil;
  }
  art = nil;
  NSString *want = [NSString stringWithUTF8String:url];
  NSURL *u = strncmp(url, "https://", 8) && strncmp(url, "http://", 7) ? nil : [NSURL URLWithString:want ?: @""];
  if (!u)
    return;
  [[[NSURLSession sharedSession]
        dataTaskWithURL:u
      completionHandler:^(NSData *data, NSURLResponse *resp, NSError *err) {
        ArtImage *img = data && !err ? [[ArtImage alloc] initWithData:data] : nil;
        if (!img)
          return;
        @synchronized([MPNowPlayingInfoCenter class]) {
          if (!strcmp(artUrl, want.UTF8String))
            artIn = img;
        }
      }] resume];
}

void nowplaying_tick(int away) {
  if (!started)
    return;
  static int lastState = -1, active, shown, commandsOn, seekCmdsOn, stepsOn;
  static char lastTitle[160], lastSub[240];
  static double shownPos, shownDur, shownRate;
  static Uint32 shownAt;
  double pos, dur;
  char title[160];
  int state = player_cast_state(&pos, &dur, title, sizeof title);
  int on = state >= 1 && state <= 3; /* loading, playing, paused */
  int allow = on && !away;
  int seekable = allow && state >= 2 && state <= 3 && player_cast_seekable();
  NpqCommand cmds[NPQ_SIZE];
  unsigned count = npq_take(cmds, allow, seekable);
  if (allow != commandsOn) {
    commandsOn = allow;
    commands_enable(allow);
  }
  if (seekable != seekCmdsOn) {
    seekCmdsOn = seekable;
    seek_commands_enable(seekable);
  }
#if TARGET_OS_OSX
  int steps = allow ? player_episode_steps() : 0;
  if (steps != stepsOn) { /* (on only where there is an episode to go to) */
    stepsOn = steps;
    MPRemoteCommandCenter *c = [MPRemoteCommandCenter sharedCommandCenter];
    c.nextTrackCommand.enabled = (steps & 1) != 0;
    c.previousTrackCommand.enabled = (steps & 2) != 0;
  }
#else
  (void)stepsOn;
#endif
  if (count) {
    npq_run(cmds, count, state, pos, dur, cast_command);
    state = player_cast_state(&pos, &dur, title, sizeof title);
    on = state >= 1 && state <= 3;
  }
#if TARGET_OS_IPHONE
  atomic_store(&filmOn, on);
  int cut = npq_cut_take(allow, state);
  if (cut) {
    fprintf(stderr, "[player] the system's sound: %s\n", cut == 1 ? "taken away, paused" : "back, playing on");
    cast_command(cut, 0);
    state = player_cast_state(&pos, &dur, title, sizeof title);
    on = state >= 1 && state <= 3;
  }
#endif
  Uint32 now = SDL_GetTicks();
  char sub[240], poster[512];
  player_media_info(sub, sizeof sub, poster, sizeof poster);
  if (on)
    art_want(poster);
  int newArt = art_take();
  if (!on) {
    if (active) {
      active = shown = 0;
      [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = nil;
      [MPNowPlayingInfoCenter defaultCenter].playbackState = MPNowPlayingPlaybackStateStopped;
      audio_session(0);
    }
    lastState = state;
    return;
  }
  if (away) { /* paused by leaving, and its commands are off: no card that cannot play it on; it is back with the app */
    if (shown) {
      shown = 0;
      [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = nil;
      [MPNowPlayingInfoCenter defaultCenter].playbackState = MPNowPlayingPlaybackStateStopped;
    }
    return;
  }
  /* a change is told at once; a film that plays only drifts from what the system extrapolates, so it is told again when
     a seek moved it, or now and then */
  double rate = state == 2 ? player_cast_rate() : 0; /* what the film plays at, a boost included */
  double expected = shownPos + (state == 2 && lastState == 2 ? (now - shownAt) / 1000.0 * shownRate : 0);
  int changed = !shown || state != lastState || strcmp(title, lastTitle) || strcmp(sub, lastSub) || newArt ||
                fabs(dur - shownDur) > 1 || fabs(pos - expected) > 1.5 || fabs(rate - shownRate) > 0.01 ||
                now - shownAt > 30000;
  lastState = state;
  if (!changed)
    return;
  if (!active) {
    active = 1;
    audio_session(1);
  }
  shown = 1;
  snprintf(lastTitle, sizeof lastTitle, "%s", title);
  snprintf(lastSub, sizeof lastSub, "%s", sub);
  shownPos = pos;
  shownDur = dur;
  shownRate = rate;
  shownAt = now;
  NSMutableDictionary *d = [NSMutableDictionary dictionary];
  d[MPMediaItemPropertyTitle] = [NSString stringWithUTF8String:title[0] ? title : "Origin"] ?: @"Origin";
  if (sub[0])
    d[MPMediaItemPropertyArtist] = [NSString stringWithUTF8String:sub];
  if (art)
    d[MPMediaItemPropertyArtwork] = art;
  d[MPNowPlayingInfoPropertyMediaType] = @(MPNowPlayingInfoMediaTypeVideo);
  d[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(pos);
  d[MPNowPlayingInfoPropertyPlaybackRate] = @(rate);
  d[MPNowPlayingInfoPropertyDefaultPlaybackRate] = @(1.0);
  if (dur > 0)
    d[MPMediaItemPropertyPlaybackDuration] = @(dur);
  PlayerNow pn;
  if (dur <= 0 && player_now(&pn) && pn.channel)
    d[MPNowPlayingInfoPropertyIsLiveStream] = @YES; /* (no length to show, and none missing) */
  [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = d;
  [MPNowPlayingInfoCenter defaultCenter].playbackState =
      state == 2 ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;
}
