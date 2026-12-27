# WeTrakr → Origin Library hand-off stage

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

**Baseline:** `6bac428`
**Dependencies:** `origin-wetrakr-audited-foundation.patch`, then `origin-wetrakr-planning-explicit-add-outbox.patch`
**Status:** bounded inbound apply path connected for resolvable existing movie/series entries; not yet complete watched-history parity.

## Connected path

1. `wetrakr_history_worker` owns network requests, Journal reconciliation and the durable state file.
2. `wetrakr_history_transfer` reads the persisted state on a background thread and exports at most 128 compact manifest rows per operation. The main thread never opens the history state file.
3. `wetrakr_history_manifest` exports movie aggregates and episode aggregates. Episode pages are homogeneous by parent WeTrakr show ID and inherit parent external IDs from the watched-show snapshot when the play row itself lacks them.
4. `wetrakr.c` resolves IDs through the incremental Origin identity index. `PENDING` waits for bounded index construction; missing/ambiguous identities are skipped individually and prevent the snapshot from being marked complete.
5. Series episode application uses cached metadata or `sb_meta()` asynchronously. Only one parent series is sent to the provider adapter per batch.
6. `lib_history_apply_batch()` updates existing Origin Library entries and calls `store_flush_checked()` before returning success. Stremio sends a batched datastore update; Nuvio uses its existing debounced push path.
7. A separate worker-thread operation reloads the durable state, acknowledges only a safe additive-play prefix, and persists the applied-snapshot marker atomically.

## Safety boundaries

- The provider adapter is additive today. Journal removals, `updated` plays, show membership and season membership are not acknowledged by this stage.
- If a manifest row has no external IDs, resolves ambiguously, or has no usable episode metadata, it is skipped without blocking other rows. The overall snapshot remains incomplete and its pending queue is retained.
- The queue is acknowledged only when every pending event is a supported `added` movie/episode play and every manifest row was resolved. `removed`, `updated`, show-membership and season-membership events remain pending.
- The state file is read/written only by worker threads. The main thread receives a bounded JSON page and returns acknowledgement work to a worker thread.
- Account/profile generation changes invalidate the active apply session. A partially applied batch is safe to replay because the current provider merge is monotonic.
- A durable `library_snapshot_applied` marker prevents re-exporting the full history on every 15-minute idle check. Older schema-4 files migrate with the marker unset.

## Known limitations before device testing

1. New titles not already present in the Origin Library are not created by this stage. They remain unresolved and prevent acknowledgement.
2. Watched-show and watched-season membership is not yet applied to Origin episode bitfields. Its presence prevents the snapshot from being marked complete.
3. Remote play removals and `updated` watch dates are retained in the queue; exact local/remote ownership and unwatch reconciliation still need implementation.
4. The aggregate merge uses Origin's existing movie count/latest-date model and episode watched bitfield. It does not expose every WeTrakr play date in Origin's UI.
5. Full bidirectional manual watched/unwatch outbox and cross-device paused-progress synchronization remain outstanding.
6. Full webOS SDK build and real TV/live-API validation have not been performed in this environment.

## Verification performed for this stage

- All ten focused WeTrakr test suites passed.
- Worker tests cover asynchronous bounded manifest export, show-ID inheritance, worker-owned acknowledgement, durable applied marker and idle snapshot short-circuit.
- Queue tests cover additive-only acknowledgement policy; `updated` and `removed` events are not ackable.
- Manifest tests cover unresolved movie/episode rows and one-show-per-page grouping.
- Strict syntax checks passed for changed WeTrakr modules; `stremio.c` syntax passed with a local SDL declaration stub.
- 40,000-play model test completed in approximately 1.06 seconds on the test host (not a TV benchmark).
- `git diff --check` was clean.
