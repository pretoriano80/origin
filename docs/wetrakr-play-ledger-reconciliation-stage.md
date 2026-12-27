# Exact per-play aggregate reconciliation

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

**Baseline:** `6bac428` plus patches 0001–0004

## Change

The watched-history model now recomputes a title's play count and latest known
watch date from its durable per-play ledger when a Journal event updates or
removes a play and the ledger is complete for that target.

This fixes the stale `latest_at` case where the most recent play is moved to an
earlier date or deleted. The model now finds the actual latest remaining play,
including after restart, and clears `needs_refresh` when the ledger proves the
complete remaining set.

## Safety

- A `play_id` is immutable with respect to media type and target. Both `updated`
  and `removed` events are rejected if their target conflicts with the persisted
  ledger mapping.
- Recalculation is used only when the target's ledger row count equals its
  aggregate play count. Older/incomplete state retains the conservative
  decrement/update path and can still request a targeted refresh rather than
  discarding unmapped plays.
- A single removal affects only its exact `play_id`; remaining rewatches are
  retained.
- The change updates the remote history model only. It does not yet decrement
  Origin's local movie count or clear local episode watched flags. That requires
  reliable local/remote play ownership so local-only plays cannot be erased.
- Planning removals and Dropped remain out of scope.

## Verification

- Movie play date update and latest-play removal regression tests.
- Episode rewatch removal regression test.
- Conflicting target on a removal is rejected without changing the original
  aggregate.
- Persistence round-trip followed by exact play removal.
- All ten focused WeTrakr test suites.
- AddressSanitizer and UndefinedBehaviorSanitizer on the history-model suite.
