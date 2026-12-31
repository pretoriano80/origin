/* What the TV is told of the film's picture on webOS 3/4 (src/platform/webos/videodata.h): an HDR10 film's own values
   when they are whole, and the message of before in every other case. */
#include "cJSON.h"
#include "videodata.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...)                              \
  do {                                             \
    if (!(c)) {                                    \
      fails++;                                     \
      fprintf(stderr, "FAIL line %d: ", __LINE__); \
      fprintf(stderr, __VA_ARGS__);                \
      fputc('\n', stderr);                         \
    }                                              \
  } while (0)

#define SEI(cll, peak)                                                                                   \
  "\"mediaSei\":{\"displayPrimariesX0\":13250,\"displayPrimariesX1\":7500,\"displayPrimariesX2\":34000," \
  "\"displayPrimariesY0\":34500,\"displayPrimariesY1\":3000,\"displayPrimariesY2\":16000," cll           \
  "\"maxDisplayMasteringLuminance\":" peak ",\"minDisplayMasteringLuminance\":50,\"whitePointX\":15635," \
  "\"whitePointY\":16450}"
#define INFO(sei, vui) "{\"videoInfo\":{\"width\":3840,\"height\":2160,\"hdrType\":\"HDR10\"," sei vui "}}"
static double at(const cJSON *j, const char *obj, const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, "video");
  v = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(v, obj), key);
  return cJSON_IsNumber(v) ? v->valuedouble : -1;
}
static cJSON *told(const char *info, const char *hdr, int wantOwn) {
  FilmColour c = { 0 };
  char out[2048];
  film_colour_read(&c, info);
  int own = video_data_write(out, sizeof out, "_abc", 3840, 2160, 24, 0, hdr, 0, &c);
  CHECK(own == wantOwn, "%s: own values %d, want %d", hdr, own, wantOwn);
  cJSON *j = cJSON_Parse(out);
  CHECK(j != NULL, "invalid JSON: %s", out);
  return j;
}
int main(void) {
  const char *vui = ",\"mediaVui\":{\"colorPrimaries\":9,\"matrixCoeffs\":10,\"transferCharacteristics\":16}";
  char whole[2048];
  snprintf(whole, sizeof whole,
           INFO(SEI("\"maxContentLightLevel\":1000,\"maxPicAverageLightLevel\":400,", "10000000"), "%s"), vui);
  cJSON *j = told(whole, "HDR10", 1);
  CHECK(at(j, "mediaSei", "displayPrimariesX2") == 34000, "the film's primaries are lost");
  CHECK(at(j, "mediaSei", "displayPrimariesY0") == 34500, "the film's primaries are lost");
  CHECK(at(j, "mediaSei", "maxContentLightLevel") == 1000 && at(j, "mediaSei", "maxPicAverageLightLevel") == 400,
        "light");
  CHECK(at(j, "mediaSei", "maxDisplayMasteringLuminance") == 10000000, "peak");
  CHECK(at(j, "mediaSei", "whitePointY") == 16450, "white point");
  CHECK(at(j, "mediaVui", "colorPrimaries") == 9 && at(j, "mediaVui", "matrixCoeffs") == 10 &&
            at(j, "mediaVui", "transferCharacteristics") == 16,
        "the colour description");
  cJSON_Delete(j);
  /* no light levels and no colour description: 0, and BT.2020 with PQ */
  j = told(INFO(SEI("", "10000000"), ""), "HDR10", 1);
  CHECK(at(j, "mediaSei", "maxContentLightLevel") == 0, "light levels made up");
  CHECK(at(j, "mediaVui", "transferCharacteristics") == 16 && at(j, "mediaVui", "colorPrimaries") == 9, "not PQ");
  cJSON_Delete(j);
  /* zeros, a hole, or nothing: the placeholders, as before */
  const char *none[] = { INFO(SEI("", "0"), ""),
                         "{\"videoInfo\":{\"hdrType\":\"HDR10\",\"mediaSei\":{\"displayPrimariesX0\":13250}}}",
                         "{\"videoInfo\":{\"hdrType\":\"HDR10\"}}" };
  for (int i = 0; i < 3; i++) {
    j = told(none[i], "HDR10", 0);
    CHECK(at(j, "mediaSei", "displayPrimariesX0") == 0 && at(j, "mediaVui", "colorPrimaries") == 2, "case %d", i);
    cJSON_Delete(j);
  }
  /* Dolby Vision and SDR never get them */
  cJSON_Delete(told(whole, "DolbyVision", 0));
  j = told(whole, "none", 0);
  CHECK(at(j, "mediaSei", "maxDisplayMasteringLuminance") == 0, "HDR values on an SDR film");
  cJSON_Delete(j);
  /* a later report without the values keeps those known */
  FilmColour c = { 0 };
  film_colour_read(&c, whole);
  film_colour_read(&c, "{\"videoInfo\":{\"width\":3840}}");
  CHECK(c.known && c.sei[SEI_PEAK] == 10000000, "the values were forgotten");
  /* what an SDR film sent before, to the letter */
  char out[2048];
  FilmColour z = { 0 };
  video_data_write(out, sizeof out, "_x", 1920, 1080, 25, 5, "none", 1, &z);
  CHECK(
      !strcmp(
          out,
          "{\"content\":\"movie\",\"context\":\"_x\",\"video\":{\"adaptive\":false,\"bitRate\":5,\"data3D\":{\"currentPattern\":\"2d\",\"originalPattern\":\"2d\",\"typeLR\":\"LR\"},\"frameRate\":25.0,\"hdrType\":\"none\",\"height\":1080,\"width\":1920,\"mediaSei\":{\"displayPrimariesX0\":0,\"displayPrimariesX1\":0,\"displayPrimariesX2\":0,\"displayPrimariesY0\":0,\"displayPrimariesY1\":0,\"displayPrimariesY2\":0,\"maxContentLightLevel\":0,\"maxDisplayMasteringLuminance\":0,\"maxPicAverageLightLevel\":0,\"minDisplayMasteringLuminance\":0,\"whitePointX\":0,\"whitePointY\":0},\"mediaVui\":{\"colorPrimaries\":2,\"matrixCoeffs\":2,\"transferCharacteristics\":2,\"videoFullRangeFlag\":false},\"hfr\":false,\"path\":\"network\",\"pixelAspectRatio\":{\"height\":1,\"width\":1},\"rotation\":\"0\",\"scanType\":\"VIDEO_INTERLACED\",\"specificRendering\":\"none\"}}"),
      "changed for SDR: %s", out);
  if (fails) {
    fprintf(stderr, "%d failed\n", fails);
    return 1;
  }
  puts("webos picture data: ok");
  return 0;
}
