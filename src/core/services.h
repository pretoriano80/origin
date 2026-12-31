/* The streaming services the viewer ticked (Settings > For You): what each one has now in their region, as catalogues
   ("Netflix · Movies", "Netflix · Series") among the addons' on Home and in the Catalogue tab, so they are hidden and
   put in order in the same pages (Home rows, Catalogue rows). They are lists to browse: a title opens its usual page.

   The titles and the services come from TMDB, whose data on where a title streams is JustWatch's. To the rest of the
   app this is one more addon, kept in this device's list only, at an address that is no network address; a row of it is
   answered here. Main thread only. */
#ifndef SB_SERVICES_H
#define SB_SERVICES_H
#include "cJSON.h"
#include <stddef.h>

#define SERVICES_BASE "services://tmdb"
#define SERVICES_KEY "services" /* the store: [{"id":8,"name":"Netflix"},...], in the order they were ticked */
#define SERVICES_MAX 12 /* ticked */
#define SERVICES_LIST 40 /* offered */
#define SERVICES_PAGE 20 /* titles in one answer of TMDB's */
typedef struct {
  int id, on; /* TMDB's number for it */
  char name[64];
} Service;
/* those of the region, the best known first, after any ticked one the region does not list. Asks TMDB for them the
   first time: until they are in only a few known everywhere are offered. services_gen moves when they came */
int services_list(Service *out, int max);
unsigned services_gen(void);
int services_set(const Service *s, int on); /* 0: too many already, or it could not be kept */
/* the addons with this one after them while a service is ticked and there is a TMDB key; raw as it is otherwise */
cJSON *services_merge(cJSON *raw);
int services_is(const char *url);
/* a row's titles: metas as an addon gives them (NULL: no answer), how many TMDB counted for the page (some have no IMDb
   id and are left out), and whether there are more. cb is called once, perhaps before this returns */
typedef void (*ServicesCb)(const cJSON *metas, int counted, int more, void *ud);
void services_catalog(const char *url, ServicesCb cb, void *ud);
#endif
