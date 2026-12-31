/* Profiles for a Stremio account, kept on this device only. Stremio has no profiles of its own, so a list of them
   (a name and a colour each, and a PIN if one is set) is kept here, and each one's list, watch progress, remembered
   streams, "Not interested" and hidden Continue Watching are set aside in a file of their own and swapped in when the
   profile is chosen, the way a Nuvio profile's are (core/nuvio.c). The first profile is the account's own: it is the
   only one that syncs with Stremio. The others start empty and keep their data on this device. The addons stay the
   account's. With no list (the default) nothing here does anything and the account works as it always did. */
#ifndef SB_STPROF_H
#define SB_STPROF_H
#include <stddef.h>
#include "core/nuvio.h" /* NvProfile: the same row the chooser draws */

#define SP_MAX 6
#define SP_MAIN 1 /* the account's own profile: it cannot be removed */

int sp_count(void); /* 0 while the account has no profiles */
int sp_get(int i, NvProfile *out); /* the profile at list position i (index is its id, 1..SP_MAX) */
int sp_current(void); /* the id in use, 0 when there is no list */
const char *sp_name(void); /* the name of the one in use ("" when none) */
long long sp_made(int id); /* when it was made: tells it from an earlier one that had its number (0: not known) */
int sp_local_only(void); /* the one in use is not the account's own: nothing of it goes to or comes from Stremio */
/* one more profile. With no list yet, the account's own is made first, called mainName. Returns its id, or 0 (full, or
   no name). A name already there answers with that one's id */
int sp_add(const char *name, const char *mainName);
int sp_rename(int id, const char *name); /* 0: no name, or another profile has it */
void sp_set_color(int id, unsigned rgb);
int sp_remove(int id); /* its data goes. 0 for the account's own, the one in use, or one that is not there */
void sp_select(int id); /* the one in use's data set aside, this one's put back: instant, nothing downloaded */
int sp_pin_check(int id, const char *pin); /* 1: no PIN is set, or it is this one */
void sp_pin_set(int id, const char *pin); /* NULL or "": no PIN */
void sp_scope(int id, char *out, size_t cap); /* the name of a profile's own data (its file in acct/) */
/* the account's details came after profiles were made here: noted in them, so that the profiles keep the files and the
   PINs made while the account had no id */
struct cJSON;
void sp_keep_scope(struct cJSON *user);
int sp_has_pin(int id); /* the profile has a PIN */
/* a PIN kept as a hash of itself and a scope name (a lock for the household, not a secret from someone who can read the
   files): the one profile PINs use, and the Kids lock's parent PIN */
void sp_pin_digest(const char *scope, const char *pin, char *out, size_t cap);
void sp_forget(void); /* signing out: the list, and every profile's data, gone */
const char *const *sp_keys(int *n); /* the store keys a profile owns */
#endif
