#ifndef SB_WETRAKR_SYNC_SCOPE_H
#define SB_WETRAKR_SYNC_SCOPE_H

/* SHA-256 identity for one WeTrakr account paired with one Origin account/profile. */
int wetrakr_sync_scope_hash(const char *wetrakr_account, const char *origin_kind,
                            const char *origin_identity, char out[65]);

#endif
