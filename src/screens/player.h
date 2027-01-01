/* The player: plays over the app (the app rests behind the title art), Back fades straight
   back to the exact screen. OSD, seeking, trays (episodes, sources, subtitles, audio), skip
   prompts, the next-up card, subtitles. Seek feedback is relative to the first press,
   independent of the playback clock; rapid consecutive presses retain seek acceleration. */
#ifndef SB_PLAYER_H
#define SB_PLAYER_H
#include "core/stremio.h"
#include "core/party.h"
void player_party_local(PartyLocal *l);
int player_party_describe(PartyMedia *m);
void player_party_set_rate(float rate);
void player_party_reset_rate(void);
int player_party_open(const PartyMedia *m);
void player_party_seek(double sec); /* the party's own seek (player_cast's is the viewer's, and moves the party) */
#include "core/trailer.h"
void player_init(void);
void player_play(const Stream *s, const char *type, const char *id, const char *vid, int fromStart);
int player_play_download(int key);
#if SB_HAS_FILES
#include "core/localfiles.h"
int player_play_file(LfOpen *o); /* a file of My files, opened (lf_opened); takes o. 0: not in Kids mode */
#endif
/* the title's art at once, before anything plays (a trailer being found: type "other", trailerName for its tag); then
   player_status / player_fail say how it goes on the art, player_close takes it away, and player_play starts behind it.
   player_waiting: that art is up and still waiting (Back closes it) */
void player_prepare(const char *type, const char *id, const char *vid, const char *trailerName);
void player_status(const char *text);
void player_fail(const char *text);
void player_close(void);
int player_waiting(void);
int player_waiting_trailer(const char *id); /* waiting for that title's trailer, not for a film started since */
int player_is(const char *id); /* that title's film is open (not on its way out) */
int player_is_episode(const char *vid); /* and it is that episode of it (or the film itself) */
/* "Play the best stream automatically": the title art and the wait line at once, Back cancels, the pick plays */
void player_choose_best(const char *type, const char *id, const char *vid);
void player_choose_restricted(const char *type, const char *id, const char *vid, const char *title); /* Kids mode */
void player_shuffle_episodes(const char *type, const char *id, const cJSON *videos);
int player_open(void);
int player_leaving(void); /* it has been closed and is fading off */
/* the top of a notice whose left edge is at x, clear of what the film shows along the top: the age line, the volume,
   2x, the Mac's title */
float player_notice_y(float x);
#if SB_PIP_APP
/* what the Picture in Picture window shows over the film: its subtitles, or the loading art */
void player_pip_draw(void);
#endif
void player_desk_text(const char *utf8); /* a desktop's keyboard over the film: F, M, + and -, [ and ] */
int player_away(void); /* pause a stream for lifecycle away; one that was up is never resumed */
#if SB_APPLE_MEM_WARNING
void player_rest(int on); /* the app in the back with a paused film: the film's memory goes; 0: in front again */
#endif
void player_back(void); /* in front again: a stream still loading when the app left goes on loading */
int player_sleep(void); /* desktop: the computer is about to sleep: a film that plays is paused, its place saved */
void player_away_save(int leaving); /* save the place of a film that plays on while the app is away */
#if SB_BG_AUDIO
int player_away_sound(void); /* 1: the film goes on as sound while the app is away (Play in the background) */
#endif
#if SB_PIP
void player_pip_tick(void); /* picture in picture: each turn of the loop, the app away or not */
#endif
int player_nerd_lines(char (*out)[120], int max); /* Stats for nerds: what plays and how */
int player_art_full(void);
int player_live(void); /* the picture is up: the window must be transparent */
float player_cover(void); /* how much of the page the player covers (0..1): it fades over the page and off it */
int player_page_under(void); /* the page must be drawn under the player this frame */
void player_key(int k, int down);
void player_key_cancel(void); /* input interrupted: release a temporary speed hold without a play/pause tap */
void player_tick(float dt);
void player_draw(void);
void player_touch(int type, float x, float y); /* a phone's finger on the film: 0 down, 1 moved, 2 up (layout units) */
void player_touch2(int type, float x0, float y0, float x1, float y1); /* two fingers on the film: 0 the second lands, 1 moved, 2 one lifted (the pinch ends) */
void player_touch_cancel(void); /* the system took the finger away, or a second finger came: drop what the finger started, act on nothing */
/* the next play's captions when it is a trailer (type "other"): set before player_play, shown with the CC button; the
   trailer's own name (the tag over the art and in the title block) is the stream's name */
void player_trailer_subs(const TrailerSub *subs, int n);
/* the next play's fallback URL: the same file another way, tried once when the first one fails */
void player_fallback(const char *url);
/* the next play's captions when it is a trailer (type "other"): IMDb's or YouTube's tracks, fetched with
   trailer_sub_load when chosen; n = 0 for none */
#include "core/trailer.h"
void player_trailer_subs(const TrailerSub *subs, int n);
/* a file's chapters, the best source for the skip prompts: a reader that can list them sets the hook; it is called
   when the skips are looked up and answers once with player_chapters() (n = 0: none) */
typedef struct {
  char name[96];
  double s, e;
} PlayerChapter;
extern void (*player_chapters_hook)(const char *url, int p2p);
void player_chapters(const char *url, const PlayerChapter *list, int n);
int player_paused(void);
/* paused and left alone: nothing over the film moves (a window may draw it at its idle rate) */
int player_resting(void);
/* 1 while a film runs with nothing of the app over it but, now and then, a line of subtitles */
int player_alone(void);
/* what the window's title names while a film is open ("Show · S1:E3", or the film's name); 0 with none open */
int player_window_title(char *out, int cap);
/* what is open, for a status shown outside the app (core/discord.c): 0 with nothing open */
typedef struct {
  char id[64], name[256], epTitle[256], poster[512]; /* the title's id; the film's, the series' or the channel's name; the
                                                        poster's address */
  int season, episode; /* an episode: episode > 0 (season -1: none); a film: 0 */
  int channel, trailer; /* a live TV channel (no end); a trailer */
} PlayerNow;
int player_now(PlayerNow *out);
/* cast: the next play's subtitles as sent (n 0: none), a play at a moment (pos 0: where it was left), the phone's
   commands (1 pause, 2 resume, 3 seek to pos, 4 stop) and the state it is told (0 idle, 1 loading, 2 playing, 3 paused,
   4 ended, 5 error) */
void player_next_subs(const char *const *urls, const char *const *langs, int n);
void player_next_art(const char *name, const char *poster, const char *bg,
                     const char *logo); /* the next play's title and pictures while its details load (a phone's) */
void player_play_at(const Stream *s, const char *type, const char *id, const char *vid, double pos);
void player_cast(int cmd,
                 double pos); /* ... and 5 the next episode, 6 the one before (the system's Next and Previous) */
int player_episode_steps(void); /* 1: there is a next episode, 2: one before (both: 3); 0 when no series plays */
int player_cast_state(double *pos, double *dur, char *title, int cap);
/* under the title in the system's media controls: an episode's "S1:E3 · its name" ("" for a film), and the poster's
   address ("" when none) */
void player_media_info(char *sub, int subCap, char *poster, int posterCap);
float player_cast_rate(void); /* the speed the film plays at now: the chosen one, 2 while a hold boosts it, 1 where speed is not supported */
int player_cast_seekable(void); /* 1 once the film has a timeline a seek is taken on (the same gate player_cast's seek uses) */
char *player_cast_tracks(void); /* the subtitles and audio as a "tracks" message (malloc'd), NULL when nothing plays */
void player_cast_track(const char *kind, const char *id, int ms);
/* "sub" id|"off", "audio" id, "subdelay" ms: as a pick in the trays */ /* a film open, its picture up and paused */
#endif
