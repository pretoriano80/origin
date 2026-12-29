/* tests/setbackup: which of the state goes to the USB drive, and what a file from it can change */
#define SETBACKUP_PURE 1
#include "core/setbackup.c"
#include <assert.h>
int main(int argc, char **argv) {
  if (argc > 1) { /* the settings named that are not kept, one a line */
    for (int i = 1; i < argc; i++)
      if (!setbackup_key(argv[i]))
        puts(argv[i]);
    return 0;
  }
  cJSON *st = cJSON_Parse(
      "{\"authKey\":\"SECRET\",\"nvAccess\":\"SECRET\",\"user\":{\"email\":\"SECRET\"},\"lib\":{\"tt1\":{\"n\":\"SECRET\"}},"
      "\"addons\":[{\"transportUrl\":\"https://x/SECRET/manifest.json\"}],\"spProfiles\":[{\"pin\":\"SECRET\"}],"
      "\"accent\":\"red\",\"uiLang\":\"it\",\"homeRows\":{\"own\":true,\"order\":[\"0a\"]},\"adOn_com.x\":\"false\","
      "\"adOn_https://x/SECRET\":\"false\",\"liveAddon\":\"https://x/SECRET\",\"debridCache_AB\":\"persistent\","
      "\"catalogueRows\":{\"addon\":\"https://x/SECRET\"},\"recsLang1\":\"it\",\"seekStep\":5}");
  cJSON *s = setbackup_pick(st);
  char *t = cJSON_PrintUnformatted(s);
  assert(!strstr(t, "SECRET") && !strstr(t, "://"));
  assert(!strcmp(cJSON_GetObjectItem(s, "accent")->valuestring, "red"));
  assert(cJSON_IsNull(cJSON_GetObjectItem(s, "cwNext"))); /* never chosen */
  assert(cJSON_GetObjectItem(s, "homeRows") && cJSON_GetObjectItem(s, "adOn_com.x") &&
         cJSON_GetObjectItem(s, "debridCache_AB") && cJSON_GetObjectItem(s, "recsLang1"));
  assert(!cJSON_GetObjectItem(s, "seekStep")); /* (not a string: something is wrong with it) */

  /* put back into an app just installed, signed in again */
  cJSON *now = cJSON_Parse("{\"authKey\":\"NEW\",\"lib\":{\"tt2\":{}},\"cwNext\":\"90\",\"adOn_com.y\":\"false\","
                           "\"debridCache_CD\":\"temporary\",\"seekStep\":\"10\",\"accent\":\"blue\"}");
  assert(setbackup_apply(now, s) > 0);
  assert(!strcmp(cJSON_GetObjectItem(now, "authKey")->valuestring, "NEW") && cJSON_GetObjectItem(now, "lib")->child);
  assert(!strcmp(cJSON_GetObjectItem(now, "accent")->valuestring, "red"));
  assert(!cJSON_GetObjectItem(now, "cwNext") && !cJSON_GetObjectItem(now, "adOn_com.y"));
  assert(cJSON_GetObjectItem(now, "debridCache_CD") && !strcmp(cJSON_GetObjectItem(now, "seekStep")->valuestring, "10"));
  cJSON *again = setbackup_pick(now);
  assert(!setbackup_apply(now, s)); /* nothing left to change */

  /* a file someone else wrote */
  cJSON *bad = cJSON_Parse("{\"authKey\":\"X\",\"user\":null,\"lib\":null,\"accent\":{\"a\":1},\"uiLang\":7,"
                           "\"homeRows\":\"x\",\"subsLang\":\"ro\"}");
  setbackup_apply(now, bad);
  assert(!strcmp(cJSON_GetObjectItem(now, "authKey")->valuestring, "NEW") && cJSON_GetObjectItem(now, "lib"));
  assert(!strcmp(cJSON_GetObjectItem(now, "accent")->valuestring, "red"));
  assert(!strcmp(cJSON_GetObjectItem(now, "uiLang")->valuestring, "it"));
  assert(cJSON_IsObject(cJSON_GetObjectItem(now, "homeRows")));
  assert(!strcmp(cJSON_GetObjectItem(now, "subsLang")->valuestring, "ro"));
  assert(!setbackup_apply(now, NULL) && !setbackup_apply(NULL, s));
  free(t);
  cJSON_Delete(st);
  cJSON_Delete(s);
  cJSON_Delete(now);
  cJSON_Delete(again);
  cJSON_Delete(bad);
  puts("settings backup passed");
  return 0;
}
