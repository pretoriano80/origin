/* Usenet streams, inside the app: an addon's stream with an "nzbUrl" (Stremio's NZB source) plays through the viewer's
   own Usenet provider (Settings > Keys) or the servers the addon names ("servers": nntp(s)://user:pass@host:port/N).
   The NZB is fetched, the video found in it (a video file, or one stored uncompressed in RAR volumes; obfuscated names
   are read from the posts themselves), and its parts fetched on a few connections at once as the player reads, into
   a small cache in memory, served on 127.0.0.1 (core/hproxy.c) with byte ranges, so the player seeks as in any file.
   No PAR2 repair: a release where a part is seen to be missing before it plays fails at once with a message, so the
   next source is tried. A few parts found missing later are filled with zeros: a short glitch, and the film goes on.
   Calls are for the main thread, unless said. */
#ifndef SB_USENET_H
#define SB_USENET_H
#include <stddef.h>

#define USENET_STORE_KEY "usenetServer" /* the provider, as "nntps://user:password@host:563/8" */
struct cJSON;
/* a stream object that is an NZB source: its address for the app ("nzb:" and the NZB's) in url, and in extra what
   else it needs to play (the addon's servers, one per line, and its fileMustInclude as a "match:" line). 0 otherwise */
int usenet_from_stream(const struct cJSON *s, char *url, size_t urlCap, char *extra, size_t extraCap);
int usenet_is_url(const char *url);
/* the address a player can open (http://127.0.0.1:<port>/n/<id>/<name>) and the file's size, or err (translated) */
typedef void (*UsenetCb)(void *ud, const char *url, const char *err, unsigned long long size);
void usenet_resolve(const char *url, const char *extra, UsenetCb cb, void *ud);
int usenet_resolving(void);
const char *usenet_status(void); /* the line for the player's art while it resolves ("" while it is quick) */
void usenet_pump(void); /* hands the answer over (from the player, every frame while it resolves) */
void usenet_player_closed(void); /* the stream, its connections and its cache go */
/* the provider set in Settings: 1 and *host (host:port, nothing secret) when there is one */
int usenet_provider_label(char *host, size_t cap);
/* the local server's side: one request for /n/... (any thread: hproxy's request thread); snd writes to the player */
void usenet_serve(const char *req, int (*snd)(void *ctx, const void *p, size_t n), void *ctx);

/* the parts that are pure (tests): a stream byte -> (file, its byte); n pieces in stream order */
typedef struct {
  long long at, len, off; /* the stream's bytes [at, at+len) are the file's from off */
  int file;
} UsenetPiece;
int usenet_piece_at(const UsenetPiece *pc, int n, long long pos); /* the piece holding pos, -1 when none */
#endif
