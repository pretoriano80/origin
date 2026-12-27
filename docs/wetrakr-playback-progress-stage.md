# WeTrakr playback-progress synchronization

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

This stage adds bidirectional resume-position synchronization on top of patches 0001–0008.

## Inbound Playing positions

- The existing paginated `/sync/tracking/playing/{movies,episodes}` fetch is reused.
- `/sync/last_activities` playback markers now signal the main thread to run a Playing-only refresh. The existing 30-minute full Planning/Playing pass remains the fallback because ordinary playback ticks do not always move `last_playback_at`.
- Playing-only refreshes fetch only the two Playing lists; they do not refetch Planning lists.
- Movie and episode rows are normalized by `wetrakr_progress.c` using `progress_percent`, `runtime_seconds`, `tracked_at`, and episode `season_number`/`number`.
- Episode rows resolve through their parent show's external IDs. Missing metadata is fetched asynchronously; the resolver is allowed to rebuild after metadata-version changes.
- Only existing, unambiguous Origin Library entries are updated. The implementation does not add a title to My List solely because it has a remote resume position.
- If the local player is open and not paused, inbound progress application is deferred. For each Origin series, the newest remote episode session wins because Origin stores one resume position per series; other sessions remain untouched on WeTrakr.
- Local state is changed only when the remote `tracked_at` is more than one second newer than the local `lastWatched` timestamp.
- Provider persistence is batched (maximum 16 entries, maximum one series record per batch), flushed locally before Stremio datastore push or Nuvio's debounced sync is requested.

## Outbound paused positions

- A forced local progress save (pause, close or end) schedules a debounced Playing-only refresh.
- The current saved Library state is the durable source of truth; no duplicate event queue is needed for progress ticks. Failed writes are reconstructed on the next pass by comparing local `lastWatched` with the remote Playing entry.
- The upload scans the Library in slices of 32 entries per main-loop tick and warms at most four missing metadata entries per pass.
- It uploads only valid, incomplete resume positions (duration at least 60 seconds, progress below 96%), with valid cached external IDs.
- Movies use `{ids,status:"paused",progress,paused_at}`. Episodes use the documented nested show → seasons → episodes form; the episode has `status:"paused"`, while the parent show has `status:"watching"`.
- A matching remote session that is still `playing` blocks a local paused write. A newer/equal remote timestamp also wins.
- Upload batches contain at most 64 titles. API 429 responses honor numeric `Retry-After`; 401 invokes the existing token-refresh flow.
- Paused progress writes are sent directly to POST /sync/tracking without an `Idempotency-Key` header. The WeTrakr API reference does document `Idempotency-Key` for write requests; repeated paused updates with the same `paused_at` are coalesced by the API as "Already added!" and results are reconciled by the next Playing-list fetch. If duplicate protection becomes necessary, an `Idempotency-Key` derived from the active account scope and exact serialized payload can be added here, matching the pattern used by the watched-state outbox (see Retries and idempotency).

## Performance boundaries

- Existing Planning/Playing network fetch and pagination are reused; a playback-marker change triggers a Playing-only pass instead of refetching Planning.
- No network calls are made from the rendering thread by the progress model or provider apply function.
- Main-thread manifest/progress work is bounded to eight remote rows or 32 Library entries per tick.
- Provider apply batches are limited to 16 entries and one series to limit full Stremio item copies; Nuvio avoids those copies.

## Verification

- `tests/wetrakr_progress/run.sh` covers movie/episode normalization, timestamps, completed/invalid positions, and paused request payload shape.
- `tests/wetrakr_history_worker/run.sh` covers playback-marker-only refresh signaling without Journal requests.
- All 13 focused WeTrakr suites pass normally and under ASan/UBSan.
- `wetrakr.c`, `stremio.c`, `wetrakr_history_worker.c`, and `wetrakr_progress.c` pass syntax-only compilation with local SDL declarations.
- A full desktop/webOS build and live API/TV test have not been run in this environment; the desktop build stops because `sdl2-config` is unavailable.

## Remaining scope

This stage synchronizes resume positions, not live playback sessions or scrobble lifecycle. The existing scrobble implementation remains authoritative for start/pause/stop events. Planning removals and Dropped remain deferred.
