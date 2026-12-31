#include "core/addons.h"
#include "core/net.h"
#include "core/stremio.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what subs.c needs from the rest of the app, so that subs_load can run on its own: the "network" answers with the
   bytes stub_body was given, and nothing else is used */
static unsigned char *body;
static size_t body_len;
char stub_url[300]; /* what was asked for last */
void stub_body(const unsigned char *b, size_t n) {
  free(body);
  body = malloc(n + 1);
  memcpy(body, b, n);
  body[n] = 0;
  body_len = n;
}
unsigned char *net_fetch_sync(const char *url, size_t *len, int *status, int timeoutMs) {
  snprintf(stub_url, sizeof stub_url, "%s", url);
  (void)timeoutMs;
  unsigned char *o = malloc(body_len + 1);
  memcpy(o, body, body_len + 1);
  *len = body_len;
  *status = 200;
  return o;
}
void plat_thread_background(int level) {
  (void)level;
}
struct cJSON *net_json(const unsigned char *b) {
  return cJSON_Parse((const char *)b);
}
void net_json_free(struct cJSON *j) {
  cJSON_Delete(j);
}
NetRange *net_range_new(void) {
  return NULL;
}
int net_range_get(NetRange *r, const char *url, long long start, long len, unsigned char **out, long *got,
                  long long *total, int *httpStatus, int timeoutMs) {
  (void)r, (void)url, (void)start, (void)len, (void)out, (void)got, (void)total, (void)httpStatus, (void)timeoutMs;
  return NR_NET;
}
void net_range_free(NetRange *r) {
  (void)r;
}
const char *net_range_url(NetRange *r) {
  (void)r;
  return NULL;
}
char *addon_full(const char *url) {
  (void)url;
  return NULL;
}
cJSON *stub_addons; /* the installed add-ons: each serves subtitles for everything */
cJSON *sb_addons(void) {
  return stub_addons;
}
void sb_addon_key(const cJSON *addon, char *out, size_t cap) {
  (void)addon;
  if (cap)
    out[0] = 0;
}
int sb_addon_is(const cJSON *addon, const char *key) {
  (void)addon, (void)key;
  return 0;
}
unsigned long long sb_addon_instance_key(const cJSON *addon) {
  (void)addon;
  return 0;
}
int addon_serves_subs(const cJSON *ad, const char *type, const char *id) {
  (void)type, (void)id;
  return ad != NULL;
}
int addon_count_subs(const char *type, const char *id) {
  (void)type, (void)id;
  return 0;
}
void addon_base(const cJSON *ad, char *out, size_t cap) {
  (void)ad;
  if (cap)
    out[0] = 0;
}
const char *addon_name(const cJSON *ad) {
  (void)ad;
  return "";
}
void addon_url(char *out, size_t cap, const char *base, const char *resource, const char *type, const char *id,
               const char *extra) {
  (void)base, (void)resource, (void)type, (void)id, (void)extra;
  if (cap)
    out[0] = 0;
}
void addon_extra_add(char *ex, size_t cap, const char *name, const char *value) {
  (void)ex, (void)cap, (void)name, (void)value;
}
void addon_urlenc(const char *s, char *out, size_t cap) {
  (void)s;
  if (cap)
    out[0] = 0;
}
