/* Streams that need their own request headers (an addon's behaviorHints.proxyHeaders): the TV's media pipeline is
   given a local address instead, and a small proxy on 127.0.0.1 (this device only) fetches the real one with those
   headers on every request (ranges included), its response headers replaced where the addon says so. The subtitle
   reader, the size and hash reads go through the same address, so every request for that stream carries them. */
#ifndef SB_HPROXY_H
#define SB_HPROXY_H
#include <stddef.h>
#define SB_HDRS_MAX 2048 /* a stream's own request headers in all: a signed token alone may take a kilobyte */
/* the local address for url with reqHdrs / respHdrs ("Name: value" lines); 0 when the proxy cannot start (then url) */
int hproxy_url(const char *url, const char *reqHdrs, const char *respHdrs, char *out, size_t cap);
/* the player left its stream: the cookies the servers set for it go (its address stays good and starts with none) */
void hproxy_player_closed(void);
/* "http://127.0.0.1:<port>", the proxy started (Usenet streams are served under its /n/: core/usenet.c); 0 when it
   cannot start. Any thread */
int hproxy_base(char *out, size_t cap);
enum { HPROXY_CACHE_OFF, HPROXY_CACHE_TEMPORARY, HPROXY_CACHE_PERSISTENT, HPROXY_CACHE_MEMORY };
/* Like hproxy_url, read ahead of the player (core/dcache.h) for addon-verified debrid links: in memory, and on the USB
   drive too when it is temporary or persistent there. cacheIdentity should be
   stable across refreshed signed URLs when the addon supplies a content hash. size: what the addon says the file is, 0
   when it does not; a much shorter answer (a host's "link expired" clip) is neither kept nor played from the cache */
int hproxy_url_ex(const char *url, const char *reqHdrs, const char *respHdrs, int cacheMode,
                  const char *cacheIdentity, double size, char *out, size_t cap);
void hproxy_cache_playback_end(void); /* after the player unloads: the reading ahead ends, a temporary cache goes */
int hproxy_cache_clear_persistent(const char *driveId); /* clear only this drive's app-owned Debrid cache */
void hproxy_cache_maintenance(void); /* schedule idle-content expiration; cheap to call from the main tick */

/* A file whose only sound the TV can't decode, or whose picture is Dolby Vision profile 7, converted on this device
   (libsbdts: video copied, a profile 7 picture as 8.1, the sound as Dolby Digital or as it is) and served as local HLS:
   /h/<id>/index.m3u8 and /h/<id>/<n>.ts, or, for a file without a keyframe index, one stream
   /h/<id>/all.ts?t=<seconds>. One conversion at a time; calls for the main thread (the work is on threads) */
typedef struct {
  int indexed, continuous, outCh, dvIn, dvOut; /* indexed: the converter found the file's index; continuous: served as
                                                  one stream all.ts?t= (no index, or HC_CONTINUOUS) */
  double dur;
  char vcodec[16], path[96];
} HlsConvInfo;
enum {
  HC_NOINDEX = 1,
  HC_DV81 = 2,
  HC_COPYAUDIO = 4,
  HC_CONTINUOUS = 8
}; /* the file is known to have no Cues; profile 7 as 8.1; the audio track as it is; one stream all.ts?t= even with an
      index (#81: the remux for MKVs LG's player cannot seek in; no HLS, so no HEVC-in-HLS question) */
#if SB_HAS_DTS
int hls_conv_available(void); /* the converter library is installed */
void hls_conv_start(const char *url, int audioOrd,
                    int flags); /* audioOrd among the file's audio tracks (-1 the first DTS / TrueHD) */
int hls_conv_poll(char *url, size_t cap, char *why, size_t whyCap,
                  HlsConvInfo *info); /* 0 opening, 1 ready (url to load), -1 failed (why) */
void hls_conv_stop(void);
/* one line on what the converter is doing and how fast (for the log when the TV's player runs out of film); 0 when no
   conversion is running. Any thread */
int hls_conv_state(char *out, size_t cap);
#else
static inline int hls_conv_available(void) {
  return 0;
}
static inline void hls_conv_start(const char *url, int audioOrd, int flags) {
  (void)url;
  (void)audioOrd;
  (void)flags;
}
static inline int hls_conv_poll(char *url, size_t cap, char *why, size_t whyCap, HlsConvInfo *info) {
  (void)url;
  (void)cap;
  (void)why;
  (void)whyCap;
  (void)info;
  return -1;
}
static inline void hls_conv_stop(void) {}
static inline int hls_conv_state(char *out, size_t cap) {
  (void)out;
  (void)cap;
  return 0;
}
#endif
#endif
