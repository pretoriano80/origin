<p align="center"><img src="docs/banner.png" width="640" alt="Origin"></p>

<p align="center">A fast, native app for your Stremio and Nuvio accounts and addons, written in C.<br>For LG webOS TVs, Android TV, Google TV, Fire TV, Android phones (beta), Windows, Macs (beta) and Samsung TVs (preview).</p>

<p align="center"><a href="https://github.com/betterstremio/origin/releases/latest"><b>Download</b></a> · <a href="https://betterstremio.github.io/">Website</a> · <a href="https://github.com/betterstremio/origin/releases">What's new</a> · <a href="https://github.com/betterstremio/origin/issues">Issues</a> · <a href="docs/code-signing-policy.md">Code signing policy</a> · <a href="docs/privacy.md">Privacy</a></p>

![Home, with the top bar, a billboard and Continue Watching](docs/shots/home.jpg)

> **This is a fork.** It adds WeTrakr, self-hosted Nuvio servers, filters and more, and has no releases of its own: the downloads and updates below are upstream's. See [What this fork changes](docs/fork.md).

You bring your own Stremio or Nuvio account and your own addons. The app ships empty, hosts and indexes nothing, and plays only the stream links your addons return.

<sub>Stremio™ and Nuvio are the names of their owners. This project is independent and unofficial, and is not affiliated with, endorsed by or sponsored by Stremio or Nuvio. The names only describe compatibility.</sub>

## Speed comes first
Speed is the reason Origin exists. It draws every screen itself, in C, with no browser engine inside.

- The LG package is about 7 MB.
- On an LG C1, Home's first row of pictures is ready about half a second after Home opens.
- Posters stay compressed in memory. On the same TV, peak memory in our poster test fell from about 300 MB to about 150 MB in 3.0.0.
- Rows fetch their titles only as you get near them.

## Screens
<table>
<tr>
<td width="50%"><img src="docs/shots/shows.jpg" alt="The Shows tab"><br><sub>Shows: a billboard, then rows picked for you</sub></td>
<td width="50%"><img src="docs/shots/anime.jpg" alt="The Anime tab"><br><sub>Anime, with rows from AniList</sub></td>
</tr>
<tr>
<td><img src="docs/shots/card.jpg" alt="A card opened wide on Home"><br><sub>Rest on a card and it opens wide</sub></td>
<td><img src="docs/shots/profile-menu.jpg" alt="The profile menu open over Home"><br><sub>Switch profiles from your picture</sub></td>
</tr>
<tr>
<td><img src="docs/shots/details.jpg" alt="A film's details page"><br><sub>Details, cast and reviews</sub></td>
<td><img src="docs/shots/profiles.jpg" alt="Who's watching, with a PIN on one profile"><br><sub>Nuvio profiles, with PIN locks</sub></td>
</tr>
</table>

<a href="docs/brag.mp4"><img src="docs/brag.jpg" width="360" alt="The launch video from version 2.0.0"></a><br>
<sub>▶ <a href="docs/brag.mp4">The launch video from version 2.0.0</a>, when the app was called Better Stremio (78 s)</sub>

## Download
Get the file for your device from [the latest release](https://github.com/betterstremio/origin/releases/latest). Every name starts with `io.github.betterstremio.origin_<version>`.

| Device | File | Needs |
|---|---|---|
| LG TV | `_arm.ipk`, or install from the Homebrew Channel | webOS 3 or later |
| Android TV, Google TV, most TV boxes | `_android-arm64.apk` | Android 7.0 or later |
| Fire TV sticks, older boxes | `_android-armv7.apk` | Android 7.0 or later |
| Android phones and tablets (beta) | `_android-phone-beta.apk` | Android 7.0 or later |
| Windows PC | `_windows_setup.exe`, or `_windows_portable.zip` | Windows 10 or 11, 64-bit |
| Mac with Apple Silicon (beta) | `_macos-arm64.dmg` | M1 or newer, macOS 11 or later |
| Mac with an Intel chip (beta) | `_macos-intel.dmg` | macOS 11 or later |
| iPhone and iPad (sideloaded) | `_ios.ipa` | iOS 15 or later; sign it with AltStore, SideStore or Sideloadly |
| Apple TV (sideloaded) | `_tvos.ipa` | tvOS 15 or later; sign it with your own Apple ID (Xcode's Devices window or a sideloading tool that does tvOS) |
| Samsung TV (preview, not yet run on a Samsung TV) | `_tizen-beta.tpk` | Tizen 4 or later |

`_android.apk` holds both Android CPU types and works on any of them.

**Code signing policy:** Origin has applied for free Windows code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org). The Windows files are not signed yet. See the [code signing policy](docs/code-signing-policy.md).

<details>
<summary><b>LG webOS</b></summary>

With [Homebrew Channel](https://github.com/webosbrew/webos-homebrew-channel) on the TV, add this repository in its Settings:

```
https://betterstremio.github.io/webos/apps.json
```

Origin then shows up in the Homebrew Channel's app list and installs from there, with no computer needed. New versions show up there too. Or install the `.ipk` on a TV in Developer Mode. See [Compatibility](docs/compatibility.md).

Root is optional: Origin works without it. Only an EXT4 USB drive needs it, once you [turn that on](docs/fork.md) in Settings > Debrid and buffering.
</details>

<details>
<summary><b>Android TV, Google TV, Fire TV and TV boxes (Nokia, Nvidia SHIELD and others)</b></summary>

**1. Pick the file.** All of them are on [the latest release](https://github.com/betterstremio/origin/releases/latest), and all need Android 7.0 or later.

| Your device | Take |
|---|---|
| Fire TV Stick | `_android-armv7.apk`. Most Fire TV Sticks run a 32-bit system, even where the chip is 64-bit |
| Nvidia SHIELD TV Pro, and Android TV or Google TV boxes and TVs with a 64-bit system | `_android-arm64.apk` |
| Nvidia SHIELD TV (2019, the tube, not the Pro) | `_android.apk`. This model is often reported to run a 32-bit system, so the arm64 file may not install. The row below covers it |
| Nokia and other TV boxes, or you do not know, or the one above will not install | `_android.apk`. It holds both and works on any of them, but is bigger |

Fire TV needs Fire OS 6 or later (Android 7.1 and up). Look under Settings > My Fire TV > About. Fire OS 5 is Android 5.1, which is too old. Fire TV devices that run Vega OS instead of Fire OS (first the Fire TV Stick 4K Select, 2025) are reported not to install Android apps at all, so none of these files would work there. That is reported, not tried by us. Once Origin is installed it checks for new versions itself and fetches the file for its own CPU type, so you choose only the first time.

**2. Allow installs from outside the store.**
- Fire TV: Settings > My Fire TV > Developer options. If "Developer options" is missing, open About and select the device name 7 times. Then turn on Install unknown apps for the app you install with (Downloader or your file manager). If that app is not in the list yet, install it first (step 3) and come back, because on a fresh Fire TV the list shows only apps that are already installed. Older Fire OS has one switch called Apps from Unknown Sources instead.
- Android TV and Google TV: nothing to do first. Android asks the first time you open an APK, and sends you to a settings page where you allow that one app (Downloader, your file manager or your browser).

**3. Install it, by one of these ways.**

*Downloader (no computer).* Install [Downloader](https://www.aftvnews.com/downloader/) (by AFTVnews) from the Amazon Appstore or Google Play. Open it, type this address in the URL box and press Go:

```
https://github.com/betterstremio/origin/releases/latest
```

Scroll to Assets, pick the file from step 1, and when the download ends choose Install. Downloader can also take a direct link, which has the version in it (use the file name from step 1, not always the arm64 one): `https://github.com/betterstremio/origin/releases/download/v<version>/io.github.betterstremio.origin_<version>_android-arm64.apk`. Downloader asks to delete the APK afterwards: say yes, it is not needed any more.

*USB stick (a "pen").* Yes, this works. On a computer, download the file from step 1 and copy it to a USB stick (FAT32 first: not every Fire TV mounts exFAT) and plug it into the TV or box. Install a file manager on it from the store (Fire TV: the Amazon Appstore; Android TV: Google Play), open the stick, select the APK and choose Install. A Fire TV Stick has no USB port for a stick, so it needs an OTG adapter that also takes power. A TV box with a USB port needs nothing.

*ADB over the network (from a computer).* Turn on debugging on the TV: on Fire TV, Developer options > ADB debugging; on Android TV, select Build in Settings > Device Preferences > About 7 times, then in Developer options turn on USB debugging (or Network debugging where there is one). Find the TV's address (Fire TV: Settings > My Fire TV > About > Network; Android TV: Settings > Network). With [adb](https://developer.android.com/tools/releases/platform-tools) on the computer:

```
adb connect 192.168.1.50:5555
adb install -r path/to/the-file-from-step-1.apk
```

Replace the address with the TV's, and `path/to/the-file-from-step-1.apk` with the file you downloaded in step 1 (for a Fire TV Stick, the `_android-armv7.apk`). Approve the "Allow USB debugging?" prompt on the TV the first time. The 5555 port is for older Android TV and for Fire TV. On Google TV with Android 11 or later, Wireless debugging uses other ports: on the TV open Developer options > Wireless debugging > Pair device with pairing code, run `adb pair <ip:pairing-port>` with the address and pairing code shown there, then `adb connect` to the IP and port shown on the main Wireless debugging screen (not 5555).

**4.** Open Origin, choose Stremio or Nuvio at the top, and sign in by scanning the code with your phone, or with your email.

If it will not install, or opens and closes at once, say which device and Fire OS or Android version you have in [Issues](https://github.com/betterstremio/origin/issues). Origin is not yet tested on a real TV box or Fire TV stick (see Tested on below), so that report helps.
</details>

<details>
<summary><b>Android phones and tablets (beta)</b></summary>

Download the phone-beta APK on the phone and open it. Android asks once to allow installs from your browser or file manager. Sign in with your browser on the same phone, or with your email.

It is the same app as the TV one, with its own touch screens: rows you swipe, a card with a preview when you hold a title, title pages with the cast and similar titles, and films that play sideways. Reviews are not there yet.

Movies and episodes can be saved to watch offline: tap the download icon beside a source, or Download season on a series. They are in My List > Downloads. Only direct links can be saved, not torrents, Usenet or live channels.

On phones and tablets, 3.3.10 and 3.3.11 close as soon as they start, so they cannot update themselves. If you have one of them, install 3.3.12 or later by hand.

<img src="docs/shots/phone.jpg" width="240" alt="Home on a phone">
</details>

<details>
<summary><b>Windows</b></summary>

1. Run the setup. It installs for your user only, without an administrator prompt, to `%LOCALAPPDATA%\Programs\Origin`, and adds Origin to the Start menu. Or extract the portable zip anywhere and run `Origin.exe`.
2. The files are not code-signed yet (see the [code signing policy](docs/code-signing-policy.md)), so SmartScreen may say the publisher is unknown. Choose More info, then Run anyway. To check the setup, compare its SHA-256 with the `.sha256` file next to it in the release. For the portable zip, compare it with the SHA-256 that GitHub shows for the file in the release.
3. The setup and the portable zip are scanned with Microsoft Defender before they are published. If Defender still stops it on your PC, please say so in [Issues](https://github.com/betterstremio/origin/issues).

Settings and sign-in are kept in `%LOCALAPPDATA%\io.github.betterstremio.origin`. Uninstalling asks whether to remove them too, and keeps them unless you say so; a silent uninstall keeps them.
</details>

<details>
<summary><b>Mac (beta)</b></summary>

1. Open the DMG and drag Origin to Applications. Macs with Apple Silicon (M1 and newer) use `_macos-arm64.dmg`, Macs with an Intel chip `_macos-intel.dmg` (Apple menu > About This Mac says which).
2. The app is not signed with an Apple Developer ID. Before you open it the first time, open Terminal and run `xattr -dr com.apple.quarantine /Applications/Origin.app`. Without this, macOS may refuse to open it, and on macOS 26 even Open Anyway in System Settings can leave Origin bouncing in the Dock with no window. If that already happened, quit it first (Option-Command-Esc, Force Quit), then run the command. To check a download, compare its SHA-256 with the `.sha256` file next to it in the release.
3. The keyboard stands in for the remote: arrows, Return and Escape, Space to play and pause. Command-F searches, Command-1 to 9 open the tabs, Control-Command-F or F11 is fullscreen, and Command-Q quits. The Playback menu and the Dock icon have the film's controls too. Over a film, P (or the button in its corner) is the mini player: a small window that stays over the other apps.

Settings and sign-in are kept in `~/Library/Application Support/io.github.betterstremio.origin`.
</details>

<details>
<summary><b>Samsung TVs (preview)</b></summary>

A first Samsung build, not yet run on a Samsung TV. You install it with Apps2Samsung on a TV in Developer Mode, and install updates the same way. It builds on Stremio Origin's Samsung port, which so far works best on TVs from about 2018 to 2020. See the [Samsung guide](docs/tizen.md).
</details>

**Updates** (official releases; this fork does not look for updates): Settings > Storage and about shows a new version when there is one. On Android, Windows and Mac the app downloads it and checks its SHA-256 before installing; on LG it has the Homebrew Channel do that. On Windows and on a Mac it closes, installs the new version and opens again. The portable Windows copy opens the release page instead: get the new portable zip there. On a Mac, Origin replaces itself where it is, so it must sit in a folder you can write to, such as Applications; the download does not go through the browser, so there is nothing to run again from step 2. If Origin runs from the DMG or from a folder it cannot change, it opens the new DMG in your browser instead and says why: drag Origin to Applications as the first time. On an iPhone or iPad, an app cannot install itself: Origin hands the new IPA to AltStore or SideStore if one of them is installed, and opens it in your browser if not. On an Apple TV, Origin only says a new version is out: install the new IPA the way you installed the old one.

## Coming from 2.x or from Stremio Origin
From 3.0.0 the app id is `io.github.betterstremio.origin`. Origin and Stremio Origin no longer replace each other, so both can be installed on one TV.

- **Updating from 2.1.12:** the update installs the new app and opens it. On its first start it copies your sign-in, profiles and settings from the old Origin, then removes the old app and its torrent folder. Android asks you once to confirm the removal.
- **webOS on 2.1.11 or older:** the update installs 3.0.0 beside the old app. Open the new one once and it imports your data the same way.
- **Android and Windows on 2.1.11 or older:** the app updates to 2.1.12 first, then to 3.0.0. If you install 3.0.0 by hand on Android instead, sign in again.
- **Windows portable:** the old `Origin.exe` stays where it was. Delete it once 3.0.0 runs.
- Origin only imports from its own older versions. It never reads or changes Stremio Origin's data.

## What it does
**Tabs:** Search, Home, Shows, Movies, Anime, Catalogue, Live TV, Videos and My List across the top, with your profile picture on the left. Settings > Tabs and search turns Shows, Movies, Anime, Catalogue, Live TV and Videos on or off. Anime and Live TV start off, and Live TV shows only when an addon has a live catalogue or you have added a playlist: Settings > Keys and services takes an M3U link, or an Xtream Codes login (server, username and password), from your phone or the keyboard, up to three playlists, with their categories as rows. Phones show them as chips under the top bar, tablets in the dock.

**Videos** shows only when an addon brings YouTube videos or channels, such as YouTubio or Stremio's own YouTube addon. The addon's lists are the chips at the top (its own orders or subjects under them), videos are wide cards with their channel, date and length when the addon gives them, and channels are round. OK or a tap plays a video; a channel opens its page, newest first. Hold for the rest. The search button looks among the videos and channels only. Origin plays what the addon answers with. YouTube gives other apps nothing to play for most videos known only by their YouTube id: those open in the YouTube app or the browser, and a TV with neither shows a code to open them on a phone. Nothing of it is sent to Trakt, SIMKL or AniList.

**Settings > Keys and services > Organize channels** opens the editor for a loaded playlist. Pick a category and a channel to open it, move it, add it to Favorites, hide it, assign a number or enter a custom category name. Use the same name on different playlists to combine their channels when viewing all sources. Each channel can belong to one custom category alongside its original category and Favorites. Search by name or assigned number within a playlist, including hidden channels. To restore a hidden category, select it in the editor and choose Show category. Pick Reorder categories to change row order. For either kind of move, choose the new position and confirm. New channels follow the saved order.

For a programme guide, choose Add XMLTV guide and enter a plain XMLTV URL. On the built-in TV keyboard, the ?123 key shows the symbols a link needs (/ ? = & % and more). The guide matches XMLTV channel IDs to M3U `tvg-id` values. Open a channel's Programme guide for start times in local time over the next day. The reader takes up to 16 MiB of XML with programme titles and full start and stop times, including numeric UTC offsets; of a larger guide it reads the first 16 MiB, so channels listed after that have no guide. A playlist is read up to 16 MiB and 20,000 channels; of a larger one (an Xtream list with films and series, for example) the first channels are kept, and its row in Settings says so. Clear the link to disconnect it.

On a TV or a computer the Live TV tab shows the channels as square cards with their logo, what is on now and how far it is. The top of the page follows the focused channel: its category and source, what is on with its times, and what comes next. Under it, a line of categories: All has a row for each category, with your favourites first, and a category (or Favorites) shows its channels as a grid. Programme guide, at the end of that line, opens a guide of the channels in view over the next two and a half hours: Left and Right move between shows, Up and Down between channels, OK plays the channel and Back returns to the cards.

OK on a channel plays it at once. Hold OK for its menu: Details opens the channel's page, with Watch live, its favourite button, its programmes for the next day and the other channels of its category. Settings > Tabs and search > Opening a Live TV channel makes OK open that page instead (Watch live is already focused there, so OK twice plays). Channel + and - go to the next and the previous channel, while one plays too. What is on comes from the playlist's XMLTV guide, or from an addon's channel details when they list its programmes. Phones keep their rows.

Lock playlist with PIN protects the whole playlist on this device. Choose a 4–8 digit PIN and confirm it. Unlock playlist in Keys restores access until you choose Lock again or restart Origin. Hidden channels remain accessible from the editor. Use the playlist lock for parental control.


**For You:** up to 36 rows made from what you watch (20 on devices with little memory): Because you watched, Top picks, your languages and genres, More with an actor, New on a service, and rows by mood. Shows and Movies get their own: Watch again, Binge-worthy and more. There is a rotating billboard, and Top 10 movies and series in your region. Continue Watching has no limit. Recommendations follow up to 8 languages you choose, and leave out films you have watched and series you have started. Settings > Home > Big picture at the top fills the top of Home with a catalogue you pick, and Settings > Home > Rows and their order shows or hides each addon catalogue and puts one first, unless your Nuvio account already sets their order.

**Previews:** rest on a card and a short clip or trailer from IMDb plays inside it, with sound. These ask your stream addons for nothing. Previews can also play the title itself, or be turned off. [How previews work](docs/previews.md).

**Watching:** the best stream for your device and connection in one press. Episodes, sources, subtitles and audio, skip intro and recap, a next-episode card, styled subtitles and subtitle sync, HDR and Dolby Vision where your screen supports them, and P2P with a buffer sized to your device. Next source switches to the next best stream and keeps your place, a series remembers the audio and subtitles you picked, and Shuffle episodes plays a series in random order. On a remote that has them, Channel + and − change episodes, yellow opens Subtitles and blue opens Audio.

**Your choice of streams:** Settings > Audio and Settings > Subtitles set your languages. Settings > Choosing a source sets the highest resolution for autoplay and the source qualities it prefers. It can also hide sources in other languages; sources that name no language, and those marked MULTI or dual audio, stay. The same page decides what starts by itself and how streams are ranked.

**Watch Together:** watch a film or an episode in step with friends on Nuvio. Play, pause and seeking are shared, unless the host keeps the controls, and the party waits a short while for someone whose stream is loading. Turn it on in Settings > Profile and account. To host, choose Watch Together > Start a party in the player and share the six-character code. To join, choose Settings > Profile and account > Join party and enter the code or an invite link. Everyone needs a Nuvio account and their own source for the title. It is new in 3.3.11 and not yet tried on every device or with every Nuvio app, so [reports](https://github.com/betterstremio/origin/issues) help.

**Collections:** make your own from a title's menu, or import them from your phone. They are rows in the Catalogue tab, and Settings > Home can put them on Home too.

**Settings > Playback > Seek previews** is off by default on every platform that has it (webOS, Android, Windows, Mac, iPhone, iPad and Apple TV). Turn it on to see a nearby frame when you pause over a position on the bar, drag the slider or queue a jump with the remote. Leave Instant seeking off for remote previews. A jump waits up to 2.5 seconds more for its picture; OK jumps at once. Supported HTTP files include indexed MKV and MP4 with H.264 or HEVC. Previews use extra data and memory: a device short of memory shows the time alone, and the shared log says why. Live TV, torrents, HLS and converted streams keep the time display alone.

Settings > Playback > Instant seeking applies each seek-button press immediately, retaining the usual acceleration for rapid repeated taps. The seek tag shows the cumulative jump for the current tap sequence, without counting playback progress. It requests a precise position where supported, so short jumps do not snap back to an earlier keyframe; decoding and buffering can still take time. Progress-bar clicks and drag releases keep their existing seek behavior; seek keys are ignored while the bar is held. On webOS, rapid instant presses are coalesced with at least 350 ms between sends to protect the playback pipeline. The setting is off by default, so consecutive presses normally add up before seeking.

Settings > Playback > Hold Play/Pause for 2x enables temporary 2x playback while holding Play/Pause (Space on Windows) for 450 ms. Release restores the previous speed; a short tap still toggles play/pause. A top-centre notice in the app's notification style slides down during the boost, showing 2x followed by fast-forward arrows, and slides back up on release. Holds do not start paused videos, and interrupted input restores the speed without toggling playback. The setting is off by default and appears on platforms with playback-speed support.

**Accounts and profiles:** sign in to Stremio or Nuvio with a QR code or your email, or keep both signed in and switch under Settings > Profile and account. Each keeps its own library, addons and sign-in on the device. Nuvio profiles have their own library and rows, with PIN locks, and either their own addons or the first profile's. You can add one from the picker, up to Nuvio's limit of 6; it starts with the first profile's addons. A Stremio account has none of its own, so Settings > Profile and account > Add a profile makes them on this device (up to 6, with an optional PIN, a name and a colour each): each keeps its own list, watch progress and remembered streams, shares the account's addons, and only the first one syncs with Stremio.

**Everywhere:** made for a remote: the arrows, OK and Back get you everywhere. 12 language choices, including Brazilian Portuguese and Arabic (right to left).

**Per platform:** webOS: DTS converted on the TV, an optional USB drive for P2P, and casting from your phone. Android: Dolby, DTS and TrueHD sound decoded by the app when the device cannot, or passed to a receiver that takes them, the system's media controls for headphones and Bluetooth remotes, Picture in Picture on a phone or tablet, and on a TV an optional switch to the film's frame rate. Windows: mouse and keyboard (type on Home to search, F11 for fullscreen), a gamepad, a layout that fits the window, DTS and TrueHD played by the app itself, and 5.1 or 7.1 folded down to stereo for headphones without clipping. Mac (beta): the same as Windows, with the Command key where Windows has Ctrl, and hardware decoding with VideoToolbox. Apple TV: the TV can follow the film's frame rate (tvOS 17 or later, with Match Content on in the Apple TV's settings). iPhone, iPad and Apple TV: game controllers, and on an iPhone or iPad an AirPlay button for the sound and optional sound in the background. These packages have no P2P engine yet, but can use a Stremio streaming server on your local network.

## Set up For You
Recommendations need your own free [TMDB](https://www.themoviedb.org/settings/api) API key. If you sign in with Nuvio and saved a TMDB key there, Origin can use it. Otherwise add it under Settings > Home > TMDB key: on a TV from your phone, on Windows by copying the key and choosing Paste key on the card that opens. Trakt is optional and adds ratings and reviews, with your own client id. No TMDB or Trakt key is built into the official app. A build of this fork has the ones in its private keys file: with a TMDB key there, nothing has to be added and the TMDB key row is not shown.

## Tested on
| Platform | Tested |
|---|---|
| webOS | LG C1 (webOS 6.5) and webOS 4.4 |
| Android TV | Google TV emulator (Android 14), and the 32-bit build through Android's ARM translation. Not yet on a real TV box or Fire TV stick |
| Android phones | Emulators and one tablet |
| Windows | One PC (Windows 11, NVIDIA RTX 5080, 4K at 240 Hz) and Windows' software renderer. Not yet on Intel or AMD graphics |
| Mac | One MacBook Air (M1, 8 GB, macOS 26). Not yet on macOS 11 to 15 |
| Samsung | Not run on a Samsung TV yet |

Reports are welcome, with your device and system version: [Issues](https://github.com/betterstremio/origin/issues).

## Privacy
- Sign-in goes directly to Stremio or Nuvio. Your accounts stay on the device.
- No analytics. Nothing is sent to the developer.
- Recommendations are worked out on your device. It asks TMDB about titles in your library, using your key.
- Previews from IMDb look up clips on IMDb. When IMDb has none, Origin can fall back to a trailer and ask matching addons for the title's details. Only the optional "The title itself" preview asks your addons for stream links, for the card you rest on and the next one.
- To find the next episode, Continue Watching can request episode lists for recently watched series from matching addons in the background. For IMDb titles, it may also ask Cinemeta.
- Watch Together is off until you turn it on. In a party, Nuvio and the others in it get your profile's name and colour, the party's title and playback changes, the id of the title open in your player, and whether you are loading or behind. Nuvio also gets your profile's number and a random id kept for this device. Your stream links are not sent.
- Logs stay on the device. Sharing them is your choice: the app seals them so only the maintainers and contributors listed in the repository can read them, and shows a short code ([who can read them, and how to join](docs/sharing-logs.md)).
- Official releases only, not this fork: Origin checks for a new version about eight seconds after it starts, once it is idle, and then about every 6 hours, on the project's website or GitHub. Like any request, it shows your IP address and the app's version, but nothing about your account or what you watch. Turn it off with "Check for updates automatically" in Settings > Storage and about, or in the Windows setup.

Every request the app makes, and who receives it: [Privacy](docs/privacy.md).

## Building
One codebase serves every platform. `tools/release.sh build X.Y.Z` makes the LG, Android, Windows and Samsung packages in Linux or WSL. The Mac, iPhone and Apple TV packages are made on a Mac, with `mac`, `ios` or `tvos` in place of `build`. See [Building](docs/building.md) for each platform, the tests and the code style.

## Support
- [ko-fi.com/blueee123](https://ko-fi.com/blueee123)

## Credits
- Origin began as Better Stremio, a fork of [Stremio Origin](https://github.com/stremio-origin/webos) (GPL-3.0).
- This product uses the TMDB API but is not endorsed or certified by TMDB.
- P2P: [Nuvio Engine](https://github.com/NuvioMedia/nuvio-engine) (GPL-3.0); the app ships a modified version.
- Collections and Nuvio accounts: the collection format, how sources resolve, and the account sign-in and sync follow [NuvioTVSmart](https://github.com/NuvioMedia/NuvioTVSmart) (GPL-3.0).
- Interface sounds: [Interface Sounds](https://kenney.nl/assets/interface-sounds) by Kenney (CC0).
- The glass look: [liquid-glass-react](https://github.com/rdev/liquid-glass-react) by rdev; the app ships a modified version.
- Samsung TVs: the native backend and .NET hosts come from [Stremio Origin for Samsung](https://github.com/stremio-origin/tizen) (GPL-3.0), and the Tizen 4 to 5.5 host from [Nuvio Legacy](https://github.com/iqui27/nuvio-native-legacy) (GPL-3.0); the app ships modified versions.
- Typeface: [Onest](https://github.com/googlefonts/onest) (SIL Open Font License 1.1).
- Android video: [AndroidX Media3 / ExoPlayer](https://github.com/androidx/media) (Apache-2.0). Window and input: [SDL](https://libsdl.org) (zlib). Network: [curl](https://curl.se) with [Mbed TLS](https://github.com/Mbed-TLS/mbedtls).

## Licence
GPL-3.0, see [LICENSE](LICENSE). Third-party components and their licences: [third_party/licenses/README.txt](third_party/licenses/README.txt).
