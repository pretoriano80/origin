# Privacy

Origin has no analytics and no telemetry. It has no server of its own, and it uploads nothing to the developer unless
you choose **Share logs**. This page lists every kind of request the app makes, who receives it, and when.

Every request carries your IP address, as any internet request does. Most of Origin's requests also name the app, its
version and the platform (`StremioOrigin/<version> (<platform>; native)`). Video playback and update downloads can send
other User-Agents, and a stream request can carry headers that the addon supplied.

**In this fork:** the update check below is never made, WeTrakr and TorBox can be connected, titles can be shown on an LG TV's home
screen, films and settings can be kept on a USB drive, and a TMDB key can be built in. Those
parts say so.

## Without you doing anything
- **The update check** (official releases only: this fork never makes it). About eight seconds after Origin starts, once the start screen is gone and the app is idle, it
  asks the project's website (`betterstremio.github.io`, on GitHub Pages) for the newest version. If the website has
  no answer for your package, it asks the GitHub API. It checks again about every 6 hours while the app stays open,
  waiting until nothing plays and no key is being pressed, and 10 minutes later if neither answered. The check sends
  nothing about your account or what you watch. An update is downloaded from GitHub only when you choose to download or
  install it. On a Mac, Origin checks the DMG against the SHA-256 digest from the GitHub update listing before
  replacing the app. The ad-hoc signature checks the integrity of the copied bundle. On an iPhone or iPad, Origin
  hands off only IPA URLs from Origin's GitHub releases to AltStore or SideStore, which downloads the IPA. The
  download opens in your browser when the in-app install or hand-off is unavailable. To turn these checks
  off, switch off "Check for updates automatically" in Settings > Storage and about. On Windows the setup asks too: untick the
  box on its Privacy page, or run a silent install with `/NOUPDATECHECK`. With the switch off, Origin checks only
  when you choose "Check for updates" in Settings > Storage and about.
- **Your account, if you signed in.** Origin uses your session to load your addons at start and to sync your library,
  what you watched and how far, with Stremio (`api.strem.io`) or with Nuvio's account service. The library syncs at
  start, when the app comes back to the foreground, and from time to time while it is idle, and Origin sends your
  changes back. With Nuvio it also loads your profiles and their locks, your Home settings and, if you saved one there,
  your TMDB key, and it can load Nuvio's avatar catalogue and profile pictures from Nuvio or from the image address
  Nuvio gives. While you are signed in to Nuvio, also when Stremio is the account in use, Origin tells it which device
  this is, for the account's list of devices: a random id made for this installation, Origin's version, the platform
  and the device's name. It does so at start, about every 15 minutes and when the app comes back to the foreground.
- **WeTrakr, if you connected it.** Origin asks `api.wetrakr.com` for your lists, history and places, and sends what
  changed here, at start and while it is open (see "WeTrakr" below).
- **TorBox, if you connected it.** Once a film or an episode you played is watched, or you remove it from Continue
  Watching, Origin asks `api.torbox.app` for your
  account's list of downloads, and tells it to delete the one that was played (see "TorBox" below).
- **Getting screens ready.** Origin can load rows and pictures before you open a tab. Continue Watching can ask matching
  addons, or Cinemeta, for the episode lists of series you watched recently. With the Anime tab on, Origin uses its
  copy of the Anime Kitsu addon's description while it is under seven days old, and otherwise loads it from
  `anime-kitsu.strem.fun`.
- **DNS fallback.** If a connection to `api.themoviedb.org`, `image.tmdb.org`, `api.trakt.tv`, or the Share logs
  service at `api.telegra.ph` fails, Origin may look up that host name over DNS-over-HTTPS, first at Cloudflare
  (`cloudflare-dns.com`), then at Google (`dns.google`). They see the host name and Origin's User-Agent.
- **Android, Windows and Mac:** Settings > Choosing a source > Play automatically is on by default. The first time Origin
  checks that setting, it can measure your connection in the background, even before you play anything (see "Play
  automatically" below).
- **Casting, on LG TVs and Android:** Origin answers phones on your local network that look for a screen to cast to.
  The answer includes the device's name, a cast id that stays the same, the platform, Origin's version, its port,
  whether a phone is paired, and the device's network (MAC) address when it has one. A paired phone receives the
  current title and position, and can control playback or send a Stremio sign-in. The Windows, Mac and Samsung
  versions don't include this.

## When you use a feature
- **Signing in.** Opening the sign-in screen starts a QR sign-in with Stremio (`link.stremio.com`) or with Nuvio's
  account service, whichever is selected, and Origin asks it every few seconds whether you approved. Nuvio also
  receives the device's name and type. If you type your email and password instead, they go to that service. The
  session is then kept on your device. Unlocking a Nuvio profile sends the profile and the PIN you typed to Nuvio.
- **Addons and catalogues.** Catalogues, details, streams and subtitles come from the addons you installed, and from
  Cinemeta (`v3-cinemeta.strem.io`) and OpenSubtitles (`opensubtitles-v3.strem.io`), which Origin includes. TMDB (when
  you have a key) and AniList also supply rows such as trending films and seasonal anime. Addons see what you
  browse, search and play. A subtitles lookup sends the video's id. To sync subtitles, Origin can also send
  OpenSubtitles the video's size and a hash of its first and last 64 KB, which it reads from the video's server.
  Subtitle addons can receive the id, the hash, the size and the file name. Addons can point to pictures, streams and
  subtitles on other servers, which Origin then contacts.
- **Search.** What you type goes to IMDb's suggestions (`v3.sg.media-imdb.com`) and to your addons that search, and,
  when you have a TMDB key, to TMDB to find a movie collection of that name (a card for it). When
  Search opens, Origin sends IMDb a sample query and loads those addons' descriptions, so the first results come
  faster. If a Collection's sources return nothing, Origin can search your addons for the Collection's name.
- **Pictures and details** for the titles on screen: TMDB (with your own key, or the one saved in your Nuvio profile;
  the official Origin has none built in, a build of this fork uses the one in its private keys file), IMDb, Stremio's image services (`images.metahub.space`, `episodes.metahub.space`),
  Wikidata and Wikipedia (ratings, reviews, cast pictures), AniList, Kitsu and `arm.haglund.dev` (anime), and Tiffara
  (the parents guide for IMDb titles, when you open a title or start playing it). They receive the title's id, and
  sometimes its name, cast names or your language.
- **Recommendations and key checks.** Recommendations are worked out on your device, by asking TMDB and AniList about
  titles in your library and what you watched. A TMDB key you add is checked with TMDB.
- **Previews and trailers.** With previews on, Origin can look up clips for the card you rest on and the ones next to
  it. Choosing Trailer looks one up too. Origin may ask IMDb, Cinemeta, YouTube, public Piped servers, or matching
  addons and the trailer hosts they name. "The title itself" previews ask matching addons for stream links.
- **Another app as the player** (Android, off by default): when you choose Settings > Playback > Player > Another app,
  each stream you play goes to a video player on the device that you pick. That app gets the stream's address, the title
  and the place to begin, and tells Origin where it stopped. The address can hold a key of your debrid service or addon,
  or name your playlist's provider. That app then contacts the server by itself, and its own privacy policy applies.
- **Downloads on a phone or tablet**: when you save a film or an episode, or a whole season, Origin asks your addons for
  the stream links of what you chose, again when a link has run out, and gets the files from the servers those links
  name, also while the app is not in front. The files stay on your device until you delete them.
- **Seek previews** are off by default. When enabled, Origin reads the film's index from the
  current stream provider a few seconds after playback starts, and moving along the seek bar can request extra byte
  ranges from it. Origin decodes a nearby frame locally and keeps the thumbnail in memory while seeking. It sends
  nothing to a thumbnail service.
- **Skip markers.** For films and episodes with an IMDb id, Origin asks IntroDB and TheIntroDB where the intro is. For
  anime episodes with a Kitsu id, it asks Kitsu for the MyAnimeList id, then AniSkip. The "Skip intros by themselves"
  switch decides only whether Origin skips; the lookup happens either way.
- **P2P streams.** Like any BitTorrent app, Origin finds peers through trackers (the addon's own and a list of public
  ones), the DHT and other devices on your local network. Peers and trackers see your IP address and what is being
  downloaded, and Origin uploads pieces to other peers while it plays (little on a phone's mobile data). If you set
  Settings > Keys and services > Streaming server,
  Origin asks that Stremio server on your local network for the video instead, over plain HTTP. The request holds the
  torrent's hash, the file's number and any trackers the addon gave.
- **Usenet (NZB) streams.** When you play an NZB source from an addon, Origin downloads the NZB file from the address
  the addon gave and then the release's posts from your Usenet provider (Settings > Keys and services), or from the servers the addon
  named, signing in with that account. The provider sees your IP address and which posts are read. Nothing is uploaded.
- **Watch Together** is off by default and needs a Nuvio account. Switching it on sends nothing by itself. When you
  start or join a party, Origin uses your session to talk to Nuvio's account and real-time services until you leave.
  Nuvio gets the party's code when you join, your profile's number, name and colour, and a random id Origin makes for
  this device and keeps. Nuvio and the others in the party get your name, colour and member id in the party, the
  title or episode (its ids, names and numbers), the shared position, speed and time of the last change, whether it
  is paused or waiting, and your own state: browsing, loading, buffering, ready or behind, about how far behind, and
  the id of the title open in your player, even when it is not the party's. Origin does not send your stream links,
  your addons or your profile picture.
- **Trakt**: only if you add your own Trakt client id. Origin then asks `api.trakt.tv` for ratings and reviews, and
  checks the id once when you save it from your phone. This key does not sign in to a Trakt account.
- **Watch history** (Settings > Sync > Connect Simkl or Connect Trakt) is off until you connect an account by
  entering a code on that service's site. Each time a film or an episode is watched to the end, Origin then sends its
  IMDb id, and an episode's season and episode number, to `api.simkl.com` or `api.trakt.tv` for that account. The
  service sees your IP address and Origin's version. Nothing is sent in Kids mode, and nothing you watched before is
  sent. The sign-in token stays on your device, unencrypted, until you disconnect
  (see [Watch history](watch-history.md)).
- **WeTrakr** (Settings > Sync) is off until you approve a code on its site, and only in a build that has a WeTrakr
  client id. WeTrakr then gets what you play (the title's ids and name, the episode, how far you are, and Origin's
  version), the films and episodes you watched, marked or un-marked and when, where you stopped, the saved titles you
  have not begun, and those you remove from My List or Continue Watching. With both a Stremio and a Nuvio account on this
  device, what you remove from Continue Watching, or put back, in one goes to the other at once. That includes what you do in Stremio's or Nuvio's own app with the account in
  use here, titles watched before you connected, and every account and profile used on this device. **It is
  not paused in Kids mode.** The sign-in is kept on your device, unencrypted, until you disconnect, and so is a copy of
  your WeTrakr history (see [WeTrakr](wetrakr.md)).
- **TorBox** (Settings > Debrid and buffering) is off until you approve a code on its site and choose when watched films are deleted.
  Origin reads the list of your downloads and deletes those you watched or removed from Continue Watching, or all of them when you choose "Delete all TorBox downloads" and confirm. It sends TorBox no titles and nothing about
  what you watch beyond that. The sign-in, and a list of what you played that is still to be deleted, are kept on your
  device, unencrypted, until you disconnect.
- **Discord status** is off by default. When you turn on Settings > Playback > "Show what you watch on Discord" on a
  Mac or a PC, Origin tells the Discord app running on the same computer, over its local connection, the name of the
  film, series or channel that plays, the episode's number and title, the poster's address and where you are in it
  (or that it is paused). Discord then shows that on your profile to the people who can see your status, and fetches
  the poster through its own servers. Only pictures on public servers (Metahub, TMDB and the like) are named, never the
  address of another one: it could hold a key of yours or name your playlist's provider. Nothing is sent while a
  trailer plays or in Kids mode, and the status goes when the film ends or you turn the switch off. Origin sends
  nothing when Discord is not running.
- **The home screen's row on Android TV** is off by default. When you turn on Settings > TV's home screen > "Continue Watching
  on the TV's home screen", Origin gives the TV the first titles of your Continue Watching, with their picture, how far
  you are and when you last watched, for the launcher's own row. The launcher, another app, reads them and loads the
  pictures. A picture that is not on a public picture server is not given, as its address can carry a key of yours.
  Nothing is given while Origin asks for a profile or a PIN when it starts, or in Kids mode. Turning it off, or signing
  out, takes the titles away.
- **The home screen on an LG TV** is off by default. When you turn on Settings > TV's home screen, Origin gives the TV up
  to 16 titles from the rows you choose, with their name, episode, picture and the row's name. The TV keeps them, and its
  Home or any launcher on it can read them and loads the pictures. As on Android TV, a picture that is not on a public
  picture server is not given. Nothing is given in Kids mode, signed out, or while Origin would ask for a profile or a
  PIN. Turning it off takes the titles away.
- **My files**, only if you turn on its tab: Origin reads the folders you open on this device or on a USB drive, and plays the
  file you choose. Neither the files nor their names go to an account, an addon or a service. The player gets the file from
  Origin over `127.0.0.1`, an address only this device can reach, and only the chosen file, under a random name. How far you
  got is kept on this device, without the file's name. On Android the tab asks for access to your files; nothing else in
  Origin uses it.
- **On a USB drive**, only if you choose it: the Debrid/TorBox cache keeps parts of the films you streamed, and "Save the
  settings on USB" writes your choices in Settings, without sign-ins, keys, addresses, PINs, addons or the library. Neither
  is encrypted, so anyone with the drive can read them.
- **The app's icon on a phone or tablet**: holding it lists Search, My List and Continue Watching. The list is given to
  the system (on Android the launcher, another app), which keeps it and shows it without Origin. It names no title unless
  you turn on Settings > Home > "Name the title on the app's icon" (off by default): then it gets the name and the
  id of the first title in your Continue Watching. Even then none is named when the account has several profiles
  or a PIN, in Kids mode, or signed out. Turning it off or signing out replaces it, also on an entry you put on the home
  screen.
- **Live TV playlists**: only if you add your own M3U link or Xtream Codes login in Settings > Keys and services. Origin then asks
  the server in that link, and only that server, for the playlist: when you add it, again about every 12 hours while
  Live TV is on and nothing is playing, and when you choose "Refresh playlists now". For an Xtream login Origin builds
  the playlist link from the server, username and password you typed (`/get.php?username=...&password=...`); when the
  server gives no playlist there, it asks the same server for its list of channels (`/player_api.php`, with the same
  username and password). The
  server sees your IP address and Origin's User-Agent, and then every channel you play, which comes straight from the
  address the playlist gives for it, as with any stream. A channel's logo is loaded from the address the playlist
  names, which can be another server; it sees your IP address too. The playlist goes nowhere else: not to the developer,
  not to your Stremio or Nuvio account (channels you save to My List stay on this device), and Origin's own log lines
  never name a playlist or a channel address (a request that fails is logged with the server's name only). The
  link, the login and a copy of the playlist stay on your device (the link in `iptv-lists.json` in the data folder,
  the copy in the cache) and are deleted when you remove the playlist.
  Favorites, custom categories, visibility, numbers, order, the optional XMLTV address and a salted PIN verifier
  stay in the same local file. The PIN limits access within Origin. It does not encrypt the file or the cache.
  If you add an XMLTV address, Origin downloads that guide directly from its server, which sees your IP address
  and User-Agent. It retries failed requests after about 30 minutes and refreshes about every six hours while
  unlocked, or when you refresh playlists. Matching programme IDs to channels happens on this device.
- **"Play automatically"** (Settings > Choosing a source): switching it on measures your connection for about seven seconds,
  with up to three downloads at a time from Cloudflare (`speed.cloudflare.com`); one that finishes early can be
  followed by another. Switching it off and on again measures again.
- **Share logs**: only when you choose it. Origin removes sign-in details from the logs (and any crash report kept on
  the device), encrypts them so only the maintainers and contributors listed in `src/core/logkeys.inc` can read them (see
  [Sharing logs](sharing-logs.md)), uploads them to `api.telegra.ph` (or to `paste.rs`
  or `bpa.st` when that fails), and shows you a short code to pass on. If you scan the card's QR code, your browser
  opens a GitHub issue form with that code, where the logs are when needed, and your Origin version and platform filled
  in.
- **Samsung start-up errors.** If Origin can't start on a Samsung TV, it can show a QR code for a report. Opening it
  sends GitHub the error code and diagnostic text in the issue form's address, which can include the TV model, the Tizen
  version and which start-up steps ran.
- **Pages on your local network.** To type a search, enter a key, add a Live TV playlist or bring in Collections from your phone, Origin
  serves pages on your network at an address with a random code in it that it shows you. They use plain HTTP within
  your network. While **Logs over the network** is on (it stays on after a restart), Origin serves its scrubbed logs to
  any device on your network, also at `/logs` without the code.

## On your device
Settings, sign-in, caches and logs stay on your device. On Windows that is `%LOCALAPPDATA%\io.github.betterstremio.origin`.
The Usenet provider you add (its address, user name and password) is kept there too, as are the Usenet servers an addon
named for a stream you played. Origin never writes a user name or password to its logs; a server's host name is in them
(the one a stream is played through, and one that could not be reached).
The Windows version also keeps the "Check for updates automatically" choice in the registry
(`HKEY_CURRENT_USER\Software\io.github.betterstremio.origin`), where the setup can read it.
When you uninstall Origin on Windows, the uninstaller asks whether to delete that folder and that registry key, and
keeps them unless you choose to delete them. A silent uninstall keeps them. If Origin crashes on Windows, it writes a
crash report to that folder and leaves the crash to Windows. Whether Windows Error Reporting sends anything to
Microsoft depends on your Windows settings.

## The services' own policies
What those services do with a request is up to them: [TMDB](https://www.themoviedb.org/privacy-policy),
[Stremio](https://www.stremio.com/privacy), [Trakt](https://trakt.tv/privacy),
[GitHub](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement),
[Cloudflare](https://www.cloudflare.com/privacypolicy/), [Discord](https://discord.com/privacy),
[Wikimedia](https://foundation.wikimedia.org/wiki/Policy:Privacy_policy). Your addons have their own.
