/* NNTP, the protocol of Usenet servers, as far as reading posts by their Message-ID: sign in (AUTHINFO USER/PASS),
   BODY and STAT. The connection is net.c's raw one (TLS when the server is nntps). Worker threads only: every call
   blocks. Nothing here logs a user name or a password. */
#ifndef SB_NNTP_H
#define SB_NNTP_H
#include <stddef.h>

typedef struct {
  char host[128], user[128], pass[128];
  int port, tls, conns; /* conns: how many connections at once the account allows (the address's "/N") */
} NntpServer;
/* "nntps://user:pass@host:563/8" (the form of a Stremio stream's "servers"), also "nntp://...", "host", "host:port"
   and "user:pass@host": nntps, port 563 (119 for nntp) and 4 connections unless said. User and password may be
   percent-encoded. 1 when it names a host */
int nntp_server_parse(const char *s, NntpServer *out);
/* back into that form (user and password percent-encoded where needed) */
void nntp_server_format(const NntpServer *sv, char *out, size_t cap);
/* "news.example.com:563 (TLS, 8 connections)": for the log and Settings, never the user or password */
void nntp_server_label(const NntpServer *sv, char *out, size_t cap);

typedef struct NntpConn NntpConn;
enum {
  NNTP_OK = 0,
  NNTP_MISSING = -1, /* the server does not have the article (430) */
  NNTP_AUTH = -2, /* the sign-in was refused */
  NNTP_NET = -3, /* no connection, or it broke */
  NNTP_PROTO = -4, /* an answer that makes no sense */
  NNTP_BUSY = -5, /* the server refuses more connections now (400, 502 at the greeting) */
  NNTP_QUIET = -6 /* nothing came from it for as long as it was waited for */
};
/* connects and signs in; NULL with *err (and why, for the log) when it cannot. waitMs: the longest wait for the next
   bytes, here and in the calls below until nntp_wait changes it; a wait ends soon after *stop (or NULL) is set */
NntpConn *nntp_open(const NntpServer *sv, int waitMs, const volatile int *stop, int *err, char *why, size_t whyCap);
void nntp_wait(NntpConn *c, int waitMs);
/* the article's body, dot-unstuffed, lines ending in "\n" (malloc'd in *out, *len bytes): NNTP_OK or NNTP_* */
int nntp_body(NntpConn *c, const char *msgid, char **out, size_t *len);
/* whether the server has the article, without its body: NNTP_OK, NNTP_MISSING or an error */
int nntp_stat(NntpConn *c, const char *msgid);
void nntp_close(NntpConn *c); /* QUIT, then the connection goes */
const char *nntp_why(int err);
#endif
