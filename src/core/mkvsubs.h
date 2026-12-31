/* Subtitles inside Matroska files, without reading the film: the head of the file (tracks,
   chapters), the Cues index, then one small Range per subtitle block nearest the playhead first
   (about 0.1 % of the file). Files without an index are scanned near the playhead, gently. One
   session per stream harvests every text track at once (muxers keep the same line in all
   languages side by side), so choosing a track shows its lines at once. Works over debrid links
   and the P2P engine's local stream alike. Calls are for the main thread; the reading runs on
   the session's own thread. */
#ifndef SB_MKVSUBS_H
#define SB_MKVSUBS_H
#include <stdint.h>
typedef struct MkvSession MkvSession;
enum { MKV_STARTING = 0, MKV_HARVESTING = 1, MKV_FALLBACK = -1 };
typedef struct {
  int n;
  char lang[16], name[128], codec[32];
  int def, forced, sdh, text;
} MkvTrack; /* n = order among the file's subtitle tracks */
typedef struct {
  double s, e;
  const char *t;
  int an;
  float x, y;
  uint32_t color;
  int italic, bold, layer;
} MkvLine; /* an 1-9 (0 = bottom centre), x/y in % of the frame (-1 = none), color 0 = the viewer's */
typedef struct {
  double s, e;
  char name[96];
} MkvChapter; /* seconds; e -1 when unknown */
typedef struct {
  int n, num;
  char lang[16], name[128], codec[32];
  int channels, def, unsaid;
} MkvAudio; /* n = order among the file's audio tracks, num its track number; unsaid: the file names no language, and
               lang is the "eng" the format makes of that */

MkvSession *mkv_open(const char *url, double startPos, int p2p);
void mkv_close(MkvSession *s); /* the thread stops and frees itself */
int mkv_state(MkvSession *s);
const char *mkv_error(MkvSession *s);
/* 1 once the file's first read has answered: *size the file's size from it (-1 unknown) and *status its HTTP status (0
   no answer): the player takes the size label and the reason for a failure from it, with no request of its own */
int mkv_first_read(MkvSession *s, long long *size, int *status);
int mkv_listed(MkvSession *s); /* 1 once the file's tracks are read (they can be listed and chosen) */
int mkv_tracks(MkvSession *s, MkvTrack *out, int max);
int mkv_audio_tracks(MkvSession *s, MkvAudio *out,
                     int max); /* once listed: codec (A_DTS, A_AC3...), language, channels */
int mkv_video_codec(MkvSession *s, char *out, int cap);
int mkv_dovi(MkvSession *s, int *el); /* once listed: the first video track's Dolby Vision profile (0 none; *el: an
                                         enhancement layer), -1 not known yet */
/* the first video track's chroma format when it is HEVC and its hvcC is in the head (0 grey, 1 4:2:0, 2 4:2:2,
   3 4:4:4), -1 not known (not listed yet, not HEVC, no usable record); mkv_hevc_chroma reads the record's bytes */
int mkv_video_chroma(MkvSession *s);
int mkv_hevc_chroma(const unsigned char *hvcc, long n);
int mkv_has_index(MkvSession *s);
/* #81: how the Cues index is reached from the file's FIRST SeekHead, the only one LG's webOS player reads. CHAINED:
   only through a second SeekHead (the layout mkvpropedit leaves after an in-place edit), which that player can neither
   resume nor seek in. mkv_open_index(..., 1) is mkv_open that may also read the second head (one small strict read,
   after the subtitle index; never for P2P); without it a second head is only used when it is in the first 64 KB.
   PENDING until known; UNKNOWN when it could not be told */
enum { MKV_IDX_PENDING = 0, MKV_IDX_UNKNOWN, MKV_IDX_DIRECT, MKV_IDX_CHAINED, MKV_IDX_ABSENT };
MkvSession *mkv_open_index(const char *url, double startPos, int p2p, int wantIndex);
int mkv_index_kind(MkvSession *s);
/* styled ASS: mkv_style keeps track n's events as the file has them (its lines read so far are read again); new ones
   come from mkv_events_since (cursor starts at 0; fn is called under the session's lock: quick), the script header from
   mkv_track_header (malloc'd, NULL none); the Attachments element (fonts) is at mkv_attachments_at (-1 none) */
void mkv_style(MkvSession *s, int n, int on);
int mkv_events_since(MkvSession *s, int n, unsigned *cursor, void (*fn)(void *ud, const char *ev, double s, double e),
                     void *ud);
char *mkv_track_header(MkvSession *s, int n);
long long mkv_attachments_at(MkvSession *s);
/* once listed: 1 the file has Cues, 0 none; -1 not known */ /* once listed: the first video track's CodecID
                                                                (V_MPEGH/ISO/HEVC...) */
void mkv_select(MkvSession *s, int n); /* -1 = none; any time (kept until the index is read) */
/* a film the app reads ahead itself (core/dcache.c): how many seconds from the playhead are here. Its lines are read
   only that far, as a read past it slows the film's own download. -1: not such a film */
void mkv_set_ready(MkvSession *s, double secs);
void mkv_set_pos(MkvSession *s, double t,
                 double bufferedAhead); /* the player, every second or so (bufferedAhead -1 unknown) */
double mkv_buffered(MkvSession *s); /* what mkv_set_pos was last told, -1 unknown */
int mkv_lines_at(MkvSession *s, int n, double t, MkvLine *out, int max, char *textBuf,
                 int textCap); /* the lines showing at t */
int mkv_lines_in(MkvSession *s, int n, double lo, double hi, MkvLine *out, int max, char *textBuf,
                 int textCap); /* the lines between lo and hi: count of all, the first max copied */
int mkv_chapters(MkvSession *s, MkvChapter *out, int max); /* -1 not read yet, else the count */
int mkv_track_status(
    MkvSession *s,
    int n); /* track n: 1 its lines are here (or none near the playhead), 0 still reading, -1 it cannot be read */
#endif
