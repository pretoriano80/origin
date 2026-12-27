# WeTrakr watched-history reconciliation policy core

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

## Scope

This stage adds a pure, independently tested merge-policy module. It does not
read or mutate Origin's Library, perform metadata lookups, make network calls,
or change runtime synchronization behaviour. It is the policy layer required
before wiring the persisted history model into the UI-owned Library store.

## Why the policy is conservative

Origin may already contain watched plays that have not yet been exported to
WeTrakr, while WeTrakr may contain plays already represented in Origin. A raw
sum double-counts overlap; replacing Origin's count with WeTrakr's count can
lose local-only plays. Without an exact mapping between local plays and
WeTrakr `play_id` values, the initial merge therefore uses `max(local, remote)`.

The same playback can increment both counters: Origin's scrobble can become a
WeTrakr history play while Origin also records its own watched state. Therefore
counts are never summed; the merged count is the greater of the two. A remote
count decrease is surfaced as `remote_decreased` and does not decrement the
local count or advance the baseline. That prevents a remote play removal from
erasing a possibly local-only play. Exact removal propagation requires
play-ownership/identity reconciliation and is intentionally not guessed here.

Latest watch dates are merged by parsed UTC instant, not lexical string order.
Invalid non-empty timestamps fail the merge rather than being silently
accepted. Local playback position, duration, current video, and other Library
metadata are outside this module and remain untouched.

Episode state is additive in this stage. A show-level Watched membership row is
not converted into watched episode flags; it is a separate API concept.

## API and implementation constraints

- The worker's compact history model remains the source of remote play counts
  and dates; Journal `added`, `updated`, and `removed` events continue to update
  that model.
- `needs_refresh` on model records still requires targeted history refresh
  before treating corrected/removed dates as final.
- No Planning removals or Dropped propagation is introduced.
- No main-thread Library traversal or mutation is added in this stage.

## Tests

`tests/wetrakr_history_reconcile/run.sh` covers initial overlap, avoiding double-counting when both sides record the same play,
non-destructive remote decreases, integer overflow, invalid inputs, ISO date
comparison, and episode/show semantics. The test runner includes this suite.
