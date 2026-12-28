/* Which stream of a fresh addon answer is the one remembered earlier (Resume last stream), and its state now: the cached
   flag and the label words saved when the stream was chosen go stale (a debrid file that was still downloading then is
   in the cloud now), so the saved copy takes the fresh answer's. */
#ifndef SB_STREAMID_H
#define SB_STREAMID_H
#include "core/stremio.h"

/* a plain http(s) link: neither P2P nor YouTube nor an externalUrl (the only entries with a cached flag) */
int sb_stream_is_debrid_link(const Stream *s);
/* the same file from the same addon: the info hash in both links when they carry one, else the file name, else the
   link's path (no query: tokens and expiries change). P2P and YouTube entries never match (they have no cached flag). */
int sb_stream_same(const Stream *a, const Stream *b);
/* what names this file, the same under a refreshed link: its video hash, else the torrent's hash in the link, else its
   file name, with its size when the addon gives one. 0 when only the link itself tells it apart */
int sb_stream_file_id(const Stream *s, char *out, size_t cap);
/* which of the addons asked for a video gave a remembered stream (-1: none): the one at its address, else the only one
   of its name, as an addon set up again has another address */
int sb_stream_addon_at(const Stream *s, const StreamAddon *a, int n);
/* old takes the fresh title and cached state when fresh is the same stream; 1 when anything changed */
int sb_stream_refresh(Stream *old, const Stream *fresh);
/* refresh from the first item that is the same stream: it decides, later look-alikes are ignored; 1 when changed */
int sb_stream_refresh_first(Stream *old, const Stream *items, int n);
/* the info hash a magnet link starts with (after "xt=urn:btih:"), as 40 hex digits: written so, or as the 32 letters
   and digits of base32. 0 when it is neither */
int sb_magnet_hash(const char *x, char out[41]);
/* a remembered link old enough that its host may have let it lapse: a fresh one is asked for first (now in ms) */
#define SB_LINK_FRESH_MS (6 * 3600e3)
int sb_stream_stale(const Stream *s, double now);
#endif
