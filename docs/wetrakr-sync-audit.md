# WeTrakr synchronization audit

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

**Audited Origin baseline:** `wetrakr-api-2` at `6bac428`

**API documentation bundle:** `index-BYz5MMNJ.js`, documentation build `1.0.12`, dated 2026-12-16
**Scope:** Planning additions, watched history (including unwatch/reset and rewatches), and playback progress. Planning removals and Dropped remain deferred.

## Current baseline findings

The clean baseline contains the WeTrakr device authorization/token lifecycle, playback scrobbling, and bidirectional Planning additions. It does not contain durable watched-history reconciliation or bidirectional playback-progress reconciliation.

The current Planning implementation is in `src/core/wetrakr.c`:

- `planning_sync_start()` fetches complete Planning movie/show lists and complete Playing movie/episode lists every 30 minutes, on local Library changes, and after Origin identity changes.
- Requests use full pages (`limit=100`, `page=N`) and extended media objects. Planning and Playing rows are copied into four in-memory arrays before reconciliation.
- `planning_sync_page()` duplicates every response row on the main thread in the network callback.
- `planning_import_tick()` can walk a large number of already-present or unresolved rows in one call because its loop has no per-frame work budget.
- `planning_export_start()` scans the entire Origin Library and performs watched/progress classification on the main thread.
- `planning_export_tick()` resolves metadata asynchronously, but it does not eliminate the unbounded initial Library scan.

These are concrete sources of avoidable main-thread work and memory pressure. The new sync must not reproduce them.

## Findings from the previous Phase 3 implementation

The previous reworked Phase 3 is useful as a source of tested merge logic, persistent state, account/profile scoping, metadata indexing, and worker-thread planning. It is not suitable to apply unchanged:

- It compares serialized `last_activities` JSON. The API's `journal_visible_until` moves independently of user changes, so raw JSON comparison can cause unnecessary passes.
- When an activity changes, it downloads complete watched movie/episode histories and Playing movie/episode lists instead of consuming `/sync/journal`.
- Its Playing fetch uses full extended pages, although compact rows/cursors are available.
- Its planner is moved to a worker thread, but snapshot construction and local apply still use fixed operation counts rather than an elapsed-time budget. A fixed count does not bound frame time when one operation is expensive.
- Its upload callback treats HTTP 2xx as success without validating the per-item `added`, `existing`, `notFound`, and `errored` results.
- Its watched import batches omit `allow_rewatch: false`, which the current API explicitly recommends for replay-safe imports.
- Its periodic progress strategy needs a deliberate fallback because `last_playback_at` does not move for every plain progress tick.

Keep the previous implementation's useful ideas, but replace its polling/checkpoint and upload-confirmation logic.

## Current API contract relevant to this scope

### Account and identity

`GET /account/settings` returns the authenticated user as `user.id` (the documentation's example). Persistent synchronization state must be scoped by the WeTrakr account ID and the active Origin identity. For Nuvio, the Origin identity must include the selected profile, not only the owner. An Origin account/profile switch invalidates in-flight work but must not delete another scope's durable outbox or cursor.

### Activity markers

`GET /sync/last_activities` is the cheap change detector. Missing section fields mean that activity never happened. The response includes `journal_visible_until`, which is not a user-change marker.

Relevant markers:

- Planning additions: `movies.last_tracking_planning_at`, `shows.last_tracking_planning_at`.
- Watched changes: `movies.last_tracking_watched_at`, `shows.last_tracking_watched_at`, `episodes.last_tracking_watched_at`.
- Tracking-list departures: `movies.last_tracking_removed_at`, `shows.last_tracking_removed_at`, `episodes.last_tracking_removed_at`.
- Playback sessions/position changes: `movies.last_playback_at`, `episodes.last_playback_at`.
- Show hold state: `shows.last_tracking_hold_at`; `last_tracking_paused_at` is the legacy alias.

`last_tracking_removed_at` is broad: it can represent a move between tracking lists, watched-play removal, and other departures. The Journal category/status must be inspected before applying a change. Planning removals remain ignored in this implementation scope.

A marker newer than `journal_visible_until` represents a write whose Journal entry is not visible yet. Do not advance a checkpoint past that change; retry on a later cycle.

### Journal

`GET /sync/journal?from_date=...&category=watched,planning&limit=...&page=...` returns changes oldest first, ordered by `action_at` then `entry_id`. It retains 30 days. The response includes `retention_days`, `visible_until`, and `journal`.

Each row has a stable `entry_id`. Several rows can share `action_at`; the client must deduplicate by `entry_id`. The API instructs clients to retain the newest `action_at`, re-read from a few seconds before it, and skip already-applied `entry_id` values. A `watched` row for a movie/episode represents an individual play and carries `play_id`; show/season watched-membership rows have no `play_id`.

`JOURNAL_EXPIRED` requires a fresh bootstrap of the mirrored sections. Journal rows are not playback-progress events: Playing is a separate list and is refreshed through `last_playback_at` plus a conservative fallback interval.

### Watched history and compact cursors

`GET /sync/tracking/watched/history/movies` and `/episodes` provide every play, including rewatches. With `compact=true`, rows are small and include the title IDs, `play_id`, `watched_at`, and episode coordinates/show IDs. Compact pages are walked using `X-Pagination-Next` as the `after` query parameter; do not combine `page` with `compact=true`.

The history endpoint's `from_date` does not return deleted plays. A change to `last_tracking_removed_at` and the Journal's `watched` removed rows cover that case.

Watched show/season membership is separate from individual play history. Shows can be in Watched as caught-up (all aired episodes watched while the show is still airing), depending on the user's WeTrakr setting. Journal show/season rows have no `play_id`; the corresponding show watched state must be reconciled separately from movie/episode play counts.

### Playback progress

`last_playback_at` is present on movies and episodes. It moves when a playback session starts, pauses, resumes, stops/cancels, or a player reports a new position, and when a `paused` write saves progress. Plain elapsed progress ticks do not necessarily move it.

Refresh Playing movie/episode lists when the relevant marker changes, on bootstrap/account switch, and at a conservative fallback interval. Do not poll per player tick. Prefer compact rows and resolve metadata only for genuinely unresolved IDs.

Paused progress writes use `POST /sync/tracking` with `status: "paused"`, `progress`, and optional `paused_at`. Episode progress belongs on the nested episode. Show-level hold is `status: "hold"`; it is not the same as a paused episode. Do not confuse these with scrobble start/pause/stop events.

### Writes, retries, and quotas

`POST /sync/tracking` returns per-item results. HTTP 200 is not sufficient proof of success. Validate `added`, `existing`, `notFound`, and `errored` for each queued item before completing its outbox record or advancing its checkpoint.

For watched writes, send `allow_rewatch: false` for imports/reconciliation that must not create another play. Use `allow_rewatch: true` only for a genuine new local rewatch. The API documents `Idempotency-Key`: reuse the exact key and body for retries of the same write; keys last 24 hours and are scoped by app, user, and route. A different body with the same key returns 422. 409 in-progress and 429 are not cached. The API allows at most two concurrent writes per user; serialize writes in Origin.

## Main-thread performance requirements

- Network callbacks may validate small envelopes and transfer ownership, but must not duplicate or merge thousands of JSON objects on the UI thread.
- Parse/normalize large pages on a worker or consume compact pages into a bounded staging structure.
- Keep one request in flight for the sync worker unless a specific bounded parallel read is justified; serialize writes.
- Build library indexes and run merge/planning on a worker using immutable snapshots. Do not read/mutate live Origin library structures from that worker.
- Apply local mutations on the main thread only in small slices bounded by both an operation cap and an elapsed-time budget. A fixed operation count alone is insufficient.
- Recheck account generation and library snapshot version before each apply slice. Discard stale work on account/profile switch.
- Bound page size, staging rows, pending metadata requests, sidecar size, and per-frame work. Free each network page before requesting the next when it is no longer needed.
- Debounce local progress and coalesce to the latest useful position. Persist durable checkpoints at safe boundaries, not on every playback tick.

## First implementation foundation

`src/core/wetrakr_sync_state.c/.h` provides tested, UI-independent parsing for the activity markers and Journal response envelope. It intentionally ignores `journal_visible_until` when computing activity changes, detects changed markers that are newer than Journal visibility, and computes a bounded-overlap Journal checkpoint only after a complete page walk. It accepts the legacy show hold marker alias.

`src/core/wetrakr_account_id.c/.h` extracts the authenticated WeTrakr user ID from `/account/settings`, preferring `user.id` and accepting the root `id` compatibility form. `src/core/wetrakr_sync_scope.c/.h` hashes the WeTrakr account ID together with Origin account kind and Origin account/profile identity, so separate WeTrakr users and separate Stremio/Nuvio profiles cannot share a cursor or outbox accidentally. `src/core/wetrakr_request_id.c/.h` creates a deterministic SHA-256 idempotency key for an exact account/body retry.

These are tested, UI-independent foundation modules. They do not yet perform network synchronization or mutate Origin state; those are subsequent integration stages.

## Journal ingestion core

`src/core/wetrakr_journal.c/.h` adds zero-copy parsing of watched Journal rows and the exact `(action_at, entry_id)` ordering/cursor rules. It distinguishes movie/episode plays (which require `play_id`) from show/season watched-list membership (which does not), ignores Planning entries, and surfaces malformed or future watched targets without advancing a caller's cursor. Journal page validation now rejects pages that violate the documented event ordering. See `docs/wetrakr-journal-stage.md` for the stage boundary and remaining integration work.
