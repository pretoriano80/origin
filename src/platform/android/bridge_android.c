#include "platform/android/jstr.h"
#include "platform/plat.h"
#include "platform/mem.h"
#include "core/shortcuts.h"
#include "core/app.h"
#include "core/form.h"
#include "core/i18n.h"
#include <SDL2/SDL.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static jclass upd;
static jmethodID mStart, mPoll, mHold;
static JNIEnv *env(void) {
  return (JNIEnv *)SDL_AndroidGetJNIEnv();
}
static int ready(JNIEnv *e) {
  if (upd)
    return 1;
  if (!e)
    return 0;
  jclass c = (*e)->FindClass(e, "tv/stremioorigin/app/SbUpdater");
  if (!c) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  upd = (*e)->NewGlobalRef(e, c);
  (*e)->DeleteLocalRef(e, c);
  mStart = (*e)->GetStaticMethodID(e, upd, "start", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z");
  mPoll = (*e)->GetStaticMethodID(e, upd, "poll", "()Ljava/lang/String;");
  mHold = (*e)->GetStaticMethodID(e, upd, "hold", "(Z)V");
  if (!mStart || !mPoll || !mHold) {
    (*e)->ExceptionClear(e);
    (*e)->DeleteGlobalRef(e, upd); /* (asked again at the next poll: one reference each time otherwise) */
    upd = NULL;
    return 0;
  }
  return 1;
}
int plat_install_start(const char *url, const char *sha256, const char *version) {
  JNIEnv *e = env();
  if (!ready(e))
    return 0;
  jstring a = (*e)->NewStringUTF(e, url), b = (*e)->NewStringUTF(e, sha256), c = (*e)->NewStringUTF(e, version);
  jboolean ok = (*e)->CallStaticBooleanMethod(e, upd, mStart, a, b, c);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionDescribe(e);
    (*e)->ExceptionClear(e);
    ok = 0;
  }
  (*e)->DeleteLocalRef(e, a);
  (*e)->DeleteLocalRef(e, b);
  (*e)->DeleteLocalRef(e, c);
  return ok != 0;
}
void plat_install_hold(int on) {
  JNIEnv *e = env();
  if (!ready(e))
    return;
  (*e)->CallStaticVoidMethod(e, upd, mHold, (jboolean)(on != 0));
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
}
/* the Java side answers "<state>|<message>" */
int plat_install_poll(char *msg, int cap) {
  msg[0] = 0;
  JNIEnv *e = env();
  if (!ready(e))
    return -1;
  jstring js = (jstring)(*e)->CallStaticObjectMethod(e, upd, mPoll);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    snprintf(msg, (size_t)cap, "internal error");
    return -1;
  }
  const char *s = js ? (*e)->GetStringUTFChars(e, js, NULL) : NULL;
  int st = 0;
  if (s) {
    st = s[0] == '-' ? -1 : s[0] == '1' ? 1 : 0;
    const char *bar = strchr(s, '|');
    snprintf(msg, (size_t)cap, "%s", bar ? bar + 1 : "");
    (*e)->ReleaseStringUTFChars(e, js, s);
  }
  if (js)
    (*e)->DeleteLocalRef(e, js);
  return st;
}

/* ---- phones and tablets: MainActivity's ui* methods (each hops to the UI thread itself) ---- */
static jclass act;
static jmethodID mDens;
static jmethodID mOri, mImm, mHap, mSafe, mOpen, mBrG, mBrS, mVoG, mVoS, mGest, mFont, mKbd, mSr, mSay,
    mDownloadNetwork, mDownloadStatus, mMobileData, mDownloadWords;
static SDL_atomic_t touchCancelEv; /* the event type, registered once on the app thread (0 not yet, -1 none to be had);
                                      SDL_PushEvent is thread-safe */
static int act_ready(JNIEnv *e) {
  if (act)
    return 1;
  if (!e)
    return 0;
  jclass c = (*e)->FindClass(e, "tv/stremioorigin/app/MainActivity");
  if (!c) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  act = (*e)->NewGlobalRef(e, c);
  (*e)->DeleteLocalRef(e, c);
  mOri = (*e)->GetStaticMethodID(e, act, "uiOrientation", "(I)V");
  mImm = (*e)->GetStaticMethodID(e, act, "uiImmersive", "(I)V");
  mHap = (*e)->GetStaticMethodID(e, act, "uiHaptic", "(I)V");
  mSafe = (*e)->GetStaticMethodID(e, act, "uiSafeArea", "()Ljava/lang/String;");
  mOpen = (*e)->GetStaticMethodID(e, act, "uiOpenUrl", "(Ljava/lang/String;)Z");
  mBrG = (*e)->GetStaticMethodID(e, act, "uiBrightnessGet", "()I");
  mBrS = (*e)->GetStaticMethodID(e, act, "uiBrightnessSet", "(I)V");
  mVoG = (*e)->GetStaticMethodID(e, act, "uiVolumeGet", "()I");
  mVoS = (*e)->GetStaticMethodID(e, act, "uiVolumeSet", "(I)I");
  mGest = (*e)->GetStaticMethodID(e, act, "uiGestureInsets", "()Ljava/lang/String;");
  mFont = (*e)->GetStaticMethodID(e, act, "uiFontScale", "()I");
  mDens = (*e)->GetStaticMethodID(e, act, "uiDensity", "()I");
  mKbd = (*e)->GetStaticMethodID(e, act, "uiKeyboardKind", "(I)V");
  mSr = (*e)->GetStaticMethodID(e, act, "uiScreenReader", "()I");
  mSay = (*e)->GetStaticMethodID(e, act, "uiAnnounce", "([B)V");
  mDownloadNetwork = (*e)->GetStaticMethodID(e, act, "uiDownloadNetwork", "(Z)Z");
  mDownloadStatus = (*e)->GetStaticMethodID(e, act, "uiDownloadStatus", "(IZ)Z");
  mMobileData = (*e)->GetStaticMethodID(e, act, "uiMobileData", "()Z");
  mDownloadWords = (*e)->GetStaticMethodID(e, act, "uiDownloadWords", "([B)V");
  if (!mOri || !mImm || !mHap || !mSafe || !mOpen || !mBrG || !mBrS || !mVoG || !mVoS || !mGest || !mFont || !mKbd ||
      !mSr || !mSay || !mDownloadNetwork || !mDownloadStatus || !mMobileData || !mDownloadWords) {
    (*e)->ExceptionClear(e);
    (*e)->DeleteGlobalRef(e, act);
    act = NULL;
    return 0;
  }
  return 1;
}
int plat_download_network(int wifiOnly) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return 0;
  jboolean allowed = (*e)->CallStaticBooleanMethod(e, act, mDownloadNetwork, wifiOnly ? JNI_TRUE : JNI_FALSE);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  return allowed != 0;
}
int plat_mobile_data(void) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return 0;
  jboolean on = (*e)->CallStaticBooleanMethod(e, act, mMobileData);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  return on != 0;
}
/* the words of the downloads' notifications, in the app's language: a line each, as SbDownloads.words has them. (Bytes,
   as in plat_announce) */
static void download_words(JNIEnv *e) {
  static unsigned told;
  if (told == i18n_gen() + 1)
    return;
  told = i18n_gen() + 1;
  char t[600];
  snprintf(t, sizeof t, "%s\n%s\n%s", T("Video downloads"), T("Downloading for offline viewing"),
           T("Downloads stopped. Open Origin to go on."));
  jsize n = (jsize)strlen(t);
  jbyteArray a = (*e)->NewByteArray(e, n);
  if (a) {
    (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)t);
    (*e)->CallStaticVoidMethod(e, act, mDownloadWords, a);
  }
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (a)
    (*e)->DeleteLocalRef(e, a);
}
int plat_download_status(int progress, int visible) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return 0;
  if (progress != -2) /* idle: nothing is shown */
    download_words(e);
  jboolean running =
      (*e)->CallStaticBooleanMethod(e, act, mDownloadStatus, (jint)progress, visible ? JNI_TRUE : JNI_FALSE);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  return running != 0;
}
static void call_int(jmethodID m, int v) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return;
  (*e)->CallStaticVoidMethod(e, act, m, (jint)v);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
}
void plat_orientation(int landscape) {
  if (act_ready(env()))
    call_int(mOri, landscape);
}
void plat_immersive(int on) {
  if (act_ready(env()))
    call_int(mImm, on);
}
/* the input method is told the field's kind (its keys, its action key, a password kept out of its suggestions); the
   text is SDL's to keep, as before */
void plat_keyboard_field(const char *text, int kind) {
  (void)text;
  if (act_ready(env()))
    call_int(mKbd, kind);
}
void plat_haptic(int kind) {
  if (act_ready(env()))
    call_int(mHap, kind);
}
void plat_safe_area(int *top, int *bottom, int *left, int *right) {
  *top = *bottom = *left = *right = 0;
  JNIEnv *e = env();
  if (!act_ready(e))
    return;
  jstring js = (jstring)(*e)->CallStaticObjectMethod(e, act, mSafe);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return;
  }
  const char *s = js ? (*e)->GetStringUTFChars(e, js, NULL) : NULL;
  if (s) {
    sscanf(s, "%d,%d,%d,%d", top, bottom, left, right);
    (*e)->ReleaseStringUTFChars(e, js, s);
  }
  if (js)
    (*e)->DeleteLocalRef(e, js);
}
int plat_open_url(const char *url) {
  if (!url || (strncasecmp(url, "https://", 8) && strncasecmp(url, "http://", 7) && strncasecmp(url, "stremio://", 10)))
    return 0; /* a web page, or a stremio:// link an add-on hands to the Stremio app; never intent:, content:, file:... */
  JNIEnv *e = env();
  if (!act_ready(e))
    return 0;
  jstring a = (*e)->NewStringUTF(e, url);
  jboolean ok = (*e)->CallStaticBooleanMethod(e, act, mOpen, a);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    ok = 0;
  }
  (*e)->DeleteLocalRef(e, a);
  return ok != 0;
}
/* Settings > Playback > Player "Another app": MainActivity.uiPlayExternal opens the system's choice of video players,
   and nativeExternalDone (onActivityResult, on the UI thread) says how the chosen one ended */
static jmethodID mExt;
static SDL_SpinLock extLock;
static int extDone, extEnded;
static double extPos, extDur;
int plat_play_external(const char *url, const char *title, double startSec) {
  JNIEnv *e = env();
  if (!url || !act_ready(e))
    return 0;
  if (!mExt)
    mExt =
        (*e)->GetStaticMethodID(e, act, "uiPlayExternal", "(Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;)Z");
  if (!mExt) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  SDL_AtomicLock(&extLock);
  extDone = 0;
  SDL_AtomicUnlock(&extLock);
  jstring u = jstr(e, url), t = u ? jstr(e, title ? title : "") : NULL,
          s = t ? jstr(e, T("Sending the stream to another app")) : NULL;
  jint ms = startSec > 0 && startSec < 2e6 ? (jint)(startSec * 1000) : 0;
  jboolean ok = s && (*e)->CallStaticBooleanMethod(e, act, mExt, u, t, ms, s);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    ok = 0;
  }
  (*e)->DeleteLocalRef(e, u);
  (*e)->DeleteLocalRef(e, t);
  (*e)->DeleteLocalRef(e, s);
  return ok != 0;
}
/* My files: MainActivity.uiFilesPlaces / uiFilesAsk. act is found by the main thread long before (a worker's FindClass
   does not see the app's own classes) */
char *plat_files_places(int *access) {
  JNIEnv *e = env();
  *access = 0;
  if (!e || !act)
    return NULL;
  jmethodID m = (*e)->GetStaticMethodID(e, act, "uiFilesPlaces", "()[B");
  jbyteArray a = m ? (jbyteArray)(*e)->CallStaticObjectMethod(e, act, m) : NULL;
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    a = NULL;
  }
  jsize n = a ? (*e)->GetArrayLength(e, a) : 0;
  char *s = n > 0 ? malloc((size_t)n) : NULL;
  if (s) { /* the first byte is the access: the text begins after it */
    jbyte first;
    (*e)->GetByteArrayRegion(e, a, 0, 1, &first);
    (*e)->GetByteArrayRegion(e, a, 1, n - 1, (jbyte *)s);
    s[n - 1] = 0;
    *access = first - '0';
  }
  if (a)
    (*e)->DeleteLocalRef(e, a);
  return s;
}
int plat_files_ask(void) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return 0;
  jmethodID m = (*e)->GetStaticMethodID(e, act, "uiFilesAsk", "()Z");
  jboolean ok = m && (*e)->CallStaticBooleanMethod(e, act, m);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  return ok != 0;
}
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_MainActivity_nativeExternalDone(JNIEnv *e, jclass c, jlong posMs,
                                                                                 jlong durMs, jboolean ended) {
  (void)e;
  (void)c;
  SDL_AtomicLock(&extLock);
  extPos = posMs >= 0 ? posMs / 1000.0 : -1;
  extDur = durMs > 0 ? durMs / 1000.0 : -1;
  extEnded = ended != 0;
  extDone = 1;
  SDL_AtomicUnlock(&extLock);
}
int plat_external_done(double *posSec, double *durSec, int *ended) {
  SDL_AtomicLock(&extLock);
  int d = extDone;
  extDone = 0;
  *posSec = extPos;
  *durSec = extDur;
  *ended = extEnded;
  SDL_AtomicUnlock(&extLock);
  return d;
}
/* the method by its address: act_ready looks the ids up at the first call, so an id passed by value would still be the
   NULL from before it, and Android ends the app on that (a phone's first call is plat_text_scale, before the first frame) */
static int call_ret_int(const jmethodID *m, int arg, int hasArg, int fail) {
  JNIEnv *e = env();
  if (!act_ready(e))
    return fail;
  jint r = hasArg ? (*e)->CallStaticIntMethod(e, act, *m, (jint)arg) : (*e)->CallStaticIntMethod(e, act, *m);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return fail;
  }
  return (int)r;
}
int plat_brightness_get(void) {
  return call_ret_int(&mBrG, 0, 0, -1);
}
int plat_brightness_set(int pct) {
  if (!act_ready(env()))
    return 0;
  call_int(mBrS, pct);
  return 1;
}
float plat_text_scale(void) {
  return call_ret_int(&mFont, 0, 0, 100) / 100.0f;
}
float plat_density(void) {
  if (!act_ready(env()) || !mDens)
    return 0;
  return call_ret_int(&mDens, 0, 0, 0) / 1000.0f;
}
int plat_screen_reader(void) {
  return call_ret_int(&mSr, 0, 0, 0);
}
void plat_announce(const char *utf8) {
  JNIEnv *e = env();
  if (!utf8 || !act_ready(e))
    return;
  /* bytes, decoded by Java: NewStringUTF takes modified UTF-8 only (no 4-byte form), and CheckJNI aborts on others */
  jsize n = (jsize)strlen(utf8);
  jbyteArray a = (*e)->NewByteArray(e, n);
  if (a)
    (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)utf8);
  if (a && !(*e)->ExceptionCheck(e))
    (*e)->CallStaticVoidMethod(e, act, mSay, a);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (a)
    (*e)->DeleteLocalRef(e, a);
}
int plat_sysvol_get(void) {
  return call_ret_int(&mVoG, 0, 0, -1);
}
int plat_sysvol_set(int pct) {
  return call_ret_int(&mVoS, pct, 1, 0);
}
void plat_gesture_insets(int *left, int *top, int *right, int *bottom) {
  *left = *top = *right = *bottom = 0;
  JNIEnv *e = env();
  if (!act_ready(e))
    return;
  jstring js = (jstring)(*e)->CallStaticObjectMethod(e, act, mGest);
  if ((*e)->ExceptionCheck(e)) {
    (*e)->ExceptionClear(e);
    return;
  }
  const char *s = js ? (*e)->GetStringUTFChars(e, js, NULL) : NULL;
  if (s) {
    sscanf(s, "%d,%d,%d,%d", left, top, right, bottom);
    (*e)->ReleaseStringUTFChars(e, js, s);
  }
  if (js)
    (*e)->DeleteLocalRef(e, js);
}
/* MainActivity.dispatchTouchEvent calls this on the UI thread before SDL turns an ACTION_CANCEL into lifts */
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_MainActivity_nativeTouchCancel(JNIEnv *e, jclass c) {
  (void)e;
  (void)c;
  int t = SDL_AtomicGet(&touchCancelEv); /* (read once: the SDL thread publishes it) */
  if (t <= 0)
    return;
  SDL_Event ev;
  SDL_zero(ev);
  ev.type = (Uint32)t;
  SDL_PushEvent(&ev);
}
/* Picture in Picture: SbPip.java has the window, its buttons and its shape */
static jclass pip;
static jmethodID mPipOk, mPipState, mPipEnter, mPipClose;
static SDL_atomic_t pipOn;
static int pip_ready(JNIEnv *e) {
  if (pip)
    return 1;
  if (!e)
    return 0;
  jclass c = (*e)->FindClass(e, "tv/stremioorigin/app/SbPip");
  if (!c) {
    (*e)->ExceptionClear(e);
    return 0;
  }
  mPipOk = (*e)->GetStaticMethodID(e, c, "allowed", "()Z");
  mPipState = (*e)->GetStaticMethodID(e, c, "state", "(ILjava/lang/String;)V");
  mPipEnter = (*e)->GetStaticMethodID(e, c, "enter", "()V");
  mPipClose = (*e)->GetStaticMethodID(e, c, "close", "()V");
  if (mPipOk && mPipState && mPipEnter && mPipClose)
    pip = (*e)->NewGlobalRef(e, c);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  (*e)->DeleteLocalRef(e, c);
  return pip != NULL;
}
int plat_pip_ok(void) { /* (asked every frame by the open menu: the system is asked every 2 s) */
  static Uint32 at;
  static int ok;
  Uint32 now = SDL_GetTicks();
  if (at && now - at < 2000)
    return ok;
  at = now | 1;
  ok = 0;
  JNIEnv *e = env();
  if (form_touch() && pip_ready(e)) {
    ok = (*e)->CallStaticBooleanMethod(e, pip, mPipOk) != 0;
    if ((*e)->ExceptionCheck(e)) {
      (*e)->ExceptionClear(e);
      ok = 0;
    }
  }
  return ok;
}
int plat_pip_on(void) {
  return SDL_AtomicGet(&pipOn);
}
void plat_pip_state(int flags) {
  static int last;
  if (flags == last)
    return;
  JNIEnv *e = env();
  if (!form_touch() || !pip_ready(e))
    return;
  last = flags;
  char w[400];
  snprintf(w, sizeof w, "%s\n%s\n%s\n%s", T("Play"), T("Pause"), T("Back 10 seconds"), T("Forward 10 seconds"));
  jstring s = (*e)->NewStringUTF(e, w);
  if (s)
    (*e)->CallStaticVoidMethod(e, pip, mPipState, flags, s);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (s)
    (*e)->DeleteLocalRef(e, s);
}
static int pip_call(jmethodID m) {
  JNIEnv *e = env();
  (*e)->CallStaticVoidMethod(e, pip, m);
  int ok = !(*e)->ExceptionCheck(e);
  if (!ok)
    (*e)->ExceptionClear(e);
  return ok;
}
int plat_pip_enter(void) {
  return plat_pip_ok() && pip_call(mPipEnter);
}
void plat_pip_close(void) {
  if (pip_ready(env()))
    pip_call(mPipClose);
}
/* the window came or went (SbPip.changed, on the UI thread) */
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_SbPip_nativeOn(JNIEnv *e, jclass c, jboolean on) {
  (void)e;
  (void)c;
  SDL_AtomicSet(&pipOn, on != 0);
}
/* MainActivity.onTrimMemory (the app running low on memory, or in the back and next to be ended): on the UI thread */
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_MainActivity_nativeTrimMemory(JNIEnv *e, jclass c, jint level) {
  (void)e;
  (void)c;
  fprintf(stderr, "[life] the system asked for memory back (level %d)\n", (int)level);
  plat_mem_warning();
}
/* MainActivity.takeLink: an origin:// link the app was opened with, on the UI thread (app_link keeps it) */
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_MainActivity_nativeLink(JNIEnv *e, jclass c, jstring url) {
  (void)c;
  const char *s = url ? (*e)->GetStringUTFChars(e, url, NULL) : NULL;
  if (!s)
    return;
  app_link(s);
  (*e)->ReleaseStringUTFChars(e, url, s);
}
/* MainActivity.typed: a character of a real keyboard, on the UI thread. While a field has the system's keyboard SDL
   sends it itself; else it goes in as the same event (SDL_PushEvent is thread-safe and takes it though text input is
   off) */
int android_typed;
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_MainActivity_nativeTyped(JNIEnv *e, jclass c, jstring text,
                                                                          jboolean letters) {
  (void)c;
  if (!text || SDL_IsTextInputActive())
    return;
  const char *s = (*e)->GetStringUTFChars(e, text, NULL);
  if (!s)
    return;
  SDL_Event ev;
  SDL_zero(ev);
  ev.type = SDL_TEXTINPUT;
  SDL_strlcpy(ev.text.text, s, sizeof ev.text.text);
  if (letters || !SDL_isdigit((unsigned char)s[0])) /* (a remote has digits too) */
    __atomic_store_n(&android_typed, 1, __ATOMIC_RELAXED);
  (*e)->ReleaseStringUTFChars(e, text, s);
  SDL_PushEvent(&ev);
}
/* the launcher's row: SbWatchNext.java */
static jclass wnext;
static jmethodID mWnHas, mWnList;
static int wnext_ready(JNIEnv *e) {
  if (wnext)
    return 1;
  jclass c = e ? (*e)->FindClass(e, "tv/stremioorigin/app/SbWatchNext") : NULL;
  mWnHas = c ? (*e)->GetStaticMethodID(e, c, "has", "()Z") : NULL;
  mWnList = mWnHas ? (*e)->GetStaticMethodID(e, c, "list", "([B)V") : NULL;
  if (mWnList)
    wnext = (*e)->NewGlobalRef(e, c);
  if (e && (*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (c)
    (*e)->DeleteLocalRef(e, c);
  return wnext != NULL;
}
int plat_watch_next_ok(void) {
  static int ok = -1;
  JNIEnv *e = env();
  if (ok < 0 && wnext_ready(e)) {
    ok = (*e)->CallStaticBooleanMethod(e, wnext, mWnHas) != 0;
    if ((*e)->ExceptionCheck(e))
      (*e)->ExceptionClear(e);
  }
  return ok > 0;
}
void plat_watch_next(const char *list) {
  JNIEnv *e = env();
  if (!wnext_ready(e))
    return;
  jsize n = (jsize)strlen(list);
  jbyteArray a = (*e)->NewByteArray(e, n); /* (bytes: a title may have what NewStringUTF does not take) */
  if (a)
    (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)list);
  if (a && !(*e)->ExceptionCheck(e))
    (*e)->CallStaticVoidMethod(e, wnext, mWnList, a);
  if ((*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (a)
    (*e)->DeleteLocalRef(e, a);
}
unsigned plat_touch_cancel_event(void) {
  int t = SDL_AtomicGet(&touchCancelEv);
  if (!t) {
    Uint32 r = SDL_RegisterEvents(1);
    t = r == (Uint32)-1 ? -1 : (int)r;
    SDL_AtomicSet(&touchCancelEv, t);
  }
  return t > 0 ? (unsigned)t : 0;
}
/* SbShortcuts.take: an entry of the icon's long press was tapped, on the UI thread */
JNIEXPORT void JNICALL Java_tv_stremioorigin_app_SbShortcuts_nativeOpen(JNIEnv *e, jclass c, jstring what) {
  (void)c;
  const char *s = what ? (*e)->GetStringUTFChars(e, what, NULL) : NULL;
  if (!s)
    return;
  shortcuts_open(s);
  (*e)->ReleaseStringUTFChars(e, what, s);
}
void plat_shortcuts(const char *list) {
  JNIEnv *e = env();
  jclass c = e ? (*e)->FindClass(e, "tv/stremioorigin/app/SbShortcuts") : NULL;
  jmethodID m = c ? (*e)->GetStaticMethodID(e, c, "list", "([B)V") : NULL;
  jsize n = (jsize)strlen(list);
  jbyteArray a = m ? (*e)->NewByteArray(e, n) : NULL; /* (bytes: a title may have what NewStringUTF does not take) */
  if (a)
    (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)list);
  if (a && !(*e)->ExceptionCheck(e))
    (*e)->CallStaticVoidMethod(e, c, m, a);
  if (e && (*e)->ExceptionCheck(e))
    (*e)->ExceptionClear(e);
  if (a)
    (*e)->DeleteLocalRef(e, a);
  if (c)
    (*e)->DeleteLocalRef(e, c);
}
