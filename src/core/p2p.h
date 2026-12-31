/* P2P streams, inside the app: the engine library is loaded and started the first time a P2P stream is
   played, keeps a small window of the film where the TV has room (flash, else RAM), serves the file on 127.0.0.1 for
   the player, and stops five minutes after the last film. Everything is called from the main thread. */
#ifndef SB_P2P_H
#define SB_P2P_H
#include <stdint.h>
typedef enum { P2P_LOCAL, P2P_LAN } P2pBackend;
typedef void (*P2pCb)(void *ud, const char *url, const char *err, uint64_t fileSize, P2pBackend backend);
int p2p_available(void);
void p2p_resolve(const char *p2pUrl, P2pCb cb, void *ud);
void p2p_resolve_local(const char *p2pUrl, P2pCb cb, void *ud); /* engine diagnostics */
/* before p2p_resolve, for a torrent whose addon does not say which file by its number: the episode it is for (season
   -1: none, anime; episode 0: a film) and the file's name if the addon gave it (or NULL); forgotten after it */
void p2p_episode(int season, int episode, const char *name);
/* a whole torrent (one whose address names no file) is known not to have the episode asked for: it was the last one
   opened, and its largest file was taken as no other fits, or a streaming server chose the file. 0 as well when nothing
   is known of it (the app was started since, or something else was opened) */
int p2p_pack_wrong(const char *url);
void p2p_cancel(void); /* Back while it resolves */
const char *p2p_status(void); /* the line for the player's art while resolving ("" while it is quick) */
const char *p2p_wait_reason(int waiting); /* while the player waits (1): "" until it is slow (~7 s at the start, 3 s
                                             mid-film), then one short reason; 0 resets */
int p2p_peer_line(char *out, int cap); /* "12 peers · 2.4 MB/s" (" · USB" when the buffer is on the USB drive) while a
                                          P2P stream is active; 0 when there is none */
void p2p_pace(int playing, int buffering, double durationSec,
              double aheadSec); /* the player, about once a second; aheadSec: seconds it holds, < 0 unknown */
void p2p_player_closed(void); /* P2P streams and their data go; the engine stays warm a while */
int p2p_moved_recently(
    void); /* the window changed place in the last 30 s (a USB drive went): a stream error then is worth one retry */
void p2p_pump(void);
void p2p_shutdown(void);
/* at exit: the engine stops (a few seconds at most) and its window files go */ /* once per frame */
#endif
