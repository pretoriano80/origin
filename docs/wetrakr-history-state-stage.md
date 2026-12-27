# WeTrakr watched-history persistence stage

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

Baseline: `6bac428` plus the committed synchronization foundation and the applied
Journal core and watched-history model patches.

## Purpose

This stage adds the durable state container needed by the upcoming watched-history
network worker. It does not start network requests or mutate Origin's Library.

## Persisted state

The state is keyed by the SHA-256 scope already produced by
`wetrakr_sync_scope_hash()` and stores:

- bootstrap phase and captured `journal_visible_until` boundary;
- opaque `X-Pagination-Next` cursors for the compact movie and episode history lists;
- whether each target has started or reached its terminal page;
- the normalized Journal cursor (`action_at`, `entry_id`);
- the compact watched-history aggregate model;
- the exact temporary `play_id` set needed to deduplicate Journal catch-up against
  plays already present in the bootstrap snapshot.

The temporary play-ID set is released when Journal catch-up completes. It is not
part of the steady-state model.

## Crash consistency

`wetrakr_history_state_save_file()` writes a sibling `.tmp` file, fsyncs it, renames
it over the target and fsyncs the containing directory where supported. The caller
must run this function on a background synchronization worker. It does not call
Origin store APIs or touch the rendering thread.

The loader has a 64 MiB upper bound, checks the complete JSON document (including
trailing bytes), validates the schema and rejects a scope mismatch. A missing file
is distinct from a corrupt file; callers must not treat corruption as an empty
history snapshot.

The compact-history cursors are opaque and are stored byte-for-byte. The caller
must URL-encode them when constructing the next request and must keep the same
endpoint, filters and compact mode while walking a cursor.

## State transitions

1. `BOUNDARY`: capture a valid `journal_visible_until`; initialize the Journal
   cursor at that visibility boundary; enter `MOVIES`.
2. `MOVIES`: commit each fully parsed/applied page and its opaque next cursor. A
   terminal page advances to `EPISODES`.
3. `EPISODES`: same cursor discipline. A terminal page advances to `JOURNAL`.
4. `JOURNAL`: catch up from the captured boundary, deduplicating plays against the
   temporary bootstrap play-ID set and advancing the Journal cursor only after
   successful application/persistence.
5. `READY`: release the temporary play-ID set after catch-up completes.

Transition helpers reject out-of-order completion. The runtime worker is not yet
wired in this stage; this is deliberate so persistence and crash-recovery rules can
be tested independently before enabling network traffic.

## Verification

- Strict C11 compile with `-Wall -Wextra -Werror` through the focused test runner.
- AddressSanitizer and UndefinedBehaviorSanitizer run passed.
- Tests cover state round-trip, scope isolation, opaque cursors, page transitions,
  persisted play-ID deduplication, atomic file save/load, corrupt JSON and trailing
  garbage rejection.
- No webOS build or live WeTrakr API test was performed for this stage.
