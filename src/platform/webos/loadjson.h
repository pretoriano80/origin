/* The JSON the TV's media service is asked to load a stream in. The address comes from an add-on or a playlist, so it
   is written as a JSON string: a quote, a backslash or a control character in it must not end the string or add keys
   of its own. Kept apart from video_webos.c so tests/webos-load can build it on a desktop. */
#ifndef SB_WEBOS_LOADJSON_H
#define SB_WEBOS_LOADJSON_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* malloc'd, or NULL when memory is short. startOpt is a ready JSON fragment ("" or ends in a comma). A list of pieces
   (HLS) is loaded as one, as LG's own video plugin does: without that webOS 25 loses the pieces' times and never starts
 */
static char *webos_load_json(const char *startOpt, const char *appId, const char *windowId, const char *url) {
  const char *kind = strstr(url, ".m3u8") ? "\"mediaTransportType\":\"HLS\"," : "";
  size_t cap = 6 * strlen(url) + strlen(startOpt) + strlen(appId) + strlen(windowId) + 256; /* \u00XX: 6 for 1 */
  char *out = malloc(cap);
  if (!out)
    return NULL;
  size_t n = (size_t)snprintf(out, cap,
                              "{\"payload\":{%s\"option\":{%s\"useSeekableRanges\":true,\"appId\":\"%s\","
                              "\"bufferControl\":{\"userBufferCtrl\":false},\"windowId\":\"%s\"}},\"uri\":\"",
                              kind, startOpt, appId, windowId);
  for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
    if (*p == '"' || *p == '\\') {
      out[n++] = '\\';
      out[n++] = (char)*p;
    } else if (*p < 0x20)
      n += (size_t)snprintf(out + n, 7, "\\u%04x", *p);
    else
      out[n++] = (char)*p;
  }
  memcpy(out + n, "\",\"type\":\"media\"}", 18); /* with its NUL */
  return out;
}
#endif
