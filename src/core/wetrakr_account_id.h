#ifndef SB_WETRAKR_ACCOUNT_ID_H
#define SB_WETRAKR_ACCOUNT_ID_H
#include "cJSON.h"
#include <stddef.h>

/* /account/settings identifies the authenticated account as user.id. Accept
 * the root id form as a compatibility fallback for older responses. */
int wetrakr_account_id_from_settings(const cJSON *settings, char *out, size_t cap);

#endif
