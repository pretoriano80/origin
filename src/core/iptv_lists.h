/* The playlists the viewer added for Live TV (core/iptv.c reads them): kept, fetched again now and then, and shown as
   channels. A playlist is an M3U address, or an Xtream Codes login turned into one. The addresses carry credentials, so
   they are kept in a file of their own (iptv-lists.json, as the Trakt id is in trakt.key), never in state.json, and
   are never logged or shown. Everything here is for the main thread, but iptv_from_phone, which the phone page calls on
   the server thread. */
#ifndef SB_IPTV_LISTS_H
#define SB_IPTV_LISTS_H
#include "cJSON.h"
#include "core/stremio.h"
#include "core/iptv_guide.h"

#define IPTV_MAX_LISTS 3 /* each can hold 20 000 channels, kept in memory once it is used */
#define IPTV_NAME_MAX 64

/* what Settings may show of a playlist (never its address) */
typedef struct {
  char id[9], name[IPTV_NAME_MAX];
  int protectedList, locked, guideState; /* guide: 0 off, 1 loading, 2 ready, -1 unavailable */
  int channels; /* 0 until it has been read once */
  int refreshing;
  int state; /* IPTV_OK, or why the last fetch failed */
  int truncated; /* more channels than are kept */
  int skipped; /* channels left out: their address is not http or https (udp, rtp, rtsp...) */
} IptvInfo;
enum { IPTV_OK = 0, IPTV_NEW, IPTV_NO_ANSWER, IPTV_NOT_A_LIST, IPTV_NO_ADDRESS };

int iptv_count(void);
int iptv_info(int i, IptvInfo *out); /* 1 when there is a playlist i */
/* 1 added (or already there); 0 the address or login is unusable; -1 the most playlists are kept; -2 not saved.
   name "" gives the address's host. The playlist is fetched at once. */
int iptv_add_url(const char *name, const char *url);
int iptv_add_xtream(const char *name, const char *server, const char *user, const char *pass);
void iptv_remove(const char *id); /* its address, copy and channels are gone */
void iptv_refresh_now(void); /* every playlist, now (the "Refresh" row) */
/* called from the phone page's Save, on the server thread: body is "m3u\n<name>\n<address>" or
   "xtream\n<name>\n<server>\n<user>\n<password>". 1 taken (the main thread adds it), 0 unusable, -2 no room */
int iptv_from_phone(const char *body);
void iptv_phone_ready(void); /* the page may now be opened: its Save is handled */
unsigned iptv_phone_generation(void); /* bumps when a playlist came in from the phone page */
/* every frame, main thread: adds what the phone sent, starts the fetches that are due (a playlist is fetched again
   after 12 hours; Live TV on, nothing playing: busy 0). Returns a number that changes when the channels, or the
   playlists themselves, changed: the Live TV tab's rows are made again */
unsigned iptv_tick(int busy);
void iptv_only_when_asked(int on); /* 1 = a playlist and its guide are fetched again only once channels are asked for */
void iptv_looked(void); /* Live TV is open: that asks for them */
unsigned iptv_generation(void);
unsigned iptv_clock_generation(void); /* the part of it that is only what is on: the minute moving on, a guide read */

/* Display positions, zero based. Group -1 edits categories. Move to a final position,
   or pass -1 for both positions to restore the provider order for this row. */
int iptv_order_count(const char *id, int group);
const char *iptv_order_label(const char *id, int group, int index);
int iptv_order_move(const char *id, int group, int from, int to);

typedef struct {
  int favorite, hidden, number;
  char folder[64];
} IptvChoice;
int iptv_choice(const char *id, int group, int pos, IptvChoice *out);
int iptv_customize(const char *id, int group, int pos, const IptvChoice *choice);
int iptv_item(const char *id, int group, int pos, Item *out);
enum { IPTV_PIN_SET, IPTV_PIN_UNLOCK, IPTV_PIN_LOCK, IPTV_PIN_REMOVE };
int iptv_pin(const char *id, int action, const char *pin);
int iptv_allowed(const char *channelId);
int iptv_hidden(const char *channelId); /* its playlist is there and locked: a saved channel is not listed */
unsigned iptv_position_revision(void);
int iptv_programme(const char *id, int group, int pos, int offset, char *out, size_t cap);
int iptv_guide_set(const char *id, const char *url);
/* a channel's shows from its playlist's guide that end after from, in order (the Live TV list and its guide); 0 when
   the playlist has no guide or none for it. The titles point into the guide: copy them before the next frame */
int iptv_channel_shows(const char *channelId, time_t from, IptvShow *out, int max);
int iptv_channel_desc(const char *channelId, time_t start, char *out, size_t cap); /* and what it says of one of them */
/* a channel's category ("" none) and playlist: 1, or 0 when its playlist is gone or locked */
int iptv_channel_facts(const char *channelId, char *group, size_t gcap, char *list, size_t lcap);
/* a favourite of the channel editor's: asked (set -1), or made one (1) or not (0), its other choices kept */
int iptv_channel_favorite(const char *channelId, int set);

/* ---- Live TV ---- */
/* the rows of the Live TV tab for the playlists: want is the tab's choice of source ("" all, "iptv:<id>" one playlist;
   anything else names an addon and gives none). At most max rows, in out[0..]; the count */
int iptv_live_defs(CatalogDef *out, int max, const char *want);
int iptv_is_def(const char *url); /* a row's address that is one of these (not a network address) */
/* the channels of a row (its address: CatalogDef.url) from item skip on, up to n: cb gets them on a later frame
   (list->total: how many came, -1 when the playlist could not be read; NULL: no memory). Its second argument is "more":
   some are left (1) or not (0); with first set (a row's first page) it is the "cached" of sb_catalog's callback, always
   0. A playlist still being fetched answers when it is. */
void iptv_catalog(const char *url, int skip, int n, int first, void (*cb)(ItemList *list, int more, void *ud),
                  void *ud);
/* a channel's details as a title page reads them: its stream (one video, the channel's own id, with the address) is in
   it; a new tree, or NULL when no playlist has the channel. rev: bumps when a fetch changed the channels */
cJSON *iptv_meta(const char *id);
unsigned iptv_meta_rev(void);
#endif
