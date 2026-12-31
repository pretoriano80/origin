#ifndef SB_JSTR_H
#define SB_JSTR_H
#include "platform/android/utf16.h"
#include <jni.h>
#include <stdlib.h>
#include <string.h>
/* A Java string from ordinary UTF-8. NewStringUTF takes Java's own form of it, which has no four-byte characters: an
   emoji in a title came out as question marks, and on a build with JNI checks it ends the app. */
static inline jstring jstr(JNIEnv *e, const char *s) { /* NULL without memory for it */
  jchar *w = malloc((strlen(s) + 1) * sizeof *w);
  jstring r = w ? (*e)->NewString(e, w, (jsize)utf8_to_16(s, w)) : NULL;
  free(w);
  return r;
}
#endif
