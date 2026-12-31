/* Android's MediaSession. Only the app thread touches the player. */
#include "platform/android/jstr.h"
#include "platform/apple/nowplaying.h"
#include "platform/apple/nowplaying_queue.c"
#include "screens/player.h"
#include <SDL2/SDL.h>
#include <jni.h>
#include <string.h>

static jclass session;
static jmethodID update;

JNIEXPORT void JNICALL Java_tv_stremioorigin_app_SbSession_nativeCommand(JNIEnv *env, jclass cls, jint kind, jdouble pos) {
  if (kind >= NPQ_PLAY && kind <= NPQ_PREV)
    npq_note((NpqKind)kind, pos);
}
void nowplaying_init(void) {
  JNIEnv *e = SDL_AndroidGetJNIEnv();
  if (!e)
    return;
  jclass c = (*e)->FindClass(e, "tv/stremioorigin/app/SbSession");
  if (c) {
    update = (*e)->GetStaticMethodID(e, c, "update", "(ILjava/lang/String;Ljava/lang/String;DDFZI)V");
    if (update)
      session = (*e)->NewGlobalRef(e, c);
    (*e)->DeleteLocalRef(e, c);
  }
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
}

void nowplaying_tick(int away) {
  static int lastState, lastSeek;
  static Uint32 sentAt;
  static float lastRate;
  if (!session)
    return;
  double pos = 0, dur = 0;
  char title[256] = "", sub[256], poster[512];
  int state = away ? 0 : player_cast_state(&pos, &dur, title, sizeof title);
  if (state < 1 || state > 3)
    state = 0;
  int seek = state >= 2 && player_cast_seekable();
  NpqCommand commands[NPQ_SIZE];
  unsigned n = npq_take(commands, state != 0, seek);
  if (n) {
    npq_run(commands, n, state, pos, dur, player_cast);
    sentAt = SDL_GetTicks() - 1000;
    return; /* report the new player on the next tick */
  }
  Uint32 now = SDL_GetTicks();
  float rate = state == 2 ? player_cast_rate() : 0;
  if (state == lastState && (!state || (now - sentAt < 1000 && seek == lastSeek && rate == lastRate)))
    return;
  JNIEnv *e = SDL_AndroidGetJNIEnv();
  if (!e)
    return;
  poster[0] = 0;
  if (state)
    player_media_info(sub, sizeof sub, poster, sizeof poster);
  int lastSteps = state ? player_episode_steps() : 0;
  jstring t = jstr(e, title);
  jstring p = t ? jstr(e, poster) : NULL;
  if (p)
    (*e)->CallStaticVoidMethod(e, session, update, state, t, p, pos, dur, rate, (jboolean)seek, lastSteps);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  else {
    lastState = state;
    lastSeek = seek;
    lastRate = rate;
    sentAt = now;
  }
  if (p)
    (*e)->DeleteLocalRef(e, p);
  if (t)
    (*e)->DeleteLocalRef(e, t);
}
