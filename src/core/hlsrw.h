/* An HLS playlist read through the header proxy (core/hproxy.c): every address in it (variants, segments, keys, init
   sections, renditions) becomes one of the proxy's own, so the player asks each of them with the stream's headers. Left
   as they were, a relative address went to the playlist's local one (the proxy answered it with the playlist again) and
   an absolute one went out without the headers. Pure: tests/hlsrw feeds it playlists. */
#ifndef SB_HLSRW_H
#define SB_HLSRW_H
#include <stddef.h>
int hls_is_playlist(const char *body, size_t n); /* it starts with #EXTM3U (after a BOM or blank space) */
void hls_resolve(const char *base, const char *rel, char *out, size_t cap); /* rel made absolute against base */
/* the proxy's secret (random, once per run): a local address carries a tag made with it, so the proxy fetches only
   the addresses it wrote itself, not any address another program on the device puts in a /u/ path. Until it is set,
   hls_local and hls_local_parse refuse every address */
void hls_set_key(const unsigned char key[16]);
/* the local address that fetches abs with the headers of the proxy's stream id:
   http://127.0.0.1:<port>/u/<id>/<tag>/<abs in hex>/<its file name>; 0 when abs is not http(s) or too long for one */
int hls_local(int port, unsigned id, const char *abs, char *out, size_t cap);
int hls_local_parse(const char *path, unsigned *id, char *url, size_t cap); /* a /u/ path back; 0 when not one, or its
                                                                             tag is not the proxy's */
/* the stream's headers for an address on another server than the stream's own: a playlist can name any host, and a login
   the addon gave for the stream is not for that one. same_origin: scheme, host and port are equal (in doubt: no);
   strip_creds: "Name: value\n" lines, Cookie, Authorization and Proxy-Authorization taken out, the rest kept */
int hls_same_origin(const char *a, const char *b);
void hls_strip_creds(char *hdrs);
/* http(s)://user:password@host/...: the address without its login (bare) and the login as the header a server asks for
   it in (hdr, "Authorization: Basic ...\n"). 0 when there is none, or no room */
int hls_url_login(const char *url, char *bare, size_t cap, char *hdr, size_t hcap);
/* the playlist with each address local (malloc'd and NUL-terminated, *outLen bytes); NULL when out of memory */
char *hls_rewrite(const char *body, size_t n, const char *base, int port, unsigned id, size_t *outLen);
#endif
