#include "core/wetrakr_account_id.h"
#include <stdio.h>
#include <string.h>

static int copy_id(const cJSON *id, char *out, size_t cap) {
  if (cJSON_IsString(id) && id->valuestring && id->valuestring[0] && strlen(id->valuestring) < cap) {
    snprintf(out, cap, "%s", id->valuestring);
    return 1;
  }
  if (cJSON_IsNumber(id) && id->valuedouble > 0 && id->valuedouble <= 9007199254740991.0 &&
      id->valuedouble == (double)(long long)id->valuedouble) {
    int n = snprintf(out, cap, "%lld", (long long)id->valuedouble);
    return n > 0 && (size_t)n < cap;
  }
  return 0;
}

int wetrakr_account_id_from_settings(const cJSON *settings, char *out, size_t cap) {
  if (!out || !cap) return 0;
  out[0] = 0;
  if (!cJSON_IsObject(settings)) return 0;
  const cJSON *user = cJSON_GetObjectItemCaseSensitive(settings, "user");
  if (cJSON_IsObject(user) && copy_id(cJSON_GetObjectItemCaseSensitive(user, "id"), out, cap)) return 1;
  return copy_id(cJSON_GetObjectItemCaseSensitive(settings, "id"), out, cap);
}
