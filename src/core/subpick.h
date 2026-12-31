#ifndef SB_SUBPICK_H
#define SB_SUBPICK_H
#include "core/video.h"
#include "core/subs.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

/* The MKV index is the ordinal among all subtitle tracks, including bitmap tracks.
   Reject a contradictory language or a non-text codec even when the ordinal matches. */
static inline int native_text_match(const VidTrack *file, const VidTrack *backend) {
  const char *c = backend->codec;
  if (file->idx != backend->idx || (*c && strcasecmp(c, "srt") && strcasecmp(c, "subrip") &&
                                    strcasecmp(c, "webvtt") && strcasecmp(c, "text")))
    return 0;
  return !*file->lang || !*backend->lang || !strcasecmp(file->lang, "und") ||
         !strcasecmp(backend->lang, "und") || subs_lang_match(file->lang, backend->lang);
}

/* What a track is, when only its name says so (many files leave the flags out): one of these words in it */
static inline int track_named_at(const char *p, const char *const *words) {
  for (; *words; words++)
    if (!strncasecmp(p, *words, strlen(*words)))
      return 1;
  return 0;
}
static inline int track_named(const char *name, const char *const *words) {
  for (const char *p = name; *p; p++)
    if ((p == name || !isalpha((unsigned char)p[-1])) && track_named_at(p, words))
      return 1;
  return 0;
}
/* people talking about the film, over it (a commentary, a description of the picture): never what one wants to hear or
   read unless it was asked for */
static inline int track_is_comment(const char *name) {
  static const char *const words[] = { "comment",
                                       "coment",
                                       "komment",
                                       "audio descri",
                                       "audiodeskri",
                                       "descriptive",
                                       "described video",
                                       "description",
                                       "dvs",
                                       "descripci\xc3\xb3n de audio",
                                       "descripcion de audio",
                                       "DESCRIPCI\xc3\x93N DE AUDIO",
                                       "invidente",
                                       "h\xc3\xb6rfilm",
                                       "H\xc3\x96RFILM",
                                       "audiodesc",
                                       "visually impaired",
                                       "audiovision",
                                       "a.d.",
                                       "malvoyant",
                                       "non vedenti",
                                       NULL };
  if (track_named(name, words))
    return 1;
  for (const char *p = name; (p = strstr(p, "AD")) != NULL; p += 2) { /* "Castellano (AD)", "AD" by itself */
    if ((p != name && isalnum((unsigned char)p[-1])) || isalnum((unsigned char)p[2]))
      continue;
    const char *w = p > name && p[-1] == ' ' ? p - 1 : p;
    while (w > name && isalpha((unsigned char)w[-1]))
      w--;
    if (strncasecmp(w, "sin ", 4) && strncasecmp(w, "no ", 3))
      return 1;
  }
  return 0;
}
/* "forced" in its name, but not "Non-Forced" ("NO Forced" is a Norwegian one) */
static inline int track_named_forced(const char *name) {
  static const char *const words[] = { "forced", "forzad", "forc\xc3\xa9", NULL }, *const nots[] = { "non", "not",
                                                                                                     NULL };
  for (const char *p = name; *p; p++) {
    if ((p != name && isalpha((unsigned char)p[-1])) || !track_named_at(p, words))
      continue;
    const char *end = p;
    while (end > name && !isalnum((unsigned char)end[-1]))
      end--;
    const char *w = end;
    while (w > name && isalpha((unsigned char)w[-1]))
      w--;
    if (end - w == 3 && track_named_at(w, nots))
      continue;
    if (end - w == 2 && !strncasecmp(w, "no", 2) && !strncasecmp(p, "forzad", 6))
      continue;
    return 1;
  }
  return 0;
}
/* only some of the lines: the forced ones ("Forced (Foreign Dialogue)" too), or the signs and songs of a dubbed film */
static inline int track_is_forced(const VidTrack *t) {
  static const char *const words[] = { "signs", "songs", "s&s", NULL };
  static const char *const all[] = { "full", "dialog", NULL }; /* ("Full + Signs") */
  return t->forced || track_named_forced(t->name) || (track_named(t->name, words) && !track_named(t->name, all));
}
static inline int track_is_partial(const VidTrack *t) {
  return track_is_forced(t) || track_is_comment(t->name);
}
/* "FRC" as a word of its own: short for forced, but for French (Canada) too */
static inline int track_says_frc(const char *name) {
  for (const char *p = name; *p; p++)
    if (!strncasecmp(p, "frc", 3) && !isalnum((unsigned char)p[3]) && (p == name || !isalnum((unsigned char)p[-1])))
      return 1;
  return 0;
}
/* so it counts as forced only beside a whole track in the same language ("BTM FRC", "BTM", "BTM SDH") */
static inline int track_frc_forced(const VidTrack *tracks, int n, const VidTrack *t) {
  if (!*t->lang || !strncasecmp(t->lang, "und", 3) || !track_says_frc(t->name))
    return 0;
  for (int i = 0; i < n; i++)
    if (&tracks[i] != t && !track_is_partial(&tracks[i]) && !track_says_frc(tracks[i].name) &&
        subs_lang_match(tracks[i].lang, t->lang))
      return 1;
  return 0;
}

static inline const VidTrack *find_embedded_sub(const VidTrack *tracks, int n, const char *want) {
  const VidTrack *best = NULL;
  int bestPart = 0;
  for (int i = 0; i < n; i++) {
    const VidTrack *track = &tracks[i];
    const char *lang = track->lang;
    if (!*lang || (!strncasecmp(lang, "und", 3) && (!lang[3] || lang[3] == '-' || lang[3] == '_')))
      lang = track->name;
    if (!subs_lang_match(lang, want))
      continue;
    int part = track_is_partial(track) || track_frc_forced(tracks, n, track);
    if (!best || (bestPart && !part)) {
      best = track;
      bestPart = part;
    }
  }
  return best;
}

static inline const VidTrack *file_first_track(const VidTrack *tracks, int n, const char *want) {
  const VidTrack *exact = find_embedded_sub(tracks, n, want);
  const char *fallback = subs_lang_fallback(want);
  return exact || !fallback ? exact : find_embedded_sub(tracks, n, fallback);
}
/* Settings > Subtitles > "Forced subtitles": with no other subtitle chosen, the file's forced track in the language of
   the sound (the lines it translates: signs, a scene in another language), as Stremio does. None for a sound with no
   language */
static inline const VidTrack *find_forced_sub(const VidTrack *tracks, int n, const char *audio) {
  if (!audio || !*audio || !strncasecmp(audio, "und", 3))
    return NULL;
  const char *fallback = subs_lang_fallback(audio);
  for (int i = 0; i < n; i++) {
    const char *lang = tracks[i].lang;
    if (!*lang || (!strncasecmp(lang, "und", 3) && (!lang[3] || lang[3] == '-' || lang[3] == '_')))
      lang = tracks[i].name;
    /* (a French track named FRC may be all of the Canadian lines: not put on by itself) */
    int forced = track_is_forced(&tracks[i]) ||
                 (track_frc_forced(tracks, n, &tracks[i]) && !subs_lang_match(tracks[i].lang, "fre"));
    if (forced && (subs_lang_match(lang, audio) || (fallback && subs_lang_match(lang, fallback))))
      return &tracks[i];
  }
  return NULL;
}
#endif
