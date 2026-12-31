/* The addon protocol's links to a page of the app (a stream's externalUrl, a title's links): what they name, with their
   %-escapes undone. Pure text work: core/app.c opens the pages. */
#ifndef SB_APPLINK_H
#define SB_APPLINK_H
#include "core/stremio.h"
/* stremio:///detail/<type>/<id>[/<video id>][?...]: 1 with its type, id and videoId (""), 0 another link */
int applink_title(const char *url, Item *it);
/* stremio:///search?search=<words> (or ?query=): 1 with the words */
int applink_search(const char *url, char *out, size_t cap);
/* stremio:///discover/<addon's address>/<type>/<catalogue's id>[?<property>=<value>&...]: 1 with its parts; extra stays
   as an address has it (what is asked for from the start of the list on: skip is left out) */
typedef struct {
  char addon[ADDON_URL_MAX], type[24], id[128], extra[200], genre[96]; /* genre: the one it asks for, to read, or "" */
} CatLink;
int applink_catalogue(const char *url, CatLink *out);
#endif
