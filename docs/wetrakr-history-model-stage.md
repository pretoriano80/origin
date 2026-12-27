# WeTrakr watched-history model stage

> A note from one step of the work, kept as it was written. How it works now: [WeTrakr](wetrakr.md).

**Base:** `6bac428` plus the committed synchronization foundation/scrobble correction and the applied Journal core patch.

This stage adds the compact, indexed model that will be populated by the first watched-history bootstrap and then updated by Journal events. It does not yet issue network requests or mutate Origin's Library.

## Model

The model stores one summary per WeTrakr movie or episode identity:

- Movie key: WeTrakr movie ID.
- Episode key: WeTrakr show ID + season number + episode number.
- `play_count`: number of individual plays, including rewatches.
- `latest_at` / `latest_unknown`: latest known watch date without treating WeTrakr's placeholder date as a real date.
- `needs_refresh`: a targeted history refresh is required when a date update/removal may have changed the latest play.
- External IDs and titles are retained for later Origin identity resolution.

Show and season watched-list membership is stored separately from individual plays. Removing a show/season membership does not erase its individual episode play summaries.

## Bootstrap and Journal catch-up

Compact history pages are processed one at a time. A temporary exact `play_id` set is used during bootstrap and Journal catch-up:

- A Journal `added` play already present in the bootstrap is ignored.
- An `updated` play already in the bootstrap changes its date without incrementing its count.
- An `updated` play not in the snapshot is treated as a newly observed play.
- A `removed` play is applied only if it was in the snapshot or was added during catch-up.
- The exact play-ID set is temporary and can be released after the catch-up reaches the Journal visibility boundary.

After bootstrap, the persisted Journal cursor and Origin library/model state must be committed together so a crash cannot increment a play twice.

## Performance properties

- Per-title lookups use open-addressed hash indexes rather than repeated linear scans through cJSON objects.
- The temporary play-ID set is also hash-indexed and exact (string comparison after hash collision).
- The persistent model stores title/episode summaries, not every full history row.
- The model owns its JSON tree; `from_json` validates once and builds the indexes, while `to_json` returns an owned snapshot.
- The caller can process bounded chunks of compact history or Journal rows and release each network page before requesting the next.

## Tests

`tests/wetrakr_history_model/run.sh` covers movie rewatches, episode coordinates, bootstrap/Journal overlap, date edits, individual play removals, separate show/season membership, JSON round-trip/index rebuild and index growth beyond its initial capacity.

This stage is data-model infrastructure only. It does not claim that watched-history synchronization is active in the app yet.
