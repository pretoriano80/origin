# Optional watch history

Each profile can send new movie and episode completions to one account. Nothing is sent until you approve the device code. This integration is separate from the Trakt ratings key, and from [WeTrakr](wetrakr.md), which syncs both ways.

## Device setup

**Simkl** needs no setup: Origin has its own Simkl application, whose public ID is in `src/core/history.c`.

**Trakt** needs your own app registration, because its sign-in takes a secret that an app cannot keep. Connect Trakt appears once the device has one. On a device where you can access the Origin data folder, create a private `history-apps.json` beside `state.json`. Include only the service you use.

- To use a Simkl application of your own instead of Origin's, register a [Simkl AUTH V2 device application](https://api.simkl.org/api-reference/oauth2-device) and use its public client ID. Pairing requests `media:write` for new completions. A V1 registration is incompatible.
- For [Trakt](https://trakt.tv/oauth/applications), use a personal device application with the redirect URI `urn:ietf:wg:oauth:2.0:oob`. Keep the registration on your own device. Never package the client secret in a build.

```json
{
  "simkl_client_id": "YOUR_SIMKL_ID",
  "trakt_client_id": "YOUR_TRAKT_ID",
  "trakt_client_secret": "YOUR_TRAKT_SECRET"
}
```

Restrict access to your user. Keep this file and the Origin data directory out of version control and support requests. The profile stores its tokens in the local app state, which is not encrypted.

## Connect or disconnect

Open Settings → Sync → Trakt and Simkl, choose Connect Trakt or Connect Simkl, and enter the displayed code on the service's activation page. Keep the card open until the connection is confirmed. To switch services, disconnect first. Disconnecting removes the local grant. To revoke access at the provider, use its connected apps page.

When playback ends, crosses the player’s 95% watched threshold, or runs out the credits countdown that starts the next episode by itself, it sends the IMDb title ID and, for an episode, season and episode numbers. Each episode is sent once. Skipping ahead with the Next Episode button or a media key does not send a completion. A film that another app played (Settings > Playback > Player) counts too when that app says it was watched to the end. Items without a usable IMDb identifier are skipped, and nothing is sent in Kids mode. When the service cannot be reached to renew the sign-in, up to eight completions wait and are sent once it answers: Origin tries again for about an hour, while it stays open. There is no import, backlog, offline queue or watchlist sync. Existing watched items stay local unless watched again.

## Offline test

From the repository root on macOS or Linux, with SDL2 headers available, run

```sh
tmp=$(mktemp -d)
cc '-DSIMKL_CLIENT_ID="builtin"' -Isrc -Ithird_party/cjson $(sdl2-config --cflags) tests/history_test.c src/core/history.c third_party/cjson/cJSON.c -o "$tmp/test" && (cd "$tmp" && ./test)
```
