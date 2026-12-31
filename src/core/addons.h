/* The Stremio addon protocol as the official clients use it: which installed addon answers which request (a
   manifest's resources, types and id prefixes), catalogs' extra arguments (search, genre, skip, required ones),
   request addresses, and the cache hints an answer carries. Main thread only (the addon list lives in the store). */
#ifndef SB_ADDONS_H
#define SB_ADDONS_H
#include <stddef.h>
#include "cJSON.h"

/* the longest addon address kept: some addons carry their whole setup in it (Meteor: the debrid key, languages and
   filters as base64, often 600-1500 characters); a shorter cut sent them a broken setup (issue #5) */
#define ADDON_URL_MAX 2048
/* the most addons one title's stream list and the player's Sources show: far past any real account (issue #18: the
   list held 23 and Sources 16, and the answers of the rest were thrown away) */
#define ADDONS_MAX 128

/* the addon answers /{resource}/{type}/{id} (switched on here, its manifest's rules); id NULL: any id */
int addon_serves(const cJSON *ad, const char *resource, const char *type, const char *id);
/* it names the resource, whatever its types and ids (switched on here) */
int addon_declares(const cJSON *ad, const char *resource);
/* how many addons switched on answer it */
/* subtitles, leniently: declared at all, movie and series are always asked (the id prefixes still apply); and their
 * count */
int addon_serves_subs(const cJSON *ad, const char *type, const char *id);
int addon_count_subs(const char *type, const char *id);
void addon_base(const cJSON *ad, char *out,
                size_t cap); /* the transport URL without /manifest.json (its ?query kept) */
/* An addon that keeps a whole sign-in in its address (5-10 KB) does not fit the lists that hold ADDON_URL_MAX per
   catalogue. addon_base gives such an address as a short stand-in on the same host; what is joined to it stays legible,
   and addon_full, which the network layer asks just before a request goes out, puts the real address back (malloc'd;
   NULL: not a stand-in). Any thread */
#define ADDON_URL_LONG 1900
char *addon_full(const char *url);
/* The same for an id that does not fit where the app keeps ids (an addon that writes a whole address in it): cut, it
   would be another id. out: the id itself, or a stand-in that begins like it and is the same each time; addon_full puts
   the real one in the address that is asked. 0: too long for that too (out is empty). addon_id_full: the id behind a
   stand-in (malloc'd), NULL when it is not one. The library, the viewer's own collections and the catalogues' copies on
   disk have the real one */
int addon_id_short(const char *id, char *out, size_t cap);
char *addon_id_full(const char *id);
/* a stand-in whose id is no longer known (the oldest go when there are too many): nothing is to be kept under it */
int addon_id_lost(const char *id);
/* base with tail put in before its ?query, as the official core does: ".../x?a=b" + "/stream/movie/tt1.json" ->
   ".../x/stream/movie/tt1.json?a=b" */
void addon_join(char *out, size_t cap, const char *base, const char *tail);
const char *addon_name(const cJSON *ad); /* its manifest's name ("Addon") */
/* "{base}/{resource}/{type}/{id}[/{extra}].json", each part encoded; extra already "a=b&c=d" (NULL or "": none) */
void addon_url(char *out, size_t cap, const char *base, const char *resource, const char *type, const char *id,
               const char *extra);
/* appends "name=value" (value encoded) to an extra string */
void addon_extra_add(char *ex, size_t cap, const char *name, const char *value);
void addon_urlenc(const char *s, char *out, size_t cap);

/* a catalog's extra property by name (the full form, or the old extraSupported / extraRequired names); NULL when the
   catalog does not take it. *req: it must always be passed; *opts: its options (NULL when none) */
int addon_cat_extra(const cJSON *cat, const char *name, int *req, const cJSON **opts, int *optsLimit);
/* the catalog can be asked with exactly these extra names (every one supported, every required one among them) */
int addon_cat_accepts(const cJSON *cat, const char *const *names, int n);
/* what a catalog is asked with when nothing is chosen: "" (none), the first option of each required property
   ("genre=2025"), or -1 when a required property has no options (search, ids): such a catalog is no board row */
int addon_cat_default_extra(const cJSON *cat, char *out, size_t cap);
/* the same with one property set to value (a genre the viewer picked): the other required ones as above, -1 when one of
   them has no options. The property is added when the catalog does not require it */
int addon_cat_extra_with(const cJSON *cat, const char *name, const char *value, char *out, size_t cap);

/* an answer's cache hints in seconds (cacheMaxAge, staleRevalidate, staleError; -1 when absent) */
typedef struct {
  long maxAge, staleRevalidate, staleError;
} AddonCache;
void addon_cache_hints(const cJSON *answer, AddonCache *out);
#endif
