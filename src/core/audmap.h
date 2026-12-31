#ifndef SB_AUDMAP_H
#define SB_AUDMAP_H
/* The file's audio tracks and the ones the TV's player lists: which is which (tests/audmap) */
#include "core/mkvsubs.h"
#include "core/subs.h"
#include "core/video.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>
#define AUDMAP_MAX 64 /* the Matroska reader keeps up to 64 track entries */

/* 1 DTS, 2 TrueHD, 0 anything else: the platform's "dts" and Matroska's "A_DTS"; LG writes "true-hd" */
static inline int aud_kind(const char *codec) {
  char c[32];
  size_t n = 0;
  for (; codec[n] && n < sizeof c - 1; n++)
    c[n] = (char)tolower((unsigned char)codec[n]);
  c[n] = 0;
  return strstr(c, "dts") ? 1 : (strstr(c, "truehd") || strstr(c, "true-hd") || strstr(c, "mlp")) ? 2 : 0;
}
static inline const char *aud_codec_name(const char *codec) {
  return !strncmp(codec, "A_", 2) ? codec + 2 : codec;
}
static inline int audio_matches(const MkvAudio *a, const VidTrack *t) {
  if (t->codec[0]) {
    int ka = aud_kind(a->codec), kt = aud_kind(t->codec);
    if (ka || kt) {
      if (ka != kt)
        return 0;
    } else {
      const char *codec = aud_codec_name(a->codec);
      size_t len = strlen(t->codec);
      if (strncasecmp(codec, t->codec, len) || (codec[len] && codec[len] != '/'))
        return 0;
    }
  } else if (aud_kind(a->codec)) {
    return 0; /* TV entries without a codec cannot identify an omitted DTS or TrueHD track */
  }
  return (!a->lang[0] || !t->lang[0] || subs_lang_match(a->lang, t->lang)) &&
         (!t->channels || a->channels == t->channels);
}
/* the same, or an E-AC3 track the TV names by its AC3 core (LG, with 7.1): only where both lists hold every track */
static inline int audio_matches_core(const MkvAudio *a, const VidTrack *t) {
  if (audio_matches(a, t))
    return 1;
  return !strcasecmp(aud_codec_name(a->codec), "EAC3") && !strcasecmp(t->codec, "ac3") &&
         (!a->lang[0] || !t->lang[0] || subs_lang_match(a->lang, t->lang)) &&
         (!t->channels || t->channels <= a->channels);
}
static inline int audmap_agrees(const MkvAudio *file, const VidTrack *tv, int n, const int *map) {
  for (int i = 0; i < n; i++)
    if (!audio_matches_core(&file[i], &tv[map[i]]))
      return 0;
  return 1;
}
/* Both lists hold n tracks: map[i] is the TV's entry for the file's track i. Some TVs list the file's default track
   first and the rest in the file's order. The first of these where every pair agrees: the same positions; the default
   track first; each track's own match, alike ones in the order they come. With none of them the positions stay. */
static inline void audmap_same_count(const MkvAudio *file, const VidTrack *tv, int n, int *map) {
  int cand[AUDMAP_MAX], taken[AUDMAP_MAX] = { 0 }, def = 0;
  for (int i = 0; i < n; i++)
    map[i] = i;
  if (n > AUDMAP_MAX || audmap_agrees(file, tv, n, map))
    return;
  while (def < n && !file[def].def)
    def++;
  if (def > 0 && def < n) {
    for (int i = 0; i < n; i++)
      cand[i] = i == def ? 0 : i < def ? i + 1 : i;
    if (audmap_agrees(file, tv, n, cand)) {
      memcpy(map, cand, (size_t)n * sizeof *map);
      return;
    }
  }
  for (int i = 0; i < n; i++) {
    int hit = -1;
    for (int j = 0; j < n && hit < 0; j++)
      if (!taken[j] && audio_matches(&file[i], &tv[j]))
        hit = j;
    for (int j = 0; j < n && hit < 0; j++)
      if (!taken[j] && audio_matches_core(&file[i], &tv[j]))
        hit = j;
    if (hit < 0)
      return;
    taken[cand[i] = hit] = 1;
  }
  memcpy(map, cand, (size_t)n * sizeof *map);
}
#endif
