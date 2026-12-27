# WeTrakr Journal ingestion core

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

This stage adds the UI-independent parser and cursor rules used by the watched-history worker. It does not yet issue network requests or mutate the Origin library.

## API contract implemented

- `GET /sync/journal` is oldest-first and ordered by `action_at`, then `entry_id`.
- `from_date` is exclusive. A client re-reads from a few seconds before the last event timestamp and deduplicates with the `(action_at, entry_id)` tuple.
- A page with events advances the event tuple only after its events have been successfully applied. A page with no events can advance to `visible_until` and uses an empty entry ID to distinguish the visibility watermark from an event tuple.
- A watched movie or episode row represents one play and must carry a stable `play_id`. An episode also carries its parent show ID and season/episode coordinates.
- A watched show or season row is list membership, not a play, and has no `play_id`.
- Planning rows are deliberately ignored by the watched-history parser. Planning removals and Dropped remain out of scope.

## Implementation

`src/core/wetrakr_journal.c/.h`:

- Parses watched movie/episode plays separately from show/season membership changes.
- Preserves `play_id`, `watched_at`, `watched_at_unknown`, parent show identity and episode coordinates as borrowed fields; it does not duplicate JSON objects.
- Rejects malformed supported watched events so a caller cannot advance past data it failed to understand.
- Surfaces unknown watched target types as `UNSUPPORTED` rather than silently treating them as unrelated categories.
- Implements the API's deterministic ordering and overlap-deduplication tuple.
- Serializes/restores the cursor, including the empty-ID visibility-watermark form.

`wetrakr_journal_page_validate()` additionally rejects a page that is not ordered by `action_at` and `entry_id`.

## Performance properties

- No networking, metadata resolution, Origin library access or UI calls.
- Event parsing is zero-copy: returned strings and ID objects borrow from the page JSON.
- Cursor comparisons allocate no memory.
- The caller can process one page, release its JSON, and then request the next page.

## Not yet implemented

- Durable per-scope state-file I/O and atomic checkpoint commits.
- Fetching Journal pages and reading `X-Pagination-*` headers.
- Watched-history bootstrap from compact history endpoints.
- Applying play additions, date updates and removals to Origin's model.
- Outbox writes and item-level API response reconciliation.

Those are intentionally subsequent steps; this parser is not presented as a completed synchronization feature.
