# WeTrakr activity snapshot persistence

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

## Scope
This patch adds durable persistence for the normalized `GET /sync/last_activities`
snapshot in each existing WeTrakr account + Origin account/profile history scope.

## Changes
- History state schema advances from 3 to 4.
- The snapshot stores the documented per-type markers and `journal_visible_until`.
- Serialization rejects invalid timestamps and malformed snapshot objects.
- Schema 1/2/3 states remain loadable; their missing snapshot is treated as not yet captured.
- The bootstrap worker stores the same normalized snapshot used to establish the initial Journal boundary.

- Added later: each marker is stored under its section and name (`episodes.last_tracking_watched_at`). Films, shows and
  episodes shared the bare name before, came back with the films' stamp, and made every check look like a change. The bare
  names are still written for older versions, and read when the full ones are missing.

## Why
Incremental sync must compare the relevant activity markers, not the raw response:
`journal_visible_until` advances independently and must not itself trigger a sync.
Persisting the markers lets the next worker cycle detect watched-list changes and
playback changes after restart without refetching compact history snapshots.

## Verification
All eight focused suites passed on the combined 6bac428 + agreed WeTrakr stack:
- wetrakr_sync_state
- wetrakr_journal
- wetrakr_history_model
- wetrakr_history_state
- wetrakr_history_worker
- wetrakr_history_reconcile
- wetrakr_history_apply_queue
- wetrakr_scrobble

The focused state and worker suites include new snapshot persistence assertions.
The patch dry-run and application succeeded on a fresh reconstruction of the
baseline plus the agreed stack. `git diff --check` was clean.

No full webOS SDK build or live WeTrakr API session was run in this environment.

## Remaining
- Implement incremental activity-marker polling and watched Journal catch-up.
- Connect the pending apply queue to Stremio and Nuvio Library persistence.
- Acknowledge queue batches only after durable provider writes.
- Run full combined-stack audit and device testing.
- Planning removals and Dropped remain deferred.
