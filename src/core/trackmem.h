/* What the viewer last chose by hand in a series, kept for its next episodes (and in a film or a channel, for the next
   time it is loaded): the audio track, and the subtitle
   (Off, a track in the file, or one from an add-on), each on its own. A choice is told by what stays the same from
   one episode to the next (language, label, forced or not, the add-on's identity), never by a track's number or a
   subtitle's id, which change. Kept in the store under "trackMem": { "<series id>": { "a": [lang, label],
   "s": [kind, lang, label, addon, forced] } }, at most TM_MAX titles, the one not chosen in longest dropped first.
   Pure: the object it works on is passed in (core/subs_lang.c is the only other thing it needs). */
#ifndef SB_TRACKMEM_H
#define SB_TRACKMEM_H
#include "cJSON.h"

#define TM_MAX 400 /* titles kept */
#define TM_LABEL_CAP 128 /* a label is kept whole up to here, so the kept and the offered text are compared whole */
typedef enum { TM_AUDIO = -1, TM_SUB_OFF, TM_SUB_EMBEDDED, TM_SUB_ADDON } TmKind;
typedef struct {
  TmKind kind; /* TM_AUDIO for the audio track */
  char lang[24], label[TM_LABEL_CAP], addon[64];
  int forced;
} TmPick;
/* a track of the episode being played, as the player lists it. addon: only for a subtitle from an add-on, the same
   identity the player keeps (see tm_put_sub) */
typedef struct {
  const char *lang, *label, *addon;
  int forced;
} TmCand;

/* key: the series' own id, whole ("tt0903747", "kitsu:1376": never an episode's, never a part of it). put: the choice
   is kept (it becomes the newest); an audio track without a language is told by its label, and one with neither forgets
   the old choice. When the choice cannot be stored the old ones stay. A subtitle from an add-on is kept with the
   add-on's identity (its installation, not the name it shows: two add-ons can share a name). root: the "trackMem"
   object. get: 1 when there is one */
void tm_put_audio(cJSON *root, const char *key, const char *lang, const char *label);
int tm_get_audio(const cJSON *root, const char *key, TmPick *out);
void tm_put_sub(cJSON *root, const char *key, const TmPick *sub);
int tm_get_sub(const cJSON *root, const char *key, TmPick *out);
/* how well one track is the remembered one: 0 not at all, 1 it is, 2 it is and the label is the same too */
int tm_match_score(const TmPick *want, const TmCand *candidate);
/* the candidate that is the same track as the remembered one (language, then forced, add-on and label), or -1: an
   audio track or an embedded subtitle needs the language, an add-on's one the add-on and the language too. A label
   that is the same wins among those that match; with none, the first. A pick without a language (a track the file
   does not name) is matched by its label alone */
int tm_pick(const TmPick *want, const TmCand *c, int n);
/* 1 when two labels are the same up to case, spaces and punctuation, both not empty */
int tm_same_label(const char *a, const char *b);
#endif
