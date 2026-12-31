/* What the TV is told about the film's picture on webOS 3/4 (AcbAPI_setMediaVideoData). An HDR10 film goes with its own
   mastering values and colour description, as the pipeline's videoInfo gave them: with zeros and "unspecified" in
   their place a webOS 3.4 set stayed in SDR, with washed-out colours. Kept apart from video_webos.c so
   tests/webos-picture can build it on a desktop. */
#ifndef SB_WEBOS_VIDEODATA_H
#define SB_WEBOS_VIDEODATA_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* the first value of key that is a number ({"currentTime":{"currentTime":8580}}: the outer one is an object) */
static double num_of(const char *p, const char *key) {
  size_t n = strlen(key);
  const char *q = p;
  while ((q = strstr(q, key))) {
    const char *v = q + n;
    while (*v == ' ')
      v++;
    if ((*v >= '0' && *v <= '9') || *v == '-' || *v == '.')
      return atof(v);
    q += n;
  }
  return -1;
}

enum { SEI_CLL = 6, SEI_PEAK = 7, SEI_FALL = 8, SEI_N = 12 };
static const char *const SEI_KEYS[SEI_N] = {
  "displayPrimariesX0",      "displayPrimariesX1",           "displayPrimariesX2",   "displayPrimariesY0",
  "displayPrimariesY1",      "displayPrimariesY2",           "maxContentLightLevel", "maxDisplayMasteringLuminance",
  "maxPicAverageLightLevel", "minDisplayMasteringLuminance", "whitePointX",          "whitePointY"
};
typedef struct {
  int known; /* 0: nothing usable was given, the placeholders go */
  long sei[SEI_N];
  int primaries, transfer, matrix;
} FilmColour;

/* A videoInfo's values. Taken only when the mastering display is all there with a peak luminance: some sets fail on
   HDR information with holes in it. The film's light levels may be missing (many films have none): then 0, "unknown".
 */
static void film_colour_read(FilmColour *c, const char *videoInfo) {
  FilmColour f = { 0 };
  for (int i = 0; i < SEI_N; i++) {
    char key[40];
    snprintf(key, sizeof key, "\"%s\":", SEI_KEYS[i]);
    double v = num_of(videoInfo, key);
    if (v < 0 && i != SEI_CLL && i != SEI_FALL)
      return;
    f.sei[i] = v > 0 && v < 1e9 ? (long)v : 0;
  }
  if (!f.sei[SEI_PEAK] || !f.sei[0])
    return;
  double p = num_of(videoInfo, "\"colorPrimaries\":"), t = num_of(videoInfo, "\"transferCharacteristics\":"),
         m = num_of(videoInfo, "\"matrixCoeffs\":");
  f.primaries = p > 0 && p < 256 && p != 2 ? (int)p : 9; /* (2 is "unspecified"): HDR10 is BT.2020 with PQ */
  f.transfer = t > 0 && t < 256 && t != 2 ? (int)t : 16;
  f.matrix = m > 0 && m < 256 && m != 2 ? (int)m : 9;
  f.known = 1;
  *c = f;
}

/* Writes the JSON. hdr is the pipeline's hdrType: only HDR10 and DolbyVision are passed on. Returns 1 when the film's
   own HDR10 values are in it. */
static int video_data_write(char *out, size_t cap, const char *mediaId, int w, int h, int rate, long bits,
                            const char *hdr, int interlaced, const FilmColour *c) {
  static const FilmColour NONE = { 0, { 0 }, 2, 2, 2 };
  int hdr10 = !strcasecmp(hdr, "HDR10"), own = hdr10 && c->known;
  char sei[560];
  size_t n = 0;
  if (!own)
    c = &NONE;
  if (!hdr10 && strcasecmp(hdr, "DolbyVision"))
    hdr = "none"; /* SDR keeps the values that always played */
  sei[0] = 0;
  for (int i = 0; i < SEI_N && n < sizeof sei; i++)
    n += (size_t)snprintf(sei + n, sizeof sei - n, "%s\"%s\":%ld", i ? "," : "", SEI_KEYS[i], c->sei[i]);
  snprintf(out, cap,
           "{\"content\":\"movie\",\"context\":\"%s\",\"video\":{\"adaptive\":false,\"bitRate\":%ld,"
           "\"data3D\":{\"currentPattern\":\"2d\",\"originalPattern\":\"2d\",\"typeLR\":\"LR\"},"
           "\"frameRate\":%d.0,\"hdrType\":\"%s\",\"height\":%d,\"width\":%d,\"mediaSei\":{%s},"
           "\"mediaVui\":{\"colorPrimaries\":%d,\"matrixCoeffs\":%d,\"transferCharacteristics\":%d,"
           "\"videoFullRangeFlag\":false},"
           "\"hfr\":false,\"path\":\"network\",\"pixelAspectRatio\":{\"height\":1,\"width\":1},\"rotation\":\"0\","
           "\"scanType\":\"%s\",\"specificRendering\":\"none\"}}",
           mediaId, bits > 0 ? bits : 8000000L, rate, hdr, h, w, sei, c->primaries, c->matrix, c->transfer,
           interlaced ? "VIDEO_INTERLACED" : "VIDEO_PROGRESSIVE");
  return own;
}
#endif
