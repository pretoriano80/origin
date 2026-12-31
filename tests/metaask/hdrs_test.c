/* The request headers an addon gives with a stream (behaviorHints.proxyHeaders): all of them are kept, a long signed
   token among them; one too long to keep is left out alone, and the others stay. */
#include "core/stremio.c"
#include <assert.h>

const char *T(const char *en) {
  return en;
}
int usenet_from_stream(const cJSON *s, char *url, size_t cap, char *setup, size_t setupCap) {
  return 0;
}
StreamCache best_stream_cache_label(const char *name, const char *title) {
  return STREAM_CACHE_UNKNOWN;
}
int sb_stream_is_debrid_link(const Stream *s) {
  return !s->p2p;
}
int sb_magnet_hash(const char *x, char out[41]) {
  return 0;
}
static void parse(Stream *o, int tokenLen) {
  char tok[4000];
  memset(tok, 'a', sizeof tok);
  tok[tokenLen] = 0;
  cJSON *s = cJSON_CreateObject(), *rq;
  cJSON_AddStringToObject(s, "url", "https://a.test/v.m3u8");
  rq = cJSON_AddObjectToObject(cJSON_AddObjectToObject(cJSON_AddObjectToObject(s, "behaviorHints"), "proxyHeaders"),
                               "request");
  cJSON_AddStringToObject(rq, "Authorization", tok);
  cJSON_AddStringToObject(rq, "Referer", "https://site.test/");
  cJSON_AddStringToObject(rq, "User-Agent", "Mozilla/5.0");
  assert(stream_parse(o, s, "Addon"));
  cJSON_Delete(s);
}
int main(void) {
  static Stream s, back;
  parse(&s, 1500);
  assert(!strncmp(s.hdrs, "Authorization: aaa", 18) && strlen(s.hdrs) > 1550);
  assert(strstr(s.hdrs, "\nReferer: https://site.test/\nUser-Agent: Mozilla/5.0\n"));
  /* and it is all there when the stream is resumed later */
  cJSON *saved = cJSON_CreateObject();
  stream_to_saved(&s, saved);
  stream_from_saved(&back, saved);
  assert(!strcmp(s.hdrs, back.hdrs));
  cJSON_Delete(saved);
  parse(&s, 3000);
  assert(!strcmp(s.hdrs, "Referer: https://site.test/\nUser-Agent: Mozilla/5.0\n"));
  puts("stream headers passed");
  return 0;
}
