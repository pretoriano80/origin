/* Subtitle files (SRT / WebVTT / SubStation, YouTube timed text; any of the usual encodings) as timed lines, the
 * OpenSubtitles list, and language codes. */
#ifndef SB_SUBS_H
#define SB_SUBS_H
#include <stddef.h>
#include "core/stremio.h"
#include "core/subs_charset.h"
typedef struct {
  double s, e;
  char *t;
} Cue;
int subs_parse(const char *txt, Cue **out); /* returns the count; free with subs_free */
int subs_parse_body(const unsigned char *body, size_t len,
                    Cue **out); /* a raw gzip body is unpacked first; UTF-16 / Windows-1252 become UTF-8 */
/* the same, for a file that is not UTF-8 or UTF-16 read as legacy: SUBS_CS_1250 or SUBS_CS_1251, else Windows-1252 */
int subs_parse_body_as(const unsigned char *body, size_t len, int legacy, Cue **out);
/* a subtitle file fetched and read on a thread of its own; the answer comes through subs_pump() on the main thread.
   status: HTTP status (0 = network failure); cues are the callback's (free with subs_free), n = 0 when nothing was
   readable */
void subs_load(const char *url, void (*cb)(int status, Cue *cues, int n, void *ud), void *ud);
/* the same, for a file that is neither UTF-8 nor UTF-16 read as legacy (see subs_parse_body_as) */
void subs_load_as(const char *url, int legacy, void (*cb)(int status, Cue *cues, int n, void *ud), void *ud);
void subs_pump(void); /* every frame while the player is open */
void subs_free(Cue *c, int n);
/* languages: one canonical code per language whatever the source uses (639-2 B/T, 639-1, BCP-47) */
int subs_lang_count(void);
const char *subs_lang_option(int i, const char **name); /* index below count, borrowed code and name */
const char *subs_lang_canon(const char *code, char *out, size_t cap);
const char *subs_track_lang(const char *lang, const char *name); /* its code, or what its name says; "" none */
const char *subs_lang_fallback(const char *wanted);
const char *subs_lang_after(const char *wanted, const char *last);
int subs_lang_reads(const char *mine, const char *lang);
int subs_lang_match(const char *a, const char *b);
int subs_lang_none(const char *code); /* "", "und", "mis", "zxx" */
const char *subs_lang_iso2(const char *code); /* the two-letter code (es, uk, pt for pob); NULL when it has none */
const char *subs_lang_name(const char *code); /* a track's language (eng / en / en-US) in English; NULL when unknown */
const char *subs_sub_name(
    const char *code); /* an OpenSubtitles entry's name (its own codes too: spl, pob, ze...); NULL when unknown */
/* the built-in OpenSubtitles list for a video (asked by id alone); cb through subs_pump, subs malloc'd (the callback's
   owner frees them), ok: an answer was read */
void subs_list(const char *type, const char *vid, void (*cb)(SubEntry *subs, int n, int ok, void *ud), void *ud);
/* The subtitles for a video from installed subtitles addons that serve its type and id (declared at all: movies
   and series always; the id prefixes apply), never the built-in list above; asked with the file's OpenSubtitles hash
   (hashable: the url can be read in ranges; it is worked out first, off the drawing thread), its size and file name
   when known. own: the subtitles the stream carried, listed first. The callback runs at request start and again
   through subs_pump after each answer. It owns the subtitle list (free with free) and borrows sources for the call.
   final: every source answered or failed; ok: how many answered; preferredPending: preferred add-on still pending. */
#define SUBS_PROVIDER_KEY_SIZE 300
#define SUBS_ADDONS_MAX 16
typedef struct {
  char name[64];
  unsigned long long addonKey; /* the add-on's installation (sb_addon_instance_key): two can share a name */
  int order, pending, preferred; /* preferred: the add-on picked as the default provider */
} SubFindSource;
typedef void (*SubFindCb)(SubEntry *subs, int n, int final, int ok, int preferredPending,
                          const SubFindSource *sources, int nsrc, void *ud);
typedef struct {
  char type[16], vid[80], url[4096], filename[256], hash[24];
  double size;
  int hashable, skipOpenSubtitles;
  double fps;
} SubQuery; /* fps: the picture's, when known (Auto-sync) */
void subs_find(const SubQuery *q, const SubEntry *own, int nown, const char *preferred,
               SubFindCb cb, void *ud);
/* The path's final component, if it looks like a media filename; never includes the host, query or fragment. */
void subs_filename_from_url(const char *url, char *filename, size_t cap);
/* Worker threads only. Update the size from the range response and fill in a missing filename when possible. */
void subs_os_hash(SubQuery *q);
int subs_hash_of(const char *url, char out[24],
                 double *size); /* the hash subs_find worked out for this url, if it did (any thread) */
struct cJSON;
void subs_entry_facts(
    SubEntry *e,
    const struct cJSON *s); /* an answer's entry: its file's name (rel) and whether the hash found it (hm) */
int subs_parse_timedtext(const char *xml, Cue **out); /* YouTube's caption XML (srv3 or the classic one) */
int subs_parse_any(const char *txt, Cue **out); /* timed text when it looks like it, else SRT / WebVTT */
#endif
