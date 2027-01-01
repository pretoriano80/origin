/* Persistent state: settings, the sign-in, the library cache and small caches, kept as one JSON
   document in the data folder and written back a moment after a change (never on every key). */
#ifndef SB_STORE_H
#define SB_STORE_H
#include "cJSON.h"
#include <stddef.h>

void store_init(const char *dataDir);
/* string / number values under the top-level object (settings and the like) */
const char *store_get(const char *key, const char *def);
void store_set(const char *key, const char *value);
/* whole JSON branches (library, addons, user): the returned node belongs to the store */
cJSON *store_node(const char *key);
int store_set_node(const char *key, cJSON *node); /* takes ownership; 0: no memory, what was kept stays */
cJSON *store_branch(const char *key, int array); /* the array (or object) under key, made if missing; NULL: no memory */
void store_remove(const char *key);
/* a branch that gates behaviour: set (NULL: removed) and written to disk before this returns; 1: saved. 0: not saved,
   and the live state is as it was (takes node either way) */
int store_commit_node(const char *key, cJSON *node);
unsigned store_serial(void); /* bumps on every change: a value read once stays good while it holds */
int store_write_atomic(const char *path, const void *data, size_t len);
int store_flush(void); /* persists the latest state, including queued saves; 0 on failure */
/* the same without waiting for the disk: a number to ask store_save_state() about (1: written, 0: not yet, -1: it could
   not be, and is tried again by store_pump()); 0 when it could not be started */
unsigned long long store_save_begin(void);
int store_save_state(unsigned long long save);
void store_busy(int on); /* keys are being pressed: a change waits up to HOLD_MS more, as printing a large library takes
                            two frames. Not one that is wanted at once (store_soon) */
void store_pump(void); /* writes a little after the last change; call per frame */
void store_soon(void); /* what is waiting to be saved goes with the next frame, off this thread: for an answer that must
                          not be lost, and for which the picture must not stop as it does in store_flush */
int store_failing(void); /* 1: the last saves failed, one after the other (a full disk): what changes now may be lost */
/* a node changed in place that can wait a minute to reach the disk (store_flush and any other change take it sooner) */
void store_touch_lazy(void);

/* file caches: bytes under a name (hashed from the key), with an age in seconds */
unsigned char *cache_read(const char *key, long maxAgeSec, size_t *len);
int cache_file(const char *key, long maxAgeSec, char *path,
               size_t cap); /* 1: a copy exists (and is young enough); its path */
/* for the drawing thread: is there a copy (young enough)? From an index in memory: never touches the disk, never waits
   on I/O. 0 while the index is not ready (the scan at start, in cache_prune_start's thread) or when the key is unknown
 */
int cache_known(const char *key, long maxAgeSec);
/* the limit of the cache folder. FIXED: value is MB; AUTO: 10% of the room there is; CUSTOM: value is 20, 30, 40 or 50%
   of it; OFF: nothing is kept on disk */
enum { CACHE_LIMIT_FIXED, CACHE_LIMIT_AUTO, CACHE_LIMIT_CUSTOM, CACHE_LIMIT_OFF };
int cache_persistent_enabled(void); /* 0: Off */
void cache_prune_start(int mode, int value); /* the cache folder kept under its limit, least recently used first (a
                                      thread at start; while running the writer thread prunes again when it grows past
                                      the cap or the free space falls under the floor (SB_CACHE_FLOOR_MB)) */
void cache_prune_configure(int mode, int value); /* a limit changed while running: applied on the writer thread */
int cache_room_start(
    long needBytes); /* 1: there is room now; 0: the cache is being emptied (a thread), poll cache_room_done */
int cache_room_done(void);
long long cache_cap_bytes(void); /* the cap in force (0 before cache_prune_start) */
long long cache_kept_bytes(
    void); /* the cache folder's size: after the prune at start, then kept up as files are written and pruned (-1 until
                the first prune ran); kept under the cap and above the free-space floor while running */
void cache_write(const char *key, const unsigned char *data, size_t len);
const char *store_data_dir(void);
/* one account's own keys set aside and another's put back, in the data folder's acct/ (from NULL: nothing set aside).
   The old data is written by a thread; the new one is read here (a deliberate switch, a few ms). Data whose file could
   not be written is kept, in state.json too, until a later switch or save writes it; a file that cannot be read is
   moved aside (.unreadable, .corrupt), never written over. The addons switched off here, Home's rows and the like go
   with the keys (SEEN_KEYS, storescope.c) */
/* Track a pending asynchronous write across profile switches on the main thread. */
typedef void (*StoreScopeObserver)(const char *from, const char *to);
void store_scope_observe(StoreScopeObserver fn);
/* Replace one key of a profile that is set aside, if it still holds `expected` (saved too if it already holds
   `replacement`). */
/* retry: the file could not be read or written */
enum { STORE_SCOPE_STALE = 0, STORE_SCOPE_SAVED = 1, STORE_SCOPE_RETRY = -1 };
typedef void (*StoreScopeDone)(int result, void *ud);
int store_scope_replace(const char *scope, const char *key, const cJSON *expected, const cJSON *replacement);
/* The same on the writer thread, with the answer from store_pump() on the main thread (after delayMs). 0: not queued.
   The caller keeps `ud` alive until `done` runs; it may ask again after a retry answer. */
int store_scope_replace_later(const char *scope, const char *key, const cJSON *expected, const cJSON *replacement,
                              int delayMs, StoreScopeDone done, void *ud);
/* before a switch changes: how it was while all profiles shared it, for the ones whose file is older than that */
void store_scope_note(const char *k);
void store_scope_swap(const char *from, const char *to, const char *const *keys, int n);
void store_scope_forget(const char *prefix); /* removes every acct/ file starting with prefix */
/* Removes key from the state and from the copies of the same data kept in acct/ (what start-up can restore from),
   leaving the rest of each copy as it is; a copy that cannot be written is tried again from store_pump(). 0: not all
   saved yet */
int store_disconnect_scoped_key(const char *key);
int store_sign_out(void); /* flush the signed-out state and retire recovery files */
int store_forget_copies(void); /* a sign-out: removes state.json.bak, .corrupt and .unreadable (they keep the sign-in key) */
#endif
