# What this fork changes

This is a fork of [Origin](https://github.com/betterstremio/origin), kept on top of its releases. This page lists what is different here, and where each setting is. Everything else works as the [README](../README.md) says.

Four things to know first:

- **There are no releases and no update checks.** You build the app yourself ([Building](building.md)) and install a new version the way you installed this one. Settings > Storage and about has no update rows, and the app never asks for upstream's version.
- **The keys are yours.** Your private keys file decides which services a build has: Nuvio, WeTrakr, TMDB, Trakt.
- **Version 4.3.0 is built on upstream's 3.3.19.** [Versions](#versions) says what each one brought. The fork counts its own versions, so its number says nothing about upstream's.
- **Tested on:** an LG webOS TV. The other platforms share most of this code, but these changes have not been tried on them.

## WeTrakr
Connect a [WeTrakr](https://wetrakr.com) account and Origin keeps it in step with your library: what you play, what you watched, where you stopped, and the Planning and Dropped lists. [WeTrakr](wetrakr.md) has the whole guide.

## Nuvio
- **Sign-in with a code on self-hosted servers.** Nuvio has two such sign-ins, and self-hosted servers have a page for only one of them. A build uses the right one by the address of the approval page. See [Nuvio sign-in](nuvio-tv-login.md).
- **The TV is in your account's list of devices**, also while Stremio is the account in use.
- **The library syncs change by change.** The whole list is no longer replaced at each push. A removal that failed is sent again instead of bringing the title back, and a push that failed is tried again after 1, 2, 4 and 8 minutes, then every 15.
- **Unwatched stays unwatched.** Only the places you stopped at on this TV are sent. Another device's old ones are no longer sent back, which made Nuvio mark a finished title as watched again.
- **What you watch in Stremio's or Nuvio's own app reaches WeTrakr too**, through the account in use, with the day it was watched, and from there your other account. A play you took back at WeTrakr is not sent again. A title you save there goes to Planning. A mark you take back there, or a title you remove from My List, is taken back at WeTrakr too, a few at a time.
- **A list that came down incomplete takes nothing away.** Nuvio sends long lists in parts, and when many entries share a date a server may repeat some and leave out others. Origin sees the repeated ones, un-marks and removes nothing from that answer, and asks again after a minute, then less often.
- **How long a list can be:** up to 6,000 saved titles and about 10,800 watched marks are read. Of a longer list Origin sends no changes and takes none away, as it can't see all of it.
- **Watched episodes keep their day.** They are sent with the day WeTrakr has them watched, or the day they first aired where WeTrakr only says "unknown date", or else the day you last watched the series, instead of the time of the sync. Episodes sent before with that time are put right once. A day you add in WeTrakr later replaces the day it aired.
- **Signing out ends the TV's session only.** Your phone and the web stay signed in.
- **A saved title keeps more**: its description, genres, rating, year and the addon it was found in.
- **A TMDB key saved in Nuvio follows the profile.** It leaves when you change to a profile without one. A key you added on the TV is never touched.

## Settings
**Settings have four sections across the top,** each with a few pages:

| Section | Pages |
|---|---|
| Watching | Playback, Choosing a source, Audio, Subtitles, Picture and trailers, Debrid and buffering |
| Screens | Home, TV's home screen (webOS), Tabs and search, Appearance |
| Sync | WeTrakr, Trakt and Simkl |
| Account and system | Profile and account, Addons, Keys and services, Storage and about |

- **Headings** group the rows of a page. What is rarely needed is under **Advanced**, at the end.
- **Up** from the first page goes to the sections, Left and Right go from one to the next, and **Find a setting** is at their end.
- **Left and Right never change a value.** Right opens a row's choices, Left goes back to the pages, and OK turns a switch on or off. The accent colour and the subtitles' look are shown above their choices while you go through them.
- **The WeTrakr page** says how the sync stands: when it last ended, what still waits to be sent, and which account is in use.
- Every setting kept its value. Only its place changed, and for some the name.

## My List and Continue Watching
- **Every title is under one filter.** In progress has what you began, Watched what you finished, and Not watched the rest, with what you dismissed from Continue Watching.
- **Type filter:** All, Movies or Shows, beside the order, on In progress, Watched and Not watched.
- **No title twice.** One saved from two catalogues, under a TMDB id and an IMDb id, shows once.
- **Steady numbers.** What Origin knows about a series is kept on the device, so the numbers are right after a start. While some are still being looked up, In progress, Watched and Not watched show "…".
- **Settings > Home > Next episodes stay for:** how long a series you started stays there with its next episode. Off, 3 months, 1 year (default) or Always. The time counts from the day you last watched an episode by WeTrakr's history, on Stremio and Nuvio alike. An episode marked watched later counts as watched on that day. Where WeTrakr does not have every episode, the account's own date counts if it is later.
- **Remove from Continue Watching reaches the account.** The place where you stopped is taken out of your Stremio or Nuvio account, so the title also leaves Continue Watching in their own apps and on your other devices. Play it again and it starts from the beginning; putting it back right away brings the place back. Your watched marks stay.
  - After each sync Origin also takes out places it no longer shows: of titles you removed with an older version, of what you finished, and in Nuvio of episodes watched since.
  - A place that disappears from Nuvio, because another device removed the title, goes here too. When more than five disappear at once, none does.
  - With WeTrakr connected and both a Stremio and a Nuvio account signed in on this device, the title leaves the other account too, a few seconds later and without switching to it. Putting it back reaches it as well. If that account plays the title after you removed it, its place stays. Not while Kids mode is on.
  - Nuvio's own app may still suggest the next episode of a series you removed. It works that out from the watched marks.
- **Settings > Home > Next episodes in a row of their own** (off by default): on Home, the next episodes that are out get a row of their own under Continue Watching, one for each series, the last watched first. Continue Watching keeps the paused titles and the countdowns. The row follows Origin's own marks, so it is the same with Stremio and Nuvio, and shows series for as long as the setting above says (1 year when that is off). A series you never played on this account and only marked watched, as WeTrakr or Nuvio's own app leaves it, is in it too while it is in My List.
- **Settings > TV's home screen** (webOS): titles of yours as cards on LG's Home, where the TV shows apps' recommendations, or in a launcher that reads them, such as Glasshouse with its Recommended row on. Off by default.
  - **When a card is chosen:** its title's page opens (default), or it plays right away. That is for the cards of Continue Watching and Next episodes: one you began goes on where you stopped, with the source used before, and a next episode starts with the best source. With no source to play, Back leads to the title's page. The other cards always open the page.
  - **The rows that give cards**, each on or off: Continue Watching and Next episodes (on), For You (Top picks and the other suggestions), My List (what you saved and have not started), and up to 6 of Home's catalogue rows. Channels and videos are left out.
  - Up to 16 cards. The first 12, all that Glasshouse shows, are shared evenly among the rows: two rows give 6 each, three 4, four 3. A row with fewer titles leaves its places to the others, and no title is there twice.
  - They are Origin's own lists, so they are the same with Stremio and Nuvio. They change while Origin runs. The catalogue rows are asked for a few seconds after the start, and again every 6 hours.
  - Anyone at the TV can see them, so there are none in Kids mode, signed out, or while Origin would ask for a profile or a PIN. Off takes them away.
  - LG does not document this, and some TVs refuse it to an app. Origin then tries through the Homebrew Channel, which needs a rooted TV.
- **Settings > Tabs and search > Live TV** covers more than its tab. Off, My List has no TV Channels filter (unless you saved a channel) and Search does not offer Live TV only.

## Stremio
- **When Stremio ends the session** (after a password change, for example), Origin says so once per start. Press the red key, or use **Settings > Profile and account > Sign in**. Before, syncing just stopped without a word.
- Signing in again keeps the library on this device and then sends Stremio everything that changed meanwhile. It must be the same account; another one is refused, so two libraries never mix. **Log out** still removes the library from the device.
- **Signing in with the code** asks Stremio for a session of the device's own. Stremio's page hands over the one of the browser it was opened in, and logging out there would sign the device out too. Where Stremio gives no other, the browser's is used, as before; the debug log says which.

## Home and browsing
- **Settings > Tabs and search > Pick for me in My List** (on by default): the button that opens one of your titles at random.
- **Settings > Tabs and search > Filter panel style** adds filters by type, catalogue and genre (or year):
  - Original: as upstream (default).
  - Original + filters: a bar above the first row of the Catalogue tab.
  - Left menu + filters: a panel from the left edge on the Catalogue, Shows and Movies tabs.
- **Settings > Tabs and search > Browse filters:** Automatic, Always show or Always hide. Touch screens have no filters.
- With one catalogue picked, the focused card shows its whole description, with Play, Trailer, Library and Watched under it.
- On Home, Left on the first card stays in its row. Up goes to the top menu.

### My files
**Settings > Tabs and search > My files** (off by default, and not on phones or in Kids mode) adds a tab with the videos on a USB drive or on the device itself: folders first, then the videos, with Back going up a folder.

- A video goes on from where it was left. The list shows how much is left, and a check mark for one played to the end.
- Subtitle files beside it with the same name are found (`Film.mkv` with `Film.srt` or `Film.it.srt`; also `.ass`, `.ssa` and `.vtt`).
- Stremio, Nuvio, WeTrakr, the addons and Continue Watching are told nothing of it, and nothing is looked up online for it. The place is kept on this device only, for the last 300 files, without their names.
- **webOS:** every USB drive the TV shows to Origin, also a full one or one that can't be written to, and the TV's own storage where Origin may read it.
- **Android TV:** the tab asks for access to the files the first time. Android 11 and later has a page of its own for it ("All files access"). Without that page the usual question comes: Origin then sees the videos, but not the subtitle files beside them. If a device has neither, a computer with adb can allow it: `adb shell appops set io.github.betterstremio.origin MANAGE_EXTERNAL_STORAGE allow`.

## Watching
- **Second language**, in Settings > Audio and in Settings > Subtitles, is used when a film has nothing in the first ones. Romanian is in the short language list.
- **Settings > Subtitles > Only if needed** (off by default): no subtitles come on by themselves when the audio that plays is in your preferred audio language. Audio in the second language still gets them, and forced subtitles work as before.
- **Resuming a title after a while** asks its addon for a fresh link to the same file when the saved one is over 6 hours old. Without an answer in 10 seconds the saved link is used; if the file is gone, another source is picked.
- **A film the debrid service is still preparing** often plays a short clip in its place. Origin says so and asks for the film again after 8, 15 and 25 seconds; Back closes. If it is still a clip, the list of sources opens.
- **When something counts as watched:** past 95%, at its end, or when you go on to the next episode, wherever you are in this one. Leaving with Back before 95% keeps your place instead. WeTrakr counts from 90%: see [WeTrakr](wetrakr.md#numbers-that-differ).
- **"Link expired" clips:** when a link picked by the app plays something far shorter than the title, Origin looks for a fresh link or another source. Such a clip is never saved as your place or as watched, nor kept in the USB cache when the addon gives the file's size.
- **Dolby Vision profile 7 (Blu-ray remuxes, FEL and MEL) on webOS:** the film's own picture is played first. A TV that shows it in Dolby Vision itself, such as a rooted LG with DTS Enabler, keeps it, with the enhancement layer. On any other TV the picture is converted to profile 8.1 after 3 seconds, and from the start in the films after it; the TV is asked again after 14 days, or when Settings > Picture and trailers > Dolby Vision for Blu-ray copies is switched off and on. Sound that has to be converted (TrueHD, unless Settings > Audio > TrueHD sound is Off) still takes the picture through the converter, without the enhancement layer.
- **Dolby Vision profile 7 on Android:** played in Dolby Vision when the screen supports it, otherwise as its HDR10 base layer. A rooted Amlogic box with the `dvfel` driver puts both layers together for an HDR10 screen too. Origin then always gives the film to the Dolby Vision decoder. This also needs the separate Magisk module that connects Origin to the driver.
- **Settings > Picture and trailers > Trailer quality:** Auto starts with the MP4, which is quicker. High starts with the HLS stream, which seeks better. One that shows no picture for 12 to 25 seconds gives way to the other, as in upstream's Origin.

## Performance and storage
In **Settings > Storage and about**:

| Setting | What it does | Where |
|---|---|---|
| Persistent Cache | How much of the available storage Origin may use: Auto (10%, default), Custom (20 to 50%) or Off, which also clears it. 150 MB always stays free | webOS |
| Memory for pictures (under Advanced) | How much memory the posters may use. Automatic goes by the device's memory: 40 MB under 1.2 GB, 128 under 2, 256 under 3, 384 above. A choice is held to a sixth of the memory, and when the TV runs short the pictures go first all the same | All, where the memory is known |
| Image decoder concurrency (under Advanced) | How many pictures are decoded at once: Automatic (default), Balanced (2) or Faster. Needs a restart | All |

On webOS the app also writes less to the TV's own storage.

### The settings on a USB drive

**Settings > Storage and about > Save the settings on USB** writes the choices made in Settings, for the profile in use, to `origin-settings.json` in Origin's folder on the drive. **Restore the settings from USB** puts them back, after installing Origin again or on another TV; Origin then closes, to start with them.

- Not in the file, as anyone can read the drive: sign-ins, keys, addresses, PINs, addons, the library and playlists. Sign in first, then restore.
- Restoring makes the settings as they were: one that was never changed goes back to its usual value. The choices for other USB drives stay.
- On webOS an EXT4 drive needs the switch described [below](#debrid-and-torbox-films-read-ahead-and-kept-on-a-usb-drive-webos).

### Debrid and TorBox films: read ahead, and kept on a USB drive (webOS)
Origin loads the film ahead of the TV's own player, and goes on while the film is paused. The pause screen says how much is ready. When the connection slows down or drops, playback goes on from there.

- **In memory:** up to 128 MB, less when the TV is short of memory.
- **On a USB drive:** up to 4 GB ahead (at most half of the space below), beside the memory. Playback never waits for a slow drive: what it can't write in time is only not kept.

**Settings > Debrid and buffering** has these:

- **Keep films on the drive**, for each drive: Off (default), Temporary (gone after playback, at most 8 GB) or Persistent, which keeps the parts of a film you streamed so that a later play reads them from the drive. Turning it off clears what was kept. HLS streams are not cached.
- **Space for it:** 10 to 160 GB (20 by default) or Unlimited. When it is full, films played to their end make room first, then those not used for the longest, then the watched part of the film itself. 2 GB of the drive always stay free.
- **Delete after:** 1 to 30 days without use (7 by default), or Never.
- **Clear it now.**
- **Read ahead in memory** (off by default): the reading ahead without a USB cache.
- **Load before playing** (off by default): 10 or 30 seconds, 1 or 2 minutes of the film must be ready before it starts. The loading screen counts them, and OK starts it at once. It also starts when the memory is full, when nothing more comes for 10 seconds, or after 2 minutes. In memory a large remux fits about 10 to 15 seconds, so longer times need the USB cache. It reads ahead in memory even with the switch above off.
- **A film that runs dry** because it comes in slower than it plays is held, with the ring and a count, until 15 seconds are ready (30 when it happens again within 10 minutes, 5 when the line is fast), instead of stopping again a few seconds later. OK or Play goes on at once, Pause makes it an ordinary pause. The first time, a message says that the film comes in too slowly. This has no setting.
- **A connection that goes quiet** for 3 seconds is replaced by a new one. The debug log says how each download ended, how much it brought and how fast; `in at` is the speed of about the last 10 seconds. Origin's own reads for the film's subtitles stay within what is ready, and parts that are here already do not end a download unless they are 16 MB or more: a new connection takes seconds to come up to speed.

Films are kept in pieces of 8 MB, so any size works on any file system, FAT32 included. What an earlier version kept is removed once, as it can't be read any more. Everything is in Origin's own folder on the drive.

**Delete from TorBox after watching.** Settings > Debrid and buffering > **TorBox account** connects your own account with a code you approve on your phone. Then choose when a film or an episode you played from TorBox is deleted there once it is watched, or removed from Continue Watching: Never (default), Right after, or 1, 3 or 7 days later.

- It counts as watched when the player marks it, or when you mark it by hand. Marks that arrive from Stremio, Nuvio or WeTrakr delete nothing, nor does a title you never played in Origin while this was on.
- **Remove from Continue Watching** counts too, without marking anything as watched. For a series, everything you played of it goes, a season with episodes not watched included. Playing the title again before its time keeps it. A title that WeTrakr takes out of Continue Watching stays.
- Nothing is deleted while the player is open. Marked as not watched before its time, a title stays.
- TorBox deletes whole downloads only. A season goes once every episode in it is watched, and several films in one download once all are watched or removed.
- An addon rarely says which download a link is. Origin finds it in your account by the link's own ids or hash, the exact size of the file, its name, or, last, as the only thing added when you pressed play. That can be wrong, and a deleted download has to be added again. What can't be found is left alone.
- It is deleted also when it was in your account before you played it.

**Delete all TorBox downloads,** in the same place, empties the account at once: torrents, Usenet and web downloads, and what is waiting in line. Origin says how many there are and asks first. It also takes what you added outside Origin, and it can't be undone.

**EXT4 drives.** Some TVs can read EXT4 but do not mount such a drive for apps. On a rooted TV with the Homebrew Channel, Origin can use one: turn on Settings > Debrid and buffering > Advanced > **EXT4 drive** (off by default; the row is there only when the TV's system knows EXT4). The row says whether the drive is connected, or why not.

- **What runs as root:** `scripts/ext4-drive.sh` from the app's own folder, through the Homebrew Channel, each time Origin opens or a drive comes or goes. It mounts the drive for Origin alone, and lets it go when Origin is closed. It refuses when there is more than one EXT4 partition, or when the drive is mounted elsewhere already. It never formats a drive and touches nothing on it but Origin's folder.
- **Nothing is installed on the TV,** so an uninstall leaves nothing on it to run at start-up. The cache stays on the drive: to delete it as well, turn the switch off first and choose Delete.
- **From an earlier version** that used start-up scripts: if you had allowed them (`/var/lib/webosbrew/origin-usb-rw-enabled`), the switch is on after the update. The scripts' links, the permission file and their logs are removed the first time Origin opens. Until then the Homebrew Channel only notes at start-up that the scripts are missing.
- `[ext4]` lines in the log say what the script did.

Origin works without root in everything else.

## Logs
**Settings > Storage and about > Debug logs** (off by default) adds the detailed lines about playback, requests, memory and syncing. A `[stall]` line names what held the app up for 40 ms or longer, such as saving or one service's answer. Turn it on before you repeat a problem, then use Share logs or Logs over the network. Errors are always logged.

| Line | What it tells |
|---|---|
| `[setup]` | The version, the main choices that differ from the usual, and each setting changed |
| `[account]` | Which account and profile are in use: at start, on a switch, a sign-in or a sign-out |
| `[stremio]`, `[lib]` | What Stremio took or refused, with its reason, and how many titles are newer on each side, and the titles Stremio was sent but does not show |
| `[usb-cache]` | What the expiry check removed and kept, what was cleared, and which cached title a stream is |
| `[torbox]` | Which download a film played is and how it was found, when it is to be deleted, and why it was kept. Written also with the debug logs off |
| `[nuvio]` | What was sent to Nuvio, what it refused, and a list that came down incomplete (`rows that came down twice`) |
| `[wetrakr…]` | What WeTrakr was told and what came from it: see [WeTrakr](wetrakr.md#in-the-log) |
| `[next]` | Which series are in the Next episodes row, and why the others are not |
| `[files]` | My files: how many entries a folder has, and why a folder or a file could not be read. No names |
| `[backup]` | Settings saved on a USB drive or put back |
| `[dv]` | Whether the TV shows Dolby Vision profile 7 itself or gets the converted picture |
| `[ahead]` | Once a minute: how much of a Debrid film is ready, how fast it comes in, what came from memory, the drive or the network, and each time the player had to wait |
| `[homecards]`, `[link]` | How many cards the TV's home screen was given, from which rows, by which way and what the TV refused; whether a card picked while Origin runs can be heard; that a card or a link opened a title, or played it |
| `[resume]`, `[player]` | How old a saved link is, and when a place or a watched mark is saved; why a fresh link was asked for, and a file asked for again after a clip played in its place |
| `[pace]` | How often the TV's screen takes a frame, and the rate the app draws at: read again after a film, under one, and when the app comes back |

These lines never contain your email address, a key or a PIN.

## Versions

| Version | On upstream's | What it brought |
|---|---|---|
| 4.1.0 | 3.3.14, later 3.3.17 | WeTrakr, the Debrid/TorBox cache on USB, storage limits, second audio and subtitle languages, filters for browsing, Nuvio's sign-in with a code and its list of devices, debug logs |
| 4.1.1 | 3.3.17 | Import from WeTrakr, titles dropped there leave My List, steady numbers in My List |
| 4.1.2 | 3.3.18 | Reading ahead in memory and on the drive, Delete from TorBox, Next episodes row, cards on the TV's home screen, settings on USB, EXT4 drives as a switch, Dolby Vision profile 7 left to TVs that play it, both of Nuvio's sign-ins, signing in to Stremio again without losing the library |
| 4.1.3 | 3.3.18 | WeTrakr as a bridge between your accounts: what you watch, save, un-mark or remove in Stremio's or Nuvio's own app reaches the other one. Episodes of new series too, and nothing taken away on an incomplete list |
| 4.2.0 | 3.3.19 | All of upstream's 3.3.19. Where both had a cure for the same thing, one stayed or the two were joined: expired links, "still being prepared" clips, stalled trailers, picture memory, next episodes and Nuvio's sync. The app follows the TV's screen when it changes between 48, 50 and 60 frames a second. Settings in four sections, with WeTrakr on a page of its own |
| 4.3.0 | 3.3.19 | My files, the videos on a USB drive or on the device. Delete all TorBox downloads. Remove from Continue Watching reaches WeTrakr and both your Stremio and Nuvio accounts, and what is finished on one leaves the other. Dolby Vision profile 7 (FEL) on Android boxes with a screen without Dolby Vision. Shorter pauses while the app saves |

## For developers
- `origin-build`, the folder with the toolchains and your keys, is beside the checkout. An existing `~/origin-build` is used while there is none beside it.
- `tests/scriptsafe` fails when a script could delete a path made from an option that was left out.
- The fork's own translations are in `assets/i18n/<language>.fork.json`, so upstream's files stay as they are.
- When you bring in a new upstream version, upstream's README and privacy page still describe its own builds: the notes at the top of each point here.
