# WeTrakr watched-history bootstrap worker

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

## Scope

This stage connects the already-tested Journal parser, watched-history aggregate model and durable state to the live WeTrakr read API. It performs an initial account/profile-scoped bootstrap and persists a normalized remote history model. It deliberately does **not** mutate Origin's Library yet; metadata resolution and bounded Library application are a separate stage.

Planning additions/removals and Dropped remain outside this worker. The `category=watched` Journal filter includes individual movie/episode plays and show/season watched-membership events. Planning and Dropped rows are not requested or applied.

## API flow

All requests are sequential and use the authenticated headers `wetrakr-api-key`, `wetrakr-api-version: 1`, and `Authorization: Bearer ...`.

1. `GET /account/settings` obtains the authenticated WeTrakr user ID (`user.id`).
2. The worker hashes the WeTrakr user ID, Origin provider (`stremio`/`nuvio`) and Origin account/profile identity to select an isolated state file.
3. If no state exists, `GET /sync/last_activities` captures `journal_visible_until` as the bootstrap boundary.
4. It walks `GET /sync/tracking/watched/history/movies?compact=true&limit=5000` and the equivalent `episodes` endpoint. `X-Pagination-Next` is URL-encoded and sent as `after` on the next request. The API's cursor is not mixed with page-number pagination.
5. Each fully parsed page is applied to the aggregate model, then its cursor and model are atomically persisted before the next page is requested.
6. It catches up with `GET /sync/journal?category=watched&limit=1000&page=N&from_date=...`, starting strictly after the captured boundary. The `from_date` remains fixed across all pages in one walk. Journal entries are ordered by `action_at`, then `entry_id`; overlap on a resumed walk is filtered against the durable tuple cursor and exact play IDs.
7. The worker advances to the response's `visible_until` only after all pages up to the captured visibility boundary have been processed, releases the temporary play-ID set, and persists the READY state.

A Journal episode row names its show by WeTrakr's own number (`media_id`) alone, while the Library finds a show by its IMDb or TMDB id. When the model has neither the show nor another episode with its ids, the worker reads them (`show_ids`) from `watched/history/episodes?compact=true`, with the `from_date` of the Journal walk. Episodes that still have none, or were left that way by an older version, are looked for in the whole history at the next start of the worker. Once those have them, `library_snapshot_applied` is cleared, so that everything is laid over the Library once more. What WeTrakr has no ids for is asked for once per launch, and named in the debug log.

The API's `JOURNAL_EXPIRED` response causes one safe full bootstrap restart. This is safe because this stage has not applied any partial data to Origin's Library; a fresh compact snapshot represents current WeTrakr watched state.

## Threading and device load

- HTTP, JSON parsing, aggregate updates, state serialization and file I/O run on one background pthread.
- The UI thread only starts the worker, updates its generation guards and polls for a completed result.
- Requests are sequential; there is no parallel burst against the API.
- Compact pages are capped at 5,000 rows and 8 MiB per response; Journal pages are capped at 1,000 rows and 8 MiB.
- A bootstrap is capped at 500,000 distinct play IDs and 1,000 pages per endpoint. Exceeding a safety bound fails closed and leaves the previous durable checkpoint intact.
- Every completed page is atomically saved. A network interruption resumes from the last saved compact cursor or Journal tuple, not from page one.
- Account/profile and WeTrakr authorization generations are checked between requests and before applying/persisting a response. A stale worker cannot apply to the newly selected account/profile; its state path is also isolated by the previous scope hash.

## Persistence

State files are stored under the Origin data directory as `wetrakr.history.<scope-sha256>.json`. The existing history-state module performs bounded reads, validates the scope/schema, and writes via sibling temporary file, `fsync`, atomic rename and directory `fsync`. Corrupt or mismatched state is rejected; it is never interpreted as an empty history.

## Runtime behaviour in this stage

The worker starts after the existing Planning pass has finished, avoiding simultaneous large WeTrakr reads. It also runs after an Origin account/profile switch. A completed READY snapshot is not downloaded again; the runtime checks its scoped state at most on a later scheduled/bootstrap trigger. Incremental Journal polling and Library application are not part of this patch yet.

## Tests

`tests/wetrakr_history_worker/run.sh` links a deterministic mock transport and verifies:

- Authenticated account identity and scope derivation.
- Two-page compact movie cursor pagination and episode history retrieval.
- Journal multi-page processing with a fixed `from_date`.
- Added plays, removed plays, and show-level watched membership.
- Durable READY state and no repeated bootstrap for an already-ready scope.
- Resume after a network interruption without re-fetching completed pages or recapturing the boundary.
- `JOURNAL_EXPIRED` recovery by rebuilding both snapshots before catch-up.
- Cancellation when the active Origin account/profile generation changes.

The focused C tests use AddressSanitizer and UndefinedBehaviorSanitizer. A full webOS IPK build and live WeTrakr account test remain device-side verification steps.
