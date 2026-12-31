/* add-ons that seal their whole setup in every subtitle's address (Subtitle Sync, #25) send links past 1 KB: they are
   listed whole, up to SB_URL_MAX */
#include "core/stremio.h"
#include "core/subs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void stub_body(const unsigned char *b, size_t n);
extern cJSON *stub_addons;

static SubEntry *got;
static int gotN, done;
static void on_find(SubEntry *l, int n, int final, int ok, int preferredPending, const SubFindSource *sources, int nsrc,
                    void *ud) {
  (void)ok, (void)preferredPending, (void)sources, (void)nsrc, (void)ud;
  free(got);
  got = l, gotN = n, done = final;
}
int main(void) {
  static const size_t len[] = { 1023, 1024, 1048, SB_URL_MAX - 1, SB_URL_MAX }; /* all but the last fit */
  enum { N = sizeof len / sizeof len[0] };
  static char url[N][SB_URL_MAX + 1];
  cJSON *answer = cJSON_CreateObject(), *list = cJSON_AddArrayToObject(answer, "subtitles");
  for (int i = 0; i < N; i++) {
    memset(url[i], 'a', len[i]);
    memcpy(url[i], "https://test.invalid/", 21);
    cJSON *s = cJSON_CreateObject();
    cJSON_AddStringToObject(s, "lang", "pob");
    cJSON_AddStringToObject(s, "url", url[i]);
    cJSON_AddItemToArray(list, s);
  }
  char *body = cJSON_PrintUnformatted(answer);
  stub_body((const unsigned char *)body, strlen(body));
  stub_addons = cJSON_CreateArray();
  cJSON_AddItemToArray(stub_addons, cJSON_CreateObject());
  const SubQuery q = { .type = "movie", .vid = "tt1" };
  subs_find(&q, NULL, 0, "", on_find, NULL);
  for (int i = 0; i < 5000 && !done; i++) {
    subs_pump();
    usleep(1000);
  }
  assert(done);
  int bad = gotN != N - 1;
  for (int i = 0; i < N - 1; i++) {
    int k = 0;
    for (int j = 0; j < gotN; j++)
      k += !strcmp(got[j].url, url[i]);
    if (k != 1) {
      printf("FAILED: an address of %zu bytes is listed %d time(s), not once\n", len[i], k);
      bad = 1;
    }
  }
  free(got);
  free(body);
  cJSON_Delete(answer);
  cJSON_Delete(stub_addons);
  if (bad)
    return 1;
  puts("long subtitle addresses: ok");
  return 0;
}
