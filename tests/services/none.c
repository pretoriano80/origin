/* No streaming services ticked: for the tests that build core/stremio.c and have no use for them */
#include "core/services.h"
cJSON *services_merge(cJSON *raw) {
  return raw;
}
int services_is(const char *url) {
  (void)url;
  return 0;
}
void services_catalog(const char *url, ServicesCb cb, void *ud) {
  (void)url;
  cb(0, 0, 0, ud);
}
