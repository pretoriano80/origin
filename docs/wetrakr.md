# WeTrakr

Origin can keep a [WeTrakr](https://wetrakr.com) account in step with your library. It works with a Stremio or a Nuvio account, and links the two: what WeTrakr knows reaches the account you use in Origin, and the other way round.

## Set up
1. Put your WeTrakr application's client ID in your private keys file and build the app ([Building](building.md)):

   ```
   WETRAKR_CLIENT_ID=...
   ```

2. On the TV, open **Settings > Sync > WeTrakr**, scan the code (or open `wetrakr.com/activate` and type it) and approve.

In a build without the ID, that row says the ID is missing, and nothing is sent to WeTrakr.

Origin holds one WeTrakr account at a time, for the whole device. Every account and profile you use in Origin syncs with it, so if several people share the TV, their titles meet in that one account. **Kids mode does not pause WeTrakr**, unlike the Trakt and Simkl [watch history](watch-history.md).

## What is kept in step

| | From Origin to WeTrakr | From WeTrakr to Origin |
|---|---|---|
| **Playing now** | Start, pause, seeking and stop. The start is told after a minute, and 90% counts as watched | |
| **Watched** | Films and episodes, when you mark or unmark them too, and what you watch in Stremio's or Nuvio's own app | The whole history, then what changes |
| **Your place** | Where you stopped | Where you stopped elsewhere. The newer place wins |
| **Planning** | Saved titles you have not begun, saved in Stremio's or Nuvio's own app too | Added to My List |
| **Dropped** | From a title's menu | The title leaves My List |

What changes here goes out shortly after. Origin asks WeTrakr for news every 15 minutes, and for the lists every 30. **Settings > Sync > WeTrakr > Sync now** does it at once, and lays the whole watched history over the library again (else once a week). What could not be sent is kept on the device and sent later. What WeTrakr refuses for good, mostly episodes it does not have, stays marked here only, and a message says so.

### Watched in another app
What you watch on your phone or computer, in Stremio's or Nuvio's own app, comes to Origin with the account in use. Origin then reads WeTrakr's history again and, about a minute later, sends what WeTrakr still does not have, with the day it was watched. Your other account gets it from WeTrakr the next time you use it in Origin. That includes a series Origin had not seen before.

- Only the account in use is read. What you watch on the other one goes out once you switch to it.
- A play you took back at WeTrakr is not sent again because an account still has the old mark. Watching the film again after that is. For an episode of a Stremio account Origin cannot tell the two apart, as Stremio keeps one day for the whole series, so it is not sent.
- A mark you take back there is taken back at WeTrakr too, and then in your other account:
  - Only the plays Origin knew of when you took the mark back count. If WeTrakr got a newer one since, the title stays watched.
  - One play is taken back, the last, as when you unmark it in Origin. A title played more than once stays watched.
  - When more than five titles are unmarked or removed at once, nothing is sent: that looks more like a list that was emptied than like your choice. WeTrakr's marks then come back to the account. Unmark them in Origin instead.
  - A series saved under two different ids is left as it is at WeTrakr.
  - With **Debug logs** on, `[wetrakr-tell]` says what was done with each title.
- What an account had as watched before Origin first synced it with WeTrakr is not sent. With **Debug logs** on, `[wetrakr-untold]` lists it, and `[wetrakr-tell]` says what was sent and what was not.

### Planning
A title you save in Origin goes to Planning. So does one you save in Stremio's or Nuvio's own app, a minute or two after it comes to Origin with the account in use. A title that is only still saved is not sent again, so what you take out of Planning at WeTrakr stays out.

To take a title out of both, remove it in Origin. Removing it in Stremio's or Nuvio's own app does the same, a minute or two after that comes to Origin. A title you already began keeps its place at WeTrakr.

If you use both a Stremio and a Nuvio account, a title you have not begun and take out of one of them also leaves the other's My List, the next time that account is in use and WeTrakr's lists were read:
- It stays if you began it on the other account, or saved it again in either.
- If more than five disappear at once in Stremio's or Nuvio's own app, none is taken out of the other account.
- If it is still in Planning a day later, it counts as planned again and stays.
- Taking a title out of Planning on WeTrakr's own site does not remove it from My List.

With **Debug logs** on, `[wetrakr-untold]` also lists what is saved here, not begun, and not in Planning, such as titles from before Origin first synced the account. To send one, remove it from My List and save it again.

WeTrakr keeps each title in one list only. A series you already began is therefore never sent to Planning, as that would take it out of Watching or Waiting. If you take back every watched mark of a series that is still saved, it is planned again.

### Dropped
Drop a title at WeTrakr and it leaves My List here, and so your Stremio or Nuvio account too. Its watched marks stay. A title that was never saved leaves Continue Watching.

A drop acts once. To bring a title back, save it again: it goes to Planning, or, if you had begun it, is taken out of Dropped.

### Titles that are not in My List
A title you watched at WeTrakr and never saved shows its watched marks everywhere in Origin, but is not added to My List. One you are in the middle of is in Continue Watching.

Finish an episode or a film on one account and it leaves Continue Watching on the other one too, and in Nuvio's own app, when Origin next syncs that account. If you have started it again since, it stays.

**Remove from Continue Watching** takes a title out of WeTrakr's Continue Watching too, within seconds. Your watched marks stay.

- If a Stremio and a Nuvio account are both signed in on this device, the other one is told too, a few seconds later and without switching to it. Putting the title back reaches it as well. Without an answer it is done when you next use that account.
- On another device with Origin, or when you take it out on WeTrakr's own site, it leaves after the next sync of the watched history.
- Titles you removed before this was added leave WeTrakr at the first sync, if you have not played them since.
- Play it again, or put it back from its menu, and it returns everywhere. Another device with a Nuvio account may wait until you play it.

To have them in My List as well, choose **Settings > Sync > WeTrakr > Import now**. Origin first says how many titles that is. It leaves out what you already have, what you removed, and what you dropped. The import goes on in the background, also after a restart. **Remove imported titles** takes them out again and keeps the watched marks.

**Settings > Sync > WeTrakr > Import automatically** (off by default) does the same after each sync, for the account in use, so that two accounts keep the same titles. Whatever you start is then saved, even if you stop after a few minutes. Taking the imported titles out again turns it off.

The import stops before a Nuvio list is too long to be read whole, at 6,000 titles.

## In a title's menu
Hold OK on a film or a series:

- **Drop on WeTrakr**
- **Move back to Planning**, for a dropped title
- **Remove from WeTrakr**, for one in Planning or Dropped

## Disconnect
**Settings > Sync > WeTrakr > Disconnect WeTrakr** removes the sign-in from the device and asks WeTrakr to end it. Your library stays as it is.

## Numbers that differ
- **WeTrakr shows fewer than In progress:** its Next to Watch lists have only series with an episode that is out. In progress also has films, and series you are part of the way through.
- **An episode is watched at WeTrakr and not yet here:** WeTrakr counts from 90%, Origin from 95% or when you go on to the next episode. Leave between the two and the mark comes back from WeTrakr with the next check, within about 15 minutes while Origin is open. Until then, Continue Watching can offer the last minutes of it.
- **A series has more episodes on one side:** the two number some series differently, for example a finale in one part or in two. WeTrakr can't take an episode it does not have, so that one stays marked here only.
- **My List shows "…":** Origin is still looking up some series. It changes to the number once it has them all.

If a title stays wrong, turn on **Settings > Storage and about > Debug logs**, choose Sync now, and look at the log.

### In the log

With **Debug logs** on:

| Line | What it tells |
|---|---|
| `[wetrakr]` | What you play, as it was told to WeTrakr, and what WeTrakr answered |
| `[wetrakr-sync]`, `[wetrakr-tracking]` | Planning, Dropped and the titles you are in the middle of: what was read, added and taken out |
| `[wetrakr-progress]` | Places taken over from WeTrakr, and sent to it |
| `[wetrakr-history]` | The watched history: what was read and laid over the library. `gave no id to find it by` names a series WeTrakr has under no id that Origin knows, so its episodes can't be marked here |
| `[wetrakr-outbox]` | Changes that wait to be sent, and those WeTrakr took or refused |
| `[wetrakr-tell]` | What was sent, or taken back, because of another app |
| `[wetrakr-untold]` | What this account has and WeTrakr does not |
| `[wetrakr-lists]` | After you switch account, once that one has synced: the titles that only one of the two accounts has saved or begun, and why |
| `[wetrakr-import]` | What the import added |
| `[lib]` | Each series in In progress, with the reason it is there |

## For developers
`src/core/wetrakr.c` has the account, the requests and the timing; `src/core/wetrakr_lib.c` the library's side; `src/screens/playerwt.h` the player's. `wetrakr_history_*.c` read and keep the watched history, and `wetrakr_outbox*.c` what waits to be sent. The tests are `tests/wetrakr_*`.

The files `docs/wetrakr-*-stage.md`, `wetrakr-sync-audit.md` and `origin-wetrakr-activity-snapshot-state-notes.md` are notes from while this was being built. Each describes the code as it was at that step.
