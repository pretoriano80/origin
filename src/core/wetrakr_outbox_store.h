#ifndef SB_WETRAKR_OUTBOX_STORE_H
#define SB_WETRAKR_OUTBOX_STORE_H
#include "cJSON.h"
/* Dedicated writer for the small watched-action outbox. start copies json_text;
 * poll is non-blocking and joins only after the writer has finished. */
int wetrakr_outbox_store_start(const char *path, const char *json_text);
int wetrakr_outbox_store_poll(int *success);
cJSON *wetrakr_outbox_store_load(const char *path, int *status); /* 1 valid, 0 missing, -1 invalid/I/O */
#endif
