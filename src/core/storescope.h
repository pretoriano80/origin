/* What store.c and storescope.c need of each other, and only setbackup.c includes besides: the state itself (main
   thread), and the two ticks the scope side has */
#ifndef SB_STORESCOPE_H
#define SB_STORESCOPE_H
#include "cJSON.h"
#include <stddef.h>

cJSON *store_root_live(void); /* the state's root, changed in place by a profile switch */
void store_root_touched(void); /* after such a change: saved later, the key index rebuilt */
/* a whole file, 0-terminated (free it); NULL when it cannot be read */
char *store_read_file(const char *p, size_t *len);
/* a file's JSON object, or NULL; present: 1 read, 0 not there, -1 there and not readable */
cJSON *store_load_json(const char *p, int *present);
void storescope_held_retry(void); /* store_flush: the profiles' files that could not be written, tried again */
void storescope_pump(void); /* store_pump: key replacements that are due, and copies still to scrub */
#endif
