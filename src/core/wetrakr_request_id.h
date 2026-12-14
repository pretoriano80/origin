#ifndef SB_WETRAKR_REQUEST_ID_H
#define SB_WETRAKR_REQUEST_ID_H

/* Stable SHA-256 Idempotency-Key for retrying the exact same queue item.
 * Derived from the persistent queue-item key plus the account scope and body,
 * so a later identical logical action (same body, new queue item) gets a new
 * key and is not mistaken for a replay of an earlier one. */
int wetrakr_request_id(const char *queue_key, const char *account_id, const char *body, char out[65]);

#endif
