/* The Nuvio account: sign-in (a code on the TV approved on the phone, or email), the session kept fresh, the
   account's profiles, and each profile's addons, library, watch progress and watched history kept in step with
   Nuvio on the phone. Used only while a Nuvio account is in use (acct_is_nuvio): a Stremio account never reaches
   it. Every answer comes back on the main thread through a callback. */
#ifndef SB_NUVIO_H
#define SB_NUVIO_H
#include <stddef.h>

typedef void (*NvDoneCb)(int ok, const char *err, void *ud);

int nv_configured(void); /* this build carries Nuvio's server settings */
int nv_no_keys(void); /* ...but with placeholder keys (a local build): sign-in cannot work, and no request is sent */
void nv_log_keys(void); /* one line on stderr when so */
int nv_signed_in(void); /* a session is kept on this device */
const char *nv_email(void); /* the account's email ("" when unknown) */
int nv_logout(void); /* ends the session and forgets everything kept for it here */
int nv_session_lost(void); /* the server refused the kept session: once true, the app shows sign-in again */

/* the code on the TV: cb(ok, err) then nv_qr_code() / nv_qr_link() hold what to show */
void nv_qr_start(NvDoneCb cb, void *ud);
const char *nv_qr_code(void);
int nv_qr_typed(void); /* the code is short and can be typed in on its page; else only the link carries it */
const char *nv_qr_link(void);
double nv_qr_poll_s(void); /* seconds between checks */
/* one check: cb(1) once approved and signed in; cb(0, "pending"), cb(0, "expired") or cb(0, an error) */
void nv_qr_poll(NvDoneCb cb, void *ud);
void nv_login_email(const char *email, const char *password, NvDoneCb cb, void *ud);

/* profiles: index is Nuvio's profile_index (1 = the primary). cb may be NULL */
void nv_pull_profiles(NvDoneCb cb, void *ud);
int nv_profile_count(void);
/* avatar: the picture's address (the profile's own, or one of Nuvio's catalogue by its id), "" when it has none or the
   catalogue has not come yet: the colour and initial then */
typedef struct {
  int index;
  char name[96]; /* (the PIN pad also shows a sentence here: "Parent PIN for this TV", two bytes a letter in Russian) */
  unsigned color;
  int pin;
  int primaryAddons;
  char avatar[400];
} NvProfile;
int nv_profile_get(int i, NvProfile *out);
int nv_profile_current(void); /* 0 when none chosen yet */
const char *nv_profile_name(void);
void nv_profile_verify_pin(int index, const char *pin, NvDoneCb cb, void *ud);
void nv_profile_add(
    const char *name, NvDoneCb cb,
    void *ud); /* one more profile on the account, using the primary's addons; cb after the list is pulled again */
void nv_profile_select(int index); /* another profile: its data swapped in from this device's kept copy, no download */
int nv_profile_gone(void); /* the one in use was deleted in Nuvio's app: nothing is synced until another is chosen */
int nv_profile_kept(int index); /* this device already holds that profile's copy */
void nv_scope(int index, char *out, size_t cap);
const char *nv_user_key(void); /* account and profile: whose a remembered stream is */

/* the chosen profile's addons and library (with progress and watched history) */
void nv_addons_force_next(void); /* the next addon sync asks every manifest again (Sync now) */
int nv_addons_pending(void); /* an addon sync is out */
void nv_sync_addons(void (*cb)(int changed, void *ud), void *ud); /* (as sb_sync_addons) */
void nv_sync_library(void (*cb)(int changed, void *ud), void *ud);
unsigned nv_lib_sync_age(void); /* ms since the last library sync began (huge when none yet) */
void nv_names_again(void); /* the addons changed: the titles nobody had a name for are asked about again */
void nv_push_soon(void); /* a change here: synced a few seconds later */
int nv_has_tmdb_key(void); /* the signed-in account keeps a TMDB key (seen at the last sync) */
void nv_use_tmdb_key(void); /* use that key here: the user's own one goes */
void nv_device_tick(void); /* per frame with either account: this TV in the Nuvio account's list of devices */
void nv_tick(void); /* per frame, only with a Nuvio account */

/* Watch Together (core/partyapp.c): one of Nuvio's RPCs as the signed-in account (the session renewed first when it is about
   to end, the second address tried on a network failure), the answer's bytes valid only during the call; status 0: no
   answer (also when this build has no Nuvio keys: nothing is sent then). */
typedef void (*NvRpcCb)(int status, const unsigned char *body, size_t n, void *ud);
void nv_rpc_raw(const char *fn, const char *json, NvRpcCb cb, void *ud);
/* the session's access token (for the Realtime channel); 0 when there is none or this build has no keys */
int nv_access_token(char *out, size_t cap);
/* the Realtime socket's address (wss://<server>/realtime/v1/websocket?...: it holds the public key, so it is never
   logged); 0 when this build has no keys */
int nv_realtime_url(char *out, size_t cap);
#endif
